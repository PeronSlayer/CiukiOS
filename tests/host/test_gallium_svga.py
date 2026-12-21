#!/usr/bin/env python3
"""fx-svga round 2 host tier: the VMware SVGA3D Gallium family of the CiukiOS
Gallium module (sdk/gallium/svga.c) on the shared Mesa 21.3.9 tree and the
module's one libdrm personality (sdk/gallium/libdrm.c, cg_drm.h; fx-gpuplat
round 2, whose own tests are tests/host/test_linuxdrm.py).

1. Vendored inputs: the svga pipe driver and the svga/drm winsys are in
   third_party/mesa-21.3.9 (UPSTREAM.json hashes, which test_gallium_core.py
   also checks file by file), every manifest unit of libsvga/libsvgadrm and
   every header they include resolves there; the lane's former copy
   third_party/mesa-21.3.9-svga is gone; the shared core entries of the
   manifest are untouched by the svga libraries.
2. Build (sdk/gallium/build.py, the same output folders as
   test_gallium_core.py): libsvga and libsvgadrm compiled from the manifest;
   the winsys' buffer-object mappings bound to the personality by the forced
   include drm_platform.h (cg_drm_mmap/cg_drm_munmap referenced, no
   mmap/mmap64/munmap left in libsvgadrm); the libdrm functions it needs are
   all defined by the personality; the module links the svga driver and
   winsys and exports exactly the cm_* boundary plus sdk/mesa/device.h's
   cm_device_* functions (test_gallium_core.py's rule).
3. tests/host/gallium_svga_test.c: the family through cm_create.
Both tiers: ASan/UBSan by default, --no-sanitize for the plain build.
"""
from pathlib import Path
import importlib.util
import json
import re
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('gallium_build', ROOT / 'sdk/gallium/build.py')
gallium = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gallium)

BOUNDARY = {'cm_create', 'cm_destroy', 'cm_make_current', 'cm_swap', 'cm_finish', 'cm_get_proc',
            'cm_get_cost', 'cm_share', 'cm_error', 'cm_platform_initialize', 'cm_platform_shutdown',
            # fx-cxwglswap's swap-control boundary (sdk/mesa/ciuki_mesa.h), in the
            # module since fx-gpuplat round 4 (as tests/host/test_gallium_core.py).
            'cm_swap_control', 'cm_set_swap_interval', 'cm_wait_swap',
            # fx-intelops round 5 (lead decision R5.5-1): the frontend's
            # optional cm_flipped, so opengl32 sends no dispatcher PRESENT
            # after a hardware family's swap (sdk/gallium/frontend.c).
            'cm_flipped'}
CORE = ['libmesa_util', 'libmesa_format', 'libcompiler', 'libnir', 'libglcpp', 'libglsl', 'libglapi_static',
        'libmesa_common', 'libmesa_sse41', 'libmesa_gallium', 'libgallium', 'libws_null', 'libsoftpipe',
        'libosmesa_st']
# libdrm 2.4.110 entry points the personality implements (libdrm.c).
PERSONALITY = {'drmIoctl', 'drmCommandNone', 'drmCommandRead', 'drmCommandWrite', 'drmCommandWriteRead',
               'drmGetVersion', 'drmFreeVersion', 'drmGetCap', 'drmSetClientCap', 'drmPrimeHandleToFD',
               'drmPrimeFDToHandle', 'drmCloseBufferHandle', 'drmOpen', 'drmClose', 'drmMsg'}
# Buffer-object mappings of the winsys (vmw_screen_ioctl.c:691, :664, :717 via util/os_mman.h).
MAPPINGS = {'mmap', 'mmap64', 'munmap'}
DEVICE = set(re.findall(r'\b(cm_device_[a-z_]+)\(', (ROOT / 'sdk/mesa/device.h').read_text()))


def check_vendored():
    m = gallium.manifest()
    up = json.loads((gallium.MESA / 'UPSTREAM.json').read_text())['files']
    assert not (ROOT / 'third_party/mesa-21.3.9-svga').exists(), 'the lane copy must be gone (merged into the MG21 tree)'
    # Lanes follow the core in derive_manifest.py LANE_LIBRARIES order (r300,
    # svga, then fx-nv30's nouveau lane since its round 7: svga's two
    # libraries are consecutive, no longer the last ones).
    lanes = m['libraries'][len(CORE):]
    at = lanes.index('libsvga') if 'libsvga' in lanes else -1
    assert m['libraries'][:len(CORE)] == CORE and lanes[at:at + 2] == ['libsvga', 'libsvgadrm'], m['libraries']
    count = 0
    for lib in ('libsvga', 'libsvgadrm'):
        for g in m['units'][lib]:
            for src in g['sources']:
                kind, rel = src.split(':', 1)
                assert kind == 'src' and rel in up, src
                count += 1
    for d in ('src/gallium/drivers/svga/', 'src/gallium/winsys/svga/drm/'):
        assert any(f.startswith(d) for f in up), d
    svga = [f for f in up if '/svga/' in f]
    notice = (gallium.MESA / 'NOTICE.txt').read_text()
    for f in svga:
        assert f in notice, f'{f} missing from NOTICE.txt'
    print(f'PASS vendored svga: {count} units of libsvga/libsvgadrm, {len(svga)} svga files listed with hashes '
          f'and notices in third_party/mesa-21.3.9; mesa-21.3.9-svga gone')


