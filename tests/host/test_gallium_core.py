#!/usr/bin/env python3
"""fx-gpuplat host tier: the Mesa 21.3.9 Gallium core module.

1. Vendored inputs: every file of third_party/mesa-21.3.9 and
   third_party/python-mako matches its UPSTREAM.json SHA-256; the manifest's
   units, includes and generator inputs all resolve inside the vendored tree.
2. Build (sdk/gallium/build.py): generators, the 827 upstream units (826 of
   the meson oracle and derive_manifest.py's recorded deviation
   nir_to_tgsi_info.c, fx-chromeh6 part 7) and the glue, ASan/UBSan by
   default (--no-sanitize for the plain tier); the listed header patch 0009
   reaches every unit that includes the header (check_header_patches).
3. The module exports exactly the private cm_* boundary.
4. tests/host/gallium_core_test.c renders through that boundary.
Optional: --oracle DIR compares every generated file with a meson build of
the same tree (sdk/gallium/derive_manifest.py documents how one is made).
"""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('gallium_build', ROOT / 'sdk/gallium/build.py')
gallium = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gallium)

BOUNDARY = {'cm_create', 'cm_destroy', 'cm_make_current', 'cm_swap', 'cm_finish', 'cm_get_proc',
            'cm_get_cost', 'cm_share', 'cm_error', 'cm_platform_initialize', 'cm_platform_shutdown',
            # fx-cxwglswap's swap-control boundary (sdk/mesa/ciuki_mesa.h), round 4.
            'cm_swap_control', 'cm_set_swap_interval', 'cm_wait_swap',
            # fx-intelops round 5 (lead decision R5.5-1): the frontend's
            # optional cm_flipped, so opengl32 sends no dispatcher PRESENT
            # after a hardware family's swap (sdk/gallium/frontend.c).
            'cm_flipped'}
# fx-gpuplat round 2: the copied-device adapter compiled into the module
# (sdk/mesa/device.c), which opengl32 opens devices through: every function
# sdk/mesa/device.h declares.
DEVICE = set(re.findall(r'\b(cm_device_[a-z_]+)\(', (ROOT / 'sdk/mesa/device.h').read_text()))


def check_vendored():
    mesa = json.loads((gallium.MESA / 'UPSTREAM.json').read_text())
    assert mesa['archive_sha256'] == '91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c'
    listed = set(mesa['files'])
    present = {str(p.relative_to(gallium.MESA)) for p in gallium.MESA.rglob('*') if p.is_file()}
    present -= {'UPSTREAM.json', 'NOTICE.txt', 'PATCHES.md'}
    assert present == listed, f'unlisted {sorted(present - listed)[:5]} missing {sorted(listed - present)[:5]}'
    for rel, digest in mesa['files'].items():
        assert hashlib.sha256((gallium.MESA / rel).read_bytes()).hexdigest() == digest, rel
    mako = json.loads((gallium.MAKO / 'UPSTREAM.json').read_text())
    count = 0
    for package in mako['packages'].values():
        for rel, digest in package['files'].items():
            assert hashlib.sha256((gallium.MAKO / rel).read_bytes()).hexdigest() == digest, rel
            count += 1
    m = gallium.manifest()
    assert set(m['vendor']) <= listed
    for lib, groups in m['units'].items():
        for g in groups:
            for src in g['sources']:
                kind, rel = src.split(':', 1)
                assert kind == 'gen' or rel in listed, src
            for inc in g['includes']:
                kind, rel = inc.split(':', 1)
                assert kind != 'sys' or rel in gallium.SYSTEM_INCLUDES, inc
    for g in m['generators']:
        for ref in g['inputs']:
            kind, rel = ref.split(':', 1)
            assert kind == 'gen' or rel in listed, ref
    units = sum(len(g['sources']) for gs in m['units'].values() for g in gs)
    print(f'PASS vendored: {len(listed)} Mesa 21.3.9 files and {count} Mako/MarkupSafe files match '
          f'UPSTREAM.json; {units} units and {len(m["generators"])} generators resolve inside them')
    assert not list(ROOT.joinpath('third_party').rglob('__pycache__')), 'bytecode written into third_party'


def check_oracle(oracle, gen):
    m = gallium.manifest()
    rel = os.path.relpath(gallium.MESA, gen).encode()
    same = 0
    for g in m['generators']:
        for o in g['outputs']:
            ours = (gen / o).read_bytes().replace(rel, b'@SRC')
            theirs = (oracle / o).read_bytes()
            theirs = theirs.replace(os.path.relpath(oracle.parent / 'src/mesa-21.3.9', oracle).encode(), b'@SRC')
            assert ours == theirs, o
            same += 1
    print(f'PASS oracle: {same} generated files identical to the meson build (source-root spelling aside)')


