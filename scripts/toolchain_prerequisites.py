"""Pinned recipient compiler/game imports and separate host-audit downloads."""
# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import json
from pathlib import PurePosixPath
import re
import shutil
import stat

CONFIG = "config/toolchain-prerequisites.json"


def safe_path(name):
    path = PurePosixPath(name)
    if (not name or path.is_absolute() or ".." in path.parts or "\\" in name
            or path.as_posix() != name or path == PurePosixPath(".")):
        raise ValueError(f"unsafe prerequisite path: {name}")
    return path


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def pins(root, *, group="prerequisites"):
    """Resolve one group; only prerequisites participate in recipient rebuilds."""
    config = json.loads((root / CONFIG).read_text())
    if config["schema_version"] != 1 or not config.get(group):
        raise ValueError("unsupported or empty toolchain prerequisite inventory")
    rows = {}
    for spec in config[group]:
        pin = json.loads((root / str(safe_path(spec["pin"]))).read_text())
        for key in spec["key"].split("."):
            pin = pin[key]
        name = str(safe_path(pin["path"]))
        game_path = (name.startswith("third_party/games/") and len(PurePosixPath(name).parts) == 4
                     and spec.get("pin") == "config/game-prerequisites.json")
        if (not (name.startswith("build/downloads/") or game_path) or name in rows
                or type(pin["size"]) is not int or pin["size"] <= 0
                or not re.fullmatch(r"[0-9a-f]{64}", pin["sha256"])
                or not pin["url"].startswith("https://")):
            raise ValueError(f"invalid or duplicate toolchain pin: {name}")
        if game_path:
            record = json.loads((root / str(PurePosixPath(name).parent / "UPSTREAM.json")).read_text())
            if (record["archive"] != PurePosixPath(name).name or
                    any(record[key] != pin[key] for key in ("size", "sha256")) or
                    pin["url"] not in record["sources"]):
                raise ValueError(f"game prerequisite differs from package record: {name}")
        rows[name] = dict(title=spec["title"], path=name, size=pin["size"],
                          sha256=pin["sha256"], url=pin["url"])
    return [rows[name] for name in sorted(rows)]


def matches(path, pin):
    return (path.is_file() and not path.is_symlink() and path.stat().st_size == pin["size"]
            and digest(path) == pin["sha256"])


def stage(tree, directory):
    """Copy only verified downloads; never expose the supplied directory to a child.

    DIR mirrors each pin's repository-relative path, including game archives.
    Validate the entire set before writing; validate copied bytes again so a
    changed download cannot enter the build between checking and copying.
    """
    rows = pins(tree)
    expected = {row["path"]: row for row in rows}
    directories = {str(p) for name in expected for p in PurePosixPath(name).parents}
    if directory.is_symlink() or not directory.is_dir() or directory.resolve() == tree.resolve():
        raise ValueError(f"prerequisites must be a separate real directory: {directory}")
    # Refuse a linked ancestor as well as links within DIR.
    if any(p.is_symlink() for p in (directory.absolute(), *directory.absolute().parents)):
        raise ValueError(f"linked prerequisite directory: {directory}")
    for path in sorted(directory.rglob("*")):
        name = path.relative_to(directory).as_posix()
        mode = path.lstat().st_mode
        if stat.S_ISDIR(mode) and name in directories:
            continue
        if not stat.S_ISREG(mode) or name not in expected:
            raise ValueError(f"undeclared prerequisite: {name}")
    for name, row in expected.items():
        if not matches(directory / name, row):
            raise ValueError(f"missing prerequisite or size/SHA-256 mismatch: {name}")
        target = tree / name
        if any(p.is_symlink() for p in (target, *target.parents)):
            raise ValueError(f"linked prerequisite destination: {name}")
        if target.exists() and not matches(target, row):
            raise ValueError(f"conflicting prerequisite destination: {name}")
    for name, row in expected.items():
        target = tree / name
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.exists():
            with (directory / name).open("rb") as src, target.open("xb") as dst:
                shutil.copyfileobj(src, dst)
        if not matches(target, row):
            target.unlink()
            raise ValueError(f"prerequisite changed while copying: {name}")
    return rows


def readme(root):
    lines = ["CiukiOS corresponding-source rebuild", "",
             "The archives on this CD contain the corresponding sources of the shipped system.",
             "Compiler downloads and original shareware/demo archives are obtained before the",
             "offline rebuild. config/toolchain-prerequisites.json is the single import list.",
             "Create a separate prerequisites directory with exactly these relative paths:", ""]
    for row in pins(root):
        lines += [row["title"], "  " + row["path"], "  " + row["url"],
                  f"  {row['size']} bytes; SHA-256 {row['sha256']}", ""]
    lines += ["Install Linux host tools as documented in ciukios/docs/build-and-run.md.",
              "The rebuild installs Open Watcom 2.0 from the verified snapshot above.",
              "Runtime source subsets for both compiler versions are on this CD.",
              "Extract CIUKIOS.TXZ, then restore its pinned references:",
              "  python3 ciukios/scripts/source_archive.py --restore ciukios --sources /path/to/CD/SOURCES",
              "Use an empty on-disk parent outside ciukios, then run from ciukios:",
              "  mkdir -p ../CiukiOS-release-rebuild",
              "  systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G -- \\",
              "    nice -n 19 python3 scripts/release_rebuild_check.py \\",
              "    --image /path/to/ciukios.img --iso /path/to/ciukios-setup.iso \\",
              "    --prerequisites /path/to/prerequisites \\",
              "    --work-parent ../CiukiOS-release-rebuild \\",
              "    --report build/codex/release-rebuild.json", "",
              "The check refuses undeclared files, links and mismatched pins, stages only",
              "verified bytes and rebuilds without network or developer build caches.",
              "Runtime source and notice obligations remain with the CD, not this directory."]
    return "\n".join(lines) + "\n"
