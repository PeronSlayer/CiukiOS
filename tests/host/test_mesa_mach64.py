#!/usr/bin/env python3
"""Real Mesa 7.11.2 mach64 and the unmodified drm.git mach64 module (pseudo-DMA),
replayed into an independent register/VRAM decoder; the dispatcher/owner
fixture; and the canonical kernel compilation of every unit. ASan/UBSan by
default (leak detection on), --ubsan for the independent UBSan tier,
--gl-only / --owner-only / --compile-only to run one part."""
from pathlib import Path
import importlib.util
import runpy
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('mesa_build', ROOT / 'sdk/mesa/build.py')
mesa = importlib.util.module_from_spec(spec); spec.loader.exec_module(mesa)
san = 'undefined' if '--ubsan' in sys.argv else 'address,undefined'
out = ROOT / 'build/host' / ('mesa-mach64-ubsan' if '--ubsan' in sys.argv else 'mesa-mach64-sanitize')
out.mkdir(parents=True, exist_ok=True)
VIDEO = 'src/kernel/drivers/video/'
PORT = runpy.run_path(str(ROOT / VIDEO / 'mach64/mesa/build.py'))
UPSTREAM = [str(p) for p in PORT['sources']()]
PORT_FLAGS = [*PORT['flags'](), *PORT['includes']()]


def objects(flags):
    """The module port as the kernel builds it: its own units, own include path."""
    result = []
    for source in UPSTREAM:
        obj = out / ('port_' + Path(source).stem + '.o')
        # The unmodified drm.git headers spell bit 31 as (1<<31)
        # (mach64_drv.h MACH64_DMA_EOL and friends), as Linux builds them with
        # -fno-strict-overflow; the host tier does not trap on that idiom in
        # the three upstream units (port.c keeps the full check).
        upstream = [] if Path(source).name == 'port.c' else ['-fno-sanitize=shift']
        subprocess.run(['clang', *flags, *upstream, *PORT_FLAGS, '-Wno-unused-parameter', '-c', source, '-o', str(obj)], check=True)
        result.append(str(obj))
    return result


def target_compile():
    flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
    built = []
    for unit in ('mach64/mesa_owner.c', 'mach64/mesa_platform.c', 'mach64/driver.c', 'mach64/engine.c',
                 'mach64/mach64_3d.c', 'mach64/mach64_3d_owner.c', 'drm/drm.c', 'drm/dri1_irq.c', 'drm/dri1_irq_kernel.c'):
        obj = out / ('kernel_' + unit.replace('/', '_') + '.o')
        subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'), '-c', str(ROOT / VIDEO / unit), '-o', str(obj)], check=True)
        built.append(obj)
    port = []
    for source in PORT['sources']():
        obj = out / ('kernel_port_' + source.stem + '.o')
        subprocess.run(['clang', *flags, *PORT_FLAGS, '-c', str(source), '-o', str(obj)], check=True)
        port.append(obj)
    combined = PORT['combine'](lambda cmd: subprocess.run(cmd, check=True), port, out / 'kernel_mach64_dri1.o')
    built.append(combined)
    exported = [l.split()[2] for l in subprocess.check_output(['nm', '-g', '--defined-only', str(combined)], text=True).splitlines()]
    assert exported and all(n.startswith('mach64_mesa_') for n in exported), exported
    undefined = {l.split()[1] for l in subprocess.check_output(['nm', '-u', str(combined)], text=True).splitlines()}
    # fx-legacydrm: the device instance calls the shared DRI1 core (drm/dri1_irq.c).
    assert undefined <= {'memcpy', 'memset', 'kvsnprintf', '__stack_chk_fail', '__stack_chk_guard', 'dri1_init',
                         'dri1_irq_install', 'dri1_irq_uninstall', 'dri1_wait_vblank', 'dri1_handle_vblank'}, undefined
    seen = {}
    for obj in built:
        for line in subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True).splitlines():
            p = line.split()
            if len(p) == 3 and p[1] not in ('W', 'V'):
                assert p[2] not in seen, 'duplicate external ' + p[2]
                seen[p[2]] = obj
    print('mach64: canonical kernel objects, seam-only export of the module, nm duplicate-symbol check PASS', flush=True)


if '--compile-only' in sys.argv:
    target_compile(); sys.exit(0)
flags = ['-std=c17', '-D_GNU_SOURCE', '-D__user=', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
         *[a for p in [str(ROOT), str(ROOT / 'tests/host'), *mesa.includes()] for a in ('-I', p)]]
selection = next((x for x in ('gl', 'owner') if '--' + x + '-only' in sys.argv), None)
# The module port sees only its own include path, as in the kernel build.
port_objects = objects(['-std=gnu11', '-D_GNU_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + san, '-fno-sanitize-recover=undefined'])
if selection in (None, 'gl'):
    lib = mesa.build(out, sanitize=san)
    binary = out / 'mesa_mach64_test'
    subprocess.run(['clang', *flags, str(ROOT / 'tests/host/mesa_mach64_test.c'), str(ROOT / VIDEO / 'mach64/mesa_owner.c'),
                    str(ROOT / VIDEO / 'drm/drm.c'), str(ROOT / VIDEO / 'drm/dri1_irq.c'), *port_objects, str(lib),
                    '-lm', '-pthread', '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT)
if selection in (None, 'owner'):
    binary = out / 'mesa_mach64_owner_test'
    subprocess.run(['clang', *flags, '-Wno-unused-function', str(ROOT / 'tests/host/mesa_mach64_owner_test.c'),
                    str(ROOT / VIDEO / 'mach64/mesa_owner.c'), str(ROOT / VIDEO / 'drm/drm.c'),
                    str(ROOT / VIDEO / 'drm/dri1_irq.c'), *port_objects, '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT)
    # fx-legacydrm round 2: the original mach64_irq.c on the shared DRI1 core.
    binary = out / 'mesa_mach64_irq_test'
    subprocess.run(['clang', *flags, str(ROOT / 'tests/host/mesa_mach64_irq_test.c'), str(ROOT / VIDEO / 'drm/dri1_irq.c'),
                    *port_objects, '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT)
target_compile()