def check_header_patches(out, sanitize):
    """fx-chromeh6 part 7 (review r2 finding 2, core patch 0009): every unit
    the recipe compiles (the manifest's, libdrm's and libchrome9's) that
    includes a listed header (build.py HEADER_PATCHES) has the patched copy
    forced in first, and no other unit has; nir_to_tgsi_info.c is a
    libgallium unit (derive_manifest.py DEVIATIONS) whose object defines
    nir_tgsi_scan_shader, the objects of the header's includers call it (no
    empty inline left), and every upstream header its dependency file names
    is in the manifest's vendor list."""
    m = gallium.manifest()
    jobs = gallium.unit_commands(out, sanitize=sanitize, m=m)

    def ref(path):
        # build/external/mesa-21.3.9-ciuki may be a link to a shared checkout's
        # copy: compare against both the bases and their resolved targets.
        p = Path(path).resolve()
        for base in (gallium.MESA, gallium.PATCHED, gallium.MESA.resolve(), gallium.PATCHED.resolve()):
            try:
                return 'src:' + str(p.relative_to(base))
            except ValueError:
                pass
        return str(p)

    for header, listed in gallium.HEADER_PATCHES.items():
        name = Path(header).name
        forced = str(gallium.patched(header))
        include = re.compile(r'^[ \t]*#[ \t]*include[ \t]*["<]([^">]*/)?' + re.escape(name) + r'[">]', re.M)
        includers, forcing = set(), set()
        for lib, obj, cmd, path in jobs:
            if include.search(Path(path).read_text(errors='replace')):
                includers.add(ref(path))
            if any(a == '-include' and b == forced for a, b in zip(cmd, cmd[1:])):
                forcing.add(ref(path))
        assert includers == forcing == set(listed), \
            f'{name}: included by {sorted(includers)}, forced into {sorted(forcing)}, listed {sorted(listed)}'
        print(f'PASS header patch: {name} (sdk/gallium/patches/{gallium.PATCHES[header][0]}) is forced into '
              f'exactly the {len(listed)} of {len(jobs)} units that include it', flush=True)
    rel = 'src/gallium/auxiliary/nir/nir_to_tgsi_info.c'
    assert any('src:' + rel in g['sources'] for g in m['units']['libgallium']), 'nir_to_tgsi_info.c not in libgallium'
    objdir = out / 'obj/libgallium'

    def nm(obj, *args):
        out_ = subprocess.run(['nm', *args, str(objdir / obj)], check=True, capture_output=True, text=True).stdout
        return {line.split()[-1] for line in out_.splitlines() if line.strip()}

    assert 'nir_tgsi_scan_shader' in nm('src_gallium_auxiliary_nir_nir_to_tgsi_info.c.o', '--defined-only')
    callers = ('draw_fs', 'draw_gs', 'draw_tess')
    for unit in callers:
        assert 'nir_tgsi_scan_shader' in nm(f'src_gallium_auxiliary_draw_{unit}.c.o', '-u'), unit
    dep = (objdir / 'src_gallium_auxiliary_nir_nir_to_tgsi_info.c.d').read_text().replace('\\\n', ' ')
    vendored = set(m['vendor'])
    upstream = [ref(d) for d in dep.split(':', 1)[1].split() if ref(d).startswith('src:')]
    missing = [d for d in upstream if d[4:] not in vendored and not Path(gallium.PATCHED / d[4:]).is_file()]
    assert not missing, f'nir_to_tgsi_info.c reads headers outside the vendor list: {missing}'
    print(f'PASS draw scan: libgallium defines nir_tgsi_scan_shader (nir_to_tgsi_info.c, a recorded deviation), '
          f'{", ".join(c + ".c" for c in callers)} call it; its {len(upstream)} upstream inputs are vendored',
          flush=True)


