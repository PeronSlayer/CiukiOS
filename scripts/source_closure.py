"""Conservative, offline source-input closure of repository build recipes.

This is deliberately independent of cd-components' inclusion list. Paths and
inputs come from Python recipes, their local imports, shell/Make recipes and
JSON catalogues. Directory anchors are refined at their uses and globs resolve
against the tracked file universe. No input is inferred from packaging lists.
No recipe is executed. Git supplies the file universe and the built revision.
"""
from __future__ import annotations

import argparse
import ast
from collections import defaultdict, deque
import fnmatch
from functools import cache
import itertools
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
# These modules verify packaging/release evidence, rather than compile or
# embed their test fixtures. Include their source, but do not mistake the
# verifier's universe (all tests/imports) for inputs to the product recipes.
AUDIT_RECIPES = ("scripts/source_closure.py", "scripts/release_stable.py", "scripts/release_gates.py")
# NUL cannot occur in a filesystem path. Keep unknown computed fragments
# distinct from literal filename metacharacters throughout alias evaluation.
UNKNOWN = "\0u"
PATH_TOKENS = {UNKNOWN: "*", "\0*": "*", "\0?": "?", "\0[": "["}


def path_pattern(path, escape_literals=True):
    """Only synthetic fragments and explicit glob tokens carry wildcards."""
    escapes = {"*": "[*]", "?": "[?]", "[": "[[]"} if escape_literals else {}
    return "".join(PATH_TOKENS.get(token, escapes.get(token, token))
                   for token in re.findall(r"\0.|[^\0]", path))


def matches_path(name, pattern):
    return fnmatch.fnmatchcase(name, pattern) or (
        "/**/" in pattern and fnmatch.fnmatchcase(name, pattern.replace("/**/", "/")))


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


