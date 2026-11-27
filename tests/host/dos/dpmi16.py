"""Independent RTM startup probe on the production DPMI host and guest CPU.

Uses hash-pinned FreeDOS 1.3 packages and a private, temporary FAT fixture.
No Borland/game bytes, canonical image build, download, QEMU or fork build.
The caller supplies the ordinary dosvm_guest binary from host_kernel_tests.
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
    h56 = module('dpmi16_h56', 'tests/host/dos/unified_binding.py')
    out = ROOT / 'build/host/dos/dpmi16'
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='probe-', dir=out) as directory:
        work = Path(directory)
        probe = h56.dos.assemble('tests/host/dos/h57/dpmi16.asm', work / 'DP16RTM.COM')
        ready = h56.dos.assemble('src/probes/doscompat/dosready.asm', work / 'DOSREADY.COM')
        image = work / 'probe.IMG'
        h56.conformance.build_reference(image, {'/DP16RTM.COM': probe, '/DOSREADY.COM': ready},
                                        ('D48',), None, h56.release_folder())
        env = dict(os.environ, GUEST_KERNEL='freedos-1.3', GUEST_BUDGET='10000000')
        result = subprocess.run([str(args.cpu.resolve()), str(image), '\\DP16RTM.COM', 'DP16RTM'],
                                cwd=ROOT, env=env, capture_output=True, text=True, timeout=120)
        log = result.stdout + result.stderr
        (out / ('before.log' if args.expect_failure else 'after.log')).write_text(log)
        expected = ('-> DP16RTM FAIL detail=stage_3' if args.expect_failure else '-> DP16RTM PASS')
        semantics = expected in log
        if not args.expect_failure:
            semantics = semantics and 'guest runner: PASS' in log
        sanitizer_failure = any(marker in log for marker in
                                ('ERROR: AddressSanitizer', 'LeakSanitizer', 'runtime error:'))
        status = result.returncode == (1 if args.expect_failure else 0) and not sanitizer_failure
        print(f'DP16RTM {"negative control" if args.expect_failure else "probe"}: '
              f'semantics={semantics} exit={result.returncode}', flush=True)
        if not semantics or not status:
            print(log[-6000:])
        return 0 if semantics and status else 1


if __name__ == '__main__':
    raise SystemExit(main())
