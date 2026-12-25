#!/usr/bin/env python3
"""Offline build of the Mesa 21.3.9 Gallium core with the CiukiOS frontend (fx-gpuplat).

The translation units, their flags and the generator commands come from
sdk/gallium/manifest.json, which derive_manifest.py extracted from Mesa's own
meson build of the OSMesa/softpipe composition. No meson, configure probe or
target executable runs here. Generators are upstream Python (with the
vendored Mako in third_party/python-mako), bison and flex, run on the build
host into the output folder; the vendored tree stays read-only.

Output (folder):
  gen/                generated sources and headers (meson's build tree layout)
  obj/<library>/      objects, one per manifest unit
  lib/<library>.a     the upstream static libraries, as meson names them
                      (core, then the lanes: libr300, libradeonwinsys,
                      libgalliumvl_stub, and libdrm_radeon from libdrm 2.4.110;
                      libsvga, libsvgadrm; libi915, libi915drm and
                      libdrm_intel from libdrm 2.4.110)
  lib/libciuki-gallium-glue.a   the CiukiOS frontend, winsys, family registry
                      and the thin libdrm personality
  libciuki-gallium.so (host profile) the module: everything above, exporting
                      only the private cm_* boundary (sdk/mesa/ciuki_mesa.h)

Profiles: 'host' is the oracle's own configuration (Linux build host);
'ciuki-i686' (native CiukiOS programs: one relocatable object exporting only
cm_*) and 'pe' (Win32: one DLL per nominated family) are the CiukiOS i686
profiles of sdk/gallium/profiles.py (docs/design/gpu-platform-complete.md
7.6 and 13.3): `build.py --profile ciuki-i686 --out DIR`.
"""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import argparse
import fcntl
import hashlib
import json
import os
import shlex
import shutil
import subprocess
import sys

import importlib.util


def _load_profiles():
    """sdk/gallium/profiles.py, without writing bytecode into the tree."""
    spec = importlib.util.spec_from_file_location('ciuki_gallium_profiles', Path(__file__).resolve().parent / 'profiles.py')
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


profiles = _load_profiles()

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
MESA = ROOT / 'third_party/mesa-21.3.9'
MAKO = ROOT / 'third_party/python-mako'
MANIFEST = HERE / 'manifest.json'
# libdrm 2.4.110 (fx-nv30 round 8: one tree for every family, the radeon
# subset of fx-r300 and the nouveau subset of fx-nv30, libdrm's own layout;
# fx-i915 round 9: and the intel subset of fx-i915).
LIBDRM = ROOT / 'third_party/libdrm-2.4.110'
LIBDRM_NV = LIBDRM   # fx-nv30's name for the same tree (libdrm_nouveau, nouveau_drm.h)
LIBDRM_INTEL_TREE = LIBDRM   # fx-i915's name for the same tree (libdrm_intel, i915_drm.h)

# Archives of libOSMesa.so.8.0.0 in the oracle's build.ninja, linked as
# meson does, inside --start-group/--end-group (the glue comes first).
LINK_ORDER = ['libosmesa_st', 'libmesa_gallium', 'libmesa_common', 'libmesa_sse41', 'libglsl', 'libglcpp',
              'libgallium', 'libws_null', 'libsoftpipe', 'libnir', 'libcompiler', 'libglapi_static',
              'libmesa_format', 'libmesa_util',
              # fx-svga round 2: the svga pipe driver and its DRM winsys (Mesa's
              # libgallium_dri links them for -Dgallium-drivers=svga:
              # src/gallium/targets/dri/meson.build, driver_svga).
              'libsvga', 'libsvgadrm',
              # fx-i915 (gen3): the i915 pipe driver, its DRM winsys (Mesa's
              # driver_i915 = libi915 + libi915drm, src/gallium/meson.build,
              # which the dri target links for -Dgallium-drivers=i915) and
              # libdrm_intel (LIBDRM_INTEL below), which the winsys calls.
              'libi915', 'libi915drm', 'libdrm_intel',
              # fx-nv30: the Gallium nouveau driver and winsys (Mesa's
              # driver_nouveau: link_with libnouveauwinsys, libnouveau) and
              # libdrm 2.4.110 libdrm_nouveau, which they link. They also
              # reference the video-layer stubs (libgalliumvl_stub, in
              # LANE_LINK below: auxiliary/meson.build:547-556, linked by
              # upstream targets without a video front end).
              'libnouveauwinsys', 'libnouveau', 'libdrm_nouveau',
              # fx-chromeh6 part 4 (owner decision D1): the VIA Chrome9
              # Gallium driver of Mesa 26.2.2 back-ported onto this core
              # (chrome9_commands below; upstream links it as driver_chrome9,
              # drivers/chrome9/meson.build).
              'libchrome9']

# Lane archives (fx-r300): the Gallium r300 driver, the radeon DRM winsys and
# upstream's video stub (manifest libraries after the core, see
# derive_manifest.py LANE_LIBRARIES), then libdrm_radeon (LIBDRM_RADEON below).
# The dri target links them the same way (src/gallium/targets/dri/meson.build,
# driver_r300 = libr300 + libradeonwinsys, src/gallium/meson.build:69-72).
LANE_LINK = ['libr300', 'libradeonwinsys', 'libgalliumvl_stub', 'libdrm_radeon']

# CiukiOS glue (platform code, MIT): frontend, software winsys, families;
# fx-gpuplat round 2: the libdrm personality, the device registry with the
# CONTROL_REF wire of the hardware families, and the copied-device adapter
# of the classic module (sdk/mesa/device.c, compiled unchanged into both
# modules: docs/design/gpu-platform-complete.md 7.2); fx-r300: the r300
# family (r300.c, on the personality since round 3; its round-2 thin
# personality drm_thin.c is gone).
GLUE = ['frontend.c', 'winsys_sw.c', 'softpipe.c', 'families.c', 'libdrm.c', 'drm_wire.c', '../mesa/device.c',
        'r300.c',
        # fx-svga round 2: the VMware SVGA3D family; round 3: the buffer
        # object behind its READ transfers (the GPU present, decision S11.2).
        'svga.c', 'svga_transfer.c',
        # fx-i915 (gen3): the Intel 915/945 family (CG_FAMILY_I915).
        'i915.c',
        # fx-nv30: the nv30 family (sdk/gallium/nouveau) on the personality.
        'nouveau/nv30_family.c',
        # fx-chromeh6 part 4: the VIA Chrome9 family (CG_FAMILY_CHROME9).
        'chrome9.c']

# Forced includes per library (C units only). fx-svga round 2: the svga/drm
# winsys maps buffer objects with os_mmap/os_munmap on its DRM descriptor
# (vmw_screen_ioctl.c:691, :664, :717; util/os_mman.h inlines mmap/munmap),
# bound to the libdrm personality by drm_platform.h as
# docs/design/gpu-platform-complete.md 7.4 specifies (listed in
# third_party/mesa-21.3.9/PATCHES.md). Its other descriptor calls (fstat,
# os_dupfd_cloexec, close) act on the personality's real descriptor.
# fx-r300 round 3: the radeon winsys maps buffer objects with os_mmap on its
# DRM descriptor the same way (src/gallium/winsys/radeon/drm/radeon_drm_bo.c:473,
# unmaps at 373 and 605; os_mmap is mmap, src/gallium/auxiliary/os/os_mman.h:61-62);
# drm_platform.h turns a mapping of a DRM descriptor into a CG_DRM_IOCTL_MAP
# request and hands every other mapping to the C library. libr300 and
# libdrm_radeon (radeon_surface.c) map nothing.
# fx-i915 (gen3): the i915 winsys reads the device ID with ioctl(2) on its DRM
# descriptor (src/gallium/winsys/i915/drm/i915_drm_winsys.c:27), and
# libdrm_intel maps buffer objects with drm_mmap/drm_munmap (libdrm 2.4.110
# intel/intel_bufmgr_gem.c:1515, 3423; 1160-1169, 1258-1268) and sets tiling
# with ioctl(2) (2509): drm_platform.h and drm_platform_ioctl.h bind the three
# calls to the personality (cg_drm_mmap, cg_drm_munmap, cg_drm_ioctl). libi915
# makes no system call of its own.
LIBRARY_FORCED_INCLUDES = {'libsvgadrm': ['-include', str(HERE / 'drm_platform.h')],
                           'libradeonwinsys': ['-include', str(HERE / 'drm_platform.h')],
                           'libi915drm': ['-include', str(HERE / 'drm_platform_ioctl.h')],
                           'libdrm_intel': ['-include', str(HERE / 'drm_platform.h'),
                                            '-include', str(HERE / 'drm_platform_ioctl.h')]}