def control_0007(out, flags):
    """fx-chromeh6 part 6 (review r1 finding 12, lead decision 5): 0007's
    level-0 depth branch is the Chrome9 family's TestProxyTexImage only.
    Control: st_cb_texture.c compiled again with st_TestProxyTexImage (every
    driver's) taking the branch, as the shared patch of part 4 did, linked
    into a copy of the module in <out>/control-0007 (build.link_module on
    the same archives) with gallium_core_test relinked against it; softpipe's
    16384x16384 GL_DEPTH_COMPONENT24 TexImage proxy then fits (level 0 is
    exactly SP_MAX_TEXTURE_SIZE, 1 GiB) and test_proxy_depth must fail.
    Output bounded: the run's last 64 KiB in control-0007/run.log."""
    import shutil
    folder = out / 'control-0007'
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    rel = 'src/mesa/state_tracker/st_cb_texture.c'
    shared = gallium.patched('src:' + rel).read_text()
    old = ('   return test_proxy_teximage(ctx, target, numLevels, level, format,\n'
           '                              numSamples, width, height, depth, false);\n')
    assert shared.count(old) == 1, 'control-0007: st_TestProxyTexImage text not found once'
    source = folder / 'st_cb_texture.c'
    source.write_text(shared.replace(old, old.replace('false);', 'true);')))
    cmd = json.loads((out / 'obj/libmesa_gallium/src_mesa_state_tracker_st_cb_texture.c.cmd').read_text())
    original = Path(cmd[cmd.index('-c') + 1])
    obj = folder / Path(cmd[cmd.index('-o') + 1]).name
    cmd[cmd.index('-c') + 1], cmd[cmd.index('-o') + 1] = str(source), str(obj)
    cmd[cmd.index('-MF') + 1] = str(obj.with_suffix('.d'))
    cmd[1:1] = ['-iquote', str(original.parent)]
    subprocess.run(cmd, check=True, timeout=900)
    libraries = []
    for archive in gallium.archives(out):
        if archive.stem == 'libmesa_gallium':
            copy = folder / archive.name
            shutil.copyfile(archive, copy)
            subprocess.run(['ar', 'r', str(copy), str(obj)], check=True, timeout=300)
            archive = copy
        libraries.append(archive)
    module = gallium.link_module(folder, sanitize=True, libraries=libraries)
    binary = folder / 'gallium_core_test'
    subprocess.run(['clang', *flags, str(ROOT / 'tests/host/gallium_core_test.c'), str(module),
                    '-Wl,-rpath,' + str(folder), '-o', str(binary)], check=True, timeout=900)
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
    env.pop('GALLIUM_DRIVER', None)
    log = folder / 'run.log'
    with open(log, 'wb') as f:
        code = subprocess.run([str(binary)], stdout=f, stderr=f, env=env, timeout=600).returncode
    tail = log.read_bytes()[-65536:].decode(errors='replace')
    failed = next((line for line in tail.splitlines() if 'test_proxy_depth' in line and 'Assertion' in line), '')
    if code == 0 or 'width == 0' not in failed or 'PASS proxy depth' in tail:
        raise SystemExit(f'control-0007: exit {code}, the shared branch did not fail the softpipe check\n'
                         f'{tail[-4000:]}')
    print(f'PASS control-0007: with the branch in every driver\'s st_TestProxyTexImage, softpipe fails '
          f'test_proxy_depth at gallium_core_test.c:{failed.split(".c:", 1)[1].split(":", 1)[0]} '
          f'({failed[failed.index("Assertion"):][:80]})', flush=True)
    shutil.rmtree(folder)


def main():
    sanitize = '--no-sanitize' not in sys.argv
    check_vendored()
    out = ROOT / 'build/host' / ('gallium-core-sanitize' if sanitize else 'gallium-core')
    module = gallium.build(out, sanitize=sanitize, jobs=int(os.environ.get('GALLIUM_JOBS', '4')))
    check_header_patches(out, sanitize)
    if '--oracle' in sys.argv:
        check_oracle(Path(sys.argv[sys.argv.index('--oracle') + 1]).resolve(), out / 'gen')
    exported = set(subprocess.run(['nm', '-D', '--defined-only', '--format=just-symbols', str(module)],
                                  check=True, capture_output=True, text=True).stdout.split())
    assert len(DEVICE) >= 15, DEVICE
    assert exported == BOUNDARY | DEVICE, f'exports differ: {sorted(exported ^ (BOUNDARY | DEVICE))}'
    print(f'PASS module: {module.name} exports exactly the {len(BOUNDARY)} cm_* functions and the '
          f'{len(DEVICE)} cm_device_* functions of sdk/mesa/device.h')
    binary = out / 'gallium_core_test'
    flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE',
             '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'), '-isystem', str(gallium.MESA / 'include')]
    if sanitize:
        flags += gallium.SANITIZE
    subprocess.run(['clang', *flags, str(ROOT / 'tests/host/gallium_core_test.c'), str(module),
                    '-Wl,-rpath,' + str(out), '-o', str(binary)], check=True)
    env = dict(os.environ)
    env.pop('GALLIUM_DRIVER', None)
    env['ASAN_OPTIONS'] = env.get('ASAN_OPTIONS', 'detect_leaks=1')
    subprocess.run([str(binary)], check=True, env=env)
    print('PASS test_gallium_core' + (' (ASan/UBSan)' if sanitize else ''))
    if '--control-0007' in sys.argv:
        if not sanitize:
            raise SystemExit('--control-0007 needs the sanitizer tier')
        control_0007(out, flags)


if __name__ == '__main__':
    main()
