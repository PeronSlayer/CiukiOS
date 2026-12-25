#!/usr/bin/env python3
"""Replay saved pointer-free Savage CONTROL records through verifier + owner.

--trace FILE uses a recorded stream. Without it, run explicitly synthetic
coverage and label it as such. Host CPU is never extrapolated to T23 fps.
No image, i386 adapter, GPU or sanitizer policy override.
SPDX-License-Identifier: MIT
"""
import argparse
import os
from pathlib import Path
import runpy
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/q3fps'


def synthetic(path, swap=False, triangles=3000):
    # Independent indexed triangles, no commercial vertices or textures.
    # Same private tiled layout as mesa_savage_test.c, 640x480 ARGB/D24.
    config = [7, 640, 480, 32, 24, 0x300000, 0x800000,
              0x301000, 0x443000, 0x585000, 2560, 2560, 0x6c7000, 0x100000, 0, 0]
    # SAVAGE_CMD_STATE start=0x33 count=4; then indexed triangles
    # referencing 40 finite vertices, to exercise upstream and Ciuki checks.
    # Header bit positions follow the original savage_drm.h, not native pointers.
    state = struct.pack('<BBHHH4I', 0, 0, 4, 0x33, 0,
                        (config[9] >> 11) | (20 << 25) | 0x80000000,
                        ((config[8] >> 11) << 8) | 20 | 0x80000000, 0, 0)
    draws = b''.join(struct.pack('<BBHHH', 4, 0, 0, 3, 0) +
                     struct.pack('<4H', (i * 3) % 40, (i * 3 + 1) % 40, (i * 3 + 2) % 40, 0)
                     for i in range(triangles))
    vertices = b'\0' * (40 * 10 * 4)
    commands = state + draws + (struct.pack('<2I', 6, 0) if swap else b'')
    wire = struct.pack('<4I', len(commands), len(vertices), 10, 1) + commands + vertices + struct.pack('<4H', 0, 0, 640, 480)
    path.write_bytes(b'CQ3F0001' + struct.pack('<16II', *config, 1) + struct.pack('<4I', 1, 0, len(wire), 1) + wire)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--trace', type=Path)
    parser.add_argument('--triangles', type=int, default=3000, help='indexed draws per synthetic control (1..3000)')
    parser.add_argument('--loops', type=int, default=30)
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    fixture = (ROOT / 'tests/host/savage2d_test.c').read_text()
    (OUT / 'savage2d_fixture.inc').write_text(fixture.replace('\nint main(void)\n', '\nint frozen_2d_main(void)\n'))
    trace = args.trace
    if trace is None:
        trace = OUT / 'synthetic.cq3f'
        if not 1 <= args.triangles <= 3000:
            parser.error('--triangles must be in 1..3000')
        synthetic(trace, triangles=args.triangles)
    flags = ['-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D__user=', '-O2', '-g',
             '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
             '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
             '-I', str(ROOT/'src/kernel/include'), '-I', str(ROOT/'tests/host'),
             '-I', str(ROOT/'third_party/libdrm-headers'), '-I', str(OUT)]
    if args.sanitize:
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    sources = runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()
    binary = OUT / ('replay-sanitize' if args.sanitize else 'replay')
    subprocess.run(['clang', *flags, str(ROOT/'tests/host/savage_q3fps_bench.c'),
                    str(ROOT/'src/kernel/drivers/video/s3savage/mesa_drm.c'),
                    str(ROOT/'src/kernel/lib/fmt.c'), *map(str, sources), '-o', str(binary)], check=True)
    cli_source=(ROOT/'apps/update/update_main.c').read_text()
    begin=cli_source.index('static int display3d(')
    # Only display3d's own body (it ends at the first column-0 brace): the
    # command-line OTA code that follows it (fx-updatedist) is not part of
    # this fixture's settings/service boundary.
    end=cli_source.index('\n}\n',begin)+3
    (OUT/'update_display3d.inc').write_text(cli_source[begin:end])
    cli_binary=OUT/'update-capture-test'
    subprocess.run(['clang',*flags,str(ROOT/'tests/host/update_capture_test.c'),'-o',str(cli_binary)],check=True)
    subprocess.run([str(cli_binary)],check=True)
    # Run the target NORMAL-page allocation/free implementation too; only
    # its PMM/address-translation boundary is modeled by this hosted fixture.
    capture_source=(ROOT/'src/kernel/drivers/video/s3savage/capture.h').read_text()
    capture_source=capture_source.replace('#if __STDC_HOSTED__', '#if 0')
    for leaf in ('vfs_table_pages.h','sysvc.h'):
        capture_source=capture_source.replace('../../../fs/'+leaf,str(ROOT/'src/kernel/fs'/leaf))
    (OUT/'capture_kernel.inc').write_text(capture_source)
    capture_binary=OUT/'capture-test'
    subprocess.run(['clang', *flags, str(ROOT/'tests/host/savage_capture_test.c'),
                    str(ROOT/'src/kernel/drivers/video/s3savage/mesa_drm.c'),
                    str(ROOT/'src/kernel/lib/fmt.c'), *map(str,sources), '-o',str(capture_binary)],check=True)
    capture_input=OUT/'capture-input.cq3f'
    captured=OUT/'captured.cq3f'
    synthetic(capture_input,swap=True)
    subprocess.run([str(capture_binary),str(capture_input),str(captured)],check=True)
    for mode in ('word','bulk'):
        subprocess.run([str(binary),str(captured),mode,'2'],check=True)
    print('input=' + ('recorded' if args.trace else 'synthetic') + ' scope=verifier_fifo_cpu gpu_timing=unmodeled', flush=True)
    for shadow in (False, True):
        results = []
        for mode in ('word', 'bulk'):
            env = dict(os.environ)
            if shadow:
                env['Q3FPS_SHADOW'] = '1'
            else:
                env.pop('Q3FPS_SHADOW', None)
            output = subprocess.check_output([str(binary), str(trace), mode, str(args.loops)], env=env, text=True)
            assert 'Q3FPS_FIFO_EQUIVALENCE' in output
            line = next(n for n in output.splitlines() if n.startswith('Q3FPS_REPLAY'))
            print(line, flush=True)
            results.append(dict(field.split('=', 1) for field in line.split()[1:]))
        for field in ('frames', 'words', 'hash', 'copied_bytes', 'recopied_bytes', 'vertex_checks', 'rejected', 'status_reads', 'shadow_reads'):
            assert results[0][field] == results[1][field], (field, results)
        assert results[1]['recopied_bytes'] == '0' and int(results[1]['vertex_checks']) > 0
        before, after = [float(r['cpu_ns_per_frame']) for r in results]
        print(f'Q3FPS_COMPARE shadow={int(shadow)} before_ns={before:.1f} after_ns={after:.1f} ratio={after/before:.4f} identical_payload_and_verification=1', flush=True)


if __name__ == '__main__':
    main()
