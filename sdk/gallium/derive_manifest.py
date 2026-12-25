#!/usr/bin/env python3
"""Derive sdk/gallium/manifest.json from an upstream Mesa meson build (fx-gpuplat).

The CiukiOS Gallium recipe (build.py) never runs meson: like the classic
Mesa 7.11.2 recipe it compiles an explicit list of upstream translation
units. This import tool produces that list once from a configured and built
upstream tree (the "oracle"), so the selection is Mesa's own build system's,
not a hand-written approximation:

  * compile_commands.json gives every object of the selected static
    libraries, its source and its compiler arguments;
  * build.ninja gives every CUSTOM_COMMAND (Python/Mako generators, bison,
    flex) that produces a generated source or header those objects use;
  * the objects' .d files give every upstream header they include.

The result records, per library, the sources and the target-specific flags;
the configuration defines common to every object (meson's pre_args, a
function of the build host) are recorded separately as the host profile, so
other profiles (the CiukiOS i686 sysroot) replace them as a unit. The vendor
list is every upstream file the build reads: sources, included headers,
generator scripts, their inputs and the Python modules they import.

Lanes that add Gallium drivers (r300, nv30, svga, i915) re-run the oracle
with their -Dgallium-drivers and this tool with their libraries; the manifest
and the vendored tree grow, the shared core entries stay identical.

The round-1 oracle (fx-gpuplat, 2026-11-25), in a scratch build folder with
the archive extracted after `sha256sum -c` (value in ARCHIVE below), and a
PYTHONPATH holding third_party/python-mako's two packages plus a two-line
`distutils.version.StrictVersion` shim (meson.build:1011 imports it to check
Mako; Python 3.12 removed distutils):

  PYTHONPATH=<pypath> CC=clang CXX=clang++ uvx --from 'meson==1.3.2' meson setup oracle \
    src/mesa-21.3.9 --buildtype=release -Dplatforms= -Dgallium-drivers=swrast \
    -Ddri-drivers= -Dvulkan-drivers= -Dllvm=disabled -Dosmesa=true -Dglx=disabled \
    -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=disabled -Dshared-glapi=disabled \
    -Dshader-cache=disabled -Dzstd=disabled -Dzlib=disabled -Dvalgrind=disabled \
    -Dlibunwind=disabled -Dlmsensors=disabled -Dselinux=false -Dbuild-tests=false \
    -Dgallium-vdpau=disabled -Dgallium-xvmc=disabled -Dgallium-omx=disabled \
    -Dgallium-va=disabled -Dgallium-xa=disabled -Dgallium-nine=false \
    -Dgallium-opencl=disabled -Dperfetto=false -Ddri3=disabled -Dglvnd=false \
    -Dmicrosoft-clc=disabled \
    -Dc_args="-include <repo>/sdk/gallium/compat/host_glibc_c11.h \
              -Wno-error=incompatible-pointer-types-discards-qualifiers"
  PYTHONPATH=<pypath> ninja -C oracle src/gallium/targets/osmesa/libOSMesa.so.8.0.0
  python3 sdk/gallium/derive_manifest.py --oracle oracle --source src/mesa-21.3.9 \
    --vendor third_party/mesa-21.3.9

fx-r300 lane (2026-11-25): the same configuration with
-Dgallium-drivers=swrast,r300 (libdrm_radeon >= 2.4.71 found by pkg-config on
the oracle host), built with

  PYTHONPATH=<pypath> ninja -C oracle src/gallium/targets/osmesa/libOSMesa.so.8.0.0 \
    src/gallium/drivers/r300/libr300.a src/gallium/winsys/radeon/drm/libradeonwinsys.a \
    src/gallium/auxiliary/libgalliumvl_stub.a
  python3 sdk/gallium/derive_manifest.py --oracle oracle --source src/mesa-21.3.9 \
    --vendor third_party/mesa-21.3.9

(the default library list is the core plus every lane of LANE_LIBRARIES).
Before writing, the tool re-derives the core from the new oracle and refuses
to change it: the host profile, the core libraries' units and the generators
must equal the existing manifest's (core_identity; --allow-core-change is for
the gpuplat lane itself). The r300 oracle met this with no difference.

fx-i915 lane, gen3 (2026-11-25): the same configuration with
-Dgallium-drivers=swrast,r300,svga,i915 (every lane of LANE_LIBRARIES in one
oracle, so the default library list derives the whole manifest; libdrm_intel
>= 2.4.75 and libdrm_radeon found by pkg-config on the oracle host, 2.4.134),
built with

  PYTHONPATH=<pypath> ninja -C oracle src/gallium/targets/osmesa/libOSMesa.so.8.0.0 \
    src/gallium/drivers/i915/libi915.a src/gallium/winsys/i915/drm/libi915drm.a \
    src/gallium/drivers/r300/libr300.a src/gallium/winsys/radeon/drm/libradeonwinsys.a \
    src/gallium/auxiliary/libgalliumvl_stub.a \
    src/gallium/drivers/svga/libsvga.a src/gallium/winsys/svga/drm/libsvgadrm.a
  python3 sdk/gallium/derive_manifest.py --oracle oracle --source src/mesa-21.3.9 \
    --vendor third_party/mesa-21.3.9

The core, r300 and svga entries came out identical to the existing manifest;
the lane added libi915 and libi915drm.
"""
from pathlib import Path
import argparse
import ast
import json
import re
import shlex
import subprocess
import sys

