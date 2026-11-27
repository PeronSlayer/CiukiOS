"""H57 Descent II file-buffer regression and optional SHA-pinned installer.

No download, QEMU or OS image. Original archive bytes stay in ignored scratch.
--fork-build verifies a cached fork for supplemental replay only; it cannot
publish H57 qualification. Default sanitizer leak detection remains enabled.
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

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("descent2_deice", ROOT / "tests/host/dos/deice.py")
deice = importlib.util.module_from_spec(spec)
spec.loader.exec_module(deice)
h57 = deice.h57


def regression(cpu, kernel, driver):
    fixture = h57.h56.assemble(ROOT / "tests/host/dos/h57/descent2.asm", h57.OUT / "programs/D2ADVSEQ.COM")
    result = h57.boot(cpu, "descent2-regression", kernel, "D2ADVSEQ.COM",
                      {"/D2ADVSEQ.COM": fixture, "/CIUKIDF.SYS": driver}, args=("--trace-data",))
    passed = (h57.passed(result, "descent2-buffer-sequence") and result.field("CPU")["stop"] == "0" and
              h57.field(result, "IO")["int13_after"] == "0")
    h57.check(passed, "descent2-regression: buffer sequence (CPU stop is first assertion number)")
    h57.released(result, "descent2-regression")
    print("Descent II independent sequence: " + ("PASS" if passed else "FAIL"), flush=True)
    return passed and result.returncode == 0 and not h57.failures


def run(cpu, kernel, driver):
    pin = next(p for p in json.loads((ROOT / "config/dos-titles.json").read_text())["titles"] if p["id"] == "descent2")
    members = deice.archive(pin)
    if members is None:
        print("Descent II: SKIP (pinned archive absent)", flush=True)
        return True
    launcher = h57.OUT / "programs/D2RUN.COM"
    launcher.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["nasm", "-f", "bin", "-DH57_INSTALLER='D:\\MEDIA\\INSTALL\\INSTALL.EXE'",
                    "-o", str(launcher), str(ROOT / "tests/host/dos/h57/deice_launch.asm")], check=True)
    boot, _ = h57.conformance.installed_boot(h57.h56.release_folder())
    dvol = h57.OUT / "descent2.vol"
    h57.dos.write_fat16(dvol, bytes(boot), b"", {"/MEDIA/INSTALL/" + n: b for n, b in members.items()},
                        label="DESCENT2", sectors=65536, directories=("MEDIA", "MEDIA/INSTALL"))
    # The drive prefix is fixed by the installer. Edit only GAMES\D2DEMO.
    keys = "\r" + "\b" * len("GAMES\\D2DEMO") + "GAME\\DESCENT2\r\r\r"
    names = ("CONTROLS\\DESCENT2.ADV", "D2DEMO.EXE", "SETUP.EXE")
    try:
        result = h57.boot(cpu, "descent2-original", kernel, "D2RUN.COM",
                          {"/CIUKIDF.SYS": driver, "/D2RUN.COM": launcher.read_bytes()}, directories=("GAME",),
                          args=("--d=" + str(dvol), "--trace-data", "--keys=" + keys,
                                "--stop-screen=Installation successful.", "--stop-screen=Error reading",
                                "--stop-screen=Error writing", "--budget=1600000000",
                                *("--inspect=C:\\GAME\\DESCENT2\\" + n for n in names)))
        files = [dict(item.split("=", 1) for item in m.split())
                 for m in re.findall(r"^H57 FILE (.*)$", result.text, re.M)]
        # Pinned media's control file, copied unchanged by the installer.
        control_sha = "875e49551752b2f8eb4b260cd714a4f44410dee16dac88421e231ff4a8dc5b43"
        copied = (len(files) == 3 and all(f["error"] == "0" and f["size"] == f["read"] for f in files) and
                  files[0]["size"] == "1267" and files[0]["sha256"] == control_sha and
                  all(int(f["size"]) > 100000 for f in files[1:]))
        cpu_state = result.field("CPU")
        passed = (copied and "H57 SCREENSTOP match=Installation successful." in result.text and
                  "Error reading" not in result.text and "Error writing" not in result.text and
                  cpu_state["stop"] == "0" and cpu_state["failure"] == "none" and
                  h57.field(result, "IO")["int13_after"] == "0")
        h57.check(passed, "descent2-original: successful installation, copied control and bound executables")
        h57.released(result, "descent2-original")
        row = dict(archive_sha256=pin["sha256"], installer_sha256=hashlib.sha256(members["INSTALL.EXE"]).hexdigest(),
                   semantics="PASS" if passed else "FAIL", harness_exit=result.returncode, cpu=cpu_state, files=files,
                   log=str(h57.OUT / "descent2-original.log"))
        (h57.OUT / "descent2-results.json").write_text(json.dumps(row, indent=2, sort_keys=True) + "\n")
        print(f"Descent II original: semantics={row['semantics']} harness_exit={result.returncode}", flush=True)
        return passed and result.returncode == 0 and not h57.failures
    finally:
        dvol.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fork-build", type=Path, required=True)
    args = parser.parse_args()
    kernel, driver = deice.cached_fork(args.fork_build)
    h57.OUT.mkdir(parents=True, exist_ok=True)
    cpu = h57.compile_ifs()
    independent = regression(cpu, kernel, driver)
    original = run(cpu, kernel, driver)
    return 0 if independent and original and not h57.failures else 1


if __name__ == "__main__":
    sys.exit(main())
