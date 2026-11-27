"""fx-biomquit: EMS page frame after release and the state a program leaves at exit.

Runs tests/host/dos/emsquit/emsquit.asm on the production DOS VM code with the
host guest CPU (the ordinary dosvm_guest binary of host_kernel_tests) and the
pinned FreeDOS 1.3 reference base in a private, temporary FAT fixture:

  EMSQUIT   allocate and map four EMS pages, fill E000:3780h, release the
            handle (INT 67h AH=45h), copy the 4000 bytes out with REP MOVSW
            as Bio Menace's Quit does (movedata from E378:0007), compare;
            unmap a window with logical page FFFFh and touch it.
  EMSHOLD   exit through INT 21h 4Ch with an EMS handle allocated and mapped
            and A20 enabled through XMS 05h.
  EMSAFTER  the next program: the handle is still allocated and mapped, A20
            still enabled; the HMA reads without a fault in both A20 states;
            the leaked handle is released.

Before the fx-biomquit fix the first REP MOVSW stops the VM with a page fault
(vector 14, CR2 E3780h): run with --expect-failure as the negative control.
No game bytes, canonical image build, download, QEMU or fork build.
SPDX-License-Identifier: GPL-2.0-only
"""
import argparse
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cpu', type=Path)
    parser.add_argument('--expect-failure', action='store_true', help='pre-fix negative control')
    args = parser.parse_args()
    h56 = module('emsquit_h56', 'tests/host/dos/unified_binding.py')
    out = ROOT / 'build/host/dos/emsquit'
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='probe-', dir=out) as directory:
        work = Path(directory)
        probe = h56.dos.assemble('tests/host/dos/emsquit/emsquit.asm', work / 'EMSQUIT.COM')
        ready = h56.dos.assemble('src/probes/doscompat/dosready.asm', work / 'DOSREADY.COM')
        image = work / 'probe.IMG'
        h56.conformance.build_reference(image, {'/EMSQUIT.COM': probe, '/DOSREADY.COM': ready},
                                        ('D48',), None, h56.release_folder())
        env = dict(os.environ, GUEST_KERNEL='freedos-1.3', GUEST_BUDGET='10000000')
        commands = ['\\EMSQUIT.COM', 'EMSQUIT', '\\EMSQUIT.COM X', 'EMSHOLD', '\\EMSQUIT.COM C', 'EMSAFTER']
        result = subprocess.run([str(args.cpu.resolve()), str(image), *commands],
                                cwd=ROOT, env=env, capture_output=True, text=True, timeout=180)
        log = result.stdout + result.stderr
        (out / ('before.log' if args.expect_failure else 'after.log')).write_text(log)
        if args.expect_failure:
            # The VM stops at the REP MOVSW out of the released frame.
            semantics = ('-> EMSQUIT NO-VERDICT' in log and 'stop: reason=2 vector=14' in log and
                         'cr2=000e3780' in log and 'code: f3 a5' in log)
        else:
            semantics = all(f'-> {name} PASS' in log for name in ('EMSQUIT', 'EMSHOLD', 'EMSAFTER'))
            semantics = semantics and 'guest runner: PASS' in log
        sanitizer_failure = any(marker in log for marker in
                                ('ERROR: AddressSanitizer', 'LeakSanitizer', 'runtime error:'))
        status = result.returncode == (1 if args.expect_failure else 0) and not sanitizer_failure
        print(f'EMSQUIT {"negative control" if args.expect_failure else "probe"}: '
              f'semantics={semantics} exit={result.returncode}', flush=True)
        if not semantics or not status:
            print(log[-6000:])
        return 0 if semantics and status else 1


if __name__ == '__main__':
    raise SystemExit(main())
