#!/usr/bin/env python3
"""fx-gap61 (G5): production WGL -> shared Mesa (tdfx + Glide3x h5) -> tdfx
DRM module, verifier and transport -> chip model, with the Half-Life H1 GL
harness. ASan/UBSan with leak detection, or --ubsan for the UBSan tier."""
from pathlib import Path
import importlib.util
import os
import runpy
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m


mesa = module('mesa_build', 'sdk/mesa/build.py'); tiny = module('tinygl_build', 'sdk/libgl/build.py')
linux = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/tdfx/linux/build.py'))
from scripts.win32 import gdi32
ubsan = '--ubsan' in sys.argv
san = 'undefined' if ubsan else 'address,undefined'
out = ROOT / 'build/host' / ('mesa-tdfx-wgl-ubsan' if ubsan else 'mesa-tdfx-wgl-sanitize'); out.mkdir(parents=True, exist_ok=True)
lib = mesa.build(ROOT / 'build/host' / ('mesa-savage-ubsan' if ubsan else 'mesa-savage-sanitize'), sanitize=san)
small = tiny.host_tinygl(sanitize=not ubsan)
linux_objs = []
for c in linux['sources']():
    obj = out / ('tdfx_linux_' + c.stem + '.o'); linux_objs.append(obj)
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san,
                    '-fno-sanitize-recover=undefined', *linux['flags'](), *linux['includes'](), '-c', str(c),
                    '-o', str(obj)], check=True)
flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
         '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
         '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
         '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
         '-I' + str(ROOT / 'third_party/linux-savage-drm'), '-I' + str(ROOT / 'third_party/libdrm-headers')]
if os.environ.get('CIUKI_SKIP_H1') == '1':
    flags.append('-DCIUKI_SKIP_H1')
    print('SKIP: Half-Life H1 states; lead reruns without CIUKI_SKIP_H1', flush=True)
units = [ROOT / 'tests/host/mesa_tdfx_wgl_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c']
units += [ROOT / 'src/kernel/drivers/video/tdfx' / n for n in ('mesa_drm.c', 'mesa_owner.c', 'mesa_transport.c')]
units += list((ROOT / 'sdk/win32/opengl32').glob('*.c'))
units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
          ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
binary = out / 'mesa_tdfx_wgl_test'
if '--sli' in sys.argv:
    binary = out / 'mesa_tdfx_wgl_sli_test'
    flags += ['-DTDFX_MESA_SLI', '-DTDFX_MODEL_SLI_RASTER', '-Wno-unused-parameter',
              '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-uninitialized']
    np = ROOT / 'third_party/glide3x/ciuki'
    units += [np / s for s in ('napalm.c', 'gen/napalm_upstream.c', 'napalm_pack.c', 'gen/napalm_pack_upstream.c')]
subprocess.run(['clang', *flags, *map(str, units), *map(str, linux_objs), str(lib), str(small), '-lm', '-pthread',
                '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)
