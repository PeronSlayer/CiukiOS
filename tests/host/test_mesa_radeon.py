#!/usr/bin/env python3
"""fx-gap61 (G5): the complete Mesa 7.11.2 R100/R200 drivers through the
original Linux v4.4 radeon DRI1 verifier, the transport lifecycle on a
register model, and the canonical kernel object (only radeon_mesa_* exported).
Default ASan/UBSan with leak detection; --ubsan for the independent tier."""
from pathlib import Path
import hashlib
import importlib.util
import runpy
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
FW = {'R100_cp.bin': 'ed3acccf755c7270dd8893605f44ff8b9e7f6c542f66ed0738c9fb7bbbd75d7c',
      'R200_cp.bin': '2b7b4bf988c3f7c69f98ea2ec6c4155fa85e2c9d5f5aee77912baaf50f5f7bac'}
for name, digest in FW.items():
    assert hashlib.sha256((ROOT / 'third_party/linux-firmware/radeon' / name).read_bytes()).hexdigest() == digest
spec = importlib.util.spec_from_file_location('mesa_build', ROOT / 'sdk/mesa/build.py')
mesa = importlib.util.module_from_spec(spec); spec.loader.exec_module(mesa)
port = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/radeon2d/mesa/build.py'))
ubsan = '--ubsan' in sys.argv
san = 'undefined' if ubsan else 'address,undefined'
out = ROOT / 'build/host' / ('mesa-radeon-ubsan' if ubsan else 'mesa-radeon-sanitize')
out.mkdir(parents=True, exist_ok=True)


def kernel_objects():
    """The port units with the kernel target flags; one combined object."""
    flags = runpy.run_path(str(ROOT / 'scripts' / ('build_' + 'kernel.py')))['CFLAGS']
    objects = []
    for c in port['sources']():
        o = out / ('kernel_' + c.stem + '.o')
        subprocess.run(['clang', *flags, *port['flags'](), *port['includes'](), '-c', str(c), '-o', str(o)], check=True)
        objects.append(o)
    combined = port['combine'](lambda cmd: subprocess.run(cmd, check=True), objects, out / 'radeon_dri1.o')
    exported = sorted(l.split()[-1] for l in subprocess.check_output(['nm', '-g', '--defined-only', str(combined)],
                                                                      text=True).splitlines())
    assert exported and all(s.startswith('radeon_mesa_') for s in exported), exported
    undefined = {l.split()[-1] for l in subprocess.check_output(['nm', '-u', str(combined)], text=True).splitlines()}
    # fx-legacydrm: the module's interrupt and vblank services are the shared
    # DRI1 core (src/kernel/drivers/video/drm/dri1_irq.c), linked beside it.
    dri1 = {'dri1_handle_vblank', 'dri1_vblank_count', 'dri1_irq_uninstall', 'dri1_queue_init', 'dri1_wake_up',
            'dri1_queue_seen', 'dri1_queue_sleep', 'dri1_now_us', 'dri1_init', 'dri1_irq_install',
            'dri1_set_max_vblank_count', 'dri1_wait_vblank'}
    assert undefined <= {'memcpy', 'memset', '__stack_chk_fail', '__stack_chk_guard'} | dri1, undefined
    # The owner glue and the existing Radeon owner with the kernel flags; no
    # duplicate external definition across them and the port object.
    seen = {s: combined for s in exported}
    for unit in ('mesa_owner.c', 'mesa_platform.c', 'radeon3d.c', 'radeon3d_owner.c', 'driver.c', 'engine.c', 'cursor.c'):
        o = out / ('kernel_radeon2d_' + unit.replace('.c', '.o'))
        subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'), '-c',
                        str(ROOT / 'src/kernel/drivers/video/radeon2d' / unit), '-o', str(o)], check=True)
        for line in subprocess.check_output(['nm', '-g', '--defined-only', str(o)], text=True).splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[1] not in ('W', 'V'):
                assert parts[2] not in seen, 'duplicate external ' + parts[2]
                seen[parts[2]] = o
    print(f'radeon DRI1 port: kernel object exports {len(exported)} radeon_mesa_* symbols only, '
          f'undefined {sorted(undefined)} PASS', flush=True)


if '--compile-only' in sys.argv:
    kernel_objects()
    sys.exit(0)
common = ['-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san, '-fno-sanitize-recover=undefined']
# Host tier of the port: the same units, hosted clang, sanitizers. Linux
# builds them as GNU C with defined left shifts into the sign bit
# (RADEON_RBBM_ACTIVE (1 << 31) and friends); only that idiom is exempt.
port_flags = [*common, '-fno-sanitize=shift', '-Wno-unused-parameter', *port['flags'](), *port['includes']()]
port_objects = []
for c in port['sources']():
    o = out / ('host_' + c.stem + '.o')
    subprocess.run(['clang', *port_flags, '-c', str(c), '-o', str(o)], check=True)
    port_objects.append(str(o))
# fx-legacydrm: the shared DRI1 interrupt and vblank core the port calls.
o = out / 'host_dri1_irq.o'
subprocess.run(['clang', *common, '-I', str(ROOT / 'src/kernel/include'), '-c',
                str(ROOT / 'src/kernel/drivers/video/drm/dri1_irq.c'), '-o', str(o)], check=True)
port_objects.append(str(o))
selection = next((x for x in ('cp', 'gl') if '--' + x + '-only' in sys.argv), None)
if selection in (None, 'cp'):
    binary = out / 'mesa_radeon_cp_test'
    subprocess.run(['clang', *common, '-I', str(ROOT), str(ROOT / 'tests/host/mesa_radeon_cp_test.c'), *port_objects,
                    '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT)
if selection in (None, 'gl'):
    lib = mesa.build(ROOT / 'build/host' / ('mesa-r128-ubsan' if ubsan else 'mesa-r128-sanitize'), sanitize=san)
    binary = out / 'mesa_radeon_test'
    includes = [a for p in [str(ROOT), str(ROOT / 'tests/host'), *mesa.includes()] for a in ('-I', p)]
    subprocess.run(['clang', *common, '-D_GNU_SOURCE', '-D__user=', *includes,
                    str(ROOT / 'tests/host/mesa_radeon_test.c'), *port_objects, str(lib), '-lm', '-pthread',
                    '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT)
kernel_objects()
