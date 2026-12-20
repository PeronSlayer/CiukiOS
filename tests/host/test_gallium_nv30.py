#!/usr/bin/env python3
"""fx-nv30 round 2 host tier: the nv30 Gallium family in the CiukiOS Gallium
module (docs/design/f7-family-nvidia-nv30.md section 7).

1. Sources: the Mesa 21.3.9 nouveau driver and winsys are in the shared
   third_party/mesa-21.3.9 tree only (no second copy), every manifest unit of
   libnouveau/libnouveauwinsys/libgalliumvl_stub is a vendored file whose
   SHA-256 matches UPSTREAM.json, and the libdrm 2.4.110 libdrm_nouveau
   units match their SHA256SUMS.
2. Build (sdk/gallium/build.py): the core, the nouveau libraries, libdrm_nouveau
   and the glue, ASan/UBSan by default (--no-sanitize for the plain tier).
3. The module still exports exactly the private cm_* boundary.
4. tests/host/gallium_nv30_test.c drives GL through that boundary on an NV34
   and an NV40 nouveau DRM 1.3.1 fixture and checks the refusal of an NV25.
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
            # fx-cxwglswap's swap-control boundary (sdk/mesa/ciuki_mesa.h), as
            # tests/host/test_gallium_core.py lists it (round-7 merge).
            'cm_swap_control', 'cm_set_swap_interval', 'cm_wait_swap',
            # fx-intelops round 5 (lead decision R5.5-1): the frontend's
            # optional cm_flipped, so opengl32 sends no dispatcher PRESENT
            # after a hardware family's swap (sdk/gallium/frontend.c).
            'cm_flipped'}
FAMILY_LIBRARIES = ('libnouveau', 'libnouveauwinsys', 'libgalliumvl_stub')
# fx-gpuplat round 2: the module also exports the device adapter of
# sdk/mesa/device.h (tests/host/test_gallium_core.py, the same rule).
DEVICE = set(re.findall(r'\b(cm_device_[a-z_]+)\(', (ROOT / 'sdk/mesa/device.h').read_text()))


def check_sources():
    assert not (ROOT / 'third_party/mesa-21.3.9-nouveau').exists(), 'second Mesa copy present'
    files = json.loads((gallium.MESA / 'UPSTREAM.json').read_text())['files']
    m = gallium.manifest()
    units = 0
    for lib in FAMILY_LIBRARIES:
        assert lib in m['units'], lib + ' missing from the manifest'
        for g in m['units'][lib]:
            for src in g['sources']:
                kind, rel = src.split(':', 1)
                assert kind == 'src' and rel in files, src
                assert hashlib.sha256((gallium.MESA / rel).read_bytes()).hexdigest() == files[rel], rel
                units += 1
    nouveau = [rel for rel in files if rel.startswith(('src/gallium/drivers/nouveau/', 'src/gallium/winsys/nouveau/'))]
    for rel in nouveau:
        assert hashlib.sha256((gallium.MESA / rel).read_bytes()).hexdigest() == files[rel], rel
    libdrm = gallium.LIBDRM_NV
    count = 0
    for line in filter(None, (libdrm / 'SHA256SUMS').read_text().split('\n')):
        digest, rel = line.split(None, 1)
        assert hashlib.sha256((libdrm / rel).read_bytes()).hexdigest() == digest, rel
        count += 1
    for src in gallium.LIBDRM_NOUVEAU['sources']:
        assert (libdrm / src).is_file(), src
    print(f'PASS sources: {units} nouveau/winsys/vl-stub units and {len(nouveau)} nouveau files in the shared '
          f'Mesa 21.3.9 tree match UPSTREAM.json; {count} libdrm 2.4.110 files match SHA256SUMS', flush=True)


def main():
    sanitize = '--no-sanitize' not in sys.argv
    check_sources()
    out = ROOT / 'build/host' / ('gallium-nv30-sanitize' if sanitize else 'gallium-nv30')
    module = gallium.build(out, sanitize=sanitize, jobs=int(os.environ.get('GALLIUM_JOBS', '4')))
    exported = set(subprocess.run(['nm', '-D', '--defined-only', '--format=just-symbols', str(module)],
                                  check=True, capture_output=True, text=True).stdout.split())
    assert exported == BOUNDARY | DEVICE, f'exports differ: {sorted(exported ^ (BOUNDARY | DEVICE))}'
    print(f'PASS module: {module.name} exports exactly the {len(BOUNDARY)} cm_* functions and the {len(DEVICE)} '
          f'cm_device_* functions of sdk/mesa/device.h', flush=True)
    binary = out / 'gallium_nv30_test'
    port = ROOT / 'src/kernel/drivers/video/nv2d/nouveau61'
    flags = ['-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE',
             '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'), '-I', str(port),
             '-I', str(ROOT / 'tests/host'),
             '-isystem', str(gallium.MESA / 'include'), '-isystem', str(ROOT / 'third_party/libdrm-headers'),
             '-isystem', str(gallium.LIBDRM_NV / 'include/drm'), '-isystem', str(gallium.LIBDRM_NV / 'nouveau')]
    if sanitize:
        flags += gallium.SANITIZE
    # round 3: the kernel port's pushbuffer verifier, compiled unchanged into the fixture
    subprocess.run(['clang', *flags, str(ROOT / 'tests/host/gallium_nv30_test.c'), str(port / 'verify.c'),
                    str(module), '-lm', '-Wl,-rpath,' + str(out), '-o', str(binary)], check=True)
    env = dict(os.environ)
    for key in ('GALLIUM_DRIVER', 'NOUVEAU_LIBDRM_DEBUG', 'NV30_MAX_MSAA', 'NOUVEAU_LIBDRM_VRAM_LIMIT_PERCENT',
                'NOUVEAU_LIBDRM_GART_LIMIT_PERCENT', 'NOUVEAU_SVM', 'NOUVEAU_MESA_DEBUG'):
        env.pop(key, None)
    env['ASAN_OPTIONS'] = env.get('ASAN_OPTIONS', 'detect_leaks=1')
    subprocess.run([str(binary)], check=True, env=env)
    print('PASS test_gallium_nv30' + (' (ASan/UBSan)' if sanitize else ''))


if __name__ == '__main__':
    main()
