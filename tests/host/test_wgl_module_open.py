#!/usr/bin/env python3
"""fx-i740 round 6: opengl32's first device of a process (one DRM QUERY names
the family, its module is selected, then one OPEN), production opengl32 with
fake GL modules (tests/host/wgl_module_open_test.c). ASan/UBSan, sequential."""
from pathlib import Path
import importlib.util
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


tiny = module('tinygl_build', 'sdk/libgl/build.py')
from scripts.win32 import gdi32  # noqa: E402

out = ROOT / 'build/host/wgl-module-open'
out.mkdir(parents=True, exist_ok=True)
small = tiny.host_tinygl(sanitize=True)
flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
         '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=address,undefined',
         '-fno-sanitize-recover=all', '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
         '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/libgl/vendor/include'),
         '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host')]
units = [ROOT / 'tests/host/wgl_module_open_test.c']
units += sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))
units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
          ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
binary = out / 'wgl_module_open_test'
done = subprocess.run(['clang', *flags, *map(str, units), str(small), '-lm', '-pthread', '-o', str(binary)],
                      capture_output=True, text=True)
if done.returncode:
    sys.exit(done.stderr[-4000:])
for scenario in ('module', 'module-caps', 'classic', 'query-refused', 'module-missing', 'module-refused'):
    subprocess.run([str(binary), scenario], check=True, timeout=120)
print('PASS wgl module open: QUERY first, then one OPEN through the module the reply names')
