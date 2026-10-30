"""Optional original De-ICE host replay; no QEMU, downloads or OS image.

The ordinary H57 run always runs the independent deice.asm regression.
run_unified_file.sh --deice additionally runs available size/SHA-pinned
DOOM, Heretic and Quake archives. This module can also replay a matching
existing fork build with --fork-build DIR when the sandbox cannot execute
Open Watcom. That is supplemental evidence, never fork requalification.
SPDX-License-Identifier: GPL-2.0-only
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("deice_h57", ROOT / "tests/host/dos/unified_file.py")
h57 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(h57)


def archive(pin):
    paths = [ROOT / "build/downloads/dos-titles" / pin["archive"]]
    if pin.get("package"):
        paths.append(ROOT / "third_party/games" / pin["package"] / pin["archive"])
    # Linked worktrees share the lead's ignored download cache. Validate the
    # exact same size/SHA pin; never download or copy the archive into Git.
    common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
                            cwd=ROOT, capture_output=True, text=True, check=True).stdout.strip()
    primary = Path(common).parent
    paths.append(primary / "build/downloads/dos-titles" / pin["archive"])
    if pin.get("package"):
        paths.append(primary / "third_party/games" / pin["package"] / pin["archive"])
    for path in paths:
        if path.is_file():
            data = path.read_bytes()
            if len(data) != pin["size"] or hashlib.sha256(data).hexdigest() != pin["sha256"]:
                raise ValueError("De-ICE archive pin mismatch: " + str(path))
            with zipfile.ZipFile(path) as z:
                return {n.upper(): z.read(n) for n in z.namelist()}
    return None


def regression(cpu, kernel, driver):
    fixture = h57.h56.assemble(ROOT / "tests/host/dos/h57/deice.asm", h57.OUT / "programs/DEICESEQ.COM")
    dvol = h57.d_volume()
    try:
        result = h57.boot(cpu, "deice-regression", kernel, "DEICESEQ.COM",
                          {"/DEICESEQ.COM": fixture, "/CIUKIDF.SYS": driver},
                          args=("--d=" + str(dvol), "--trace-ints"))
        passed = (h57.passed(result, "deice-path-sequence") and result.field("CPU")["stop"] == "0" and
                  h57.field(result, "IO")["int13_after"] == "0")
        h57.released(result, "deice-regression")
        print("De-ICE independent sequence: " + ("PASS" if passed else "FAIL"), flush=True)
        return passed and result.returncode == 0
    finally:
        dvol.unlink(missing_ok=True)


def run(cpu, kernel, driver):
    launcher = h57.h56.assemble(ROOT / "tests/host/dos/h57/deice_launch.asm", h57.OUT / "programs/DEICERUN.COM")
    pins = json.loads((ROOT / "config/dos-titles.json").read_text())["titles"]
    records = []
    ok = True
    for title, default, output in (("doom", "\\DOOMS", "DOOMS_19.EXE"),
                                   ("heretic", "\\HERETIC", "HTIC_V12.EXE"),
                                   ("quake", "\\QUAKE_SW", "RESOURCE.EXE")):
        pin = next(p for p in pins if p["id"] == title)
        members = archive(pin)
        if members is None:
            print(f"De-ICE {title}: SKIP (pinned archive absent)", flush=True)
            records.append(dict(title=title, status="SKIP", reason="archive absent"))
            continue
        boot, _ = h57.conformance.installed_boot(h57.h56.release_folder())
        dvol = h57.OUT / f"deice-{title}.vol"
        h57.dos.write_fat16(dvol, bytes(boot), b"", {"/MEDIA/INSTALL/" + n: b for n, b in members.items()},
                           label="DEICE", sectors=65536, directories=("MEDIA", "MEDIA/INSTALL"))
        expected = b"".join(members[n] for n in sorted(members) if re.fullmatch(r".*\.\d", n))
        cases = [("default", "C\rY", default + "\\" + output, True),
                 ("edited", "C" + "\b" * len(default) + "\\GAME\\" + title.upper() + "\rY",
                  "\\GAME\\" + title.upper() + "\\" + output, True)]
        if title == "doom":
            # Exact literal input from the report, without clearing \DOOMS.
            cases.insert(0, ("appended", "C\\GAME\\DOOM\rY", default + "\\GAME\\DOOM\\" + output, False))
        try:
            for case, keys, destination, success in cases:
                name = f"deice-{title}-{case}"
                result = h57.boot(cpu, name, kernel, "DEICERUN.COM",
                                  {"/CIUKIDF.SYS": driver, "/DEICERUN.COM": launcher}, directories=("GAME",),
                                  args=("--d=" + str(dvol), "--trace-ints", "--keys=" + keys,
                                        "--inspect=C:" + destination, "--budget=80000000"))
                file = h57.field(result, "FILE")
                cpu_state = result.field("CPU")
                copied = (file["error"] == "0" and int(file["size"]) == len(expected) and
                          file["read"] == file["size"] and file["sha256"] == hashlib.sha256(expected).hexdigest())
                symptom = "That directory is invalid!" in result.text
                semantic = (copied and not symptom and "H57 deice-original-return" in result.e9) if success else (
                    file["error"] != "0" and symptom and "PATH<<\\DOOMS\\GAME\\DOOM>>" in result.text)
                semantic = (semantic and cpu_state["failure"] == "none" and cpu_state["stop"] == "0" and
                            h57.field(result, "IO")["int13_after"] == "0")
                h57.released(result, name)
                row = dict(title=title, case=case, archive_sha256=pin["sha256"],
                           installer_sha256=hashlib.sha256(members["DEICE.EXE"]).hexdigest(),
                           semantics="PASS" if semantic else "FAIL", harness_exit=result.returncode,
                           file=file, cpu=cpu_state, log=str(h57.OUT / (name + ".log")))
                records.append(row)
                print(f"De-ICE {title}/{case}: semantics={row['semantics']} harness_exit={result.returncode} "
                      f"copied={copied} invalid_directory={symptom}", flush=True)
                ok = semantic and result.returncode == 0 and ok
        finally:
            dvol.unlink(missing_ok=True)
    (h57.OUT / "deice-results.json").write_text(json.dumps(records, indent=2, sort_keys=True) + "\n")
    return ok and not h57.failures


def cached_fork(path):
    record = json.loads((path / "build.json").read_text())
    _, manifest, patch, _ = h57.fork.manifest()
    expected = {n: h57.fork.sha(b) for n, b in h57.fork.fork_sources().items()}
    if (record["status"] != "ok" or record["source_hashes"] != expected or
            record["fork_manifest_sha256"] != h57.fork.sha(manifest) or
            record["patch_0002_sha256"] != h57.fork.sha(patch)):
        raise ValueError("existing fork build does not match this checkout's pinned sources")
    kernel, driver = (path / "KERNEL.SYS").read_bytes(), (path / "CIUKIDF.SYS").read_bytes()
    if h57.fork.sha(kernel) != record["kernel_sha256"] or h57.fork.sha(driver) != record["driver_sha256"]:
        raise ValueError("existing fork binary hash mismatch")
    print(f"De-ICE supplemental replay: matching existing kernel {record['kernel_sha256']} (no requalification)", flush=True)
    return kernel, driver


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fork-build", type=Path, required=True, help="matching existing H57 fork-a build")
    args = parser.parse_args()
    kernel, driver = cached_fork(args.fork_build)
    h57.OUT.mkdir(parents=True, exist_ok=True)
    cpu = h57.compile_ifs()
    independent = regression(cpu, kernel, driver)
    originals = run(cpu, kernel, driver)
    return 0 if independent and originals and not h57.failures else 1


if __name__ == "__main__":
    sys.exit(main())