# The OSMesa target's static link closure in Mesa 21.3.9
# (src/gallium/targets/osmesa/meson.build: libosmesa_st, libglapi_static,
# libmesa_gallium, libgallium, libws_null, driver_swrast and the libraries
# they link), as linked by build.ninja for libOSMesa.so.8.0.0.
CORE_LIBRARIES = ['libmesa_util', 'libmesa_format', 'libcompiler', 'libnir', 'libglcpp', 'libglsl',
                  'libglapi_static', 'libmesa_common', 'libmesa_sse41', 'libmesa_gallium', 'libgallium',
                  'libws_null', 'libsoftpipe', 'libosmesa_st']

# Lane libraries: the Gallium hardware drivers and their winsys, as meson
# names them (src/gallium/drivers/r300/meson.build `libr300`,
# src/gallium/winsys/radeon/drm/meson.build `libradeonwinsys`). They follow
# the core in the manifest; the core entries never change for a lane.
# r300 calls the video-buffer helpers of src/gallium/auxiliary/vl (r300_screen.c
# is_video_format_supported, get_video_param); with no video frontend in the
# module the lane links upstream's own stub library for that case,
# `libgalliumvl_stub` (src/gallium/auxiliary/meson.build:547, vl/vl_stubs.c),
# as the pipe-loader and xa targets do (targets/pipe-loader/meson.build:34,
# targets/xa/meson.build:45), instead of the dri target's full libgalliumvl.
# fx-svga round 2: the svga pipe driver and its DRM winsys
# (src/gallium/drivers/svga/meson.build `libsvga`,
# src/gallium/winsys/svga/drm/meson.build `libsvgadrm`).
# fx-i915 (gen3): the i915 pipe driver and its DRM winsys
# (src/gallium/drivers/i915/meson.build `libi915`,
# src/gallium/winsys/i915/drm/meson.build `libi915drm`).
# fx-nv30 (round 2 oracle -Dgallium-drivers=swrast,nouveau, merged in round 7):
# the complete nouveau pipe driver and its DRM winsys
# (src/gallium/drivers/nouveau/meson.build `libnouveau`,
# src/gallium/winsys/nouveau/drm/meson.build `libnouveauwinsys`); it shares
# r300's `libgalliumvl_stub`.
LANE_LIBRARIES = {'r300': ['libr300', 'libradeonwinsys', 'libgalliumvl_stub'],
                  'i915': ['libi915', 'libi915drm'],
                  'svga': ['libsvga', 'libsvgadrm'],
                  'nouveau': ['libnouveau', 'libnouveauwinsys', 'libgalliumvl_stub']}
