"""Independent DOS/4GW LE lock probe on the production VM, no game bytes.

The default uses the qualified unified DOS guest. --reference uses the
hash-pinned FreeDOS 1.3 host reference when the sandbox cannot build the
unified fork; it exercises the same production DPMI/VM code but supplies no
unified-kernel qualification. No QEMU, downloads or canonical image build.
SPDX-License-Identifier: GPL-2.0-only
"""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/dos/dpmilock"


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", action="store_true", help="use the pinned FreeDOS reference guest")
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    memory = module("dpmilock_memory", ROOT / "tests/host/dos/dos_memory.py")
    memory.OUT = OUT
    ref = memory.unified.reference_module()
    files, identity = (ref.reference_files(memory.h56.release_folder()) if args.reference else memory.guest(ref))
    cpu = memory.compile_cpu()
    dos = module("dpmilock_build", ROOT / "scripts/build_dos_image.py")
    with tempfile.TemporaryDirectory(prefix="watcom-", dir=OUT) as temporary:
        client, extender = dos.watcom_build("src/probes/vm/dpmi_lock_dos4gw.c", "DPMILOCK.EXE", Path(temporary))
    # This must remain a real LE client, relocated by DOS/4GW, not a host
    # model that simply calls the DPMI service implementation directly.
    offset = int.from_bytes(client[0x3c:0x40], "little")
    if client[offset:offset + 2] != b"LE":
        raise ValueError("DPMILOCK.EXE is not an LE client")
    ready = memory.h56.assemble(ROOT / "src/probes/doscompat/dosready.asm", OUT / "DOSREADY.COM")
    image = OUT / "PROBE.IMG"
    ref.build_reference(image, {"/DPMILOCK.EXE": client, "/DOS4GW.EXE": extender, "/DOSREADY.COM": ready},
                        ("D48",), None, memory.h56.release_folder(), guest=(files, identity))
    env = dict(os.environ, GUEST_KERNEL="freedos-1.3" if args.reference else "unified", GUEST_NO_X87="1",
               ASAN_OPTIONS="detect_leaks=1:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
    log = OUT / "probe.log"
    with log.open("w") as stream:
        result = subprocess.run([str(cpu), str(image), "\\DPMILOCK.EXE", "DPMILOCK"], cwd=ROOT,
                                env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=600)
    text = log.read_text()
    regions = re.findall(r"^  guest: DPMILOCK REGION (.*)$", text, re.M)
    functional = (len(regions) == 5 and "  -> DPMILOCK PASS" in text and "guest runner: PASS" in text and
                  "DPMILOCK REFUSED" not in text and "DPMILOCK FAIL" not in text)
    print("DPMILOCK LE regions: " + "; ".join(regions), flush=True)
    print(f"DPMILOCK functional={'PASS' if functional else 'FAIL'} harness_exit={result.returncode} log={log}", flush=True)
    if functional:
        image.unlink()
        image.with_suffix(".SHA").unlink(missing_ok=True)
    return 0 if functional and result.returncode == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