# fx-nv30: libdrm 2.4.110 libdrm_nouveau, compiled unchanged as libdrm's
# meson build does (nouveau/meson.build: nouveau.c, pushbuf.c, bufctx.c,
# abi16.c; include_directories inc_root, inc_drm; gnu_symbol_visibility
# hidden; libdrm_c_args of meson.build:236-244). meson's generated config.h
# (meson.build:205-296, forced with -include) is spelled out as the
# defines it holds for this host profile. drm_platform.h (fx-gpuplat's
# forced include) binds drm_mmap/drm_munmap (libdrm_macros.h:57-60) to the
# shared personality (libdrm.c).
LIBDRM_NOUVEAU = {
    'sources': ['nouveau/nouveau.c', 'nouveau/pushbuf.c', 'nouveau/bufctx.c', 'nouveau/abi16.c'],
    'includes': [LIBDRM_NV, LIBDRM_NV / 'include/drm'],
    'defines': ['-D_GNU_SOURCE=1', '-DHAVE_VISIBILITY=1', '-DHAVE_LIBDRM_ATOMIC_PRIMITIVES=1',
                '-DHAVE_LIB_ATOMIC_OPS=0', '-DHAVE_SYS_SYSCTL_H=0', '-DHAVE_SYS_SELECT_H=1',
                '-DHAVE_ALLOCA_H=1', '-DMAJOR_IN_SYSMACROS=1', '-DHAVE_OPEN_MEMSTREAM=1', '-DUDEV=0',
                '-DHAVE_EXYNOS=0', '-DHAVE_FREEDRENO_KGSL=0', '-DHAVE_INTEL=0', '-DHAVE_NOUVEAU=1',
                '-DHAVE_RADEON=0', '-DHAVE_VC4=0', '-DHAVE_VMWGFX=0', '-DHAVE_CAIRO=0', '-DHAVE_VALGRIND=0'],
    'flags': ['-std=gnu99', '-O2', '-fPIC', '-fvisibility=hidden', '-pthread', '-Wall', '-Wsign-compare',
              '-Werror=undef', '-Werror=implicit-function-declaration', '-Wpointer-arith', '-Wwrite-strings',
              '-Wstrict-prototypes', '-Wmissing-prototypes', '-Wmissing-declarations', '-Wnested-externs',
              '-Wpacked', '-Wswitch-enum', '-Wmissing-format-attribute', '-Wstrict-aliasing=2', '-Winit-self',
              '-Winline', '-Wshadow', '-Wdeclaration-after-statement', '-Wold-style-definition',
              '-Wno-unused-parameter', '-Wno-attributes', '-Wno-long-long', '-Wno-missing-field-initializers'],
}

# Host-profile adaptations of the build host (glibc 2.43+ with clang), applied
# to every C unit; the vendored bytes are unchanged (third_party/mesa-21.3.9/PATCHES.md).
HOST_C_EXTRA = ['-include', str(HERE / 'compat/host_glibc_c11.h'),
                '-Wno-error=incompatible-pointer-types-discards-qualifiers']

# Sanitizer tier. UBSan's `function` check (clang 17+ for C) traps on Mesa's
# deliberate function-pointer casts (glapi no-op dispatch, qsort/compare
# adapters); `shift` and `pointer-overflow` trap on upstream idioms the
# classic recipe already exempts (sdk/mesa/build.py). Everything else of
# address,undefined stays fatal.
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
            '-fno-sanitize=function,shift,pointer-overflow', '-fno-omit-frame-pointer']
# Upstream units only: util/list.h's LIST_FOR_EACH_ENTRY starts from
# `pos = NULL` and list_container_of takes `&(sample)->member` of it
# (src/util/list.h:178-192), which UBSan's `null` check reports as a member
# access through NULL; at -O1 the `object-size` check reports the same
# expression. A real NULL dereference still faults and out-of-bounds
# accesses stay fatal under ASan; the CiukiOS glue and the tests keep both
# checks.
UPSTREAM_SANITIZE = ['-fno-sanitize=null,object-size']
# Per-unit exemptions. rtasm_x86sse.c is the x86 runtime assembler of the
# translate_sse vertex-fetch code generator: emit_1i (line 194-199) stores a
# 32-bit immediate at the current byte of the instruction stream, which is
# how x86 encodes it; UBSan's `alignment` check reports every such store.
# (fx-r300's round-3 ASan exemption of st_translate_program is gone: the
# listed patch below bounds that copy, so the r300 TGSI path runs fully checked.)
UNIT_SANITIZE = {'src:src/gallium/auxiliary/rtasm/rtasm_x86sse.c': ['-fno-sanitize=alignment']}


# Per-library exemptions of the lane libraries. libr300: the r300 shader
# compiler grows its lists with memcpy(new, old, size * count) while the old
# list may still be NULL with count 0 (compiler/radeon_code.c:71
# rc_constants_add, the first constant), which UBSan's nonnull-attribute
# check reports; a zero-length copy touches no memory, and ASan keeps every
# real access checked.
LIBRARY_SANITIZE = {'libr300': ['-fno-sanitize=nonnull-attribute']}

# Listed changes to upstream code (third_party/mesa-21.3.9/PATCHES.md,
# "Changes to upstream files"): unified diffs against the vendored tree,
# applied exactly (--fuzz=0) to a copy in build/external, which every
# profile and tier compiles in place of the vendored file; the vendored
# files stay byte-identical to the release archive. The copy is compiled
# with -iquote of the vendored file's directory, so its quoted includes
# resolve as they do for the original.
# fx-svga round 3 (decision S11.13 of docs/design/f7-family-vmware-svga3d.md):
# st_translate_program copied sizeof its own inputMapping[VARYING_SLOT_TESS_MAX]
# from the caller's smaller array (st_glsl_to_tgsi.cpp:6705; callers
# st_program.c:626 VERT_ATTRIB_MAX, :1058 VARYING_SLOT_MAX): the copy takes
# only the caller's entries. No sanitizer exemption remains for it.
# fx-chromeh6 part 4: the VIA Chrome9 upstream core patches
# (third_party/via-chrome9-f27a5925/patches/mesa-{draw-*,nir-sincos,
# st-clip-planes,st-depth-preflight}.patch) ported onto 21.3.9, and 0008,
# the Mesa 25.0+ unshifted varying slots the back-ported driver reads; each
# patch names its effect on the other drivers (third_party/mesa-21.3.9/
# PATCHES.md lists them, and why the other upstream core patches have no
# 21.3.9 port).
PATCHES = {'src:src/mesa/state_tracker/st_glsl_to_tgsi.cpp': ('0001-st-glsl-to-tgsi-bound-the-input-mapping-copy.patch',),
           'src:src/gallium/auxiliary/draw/draw_pipe_wide_point.c': ('0002-draw-wide-point-gl.patch',),
           'src:src/gallium/auxiliary/draw/draw_pipe_validate.c': ('0003-draw-zero-wide-line-threshold.patch',),
           'src:src/gallium/auxiliary/draw/draw_fs.c': ('0004-draw-fs-scan-texcoord-cap.patch',),
           # a generator script: generate() runs the patched copy
           'src:src/compiler/nir/nir_opt_algebraic.py': ('0005-nir-algebraic-sincos-constant-args.patch',),
           'src:src/mesa/state_tracker/st_context.c': ('0006-st-lowered-clip-planes-dirty-constants.patch',),
           # fx-chromeh6 part 6 (lead decision 5): a second entry point,
           # installed for the Chrome9 family only (frontend.c cm_create,
           # cg_family.proxy_depth_level0); st_TestProxyTexImage unchanged
           'src:src/mesa/state_tracker/st_cb_texture.c': ('0007-st-proxy-depth-teximage-level-zero.patch',),
           # the 26.2.2 varying slots for a finalize_nir driver (Chrome9)
           'src:src/mesa/state_tracker/st_glsl_to_nir.cpp': ('0008-st-finalize-nir-unshifted-varying-slots.patch',),
           # fx-chromeh6 part 7 (review r2 finding 2): a header, see HEADER_PATCHES
           'src:src/gallium/auxiliary/nir/nir_to_tgsi_info.h': ('0009-gallium-nir-tgsi-scan-without-draw-llvm.patch',)}
PATCHED = ROOT / 'build/external/mesa-21.3.9-ciuki'

# fx-chromeh6 part 7 (review r2 finding 2, core patch 0009): a listed change
# to an upstream header. patched() materializes it in PATCHED as it does a
# unit; every manifest unit that includes the header (HEADER_PATCHES: the
# header and its includers, checked against every unit's #include lines by
# tests/host/test_gallium_core.py check_header_patches) is compiled with
# -include of the patched copy first, in every profile and tier, so the
# header's include guard keeps the vendored copy out whichever directory the
# unit includes it from (nir_to_tgsi_info.c includes it from its own
# directory, which the compiler searches before any -I or -iquote). 0009
# makes nir_tgsi_scan_shader a real declaration, and its definition,
# nir_to_tgsi_info.c, is a libgallium unit (derive_manifest.py DEVIATIONS).
HEADER_PATCHES = {'src:src/gallium/auxiliary/nir/nir_to_tgsi_info.h': (
    'src:src/gallium/auxiliary/draw/draw_fs.c', 'src:src/gallium/auxiliary/draw/draw_gs.c',
    'src:src/gallium/auxiliary/draw/draw_tess.c', 'src:src/gallium/auxiliary/nir/nir_to_tgsi_info.c')}


