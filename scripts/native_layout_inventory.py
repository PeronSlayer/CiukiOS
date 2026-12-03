#!/usr/bin/env python3
"""Read-only, deterministic source inventory for fx-nativelayout phase 1.

Run from any directory. Default output groups file:line findings by subsystem;
--format json includes the rules, input digest, exclusions and exact source lines.
This is a conservative lexical audit, not a C/Python parser or a migration tool.
False positives deliberately remain visible, including comments and test fixtures.
SPDX-License-Identifier: GPL-2.0-only
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
SCOPES = ("Makefile", "apps", "src", "sdk", "scripts", "tests", "config", "assets", "patches")
DOC_SCOPES = ("docs/design", "docs/directives", "docs/validation")
SELF = "scripts/native_layout_inventory.py"
CLASSES = "config/native-layout-classes.json"
FOLDERS = "config/native-layout-folders.json"
# Contract inputs are audited by the contract tests, not recursively as source
# hits. In particular a fingerprint manifest must not inventory its own text.
CONTRACT_INPUTS = frozenset((SELF, CLASSES, FOLDERS, "config/native-layout-policy.json",
                             "scripts/native_layout_schema.py"))
# A denylist avoids silently missing extensionless SDK commands, import .def
# files, translated .po paths or a newly introduced textual fixture format.
BINARY_EXTENSIONS = frozenset((".bin", ".png", ".ogg", ".ttf", ".cfn", ".com", ".wav",
                               ".zip", ".ani", ".gz", ".lib", ".pcm", ".bmp", ".jpg",
                               ".jpeg", ".ico", ".a", ".o", ".elf", ".img", ".iso",
                               ".exe", ".dll", ".so", ".bz2", ".xz", ".pdf", ".7z",
                               ".mp3", ".flac", ".webp", ".gif", ".otf", ".tar",
                               ".woff", ".woff2", ".mo"))
# Search source spellings directly: /, \, \\, and JSON/Python escaped paths
# all contain a separator run. Do not decode escapes (which changes offsets).
RULE_TEXT = (
    ("windows-path", r"(?:[a-z]:)?[/\\]+(?:windows|winnt)(?=$|[/\\\s\"'.,;)])|[\"'](?:windows|winnt)[\"']"),
    ("native-system-path", r"(?:[a-z]:)?[/\\]+(?:system|programs|program files|ciukios|games|tmp)(?=$|[/\\\s\"'.,;)])"),
    ("documents-alias", r"(?:[a-z]:)?[/\\]+(?:my )?documents\b|\b(?:profile_home|profile_child|home_directory)\b"),
    ("layout-component", r"\b(?:profiles|start[ _]menu|desktop|command(?:\.com)?)\b"),
    ("profile-number", r"u%[0-9.*]*[xud]|\bu[0-9a-f]{8}\b|u\{[^}\n]*(?:08x|uid)[^}\n]*\}|/u<[^>]+>"),
    ("profile-folders", r"\b(?:appdata|application data|local settings|favorites|recent|sendto|templates|startup|pictures|music|temporary internet files|cookies|nethood|printhood)\b"),
    ("environment", r"\b(?:userprofile|allusersprofile|windir|winbootdir|systemroot|comspec|homedrive|homepath|ciuki_profile\w*|ciuki_settings|tmpdir)\b|[\"'](?:home|path|temp|tmp)="),
    ("shell-folder-api", r"\b(?:csidl_\w+|folderid_\w+|shget\w*folder\w*|shset\w*folder\w*|get(?:windows|system|temp|shortpath|longpath)directory\w*|get(?:short|long)pathname\w*)\b|\b(?:user shell folders|shell folders|knownfolders?)\b"),
    ("windows-format", r"\b(?:win\.ini|system\.ini|wininit\.(?:ini|bak)|user\.(?:dat|crg)|system\.(?:dat|crg)|inifilemapping)\b"),
    ("owner-policy", r"\b(?:policy_(?:public|root|program|secret|sealed|profiles?|shared|rules)|owner_profile_path|acct_profile_root_valid|owner_vfs_reserved|profile_template|credential_environment|boot_input|node_named)\b"),
    ("profile-assumption", r"\b(?:profile\w*_(?:root|path|folder|settings|temp|valid)\w*|users_profile|wr_select_profile|wr_profile_select|acct_name_valid|acct_reserved_name)\b|\b(?:profile|root|path)\s*\[\s*(?:64|96|112)\s*\]"),
    ("update-setup-link", r"\b(?:sfc_include|sfc_list_text|update_path_allowed|update_dir|update_rollback_dir|setup_components|shell_links|ciuki_shell_link\w*)\b|\.lnk\b"),
)
RULES = tuple((name, re.compile(pattern, re.IGNORECASE)) for name, pattern in RULE_TEXT)


def subsystem(path):
    """One bucket per line; tests and historical/upstream references stay distinct."""
    if path.startswith("docs/"):
        return "documentation"
    if path.startswith(("legacy/", "src/com/")) or path == "src/boot/floppy_stage1.asm":
        return "historical-reference"
    if path.startswith("tests/host/win32/wine_specs/"):
        return "upstream-reference"
    if path.startswith("tests/"):
        parts = path.split("/")
        lane = parts[2] if len(parts) > 3 else "general"
        return "tests/" + lane
    if path.startswith(("apps/accounts/", "apps/logon/", "apps/logon-ui/", "apps/registry/")):
        return "accounts-logon-registry"
    if path.startswith("apps/setup/") or path == "scripts/setup_components.py":
        return "setup"
    if path.startswith("apps/update/") or path in ("scripts/make_update.py", "scripts/update_pc.py"):
        return "update-packages"
    if path.startswith("scripts/test/"):
        return "test-runner"
    if path.startswith(("sdk/win16/", "apps/w16")):
        return "win16"
    if path.startswith(("sdk/win32/", "apps/w32srv/")):
        return "win32"
    if path.startswith("src/kernel/vm/"):
        return "dos-vm"
    if path.startswith(("src/kernel/fs/", "src/kernel/proc/")) and any(
            word in Path(path).name for word in ("security", "owner", "policy", "spawn", "sysvc")):
        return "kernel-security-owner"
    if path.startswith("src/kernel/fs/update"):
        return "update-packages"
    if path.startswith("src/kernel/"):
        return "kernel-storage-boot-drivers"
    if path.startswith("src/boot/"):
        return "boot-loader"
    if path.startswith(("apps/desktop/", "apps/files/", "apps/dialogs/", "apps/terminal/")):
        return "native-shell"
    if path.startswith("apps/"):
        return "native-apps-services"
    if path.startswith("sdk/"):
        return "native-sdk-ports"
    if path.startswith(("config/", "assets/")):
        return "configuration-assets"
    if path.startswith("patches/"):
        return "upstream-patches"
    return "build-host-tools"


def source_paths(root, include_docs=False):
    """Git supplies only maintained/unignored files; never walk build or private media.

    Include untracked sources so the tool also works before the lead stages a lane.
    No git writes, network, image access, subprocess shell or generated cache.
    """
    scopes = SCOPES + (DOC_SCOPES if include_docs else ())
    result = subprocess.run(["git", "-C", str(root), "ls-files", "--cached", "--others",
                             "--exclude-standard", "-z", "--", *scopes],
                            check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    deleted = subprocess.run(["git", "-C", str(root), "ls-files", "--deleted", "-z", "--", *scopes],
                             check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    removed = set(deleted.stdout.split(b"\0"))
    return sorted(set(item.decode("utf-8", errors="strict") for item in result.stdout.split(b"\0")
                      if item and item not in removed))


def inventory(root, paths):
    findings, excluded = [], []
    digest = hashlib.sha256()
    scanned = 0
    for path in sorted(set(paths)):
        relative = Path(path)
        if relative.is_absolute() or ".." in relative.parts:
            raise ValueError(f"non-relative input: {path}")
        if path in CONTRACT_INPUTS:
            excluded.append({"path": path, "reason": "inventory/schema definitions or classified contract input"})
            continue
        if relative.suffix.lower() in BINARY_EXTENSIONS:
            excluded.append({"path": path, "reason": "opaque binary extension"})
            continue
        filename = root / path
        # No symlink, including a directory component, may expose data outside
        # the requested tree or turn the inventory into a private-media scan.
        if any((root / Path(*relative.parts[:i])).is_symlink() for i in range(1, len(relative.parts) + 1)):
            excluded.append({"path": path, "reason": "symlink"})
            continue
        data = filename.read_bytes()  # Fail visibly on missing/unreadable sources.
        if b"\0" in data:
            excluded.append({"path": path, "reason": "binary content"})
            continue
        digest.update(path.encode("utf-8") + b"\0" + hashlib.sha256(data).digest())
        scanned += 1
        # Latin-1 preserves historical source text rather than silently skipping it.
        try:
            source = data.decode("utf-8")
        except UnicodeDecodeError:
            source = data.decode("latin-1")
        for number, line in enumerate(source.splitlines(), 1):
            tags = [name for name, pattern in RULES if pattern.search(line)]
            if tags:
                findings.append({"subsystem": subsystem(path), "path": path, "line": number,
                                 "tags": tags, "text": line})
    findings.sort(key=lambda row: (row["subsystem"], row["path"], row["line"]))
    groups = sorted({row["subsystem"] for row in findings})
    counts = [{"subsystem": group, "lines": sum(row["subsystem"] == group for row in findings),
               "files": len({row["path"] for row in findings if row["subsystem"] == group})} for group in groups]
    tag_counts = Counter(tag for row in findings for tag in row["tags"])
    return {"schema": 1, "count_unit": "one source line, with all matching tags (not one defect)",
            "input_sha256": digest.hexdigest(), "scanned_files": scanned,
            "scope": list(SCOPES), "optional_documentation_scope": list(DOC_SCOPES),
            "rules": dict(RULE_TEXT), "counts": counts, "tag_counts": dict(sorted(tag_counts.items())),
            "total_lines": len(findings), "excluded": excluded, "findings": findings}


def render_text(result, summary_only=False):
    lines = ["Native layout lexical inventory (file:line; review candidates, not defects)",
             f"Inputs: {result['scanned_files']} text files; sha256={result['input_sha256']}"]
    for count in result["counts"]:
        group = count["subsystem"]
        lines.append(f"\n[{group}] {count['lines']} lines in {count['files']} files")
        if not summary_only:
            for row in result["findings"]:
                if row["subsystem"] == group:
                    # Keep nonprinting source bytes from controlling a terminal.
                    source = "".join(c if c.isprintable() or c == "\t" else repr(c)[1:-1] for c in row["text"])
                    decision = row.get("classification")
                    label = (f" {decision['action']}:{','.join(decision['folders'])}" if decision else "")
                    lines.append(f"{row['path']}:{row['line']}: [{','.join(row['tags'])}]{label} {source}")
    lines.append(f"\nTotal: {result['total_lines']} matching lines; {len(result['excluded'])} excluded inputs")
    if "classification" in result:
        c = result["classification"]
        lines.append(f"Classes: {json.dumps(c['counts'], sort_keys=True)}; "
                     f"unclassified={len(c['unclassified'])}; stale={len(c['stale'])}")
    return "\n".join(lines) + "\n"


def source_hit(row):
    return not (row["subsystem"].startswith("tests/") or row["subsystem"] in
                ("historical-reference", "upstream-reference", "documentation"))


def fingerprint(row):
    # Line numbers are evidence, not identity: adding an unrelated line must
    # not require reapproving every later finding. Tags bind the rule coverage.
    return hashlib.sha256(json.dumps([row["text"], row["tags"]], ensure_ascii=True,
                                    separators=(",", ":")).encode("ascii")).hexdigest()


def classify(result, manifest, folder_keys):
    """Join an explicit reviewed snapshot. No catch-all or auto-accept rule.

    A new/edited hit, extra occurrence, removed hit, or malformed classification
    fails the gate. Recorded line numbers are advisory for shifted source.
    """
    if manifest.get("schema") != 1 or set(manifest) != {"schema", "basis", "files"}:
        raise ValueError("unsupported classification schema")
    decisions, remaining = {}, Counter()
    for path, groups in manifest["files"].items():
        for group in groups:
            if set(group) != {"action", "folders", "reason", "hits"}:
                raise ValueError(f"malformed classification: {path}")
            if group["action"] not in ("move", "view", "retain", "reference"):
                raise ValueError(f"unknown action: {path}")
            if not group["reason"] or not group["folders"] or not set(group["folders"]) <= folder_keys:
                raise ValueError(f"missing reason/unknown folder ID: {path}")
            for digest, lines in group["hits"]:
                key = (path, digest)
                if key in decisions or not re.fullmatch(r"[0-9a-f]{64}", digest) or not lines or any(type(n) is not int or n < 1 for n in lines):
                    raise ValueError(f"duplicate/malformed classified hit: {path}")
                decisions[key] = {k: group[k] for k in ("action", "folders", "reason")}
                remaining[key] = len(lines)
    missing = []
    counts = Counter()
    for row in result["findings"]:
        if not source_hit(row):
            continue
        key = (row["path"], fingerprint(row))
        if remaining[key] <= 0:
            missing.append(f"{row['path']}:{row['line']}")
            continue
        remaining[key] -= 1
        row["classification"] = decisions[key]
        counts[decisions[key]["action"]] += 1
    stale = [f"{path}:{digest[:12]} ({n})" for (path, digest), n in sorted(remaining.items()) if n]
    result["classification"] = {"counts": dict(sorted(counts.items())), "unclassified": missing, "stale": stale}
    return not missing and not stale


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT, help="repository root (default: this script's worktree)")
    parser.add_argument("--include-docs", action="store_true", help="also audit maintained design/directive/validation text")
    parser.add_argument("--format", choices=("text", "json"), default="text")
    parser.add_argument("--summary", action="store_true", help="text counts only; JSON retains full evidence")
    parser.add_argument("--check-classes", action="store_true", help="fail on unclassified or stale source hits")
    args = parser.parse_args(argv)
    try:
        root = args.root.resolve()
        # A lane that retires a file leaves it in the index until the lead stages the removal:
        # the command-line scan covers the files that exist (explicit inputs still must).
        result = inventory(root, [p for p in source_paths(root, args.include_docs) if (Path(root) / p).is_file()])
        classified = classify(result, json.loads((root / CLASSES).read_text()),
                              {row["key"] for row in json.loads((root / FOLDERS).read_text())["folders"]})
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"native layout inventory: {error}", file=sys.stderr)
        return 1
    result["include_docs"] = args.include_docs
    print(json.dumps(result, ensure_ascii=True, indent=2, sort_keys=True) if args.format == "json"
          else render_text(result, args.summary), end="\n" if args.format == "json" else "")
    if args.check_classes and not classified:
        print("native layout classification failed: " + json.dumps(result["classification"], sort_keys=True), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
