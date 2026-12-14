"""Conservative, offline source-input closure of repository build recipes.

This is deliberately independent of cd-components' inclusion list. Paths and
directory frontiers come from Python recipes, their local imports, shell/Make
recipes and JSON catalogues. A dynamic suffix requires the entire known parent
directory, including conversion sources, rather than guessing loop values.
No recipe is executed. Git supplies the file universe and the built revision.
"""
from __future__ import annotations

import argparse
import ast
from collections import defaultdict, deque
import fnmatch
import json
from pathlib import Path, PurePosixPath
import posixpath
import re
import subprocess

import release_signing


# Entry points, not input inventories. Conversion recipes are part of the
# source contract even when their checked-in output makes conversion unnecessary.
ENTRY_POINTS = ("Makefile", "scripts/build_kernel.py", "scripts/build_image.py",
                "scripts/build_cd.py", "scripts/build_games_edition.py",
                "scripts/convert_splash.py", "scripts/build_ciuki_logo.py",
                "scripts/build_ui_icons.py", "scripts/build_fonts.py", "scripts/l10n.py")
PRIVATE_ROOTS = ("legacy/local", "third_party/mswin98rskt", "third_party/drivers")
TEXT_RECIPE = (".py", ".sh", ".json", ".mk")
PACKAGE_INVENTORIES = ("config/cd-components.json", "config/release-sources.json", "config/release-policy.json")


def git_tree(root, commit=None):
    args = (["ls-tree", "-rz", commit] if commit else ["ls-files", "-sz"])
    output = subprocess.check_output(["git", "-C", str(root), *args])
    result = {}
    for row in output.split(b"\0"):
        if row:
            meta, name = row.split(b"\t", 1)
            fields = meta.decode().split()
            mode, oid = fields[0], fields[2] if commit else fields[1]
            if mode not in ("100644", "100755"):
                raise ValueError(f"unsupported source entry: {name.decode()}")
            result[name.decode()] = oid
    return result


def reader(root, files, commit=None):
    """Read only requested recipes; the release must inspect the built commit."""
    def read(name):
        if commit:
            return subprocess.check_output(["git", "-C", str(root), "cat-file", "blob", files[name]])
        return (Path(root) / name).read_bytes()
    return read


def private_roots(inventory, policy, signing=None, root=Path(".")):
    roots = set(PRIVATE_ROOTS) | set(inventory.get("private_roots", []))
    roots.update(release_signing.private_keyring_roots(root, signing))
    roots.update(policy.get("stable", policy).get("private_roots", []))
    # Inventory dispositions distinguish optional public tools from local-only
    # data. Do not equate 'not shipped' with 'private'.
    for name, row in inventory.get("vendored", {}).items():
        if row.get("local_only") or any(term in row.get("reason", "").lower()
                                         for term in ("private root", "local-only", "local only", "private:")):
            roots.add("third_party/" + name)
    return sorted(roots)


def under(name, prefix):
    return prefix == "." or name == prefix.rstrip("/") or name.startswith(prefix.rstrip("/") + "/")