def header_forced(src):
    """-include of the patched copy of every listed header the unit `src`
    includes (HEADER_PATCHES)."""
    out = []
    for header, units in HEADER_PATCHES.items():
        if src in units:
            out += ['-include', str(patched(header))]
    return out


def manifest():
    return json.loads(MANIFEST.read_text())


def _substitute(token, gen, relative=False):
    """A manifest command token on this host. relative: as meson writes them
    (the build tree is the working directory, the source tree a relative
    path), so bison/flex #line directives and include guards do not depend on
    where the checkout lives."""
    src = os.path.relpath(MESA, gen) if relative else str(MESA)
    build = '.' if relative else str(gen)
    if relative:
        token = token.replace('${BUILD}/', '')
    return (token.replace('${SRC}', src).replace('${BUILD}', build)
            .replace('${PYTHON}', sys.executable).replace('${BISON}', 'bison').replace('${FLEX}', 'flex'))


def _generator_env():
    env = dict(os.environ)
    env['PYTHONPATH'] = str(MAKO)
    env['PYTHONDONTWRITEBYTECODE'] = '1'  # never write __pycache__ into third_party
    env['PYTHONWARNINGS'] = 'ignore'      # upstream docstrings with invalid escapes (Python 3.12+)
    for key in ('CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH', 'LIBRARY_PATH'):
        env.pop(key, None)
    return env


def generate(folder, m=None):
    """Run every upstream generator whose outputs are missing or older than its inputs."""
    m = m or manifest()
    gen = Path(folder).resolve() / 'gen'
    gen.mkdir(parents=True, exist_ok=True)
    env = _generator_env()
    produced = {o: g for g in m['generators'] for o in g['outputs']}
    done = set()

    def path(ref):
        if ref in PATCHES:
            return patched(ref)
        kind, rel = ref.split(':', 1)
        return (MESA if kind == 'src' else gen) / rel

    def script(token):
        """fx-chromeh6 part 4: a generator script with a listed change
        (PATCHES) runs from its patched copy; its sibling modules stay the
        vendored ones (PYTHONPATH, after the script's own directory)."""
        ref = 'src:' + token[len('${SRC}/'):] if token.startswith('${SRC}/') else None
        return (str(patched(ref)), str(MESA / ref[4:]).rsplit('/', 1)[0]) if ref in PATCHES else (None, None)

    def run(g):
        key = g['outputs'][0]
        if key in done:
            return
        for ref in g['inputs']:
            if ref.startswith('gen:') and ref[4:] in produced:
                run(produced[ref[4:]])
        outputs = [gen / o for o in g['outputs']]
        inputs = [path(r) for r in g['inputs']] + [Path(_substitute(a, gen)) for a in g['argv']
                                                    if a.startswith('${SRC}/') and a.endswith('.py')]
        newest = max((p.stat().st_mtime for p in inputs if p.is_file()), default=0)
        if not all(o.exists() and o.stat().st_mtime >= newest for o in outputs):
            for o in outputs:
                o.parent.mkdir(parents=True, exist_ok=True)
            argv, run_env = [], env
            for a in g['argv']:
                copy, siblings = script(a)
                argv.append(copy or _substitute(a, gen, relative=True))
                if siblings:
                    run_env = dict(env, PYTHONPATH=os.pathsep.join((siblings, env['PYTHONPATH'])))
            if g['capture']:
                result = subprocess.run(argv, cwd=gen, env=run_env, check=True, stdout=subprocess.PIPE)
                target = Path(_substitute(g['capture'], gen))
                staging = target.with_suffix(target.suffix + '.new')
                staging.write_bytes(result.stdout)
                os.replace(staging, target)
            else:
                subprocess.run(argv, cwd=gen, env=run_env, check=True)
            missing = [str(o) for o in outputs if not o.exists()]
            if missing:
                raise RuntimeError('generator did not write ' + ', '.join(missing))
        done.add(key)

    for g in m['generators']:
        run(g)
    return gen


# System include directories of the oracle host (meson dependency()
# objects) and the vendored headers that stand for them here. Anything else
# fails the build rather than reading the build host's headers.
# fx-nv30: the oracle compiled the nouveau units against the host's
# libdrm_nouveau (pkg-config Cflags -I.../libdrm/nouveau); the pinned
# libdrm 2.4.110 tree stands for it, with its include/drm directory for
# nouveau_drm.h (installed beside drm.h upstream, include/drm/meson.build).
SYSTEM_INCLUDES = {'/usr/include/libdrm': (LIBDRM / 'include/drm', LIBDRM),
                   '/usr/include/libdrm/nouveau': (LIBDRM_NV / 'nouveau', LIBDRM_NV / 'include/drm')}
# The lane libraries compiled against the oracle host's libdrm_radeon
# development files (/usr/include/libdrm: radeon_drm.h, radeon_surface.h,
# drm.h, drm_mode.h; /usr/include/xf86drm.h from the default path). Here they
# read the pinned libdrm 2.4.110 copies instead (gpu-platform-complete.md 7.4:
# the cached 2.4.110 release is the libdrm pin), in libdrm's own layout. The
# core units also use the same 2.4.110 tree (Round 10).
LANE_SYSTEM_INCLUDES = {'/usr/include/libdrm': [LIBDRM / 'radeon', LIBDRM / 'include/drm', LIBDRM]}
LANE_SYSTEM_LIBRARIES = ('libr300', 'libradeonwinsys')
# fx-i915 (gen3): libi915drm compiled against the oracle host's libdrm_intel
# development files (/usr/include/libdrm: intel_bufmgr.h; xf86drm.h from the
# default path); here it reads the pinned libdrm 2.4.110 copies of
# third_party/libdrm-2.4.110 in libdrm's own layout (its intel subset).
LIBRARY_SYSTEM_INCLUDES = {'libi915drm': {'/usr/include/libdrm': [LIBDRM_INTEL_TREE / 'intel',
                                                                  LIBDRM_INTEL_TREE / 'include/drm',
                                                                  LIBDRM_INTEL_TREE]}}

# libdrm_radeon's radeon_surface.c (libdrm 2.4.110, unchanged), compiled as
# libdrm's meson build compiles it: the compiler arguments of a meson 1.3.2 build of
# libdrm-2.4.110.tar.xz configured with -Dradeon=true and every other driver,
# libkms, udev, valgrind, cairo-tests, man-pages and install-test-programs off
# (compile_commands.json of that build), and its generated config.h.
LIBDRM_RADEON = {
    'sources': ['radeon/radeon_surface.c'],
    'includes': [LIBDRM / 'radeon', LIBDRM, LIBDRM / 'include/drm'],
    'flags': ['-fvisibility=hidden', '-D_FILE_OFFSET_BITS=64', '-Wall', '-std=c99', '-O3', '-fPIC',
              '-Wsign-compare', '-Werror=undef', '-Werror=implicit-function-declaration', '-Wpointer-arith',
              '-Wwrite-strings', '-Wstrict-prototypes', '-Wmissing-prototypes', '-Wmissing-declarations',
              '-Wnested-externs', '-Wpacked', '-Wswitch-enum', '-Wmissing-format-attribute', '-Wstrict-aliasing=2',
              '-Winit-self', '-Winline', '-Wshadow', '-Wdeclaration-after-statement', '-Wold-style-definition',
              '-Wno-unused-parameter', '-Wno-attributes', '-Wno-long-long', '-Wno-missing-field-initializers'],
    'config_h': ''.join(f'#define {k} {v}\n' for k, v in (
        ('HAVE_ALLOCA_H', 1), ('HAVE_CAIRO', 0), ('HAVE_EXYNOS', 0), ('HAVE_FREEDRENO_KGSL', 0), ('HAVE_INTEL', 0),
        ('HAVE_LIBDRM_ATOMIC_PRIMITIVES', 1), ('HAVE_LIB_ATOMIC_OPS', 0), ('HAVE_NOUVEAU', 0),
        ('HAVE_OPEN_MEMSTREAM', 1), ('HAVE_RADEON', 1), ('HAVE_SYS_SELECT_H', 1), ('HAVE_SYS_SYSCTL_H', 0),
        ('HAVE_VALGRIND', 0), ('HAVE_VC4', 0), ('HAVE_VISIBILITY', 1), ('HAVE_VMWGFX', 0),
        ('MAJOR_IN_SYSMACROS', 1), ('UDEV', 0), ('_GNU_SOURCE', 1))),
}