def discover(files, read, entries=ENTRY_POINTS, forbidden=(), downloads=None, unresolved=None):
    """Return required files -> recipe witnesses, without consulting includes.

    This overapproximates conditional/public build branches. Private branches
    are not corresponding source; selected package members are checked against
    forbidden roots separately. Downloaded archives are checked by the existing
    pinned/produced archive audit, not treated as tracked repository files.
    """
    files = set(files)
    parents = defaultdict(set)
    parents["."].update(files)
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
    pattern_matches = {}

    def matching_files(pattern):
        if pattern not in pattern_matches:
            prefix = re.split(r"[*?\[]", pattern, maxsplit=1)[0]
            frontier = prefix.rsplit("/", 1)[0] if "/" in prefix else "."
            pattern_matches[pattern] = {n for n in parents.get(frontier, ()) if matches_path(n, pattern)}
        return pattern_matches[pattern]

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
        return name not in AUDIT_RECIPES and not name.startswith("third_party/") and (
            name.endswith(TEXT_RECIPE) or PurePosixPath(name).name in ("Makefile", "makefile"))

    def add(value, witness, patterns=False, rooted=False):
        if not isinstance(value, str) or not value or value.startswith(("/", "http:", "https:")):
            return
        value = posixpath.normpath(value).removeprefix("./")
        if UNKNOWN in value and "/" not in value and not rooted:
            return  # A computed filename fragment alone is not a root read.
        if value.startswith(UNKNOWN):
            return  # No repository anchor; consumption must report it below.
        if value in (".", "..") or value.startswith("../"):
            return
        if downloads is not None and value.startswith("build/downloads/") and value.endswith(
                (".tar.gz", ".tar.xz", ".tar.bz2", ".tgz", ".tbz", ".zip")) and not any(
                c in value for c in "*?[\0") and not any(under(value, p) for p in forbidden):
            downloads.setdefault(value, set()).add(witness)
        candidates = ({value} if value in files else parents.get(value, set()))
        # A Path anchor is not a recursive directory read. Its individual
        # uses, glob/rglob and catalogue paths below supply the actual files.
        if value in parents and value.startswith(("tests/", "assets/")):
            candidates = set()
        if value not in files and ("\0" in value or patterns and any(c in value for c in "*?[")):
            pattern = path_pattern(value) if "\0" in value else value
            candidates = matching_files(pattern)
        for name in candidates:
            if any(under(name, p) for p in forbidden):
                continue
            required[name].add(witness)
            if name == value and recipe(name) and name not in visited:
                pending.append(name)
        return bool(candidates)

    while pending:
        name = pending.popleft()
        if name in visited:
            continue
        visited.add(name)
        required[name].add(name)
        text = read(name).decode("utf-8")
        if name.endswith(".py"):
            tree = ast.parse(text, filename=name)
            ancestors = {child: parent for parent in ast.walk(tree) for child in ast.iter_child_nodes(parent)}
            # Suites must be distinguished by field as well as owner: an
            # if.body assignment is not on the path through if.orelse.
            suites = {stmt: (owner, field, index)
                      for owner in ast.walk(tree) for field, items in ast.iter_fields(owner)
                      if isinstance(items, list) for index, stmt in enumerate(items)
                      if isinstance(stmt, ast.stmt)}
            def scope(node):
                while node in ancestors:
                    node = ancestors[node]
                    if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.Lambda)):
                        return node
                return tree
            env = {"ROOT": {"."}, "__file__": {name}}
            definitions = defaultdict(list)
            loop_targets = {}
            functions = {n.name: n for n in ast.walk(tree) if isinstance(n, ast.FunctionDef)}
            for node in ast.walk(tree):
                if isinstance(node, (ast.Assign, ast.AnnAssign)) and node.value is not None:
                    for target in node.targets if isinstance(node, ast.Assign) else [node.target]:
                        if isinstance(target, ast.Name):
                            definitions[scope(target), target.id].append(node.value)
                elif isinstance(node, ast.For):
                    for target in ast.walk(node.target):
                        if isinstance(target, ast.Name) and isinstance(target.ctx, ast.Store):
                            definitions[scope(target), target.id].append(target)
                            loop_targets[target] = node
            @cache
            def expressions(node):
                choices = definitions.get((scope(node), node.id), definitions.get((tree, node.id), []))
                containers = set()
                parent = node
                while parent in ancestors:
                    parent = ancestors[parent]
                    containers.add(parent)
                consumer_suites = {(owner, field): index for stmt in containers
                                   if stmt in suites for owner, field, index in [suites[stmt]]}
                preceding = [expr for expr in choices if expr not in containers and
                             (expr.lineno, expr.col_offset) < (node.lineno, node.col_offset)
                             and not (expr in loop_targets and
                                      (loop_targets[expr].iter is node or loop_targets[expr].iter in containers))]
                dominating = []
                for expr in preceding:
                    # The target is assigned afresh before each iteration's
                    # body. Its binding participates in the same kill/union
                    # rules as later assignments, not an early-return alias.
                    if expr in loop_targets and (loop_targets[expr], "body") in consumer_suites:
                        dominating.append(expr)
                        continue
                    suite = suites.get(ancestors[expr])
                    if suite and consumer_suites.get(suite[:2], -1) > suite[2]:
                        dominating.append(expr)
                # Only a preceding assignment in an enclosing, identical
                # suite can kill earlier values. Other arms, handlers and
                # possibly empty loop bodies merely add alternatives.
                if dominating:
                    last = max((expr.lineno, expr.col_offset) for expr in dominating)
                    preceding = [expr for expr in preceding if (expr.lineno, expr.col_offset) >= last]
                # A lexically later definition may reach this consumer on a
                # subsequent iteration. Keep these loop back-edge values too.
                loops = {p for p in containers if isinstance(p, (ast.For, ast.AsyncFor, ast.While))
                         and ((p, "body") in consumer_suites or isinstance(p, ast.While)
                              and (p.test is node or p.test in containers))}
                # A dominating assignment executed inside a loop also kills
                # that loop's carried values before this particular consumer.
                for expr in dominating:
                    parent = expr
                    while parent in ancestors:
                        parent = ancestors[parent]
                        loops.discard(parent)
                reaching = list(preceding)
                for expr in choices:
                    if expr in containers or (expr.lineno, expr.col_offset) <= (node.lineno, node.col_offset):
                        continue
                    parent = expr
                    while parent in ancestors:
                        parent = ancestors[parent]
                        if parent in loops:
                            reaching.append(expr)
                            break
                return reaching or choices
            catalogues, evaluating = {}, set()
            resolving, bindings = set(), defaultdict(set)
            loop_bindings = defaultdict(set)
            loop_rows = defaultdict(list)
            value_context = None
            value_cache = {}
            value_caches = {}
            cache_ready = False

            def bound_loop(node):
                child = node
                while child in ancestors:
                    parent = ancestors[child]
                    if isinstance(parent, ast.For) and child is not parent.iter:
                        if any(isinstance(t, ast.Name) and t.id == node.id for t in ast.walk(parent.target)):
                            return parent
                    if isinstance(parent, (ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
                        if child not in parent.generators:
                            for generator in reversed(parent.generators):
                                if any(isinstance(t, ast.Name) and t.id == node.id for t in ast.walk(generator.target)):
                                    return generator
                    if isinstance(parent, (ast.FunctionDef, ast.AsyncFunctionDef, ast.Lambda)):
                        break
                    child = parent
                return None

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
                        return [item for expr in expressions(node) for item in json_values(expr)]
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
                """Union finite loop rows without inventing cross-row paths."""
                nonlocal value_context, value_cache
                if value_context is not None:
                    return expression_value(node)
                loops, child = [], node
                while child in ancestors:
                    parent = ancestors[child]
                    if isinstance(parent, ast.For) and child is not parent.iter:
                        loops.append(parent)
                    elif isinstance(parent, (ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
                        loops.extend(g for g in parent.generators if child is not g.iter)
                    child = parent
                result = set()
                try:
                    rows = [loop_rows[loop] for loop in loops if loop_rows[loop]]
                    for combination in itertools.product(*rows):
                        value_context = {key: choices for row in combination for key, choices in row.items()}
                        context_key = frozenset((loop, target, frozenset(paths))
                                                for (loop, target), paths in value_context.items())
                        value_cache = value_caches.setdefault(context_key, {}) if cache_ready else {}
                        result.update(expression_value(node))
                finally:
                    value_context = None
                return result

            def expression_value(node):
                # Alias graphs share subexpressions, especially across many
                # conditional reassignments. Cache only within one immutable
                # loop-row context; cyclic edges still yield UNKNOWN.
                if node not in value_cache:
                    value_cache[node] = uncached_value(node)
                return value_cache[node]

            def uncached_value(node):
                if isinstance(node, ast.Constant) and isinstance(node.value, str):
                    return {node.value}
                if isinstance(node, ast.Name):
                    if node.id in env:
                        return env[node.id]
                    if node in loop_targets:
                        loop = loop_targets[node]
                        return value_context.get((loop, node.id), loop_bindings[loop, node.id]) or value(loop.iter) or {UNKNOWN}
                    loop = bound_loop(node)
                    if isinstance(loop, ast.comprehension):
                        # An unknown inner loop shadows earlier literal loops
                        # using the same name; retain a wildcard at its uses.
                        return value_context.get((loop, node.id), loop_bindings[loop, node.id]) or value(loop.iter) or {UNKNOWN}
                    key = (scope(node), node.id)
                    if node in resolving:
                        return {UNKNOWN}
                    resolving.add(node)
                    try:
                        # A loop's target shadows comprehension aliases with
                        # the same spelling; its own binding is a definition.
                        aliases = set() if loop is not None else bindings[key]
                        return aliases | {p for expr in expressions(node) for p in value(expr)} or {UNKNOWN}
                    finally:
                        resolving.remove(node)
                if isinstance(node, ast.IfExp):
                    return (value(node.body) or {UNKNOWN}) | (value(node.orelse) or {UNKNOWN})
                if isinstance(node, ast.BoolOp):
                    return {p for expr in node.values for p in (value(expr) or {UNKNOWN})}
                if isinstance(node, (ast.List, ast.Tuple, ast.Set)):
                    return {p for item in node.elts for p in value(item)}
                if isinstance(node, ast.Dict):
                    return {p for item in [*node.keys, *node.values] if item is not None for p in value(item)}
                if isinstance(node, ast.Starred):
                    return value(node.value)
                if isinstance(node, ast.JoinedStr):
                    if any(isinstance(part, ast.Constant) and re.search(r"[\s:]", str(part.value)) for part in node.values):
                        return set()   # diagnostic/command text, not a path expression
                    result = {""}
                    for part in node.values:
                        choices = value(part.value) if isinstance(part, ast.FormattedValue) else value(part)
                        result = {a + b for a in result for b in (choices or {UNKNOWN})}
                        if len(result) > 1024:
                            return {"".join(str(p.value) if isinstance(p, ast.Constant) else UNKNOWN for p in node.values)}
                    return result
                if isinstance(node, ast.BinOp) and isinstance(node.op, (ast.Div, ast.Add)):
                    left, right = value(node.left), value(node.right)
                    if isinstance(node.op, ast.Add):
                        if left or right:
                            left, right = left or {UNKNOWN}, right or {UNKNOWN}
                    if not right:
                        right = {UNKNOWN} if isinstance(node.op, ast.Div) else set()
                    if isinstance(node.op, ast.Div) and not left:
                        left = {UNKNOWN}
                    return {(posixpath.join(a, b) if isinstance(node.op, ast.Div) else a + b)
                            for a in left for b in right}
                if isinstance(node, ast.Call):
                    if isinstance(node.func, ast.Name) and node.func.id == "Path":
                        base = {"."}
                        for arg in node.args:
                            if isinstance(arg, ast.Starred):
                                return {UNKNOWN}  # Unknown segment order cannot be flattened.
                            base = {posixpath.join(a, b) for a in base for b in (value(arg) or {UNKNOWN})}
                        return {posixpath.normpath(path) for path in base}
                    if isinstance(node.func, ast.Name) and node.func.id == "str" and node.args:
                        return value(node.args[0]) or {UNKNOWN}
                    if isinstance(node.func, ast.Attribute):
                        base = value(node.func.value)
                        if node.func.attr in ("resolve", "absolute"):
                            return base
                        if node.func.attr in ("glob", "rglob", "iterdir"):
                            pattern_arg = (node.args[0] if node.args else next(
                                (kw.value for kw in node.keywords if kw.arg == "pattern"), None))
                            if pattern_arg is None and node.func.attr != "iterdir":
                                return {UNKNOWN}
                            patterns = ({"*"} if node.func.attr == "iterdir" else
                                        value(pattern_arg) or {UNKNOWN})
                            # Preserve glob provenance through aliases without
                            # turning every matched .py fixture into a recipe.
                            glob_tokens = str.maketrans({c: "\0" + c for c in "*?["})
                            return {posixpath.join(a, "\0*\0*" if node.func.attr == "rglob" else "",
                                                   b.translate(glob_tokens))
                                    for a in base for b in patterns}
                        if node.func.attr == "joinpath":
                            for arg in node.args:
                                base = {posixpath.join(a, b) for a in base for b in (value(arg) or {UNKNOWN})}
                            return base
                if isinstance(node, ast.Attribute) and node.attr == "parent":
                    return {posixpath.dirname(base) or "." for base in value(node.value)}
                if isinstance(node, ast.Subscript) and isinstance(node.value, ast.Attribute) and node.value.attr == "parents":
                    if isinstance(node.slice, ast.Constant) and isinstance(node.slice.value, int):
                        return {str(PurePosixPath(base).parents[node.slice.value])
                                if node.slice.value < len(PurePosixPath(base).parents) else "."
                                for base in value(node.value.value)}
                if isinstance(node, ast.Subscript):
                    return {item for item in json_values(node) if isinstance(item, str)} or {UNKNOWN}
                if isinstance(node, ast.Constant):
                    return set()  # A non-string literal cannot name an input.
                return {UNKNOWN}

            # Bind finite literal loops, including (notice, source) catalogues.
            # This avoids expanding third_party/{folder}/NOTICE.txt to every
            # byte of every optional third-party package.
            def bind(target, item, loop, row):
                if isinstance(target, ast.Name):
                    row[loop, target.id] = value(item) if isinstance(item, ast.AST) else {item} if isinstance(item, str) else set()
                    if isinstance(loop, ast.comprehension):
                        bindings[scope(target), target.id].update(row[loop, target.id])
                    loop_bindings[loop, target.id].update(row[loop, target.id])
                elif isinstance(target, (ast.Tuple, ast.List)):
                    parts = item.elts if isinstance(item, (ast.Tuple, ast.List)) else item
                    if not isinstance(parts, (tuple, list)) or len(parts) != len(target.elts):
                        parts = [None] * len(target.elts)
                    for child, part in zip(target.elts, parts):
                        bind(child, part, loop, row)
            def literals(node, seen=()):
                if isinstance(node, ast.Name) and node.id not in seen:
                    return [item for expr in expressions(node) for item in literals(expr, (*seen, node.id))]
                if isinstance(node, (ast.Tuple, ast.List, ast.Set)):
                    return node.elts
                if isinstance(node, ast.Dict):
                    return [key for key in node.keys if key is not None]
                if isinstance(node, ast.IfExp):
                    return literals(node.body, seen) + literals(node.orelse, seen)
                try:
                    obj = ast.literal_eval(node)
                    return list(obj) if isinstance(obj, (tuple, list, dict)) else [node]
                except (ValueError, TypeError):
                    # Preserve the unknown alternative as a row. Dropping it
                    # would let another, finite branch excuse its consumers.
                    return [node]
            for node in ast.walk(tree):
                if isinstance(node, (ast.For, ast.comprehension)):
                    for item in literals(node.iter):
                        row = {}
                        bind(node.target, item, node, row)
                        loop_rows[node].append(row)
            cache_ready = True
            generated = {p for node in ast.walk(tree) if isinstance(node, ast.Call)
                         and isinstance(node.func, ast.Attribute) and node.func.attr in ("write_bytes", "write_text")
                         for p in value(node.func.value)}
            import_bases = {".", str(PurePosixPath(name).parent), "scripts"}
            for call in ast.walk(tree):
                if (isinstance(call, ast.Call) and isinstance(call.func, ast.Attribute)
                        and ast.unparse(call.func.value) == "sys.path" and call.func.attr in ("insert", "append")):
                    for arg in call.args:
                        import_bases.update(value(arg))

            def argument_values(arg):
                # Containers belong to the evaluator, so following a name,
                # branch definition or loop target uses exactly the same rules
                # as an inline positional/keyword argument.
                return value(arg)

            def path_expression(node, seen=None):
                """Recognize path provenance even when evaluation is unsupported.

                Ordinary helper data (numbers, diagnostics, decoded bytes) is
                not a path. A path passed through an unknown transformation,
                however, must not disappear merely because it has no binding.
                Explicit file reads below require a binding regardless of this
                helper-argument classification.
                """
                if seen is None:
                    seen = set()
                if node is None or node in seen:
                    return False
                seen.add(node)
                if isinstance(node, ast.Name):
                    if node.id in env:
                        return True
                    if node in loop_targets:
                        return path_expression(loop_targets[node].iter, seen)
                    loop = bound_loop(node)
                    if isinstance(loop, ast.comprehension):
                        return path_expression(loop.iter, seen)
                    return any(path_expression(expr, seen) for expr in expressions(node))
                if isinstance(node, ast.Constant):
                    return isinstance(node.value, str) and (
                        node.value in files or node.value.startswith(("assets/", "tests/", "third_party/")))
                if isinstance(node, ast.JoinedStr) and any(
                        isinstance(part, ast.Constant) and re.search(r"[\s:]", str(part.value)) for part in node.values):
                    return False
                if isinstance(node, ast.IfExp):
                    return path_expression(node.body, seen) or path_expression(node.orelse, seen)
                if isinstance(node, (ast.Compare, ast.UnaryOp)):
                    return False
                if isinstance(node, (ast.ListComp, ast.SetComp, ast.GeneratorExp)):
                    return path_expression(node.elt, seen)
                if isinstance(node, ast.DictComp):
                    return path_expression(node.key, seen) or path_expression(node.value, seen)
                if isinstance(node, ast.Attribute) and node.attr in ("name", "stem", "suffix", "suffixes"):
                    return False  # Filename fragments need an enclosing path anchor.
                if isinstance(node, ast.Call):
                    if isinstance(node.func, ast.Name) and node.func.id == "Path":
                        return True
                    if isinstance(node.func, ast.Attribute) and node.func.attr in (
                            "read_bytes", "read_text", "open", "exists", "is_file", "is_dir", "stat", "lstat"):
                        return False  # These consume paths and produce other data.
                return any(path_expression(child, seen) for child in ast.iter_child_nodes(node))

            def path_values(node, seen=frozenset()):
                """Keep container metadata separate from its path elements."""
                if node in seen:
                    return set()
                seen = seen | {node}
                if isinstance(node, ast.Name) and node.id not in env and node not in loop_targets and bound_loop(node) is None:
                    return {p for expr in expressions(node) for p in path_values(expr, seen)}
                if isinstance(node, (ast.List, ast.Tuple, ast.Set)):
                    return {p for item in node.elts for p in path_values(item, seen)}
                if isinstance(node, ast.Dict):
                    return {p for item in [*node.keys, *node.values] if item is not None for p in path_values(item, seen)}
                if isinstance(node, ast.IfExp):
                    return path_values(node.body, seen) | path_values(node.orelse, seen)
                if isinstance(node, ast.BoolOp):
                    return {p for item in node.values for p in path_values(item, seen)}
                if isinstance(node, ast.Starred):
                    return path_values(node.value, seen)
                return value(node) if path_expression(node) else set()

            for node in ast.walk(tree):
                # TarInfo/ZipInfo name a member of an output archive, rather
                # than an input path on the repository filesystem.
                child = node
                virtual_member = False
                while child in ancestors:
                    parent = ancestors[child]
                    if (isinstance(parent, ast.Call) and isinstance(parent.func, ast.Attribute)
                            and parent.func.attr in ("TarInfo", "ZipInfo") and parent.args
                            and child is parent.args[0]):
                        virtual_member = True
                        break
                    child = parent
                if virtual_member:
                    continue
                if (isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute)
                        and node.func.attr in ("TarInfo", "ZipInfo")):
                    continue
                arguments = (node.elts if isinstance(node, (ast.List, ast.Tuple)) else
                             node.args if isinstance(node, ast.Call) else ())
                choices = [argument_values(arg) for arg in arguments]
                keyword_choices = ([argument_values(keyword.value) for keyword in node.keywords]
                                   if isinstance(node, ast.Call) else [])
                include_flags(choices)
                if isinstance(node, ast.Call):
                    called = node.func.id if isinstance(node.func, ast.Name) else (
                        node.func.attr if isinstance(node.func, ast.Attribute) else "")
                    if called not in ("Path", "str", "joinpath", "resolve", "absolute"):
                        for group in choices + keyword_choices:
                            for path in group:
                                path = posixpath.normpath(path)
                                if path in parents and path.startswith(("assets/", "tests/")):
                                    # A helper consuming a directory may read
                                    # any member; an alias assignment alone may
                                    # not. Preserve that conservative boundary.
                                    add(path + "/**", f"{name}:{node.lineno}", patterns=True)
                    # Check each consumed alternative independently. Discovery
                    # of one existing path must never excuse another missing
                    # input in the same expression (or in an earlier call).
                    paths = set()
                    reads = set()
                    helper_paths = set()
                    read_expressions = []
                    bound_open = (isinstance(node.func, ast.Attribute) and not
                                  (isinstance(node.func.value, ast.Name) and node.func.value.id in
                                   ("io", "tarfile", "gzip", "bz2", "lzma")))
                    if (called in ("read_bytes", "read_text") or called == "open" and bound_open) and isinstance(node.func, ast.Attribute):
                        reads.update(value(node.func.value))
                        read_expressions.append(node.func.value)
                    if called == "open" and not bound_open:
                        if choices:
                            reads.update(choices[0])
                            read_expressions.append(node.args[0])
                        reads.update(p for keyword in node.keywords if keyword.arg in ("file", "filename", "name")
                                     for p in argument_values(keyword.value))
                        read_expressions.extend(keyword.value for keyword in node.keywords
                                                if keyword.arg in ("file", "filename", "name"))
                    paths.update(reads)
                    if called in ("glob", "rglob", "iterdir"):
                        paths.update(value(node))
                    if (called not in ("Path", "str", "joinpath", "resolve", "absolute", "glob", "rglob", "iterdir", "write_bytes", "write_text", "require", "print")
                            and not called.endswith("Error")):
                        paths.update(p for group in choices for p in group)
                        paths.update(p for group in keyword_choices for p in group)
                        helper_paths.update(p for arg in [*node.args, *(kw.value for kw in node.keywords)]
                                            for p in path_values(arg)
                                            if not p.startswith("-"))
                    mode_args = node.args if bound_open else node.args[1:]
                    modes = value(mode_args[0]) if mode_args else set()
                    modes.update(p for keyword in node.keywords if keyword.arg == "mode" for p in value(keyword.value))
                    output_open = called == "open" and modes and all(any(flag in mode for flag in "wax") for mode in modes)
                    if output_open:
                        paths.clear()  # Output creation, not a source read.
                        read_expressions.clear()
                    if unresolved is not None:
                        consumed = list(read_expressions)
                        if called in ("glob", "rglob", "iterdir"):
                            consumed.append(node)
                            if called != "iterdir":
                                consumed.extend(node.args[:1] or [kw.value for kw in node.keywords if kw.arg == "pattern"])
                        if not output_open and called not in ("Path", "str", "joinpath", "resolve", "absolute", "write_bytes", "write_text", "require", "print") and not called.endswith("Error"):
                            consumed.extend(arg for arg in [*node.args, *(kw.value for kw in node.keywords)]
                                            if path_expression(arg))
                        for expr in consumed:
                            resolved = argument_values(expr)
                            if not resolved or any(not p or posixpath.normpath(p).startswith(UNKNOWN) for p in resolved):
                                unresolved.add(f"unresolved build input expression: {ast.unparse(expr)} (recipe {name}:{node.lineno})")
                        reads = {posixpath.normpath(p) for p in reads}
                        helper_paths = {posixpath.normpath(p) for p in helper_paths}
                        for path in map(posixpath.normpath, paths):
                            if path.startswith(UNKNOWN):
                                continue  # Already an unresolved expression, with no repository anchor.
                            if path in reads | helper_paths:
                                add(path, f"{name}:{node.lineno}", rooted=True)
                            explicit_read = (path in reads | helper_paths and path not in ("..", ".git")
                                             and ("/" in path or UNKNOWN not in path)
                                             and not path.startswith(("/", "../", ".git/", "build/", "http:", "https:")))
                            if (not (explicit_read or called in ("glob", "rglob", "iterdir") or path.startswith(("assets/", "tests/", "third_party/")))
                                    or path in files or (path in parents and path not in reads) or path in generated
                                    or any(under(path, f) for f in forbidden)):
                                continue
                            # Only glob helpers interpret literal metacharacters.
                            # Unknown computed fragments enumerate a conservative
                            # tracked-file union, escaping all literal fragments.
                            pattern = (path_pattern(path) if "\0" in path else
                                       path if called in ("glob", "rglob", "iterdir") else None)
                            matches = pattern is not None and matching_files(pattern)
                            if not matches:
                                unresolved.add(f"unresolved build input: {path_pattern(path, False)} (recipe {name}:{node.lineno})")
                parent = ancestors.get(node)
                if isinstance(parent, ast.BinOp) and isinstance(parent.op, (ast.Div, ast.Add)):
                    continue
                if isinstance(node, (ast.BinOp, ast.Call, ast.JoinedStr)):
                    for path in value(node):
                        add(path, f"{name}:{node.lineno}")
                elif isinstance(node, ast.Constant) and not isinstance(parent, ast.JoinedStr) and isinstance(node.value, str) and ("/" in node.value or node.value in files):
                    add(node.value, f"{name}:{node.lineno}")
                elif isinstance(node, (ast.Import, ast.ImportFrom)):
                    modules = ([a.name for a in node.names] if isinstance(node, ast.Import) else
                               [node.module or ""] + [(node.module + "." if node.module else "") + a.name
                                                         for a in node.names if a.name != "*"])
                    bases = import_bases
                    if isinstance(node, ast.ImportFrom) and node.level:
                        base = PurePosixPath(name).parent
                        for _ in range(node.level - 1):
                            base = base.parent
                        bases = {str(base)}
                    # Literal sys.path additions are common in build fixtures.
                    # They supply module search roots, not recursive inputs.
                    for module in modules:
                        path = module.replace(".", "/")
                        for base in bases:
                            for parent in PurePosixPath(path).parents:
                                if str(parent) != ".":
                                    add(posixpath.join(base, str(parent), "__init__.py"), f"{name}:{node.lineno}")
                            for suffix in (".py", "/__init__.py"):
                                add(posixpath.join(base, path + suffix), f"{name}:{node.lineno}")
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
                add(path, name, patterns=True)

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
    # Compiler inputs can include host fixtures outside src/. Follow both
    # quoted and angle includes through the compiler's tracked -I directories.
    c_pending = deque(n for n in required if n.endswith((".c", ".h", ".cc", ".cpp", ".hpp", ".inc")))
    c_seen = set()
    while c_pending:
        name = c_pending.popleft()
        if name in c_seen:
            continue
        c_seen.add(name)
        text = read(name).decode("utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            match = re.match(r'\s*#\s*include\s*[<"]([^>"]+)[>"]', line)
            if not match:
                continue
            for directory in asm_include_dirs | {str(PurePosixPath(name).parent)}:
                path = posixpath.normpath(posixpath.join(directory, match[1]))
                if path in files and not any(under(path, p) for p in forbidden):
                    add(path, f"{name}:{number}")
                    c_pending.append(path)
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
    unresolved = set()
    required = discover(files, read, entries, (*forbidden, *data_roots), downloads, unresolved)
    findings = [f"private/local-only corresponding-source member: {n}"
                for n in sorted(selected) if any(under(n, p) for p in forbidden)]
    findings += [f"private keyring tracked in repository: {n}" for n in sorted(set(files) - set(selected))
                 if any(under(n, p) for p in keyrings)]
    findings += [f"missing build input: {n} (recipe {', '.join(required[n][:3])})"
                 for n in sorted(required.keys() - set(selected))]
    findings += sorted(unresolved)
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
        selected = select(files, read, config, inventory, policy, root)
    return check(files, read, selected, inventory, policy, archives=config.get("archives", {}), root=root)


def select(files, read, config, inventory=None, policy=None, root=Path(".")):
    """Expand conservative source frontiers, with optional recipe selection.

    Discovery is independent of these selection roots, so changing a root
    cannot hide a missing required file from check().
    """
    spec = config["source_tree"]
    selected = {n for n in files if any(under(n, p) if p.endswith("/") else n == p
                                      for p in spec["include"])}
    if spec.get("recipe_inputs"):
        inventory = inventory if inventory is not None else json.loads(read("config/release-sources.json"))
        policy = policy if policy is not None else json.loads(read("config/release-policy.json"))
        forbidden = private_roots(inventory, policy, root=root)
        forbidden += ["third_party/" + n for n, row in inventory.get("vendored", {}).items()
                      if row.get("shipped") == "data" and row.get("source") is None]
        required = discover(files, read, forbidden=forbidden)
        selected.update(n for n in required if any(under(n, p) for p in spec["recipe_inputs"]))
    return selected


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
