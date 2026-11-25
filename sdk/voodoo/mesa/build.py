#!/usr/bin/env python3
"""fx-voodoo12 round 2: offline build of the Mesa 7.7.1 core with fxMesa
(src/mesa/drivers/glide), the GL provider of the 3dfx Voodoo Graphics
(121a:0001) and Voodoo2 (121a:0002) add-in boards.

Upstream recipe. configs/linux-glide builds the core with -DFX -DPTHREADS
and links Glide3x (-lglide3x); src/mesa/sources.mak lists the core
(MESA_SOURCES, GLAPI_SOURCES). 7.7.1's Makefile.mgw (the Windows FX=1
build of fxMesa as opengl32.dll) adds $(GLIDE_DRIVER_SOURCES), a list
7.7.1 no longer defines; every .c file of drivers/glide is that list (the
11 files of the directory). No generator runs: 7.7.1 ships its generated
files (glapi tables, enums.c, program_parse.tab.c, lex.yy.c, slang
library headers). The vendored tree stays read-only; the one adapted unit
(main/enums.c, two bsearch callbacks with their real signature, as
sdk/mesa/build.py adapts Mesa 7.11.2's) is written into the output folder.

Two modules (docs/design/f7-family-3dfx-voodoo.md, fx-voodoo12 section 4):
Glide3x sst1 and cvg export the same symbols and fxMesa takes one Glide
per process, so ciukigl-voodoo1.dll links Glide3x sst1 and
ciukigl-voodoo2.dll Glide3x cvg (round 2 point 5). The core archive is
chip independent; drivers/glide and the CiukiOS frontend (frontend.c, the
cm_* boundary of sdk/mesa/ciuki_mesa.h and device.h) are compiled per chip
against that chip's glide.h. Glide itself comes from the Glide client
recipe (sdk/voodoo/glide/recipe.py, the store seam and the glue replacing
the init library).

Profiles:
  host  clang -m32 static archives for the host tests (Glide assumes
        32-bit pointers): lib/libmesa771.a, lib/libmesa771-fx-<chip>.a.
  pe    the PE DLL of one chip, built as the Gallium modules are
        (sdk/gallium/profiles.py: the MinGW i686 target, its compat/pe
        headers and platform units, link_pe with msvcrt/kernel32 import
        libraries, exports = the cm_* names the glue archive defines).

  build.py --profile host --out DIR
  build.py --profile pe --chip cvg --out DIR     -> DIR/ciukigl-voodoo2.dll
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import fcntl
import importlib.util
import json
import os
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
MESA = ROOT / 'third_party/mesa-7.7.1'
SRC = MESA / 'src/mesa'
GLIDE = ROOT / 'third_party/glide3x'

CHIPS = {
    # chip: (module name, PCI device, Glide3x tree)
    'sst1': ('ciukigl-voodoo1', 0x0001, 'glide3x/sst1'),
    'cvg': ('ciukigl-voodoo2', 0x0002, 'glide3x/cvg'),
}

# configs/linux-glide CFLAGS defines (-DFX: the Glide driver; -DPTHREADS: the
# glapi/glthread variant). USE_EXTERNAL_DXTN_LIB=0: the optional libtxc_dxtn
# that main/texcompress_s3tc.c dlopens at context creation is not shipped
# (and the PE profile has no dlopen: main/dlopen.c answers NULL there), so
# host and PE contexts report the same extensions.
DEFINES = ['-DFX', '-DPTHREADS', '-DUSE_EXTERNAL_DXTN_LIB=0']
# sdk/mesa/build.py conventions for the classic core (upstream adds
# -fno-strict-aliasing in linux-glide; -ffp-contract=off keeps float
# results identical across profiles); 7.7.1 is C89 code built as gnu99.
COMMON = ['-std=gnu99', '-O2', '-ffunction-sections', '-fdata-sections', '-fno-strict-aliasing',
          '-ffp-contract=off']
# Upstream builds with gcc and its default warnings; these are the 2009
# code's idioms under clang 23, not changed behaviour.
QUIET = ['-w']


def _make_lists():
    text = (SRC / 'sources.mak').read_text().replace('\\\n', ' ')
    values = dict(re.findall(r'^([A-Z0-9_-]+)\s*=\s*(.*)$', text, re.M))

    def expand(name):
        out = []
        for tok in values[name].split():
            m = re.fullmatch(r'\$\(([\w-]+)\)', tok)
            out += expand(m.group(1)) if m else [tok]
        return out
    return expand


def core_sources():
    """MESA_SOURCES + GLAPI_SOURCES of src/mesa/sources.mak (C units)."""
    expand = _make_lists()
    units = [s for s in expand('MESA_SOURCES') + expand('GLAPI_SOURCES') if s.endswith('.c')]
    return [SRC / s for s in units]


def fx_sources():
    """drivers/glide: every C unit (Makefile.mgw's GLIDE_DRIVER_SOURCES)."""
    units = sorted((SRC / 'drivers/glide').glob('*.c'))
    if len(units) != 10:
        raise ValueError('drivers/glide no longer has the 10 units of Mesa 7.7.1')
    return units


def includes(chip=None):
    """Mesa's include directories, the compat headers, and for a chip the
    Glide consumer flags of the Glide client recipe: its force-included
    platform header, its include directories (patched copies first) and its
    defines, so glide.h is read exactly as the library was built (the Linux
    configuration on both targets, sdk/voodoo/glide/platform.h)."""
    dirs = [MESA / 'include', SRC, SRC / 'main', HERE / 'compat']
    out = [a for d in dirs for a in ('-I', str(d))]
    if chip:
        recipe = glide_recipe()
        if recipe is None:
            raise FileNotFoundError('sdk/voodoo/glide/recipe.py: the Glide client recipe is needed for ' + chip)
        # -D__linux__ (the library's OS selection) only through
        # compat/glidesys.h: Mesa's own headers must keep the target's view.
        out = ['-include', str(ROOT / 'sdk/voodoo/glide/platform.h')] + out + \
            recipe.includes(ROOT, chip) + [d for d in recipe.defines(chip) if d != '-D__linux__']
    return out


def _profiles():
    spec = importlib.util.spec_from_file_location('ciuki_gallium_profiles', ROOT / 'sdk/gallium/profiles.py')
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


def target_flags(profile, sanitize=False):
    if profile == 'host':
        flags = ['-m32', '-g', '-D_GNU_SOURCE', '-fPIC']
        if sanitize:
            flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                      # 7.7.1 sets bit 31 with `1 << 31` and adds client-array
                      # offsets to a NULL buffer base, as 7.11.2 does
                      # (sdk/mesa/build.py keeps the same two exclusions).
                      '-fno-sanitize=shift,pointer-overflow']
        return flags
    if profile == 'pe':
        # The Gallium PE profile's toolchain and C library headers (its
        # compat/pe pthread.h over kernel32 serves -DPTHREADS).
        return [f for f in _profiles().target_flags('pe', 'c') if f not in ('-O2', '-g0')] + \
            ['-g0', '-include', str(HERE / 'compat-pe/mesa771_pe.h')]
    raise ValueError(profile)


