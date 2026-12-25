#!/usr/bin/env python3
"""fx-voodoo12 round 3: offline build of the complete Mesa 6.2.1 core with
fxMesa (src/mesa/drivers/glide), the GL provider of the 3dfx Voodoo
Graphics (121a:0001) and Voodoo2 (121a:0002) add-in boards. Lead decision
of round 3 (docs/directives/fx-voodoo12.md): Mesa 6.2.1 is the last official
release whose drivers/glide builds against its own core (round 2 bisect),
used unmodified as a second GL core only for these boards.

Upstream recipe. src/mesa/Makefile builds the stand-alone libGL from
CORE_SOURCES + COMMON_DRIVER_SOURCES + GLIDE_DRIVER_SOURCES (+ the X11, SVGA
and fbdev drivers, not used here) with the configuration's CFLAGS;
configs/linux-glide is the C build (-DFX -DPTHREADS, no USE_X86_ASM, links
-lglide3x); configs/linux-x86-glide adds the x86/MMX/3DNow!/SSE assembly
and src/mesa/Makefile.mgw (the Windows FX=1 build of fxMesa as
opengl32.dll) adds it only with X86=1. CiukiOS follows configs/linux-glide:
the C paths on every target (the modules must run on every i686 of the
hardware baseline and the PE toolchain builds no GNU as sources; the
ASM_C_SOURCES C units are compiled as the upstream list has them, and they
reduce to their portable parts without USE_X86_ASM). src/mesa/sources is
read for the lists; 6.2.1 ships its generated files (glapi tables, enums.c,
the grammar syntax headers), so no generator runs. No unit is adapted: the
vendored tree is compiled as it is.

Flags. The configuration's defines (-DFX -DPTHREADS; -D_GNU_SOURCE stands
for its _POSIX/_SVID/_BSD set on the glibc host); C89 code built as gnu89
(upstream -ansi, with the GNU extensions glibc's headers need on the host);
-O2 instead of upstream's -O3 -ffast-math so that float results are exact
IEEE and identical across profiles (-ffp-contract=off as sdk/mesa/build.py);
-fno-strict-aliasing as the Mesa builds of the tree do.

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
        32-bit pointers): lib/libmesa621.a, lib/libmesa621-fx-<chip>.a,
        lib/libmesa621-glue-<chip>.a, lib/libglide3-<chip>.a.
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
MESA = ROOT / 'third_party/mesa-6.2.1'
SRC = MESA / 'src/mesa'
GLIDE = ROOT / 'third_party/glide3x'
VERSION = '6.2.1'
LIB = 'mesa621'

CHIPS = {
    # chip: (module name, PCI device, Glide3x tree)
    'sst1': ('ciukigl-voodoo1', 0x0001, 'glide3x/sst1'),
    'cvg': ('ciukigl-voodoo2', 0x0002, 'glide3x/cvg'),
}

# configs/linux-glide CFLAGS defines: -DFX (the Glide driver), -DPTHREADS
# (the glapi/glthread variant).
DEFINES = ['-DFX', '-DPTHREADS']
COMMON = ['-std=gnu89', '-O2', '-ffunction-sections', '-fdata-sections', '-fno-strict-aliasing',
          '-ffp-contract=off']
# Upstream builds with gcc 3.x and -Wall (linux-x86-glide) or no warnings
# (linux-glide); these are the 2004 code's idioms under clang 23, not changed
# behaviour.
QUIET = ['-w']
# src/mesa/sources INCLUDE_DIRS (the order upstream passes them).
INCLUDE_DIRS = ('include', 'src/mesa', 'src/mesa/main', 'src/mesa/glapi', 'src/mesa/math', 'src/mesa/tnl',
                'src/mesa/shader', 'src/mesa/swrast', 'src/mesa/swrast_setup')


def _make_lists():
    text = (SRC / 'sources').read_text().replace('\\\n', ' ')
    values = dict(re.findall(r'^([A-Z0-9_-]+)\s*=\s*(.*)$', text, re.M))

    def expand(name):
        out = []
        for tok in values[name].split():
            m = re.fullmatch(r'\$\(([\w-]+)\)', tok)
            out += expand(m.group(1)) if m else [tok]
        return out
    return expand


def core_sources():
    """CORE_SOURCES + COMMON_DRIVER_SOURCES of src/mesa/sources (the
    stand-alone libGL's core and drivers/common/driverfuncs.c, which
    fxapi.c's _mesa_init_driver_functions comes from)."""
    expand = _make_lists()
    units = expand('CORE_SOURCES') + expand('COMMON_DRIVER_SOURCES')
    if any(not s.endswith('.c') for s in units):
        raise ValueError('Mesa 6.2.1 CORE_SOURCES holds a non-C unit')
    return [SRC / s for s in units]


def fx_sources():
    """GLIDE_DRIVER_SOURCES of src/mesa/sources (fxwgl.c is the upstream
    Win32 WGL personality, which opengl32 and the frontend replace)."""
    units = _make_lists()('GLIDE_DRIVER_SOURCES')
    if len(units) != 10:
        raise ValueError('drivers/glide no longer lists the 10 units of Mesa 6.2.1')
    return [SRC / s for s in units]


def includes(chip=None):
    """Mesa's include directories, then for a chip the compat headers and
    the Glide consumer flags of the Glide client recipe: its force-included
    platform header, its include directories (patched copies first) and its
    defines, so glide.h is read exactly as the library was built (the Linux
    configuration on both targets, sdk/voodoo/glide/platform.h)."""
    out = [a for d in INCLUDE_DIRS for a in ('-I', str(MESA / d))]
    if chip:
        recipe = glide_recipe()
        if recipe is None:
            raise FileNotFoundError('sdk/voodoo/glide/recipe.py: the Glide client recipe is needed for ' + chip)
        # -D__linux__ (the library's OS selection) only through
        # compat/glidesys.h: Mesa's own headers must keep the target's view.
        out = ['-include', str(ROOT / 'sdk/voodoo/glide/platform.h')] + out + ['-I', str(HERE / 'compat')] + \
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
                      # The 2004 idioms the UBSan tier would stop on, the
                      # bytes unchanged (ASan still checks every access):
                      # `1 << 31` in int (as sdk/mesa/build.py keeps for
                      # 7.11.2), client-array offsets added to a NULL buffer
                      # base (pointer-overflow, idem), and qsort/bsearch with
                      # typed comparison callbacks cast to the generic type
                      # (main/enums.c:897-963 `(cfunc) compar_name`; the
                      # function sanitizer checks the callee's type).
                      '-fno-sanitize=shift,pointer-overflow,function']
        return flags
    if profile == 'pe':
        # The Gallium PE profile's toolchain and C library headers (its
        # compat/pe pthread.h over kernel32 serves -DPTHREADS).
        return [f for f in _profiles().target_flags('pe', 'c') if f not in ('-O2', '-g0')] + ['-g0']
    raise ValueError(profile)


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
        jobs.append((obj, ['clang', *flags, '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(src), '-o', str(obj)]))
    return jobs


def frontend_flags(profile, chip, sanitize=False):
    """The CiukiOS frontend (MIT, ours): warnings are errors. Mesa's own
    directories are system directories for it (their 2004 headers, e.g.
    glapi.h:120's `const` return type, are not the frontend's warnings)."""
    mesa = {str(MESA / d) for d in INCLUDE_DIRS}
    flags = includes(chip)
    inc = []
    for i, f in enumerate(flags):
        if f in mesa and flags[i - 1] == '-I':
            inc[-1] = '-isystem'
        inc.append(f)
    return ['-std=gnu99', *COMMON[1:], *DEFINES, *target_flags(profile, sanitize), *inc,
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


# The Gallium PE platform units the module needs (sdk/gallium/profiles.py
# PLATFORM_UNITS['pe'] without the C++ runtime and dlopen: 6.2.1 is C and
# loads nothing at run time).
PE_PLATFORM = ('pe_runtime.c', 'pe_pthread.c', 'pe_files.c', 'pe_math.c', 'pe_libc.c')


def build(folder, profile='host', chips=('sst1', 'cvg'), sanitize=False, jobs=4, frontend=True):
    """Compile and archive. Returns {'core': archive, 'fx-<chip>': archive,
    'glue-<chip>': archive}."""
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
            target = lib / (f'lib{LIB}-{name}.a' if name != 'core' else f'lib{LIB}.a')
            if rebuilt or not target.exists():
                _archive(target, [o for o, _ in js])
            out[name] = target
        print(f'Mesa {VERSION} ({profile}): {len(everything)} units ({rebuilt} compiled) -> {lib}', flush=True)
        return out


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


def glide_archive(folder, profile, chip, jobs=4, sanitize=False, extra=()):
    """Glide3x of one chip as the module's static library, compiled from the
    Glide client recipe's units with this profile's toolchain flags before
    the recipe's own (its documented use: sources/flags). extra: flags for
    the upstream Glide units only (the host tests' sanitizer exclusions)."""
    recipe = glide_recipe()
    if recipe is None:
        raise FileNotFoundError('sdk/voodoo/glide/recipe.py: the Glide client recipe is not present')
    folder = Path(folder).resolve()
    recipe.patched(ROOT)
    toolchain = target_flags(profile, sanitize)
    jobs_list = []
    glue_dir = ROOT / 'sdk/voodoo/glide'
    for src in recipe.sources(ROOT, chip):
        obj = folder / 'obj' / ('glide-' + chip) / (src.relative_to(ROOT).as_posix().replace('/', '_') + '.o')
        obj.parent.mkdir(parents=True, exist_ok=True)
        upstream = list(extra) if src.parent != glue_dir else []
        # The private platform parser uses C11 max_align_t. Keep the
        # original Glide profile; compile CiukiOS glue as C17 on both
        # targets, including the host paths whose execution is skipped.
        standard = '-std=gnu17' if src.parent == glue_dir else '-std=gnu99'
        jobs_list.append((obj, ['clang', standard, '-O2', '-fno-strict-aliasing', *toolchain, *upstream,
                                *recipe.flags(ROOT, chip, src), '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(src),
                                '-o', str(obj)]))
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