def discover(files, read, entries=ENTRY_POINTS, forbidden=(), downloads=None):
    """Return required files -> recipe witnesses, without consulting includes.

    This overapproximates conditional/public build branches. Private branches
    are not corresponding source; selected package members are checked against
    forbidden roots separately. Downloaded archives are checked by the existing
    pinned/produced archive audit, not treated as tracked repository files.
    """
    files = set(files)
    parents = defaultdict(set)
    for name in files:
        parent = PurePosixPath(name).parent
        while str(parent) != ".":
            parents[str(parent)].add(name)
            parent = parent.parent
    required = defaultdict(set)
    pending = deque(n for n in entries if n in files)
    visited = set()
    # Conservative union of the build's include search directories. Generated
    # -I directories are harmless: only tracked include files can be selected.
    asm_include_dirs = {"."}

    def include_flags(arguments):
        previous = False
        for choices in arguments:
            if previous:
                asm_include_dirs.update(posixpath.normpath(p) for p in choices)
            asm_include_dirs.update(posixpath.normpath(p[2:]) for p in choices
                                    if p.startswith(("-I", "-i")) and len(p) > 2)
            previous = bool(choices & {"-I", "-i"})

    def recipe(name):
        # Vendored source scripts are already covered by the enclosing source
        # directory; their upstream developer/test recipes are not our build.
        return not name.startswith("third_party/") and (
            name.endswith(TEXT_RECIPE) or PurePosixPath(name).name in ("Makefile", "makefile"))

    def add(value, witness):
        if not isinstance(value, str) or not value or value.startswith(("/", "http:", "https:")):
            return
        value = posixpath.normpath(value).removeprefix("./")
        if value in (".", "..") or value.startswith("../"):
            return
        if downloads is not None and value.startswith("build/downloads/") and value.endswith(
                (".tar.gz", ".tar.xz", ".tar.bz2", ".tgz", ".tbz", ".zip")) and not any(
                c in value for c in "*?[") and not any(under(value, p) for p in forbidden):
            downloads.setdefault(value, set()).add(witness)
        candidates = ({value} if value in files else parents.get(value, set()))
        if any(c in value for c in "*?["):
            frontier = re.split(r"[*?\[]", value, maxsplit=1)[0].rsplit("/", 1)[0]
            candidates = {n for n in parents.get(frontier, ()) if fnmatch.fnmatchcase(n, value)}
        for name in candidates:
            if any(under(name, p) for p in forbidden):
                continue
            required[name].add(witness)
            if name == value and recipe(name) and name not in visited:
                pending.append(name)

    while pending:
        name = pending.popleft()
        if name in visited:
            continue
        visited.add(name)
        required[name].add(name)
        text = read(name).decode("utf-8")
        if name.endswith(".py"):
            tree = ast.parse(text, filename=name)
            env = {"ROOT": {"."}, "__file__": {name}}
            definitions = defaultdict(list)
            functions = {n.name: n for n in ast.walk(tree) if isinstance(n, ast.FunctionDef)}
            for node in ast.walk(tree):
                if isinstance(node, (ast.Assign, ast.AnnAssign)):
                    for target in node.targets if isinstance(node, ast.Assign) else [node.target]:
                        if isinstance(target, ast.Name):
                            definitions[target.id].append(node.value)
            catalogues, evaluating = {}, set()

            def json_values(node):
                """Resolve literal JSON lookups and zero-argument pin helpers.

                Read through the supplied revision reader, never execute a
                recipe, and never let packaging inventories prove themselves.
                Cyclic aliases/helpers have no finite JSON value.
                """
                if node in evaluating:
                    return []
                evaluating.add(node)
                try:
                    if isinstance(node, ast.Name):
                        return [item for expr in definitions[node.id] for item in json_values(expr)]
                    if isinstance(node, ast.Subscript) and isinstance(node.slice, ast.Constant):
                        key = node.slice.value
                        result = []
                        for obj in json_values(node.value):
                            if isinstance(obj, dict) and isinstance(key, str) and key in obj:
                                result.append(obj[key])
                            elif isinstance(obj, list) and type(key) is int and -len(obj) <= key < len(obj):
                                result.append(obj[key])
                        return result
                    if isinstance(node, ast.Call):
                        if isinstance(node.func, ast.Name) and not node.args and not node.keywords:
                            func = functions.get(node.func.id)
                            if func and not (func.args.args or func.args.kwonlyargs or func.args.posonlyargs or func.args.vararg or func.args.kwarg):
                                return [item for ret in ast.walk(func) if isinstance(ret, ast.Return)
                                        for item in json_values(ret.value)]
                        if (isinstance(node.func, ast.Attribute) and isinstance(node.func.value, ast.Name)
                                and node.func.value.id == "json" and node.func.attr == "loads" and node.args):
                            arg = node.args[0]
                            if isinstance(arg, ast.Call) and isinstance(arg.func, ast.Attribute) and arg.func.attr in ("read_text", "read_bytes"):
                                result = []
                                for path in value(arg.func.value):
                                    path = posixpath.normpath(path)
                                    if path in files and path.endswith(".json") and path not in PACKAGE_INVENTORIES and not any(under(path, p) for p in forbidden):
                                        if path not in catalogues:
                                            catalogues[path] = json.loads(read(path))
                                        add(path, f"{name}:{node.lineno}")
                                        result.append(catalogues[path])
                                return result
                    return []
                finally:
                    evaluating.remove(node)

            def value(node):
                if isinstance(node, ast.Constant) and isinstance(node.value, str):
                    return {node.value}
                if isinstance(node, ast.Name):
                    return env.get(node.id, set())
                if isinstance(node, ast.JoinedStr):
                    if any(isinstance(part, ast.Constant) and re.search(r"[\s:]", str(part.value)) for part in node.values):
                        return set()   # diagnostic/command text, not a path expression
                    result = {""}
                    for part in node.values:
                        choices = value(part.value) if isinstance(part, ast.FormattedValue) else value(part)
                        result = {a + b for a in result for b in (choices or {"*"})}
                        if len(result) > 1024:
                            return {"".join(str(p.value) if isinstance(p, ast.Constant) else "*" for p in node.values)}
                    return result
                if isinstance(node, ast.BinOp) and isinstance(node.op, (ast.Div, ast.Add)):
                    left, right = value(node.left), value(node.right)
                    if not right:
                        return left if isinstance(node.op, ast.Div) else set()
                    return {(posixpath.join(a, b) if isinstance(node.op, ast.Div) else a + b)
                            for a in left for b in right}
                if isinstance(node, ast.Call):
                    if isinstance(node.func, ast.Name) and node.func.id in ("Path", "str") and node.args:
                        return value(node.args[0])
                    if isinstance(node.func, ast.Attribute):
                        base = value(node.func.value)
                        if node.func.attr in ("resolve", "absolute", "glob", "rglob", "iterdir"):
                            return base
                        if node.func.attr == "joinpath":
                            for arg in node.args:
                                base = {posixpath.join(a, b) for a in base for b in (value(arg) or {"*"})}
                            return base
                if isinstance(node, ast.Attribute) and node.attr == "parent":
                    return {posixpath.dirname(base) or "." for base in value(node.value)}
                if isinstance(node, ast.Subscript) and isinstance(node.value, ast.Attribute) and node.value.attr == "parents":
                    if isinstance(node.slice, ast.Constant) and isinstance(node.slice.value, int):
                        return {str(PurePosixPath(base).parents[node.slice.value])
                                if node.slice.value < len(PurePosixPath(base).parents) else "."
                                for base in value(node.value.value)}
                if isinstance(node, ast.Subscript):
                    return {item for item in json_values(node) if isinstance(item, str)}
                return set()

            # Bind finite literal loops, including (notice, source) catalogues.
            # This avoids expanding third_party/{folder}/NOTICE.txt to every
            # byte of every optional third-party package.
            def bind(target, item):
                if isinstance(target, ast.Name) and isinstance(item, str):
                    env.setdefault(target.id, set()).add(item)
                elif isinstance(target, (ast.Tuple, ast.List)) and isinstance(item, (tuple, list)):
                    for child, part in zip(target.elts, item):
                        bind(child, part)
            for node in ast.walk(tree):
                if isinstance(node, (ast.For, ast.comprehension)):
                    try:
                        for item in ast.literal_eval(node.iter):
                            bind(node.target, item)
                    except (ValueError, TypeError):
                        pass
            assignments = [n for n in ast.walk(tree) if isinstance(n, (ast.Assign, ast.AnnAssign))]
            for _ in range(12):
                changed = False
                for node in assignments:
                    targets = node.targets if isinstance(node, ast.Assign) else [node.target]
                    val = value(node.value)
                    for target in targets:
                        if isinstance(target, ast.Name) and target.id != "ROOT" and val and target.id not in env:
                            env[target.id] = val
                            changed = True
                if not changed:
                    break
            ancestors = {child: parent for parent in ast.walk(tree) for child in ast.iter_child_nodes(parent)}
            for node in ast.walk(tree):
                arguments = (node.elts if isinstance(node, (ast.List, ast.Tuple)) else
                             node.args if isinstance(node, ast.Call) else ())
                choices = [value(arg) for arg in arguments]
                if any(posixpath.basename(p) == "nasm" for group in choices for p in group):
                    include_flags(choices)
                parent = ancestors.get(node)
                if isinstance(parent, ast.BinOp) and isinstance(parent.op, (ast.Div, ast.Add)):
                    continue
                if isinstance(node, (ast.BinOp, ast.Call, ast.JoinedStr)):
                    for path in value(node):
                        add(path, f"{name}:{node.lineno}")
                elif isinstance(node, ast.Constant) and not isinstance(parent, ast.JoinedStr) and isinstance(node.value, str) and ("/" in node.value or node.value in files):
                    add(node.value, f"{name}:{node.lineno}")
                elif isinstance(node, (ast.Import, ast.ImportFrom)):
                    modules = ([a.name for a in node.names] if isinstance(node, ast.Import) else [node.module or ""])
                    for module in modules:
                        path = module.replace(".", "/") + ".py"
                        for base in (str(PurePosixPath(name).parent), "scripts"):
                            add(posixpath.join(base, path), f"{name}:{node.lineno}")
        elif name.endswith(".json"):
            def strings(obj):
                if isinstance(obj, str) and ("/" in obj or obj in files):
                    add(obj, name)
                elif isinstance(obj, dict):
                    for key, val in obj.items():
                        strings(key)
                        strings(val)
                elif isinstance(obj, list):
                    for val in obj:
                        strings(val)
            # The packaging list cannot supply evidence for itself.
            if name not in PACKAGE_INVENTORIES:
                strings(json.loads(text))
        else:
            # Shell/Make recipes: rooted relative path tokens, including paths
            # after $ROOT/ and $(ROOT)/. Dynamic suffixes keep their parent.
            if name == "Makefile":
                targets = {}
                current = None
                for line in text.splitlines():
                    match = re.match(r"^([A-Za-z0-9_-]+):([^=]*)$", line)
                    if match:
                        current = match[1]
                        targets[current] = [match[2], []]
                    elif line.startswith("\t") and current:
                        targets[current][1].append(line)
                    elif line and not line.startswith(("#", " ", "\t")):
                        current = None
                todo, seen, chosen = ["build-full"], set(), []
                while todo:
                    target = todo.pop()
                    if target in seen or target not in targets:
                        continue
                    seen.add(target)
                    deps, lines = targets[target]
                    todo.extend(deps.split())
                    chosen.extend(lines)
                    for line in lines:
                        todo.extend(re.findall(r"\$\(MAKE\)(?: --[a-z-]+)* ([a-z0-9_-]+)", line))
                # Variables can name prerequisites or SDK wrapper recipes.
                chosen.extend(line for line in text.splitlines()
                              if re.match(r"^(?:[A-Z_]+\s*[:?]?=| +[a-z])", line))
                text = "\n".join(chosen)
            # Strip only the repository-root variables used by our recipes.
            # Otherwise $TASK_ROOT/sdk/... is mistaken for TASK_ROOT/sdk/...
            # and the canonical SDK recipe is silently skipped.
            text = re.sub(r"\$(?:\{(?:TASK_ROOT|ROOT)\}|\((?:TASK_ROOT|ROOT)\)|(?:TASK_ROOT|ROOT))(?=/)", "", text)
            for line in text.splitlines():
                if re.search(r"\bnasm\b", line):
                    # Preserve separated and joined -I/-i flags. Root-variable
                    # expansion above leaves '/path'; these paths are rooted
                    # at the repository, not the host filesystem.
                    for directory in re.findall(r"(?:^|\s)-[Ii]\s*[\"']?([^\s\"']+)", line):
                        asm_include_dirs.add(posixpath.normpath(directory.lstrip("/")))
            for path in re.findall(r"(?:[A-Za-z0-9_.-]+/)+[A-Za-z0-9_.*?\[\]-]*", text):
                add(path, name)

    # Follow the assembler graph after reading recipes so even later-discovered
    # command-line search paths apply. NASM searches the build working directory
    # and -I directories; also retain including-file-relative candidates as the
    # directive requires. A conservative union avoids losing conditional inputs.
    asm_pending = deque(n for n in required if n.endswith((".asm", ".inc")))
    asm_seen = set()
    while asm_pending:
        name = asm_pending.popleft()
        if name in asm_seen:
            continue
        asm_seen.add(name)
        text = read(name).decode("utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            match = re.match(r"\s*%include\s+[\"'`]([^\"'`]+)[\"'`]", line, re.IGNORECASE)
            if not match:
                continue
            for directory in asm_include_dirs | {str(PurePosixPath(name).parent)}:
                path = posixpath.normpath(posixpath.join(directory, match[1]))
                if path in files and not any(under(path, p) for p in forbidden):
                    add(path, f"{name}:{number}")
                    asm_pending.append(path)
    return {n: sorted(w) for n, w in sorted(required.items())}


def check(files, read, selected, inventory, policy, entries=ENTRY_POINTS, archives=None, root=Path(".")):
    signing = json.loads(read("config/release-signing.json")) if "config/release-signing.json" in files else {}
    keyrings = release_signing.private_keyring_roots(root, signing)
    forbidden = private_roots(inventory, policy, signing, root)
    # Original game distribution archives are data rather than corresponding
    # source. Their installed public members and notices are independently
    # pinned/audited by build_games_disk and release_stable (including DMFAQ
    # exclusions). Never copy those raw archives into the source tarball.
    data_roots = ["third_party/" + n for n, row in inventory.get("vendored", {}).items()
                  if row.get("shipped") == "data" and row.get("source") is None]
    downloads = {}
    required = discover(files, read, entries, (*forbidden, *data_roots), downloads)
    findings = [f"private/local-only corresponding-source member: {n}"
                for n in sorted(selected) if any(under(n, p) for p in forbidden)]
    findings += [f"private keyring tracked in repository: {n}" for n in sorted(set(files) - set(selected))
                 if any(under(n, p) for p in keyrings)]
    findings += [f"missing build input: {n} (recipe {', '.join(required[n][:3])})"
                 for n in sorted(required.keys() - set(selected))]
    archive_rows = []
    for path, witnesses in sorted(downloads.items()):
        names = [name for name, row in (archives or {}).items() if row.get("file") == path and row.get("kind") == "pinned"]
        disposition = inventory.get("downloads", {}).get(path.split("/")[2], {})
        if names:
            status = "pinned source"
        elif disposition.get("shipped") in ("no", "reference", "data") and disposition.get("reason"):
            status = "separate " + disposition["shipped"] + " audit"
        else:
            status = "missing corresponding archive"
            findings.append(f"missing build archive: {path} (recipe {', '.join(sorted(witnesses)[:3])})")
        archive_rows.append({"file": path, "archives": names, "status": status})
    return {"required_files": len(required), "selected_files": len(selected),
            "recipes": sorted({w.split(":")[0] for ws in required.values() for w in ws}),
            "build_archives": archive_rows,
            "findings": findings}


def repository_check(root, config, commit=None, selected=None):
    files = git_tree(root, commit)
    read = reader(root, files, commit)
    inventory = json.loads(read("config/release-sources.json"))
    policy = json.loads(read("config/release-policy.json"))
    if selected is None:
        selected = {n for n in files if any(under(n, p) if p.endswith("/") else n == p
                    for p in config["source_tree"]["include"])}
    return check(files, read, selected, inventory, policy, archives=config.get("archives", {}), root=root)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--commit")
    args = parser.parse_args()
    files = git_tree(args.root, args.commit)
    read = reader(args.root, files, args.commit)
    config = json.loads(read("config/cd-components.json"))
    result = repository_check(args.root, config, args.commit)
    print(json.dumps(result, indent=2))
    raise SystemExit(bool(result["findings"]))


if __name__ == "__main__":
    main()
