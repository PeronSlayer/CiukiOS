#!/usr/bin/env python3
"""fx-gap61 (G5): the complete Mesa 7.11.2 tdfx driver over the complete
Glide3x h5 DRI library, the Linux v6.2 tdfx DRM module, the command-FIFO
verifier and transport, into an independent chip model
(tests/host/mesa_tdfx_mock.h). ASan/UBSan with leak detection by default,
--ubsan for the independent UBSan tier, --compile-only for the canonical
kernel objects. Default leak detection is retained."""
from pathlib import Path
import importlib.util
import runpy
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('mesa_build', ROOT / 'sdk/mesa/build.py')
mesa = importlib.util.module_from_spec(spec); spec.loader.exec_module(mesa)
linux = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/tdfx/linux/build.py'))
ubsan = '--ubsan' in sys.argv
san = 'undefined' if ubsan else 'address,undefined'
out = ROOT / 'build/host' / ('mesa-tdfx-ubsan' if ubsan else 'mesa-tdfx-sanitize')
out.mkdir(parents=True, exist_ok=True)
TDFX = 'drivers/video/tdfx/'
PORT = [TDFX + n for n in ('mesa_drm.c', 'mesa_owner.c', 'mesa_transport.c')]


def target_compile():
    """Every kernel unit of the port with scripts/build_kernel.py's CFLAGS,
    the Linux module through its recipe, and an nm duplicate check."""
    flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
    objects = []
    for unit in PORT + [TDFX + 'mesa_platform.c', TDFX + 'tdfx3d_owner.c', TDFX + 'tdfx3d_backend.c',
                        'drivers/video/drm/drm.c']:
        obj = out / ('k_' + unit.replace('/', '_') + '.o'); objects.append(obj)
        subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'), '-c', str(ROOT / 'src/kernel' / unit),
                        '-o', str(obj)], check=True)
    linux_objs = []
    for c in linux['sources']():
        obj = out / ('k_tdfx_linux_' + c.stem + '.o'); linux_objs.append(obj)
        subprocess.run(['clang', *flags, *linux['flags'](), *linux['includes'](), '-c', str(c), '-o', str(obj)], check=True)
    combined = linux['combine'](lambda cmd: subprocess.run(cmd, check=True), linux_objs, out / 'k_tdfx_linux.o')
    exported = [l.split()[2] for l in subprocess.check_output(['nm', '-g', '--defined-only', str(combined)],
                                                             text=True).splitlines() if len(l.split()) == 3]
    assert sorted(exported) == sorted(linux['EXPORTS']), exported
    objects.append(combined)
    seen = {}
    for obj in objects:
        for line in subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True).splitlines():
            p = line.split()
            if len(p) == 3 and p[1] not in ('W', 'V'):
                if p[2] in seen: raise RuntimeError('duplicate external ' + p[2])
                seen[p[2]] = obj
    print('tdfx: canonical kernel objects, Linux module exports ' + ','.join(sorted(exported)) +
          ' and nm duplicate-symbol check PASS', flush=True)


if '--compile-only' in sys.argv:
    target_compile(); sys.exit(0)
flags = ['-std=c17', '-D_GNU_SOURCE', '-D__user=', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
         *[a for p in [str(ROOT), str(ROOT / 'tests/host'), *mesa.includes()] for a in ('-I', p)]]
linux_objs = []
for c in linux['sources']():
    obj = out / ('tdfx_linux_' + c.stem + '.o'); linux_objs.append(obj)
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san,
                    '-fno-sanitize-recover=undefined', *linux['flags'](), *linux['includes'](), '-c', str(c),
                    '-o', str(obj)], check=True)
# The shared archive folder (as test_mesa_sis_wgl.py); objects rebuild
# only when their command signature changes.
lib = mesa.build(ROOT / 'build/host' / ('mesa-savage-ubsan' if ubsan else 'mesa-savage-sanitize'), sanitize=san)
binary = out / 'mesa_tdfx_test'
extra = []
if '--sli' in sys.argv:
    binary = out / 'mesa_tdfx_sli_test'
    flags += ['-DTDFX_MESA_SLI', '-DTDFX_MODEL_SLI_RASTER']
    np = ROOT / 'third_party/glide3x/ciuki'
    extra = [np / s for s in ('napalm.c', 'gen/napalm_upstream.c', 'napalm_pack.c', 'gen/napalm_pack_upstream.c')]
    flags += ['-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-uninitialized']
subprocess.run(['clang', *flags, str(ROOT / 'tests/host/mesa_tdfx_test.c'),
                *[str(ROOT / 'src/kernel' / u) for u in PORT + ['drivers/video/drm/drm.c']],
                *map(str, linux_objs), *map(str, extra), str(lib), '-lm', '-pthread', '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True, cwd=ROOT)
if '--sli' in sys.argv:
    platform_binary = out / 'tdfx_sli_platform_test'
    subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'),
                    str(ROOT / 'tests/host/tdfx_sli_platform_test.c'),
                    *[str(ROOT / 'src/kernel' / u) for u in PORT + [TDFX + 'mesa_platform.c', 'drivers/video/drm/drm.c']],
                    *map(str, extra), str(lib), '-lm', '-pthread', '-o', str(platform_binary)], check=True)
    subprocess.run([str(platform_binary)], check=True, cwd=ROOT)
if '--no-kernel' not in sys.argv:
    target_compile()