# Upstream files a lane's host tests read that no library compiles: Mesa's
# own unit tests of the lane (src/gallium/drivers/r300/meson.build
# `r300_compiler_test`, built only with -Dbuild-tests=true).
LANE_TEST_FILES = {'r300': ['src/gallium/drivers/r300/compiler/tests/' + f for f in (
    'omod_two_writers.test', 'r300_compiler_tests.c', 'r300_compiler_tests.h',
    'radeon_compiler_optimize_tests.c', 'radeon_compiler_regalloc_tests.c', 'radeon_compiler_util_tests.c',
    'rc_test_helpers.c', 'rc_test_helpers.h', 'regalloc_tex_1d_swizzle.test', 'unit_test.c', 'unit_test.h')]}
ALL_LIBRARIES = list(dict.fromkeys(CORE_LIBRARIES + [lib for libs in LANE_LIBRARIES.values() for lib in libs]))
# Recorded deviations from the oracle's selection, applied by derive() to
# every manifest it writes, so a re-derivation reproduces them: {library:
# [(unit, after)]}, `unit` compiled into `library` in the group of `after`
# (its includes, defines and flags), right after it, and its file vendored.
# fx-chromeh6 part 7 (review r2 finding 2, sdk/gallium/patches/0009):
# src/gallium/auxiliary/nir/nir_to_tgsi_info.c, the draw module's scan of a
# NIR shader (nir_tgsi_scan_shader), which meson compiles into libgallium
# only under draw_with_llvm (Mesa 21.3.9 src/gallium/auxiliary/meson.build:
# 343, the file at :422; 26.2.2 the same at :294 and :378). CiukiOS builds
# without LLVM; without the scan draw_create_fragment_shader (draw_fs.c)
# leaves a NIR fragment shader's inputs unknown, so draw's wide point stage
# generates no sprite coordinate for i915 or Chrome9. Every distribution's
# LLVM build of Mesa compiles it.
DEVIATIONS = {'libgallium': [('src:src/gallium/auxiliary/nir/nir_to_tgsi_info.c',
                              'src:src/gallium/auxiliary/nir/nir_to_tgsi.c')]}


def ninja_edges(path):
    """CUSTOM_COMMAND edges of build.ninja: output -> (outputs, inputs, implicit, command)."""
    text = path.read_text().replace('$\n', '')
    edges = {}
    lines = text.splitlines()
    for i, line in enumerate(lines):
        m = re.match(r'^build (.*?): CUSTOM_COMMAND(.*)$', line)
        if not m:
            continue
        outputs = [o.replace('$ ', ' ') for o in re.split(r'(?<!\$) ', m[1].strip())]
        rest = m[2]
        explicit, _, implicit = rest.partition('|')
        implicit = implicit.split('||')[0]
        command = None
        for follow in lines[i + 1:i + 8]:
            c = re.match(r'^ COMMAND = (.*)$', follow)
            if c:
                command = c[1]
                break
        edge = (outputs, explicit.split(), implicit.split(), command)
        for o in outputs:
            edges[o] = edge
    return edges


def ninja_deps(oracle):
    """Header dependencies of every object: ninja keeps them in .ninja_deps
    (deps = gcc deletes the .d files after reading them)."""
    text = subprocess.run(['ninja', '-C', str(oracle), '-t', 'deps'], check=True,
                          capture_output=True, text=True).stdout
    result, current = {}, None
    for line in text.splitlines():
        m = re.match(r'^(\S.*?): #deps \d+', line)
        if m:
            current = result.setdefault(m[1], [])
        elif line.startswith('    ') and current is not None:
            current.append(line.strip())
    return result


def classify(path, source, build):
    """'src:<rel>' for an upstream file, 'gen:<rel>' for a generated one."""
    p = Path(path)
    if not p.is_absolute():
        p = (build / p)
    p = Path(_normalize(p))
    try:
        return 'src:' + str(p.relative_to(source))
    except ValueError:
        pass
    try:
        return 'gen:' + str(p.relative_to(build))
    except ValueError:
        return None