# fx-i915 (gen3): libdrm_intel (libdrm 2.4.110 intel/meson.build: the six
# units below, unchanged), compiled as libdrm's meson build compiles it: the
# compiler arguments of a meson 1.3.2 build of libdrm-2.4.110.tar.xz
# configured with
#   meson setup <dir> libdrm-2.4.110 --buildtype=release -Dintel=true -Dradeon=false
#     -Damdgpu=false -Dnouveau=false -Dvmwgfx=false -Dfreedreno=false -Dvc4=false
#     -Dlibkms=false -Dcairo-tests=false -Dman-pages=false -Dvalgrind=false
#     -Dudev=false -Dinstall-test-programs=false
# (compile_commands.json of that build, target intel/libdrm_intel.so.1.0.0),
# and its generated config.h. Not taken from the oracle: -DWITH_GZFILEOP, a
# compile flag of the oracle host's libpciaccess package (pkg-config
# pciaccess; no libdrm source reads it), and libpciaccess itself: the one
# header intel_bufmgr.c includes from it is sdk/gallium/compat/i915/pciaccess.h
# (the four functions are answered by sdk/gallium/i915.c). The xf86drm
# functions the units call are the personality's (libdrm.c).
LIBDRM_INTEL = {
    'tree': LIBDRM_INTEL_TREE,
    'config': 'libdrm-2.4.110-intel',   # build/.../gen/<config>/config.h: its own answers (HAVE_INTEL)
    'sources': ['intel/intel_bufmgr.c', 'intel/intel_bufmgr_fake.c', 'intel/intel_bufmgr_gem.c',
                'intel/intel_decode.c', 'intel/mm.c', 'intel/intel_chipset.c'],
    'includes': [LIBDRM_INTEL_TREE / 'intel', LIBDRM_INTEL_TREE, LIBDRM_INTEL_TREE / 'include/drm',
                 HERE / 'compat/i915'],
    'flags': LIBDRM_RADEON['flags'],
    'config_h': ''.join(f'#define {k} {v}\n' for k, v in (
        ('HAVE_ALLOCA_H', 1), ('HAVE_CAIRO', 0), ('HAVE_EXYNOS', 0), ('HAVE_FREEDRENO_KGSL', 0), ('HAVE_INTEL', 1),
        ('HAVE_LIBDRM_ATOMIC_PRIMITIVES', 1), ('HAVE_LIB_ATOMIC_OPS', 0), ('HAVE_NOUVEAU', 0),
        ('HAVE_OPEN_MEMSTREAM', 1), ('HAVE_RADEON', 0), ('HAVE_SYS_SELECT_H', 1), ('HAVE_SYS_SYSCTL_H', 0),
        ('HAVE_VALGRIND', 0), ('HAVE_VC4', 0), ('HAVE_VISIBILITY', 1), ('HAVE_VMWGFX', 0),
        ('MAJOR_IN_SYSMACROS', 1), ('UDEV', 0), ('_GNU_SOURCE', 1))),
}
LIBDRM_RADEON.update({'tree': LIBDRM, 'config': 'libdrm-2.4.110'})
# The libdrm family libraries of the module, by archive name.
LIBDRM_LIBRARIES = {'libdrm_radeon': LIBDRM_RADEON, 'libdrm_intel': LIBDRM_INTEL}


def _system_includes(rel):
    """The vendored directories one oracle system include directory stands
    for (fx-nv30: a tuple maps one directory to several)."""
    if rel not in SYSTEM_INCLUDES:
        raise ValueError('unmapped system include directory in the manifest: ' + rel)
    mapped = SYSTEM_INCLUDES[rel]
    return [str(p) for p in (mapped if isinstance(mapped, tuple) else (mapped,))]


def _include(ref, gen):
    kind, rel = ref.split(':', 1)
    if kind == 'sys':
        return _system_includes(rel)[0]
    return str((MESA if kind == 'src' else gen) / rel)


def _includes(ref, gen, lib=None):
    """The directories one manifest include stands for in this library."""
    kind, rel = ref.split(':', 1)
    if kind == 'sys' and lib in LIBRARY_SYSTEM_INCLUDES:
        if rel not in LIBRARY_SYSTEM_INCLUDES[lib]:
            raise ValueError('unmapped lane system include directory in the manifest: ' + rel)
        return [str(d) for d in LIBRARY_SYSTEM_INCLUDES[lib][rel]]
    if kind == 'sys' and lib in LANE_SYSTEM_LIBRARIES:
        if rel not in LANE_SYSTEM_INCLUDES:
            raise ValueError('unmapped lane system include directory in the manifest: ' + rel)
        return [str(d) for d in LANE_SYSTEM_INCLUDES[rel]]
    if kind == 'sys':
        return _system_includes(rel)
    return [_include(ref, gen)]


def _source(ref, gen):
    kind, rel = ref.split(':', 1)
    return (MESA if kind == 'src' else gen) / rel


def patched(ref):
    """The patched copy of a vendored unit or header (PATCHES), rebuilt when
    the vendored file or a patch changes."""
    rel = ref.split(':', 1)[1]
    src = MESA / rel
    patches = [HERE / 'patches' / n for n in PATCHES[ref]]
    key = hashlib.sha256(src.read_bytes() + b''.join(p.read_bytes() for p in patches)).hexdigest()
    out = PATCHED / rel
    stamp = out.with_name(out.name + '.stamp')
    if out.is_file() and stamp.is_file() and json.loads(stamp.read_text()).get('key') == key:
        return out
    out.parent.mkdir(parents=True, exist_ok=True)
    staging = out.with_name(out.name + '.new')
    shutil.copyfile(src, staging)
    for patch in patches:
        subprocess.run(['patch', '--batch', '--fuzz=0', '--no-backup-if-mismatch', '-i', str(patch), str(staging)],
                       check=True, stdout=subprocess.DEVNULL)
    os.replace(staging, out)
    stamp.write_text(json.dumps({'key': key}) + '\n')
    return out


def _toolchain(lang):
    return {'c': 'clang', 'asm': 'clang', 'c++': 'clang++'}[lang]


