#!/usr/bin/env python3
"""fx-gap61 (G5): production WGL front end -> shared Mesa R100/R200 -> copied
DRM dispatcher -> radeon2d/mesa_owner.c -> Linux v4.4 radeon verifier.
Sequential; ASan/UBSan with leak detection or the independent UBSan tier."""
from pathlib import Path
import importlib.util
import runpy
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


mesa = module('mesa_build', 'sdk/mesa/build.py')
tiny = module('tinygl_build', 'sdk/libgl/build.py')
port = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/radeon2d/mesa/build.py'))
from scripts.win32 import gdi32
ubsan = '--ubsan' in sys.argv
san = 'undefined' if ubsan else 'address,undefined'
out = ROOT / 'build/host' / ('mesa-radeon-wgl-ubsan' if ubsan else 'mesa-radeon-wgl-sanitize')
out.mkdir(parents=True, exist_ok=True)
lib = mesa.build(ROOT / 'build/host' / ('mesa-r128-ubsan' if ubsan else 'mesa-r128-sanitize'), sanitize=san)
small = tiny.host_tinygl(sanitize=not ubsan)
common = ['-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san, '-fno-sanitize-recover=undefined']
port_objects = []
for c in port['sources']():
    o = out / ('host_' + c.stem + '.o')
    subprocess.run(['clang', '-std=gnu11', *common, '-fno-sanitize=shift', '-Wno-unused-parameter', *port['flags'](),
                    *port['includes'](), '-c', str(c), '-o', str(o)], check=True)
    port_objects.append(str(o))
# fx-legacydrm: the shared DRI1 interrupt and vblank core the port calls.
o = out / 'host_dri1_irq.o'
subprocess.run(['clang', '-std=c17', *common, '-I', str(ROOT / 'src/kernel/include'), '-c',
                str(ROOT / 'src/kernel/drivers/video/drm/dri1_irq.c'), '-o', str(o)], check=True)
port_objects.append(str(o))
flags = ['-std=c17', *common, '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST', '-Wno-unused-function',
         '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
         '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
         '-I' + str(ROOT / 'third_party/linux-dri1-drm/radeon'), '-I' + str(ROOT / 'third_party/libdrm-headers')]
units = [ROOT / 'tests/host/mesa_radeon_wgl_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c',
         ROOT / 'src/kernel/drivers/video/radeon2d/mesa_owner.c']
units += list((ROOT / 'sdk/win32/opengl32').glob('*.c'))
units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
          ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
binary = out / 'mesa_radeon_wgl_test'
subprocess.run(['clang', *flags, *map(str, units), *port_objects, str(lib), str(small), '-lm', '-pthread', '-o', str(binary)],
               check=True)
subprocess.run([str(binary)], check=True)