def _normalize(p):
    parts = []
    for part in Path(p).parts:
        if part == '..':
            parts.pop()
        elif part != '.':
            parts.append(part)
    return str(Path(*parts))


def command_template(command, source, build):
    """A generator command with host paths replaced by ${SRC}/${BUILD}/${PYTHON}.

    meson's `--internal exe --capture FILE -- CMD...` wrapper becomes
    {'capture': FILE, 'argv': CMD}."""
    argv = shlex.split(command)
    capture = None
    if len(argv) > 2 and argv[1:3] == ['--internal', 'exe']:
        rest = argv[3:]
        while rest and rest[0] != '--':
            if rest[0] == '--capture':
                capture = rest[1]
                rest = rest[2:]
            else:
                raise ValueError('unknown meson exe wrapper option: ' + rest[0])
        argv = rest[1:]
    out = []
    for a in argv:
        if a.endswith(('/python3', '/python')) and Path(a).name.startswith('python'):
            out.append('${PYTHON}')
            continue
        if Path(a).name in ('bison', 'flex'):
            out.append('${' + Path(a).name.upper() + '}')
            continue
        out.append(_template_path(a, source, build))
    return {'capture': _template_path(capture, source, build) if capture else None, 'argv': out}


def _template_path(a, source, build):
    def one(token):
        if not token or token.startswith('-') and '=' not in token:
            return token
        prefix = ''
        if token.startswith('-') and '=' in token:
            prefix, token = token.split('=', 1)
            prefix += '='
        cls = None
        if '/' in token and not token.startswith(('http', '${')):
            cls = classify(token, source, build)
        if cls and cls.startswith('src:'):
            return prefix + '${SRC}/' + cls[4:]
        if cls and cls.startswith('gen:'):
            return prefix + '${BUILD}/' + cls[4:]
        return prefix + token
    return one(a)


def python_imports(script):
    """Top-level module names a generator script imports (sibling modules)."""
    try:
        tree = ast.parse(script.read_text(), str(script))
    except SyntaxError:
        return set()
    names = set()
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            names.update(a.name.split('.')[0] for a in node.names)
        elif isinstance(node, ast.ImportFrom) and node.module and node.level == 0:
            names.add(node.module.split('.')[0])
    return names


