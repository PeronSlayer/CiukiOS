#!/usr/bin/env python3
"""fx-gpuplat host tier: the Mesa 21.3.9 Gallium core module.

1. Vendored inputs: every file of third_party/mesa-21.3.9 and
   third_party/python-mako matches its UPSTREAM.json SHA-256; the manifest's
   units, includes and generator inputs all resolve inside the vendored tree.
2. Build (sdk/gallium/build.py): generators, the 826 upstream units and the
   glue, ASan/UBSan by default (--no-sanitize for the plain tier).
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


def main():
    sanitize = '--no-sanitize' not in sys.argv
    check_vendored()
    out = ROOT / 'build/host' / ('gallium-core-sanitize' if sanitize else 'gallium-core')
    module = gallium.build(out, sanitize=sanitize, jobs=int(os.environ.get('GALLIUM_JOBS', '4')))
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


if __name__ == '__main__':
    main()
