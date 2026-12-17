"""Pinned Open Watcom compiler verification and corresponding runtime sources."""
# SPDX-License-Identifier: GPL-2.0-only
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile

# Also support spec_from_file_location(), whose caller need not add scripts/.
SCRIPTS = str(Path(__file__).resolve().parent)
if SCRIPTS not in sys.path:
    sys.path.insert(0, SCRIPTS)
import source_archive
import toolchain_prerequisites as prerequisites

ROOT = Path(__file__).resolve().parents[1]
CONFIG = "config/openwatcom-runtime.json"


def load(root, version):
    spec = json.loads((root / CONFIG).read_text())["versions"][version]
    return spec, json.loads((root / spec["pin"]).read_text())


def verify_installation(directory, root=ROOT):
    """Check every admitted compiler, linker, header and DOS runtime input."""
    pin = json.loads((root / "config/openwatcom-v2.json").read_text())
    for name, row in pin["used_files"].items():
        prerequisites.safe_path(name)
        path = directory / name
        if any(p.is_symlink() for p in (path, *path.parents)) or not prerequisites.matches(path, row):
            raise ValueError(f"Open Watcom 2.0 installation mismatch: {path}")
    env = dict(WATCOM=str(directory), PATH=str(directory / "binl64") + ":/usr/bin:/bin")
    result = subprocess.run([str(directory / "binl64/wcl386")], env=env,
                            stdin=subprocess.DEVNULL, capture_output=True, timeout=15)
    if pin["version_string"] not in (result.stdout + result.stderr).decode(errors="replace").splitlines():
        raise ValueError("Open Watcom 2.0 version string mismatch")
    return pin


def install_snapshot(root=ROOT):
    """The offline rebuild installs verified prerequisite bytes, never host /opt."""
    pin = json.loads((root / "config/openwatcom-v2.json").read_text())
    archive = root / pin["snapshot"]["path"]
    if not prerequisites.matches(archive, pin["snapshot"]):
        raise ValueError(f"Open Watcom 2.0 snapshot size/SHA-256 mismatch: {archive}")
    output = root / "build/tools/openwatcom-v2"
    if output.exists():
        raise ValueError(f"fresh compiler installation required: {output}")
    output.mkdir(parents=True)
    seen = set()
    with tarfile.open(archive, "r|*") as stream:
        for member in stream:
            name = member.name.removeprefix("./")
            if name not in pin["used_files"]:
                continue
            prerequisites.safe_path(name)
            if name in seen or not member.isfile():
                raise ValueError(f"duplicate or non-file compiler member: {name}")
            seen.add(name)
            target = output / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(stream.extractfile(member).read())
            target.chmod(0o755 if name.startswith("binl64/") else 0o644)
    if seen != pin["used_files"].keys():
        raise ValueError("compiler snapshot missing pinned files")
    verify_installation(output, root)
    return output


def audit_link_map(text, version, tools, *, own=(), root=ROOT):
    """Derive libraries from the linker's table and reject unmapped runtimes."""
    spec, _ = load(root, version)
    table = re.search(r"\|\s+Libraries Used\s+\|\r?\n[^\n]*\n\s*\n((?:\S[^\n]*\n)+)", text)
    if not table:
        raise ValueError("runtime link map has no library table")
    libraries = set()
    for name in table.group(1).split():
        if name in own:
            continue
        normalized = re.sub(r"/+", "/", name.replace("\\", "/"))
        prefix = str(tools).replace("\\", "/").rstrip("/") + "/"
        # DOS-hosted compiler fallback mounts the same verified tree at W:.
        if normalized.lower().startswith("w:/"):
            normalized = normalized[3:].lower()
        elif normalized.startswith(prefix):
            normalized = normalized[len(prefix):].lower()
        else:
            raise ValueError(f"foreign runtime library: {name}")
        if normalized not in spec["libraries"]:
            raise ValueError(f"runtime library lacks corresponding sources: {normalized}")
        libraries.add(normalized)
    if not libraries:
        raise ValueError("runtime link map contains no mapped runtime library")
    return dict(version=version, libraries=sorted(libraries),
                source_roots=sorted({p for lib in libraries for p in spec["libraries"][lib]}))


def source_members(root, version):
    spec, pin = load(root, version)
    archive = root / pin["source"]["path"]
    if not prerequisites.matches(archive, pin["source"]):
        raise ValueError(f"Open Watcom {version} source size/SHA-256 mismatch: {archive}")
    roots = set(spec["support_roots"])
    roots.update(p for paths in spec["libraries"].values() for p in paths)
    files, counts = {}, dict.fromkeys(roots, 0)
    prefix = spec["source_prefix"] + "/"
    with tarfile.open(archive, "r|*") as stream:
        for member in stream:
            if not member.name.startswith(prefix):
                continue
            name = member.name[len(prefix):]
            if any(name == p or name.startswith(p + "/") for p in spec.get("excluded_roots", ())):
                continue
            matched = [p for p in roots if name == p or name.startswith(p + "/")]
            if not matched or member.isdir():
                continue
            prerequisites.safe_path(name)
            if not member.isfile() or name in files:
                raise ValueError(f"unsupported or duplicate runtime source member: {name}")
            files[name] = (stream.extractfile(member).read(), bool(member.mode & 0o111))
            for p in matched:
                counts[p] += 1
    if any(n == 0 for n in counts.values()):
        raise ValueError(f"runtime source roots missing: {[p for p, n in counts.items() if not n]}")
    metadata = dict(version=version, source=pin["source"], libraries=spec["libraries"],
                    support_roots=spec["support_roots"],
                    excluded_roots=spec.get("excluded_roots", []),
                    files={n: hashlib.sha256(data).hexdigest() for n, (data, _) in sorted(files.items())})
    files["RUNTIME.json"] = ((json.dumps(metadata, indent=2, sort_keys=True) + "\n").encode(), False)
    return files


def ensure_source_archive(version, root=ROOT):
    """Also accepts the identical pinned subset restored from CD SOURCES."""
    spec, pin = load(root, version)
    row = pin["runtime_archive"]
    output = root / row["path"]
    if output.exists():
        if not prerequisites.matches(output, row):
            raise ValueError(f"Open Watcom {version} runtime archive mismatch: {output}")
        # A mapping edit must not keep accepting an older pinned subset.
        with tarfile.open(output, "r:xz") as archive:
            metadata = json.load(archive.extractfile("RUNTIME.json"))
        for key, expected in (("version", version), ("source", pin["source"]),
                              ("libraries", spec["libraries"]),
                              ("support_roots", spec["support_roots"]),
                              ("excluded_roots", spec.get("excluded_roots", []))):
            if metadata.get(key) != expected:
                raise ValueError(f"runtime archive metadata mismatch: {key}")
        return output
    files = source_members(root, version)
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_suffix(".new")
    try:
        source_archive.write(temporary, ((n, data, executable) for n, (data, executable) in sorted(files.items())),
                             spec["epoch"])
        if not prerequisites.matches(temporary, row):
            raise ValueError(f"Open Watcom {version} generated runtime source archive differs from pin")
        os.replace(temporary, output)
    finally:
        temporary.unlink(missing_ok=True)
    return output


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", action="store_true")
    parser.add_argument("--sources", choices=("1.9", "2.0"))
    args = parser.parse_args()
    if args.install:
        print(install_snapshot())
    if args.sources:
        print(ensure_source_archive(args.sources))