def derive(oracle, source, libraries):
    oracle = Path(oracle).resolve()
    source = Path(source).resolve()
    commands = json.loads((oracle / 'compile_commands.json').read_text())
    edges = ninja_edges(oracle / 'build.ninja')
    deps = ninja_deps(oracle)
    selected = {}
    for c in commands:
        for lib in libraries:
            if f'/{lib}.a.p/' in '/' + c['output'] or c['output'].startswith(f'{lib}.a.p/'):
                selected.setdefault(lib, []).append(c)
    missing = [lib for lib in libraries if lib not in selected]
    if missing:
        raise SystemExit('libraries absent from the oracle: ' + ', '.join(missing))
    # Configuration defines common to every selected object: meson pre_args.
    define_sets = []
    for objs in selected.values():
        for c in objs:
            define_sets.append({a for a in shlex.split(c['command']) if a.startswith(('-D', '-U'))})
    config = set.intersection(*define_sets)
    vendor = set()
    generated = set()
    result = {}
    for lib in libraries:
        units = []
        for c in sorted(selected[lib], key=lambda c: c['file']):
            argv = shlex.split(c['command'])
            src = classify(c['file'], source, oracle)
            if not src:
                raise SystemExit('source outside the trees: ' + c['file'])
            if src.startswith('src:'):
                vendor.add(src[4:])
            else:
                generated.add(src[4:])
            includes, defines, flags = [], [], []
            skip = False
            for i, a in enumerate(argv[1:], 1):
                if skip:
                    skip = False
                    continue
                if a in ('-o', '-MF', '-MQ', '-include'):
                    skip = True  # -include: host-only compat header, recipe adds it per profile
                    continue
                if a in ('-c', '-MD') or a == c['file'] or a.endswith(c['file']):
                    continue
                if a.startswith('-I'):
                    cls = classify(a[2:], source, oracle)
                    # A system directory (a dependency() of the oracle host,
                    # e.g. /usr/include/libdrm) is kept as sys:<path>; the
                    # recipe maps each one to a vendored equivalent or fails.
                    includes.append(cls or 'sys:' + a[2:])
                elif a.startswith(('-D', '-U')):
                    if a not in config:
                        defines.append(a)
                elif a.startswith('-Wno-error=incompatible-pointer-types-discards'):
                    continue  # host-only (glibc C23 const-generic memchr), recipe adds it per profile
                elif a in ('-fdiagnostics-color=always', '-Winvalid-pch'):
                    continue  # terminal/PCH noise, no effect on the objects
                else:
                    flags.append(a)
            lang = 'c++' if argv[0].endswith('++') else ('asm' if c['file'].endswith('.S') else 'c')
            units.append({'source': src, 'lang': lang, 'includes': includes, 'defines': defines, 'flags': flags})
            for d in deps.get(c['output'], ()):
                cls = classify(d, source, oracle)
                if cls and cls.startswith('src:'):
                    vendor.add(cls[4:])
                elif cls and cls.startswith('gen:'):
                    generated.add(cls[4:])
        # One group per identical (language, includes, defines, flags): every
        # unit of a meson target normally shares them.
        groups = {}
        for u in units:
            key = (u['lang'], tuple(u['includes']), tuple(u['defines']), tuple(u['flags']))
            groups.setdefault(key, []).append(u['source'])
        result[lib] = [{'lang': k[0], 'includes': list(k[1]), 'defines': list(k[2]), 'flags': list(k[3]),
                        'sources': v} for k, v in sorted(groups.items(), key=lambda kv: kv[1][0])]
    # Generator edges for every generated file, recursively through inputs.
    pending = sorted(generated)
    gens = {}
    while pending:
        g = pending.pop()
        if g not in edges:
            raise SystemExit('no generator for ' + g)
        outputs, explicit, implicit, command = edges[g]
        key = outputs[0]
        if key in gens:
            continue
        inputs = []
        for f in explicit + implicit:
            cls = classify(f, source, oracle) if '/' in f else None
            if cls and cls.startswith('src:'):
                inputs.append(cls)
                vendor.add(cls[4:])
            elif cls and cls.startswith('gen:'):
                inputs.append(cls)
                if cls[4:] not in gens and cls[4:] not in generated:
                    generated.add(cls[4:])
                    pending.append(cls[4:])
        gens[key] = {'outputs': outputs, 'inputs': inputs, **command_template(command, source, oracle)}
        for o in outputs:
            generated.add(o)
    # Python modules imported by the generator scripts, from their directories.
    scripts = {v for v in vendor if v.endswith('.py')}
    seen = set()
    while scripts - seen:
        s = sorted(scripts - seen)[0]
        seen.add(s)
        for name in python_imports(source / s):
            for folder in (Path(s).parent,):
                candidate = folder / (name + '.py')
                if (source / candidate).exists():
                    vendor.add(str(candidate))
                    scripts.add(str(candidate))
    # Files a generator reads by name at run time (XML includes, CSV data).
    # A directory argument is a generator's module search path (u_trace.py's
    # -p src/util/perf): its Python modules.
    for g in gens.values():
        for a in g['argv']:
            if a.startswith('${SRC}/'):
                rel = a[len('${SRC}/'):]
                if (source / rel).is_dir():
                    vendor.update(str(Path(rel) / f.name) for f in (source / rel).glob('*.py'))
                else:
                    vendor.add(rel)
    for xml in sorted(v for v in vendor if v.endswith('.xml')):
        for inc in re.findall(r'<xi:include\s+href="([^"]+)"', (source / xml).read_text()):
            vendor.add(str(Path(xml).parent / inc))
    # License texts of the vendored tree.
    for lic in ('docs/license.rst', 'VERSION'):
        vendor.add(lic)
    # Host-test inputs of the lanes whose libraries are selected.
    for lane, libs in LANE_LIBRARIES.items():
        if set(libs) <= set(libraries):
            vendor.update(LANE_TEST_FILES.get(lane, ()))
    return apply_deviations({
        'upstream': 'mesa-21.3.9',
        'libraries': libraries,
        'host_profile': {'defines': sorted(config)},
        'units': result,
        'generators': [gens[k] for k in sorted(gens)],
        'vendor': sorted(vendor),
    })


