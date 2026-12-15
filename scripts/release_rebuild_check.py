#!/usr/bin/env python3
"""Rebuild the CD's corresponding source offline; retain hash-bound evidence.

Run outside the checkout in a capped user scope. No build cache, developer
checkout, reference binary or network is exposed to the child. System tools
under /usr are prerequisites; Open Watcom is installed from its verified snapshot.
Declared toolchain downloads are verified and staged with --prerequisites.
All differences fail, even when their cause can be classified.
"""
# SPDX-License-Identifier: GPL-2.0-only
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import struct
import subprocess
import tarfile
import tempfile

import source_archive
import toolchain_prerequisites

ROOT = Path(__file__).resolve().parents[1]
COMMAND = ["make", "--no-print-directory", "-j1", "CAP=", "build-full"]
DOS_COMMAND = ["bash", "tests/host/dos/run_unified_file.sh"]
VERIFY_DOS = ["python3", "-c", "import sys; sys.path.insert(0, 'scripts'); "
              "import unified_dos; unified_dos.fork_guest_files()"]
BUILD_COMMANDS = [DOS_COMMAND, VERIFY_DOS, COMMAND]
ISOLATION = "bubblewrap-empty-root-no-network-pinned-prerequisites-v4"
# Deliberately narrow: a changed date is diagnostic evidence, never a waiver.
DATE = re.compile(rb"\b(?:19|20)[0-9]{2}-[0-9]{2}-[0-9]{2}(?:[T ][0-9]{2}:[0-9]{2}:[0-9]{2}(?:Z|[+-][0-9]{2}:[0-9]{2})?)?\b")
PATH = re.compile(rb"/(?:home|tmp|build|work)/[^\s\x00\"']+")