ENUMS_FROM = ('static int compar_name( const char *a, const enum_elt *b )\n{\n'
              '   return _mesa_strcmp( a, & enum_string_table[ b->offset ] );\n}',
              'static int compar_nr( const int *a, const unsigned *b )\n{\n'
              '   return a[0] - all_enums[*b].n;\n}')
ENUMS_TO = ('static int compar_name( const void *key, const void *element )\n{\n'
            '   const char *a = key; const enum_elt *b = element;\n'
            '   return _mesa_strcmp( a, & enum_string_table[ b->offset ] );\n}',
            'static int compar_nr( const void *key, const void *element )\n{\n'
            '   const int *a = key; const unsigned *b = element;\n'
            '   return a[0] - all_enums[*b].n;\n}')


def _unit(folder, src):
    """The file compiled for SRC: the vendored file, or the adapted enums.c."""
    if src != SRC / 'main/enums.c':
        return src
    text = src.read_text()
    for a, b in zip(ENUMS_FROM, ENUMS_TO):
        if a not in text:
            raise ValueError('Mesa 7.7.1 enum callback adaptation no longer matches')
        text = text.replace(a, b)
    out = folder / 'mesa771-enums.c'
    if not out.exists() or out.read_text() != text:
        out.write_text(text)
    return out