def apply_deviations(manifest):
    """Add DEVIATIONS to a derived manifest (in place); returns it."""
    for lib, units in DEVIATIONS.items():
        groups = manifest['units'].get(lib)
        if groups is None:
            continue  # a library outside this derivation
        for unit, after in units:
            group = next((g for g in groups if after in g['sources']), None)
            if group is None:
                raise SystemExit(f'deviation {unit}: {after} is not a {lib} unit of the oracle')
            if unit in (s for g in groups for s in g['sources']):
                raise SystemExit(f'deviation {unit}: the oracle already compiles it into {lib}')
            group['sources'].insert(group['sources'].index(after) + 1, unit)
            manifest['vendor'] = sorted(set(manifest['vendor']) | {unit.split(':', 1)[1]})
    return manifest


def core_identity(new, old):
    """Differences between the core part of two manifests: the host profile,
    the generators and every CORE_LIBRARIES entry. Empty when a lane's oracle
    left the shared core exactly as it was."""
    diff = []
    if new['host_profile'] != old['host_profile']:
        a, b = set(old['host_profile']['defines']), set(new['host_profile']['defines'])
        diff.append(f'host_profile: removed {sorted(a - b)} added {sorted(b - a)}')
    if new['generators'] != old['generators']:
        diff.append('generators')
    for lib in CORE_LIBRARIES:
        if new['units'].get(lib) != old['units'].get(lib):
            diff.append('units:' + lib)
    return diff


ARCHIVE = {
    'name': 'mesa-21.3.9.tar.xz',
    'url': 'https://archive.mesa3d.org/older-versions/21.x/mesa-21.3.9.tar.xz',
    # Published in the release notes, https://docs.mesa3d.org/relnotes/21.3.9.html
    'sha256': '91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c',
    'release_notes': 'https://docs.mesa3d.org/relnotes/21.3.9.html',
}


def vendor(manifest, source, destination, previous=None):
    """Copy the manifest's vendor list byte for byte and write UPSTREAM.json.

    Files already vendored by other lanes (previous UPSTREAM.json) are kept:
    the vendored tree is the union of every lane's list."""
    import hashlib
    import shutil
    source, destination = Path(source), Path(destination)
    files = dict(previous or {})
    for rel in manifest['vendor']:
        data = (source / rel).read_bytes()
        target = destination / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.exists() or target.read_bytes() != data:
            shutil.copyfile(source / rel, target)
        files[rel] = hashlib.sha256(data).hexdigest()
    upstream = {'url': ARCHIVE['url'], 'archive_sha256': ARCHIVE['sha256'],
                'release_notes': ARCHIVE['release_notes'],
                'selection': 'sdk/gallium/manifest.json vendor list (derive_manifest.py): every upstream '
                             'file the selected meson libraries compile, include or generate from',
                'files': dict(sorted(files.items()))}
    (destination / 'UPSTREAM.json').write_text(json.dumps(upstream, indent=1) + '\n')
    return upstream


