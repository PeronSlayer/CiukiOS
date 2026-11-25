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
  lib/libciuki-gallium-glue.a   the CiukiOS frontend, winsys and family registry
  libciuki-gallium.so (host profile) the module: everything above, exporting
                      only the private cm_* boundary (sdk/mesa/ciuki_mesa.h)

Profiles: 'host' is the oracle's own configuration (Linux build host); the
CiukiOS i686 profiles are a later round (docs/design/gpu-platform-complete.md).
"""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import argparse
import fcntl
import json
import os
import shlex
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
MESA = ROOT / 'third_party/mesa-21.3.9'
MAKO = ROOT / 'third_party/python-mako'
MANIFEST = HERE / 'manifest.json'

# Archives of libOSMesa.so.8.0.0 in the oracle's build.ninja, linked as
# meson does, inside --start-group/--end-group (the glue comes first).
LINK_ORDER = ['libosmesa_st', 'libmesa_gallium', 'libmesa_common', 'libmesa_sse41', 'libglsl', 'libglcpp',
              'libgallium', 'libws_null', 'libsoftpipe', 'libnir', 'libcompiler', 'libglapi_static',
              'libmesa_format', 'libmesa_util',
              # fx-nv30: the Gallium nouveau driver and winsys (Mesa's
              # driver_nouveau: link_with libnouveauwinsys, libnouveau),
              # libdrm 2.4.110 libdrm_nouveau, which they link, and the
              # video-layer stubs upstream links into targets without a
              # video front end (auxiliary/meson.build:547-556, used by the
              # xa and d3dadapter9 targets): the module has no VA/VDPAU/XvMC.
              'libnouveauwinsys', 'libnouveau', 'libdrm_nouveau', 'libgalliumvl_stub']

# CiukiOS glue (platform code, MIT): frontend, software winsys, families;
# fx-gpuplat round 2: the libdrm personality, the device registry with the
# CONTROL_REF wire of the hardware families, and the copied-device adapter
# of the classic module (sdk/mesa/device.c, compiled unchanged into both
# modules: docs/design/gpu-platform-complete.md 7.2).
# fx-nv30: the nv30 family (sdk/gallium/nouveau) on that personality.
GLUE = ['frontend.c', 'winsys_sw.c', 'softpipe.c', 'families.c', 'libdrm.c', 'drm_wire.c', '../mesa/device.c',
        'nouveau/nv30_family.c']

# fx-nv30: libdrm 2.4.110 libdrm_nouveau, compiled unchanged as libdrm's
# meson build does (nouveau/meson.build: nouveau.c, pushbuf.c, bufctx.c,
# abi16.c; include_directories inc_root, inc_drm; gnu_symbol_visibility
# hidden; libdrm_c_args of meson.build:236-244). meson's generated config.h
# (meson.build:205-296, forced with -include) is spelled out as the
# defines it holds for this host profile. drm_platform.h (fx-gpuplat's
# forced include) binds drm_mmap/drm_munmap (libdrm_macros.h:57-60) to the
# shared personality (libdrm.c).
LIBDRM = ROOT / 'third_party/libdrm-2.4.110-nouveau'
LIBDRM_NOUVEAU = {
    'sources': ['nouveau/nouveau.c', 'nouveau/pushbuf.c', 'nouveau/bufctx.c', 'nouveau/abi16.c'],
    'includes': [LIBDRM, LIBDRM / 'include/drm', ROOT / 'third_party/libdrm-headers'],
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
UNIT_SANITIZE = {'src:src/gallium/auxiliary/rtasm/rtasm_x86sse.c': ['-fno-sanitize=alignment'],
                 # fx-nv30: one function of the TGSI translation every TGSI
                 # driver (nv30, r300, i915g, svga) reaches; the upstream
                 # over-read is described in the list file.
                 'src:src/mesa/state_tracker/st_glsl_to_tgsi.cpp':
                     ['-fsanitize-ignorelist=' + str(HERE / 'compat/sanitize-ignorelist.txt')]}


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
        kind, rel = ref.split(':', 1)
        return (MESA if kind == 'src' else gen) / rel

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
            argv = [_substitute(a, gen, relative=True) for a in g['argv']]
            if g['capture']:
                result = subprocess.run(argv, cwd=gen, env=env, check=True, stdout=subprocess.PIPE)
                target = Path(_substitute(g['capture'], gen))
                staging = target.with_suffix(target.suffix + '.new')
                staging.write_bytes(result.stdout)
                os.replace(staging, target)
            else:
                subprocess.run(argv, cwd=gen, env=env, check=True)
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
SYSTEM_INCLUDES = {'/usr/include/libdrm': ROOT / 'third_party/libdrm-headers',
                   '/usr/include/libdrm/nouveau': (ROOT / 'third_party/libdrm-2.4.110-nouveau/nouveau',
                                                   ROOT / 'third_party/libdrm-2.4.110-nouveau/include/drm')}


def _includes(ref, gen):
    """The directories one manifest include reference stands for."""
    kind, rel = ref.split(':', 1)
    if kind == 'sys':
        if rel not in SYSTEM_INCLUDES:
            raise ValueError('unmapped system include directory in the manifest: ' + rel)
        mapped = SYSTEM_INCLUDES[rel]
        return [str(p) for p in (mapped if isinstance(mapped, tuple) else (mapped,))]
    return [str((MESA if kind == 'src' else gen) / rel)]


def _include(ref, gen):
    return _includes(ref, gen)[0]


def _source(ref, gen):
    kind, rel = ref.split(':', 1)
    return (MESA if kind == 'src' else gen) / rel


def _toolchain(lang):
    return {'c': 'clang', 'asm': 'clang', 'c++': 'clang++'}[lang]


def unit_commands(folder, profile='host', sanitize=False, m=None):
    """[(library, object, command, source)] for every manifest unit."""
    m = m or manifest()
    if profile != 'host':
        raise ValueError('only the host profile exists in this round (gpu-platform-complete.md)')
    folder = Path(folder).resolve()
    gen = folder / 'gen'
    config = m['host_profile']['defines']
    out = []
    for lib, groups in m['units'].items():
        for g in groups:
            flags = list(g['flags'])
            if sanitize:
                flags = ['-O1' if f in ('-O2', '-O3') else f for f in flags] + SANITIZE + UPSTREAM_SANITIZE + ['-g']
            else:
                flags += ['-g']
            extra = HOST_C_EXTRA if g['lang'] == 'c' else []
            includes = [a for ref in g['includes'] for d in _includes(ref, gen) for a in ('-I', d)]
            for src in g['sources']:
                path = _source(src, gen)
                obj = folder / 'obj' / lib / (src.split(':', 1)[1].replace('/', '_') + '.o')
                unit = UNIT_SANITIZE.get(src, []) if sanitize else []
                cmd = [_toolchain(g['lang']), *flags, *unit, *config, *g['defines'], *extra, *includes,
                       '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path), '-o', str(obj)]
                out.append((lib, obj, cmd, path))
    if 'libnouveau' in m['units']:
        out += libdrm_nouveau_commands(folder, sanitize)
    return out


def libdrm_nouveau_commands(folder, sanitize=False):
    """fx-nv30: the libdrm_nouveau units (LIBDRM_NOUVEAU), library 'libdrm_nouveau'."""
    folder = Path(folder).resolve()
    flags = list(LIBDRM_NOUVEAU['flags'])
    if sanitize:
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
        path = LIBDRM / src
        obj = folder / 'obj' / 'libdrm_nouveau' / (src.replace('/', '_') + '.o')
        cmd = ['clang', *flags, *LIBDRM_NOUVEAU['defines'], '-include', str(HERE / 'drm_platform.h'),
               *includes, '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path), '-o', str(obj)]
        out.append(('libdrm_nouveau', obj, cmd, path))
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
    includes = ['-I', str(HERE), '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'third_party/libdrm-headers'),
                '-I', str(ROOT / 'src/kernel/include')]
    includes += [a for ref in g['includes'] for d in _includes(ref, gen) for a in ('-isystem', d)]
    includes += ['-isystem', str(MESA / 'src/gallium/drivers'), '-isystem', str(MESA / 'src/gallium/winsys')]
    # fx-nv30: the libdrm headers the personality and the nv30 family use.
    includes += [a for d in (ROOT / 'third_party/libdrm-headers', LIBDRM / 'nouveau', LIBDRM / 'include/drm')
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
        print(f'Gallium core: {len(jobs_list)} upstream units + {len(glue)} glue units '
              f'({rebuilt} compiled) -> {libdir}', flush=True)
        if not module:
            return libdir
        return link_module(folder, sanitize)


def archives(folder):
    libdir = Path(folder) / 'lib'
    return [libdir / 'libciuki-gallium-glue.a'] + [libdir / (lib + '.a') for lib in LINK_ORDER]


def link_module(folder, sanitize=False):
    """Host shared object exporting only the cm_* boundary: the host twin of
    the separate module (DLL) the design document specifies, so the Mesa
    21.3.9 core never shares a symbol namespace with Mesa 7.11.2 or the
    front end (both define gl* entry points, _mesa_* and _glapi_*)."""
    folder = Path(folder).resolve()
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
           str(archives(folder)[0]), '-Wl,--no-whole-archive',
           '-Wl,--start-group', *map(str, archives(folder)[1:]), '-Wl,--end-group',
           '-lm', '-pthread', '-ldl']
    if sanitize:
        # The test executable links the static sanitizer runtimes and exports
        # their interface; the module leaves those symbols to it.
        cmd.remove('-Wl,--no-undefined')
        cmd += ['-fsanitize=address,undefined']
    subprocess.run(cmd, check=True)
    os.replace(staging, module)
    return module


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=ROOT / 'build/host/gallium-core')
    ap.add_argument('--sanitize', action='store_true')
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--generate-only', action='store_true')
    args = ap.parse_args()
    if args.generate_only:
        print(generate(args.out))
    else:
        print(build(args.out, args.sanitize, args.jobs))
