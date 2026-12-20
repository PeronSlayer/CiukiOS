"""Host-only dynamic boundary for the production classic Mesa composition.

No alternate driver sources, ABI, or renderer options. The module hides
all upstream internals so the real kernel/DDX host model can load it.
"""
from pathlib import Path
import runpy
import subprocess
import sys


def build(root, sanitizer):
    mesa = runpy.run_path(str(root / 'sdk/mesa/build.py'))
    folder = root / 'build/host' / ('mesa-r128-ubsan' if sanitizer == 'undefined' else 'mesa-r128-sanitize')
    library = mesa['build'](folder, sanitize=sanitizer)
    exports = ('cm_platform_initialize', 'cm_platform_shutdown', 'cm_create', 'cm_destroy', 'cm_make_current',
               'cm_swap', 'cm_finish', 'cm_get_proc', 'cm_get_cost', 'cm_share', 'cm_radeon_gem_retire',
               'cm_test_wgl_render', 'cm_resize')
    sys.path.insert(0, str(root))
    from scripts.win32 import gdi32
    tiny = runpy.run_path(str(root / 'sdk/libgl/build.py'))
    tiny_dir = folder / 'connected-tinygl'
    tiny_dir.mkdir(exist_ok=True)
    small = tiny['build_tinygl'](tiny_dir, flags=[*tiny['host_flags'](False),
        '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined'])
    flags = ['-std=c17', '-O1', '-g', '-fPIC', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
        '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined', '-D_GNU_SOURCE', '-D__user=',
        '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
        *[a for p in (root, root / 'src/kernel/include', root / 'sdk/win32/include',
            root / 'sdk/libgl/vendor/include', root / 'sdk/mesa', root / 'tests/host') for a in ('-I', str(p))]]
    units = [root / 'tests/host/radeon_kms_wgl_module.c']
    units += sorted((root / 'sdk/win32/opengl32').glob('*.c'))
    units += [root / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
    units += [root / 'sdk/win32/services/bytes.c', root / 'tests/host/win32/gdi32/support.c',
        root / 'tests/host/win32/no_environment.c']  # tinygl already contains the common software renderer
    objects = []
    for i, unit in enumerate(units):
        obj = folder / ('connected-wgl-' + str(i) + '.o')
        subprocess.run(['clang', *flags, '-c', str(unit), '-o', str(obj)], check=True)
        objects.append(obj)
    # Audit the raw library closure before hiding any definition. Included
    # implementation units must not introduce a second library definition.
    seen = set()
    for path in [library, small, *objects]:
        for line in subprocess.check_output(['nm', '-g', '--defined-only', str(path)], text=True).splitlines():
            f = line.split()
            if len(f) != 3 or f[1] not in 'TDBRC' or f[2] == '___asan_globals_registered' or f[2].startswith('__odr_asan'):
                continue
            assert f[2] not in seen, 'duplicate connected WGL external definition: ' + f[2]
            seen.add(f[2])
    print(f'connected classic/WGL: raw nm {len(seen)} unique strong definitions', flush=True)
    script = folder / 'radeon-kms-exports.map'
    script.write_text('{ global: ' + '; '.join(exports) + '; local: *; };\n')
    module = folder / 'libmesa-radeon-kms.so'
    subprocess.run(['clang++', '-shared', '-fsanitize=' + sanitizer, '-Wl,-Bsymbolic',
                    '-Wl,--version-script=' + str(script),
                    *['-Wl,-u,' + symbol for symbol in exports], *map(str, objects), str(library), str(small),
                    '-Wl,--wrap=cm_radeon_kms_wire_control',
                    '-lm', '-pthread', '-o', str(module)], check=True)
    # Sanitizer runtime imports resolve in the executable. DRM services
    # must resolve inside this boundary, as they do in the PE module.
    undefined = subprocess.check_output(['nm', '-u', str(module)], text=True)
    assert not any(line.split()[-1].startswith('drm') for line in undefined.splitlines()), undefined
    return module
