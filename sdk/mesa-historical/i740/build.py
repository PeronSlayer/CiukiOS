"""Host build of the Intel740 renderer inside Mesa 6.5.3 (CiukiOS addition).

Uses the pinned historical archive and the flags of sdk/mesa-historical/build.py;
the upstream files are never modified. Probe-only sanitizer exceptions for
upstream undefined behaviour are listed in PATCHES.md (section 'Host probe')."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
HISTORICAL = runpy.run_path(str(HERE.parent / 'build.py'))
SOURCES = [HERE / 'i740_context.c']
# fx-i740 round 3: the DRI bootstrap, the module boundary and the shared copied
# device (sdk/mesa/device.c, compiled unchanged as in every GL module).
LOADER = [HERE / 'i740_dri.c', HERE / 'i740_module.c']
DEVICE = ROOT / 'sdk/mesa/device.c'


def extract(out):
    """The pinned Mesa 6.5.3 tree under out with the listed core change every
    Mesa 6.5.3 family builds with: upstream 8da09e69's bind_array_obj bound
    (sdk/mesa-historical/build.py patch_vbo_bind_array_obj; PATCHES.md)."""
    mesa = HISTORICAL['extract'](out)
    HISTORICAL['patch_vbo_bind_array_obj'](mesa)
    return mesa


def unit_exceptions(source):
    """Upstream Mesa 6.5.3 units whose idioms abort a UBSan run (PATCHES.md)."""
    if source.parent.name == 'swrast':
        return ['-fno-sanitize=shift']          # s_blend.c:150, s_span.c:834 signed shifts
    if source.name == 'ss_context.c':
        return ['-fno-sanitize=undefined']      # SWOffset(): offsetof through a null SWvertex
    return []


def build_core(out, mesa, jobs=2):
    flags = HISTORICAL['flags'](mesa)
    core = HISTORICAL['core_sources'](mesa)
    common = HISTORICAL['common_sources'](mesa)
    work = []
    for index, source in enumerate(core + common):
        extra = ['-UIN_DRI_DRIVER'] if source in core else []
        if source in common:
            source = mesa / 'src/mesa/drivers/dri/s3v' / source.relative_to(mesa / 'src/mesa/drivers/dri')
        work.append((out / f'core-{index}.o', source, extra + unit_exceptions(source)))

    def compile_one(item):
        obj, source, extra = item
        done = subprocess.run(['nice', '-n', '19', 'clang', *flags, *extra, '-c', str(source), '-o', str(obj)],
                              capture_output=True, text=True)
        if done.returncode:
            raise RuntimeError(done.stderr[-4000:])
        return obj

    with ThreadPoolExecutor(jobs) as pool:
        objects = list(pool.map(compile_one, work))
    archive = out / 'core.a'
    subprocess.run(['ar', 'rcs', str(archive), *map(str, objects)], check=True)
    return archive, len(objects)


def loader_flags(mesa):
    """The CiukiOS loader units: warnings are errors; sdk/mesa/device.h brings
    the kernel's abi.h after the C library (its errno names redefine the host's,
    the rule of every GL module: -Wno-macro-redefined)."""
    return [*HISTORICAL['flags'](mesa), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
            '-Wno-sign-compare', '-Wno-macro-redefined', '-I', str(HERE), '-I', str(ROOT / 'sdk/mesa'),
            '-I', str(ROOT / 'src/kernel/include')]


def build_driver(out, mesa, loader=True):
    flags = HISTORICAL['flags'](mesa)
    objects = []
    for source in SOURCES:
        obj = out / (source.stem + '.o')
        subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-sign-compare', '-I', str(HERE), '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    if loader:
        for source in LOADER:
            obj = out / (source.stem + '.o')
            subprocess.run(['clang', *loader_flags(mesa), '-c', str(source), '-o', str(obj)], check=True)
            objects.append(obj)
        obj = out / 'device.o'
        # sdk/mesa/device.c unchanged (its own warning level, as sdk/gallium compiles it)
        subprocess.run(['clang', *HISTORICAL['flags'](mesa), '-Wno-macro-redefined', '-I', str(ROOT / 'sdk/mesa'),
                        '-I', str(ROOT / 'src/kernel/include'), '-c', str(DEVICE), '-o', str(obj)], check=True)
        objects.append(obj)
    return objects


def build_probe(out, mesa, core, driver):
    flags = HISTORICAL['flags'](mesa)
    probe = out / 'i740_mesa_probe.o'
    verify = out / 'i740_3d_verify.o'
    loader = any(o.name == 'i740_dri.o' for o in driver)
    subprocess.run(['clang', *flags, '-Wall', '-Wno-unused-function', '-Wno-macro-redefined', '-I', str(HERE),
                    '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'tests/host'),
                    '-I', str(ROOT / 'sdk/mesa'), *(['-DI740_PROBE_LOADER'] if loader else []), '-c',
                    str(ROOT / 'tests/host/i740_mesa_probe.c'), '-o', str(probe)], check=True)
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(ROOT / 'src/kernel/include'), '-c',
                    str(ROOT / 'src/kernel/drivers/video/i740/i740_3d_verify.c'), '-o', str(verify)], check=True)
    binary = out / 'i740_mesa_probe'
    subprocess.run(['clang', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fuse-ld=lld',
                    str(probe), *map(str, driver), str(verify), str(core), '-lm', '-lpthread', '-o', str(binary)],
                   check=True)
    return binary


# ---- fx-i740 round 3: ciukigl-i740.dll (the WGL module of DRM family 19) ----
# The Mesa 6.5.3 core (CORE_SOURCES and drivers/common/driverfuncs.c, the
# units the renderer uses; the DRI COMMON_SOURCES need a libdrm screen the
# copied device replaces), the renderer, the DRI bootstrap, the module
# boundary and sdk/mesa/device.c, built with the Gallium PE profile and linked
# by its link_pe, as the Voodoo Graphics/Voodoo2 modules are
# (sdk/voodoo/mesa/build.py): opengl32 loads it by name for family 19
# (sdk/win32/opengl32/module.c gl_module_dll).
MODULE = 'ciukigl-i740'
PE_PLATFORM = ('pe_runtime.c', 'pe_pthread.c', 'pe_files.c', 'pe_math.c', 'pe_libc.c')


def _profiles():
    import importlib.util
    import sys
    spec = importlib.util.spec_from_file_location('ciuki_gallium_profiles', ROOT / 'sdk/gallium/profiles.py')
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


def pe_flags(mesa):
    """Mesa's include directories with the PE profile's toolchain (no host
    sanitizer, no host include path); -O2 with exact IEEE (-ffp-contract=off)."""
    host = HISTORICAL['flags'](mesa)
    includes = [a for i, a in enumerate(host) if a == '-I' or (i and host[i - 1] == '-I')]
    toolchain = [f for f in _profiles().target_flags('pe', 'c') if f not in ('-O2', '-g0')]
    return ['-std=gnu99', '-D_GNU_SOURCE', '-DIN_DRI_DRIVER', '-O2', '-g0', '-ffunction-sections', '-fdata-sections',
            '-fno-strict-aliasing', '-ffp-contract=off', *toolchain, *includes]


def _module_archives(out, mesa, flags, quiet, platform, jobs, per_unit=None):
    """The Mesa 6.5.3 core archive and the glue archive (renderer, DRI
    bootstrap, module boundary, sdk/mesa/device.c and the profile's platform
    units) of one i686 profile. per_unit (fx-i740 round 7, host profile only):
    extra flags for an upstream core unit (unit_exceptions)."""
    work = []
    core = HISTORICAL['core_sources'](mesa) + [mesa / 'src/mesa/drivers/common/driverfuncs.c']
    for index, source in enumerate(core):
        extra = per_unit(source) if per_unit else []
        work.append((out / f'core-{index}.o', source, [*flags, *quiet, '-UIN_DRI_DRIVER', *extra]))
    glue_flags = [*flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-sign-compare',
                  '-Wno-macro-redefined', '-I', str(HERE), '-I', str(ROOT / 'sdk/mesa'),
                  '-I', str(ROOT / 'src/kernel/include')]
    glue = [(out / 'glue-i740_context.o', HERE / 'i740_context.c', [*flags, '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-parameter', '-Wno-sign-compare', '-I', str(HERE)])]
    glue += [(out / ('glue-' + s.stem + '.o'), s, glue_flags) for s in LOADER]
    # device.c unchanged, with its PE errno rule (sdk/gallium/profiles.py PE_KERNEL_ERRNO_UNITS)
    glue.append((out / 'glue-device.o', DEVICE, [*flags, '-Wno-macro-redefined', '-I', str(ROOT / 'sdk/mesa'),
                 '-I', str(ROOT / 'src/kernel/include')]))
    glue += [(out / ('glue-' + n.replace('.c', '.o')), ROOT / 'sdk/gallium/platform' / n,
              [*flags, '-Wno-#warnings']) for n in platform]

    def compile_one(item):
        obj, source, cmd = item
        done = subprocess.run(['nice', '-n', '19', 'clang', *cmd, '-c', str(source), '-o', str(obj)],
                              capture_output=True, text=True)
        if done.returncode:
            raise RuntimeError(str(source) + '\n' + done.stderr[-4000:])
        return obj

    with ThreadPoolExecutor(max(1, min(jobs, 2))) as pool:     # lane rule: at most 2 compilers
        core_objects = list(pool.map(compile_one, work))
        glue_objects = list(pool.map(compile_one, glue))
    core_archive, glue_archive = out / 'libmesa653-core.a', out / 'libi740-glue.a'
    subprocess.run(['llvm-ar', 'rcsD', str(core_archive), *map(str, core_objects)], check=True)
    subprocess.run(['llvm-ar', 'rcsD', str(glue_archive), *map(str, glue_objects)], check=True)
    return core_archive, glue_archive


def build_pe(out, jobs=2):
    """out/ciukigl-i740.dll; returns its path. out must not exist."""
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=False)
    mesa = extract(out)
    flags = pe_flags(mesa)
    # -w: the 2007 core's idioms under a current clang, not changed behaviour.
    # <strings.h>: glibc's <string.h> declares ffs (main/imports.c _mesa_ffs);
    # the PE profile's C library declares it in <strings.h> only.
    quiet = ['-w', '-include', 'strings.h']
    core_archive, glue_archive = _module_archives(out, mesa, flags, quiet, PE_PLATFORM, jobs)
    return _profiles().link_pe(out, glue_archive, [core_archive], MODULE)


# ---- fx-i740 round 6: ciuki-i740.o, the native (ciuki-i686 ELF) module ----
# The same units as the PE module, compiled with the installed SDK's ciuki-cc
# ABI (sdk/gallium/profiles.py target_flags('ciuki-i686'): i686 ELF, newlib
# sysroot, no SSE, frame-size warning) and linked as the Gallium native module
# is (profiles.link_native): one relocatable object, the glue whole and the
# core members it reaches, whose only global definitions are the cm_*
# boundary (llvm-objcopy --keep-global-symbols). A native program links it
# with ciuki-cc (static, --no-undefined, --gc-sections). No platform units:
# the SDK's C library has what the PE profile's pe_*.c supply (POSIX threads
# are not used by this core: glapi without PTHREADS). device.c takes its
# native branch: the sparse AGP image is an anonymous PROT_NONE mapping whose
# backed prefix grows by mprotect (CiukiOS proc/uaddr.c ua_mmap/ua_mprotect;
# tests/host/proc/agp_sparse_native_test.c).
NATIVE_MODULE = 'ciuki-i740.o'


def native_flags(mesa):
    """Mesa's include directories with the ciuki-i686 toolchain; -O2 -g with
    exact IEEE (-ffp-contract=off), as the PE module."""
    host = HISTORICAL['flags'](mesa)
    includes = [a for i, a in enumerate(host) if a == '-I' or (i and host[i - 1] == '-I')]
    toolchain = [f for f in _profiles().target_flags('ciuki-i686', 'c') if f not in ('-O2', '-g')]
    return ['-std=gnu99', '-D_GNU_SOURCE', '-DIN_DRI_DRIVER', '-O2', '-g', '-ffunction-sections', '-fdata-sections',
            '-fno-strict-aliasing', '-ffp-contract=off', *toolchain, *includes]


def build_native(out, jobs=2):
    """out/ciuki-i740.o (and out/exports.txt); returns its path. out must not exist."""
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=False)
    mesa = extract(out)
    # -w: the 2007 core's idioms under a current clang (as build_pe)
    core_archive, glue_archive = _module_archives(out, mesa, native_flags(mesa), ['-w'], (), jobs)
    profiles = _profiles()
    names = profiles.exports(glue_archive)
    keep = out / 'exports.txt'
    keep.write_text(''.join(n + '\n' for n in names))
    module, staging = out / NATIVE_MODULE, out / (NATIVE_MODULE + '.new')
    subprocess.run(['ld.lld', '-m', 'elf_i386', '-r', '-o', str(staging), '--whole-archive', str(glue_archive),
                    '--no-whole-archive', str(core_archive)], check=True)
    subprocess.run(['llvm-objcopy', '--keep-global-symbols=' + str(keep), str(staging)], check=True)
    staging.replace(module)
    return module



# ---- fx-i740 round 7: the module on the host, for the WineD3D harness ----
# tests/host/win32/d3d9 (module_family.py) runs Wine's Direct3D over the
# production opengl32, which loads this family's module through its host
# hooks (sdk/win32/opengl32/module.c gl_test_module_*) instead of
# LoadLibraryA. The same units and the same packaging as the native module
# (one relocatable object whose only global definitions are the cm_*
# boundary), built for the host with the harness's sanitizer tier: None (no
# sanitizer), 'undefined' (UBSan) or 'address' (ASan and UBSan, with the
# probe's exceptions for upstream units, PATCHES.md 'Host probe').
HOST_MODULE = 'ciukigl-i740-host.o'


def host_flags(mesa, sanitize=None):
    flags = [f for f in HISTORICAL['flags'](mesa)
             if f not in ('-fsanitize=address,undefined', '-fno-sanitize-recover=all')]
    if sanitize == 'undefined':
        flags += ['-fsanitize=undefined', '-fno-sanitize-recover=all']
    elif sanitize:
        # ASan's section-based globals registration (asan_globals with SHF_LINK_ORDER and
        # __start/__stop symbols) does not survive the relocatable link and the symbol rename:
        # the program crashed in __asan_register_elf_globals. The array registration does.
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                  '-fno-sanitize-address-globals-dead-stripping']
    return flags


def host_unit_exceptions(source):
    """unit_exceptions, and the upstream core's sign-bit tests that WineD3D's
    vertices and matrices reach and the probe does not: main/imports.h
    IS_NEGATIVE/DIFFERENT_SIGNS (`bits & (1<<31)`, tnl clipping) and
    math/m_matrix.c analyse_from_scratch (`1<<31`). Only UBSan's shift-base
    check is dropped, for upstream core units only (PATCHES.md 'Host probe');
    the CiukiOS glue keeps the whole sanitizer set."""
    return [*unit_exceptions(source), '-fno-sanitize=shift-base']


def build_host_module(out, sanitize=None, jobs=2):
    """out/ciukigl-i740-host.o (and out/exports.txt); returns its path. out must not exist."""
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=False)
    mesa = extract(out)
    per_unit = host_unit_exceptions if sanitize else None
    core_archive, glue_archive = _module_archives(out, mesa, host_flags(mesa, sanitize), ['-w'], (), jobs,
                                                  per_unit)
    names = _profiles().exports(glue_archive)
    keep = out / 'exports.txt'
    keep.write_text(''.join(n + '\n' for n in names))
    module, staging = out / HOST_MODULE, out / (HOST_MODULE + '.new')
    subprocess.run(['ld.lld', '-r', '-o', str(staging), '--whole-archive', str(glue_archive),
                    '--no-whole-archive', str(core_archive)], check=True)
    subprocess.run(['llvm-objcopy', '--keep-global-symbols=' + str(keep), str(staging)], check=True)
    staging.replace(module)
    return module


if __name__ == '__main__':
    import argparse
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--pe', type=Path, help='new output directory for ciukigl-i740.dll')
    ap.add_argument('--native', type=Path, help='new output directory for ciuki-i740.o (fx-i740 round 6)')
    ap.add_argument('--host', type=Path, help='new output directory for ciukigl-i740-host.o (fx-i740 round 7)')
    ap.add_argument('--jobs', type=int, default=2)
    args = ap.parse_args()
    if not args.pe and not args.native and not args.host:
        ap.error('--pe, --native or --host')
    if args.pe:
        print(build_pe(args.pe, args.jobs))
    if args.native:
        print(build_native(args.native, args.jobs))
    if args.host:
        print(build_host_module(args.host, jobs=args.jobs))