def _compile(job):
    obj, cmd = job
    stamp = obj.with_suffix('.cmd')
    dep = obj.with_suffix('.d')
    sig = json.dumps(cmd)
    if obj.exists() and stamp.exists() and stamp.read_text() == sig and dep.exists():
        deps = dep.read_text().replace('\\\n', ' ').split(':', 1)[1].split()
        if all(Path(p).exists() and Path(p).stat().st_mtime <= obj.stat().st_mtime for p in deps):
            return 0
    subprocess.run(cmd, check=True)
    stamp.write_text(sig)
    return 1


def _archive(target, objects):
    staging = target.with_suffix('.a.new')
    staging.unlink(missing_ok=True)
    subprocess.run(['llvm-ar', 'rcsD', str(staging), *map(str, objects)], check=True)
    os.replace(staging, target)
    return target


def _jobs(folder, sources, flags, prefix):
    jobs = []
    for src in sources:
        rel = src.relative_to(ROOT).as_posix() if src.is_relative_to(ROOT) else src.name
        obj = folder / 'obj' / prefix / (rel.replace('/', '_') + '.o')
        obj.parent.mkdir(parents=True, exist_ok=True)
        unit = _unit(folder, src)
        jobs.append((obj, ['clang', *flags, '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(unit), '-o', str(obj)]))
    return jobs


def frontend_flags(profile, chip, sanitize=False):
    """The CiukiOS frontend (MIT, ours): warnings are errors."""
    return [*COMMON, *DEFINES, *target_flags(profile, sanitize), *includes(chip),
            '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'src/kernel/include'),
            '-I', str(ROOT / 'src/kernel/drivers/video/voodoo'),
            f'-DCIUKI_VOODOO_CHIP_DEVICE={CHIPS[chip][1]}', '-Wall', '-Wextra', '-Werror',
            # sdk/mesa/device.h includes ciuki/abi.h after the C library's
            # headers; abi.h redefines POSIX names with the kernel's values
            # (PE: errno names above 34, as the Gallium profile's
            # PE_KERNEL_ERRNO_UNITS; the frontend uses only names below 35,
            # equal in both)
            # (host: glibc's <unistd.h>/<signal.h> names, the same rule).
            '-Wno-macro-redefined']


def build(folder, profile='host', chips=('sst1', 'cvg'), sanitize=False, jobs=4, frontend=True):
    """Compile and archive. Returns {'core': archive, chip: (fx archive,
    frontend archive or None)}."""
    folder = Path(folder).resolve()
    folder.mkdir(parents=True, exist_ok=True)
    with open(folder / '.build.lock', 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        base = [*COMMON, *DEFINES, *target_flags(profile, sanitize), *QUIET]
        work = {'core': _jobs(folder, core_sources(), base + includes(), 'core')}
        for chip in chips:
            work['fx-' + chip] = _jobs(folder, fx_sources(), base + includes(chip), 'fx-' + chip)
            if frontend:
                units = [HERE / 'frontend.c'] + ([ROOT / 'sdk/gallium/platform' / n for n in PE_PLATFORM]
                                                 if profile == 'pe' else [])
                flags = frontend_flags(profile, chip, sanitize)
                fj = []
                for src in units:
                    obj = folder / 'obj' / ('glue-' + chip) / (src.stem + '.o')
                    obj.parent.mkdir(parents=True, exist_ok=True)
                    extra = ['-Wno-#warnings'] if src.parent.name == 'platform' else []
                    fj.append((obj, ['clang', *flags, *extra, '-MMD', '-MF', str(obj.with_suffix('.d')),
                                     '-c', str(src), '-o', str(obj)]))
                work['glue-' + chip] = fj
        everything = [j for js in work.values() for j in js]
        with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
            rebuilt = sum(pool.map(_compile, everything))
        lib = folder / 'lib'
        lib.mkdir(exist_ok=True)
        out = {}
        for name, js in work.items():
            target = lib / ('libmesa771-' + name + '.a' if name != 'core' else 'libmesa771.a')
            if rebuilt or not target.exists():
                _archive(target, [o for o, _ in js])
            out[name] = target
        print(f'Mesa 7.7.1 ({profile}): {len(everything)} units ({rebuilt} compiled) -> {lib}', flush=True)
        return out


# The Gallium PE platform units the module needs (sdk/gallium/profiles.py
# PLATFORM_UNITS['pe'] without the C++ runtime and dlopen: 7.7.1 is C and
# its _mesa_dlopen answers NULL on this target).
PE_PLATFORM = ('pe_runtime.c', 'pe_pthread.c', 'pe_files.c', 'pe_math.c', 'pe_libc.c')


def glide_recipe():
    """The Glide client recipe (sdk/voodoo/glide/recipe.py), or None."""
    path = ROOT / 'sdk/voodoo/glide/recipe.py'
    if not path.exists():
        return None
    spec = importlib.util.spec_from_file_location('ciuki_voodoo_glide_recipe', path)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


def glide_archive(folder, profile, chip, jobs=4):
    """Glide3x of one chip as the module's static library, compiled from the
    Glide client recipe's units with this profile's toolchain flags before
    the recipe's own (its documented use: sources/flags)."""
    recipe = glide_recipe()
    if recipe is None:
        raise FileNotFoundError('sdk/voodoo/glide/recipe.py: the Glide client recipe is not present')
    folder = Path(folder).resolve()
    recipe.patched(ROOT)
    toolchain = target_flags(profile)
    mesa_pe = str(HERE / 'compat-pe/mesa771_pe.h')   # the Mesa units' forced include only
    if mesa_pe in toolchain:
        at = toolchain.index(mesa_pe)
        toolchain = toolchain[:at - 1] + toolchain[at + 1:]
    jobs_list = []
    for src in recipe.sources(ROOT, chip):
        obj = folder / 'obj' / ('glide-' + chip) / (src.relative_to(ROOT).as_posix().replace('/', '_') + '.o')
        obj.parent.mkdir(parents=True, exist_ok=True)
        jobs_list.append((obj, ['clang', '-std=gnu99', '-O2', *toolchain, *recipe.flags(ROOT, chip, src), '-MMD',
                                '-MF', str(obj.with_suffix('.d')), '-c', str(src), '-o', str(obj)]))
    with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        list(pool.map(_compile, jobs_list))
    (folder / 'lib').mkdir(exist_ok=True)
    return _archive(folder / 'lib' / ('libglide3-' + chip + '.a'), [o for o, _ in jobs_list])


def link_pe(folder, chip, archives, glide_archives):
    """ciukigl-voodoo1.dll / ciukigl-voodoo2.dll: the glue archive whole
    (frontend + platform units; its cm_* names are the exports), the fxMesa
    archive, the core and Glide (sdk/gallium/profiles.py link_pe)."""
    name = CHIPS[chip][0]
    libraries = [archives['fx-' + chip], archives['core'], *glide_archives]
    return _profiles().link_pe(Path(folder), archives['glue-' + chip], libraries, name)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=ROOT / 'build/host/voodoo-mesa/build')
    ap.add_argument('--profile', choices=('host', 'pe'), default='host')
    ap.add_argument('--chip', choices=tuple(CHIPS), action='append')
    ap.add_argument('--sanitize', action='store_true')
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--no-frontend', action='store_true')
    args = ap.parse_args()
    chips = tuple(args.chip or CHIPS)
    archives = build(args.out, args.profile, chips, args.sanitize, args.jobs, not args.no_frontend)
    if args.profile == 'pe' and not args.no_frontend:
        recipe = glide_recipe()
        if recipe is None:
            sys.exit('Glide client recipe (sdk/voodoo/glide/recipe.py) not present: module link pending')
        for chip in chips:
            print(link_pe(args.out, chip, archives, [glide_archive(args.out, 'pe', chip, args.jobs)]))
    else:
        print(json.dumps({k: str(v) for k, v in archives.items()}, indent=1))
