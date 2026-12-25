"""fx-i740 round 7: families whose GL is a separate module DLL in the WineD3D harness.

The classic families (Savage, Matrox, i810, SiS 300, Unichrome, Rage 128) run
Wine's Direct3D over opengl32 with the classic Mesa 7.11.2 core linked into
it. A module family's GL is its own DLL behind the cm_* boundary
(sdk/win32/opengl32/module.c gl_module_dll): opengl32 selects it from the
family the kernel's DRM QUERY names and loads it with LoadLibraryA/
GetProcAddress. On the host the runner links the family's own host build of
that module, packaged as one relocatable object whose only global definitions
are the cm_* boundary, each renamed <family>_host_cm_* so that it cannot meet
the classic core's names; the boundary hands them to opengl32 through its
loader hooks (module_loader.inc: gl_test_module_load/symbol/free).

A family plugs in with three things in its lane's tree, listed in FAMILIES:
  recipe      a build script exposing build_host_module(out, sanitize, jobs)
              that returns the packaged host object (cm_* globals only);
  boundary    tests/host/win32/d3d9/mesa_<family>_boundary.c: the family's
              DRM fixture over its production kernel units, D3D_MODULE_DLL,
              D3D_MODULE_SYMBOL, its texture-unit and blend rules;
  kernel      the production kernel units the boundary links.
"""
# SPDX-License-Identifier: MIT
import re
import runpy
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent

# DRM family ids and DLL names as the module lanes define them
# (sdk/win32/opengl32/module.h GL_MODULE_FAMILY_*, module.c gl_module_dll).
FAMILIES = {
    'i740': {'family': 19, 'dll': 'ciukigl-i740.dll', 'lane': 'fx-i740',
             'recipe': 'sdk/mesa-historical/i740/build.py',
             # the shared Mesa 6.5.3 recipe the i740 one runs (extract, flags, core changes)
             'inputs': ['sdk/mesa-historical/build.py'],
             'kernel': ['src/kernel/drivers/video/i740/i740_3d_owner.c',
                        'src/kernel/drivers/video/i740/i740_3d_verify.c',
                        'src/kernel/drivers/video/i740/i740_3d_exec.c']},
    'riva128': {'family': 16, 'dll': 'ciukigl-riva128.dll', 'lane': 'fx-gpuhist'},
    'sis315': {'family': 17, 'dll': 'ciukigl-sis315.dll', 'lane': 'fx-sis315'},
    's3v': {'family': 20, 'dll': 'ciukigl-s3v.dll', 'lane': 'fx-gpuhist'},
    'trident': {'family': 21, 'dll': 'ciukigl-trident.dll', 'lane': 'fx-gpuhist'},
}


def boundary(name):
    return HERE / f'mesa_{name}_boundary.c'


def module_exports():
    """The boundary names opengl32 resolves from every module (module.c exports[])."""
    text = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
    block = text[text.index('static const char *const exports[] = {'):]
    # fx-gpumerge round 4: the array only; the optional cm_flipped name follows it (module.c optional_flipped)
    return re.findall(r'"(cm_[a-z_]+)"', block[:block.index('};')])


def selected_dll(family):
    """The DLL opengl32 asks for this family in this tree, or None."""
    text = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
    module_h = (ROOT / 'sdk/win32/opengl32/module.h').read_text()
    for name in re.findall(r'#define (GL_MODULE_FAMILY_\w+) (\d+)u', module_h):
        if int(name[1]) == family:
            hit = re.search(r'case %s: return "([^"]+)";' % name[0], text)
            return hit[1] if hit else None
    return None


def require(name):
    """The family's entry when its module, boundary and opengl32 selection are
    all in this tree; otherwise a ValueError that names what is missing."""
    entry = FAMILIES[name]
    missing = []
    if not entry.get('recipe') or not (ROOT / entry['recipe']).is_file():
        missing.append('its host module recipe')
    if not boundary(name).is_file():
        missing.append(boundary(name).relative_to(ROOT).as_posix())
    if selected_dll(entry['family']) != entry['dll']:
        missing.append(f'opengl32 gl_module_dll({entry["family"]}) = {entry["dll"]}')
    missing += [k for k in entry.get('kernel', ()) if not (ROOT / k).is_file()]
    if missing:
        raise ValueError(f'{name}: not in this tree ({", ".join(missing)}); '
                         f'the {entry["lane"]} lane adds them (tests/host/win32/d3d9/module_family.py)')
    return entry


def package(module, out, name):
    """module (a relocatable object whose only globals are cm_*) renamed to
    <name>_host_cm_*: the object the runner links. Checks that every name
    opengl32 resolves is defined and that nothing but cm_* is global."""
    out = Path(out)
    defined = subprocess.run(['llvm-nm', '--extern-only', '--defined-only', '--format=just-symbols', str(module)],
                             check=True, capture_output=True, text=True).stdout.split()
    stray = sorted(n for n in defined if not n.startswith('cm_'))
    if stray:
        raise ValueError(f'{name}: module defines globals outside the cm_* boundary: {stray[:8]}')
    absent = sorted(set(module_exports()) - set(defined))
    if absent:
        raise ValueError(f'{name}: module lacks boundary names opengl32 resolves: {absent}')
    mapping = out / f'{name}-host-symbols.txt'
    mapping.write_text(''.join(f'{n} {name}_host_{n}\n' for n in sorted(defined)))
    renamed = out / f'{name}-host-module.o'
    subprocess.run(['llvm-objcopy', '--redefine-syms=' + str(mapping), str(module), str(renamed)], check=True)
    return renamed


def build(name, out, sanitize=None, jobs=2):
    """The packaged host module of family `name` under out/, rebuilt when it is
    older than its recipe directory, the entry's other recipe inputs,
    sdk/mesa/device.c or this file. Returns (object, kernel unit paths)."""
    entry = require(name)
    recipe_path = ROOT / entry['recipe']
    sources = [*recipe_path.parent.iterdir(), *(ROOT / i for i in entry.get('inputs', ())),
               ROOT / 'sdk/mesa/device.c', Path(__file__)]
    newest = max(p.stat().st_mtime for p in sources if p.is_file())
    out = Path(out)
    renamed = out / f'{name}-host-module.o'
    kernel = [ROOT / k for k in entry.get('kernel', ())]
    if renamed.is_file() and renamed.stat().st_mtime > newest:
        return renamed, kernel
    tier = None if not sanitize else 'undefined' if sanitize == 'undefined' else 'address'
    work = out / f'{name}-module'
    shutil.rmtree(work, ignore_errors=True)
    module = runpy.run_path(str(recipe_path))['build_host_module'](work, sanitize=tier, jobs=jobs)
    packaged = package(module, out, name)
    shutil.rmtree(work, ignore_errors=True)   # the Mesa extract and archives: only the object is kept
    return packaged, kernel