def unit_commands(folder, profile='host', sanitize=False, m=None, family='softpipe'):
    """[(library, object, command, source)] for every manifest unit of a
    profile (profiles.py: 'host', 'ciuki-i686', 'pe'). The i686 profiles
    compile the same units with their own configuration (profiles.PROBES),
    without the x86-64 assembly units and the SSE4.1 library."""
    m = m or manifest()
    if profile not in profiles.PROFILES:
        raise ValueError('unknown profile ' + profile)
    if profile != 'host' and sanitize:
        raise ValueError('sanitizers exist only in the host profile')
    folder = Path(folder).resolve()
    gen = folder / 'gen'
    config = m['host_profile']['defines'] if profile == 'host' else profiles.profile_defines(profile, m)
    out = []
    for lib, groups in m['units'].items():
        if profile != 'host' and (lib in profiles.OMITTED_LIBRARIES or lib in profiles.family_omitted_libraries(family)):
            continue
        for g in groups:
            if profile != 'host' and g['lang'] == 'asm':
                continue
            flags = list(g['flags'])
            if profile != 'host':
                flags = profiles.unit_flags(profile, flags) + profiles.target_flags(profile, g['lang'])
            elif sanitize:
                flags = ['-O1' if f in ('-O2', '-O3') else f for f in flags] + SANITIZE + UPSTREAM_SANITIZE + ['-g']
            else:
                flags += ['-g']
            extra = []
            if g['lang'] == 'c':
                extra = (HOST_C_EXTRA if profile == 'host' else []) + LIBRARY_FORCED_INCLUDES.get(lib, [])
            includes = [a for ref in g['includes'] for d in _includes(ref, gen, lib) for a in ('-I', d)]
            for src in g['sources']:
                if profile != 'host' and (src in profiles.EXCLUDED_UNITS[profile] or
                                          src in profiles.FAMILY_EXCLUDED_UNITS.get(family, {})):
                    continue
                path = _source(src, gen)
                quote = []
                if profile != 'host' and src in profiles.REPLACED_UNITS:
                    path = profiles.REPLACED_UNITS[src]
                elif src in PATCHES:
                    quote = ['-iquote', str(path.parent)]
                    path = patched(src)
                obj = folder / 'obj' / lib / (src.split(':', 1)[1].replace('/', '_') + '.o')
                unit = UNIT_SANITIZE.get(src, []) + LIBRARY_SANITIZE.get(lib, []) if sanitize else []
                cmd = [_toolchain(g['lang']), *flags, *unit, *config, *g['defines'], *extra, *header_forced(src),
                       *quote, *includes, '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path), '-o', str(obj)]
                out.append((lib, obj, cmd, path))
    # libdrm_radeon (LIBDRM_RADEON) is a host-module input: the profile
    # modules leave the r300 family out until its lane adds its module
    # (profiles.FAMILY_LIBRARIES, lead decision D1). fx-i915 round 7: a
    # profile module compiles the libdrm libraries of its own family
    # (profile_libdrm_commands: libdrm_intel for the i915 module).
    if profile == 'host':
        out += libdrm_commands(folder, sanitize)
        # fx-nv30: libdrm_nouveau (LIBDRM_NOUVEAU), a host-module input as
        # libdrm_radeon is.
        if 'libnouveau' in m['units']:
            out += libdrm_nouveau_commands(folder, sanitize)
        # fx-chromeh6 part 4: libchrome9 (chrome9_commands).
        out += chrome9_commands(folder, sanitize, m=m)
        return out
    out += profile_libdrm_commands(folder, profile, family)
    if 'libdrm_nouveau' in profiles.FAMILY_LIBRARIES.get(family, ()):
        # fx-nv30 round 8: the nv30 profile module links libdrm_nouveau too
        # (ciukigl-nv30.dll; design f7-family-nvidia-nv30.md 20.5).
        out += libdrm_nouveau_commands(folder, profile=profile, m=m)
    if 'libchrome9' in profiles.FAMILY_LIBRARIES.get(family, ()):
        out += chrome9_commands(folder, profile=profile, m=m)
    return out


def libdrm_commands(folder, sanitize=False):
    """[(library, object, argv, source)] for the libdrm family libraries
    (LIBDRM_LIBRARIES: libdrm_radeon, libdrm_intel)."""
    folder = Path(folder).resolve()
    out = []
    for lib, spec in LIBDRM_LIBRARIES.items():
        config = folder / 'gen' / spec['config'] / 'config.h'
        flags = list(spec['flags'])
        if sanitize:
            flags = (['-O1' if f == '-O3' else f for f in flags] + SANITIZE + UPSTREAM_SANITIZE +
                     LIBRARY_SANITIZE.get(lib, []) + ['-g'])
        else:
            flags += ['-g']
        includes = [a for d in spec['includes'] for a in ('-I', str(d))]
        for rel in spec['sources']:
            path = spec['tree'] / rel
            obj = folder / 'obj' / lib / (rel.replace('/', '_') + '.o')
            cmd = ['clang', *flags, '-include', str(config), *LIBRARY_FORCED_INCLUDES.get(lib, []), *includes,
                   '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path), '-o', str(obj)]
            out.append((lib, obj, cmd, path))
    return out


def profile_libdrm_commands(folder, profile, family):
    """fx-i915 round 7: [(library, object, argv, source)] for the libdrm
    libraries a profile module's family links (profiles.FAMILY_LIBRARIES:
    libdrm_intel for the i915 module, ciukigl-i915.dll): the units and flags
    of libdrm's meson build (LIBDRM_INTEL) with the profile's toolchain, as
    the manifest units get it (profiles.unit_flags drops -fPIC, -O3 becomes
    the SDK's -O2, PE drops -fvisibility=hidden; profiles.target_flags), its
    config.h (libdrm_config with the profile's answers) and the forced
    includes that bind its mmap/munmap/ioctl to the personality
    (LIBRARY_FORCED_INCLUDES)."""
    folder = Path(folder).resolve()
    out = []
    for lib, spec in LIBDRM_LIBRARIES.items():
        if lib not in profiles.FAMILY_LIBRARIES.get(family, ()):
            continue
        config = folder / 'gen' / spec['config'] / 'config.h'
        flags = profiles.unit_flags(profile, spec['flags']) + profiles.target_flags(profile, 'c')
        includes = [a for d in spec['includes'] for a in ('-I', str(d))]
        for rel in spec['sources']:
            path = spec['tree'] / rel
            obj = folder / 'obj' / lib / (rel.replace('/', '_') + '.o')
            # Round 8: the PE build's free/realloc of posix_memalign's blocks
            # (compat/pe/aligned_free.h; platform/pe_runtime.c).
            pe = ['-include', str(HERE / 'compat/pe/aligned_free.h')] if profile == 'pe' else []
            cmd = ['clang', *flags, '-include', str(config),
                   *LIBRARY_FORCED_INCLUDES.get(lib, []), *pe, *includes,
                   '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path), '-o', str(obj)]
            out.append((lib, obj, cmd, path))
    return out


# fx-i915 round 7: the config.h answers a profile changes (libdrm's meson
# probes them on the build host; the host profile keeps the oracle's). PE:
# COFF has no ELF visibility (meson's cc.has_function_attribute('visibility')
# answers no for windows targets; libdrm_macros.h then defines drm_private
# empty), as profiles.PROBES answers HAVE_FUNC_ATTRIBUTE_VISIBILITY for Mesa.
LIBDRM_PROFILE_CONFIG = {'pe': {'HAVE_VISIBILITY': 0}}


def libdrm_config(folder, profile='host'):
    """Write each libdrm library's config.h (its 'config_h') when it differs."""
    for spec in LIBDRM_LIBRARIES.values():
        config = Path(folder).resolve() / 'gen' / spec['config'] / 'config.h'
        body = spec['config_h']
        for name, value in LIBDRM_PROFILE_CONFIG.get(profile, {}).items():
            body = body.replace(f'#define {name} 1\n', f'#define {name} {value}\n')
        text = '#pragma once\n' + body
        if not config.exists() or config.read_text() != text:
            config.parent.mkdir(parents=True, exist_ok=True)
            config.write_text(text)


def libdrm_nouveau_commands(folder, sanitize=False, profile='host', m=None):
    """fx-nv30: the libdrm_nouveau units (LIBDRM_NOUVEAU), library 'libdrm_nouveau'.
    Round 8: an i686 profile compiles them with the profile's toolchain and
    configuration after libdrm's own flags (profiles.unit_flags/target_flags,
    as every upstream unit of the module)."""
    folder = Path(folder).resolve()
    flags = list(LIBDRM_NOUVEAU['flags'])
    if profile != 'host':
        m = m or manifest()
        flags = (profiles.unit_flags(profile, flags) + profiles.profile_defines(profile, m) +
                 profiles.target_flags(profile, 'c'))
    elif sanitize:
        # nouveau.c:277-279 (nouveau_object_init) copies the class data with
        # memcpy(dst, data, size) also for objects created without data
        # (data NULL, size 0: nv30_screen.c:632 NV01_NULL_CLASS); UBSan's
        # nonnull-attribute check reports the NULL source of the empty copy.
        flags = (['-O1' if f == '-O2' else f for f in flags] + SANITIZE +
                 ['-fno-sanitize=nonnull-attribute', '-g'])
    else:
        flags += ['-g']
    includes = [a for d in LIBDRM_NOUVEAU['includes'] for a in ('-I', str(d))]
    out = []
    for src in LIBDRM_NOUVEAU['sources']:
        path = LIBDRM_NV / src
        obj = folder / 'obj' / 'libdrm_nouveau' / (src.replace('/', '_') + '.o')
        cmd = ['clang', *flags, *LIBDRM_NOUVEAU['defines'], '-include', str(HERE / 'drm_platform.h'),
               *includes, '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path), '-o', str(obj)]
        out.append(('libdrm_nouveau', obj, cmd, path))
    return out


# ---- fx-chromeh6 part 4: the VIA Chrome9 Gallium driver (owner decision D1) ----
# Upstream: third_party/via-chrome9-f27a5925/mesa/src/gallium/drivers/chrome9,
# a Mesa 26.2.2 driver (MIT, Copyright 2026 René Rebe), back-ported onto the
# 21.3.9 core with the driver's logic whole. The adapted hunks are unified
# diffs in sdk/gallium/chrome9/patches/driver/, applied exactly (--fuzz=0) to
# a copy of the whole driver directory in build/external (chrome9_tree); each
# is listed with the 26.2.2 interface it replaces in
# third_party/via-chrome9-f27a5925/PATCHES.md "fx-chromeh6 part 4". The 26.2.2
# interfaces 21.3.9 lacks are answered by the forced header
# sdk/gallium/chrome9/mesa26.h, the units chrome9_compat.c and chrome9_nir26.c
# beside it, and four Mesa 26.2.2 NIR passes (third_party/mesa-26.2.2-nir,
# pristine, with their own patches in patches/nir26/) compiled under renamed
# entry points (nir_opt_shrink_vectors added in part 5, lead decision F3). Units: libchrome9 of drivers/chrome9/meson.build without
# chrome9_swfb.c, which upstream compiles only with_any_llvmpipe (CiukiOS
# builds no llvmpipe: the driver's non-llvmpipe path, as upstream's own build
# without llvmpipe). Flags and include directories: libi915's (a 21.3.9
# Gallium driver on NIR, the libraries meson gives driver_chrome9: inc_include,
# inc_src, inc_gallium, inc_gallium_aux, inc_gallium_drivers, idep_nir,
# idep_mesautil), the uapi header directory of the upstream tree, libdrm
# 2.4.110 for xf86drm.h, and chrome9/chrome9_platform.h, which binds the
# driver's mmap/munmap (drm_platform.h) and raw ioctl(2) (drm_platform_ioctl.h)
# on its DRM descriptor to the personality (libdrm.c), as for the other
# families' winsys units. Part 6 (review r1 finding 11, lead decision 4): the
# driver's nir_opt_if(nir, 0) binds (mesa26.h) to chrome9_nir_opt_if, a second
# copy of 21.3.9's nir_opt_if.c (CHROME9_NIR21, patched by patches/nir21/ into
# build/external/mesa-21.3.9-nir-chrome9) without the loop terminator and
# last-continue rewrites, as 26.2.2's pass; the 21.3.9 unit is compiled
# without the forced 26.2.2 headers. (Part 6's Chrome9-only draw scan wrapper
# and its nir_to_tgsi_info.c copy are gone since part 7, review r2 finding 2:
# the shared core scans every driver's NIR fragment shader, core patch 0009
# and HEADER_PATCHES above.)
CHROME9_UPSTREAM = ROOT / 'third_party/via-chrome9-f27a5925'
CHROME9_DRIVER = CHROME9_UPSTREAM / 'mesa/src/gallium/drivers/chrome9'
CHROME9_SDK = HERE / 'chrome9'
CHROME9_PATCHED = ROOT / 'build/external/via-chrome9-f27a5925-ciuki/mesa/src/gallium/drivers/chrome9'
MESA26_NIR = ROOT / 'third_party/mesa-26.2.2-nir'
MESA26_PATCHED = ROOT / 'build/external/mesa-26.2.2-nir-ciuki'
MESA21_CHROME9 = ROOT / 'build/external/mesa-21.3.9-nir-chrome9'
CHROME9_UNITS = ('chrome9_context.c', 'chrome9_draw.c', 'chrome9_drm.c', 'chrome9_format.c', 'chrome9_fragment.c',
                 'chrome9_fs_split.c', 'chrome9_blit.c', 'chrome9_resource.c', 'chrome9_screen.c',
                 'chrome9_ps_schedule.c', 'chrome9_query.c', 'chrome9_shader_offline.c', 'chrome9_specialise.c',
                 'chrome9_tcl.c', 'chrome9_tex_lower.c', 'chrome9_vs_texture.c')
CHROME9_NIR26 = ('src/compiler/nir/nir_opt_loop.c', 'src/compiler/nir/nir_opt_peephole_select.c',
                 'src/compiler/nir/nir_lower_tex_shadow.c', 'src/compiler/nir/nir_opt_shrink_vectors.c')
CHROME9_NIR21 = ('src/compiler/nir/nir_opt_if.c',)
CHROME9_COMPAT = ('chrome9_compat.c', 'chrome9_nir26.c')
CHROME9_INCLUDES = ('gen:include', 'src:include', 'gen:src', 'src:src', 'src:src/gallium/include',
                    'gen:src/gallium/auxiliary', 'src:src/gallium/auxiliary', 'src:src/gallium/drivers',
                    'gen:src/compiler/nir', 'src:src/compiler/nir', 'gen:src/compiler', 'src:src/compiler',
                    'gen:src/util', 'src:src/util')


def _materialize(pristine, patches, out, names=None):
    """Copy every file of `pristine` (a flat directory; only `names` when
    given) into `out`, applying each file's patch (`patches`/<name>.patch,
    --fuzz=0) where one exists; regenerated when a pristine file or a patch
    changes. Every file is written through a staging name and renamed, so
    concurrent builders of the same tree only ever see whole files."""
    files = sorted(p for p in pristine.iterdir() if p.is_file() and (names is None or p.name in names))
    diffs = sorted(d for d in patches.glob('*.patch') if names is None or d.name[:-len('.patch')] in names)
    unknown = [d.name for d in diffs if not (pristine / d.name[:-len('.patch')]).is_file()]
    if unknown:
        raise ValueError('patch for a file the upstream tree does not have: ' + ', '.join(unknown))
    key = hashlib.sha256(b''.join(p.name.encode() + p.read_bytes() for p in files + diffs)).hexdigest()
    stamp = out / '.stamp'
    if stamp.is_file() and json.loads(stamp.read_text()).get('key') == key:
        return out
    out.mkdir(parents=True, exist_ok=True)
    for src in files:
        staging = out / (src.name + '.new')
        shutil.copyfile(src, staging)
        patch = patches / (src.name + '.patch')
        if patch.is_file():
            subprocess.run(['patch', '--batch', '--fuzz=0', '--no-backup-if-mismatch', '-i', str(patch),
                            str(staging)], check=True, stdout=subprocess.DEVNULL)
        os.replace(staging, out / src.name)
    stamp.write_text(json.dumps({'key': key}) + '\n')
    return out


def chrome9_tree():
    """The back-ported driver directory and the patched 26.2.2 NIR passes."""
    driver = _materialize(CHROME9_DRIVER, CHROME9_SDK / 'patches/driver', CHROME9_PATCHED)
    nir = _materialize(MESA26_NIR / 'src/compiler/nir', CHROME9_SDK / 'patches/nir26',
                       MESA26_PATCHED / 'src/compiler/nir')
    return driver, nir


def chrome9_nir21_tree():
    """{unit: patched copy} of the 21.3.9 units libchrome9 compiles again
    (CHROME9_NIR21), one materialized directory per upstream directory."""
    patches = CHROME9_SDK / 'patches/nir21'
    names = [Path(u).name for u in CHROME9_NIR21]
    unknown = sorted(d.name for d in patches.glob('*.patch') if d.name[:-len('.patch')] not in names)
    if unknown:
        raise ValueError('patch for a file CHROME9_NIR21 does not list: ' + ', '.join(unknown))
    out = {}
    for folder in sorted({str(Path(u).parent) for u in CHROME9_NIR21}):
        units = [u for u in CHROME9_NIR21 if str(Path(u).parent) == folder]
        tree = _materialize(MESA / folder, patches, MESA21_CHROME9 / folder, names={Path(u).name for u in units})
        out.update({u: tree / Path(u).name for u in units})
    return out


def chrome9_commands(folder, sanitize=False, profile='host', m=None):
    """[(library, object, argv, source)] for libchrome9: the back-ported
    driver units, the four 26.2.2 NIR passes, the 21.3.9 nir_opt_if copy
    (part 6) and the compatibility units, as one library (upstream's
    libchrome9 plus what it needs of 26.2.2)."""
    m = m or manifest()
    folder = Path(folder).resolve()
    gen = folder / 'gen'
    driver, nir = chrome9_tree()
    nir21 = chrome9_nir21_tree()
    g = m['units']['libi915'][0]
    flags = list(g['flags'])
    if profile != 'host':
        flags = profiles.unit_flags(profile, flags) + profiles.target_flags(profile, 'c')
        config = profiles.profile_defines(profile, m)
        extra = []
    else:
        config = m['host_profile']['defines']
        extra = list(HOST_C_EXTRA)
        if sanitize:
            flags = ['-O1' if f in ('-O2', '-O3') else f for f in flags] + SANITIZE + UPSTREAM_SANITIZE + ['-g']
        else:
            flags += ['-g']
    forced = ['-include', str(CHROME9_SDK / 'chrome9_platform.h'), '-include', str(CHROME9_SDK / 'mesa26.h')]
    includes = ['-I', str(driver), '-I', str(CHROME9_SDK / 'include'), '-I', str(CHROME9_SDK)]
    includes += [a for ref in CHROME9_INCLUDES for a in ('-I', _include(ref, gen))]
    includes += ['-I', str(CHROME9_UPSTREAM / 'mesa/include'), '-I', str(LIBDRM / 'include/drm'), '-I', str(LIBDRM)]
    units = ([(driver / u, 'chrome9/' + u) for u in CHROME9_UNITS] +
             [(nir / Path(u).name, 'nir26/' + Path(u).name) for u in CHROME9_NIR26] +
             [(nir21[u], 'nir21/' + Path(u).name) for u in CHROME9_NIR21] +
             [(CHROME9_SDK / u, 'compat/' + u) for u in CHROME9_COMPAT])
    out = []
    for path, name in units:
        obj = folder / 'obj' / 'libchrome9' / (name.replace('/', '_') + '.o')
        # A 21.3.9 unit (nir21/) is compiled without the 26.2.2 names.
        unit_forced = [] if name.startswith('nir21/') else forced
        cmd = ['clang', *flags, *config, *extra, *unit_forced, '-iquote', str(path.parent), *includes,
               '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path), '-o', str(obj)]
        out.append(('libchrome9', obj, cmd, path))
    return out


def _fresh(obj, cmd):
    stamp = obj.with_suffix('.cmd')
    dep = obj.with_suffix('.d')
    if not (obj.exists() and stamp.exists() and dep.exists() and stamp.read_text() == json.dumps(cmd)):
        return False
    deps = shlex.split(dep.read_text().replace('\\\n', ' ').split(':', 1)[1])
    built = obj.stat().st_mtime
    return all(Path(p).exists() and Path(p).stat().st_mtime <= built for p in deps)


def _compile(job):
    lib, obj, cmd, path = job
    if _fresh(obj, cmd):
        return False
    obj.parent.mkdir(parents=True, exist_ok=True)
    env = _generator_env()
    result = subprocess.run(cmd, env=env, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f'compile failed: {path}\n{result.stderr[-4000:]}')
    obj.with_suffix('.cmd').write_text(json.dumps(cmd))
    return True


def glue_command(folder, source, sanitize=False, m=None):
    """The CiukiOS glue is compiled as the OSMesa frontend is (libosmesa_st's
    includes and flags), with -Wextra -Werror on top."""
    m = m or manifest()
    folder = Path(folder).resolve()
    gen = folder / 'gen'
    g = m['units']['libosmesa_st'][0]
    flags = [f for f in g['flags'] if f not in ('-fvisibility=hidden',)] + ['-Wextra', '-Werror', '-g']
    if sanitize:
        flags = ['-O1' if f in ('-O2', '-O3') else f for f in flags] + SANITIZE
    # Upstream directories are system headers for the glue: -Wextra applies
    # to CiukiOS code, not to upstream inline helpers.
    includes = ['-I', str(HERE), '-I', str(ROOT / 'sdk/mesa'), '-I', str(LIBDRM / 'include/drm'), '-I', str(LIBDRM),
                '-I', str(ROOT / 'src/kernel/include')]
    includes += [a for ref in g['includes'] for d in _includes(ref, gen) for a in ('-isystem', d)]
    includes += ['-isystem', str(MESA / 'src/gallium/drivers'), '-isystem', str(MESA / 'src/gallium/winsys')]
    # The personality implements libdrm 2.4.110's xf86drm.h API for radeon_drm.h ioctls.
    includes += [a for d in LANE_SYSTEM_INCLUDES['/usr/include/libdrm'] for a in ('-isystem', str(d))]
    # fx-svga round 2: svga_winsys.h and the SVGA device headers it includes.
    includes += ['-isystem', str(MESA / 'src/gallium/drivers/svga'),
                 '-isystem', str(MESA / 'src/gallium/drivers/svga/include')]
    # fx-i915 (gen3): i915.c reads the winsys' own header (i915_drm_winsys.h:
    # the buffer manager behind the winsys), which includes libdrm_intel's
    # intel_bufmgr.h, and the libpciaccess declarations it answers.
    includes += ['-isystem', str(LIBDRM_INTEL_TREE / 'intel'), '-I', str(HERE / 'compat/i915')]
    # fx-nv30: the libdrm headers the personality and the nv30 family use.
    includes += [a for d in (LIBDRM_NV / 'nouveau',)
                 for a in ('-isystem', str(d))]
    obj = folder / 'obj' / 'glue' / (Path(source).stem + '.o')
    cmd = ['clang', *flags, *m['host_profile']['defines'], *HOST_C_EXTRA, *includes,
           '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(HERE / source), '-o', str(obj)]
    return obj, cmd


def _archive(library, objects):
    library.parent.mkdir(parents=True, exist_ok=True)
    staging = library.with_suffix('.a.new')
    staging.unlink(missing_ok=True)
    subprocess.run(['llvm-ar', 'rcsD', str(staging), *map(str, objects)], check=True)
    os.replace(staging, library)


def build(folder, sanitize=False, jobs=4, module=True):
    """Generate, compile, archive and (host) link the module. Returns the
    module path (or the library folder when module is False)."""
    folder = Path(folder).resolve()
    folder.mkdir(parents=True, exist_ok=True)
    with open(folder / '.build.lock', 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        m = manifest()
        generate(folder, m)
        libdrm_config(folder)
        jobs_list = unit_commands(folder, sanitize=sanitize, m=m)
        glue = [glue_command(folder, s, sanitize, m) for s in GLUE]
        all_jobs = jobs_list + [('glue', obj, cmd, HERE / s) for (obj, cmd), s in zip(glue, GLUE)]
        with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
            rebuilt = sum(pool.map(_compile, all_jobs))
        by_lib = {}
        for lib, obj, _, _ in all_jobs:
            by_lib.setdefault(lib, []).append(obj)
        libdir = folder / 'lib'
        for lib, objs in by_lib.items():
            name = 'libciuki-gallium-glue' if lib == 'glue' else lib
            target = libdir / (name + '.a')
            if rebuilt or not target.exists():
                _archive(target, objs)
        print(f'Gallium module: {len(jobs_list)} upstream units + {len(glue)} glue units '
              f'({rebuilt} compiled) -> {libdir}', flush=True)
        if not module:
            return libdir
        return link_module(folder, sanitize)


def archives(folder):
    libdir = Path(folder) / 'lib'
    return [libdir / 'libciuki-gallium-glue.a'] + [libdir / (lib + '.a') for lib in LANE_LINK + LINK_ORDER]


def link_module(folder, sanitize=False, libraries=None, extra=()):
    """Host shared object exporting only the cm_* boundary: the host twin of
    the separate module (DLL) the design document specifies, so the Mesa
    21.3.9 core never shares a symbol namespace with Mesa 7.11.2 or the
    front end (both define gl* entry points, _mesa_* and _glapi_*).
    libraries (default archives(folder)) and extra (link arguments) let
    tests/host/test_gallium_chrome9_e2e.py --controls link a copy of the
    module into its own folder (fx-chromeh6 part 6)."""
    folder = Path(folder).resolve()
    libraries = [Path(a) for a in (libraries or archives(folder))]
    exports = folder / 'exports.map'
    # The cm_* boundary of ciuki_mesa.h and the device adapter of
    # sdk/mesa/device.h (opengl32 opens devices through it); the module's
    # device registry and the families' staging buffer stay local (an exact
    # name in local: wins over the global wildcard).
    exports.write_text('{\n  global:\n    cm_*;\n  local:\n    cm_drivers;\n    cm_device_staging;\n    *;\n};\n')
    module = folder / 'libciuki-gallium.so'
    staging = folder / 'libciuki-gallium.so.new'
    cmd = ['clang++', '-shared', '-o', str(staging), '-Wl,--version-script=' + str(exports),
           '-Wl,--no-undefined', '-Wl,--gc-sections', '-Wl,--whole-archive',
           str(libraries[0]), '-Wl,--no-whole-archive',
           '-Wl,--start-group', *map(str, libraries[1:]), '-Wl,--end-group',
           '-lm', '-pthread', '-ldl', *map(str, extra)]
    if sanitize:
        # The test executable links the static sanitizer runtimes and exports
        # their interface; the module leaves those symbols to it.
        cmd.remove('-Wl,--no-undefined')
        cmd += ['-fsanitize=address,undefined']
    subprocess.run(cmd, check=True)
    os.replace(staging, module)
    return module


# ---- the host profile's i686 twin (fx-intelops round 5) --------------------
# Lead decision 1 of fx-intelops round 4 (directive round 5): gen3 OpenGL on
# the i915 owner's X server is proved by one 32-bit host process, as the gen2
# case is (tests/host/test_intel_uxa.py test_mesa_wgl_on_uxa): the X server,
# pixman, UXA and the kernel half keep the kernel's ILP32 layouts, and the
# Gallium module joins them as a 32-bit host shared object that opengl32's
# module selection loads in place of ciukigl-i915.dll (the test's
# gl_test_module_load hook, sdk/win32/opengl32/module.c). 'host-i686' is the
# host profile's configuration (manifest.json host_profile: the oracle's
# units, meson flags and defines, the host C library, the sanitizer tier)
# compiled -m32 for the i686 baseline's instruction set (x87, no MMX/SSE, as
# the classic Mesa i686 host tier: tests/host/test_mesa_i915_wgl_kernel.py
# I686), carrying one family's module as the i686 profiles do (profiles.py
# FAMILY_LIBRARIES, lead decision D1). Only the answers that are x86-64
# facts, or that the CiukiOS module answers otherwise for a reason that
# changes the code path, take the i686 profiles' value (profiles.PROBES).
HOST_I686_FLAGS = ['-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-mfpmath=387']
HOST_I686_DROPPED = {
    '-DHAVE_CET_H': 'x86-64 CET header; i686 has none (PROBES)',
    '-DHAVE_UINT128': 'i686 has no __int128 (PROBES)',
    '-DUSE_SSE41': 'no SSE4.1 on the baseline; libmesa_sse41 is omitted (profiles.OMITTED_LIBRARIES)',
    '-DUSE_X86_64_ASM': 'x86-64 assembly (glapi_x86-64.S, xform4.S); the C dispatch of glapitemp.h, as the i686 '
                        'profiles',
    '-DMESA_EXECMEM': 'lead decision D6 (W^X), as the i686 profiles: translate_create returns translate_generic, the '
                      'vertex path the CiukiOS module runs',
}


def _host_i686(cmd, family=None):
    """A host-profile command for the i686 twin: the i686 flags after the
    compiler, the dropped defines removed, and (glue) the family's module
    define (families.c lists softpipe and that family)."""
    out = [cmd[0], *HOST_I686_FLAGS, *[a for a in cmd[1:] if a not in HOST_I686_DROPPED]]
    if family:
        out.insert(1 + len(HOST_I686_FLAGS), profiles.family_define(family))
    return out


def host_i686_commands(folder, family='i915', sanitize=True, m=None):
    """[(library, object, argv, source)] of the i686 twin's module for one
    family: the host profile's units without the x86-64 assembly units,
    the SSE4.1 library and the other families' libraries; the glue without
    the other families' units."""
    m = m or manifest()
    folder = Path(folder).resolve()
    omitted = profiles.OMITTED_LIBRARIES | profiles.family_omitted_libraries(family)
    out = []
    for lib, obj, cmd, path in unit_commands(folder, 'host', sanitize, m):
        if lib in omitted or str(path).endswith('.S'):
            continue
        out.append((lib, obj, _host_i686(cmd), path))
    glue_omitted = profiles.family_omitted_glue(family)
    for source in GLUE:
        if source in glue_omitted:
            continue
        obj, cmd = glue_command(folder, source, sanitize, m)
        out.append(('glue', obj, _host_i686(cmd, family), HERE / source))
    return out


def build_host_i686(folder, family='i915', sanitize=True, jobs=2):
    """Generate, compile, archive and link the i686 twin's module of one
    family (a 32-bit host shared object exporting only the cm_* boundary).
    Returns the module path."""
    folder = Path(folder).resolve()
    folder.mkdir(parents=True, exist_ok=True)
    with open(folder / '.build.lock', 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        m = manifest()
        generate(folder, m)
        libdrm_config(folder)
        all_jobs = host_i686_commands(folder, family, sanitize, m)
        with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
            rebuilt = sum(pool.map(_compile, all_jobs))
        by_lib = {}
        for lib, obj, _, _ in all_jobs:
            by_lib.setdefault(lib, []).append(obj)
        libdir = folder / 'lib'
        for lib, objs in by_lib.items():
            target = libdir / (('libciuki-gallium-glue' if lib == 'glue' else lib) + '.a')
            if rebuilt or not target.exists():
                _archive(target, objs)
        print(f'Gallium module (host-i686, {family}): {len(all_jobs)} units ({rebuilt} compiled) -> {libdir}',
              flush=True)
        libraries = [libdir / (lib + '.a') for lib in LANE_LINK + LINK_ORDER if lib in by_lib]
        exports = folder / 'exports.map'
        exports.write_text('{\n  global:\n    cm_*;\n  local:\n    cm_drivers;\n    cm_device_staging;\n    *;\n};\n')
        module = folder / 'libciuki-gallium.so'
        staging = folder / 'libciuki-gallium.so.new'
        # -Bsymbolic: the module's references to its own boundary names bind
        # inside it, as a PE DLL's do; the test process also links the
        # classic module, which defines the same cm_* names.
        cmd = ['clang++', '-m32', '-shared', '-o', str(staging), '-Wl,--version-script=' + str(exports),
               '-Wl,-Bsymbolic', '-Wl,--gc-sections', '-Wl,--whole-archive', str(libdir / 'libciuki-gallium-glue.a'),
               '-Wl,--no-whole-archive', '-Wl,--start-group', *map(str, libraries), '-Wl,--end-group',
               '-lm', '-pthread', '-ldl']
        cmd += ['-fsanitize=address,undefined'] if sanitize else ['-Wl,--no-undefined']
        subprocess.run(cmd, check=True)
        os.replace(staging, module)
        return module


# ---- CiukiOS i686 profiles (fx-gpuplat round 4; profiles.py) ---------------

def profile_glue_command(folder, source, profile, m=None, family='softpipe'):
    """A CiukiOS glue or platform unit of an i686 profile: the profile's
    toolchain flags and configuration, libosmesa_st's includes (upstream
    directories as system headers, as in the host glue), -Wextra -Werror."""
    m = m or manifest()
    folder = Path(folder).resolve()
    gen = folder / 'gen'
    g = m['units']['libosmesa_st'][0]
    lang = 'c++' if str(source).endswith('.cpp') else 'c'
    # -Wno-#warnings: util/u_thread.h:150 has `#warning Not sure how to call
    # pthread_setname_np` for every system it does not name (CiukiOS has no
    # thread-name call; threads stay unnamed). Every other warning is fatal.
    flags = ['-std=c++14' if lang == 'c++' else '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-#warnings',
             '-ffunction-sections', '-fdata-sections', '-fno-math-errno', '-fno-trapping-math']
    if profile == 'ciuki-i686':
        flags.append('-fvisibility=hidden')
    if profile == 'pe' and source in profiles.PE_KERNEL_ERRNO_UNITS:
        flags.append('-Wno-macro-redefined')
    # Upstream directories (system headers for the glue) come before the
    # profile's C library: Mesa's include/GL/gl.h, not the SDK sysroot's.
    includes = ['-I', str(HERE), '-I', str(ROOT / 'sdk/mesa'), '-I', str(LIBDRM / 'include/drm'), '-I', str(LIBDRM),
                '-I', str(ROOT / 'src/kernel/include')]
    includes += [a for ref in g['includes'] for a in ('-isystem', _include(ref, gen))]
    includes += ['-isystem', str(MESA / 'src/gallium/drivers'), '-isystem', str(MESA / 'src/gallium/winsys')]
    # The svga family's glue (svga.c: svga_winsys.h and the device headers),
    # as glue_command gives the host module.
    includes += ['-isystem', str(MESA / 'src/gallium/drivers/svga'),
                 '-isystem', str(MESA / 'src/gallium/drivers/svga/include')]
    # fx-i915 round 7: the i915 family's glue (i915.c: i915_drm_winsys.h and
    # libdrm_intel's intel_bufmgr.h, the libpciaccess declarations it
    # answers), as glue_command gives the host module.
    includes += ['-isystem', str(LIBDRM_INTEL_TREE / 'intel'), '-I', str(HERE / 'compat/i915')]
    # fx-nv30 round 8: the nv30 family's glue (nv30_family.c, nv30_module.c)
    # reads libdrm_nouveau's headers, as glue_command gives the host module.
    if family == 'nv30':
        includes += [a for d in (LIBDRM_NV / 'nouveau', LIBDRM_NV / 'include/drm') for a in ('-isystem', str(d))]
    obj = folder / 'obj' / 'glue' / (Path(source).stem + ('-cxx' if lang == 'c++' else '') + '.o')
    cmd = ['clang++' if lang == 'c++' else 'clang', *flags, *profiles.profile_defines(profile, m),
           profiles.family_define(family), *includes, *profiles.target_flags(profile, lang),
           '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(HERE / source), '-o', str(obj)]
    return obj, cmd


def profile_glue_sources(profile, family='softpipe'):
    omitted = profiles.family_omitted_glue(family)
    return ([s for s in GLUE if s not in omitted] + list(profiles.FAMILY_PROFILE_GLUE.get(family, ())) +
            profiles.PLATFORM_UNITS[profile])


def build_profile(folder, profile, jobs=4, family='softpipe'):
    """Generate, compile and archive one i686 profile; then link its module
    (profiles.link_native / profiles.link_pe). Returns the module path.
    `family` (D1): softpipe's module, or a hardware family's (the core,
    softpipe and that family; profiles.FAMILY_LIBRARIES); one output folder
    per family."""
    folder = Path(folder).resolve()
    folder.mkdir(parents=True, exist_ok=True)
    with open(folder / '.build.lock', 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        m = manifest()
        generate(folder, m)
        libdrm_config(folder, profile)
        jobs_list = unit_commands(folder, profile=profile, m=m, family=family)
        sources = profile_glue_sources(profile, family)
        glue = [profile_glue_command(folder, s, profile, m, family) for s in sources]
        all_jobs = jobs_list + [('glue', obj, cmd, HERE / s) for (obj, cmd), s in zip(glue, sources)]
        with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
            rebuilt = sum(pool.map(_compile, all_jobs))
        by_lib = {}
        for lib, obj, _, _ in all_jobs:
            by_lib.setdefault(lib, []).append(obj)
        libdir = folder / 'lib'
        for lib, objs in by_lib.items():
            name = 'libciuki-gallium-glue' if lib == 'glue' else lib
            target = libdir / (name + '.a')
            if rebuilt or not target.exists():
                _archive(target, objs)
        print(f'Gallium core ({profile}, {family}): {len(jobs_list)} upstream units + {len(glue)} glue units '
              f'({rebuilt} compiled) -> {libdir}', flush=True)
        omitted = profiles.OMITTED_LIBRARIES | profiles.family_omitted_libraries(family)
        libraries = [libdir / (lib + '.a') for lib in LINK_ORDER if lib not in omitted]
        # fx-nv30 round 8: a family's lane archives (LANE_LINK: the video-layer
        # stub nouveau and r300 reference) join its own module's link.
        libraries += [libdir / (lib + '.a') for lib in LANE_LINK
                      if lib in profiles.FAMILY_LIBRARIES.get(family, ()) and lib not in LINK_ORDER]
        if profile == 'ciuki-i686':
            return profiles.link_native(folder, libdir / 'libciuki-gallium-glue.a', libraries)
        return profiles.link_pe(folder, libdir / 'libciuki-gallium-glue.a', libraries, profiles.module_name(family))


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=ROOT / 'build/host/gallium-core')
    ap.add_argument('--sanitize', action='store_true')
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--generate-only', action='store_true')
    ap.add_argument('--profile', choices=(*profiles.PROFILES, 'host-i686'), default='host')
    ap.add_argument('--family', choices=profiles.MODULE_FAMILIES, default='softpipe',
                    help='the module of an i686 profile (lead decision D1)')
    args = ap.parse_args()
    if args.generate_only:
        print(generate(args.out))
    elif args.profile == 'host-i686':
        print(build_host_i686(args.out, args.family, args.sanitize, args.jobs))
    elif args.profile != 'host':
        print(build_profile(args.out, args.profile, args.jobs, args.family))
    else:
        print(build(args.out, args.sanitize, args.jobs))