def _license_block(text, name):
    """The leading licence comment of a vendored file, or None."""
    lines = text.splitlines()
    keys = ('Permission', 'Copyright', 'License', 'LICENSE', 'license', 'public domain', 'SPDX')
    if name.endswith(('.c', '.h', '.cpp', '.hpp', '.cc', '.y', '.yy', '.l', '.ll', '.glsl', '.S', '.inc')):
        # The first comment block (of the first 120 lines) that states terms;
        # editor modelines and include guards may come first.
        i, block = 0, []
        while i < min(len(lines), 120) and not block:
            line = lines[i].lstrip()
            if line.startswith('//'):
                end = i
                while end < len(lines) and lines[end].lstrip().startswith('//'):
                    end += 1
            elif '/*' in line:
                end = i
                while end < len(lines) and '*/' not in lines[end]:
                    end += 1
                end += 1
            else:
                i += 1
                continue
            candidate = lines[i:end]
            if any(k.lower() in '\n'.join(candidate).lower() for k in keys):
                block = candidate
            i = max(end, i + 1)
    elif name.endswith('.py'):
        start = 1 if lines and lines[0].startswith('#!') else 0
        while start < len(lines) and not lines[start].startswith('#'):
            start += 1
        end = start
        while end < len(lines) and lines[end].startswith('#'):
            end += 1
        block = lines[start:end]
    elif name.endswith('.xml'):
        text = '\n'.join(lines[:80])
        i, j = text.find('<!--'), text.find('-->')
        block = text[i:j + 3].splitlines() if i >= 0 and j > i else []
    else:
        return None
    joined = '\n'.join(block).strip()
    return joined if joined and any(k.lower() in joined.lower() for k in keys) else None


def notice(destination):
    """NOTICE.txt: every distinct licence/copyright header of the vendored
    files, with the files that carry it (the form of mesa-7.11.2/NOTICE.txt)."""
    destination = Path(destination)
    files = json.loads((destination / 'UPSTREAM.json').read_text())['files']
    groups, bare = {}, []
    for rel in sorted(files):
        block = _license_block((destination / rel).read_text(errors='replace'), rel)
        if block:
            groups.setdefault(block, []).append(rel)
        else:
            bare.append(rel)
    out = ['Mesa 21.3.9 copyright and license notices (fx-gpuplat import). Per-file terms govern.',
           'The core is MIT (docs/license.rst, vendored). Other terms present in this subset:',
           'BSD-style (softfloat, xxhash, MLAA postprocess, float64.glsl), Boost Software',
           'License 1.0 (include/c11/threads*.h), Apache-2.0 (Vulkan headers, gl.xml registry),',
           'public domain (util/sha1). bison/flex output generated at build time keeps the',
           "generators' own skeleton exceptions.", '',
           'Files without a licence header (covered by docs/license.rst): ' + ', '.join(bare), '']
    for block, names in sorted(groups.items(), key=lambda kv: kv[1][0]):
        out += ['Files: ' + ', '.join(names), block, '']
    (destination / 'NOTICE.txt').write_text('\n'.join(out))
    return len(groups), len(bare)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--oracle', required=True, type=Path, help='configured and built meson build directory')
    ap.add_argument('--source', required=True, type=Path, help='the extracted, hash-checked upstream tree')
    ap.add_argument('--libraries', nargs='*', default=ALL_LIBRARIES)
    ap.add_argument('--allow-core-change', action='store_true',
                    help='gpuplat only: accept a core that differs from the existing manifest')
    ap.add_argument('--out', type=Path, default=Path(__file__).resolve().parent / 'manifest.json')
    ap.add_argument('--vendor', type=Path, help='also copy the vendor list here (third_party/mesa-21.3.9)')
    args = ap.parse_args()
    manifest = derive(args.oracle, args.source, args.libraries)
    if args.out.exists() and not args.allow_core_change:
        changed = core_identity(manifest, json.loads(args.out.read_text()))
        if changed:
            raise SystemExit('the oracle changes the shared core entries: ' + '; '.join(changed))
    args.out.write_text(json.dumps(manifest, indent=1, sort_keys=False) + '\n')
    if args.vendor:
        old = args.vendor / 'UPSTREAM.json'
        vendor(manifest, args.source, args.vendor, json.loads(old.read_text())['files'] if old.exists() else None)
        notice(args.vendor)
    print(f"{sum(len(g['sources']) for u in manifest['units'].values() for g in u)} units, {len(manifest['generators'])} generators, "
          f"{len(manifest['vendor'])} vendored files -> {args.out}", file=sys.stderr)