def nm(path, *args):
    return subprocess.run(['nm', *args, str(path)], check=True, capture_output=True, text=True).stdout


def check_objects(out):
    lib = out / 'lib'
    undefined = {line.split()[-1] for line in nm(lib / 'libsvgadrm.a', '-u').splitlines()
                 if line.strip() and not line.endswith(':')}
    left = undefined & MAPPINGS
    assert not left, f'mappings the winsys still makes through the C library: {sorted(left)}'
    bound = {s for s in undefined if s.startswith('cg_drm_')}
    assert bound == {'cg_drm_mmap', 'cg_drm_munmap'}, bound
    drm = {s for s in undefined if s.startswith('drm')}
    assert drm <= PERSONALITY, f'libdrm functions without a personality: {sorted(drm - PERSONALITY)}'
    glue = {line.split()[-1] for line in nm(lib / 'libciuki-gallium-glue.a', '--defined-only').splitlines()
            if line.strip() and not line.endswith(':') and line.split()[-2] in ('T', 'D', 'R', 'B')}
    assert PERSONALITY <= glue and bound <= glue, sorted((PERSONALITY | bound) - glue)
    module = out / 'libciuki-gallium.so'
    exported = set(nm(module, '-D', '--defined-only', '--format=just-symbols').split())
    assert len(DEVICE) >= 15, DEVICE
    assert exported == BOUNDARY | DEVICE, f'exports differ: {sorted(exported ^ (BOUNDARY | DEVICE))}'
    local = set(nm(module, '--format=just-symbols').split())
    linked = {'svga_screen_create', 'svga_drm_winsys_screen_create', 'vmw_ioctl_init', 'cg_svga_family',
              'drmCommandWriteRead', 'cg_drm_mmap'}
    assert linked <= local, f'not linked: {sorted(linked - local)}'
    print(f'PASS objects: libsvgadrm needs {len(drm)} libdrm functions ({", ".join(sorted(drm))}), all in the '
          f'personality (libdrm.c); its buffer-object mappings are bound to {", ".join(sorted(bound))} '
          f'(drm_platform.h), no mmap/munmap of its own; the module links svga and exports exactly the '
          f'{len(BOUNDARY)} cm_* and {len(DEVICE)} cm_device_* functions')


def run(binary, sanitize):
    env = dict(os.environ)
    env.pop('GALLIUM_DRIVER', None)
    for key in ('SVGA_VGPU10', 'SVGA_FORCE_HOST_BACKED', 'SVGA_FORCE_COHERENT', 'SVGA_FORCE_KERNEL_UNMAPS'):
        env.pop(key, None)
    if sanitize:
        env['ASAN_OPTIONS'] = env.get('ASAN_OPTIONS', 'detect_leaks=1')
    subprocess.run([str(binary)], check=True, env=env)


def main():
    sanitize = '--no-sanitize' not in sys.argv
    check_vendored()
    out = ROOT / 'build/host' / ('gallium-core-sanitize' if sanitize else 'gallium-core')
    gallium.build(out, sanitize=sanitize, jobs=int(os.environ.get('GALLIUM_JOBS', '4')))
    check_objects(out)
    flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE', '-D_FILE_OFFSET_BITS=64',
             '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa')]
    if sanitize:
        flags += gallium.SANITIZE
    family = out / 'gallium_svga_test'
    # The UAPI of the source tree, as scripts/headers_install.sh would install it (__user removed).
    # vmwgfx_drm.h includes "drm.h" from its own directory, whose copy is the
    # shared layer tree's since fx-svga round 4 (the vmwgfx import carries no
    # duplicate): the quote search names it.
    subprocess.run(['clang', *flags, '-D__user=', '-isystem', str(ROOT / 'third_party/linux-vmwgfx-6.1.100/include/uapi'),
                    '-iquote', str(ROOT / 'third_party/linux-drm-6.1.100/include/uapi/drm'),
                    '-isystem', str(ROOT / 'third_party/linux-drm-6.1.100/include/uapi'),
                    str(ROOT / 'tests/host/gallium_svga_test.c'), str(out / 'libciuki-gallium.so'),
                    '-Wl,-rpath,' + str(out), '-o', str(family)], check=True)
    run(family, sanitize)
    print('PASS test_gallium_svga' + (' (ASan/UBSan)' if sanitize else ''))


if __name__ == '__main__':
    main()
