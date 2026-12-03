"""Host-only dynamic boundary for the production classic Mesa composition.

No alternate driver sources, ABI, or renderer options. The module hides
all upstream internals so the real kernel/DDX host model can load it.
"""
from pathlib import Path
import runpy
import subprocess


def build(root, sanitizer):
    mesa = runpy.run_path(str(root / 'sdk/mesa/build.py'))
    folder = root / 'build/host' / ('mesa-r128-ubsan' if sanitizer == 'undefined' else 'mesa-r128-sanitize')
    library = mesa['build'](folder, sanitize=sanitizer)
    exports = ('cm_platform_initialize', 'cm_platform_shutdown', 'cm_create', 'cm_destroy', 'cm_make_current',
               'cm_swap', 'cm_finish', 'cm_get_proc', 'cm_get_cost', 'cm_share', 'cm_radeon_gem_retire')
    script = folder / 'radeon-kms-exports.map'
    script.write_text('{ global: ' + '; '.join(exports) + '; local: *; };\n')
    module = folder / 'libmesa-radeon-kms.so'
    subprocess.run(['clang++', '-shared', '-fsanitize=' + sanitizer, '-Wl,-Bsymbolic',
                    '-Wl,--version-script=' + str(script),
                    *['-Wl,-u,' + symbol for symbol in exports], str(library),
                    '-lm', '-pthread', '-o', str(module)], check=True)
    # Sanitizer runtime imports resolve in the executable. DRM services
    # must resolve inside this boundary, as they do in the PE module.
    undefined = subprocess.check_output(['nm', '-u', str(module)], text=True)
    assert not any(line.split()[-1].startswith('drm') for line in undefined.splitlines()), undefined
    return module
