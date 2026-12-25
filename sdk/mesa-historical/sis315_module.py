"""fx-sis315 round 3: ciukigl-sis315.dll, the WGL module of DRM family 17 (CiukiOS addition).

The Mesa 6.5.3 core (CORE_SOURCES and drivers/common/driverfuncs.c, the units the renderer uses; the
DRI COMMON_SOURCES need a libdrm screen the copied device replaces), the SiS 315/330 renderer
(sis315_emit.c, sis315_render.c, sis315_spans.c), its DRI bootstrap (sis315_dri.c), the module
boundary (sis315_module.c) and sdk/mesa/device.c unchanged, built with the Gallium PE profile and
linked by its link_pe, the same recipe as ciukigl-i740.dll (fx-i740 round 3,
sdk/mesa-historical/i740/build.py build_pe). The pinned archive is extracted and given the same
build-copy patches as the host tests (build.py patch_build_copy, PATCHES.md); upstream files in the
tree are never modified. opengl32 loads the DLL by name for family 17
(sdk/win32/opengl32/module.c gl_module_dll).

  sis315_module.py --pe NEW_DIR [--jobs N]   build NEW_DIR/ciukigl-sis315.dll (at most 2 compilers)
"""
# SPDX-License-Identifier: MIT
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import importlib.util
import runpy
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
HISTORICAL = runpy.run_path(str(HERE / 'build.py'))
MODULE = 'ciukigl-sis315'
RENDERER = [HERE / 'sis315_emit.c', HERE / 'sis315_render.c', HERE / 'sis315_spans.c']
LOADER = [HERE / 'sis315_dri.c', HERE / 'sis315_module.c']
DEVICE = ROOT / 'sdk/mesa/device.c'
PE_PLATFORM = ('pe_runtime.c', 'pe_pthread.c', 'pe_files.c', 'pe_math.c', 'pe_libc.c')


def _profiles():
    spec = importlib.util.spec_from_file_location('ciuki_gallium_profiles', ROOT / 'sdk/gallium/profiles.py')
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


def pe_flags(mesa):
    """Mesa's include directories with the PE profile's toolchain (no host sanitizer, no host
    include path); -O2 with exact IEEE (-ffp-contract=off)."""
    host = HISTORICAL['flags'](mesa)
    includes = [a for i, a in enumerate(host) if a == '-I' or (i and host[i - 1] == '-I')]
    toolchain = [f for f in _profiles().target_flags('pe', 'c') if f not in ('-O2', '-g0')]
    return ['-std=gnu99', '-D_GNU_SOURCE', '-DIN_DRI_DRIVER', '-O2', '-g0', '-ffunction-sections', '-fdata-sections',
            '-fno-strict-aliasing', '-ffp-contract=off', *toolchain, *includes]


def module_archives(out, mesa, flags, quiet, platform, jobs):
    """The Mesa 6.5.3 core archive and the glue archive of one i686 profile."""
    work = []
    core = HISTORICAL['core_sources'](mesa) + [mesa / 'src/mesa/drivers/common/driverfuncs.c']
    for index, source in enumerate(core):
        work.append((out / f'core-{index}.o', source, [*flags, *quiet, '-UIN_DRI_DRIVER']))
    glue_flags = [*flags, '-UIN_DRI_DRIVER', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                  '-Wno-sign-compare', '-Wno-macro-redefined', '-I', str(HERE), '-I', str(ROOT / 'sdk/mesa'),
                  '-I', str(ROOT / 'src/kernel/include')]
    glue = [(out / ('glue-' + s.stem + '.o'), s, glue_flags) for s in RENDERER + LOADER]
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
    core_archive, glue_archive = out / 'libmesa653-core.a', out / 'libsis315-glue.a'
    subprocess.run(['llvm-ar', 'rcsD', str(core_archive), *map(str, core_objects)], check=True)
    subprocess.run(['llvm-ar', 'rcsD', str(glue_archive), *map(str, glue_objects)], check=True)
    return core_archive, glue_archive


def build_pe(out, jobs=2):
    """out/ciukigl-sis315.dll; returns its path. out must not exist."""
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=False)
    mesa = HISTORICAL['extract'](out)
    HISTORICAL['patch_build_copy'](mesa)
    flags = pe_flags(mesa)
    # -w: the 2007 core's idioms under a current clang, not changed behaviour. <strings.h>: glibc's
    # <string.h> declares ffs (main/imports.c _mesa_ffs); the PE C library declares it there only.
    quiet = ['-w', '-include', 'strings.h']
    core_archive, glue_archive = module_archives(out, mesa, flags, quiet, PE_PLATFORM, jobs)
    return _profiles().link_pe(out, glue_archive, [core_archive], MODULE)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--pe', type=Path, required=True, help='new output directory for ciukigl-sis315.dll')
    ap.add_argument('--jobs', type=int, default=2)
    args = ap.parse_args()
    print(build_pe(args.pe, args.jobs))