def sha256(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def relative(name):
    path = PurePosixPath(name)
    if not name or path.is_absolute() or ".." in path.parts or "\\" in name or path == PurePosixPath("."):
        raise ValueError(f"unsafe archive/output path: {name}")
    return path


def command(args, *, cwd=None, input=None):
    result = subprocess.run([str(a) for a in args], cwd=cwd, input=input,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode:
        raise ValueError(f"command failed ({result.returncode}): {args!r}\n"
                         + result.stderr.decode(errors="replace"))
    return result.stdout


def extract_source(archive, destination):
    """Only regular files/directories, with no path escapes or duplicates."""
    seen = set()
    with tarfile.open(archive, "r|*") as stream:
        for member in stream:
            name = relative(member.name)
            if name in seen:
                raise ValueError(f"duplicate source member: {name}")
            seen.add(name)
            target = destination / str(name)
            if member.isdir():
                target.mkdir(parents=True, exist_ok=True)
            elif member.isfile():
                target.parent.mkdir(parents=True, exist_ok=True)
                with stream.extractfile(member) as src, target.open("xb") as dst:
                    shutil.copyfileobj(src, dst)
                target.chmod(0o755 if member.mode & 0o111 else 0o644)
            else:
                raise ValueError(f"unsupported source member type: {name}")


def prepare_sources(sources, destination, archives):
    """Use CD bytes only, including pin references and produced DOS sources."""
    extract_source(sources / "CIUKIOS.TXZ", destination)
    tree = destination / "ciukios"
    for path in destination.rglob("*"):
        parts = path.relative_to(destination).parts
        if parts[0] != "ciukios" or (len(parts) > 1 and parts[1] in (".git", "build")):
            raise ValueError(f"non-source/cache member in primary archive: {path}")
    indexed = {p.relative_to(tree).as_posix() for p in tree.rglob("*") if p.is_file()}
    indexed.discard("config/source-archive-references.json")
    config = json.loads((tree / "config/cd-components.json").read_text())
    # Check every archive in the CD manifest, not just ones currently consumed.
    for name, row in archives.items():
        relative(name)
        if "/" in name or sha256(sources / name) != row["sha256"]:
            raise ValueError(f"CD source hash mismatch: {name}")
    if (tree / "config/source-archive-references.json").exists():
        references = json.loads((tree / "config/source-archive-references.json").read_text())
        indexed.update(references["files"])
        source_archive.restore(tree, sources)
    for name in sorted(archives):
        spec = config["archives"][name]
        if spec["kind"] == "pinned":
            pin = json.loads((tree / str(relative(spec["pin"]))).read_text())
            for key in spec["key"].split("."):
                pin = pin[key]
            if sha256(sources / name) != pin:
                raise ValueError(f"source pin mismatch: {name}")
            target = tree / str(relative(spec["file"]))
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists() and sha256(target) != pin:
                raise ValueError(f"conflicting pinned source: {target}")
            shutil.copyfile(sources / name, target)
        elif spec["kind"] == "produced":
            if name != "UNIDOS.TXZ":
                raise ValueError(f"undocumented produced-source restoration: {name}")
            # UNIDOS documents two restoration roots. Preserve the canonical
            # source tree when its configuration supersedes a bundle's copy.
            bundle = destination / "produced" / name
            bundle.mkdir(parents=True)
            extract_source(sources / name, bundle)
            for prefix, root in (("ciukios", tree), ("upstream", tree / "third_party/freedos/unified")):
                for src in sorted((bundle / prefix).rglob("*")):
                    if src.is_file():
                        target = root / src.relative_to(bundle / prefix)
                        if not target.exists():
                            target.parent.mkdir(parents=True, exist_ok=True)
                            shutil.copyfile(src, target)
        elif spec["kind"] != "source-tree":
            raise ValueError(f"unknown source archive kind: {name}")
    # Keep restored upstream archives available to recipes, but only index
    # original source members. Otherwise the rebuilt source tarball would
    # accidentally include newly restored downloads or produced-source files.
    index = tree / "build/rebuild-index.json"
    index.parent.mkdir(parents=True, exist_ok=True)
    index.write_text(json.dumps(sorted(indexed)) + "\n")
    return tree


def sandbox_command(tree, args, epoch, *, provenance=None):
    """No bind of /, /home, /tmp, the reference artifacts, or host /build."""
    result = ["bwrap", "--unshare-all", "--die-with-parent", "--new-session", "--cap-drop", "ALL",
              "--clearenv", "--proc", "/proc", "--dev", "/dev", "--tmpfs", "/tmp"]
    for name in ("/usr", "/bin", "/sbin", "/lib", "/lib64"):
        if Path(name).exists():
            result += ["--ro-bind", name, name]
    # Only loader configuration is needed from /etc, never host credentials.
    result += ["--dir", "/etc"]
    if Path("/etc/ld.so.cache").exists():
        result += ["--ro-bind", "/etc/ld.so.cache", "/etc/ld.so.cache"]
    result += ["--bind", str(tree), "/build", "--chdir", "/build"]
    env = {"PATH": "/usr/bin:/bin:/usr/sbin:/sbin", "HOME": "/tmp/home", "TZ": "UTC", "LC_ALL": "C",
           "SOURCE_DATE_EPOCH": str(epoch), "PYTHONHASHSEED": "0", "CIUKI_PRIVATE_PAYLOADS": "none",
           "PYTHONDONTWRITEBYTECODE": "1", "CIUKI_WATCOM_ROOT": "/build/build/tools/openwatcom-v2", "TMPDIR": "/build/build/tmp", "GIT_CONFIG_NOSYSTEM": "1"}
    if provenance:
        env.update(CIUKI_REBUILD_REVISION=provenance["revision"], CIUKI_REBUILD_NUMBER=str(provenance["number"]))
    for key, value in env.items():
        result += ["--setenv", key, value]
    return result + ["--", *args]


def fresh_build_findings(tree):
    """Only CD-restored, verified archive bytes may seed the build directory.

    This runs before any timestamp writes or child commands. In particular,
    a qualification record cannot substitute for executing the DOS recipe.
    """
    findings = []
    for path in tree.rglob("*"):
        if path.is_symlink() or path.relative_to(tree).parts[0] == ".git":
            findings.append({"file": path.relative_to(tree).as_posix(), "cause": "missing input",
                             "detail": "fresh source tree required; links and Git caches are refused"})
    if findings:
        return findings
    config = json.loads((tree / "config/cd-components.json").read_text())
    allowed = {"build/rebuild-index.json"}
    for spec in config["archives"].values():
        if spec["kind"] != "pinned":
            continue
        name = str(relative(spec["file"]))
        if not name.startswith("build/"):
            continue
        pin = json.loads((tree / str(relative(spec["pin"]))).read_text())
        for key in spec["key"].split("."):
            pin = pin[key]
        path = tree / name
        if path.is_file() and sha256(path) == pin:
            allowed.add(name)
        else:
            findings.append({"file": name, "cause": "missing input",
                             "detail": "missing or changed CD-restored pinned archive"})
    try:
        tool_pins = toolchain_prerequisites.pins(tree)
    except FileNotFoundError:
        # Configuration absence is named by the qualification prerequisite
        # step. It cannot authorize any additional build-directory files.
        tool_pins = []
    for pin in tool_pins:
        # Absence is diagnosed by the prerequisite step with the exact path.
        # Presence never admits a compiled tool tree or qualification record.
        if toolchain_prerequisites.matches(tree / pin["path"], pin):
            allowed.add(pin["path"])
    directories = {str(p) for name in allowed for p in PurePosixPath(name).parents}
    for path in (tree / "build").rglob("*"):
        name = path.relative_to(tree).as_posix()
        if name not in (directories if path.is_dir() else allowed):
            findings.append({"file": name, "cause": "missing input",
                             "detail": "unexpected build cache; only pinned CD archives, declared toolchain downloads "
                             "and source index allowed"})
    return findings


def dos_prerequisite_findings(tree):
    """Name every unavailable offline tool input; never borrow host downloads."""
    findings = []
    for pin in toolchain_prerequisites.pins(tree):
        name = pin["path"]
        if not toolchain_prerequisites.matches(tree / name, pin):
            findings.append({"file": name, "cause": "missing input",
                             "detail": "missing or changed pinned toolchain prerequisite; supply "
                             "--prerequisites DIR using " + toolchain_prerequisites.CONFIG})
    return findings


def run_build(tree, epoch, log, *, provenance=None):
    for step, inspect in (("fresh build directory", fresh_build_findings),
                          ("DOS qualification prerequisites", dos_prerequisite_findings)):
        try:
            findings = inspect(tree)
        except (OSError, ValueError, KeyError, TypeError) as error:
            path = getattr(error, "filename", None)
            findings = [{"file": str(path) if path else "config", "cause": "missing input",
                         "detail": str(error)}]
        if findings:
            error = dict(findings[0], step=step, command=DOS_COMMAND, missing_inputs=findings)
            with log.open("ab") as stream:
                stream.write((json.dumps(error) + "\n").encode())
            return error
    for path in tree.rglob("*"):
        os.utime(path, (epoch, epoch))
    (tree / "build/tmp").mkdir(parents=True)
    # An index is sufficient for source enumeration, without fabricating a
    # history or copying the developer's .git. Original build identity comes
    # from the release manifests via explicit recipient rebuild variables.
    initialize = r'''import json, pathlib, subprocess
root = pathlib.Path('.')
files = [pathlib.Path(p) for p in json.loads(pathlib.Path('build/rebuild-index.json').read_text())]
subprocess.run(['git', 'init', '-q'], check=True)
rows = []
for path in files:
    oid = subprocess.check_output(['git', 'hash-object', '-w', '--', str(path)]).strip()
    mode = b'100755' if path.stat().st_mode & 0o111 else b'100644'
    rows.append(mode + b' ' + oid + b'\t' + str(path).encode() + b'\0')
subprocess.run(['git', 'update-index', '-z', '--index-info'], input=b''.join(rows), check=True)
'''
    # Verify the original checkout and its caches are inaccessible from the
    # empty mount namespace, without mounting them even read-only.
    probe = ("import os; " + "; ".join(
        f"assert not os.access({str(path)!r}, os.R_OK), 'developer tree exposed'"
        for path in (ROOT, ROOT / "build")))
    commands = [("isolation", ["python3", "-c", probe]),
                ("source index", ["python3", "-c", initialize]),
                ("Open Watcom 2.0 installation", ["python3", "scripts/openwatcom_runtime.py", "--install"]),
                ("DOS qualification", DOS_COMMAND), ("DOS qualification outputs", VERIFY_DOS),
                ("canonical build", COMMAND)]
    for step, args in commands:
        with log.open("ab") as stream:
            stream.write((repr(args) + "\n").encode())
            result = subprocess.run(sandbox_command(tree, args, epoch, provenance=provenance),
                                    stdout=stream, stderr=subprocess.STDOUT)
        if result.returncode:
            detail = log.read_text(errors="replace")[-16000:]
            missing = re.search(r"No such file or directory: ['\"]([^'\"]+)|"
                                r"fatal error: ['\"]([^'\"]+)['\"] file not found|"
                                r"No rule to make target ['`]([^'`]+)", detail)
            path = next((p for p in missing.groups() if p), "build") if missing else "build"
            return {"file": path, "cause": "missing input", "command": args, "step": step,
                    "returncode": result.returncode, "detail": detail}
    return None


def classify(left, right):
    """Diagnostic classes never change comparison success."""
    if DATE.search(left) and DATE.sub(b"<date>", left) == DATE.sub(b"<date>", right):
        return "timestamp"
    if PATH.search(left) and PATH.sub(b"<path>", left) == PATH.sub(b"<path>", right):
        return "path embedded"
    # PE/COFF TimeDateStamp is a four-byte field at PE header offset 8.
    if len(left) == len(right) and left[:2] == right[:2] == b"MZ" and len(left) >= 64:
        pe = struct.unpack_from("<I", left, 60)[0]
        if pe + 12 <= len(left) and left[pe:pe + 4] == right[pe:pe + 4] == b"PE\0\0":
            if left[:pe + 8] == right[:pe + 8] and left[pe + 12:] == right[pe + 12:]:
                return "timestamp"
    return "other"


def inventory(directory):
    result = {}
    for path in sorted(directory.rglob("*")):
        if path.is_symlink():
            raise ValueError(f"linked output refused: {path}")
        if path.is_file():
            name = path.relative_to(directory).as_posix().casefold()
            if name in result:
                raise ValueError(f"duplicate output path: {name}")
            result[name] = path
    return result


def compare(expected, actual, scope):
    before, after = inventory(expected), inventory(actual)
    differences, checked = [], 0
    for name in sorted(before.keys() | after.keys()):
        row = {"file": scope + ":/" + name}
        if name not in before or name not in after:
            row.update(cause="missing input" if name not in after else "other",
                       detail="missing rebuilt file" if name not in after else "extra rebuilt file")
        else:
            checked += 1
            old, new = sha256(before[name]), sha256(after[name])
            if old == new:
                continue
            row.update(expected_sha256=old, actual_sha256=new, cause="other")
            # Bound diagnostic memory. Large files still get a hash difference.
            if max(before[name].stat().st_size, after[name].stat().st_size) <= 16 * 1024 * 1024:
                row["cause"] = classify(before[name].read_bytes(), after[name].read_bytes())
        differences.append(row)
    return {"scope": scope, "checked": checked, "differences": differences}


def extract_iso(iso, target):
    command(["xorriso", "-osirrox", "on", "-indev", iso, "-extract", "/", target])
    # Validate before trusting any extracted source path.
    inventory(target)


def extract_fat(image, target):
    with image.open("rb") as stream:
        mbr = stream.read(512)
    if len(mbr) != 512 or mbr[510:] != b"\x55\xaa":
        raise ValueError(f"missing FAT disk signature: {image}")
    offset = struct.unpack_from("<I", mbr, 454)[0] * 512
    volume = str(image) + "@@" + str(offset)
    listing = command(["mdir", "-i", volume, "-a", "-/", "-b", "::/"]).decode()
    target.mkdir()
    seen = set()
    for line in listing.splitlines():
        if not line.startswith("::/"):
            raise ValueError(f"unrecognized FAT listing: {line}")
        if line.endswith("/"):
            continue
        name = str(relative(line[3:]))
        if name.casefold() in seen:
            raise ValueError(f"duplicate FAT file: {name}")
        seen.add(name.casefold())
        output = target / name
        output.parent.mkdir(parents=True, exist_ok=True)
        command(["mcopy", "-i", volume, "::/" + name, output])


def synthetic_check(archive, expected, destination, epoch, runner=run_build):
    """Small host fixture boundary; the production CLI has no isolation bypass."""
    extract_source(archive, destination)
    tree = destination / "ciukios"
    error = runner(tree, epoch, destination / "build.log")
    if error:
        return {"passed": False, "differences": [error]}
    result = compare(expected, tree / "output", "fixture")
    return {"passed": not result["differences"], **result}


def check(image, iso, work_parent, log, *, prerequisites=None):
    work_parent = work_parent.resolve()
    if (work_parent.is_relative_to(ROOT) or ROOT.is_relative_to(work_parent)
            or work_parent.is_relative_to(Path("/tmp")) or work_parent.is_relative_to(Path("/dev/shm"))):
        raise ValueError("work parent must be on disk, outside and separate from the checkout")
    if not work_parent.is_dir():
        raise ValueError(f"missing work parent: {work_parent}")
    result = {"schema_version": 1, "passed": False, "isolation": ISOLATION, "command": COMMAND,
              "build_commands": BUILD_COMMANDS,
              "inputs": {"image_sha256": sha256(image), "iso_sha256": sha256(iso)},
              "comparisons": [], "differences": []}
    with tempfile.TemporaryDirectory(prefix="ciuki-release-rebuild-", dir=work_parent) as temp:
        work = Path(temp)
        try:
            expected_iso = work / "expected-iso"
            extract_iso(iso, expected_iso)
            cd = json.loads((expected_iso / "CDMANIFE.JSN").read_text())
            if cd["build"]["disk_image_sha256"] != result["inputs"]["image_sha256"]:
                raise ValueError("CD belongs to another disk image")
            tree = prepare_sources(expected_iso / "SOURCES", work / "source", cd["archives"])
            if prerequisites is not None:
                result["prerequisites"] = toolchain_prerequisites.stage(tree, prerequisites)
            else:
                result["prerequisites"] = toolchain_prerequisites.pins(tree)
            epoch = cd["build"]["build_epoch"]
            result["source_date_epoch"] = epoch
            # Version metadata is deterministic source identity, not a binary
            # input. The original source commit remains recorded in evidence.
            revision = cd["build"]["git_revision"]
            result["source_commit"] = revision
            # New CDs carry this source identity alongside their build epoch.
            # Earlier CDs cannot prove an absent build number; fail closed.
            if "build_number" not in cd["build"]:
                raise ValueError("missing input: CD build_number (rebuild the canonical CD first)")
            number = cd["build"].get("build_number", 0)
            error = run_build(tree, epoch, log, provenance={"revision": revision, "number": number})
            if error:
                result["differences"].append(error)
            else:
                actual_iso = work / "rebuilt-iso"
                extract_iso(tree / "build/f0/ciukios-setup.iso", actual_iso)
                pairs = [("disk", image, tree / "build/f0/ciukios.img"),
                         ("setup", expected_iso / "CIUKBOOT.IMG", actual_iso / "CIUKBOOT.IMG")]
                for scope, old, new in pairs:
                    before, after = work / (scope + "-before"), work / (scope + "-after")
                    extract_fat(old, before)
                    extract_fat(new, after)
                    row = compare(before, after, scope)
                    result["comparisons"].append(row)
                result["comparisons"].append(compare(expected_iso, actual_iso, "iso"))
                result["differences"] = [d for row in result["comparisons"] for d in row["differences"]]
                if any(not row["checked"] for row in result["comparisons"]):
                    result["differences"].append({"file": "rebuild", "cause": "missing input",
                                                  "detail": "empty output comparison"})
                result["passed"] = not result["differences"]
            if result["inputs"] != {"image_sha256": sha256(image), "iso_sha256": sha256(iso)}:
                raise ValueError("release artifacts changed during rebuild")
        except (OSError, ValueError, KeyError, tarfile.TarError) as error:
            result["passed"] = False
            result["differences"].append({"file": "rebuild", "cause": "missing input", "detail": str(error)})
    if log.exists():
        result["log_sha256"] = sha256(log)
    return result


def evidence(path, image_sha, iso_sha):
    try:
        result = json.loads(Path(path).read_text())
        valid = (result.get("schema_version") == 1 and result.get("passed") is True
                 and result.get("isolation") == ISOLATION and result.get("command") == COMMAND
                 and result.get("build_commands") == BUILD_COMMANDS
                 and result.get("prerequisites") == toolchain_prerequisites.pins(ROOT)
                 and result.get("inputs") == {"image_sha256": image_sha, "iso_sha256": iso_sha}
                 and result.get("differences") == []
                 and {r["scope"] for r in result.get("comparisons", [])} == {"disk", "setup", "iso"}
                 and all(r["checked"] > 0 and not r["differences"] for r in result["comparisons"]))
        return {"passed": valid, "report_sha256": sha256(path), "report": result,
                "reason": "recipient rebuild passed" if valid else "failed, incomplete or stale rebuild evidence"}
    except (OSError, ValueError, KeyError, TypeError) as error:
        return {"passed": False, "reason": "recipient rebuild evidence unavailable: " + str(error)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, default=ROOT / "build/f0/ciukios.img")
    parser.add_argument("--iso", type=Path, default=ROOT / "build/f0/ciukios-setup.iso")
    parser.add_argument("--work-parent", type=Path, required=True)
    parser.add_argument("--prerequisites", type=Path,
                        help="directory mirroring declared toolchain pin paths, including build/downloads/")
    parser.add_argument("--report", type=Path, default=ROOT / "build/codex/release-rebuild.json")
    args = parser.parse_args()
    args.report.parent.mkdir(parents=True, exist_ok=True)
    log = args.report.with_suffix(".log")
    log.write_bytes(b"")
    try:
        result = check(args.image.resolve(), args.iso.resolve(), args.work_parent, log,
                       prerequisites=args.prerequisites)
    except (OSError, ValueError) as error:
        result = {"schema_version": 1, "passed": False, "differences": [
            {"file": "rebuild", "cause": "missing input", "detail": str(error)}]}
    args.report.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n")
    print(json.dumps(result, indent=2))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
