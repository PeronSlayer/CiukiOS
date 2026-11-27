#!/usr/bin/env python3
"""Real WGL -> shared Mesa (mach64) -> dispatcher -> drm.git mach64 module, sequential;
ASan/UBSan (leak detection on) or the independent UBSan tier (--ubsan)."""
from pathlib import Path
import importlib.util
import runpy
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m
mesa = module('mesa_build', 'sdk/mesa/build.py'); tiny = module('tinygl_build', 'sdk/libgl/build.py')
from scripts.win32 import gdi32
ubsan = '--ubsan' in sys.argv
san = 'undefined' if ubsan else 'address,undefined'
out = ROOT / 'build/host' / ('mesa-mach64-wgl-ubsan' if ubsan else 'mesa-mach64-wgl-sanitize'); out.mkdir(parents=True, exist_ok=True)
lib = mesa.build(ROOT / 'build/host' / ('mesa-mach64-ubsan' if ubsan else 'mesa-mach64-sanitize'), sanitize=san)
small = tiny.host_tinygl(sanitize=not ubsan)
flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
         '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
         '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
         '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
         '-I' + str(ROOT / 'third_party/linux-savage-drm'), '-I' + str(ROOT / 'third_party/libdrm-headers')]
port = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/mach64/mesa/build.py'))
objects = []
for source in port['sources']():
    obj = out / ('port_' + source.stem + '.o')
    upstream = [] if source.name == 'port.c' else ['-fno-sanitize=shift']  # see test_mesa_mach64.py
    subprocess.run(['clang', '-std=gnu11', '-D_GNU_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                    '-fsanitize=' + san, '-fno-sanitize-recover=undefined', *upstream, *port['flags'](), *port['includes'](),
                    '-c', str(source), '-o', str(obj)], check=True)
    objects.append(str(obj))
units = [ROOT / 'tests/host/mesa_mach64_wgl_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c',
         ROOT / 'src/kernel/drivers/video/mach64/mesa_owner.c', ROOT / 'src/kernel/drivers/video/drm/dri1_irq.c']
units += list((ROOT / 'sdk/win32/opengl32').glob('*.c'))
units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c', ROOT / 'tests/host/win32/no_environment.c',
          ROOT / 'sdk/libgl/software/renderer.c']
binary = out / 'mesa_mach64_wgl_test'
subprocess.run(['clang', *flags, *map(str, units), *objects, str(lib), str(small), '-lm', '-pthread', '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)
