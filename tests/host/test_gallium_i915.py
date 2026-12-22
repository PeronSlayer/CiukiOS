#!/usr/bin/env python3
"""fx-i915 round 4 host tier (gen3, client half): the Intel 915G/915GM/945G/
945GM Gallium family of the CiukiOS Gallium module (sdk/gallium/i915.c): Mesa
21.3.9's i915 pipe driver and its i915/drm winsys from the shared
third_party/mesa-21.3.9, on libdrm 2.4.110's libdrm_intel
(the intel subset of third_party/libdrm-2.4.110, the one libdrm 2.4.110
tree since fx-i915 round 9), through the module's one libdrm
personality (sdk/gallium/libdrm.c, cg_drm.h; docs/design/
gpu-platform-complete.md 7.3-7.4; docs/design/f7-family-intel-gen2-gen3.md,
"Gen3 (P6)").

1. Vendored inputs: the whole shared Mesa tree (test_gallium_core's check),
   every manifest unit of libi915/libi915drm in UPSTREAM.json with a notice
   in NOTICE.txt; the libdrm 2.4.110 files (the one tree: radeon, nouveau
   and intel subsets) match SHA256SUMS, UPSTREAM.json lists the same paths
   and has its intel section, NOTICE.txt and PATCHES.md beside them carry
   the intel subset; the manifest's
   libraries are the core plus every lane of derive_manifest.py
   LANE_LIBRARIES.
2. Identity: the chips sdk/gallium/i915.c admits (lead decision 3 of fx-i915
   round 4: 915G, 915GM, 945G, 945GM) are each in the Mesa driver's own table
   (i915_screen.c i915_screen_create) and in Linux v6.1.100's gen3 ID lists
   (include/drm/i915_pciids.h INTEL_I915G/I915GM/I945G/I945GM_IDS).
3. Build (sdk/gallium/build.py, the output folder test_gallium_core.py
   uses): libi915, libi915drm and libdrm_intel from the manifest/recipe; the
   winsys' and libdrm_intel's direct ioctl(2) and buffer-object mappings are
   bound to the personality by the forced includes (cg_drm_ioctl,
   cg_drm_mmap/cg_drm_munmap referenced; no ioctl/mmap/munmap of their own);
   every libdrm core function they need is the personality's; the module
   links the i915 driver, winsys and libdrm_intel and exports exactly the
   cm_* boundary plus sdk/mesa/device.h's cm_device_* functions.
4. tests/host/gallium_i915_test.c with the recording kernel stub
   tests/host/gallium_i915_stub.c behind the seam of
   tests/host/gallium_i915_kernel.h, linked with the recipe's own objects of
   libdrm 2.4.110 intel_decode.c and intel_chipset.c (drm_intel_decode reads
   every batch): the family through cm_create on the four chips, refusals,
   the scene, both present paths, no leak.
   fx-chromeh6 part 7 (review r2 finding 2): the sprite scene, a point
   sprite drawn through the draw module's wide point stage, whose generated
   texture coordinates need the fragment shader scan core patch 0009 gives
   every driver; --control-0009 relinks the module with draw_fs.c on the
   vendored empty scan and requires that scene to fail.
Both tiers: ASan/UBSan by default, --no-sanitize for the plain build.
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


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
core_test = load('test_gallium_core', ROOT / 'tests/host/test_gallium_core.py')
derive = load('gallium_derive', ROOT / 'sdk/gallium/derive_manifest.py')

LIBDRM = gallium.LIBDRM_INTEL_TREE
LINUX = ROOT / 'third_party/linux-i915-6.1.100'
# libdrm 2.4.110 entry points the personality implements (libdrm.c).
PERSONALITY = {'drmIoctl', 'drmCommandNone', 'drmCommandRead', 'drmCommandWrite', 'drmCommandWriteRead',
               'drmGetVersion', 'drmFreeVersion', 'drmGetCap', 'drmSetClientCap', 'drmPrimeHandleToFD',
               'drmPrimeFDToHandle', 'drmCloseBufferHandle', 'drmOpen', 'drmClose', 'drmMsg'}
SYSCALLS = {'ioctl', 'mmap', 'mmap64', 'munmap'}
# fx-i915 round 5 (admission follows upstream): every gen3 chip of the baseline
# period both Mesa 21.3.9's i915 screen and Linux v6.1.100 list; E7221 is Linux-only.
ADMITTED = {0x2582: '915G', 0x2592: '915GM', 0x2772: '945G', 0x27A2: '945GM', 0x27AE: '945GME'}


def check_vendored():
    core_test.check_vendored()
    m = gallium.manifest()
    lane = derive.LANE_LIBRARIES['i915']
    assert lane == ['libi915', 'libi915drm'], lane
    # Round 9: the core plus every lane, a library two lanes share
    # (libgalliumvl_stub: r300 and nouveau) once (derive_manifest.ALL_LIBRARIES).
    assert m['libraries'] == derive.ALL_LIBRARIES, m['libraries']
    for lib in lane + ['libdrm_intel']:
        assert lib in gallium.LINK_ORDER, lib
    up = json.loads((gallium.MESA / 'UPSTREAM.json').read_text())['files']
    notice = (gallium.MESA / 'NOTICE.txt').read_text()
    units = [src.split(':', 1)[1] for lib in lane for g in m['units'][lib] for src in g['sources']]
    for rel in units:
        assert rel in up, rel
    i915 = [f for f in up if f.startswith(('src/gallium/drivers/i915/', 'src/gallium/winsys/i915/'))]
    for f in i915 + ['include/drm-uapi/i915_drm.h']:
        assert f in up and f in notice, f'{f} missing from UPSTREAM.json or NOTICE.txt'
    sums = {}
    for line in (LIBDRM / 'SHA256SUMS').read_text().splitlines():
        digest, name = line.split(None, 1)
        assert hashlib.sha256((LIBDRM / name).read_bytes()).hexdigest() == digest, name
        sums[name] = digest
    meta = json.loads((LIBDRM / 'UPSTREAM.json').read_text())
    # Round 9: one libdrm 2.4.110 tree (fx-nv30 round 8), whose UPSTREAM.json
    # lists the paths and SHA256SUMS the hashes.
    assert LIBDRM == gallium.LIBDRM, LIBDRM
    assert meta['libdrm'] == '2.4.110' and meta['paths'] == sorted(sums), 'UPSTREAM.json and SHA256SUMS differ'
    assert meta['archive_sha256'] == 'eecee4c4b47ed6d6ce1a9be3d6d92102548ea35e442282216d47d05293cf9737'
    assert 'intel' in meta and 'radeon' in meta and 'nouveau' in meta, sorted(meta)
    intel_files = sorted(n for n in sums if n.startswith('intel/') or n == 'include/drm/i915_drm.h')
    assert len(intel_files) == 17, intel_files
    for rel in gallium.LIBDRM_INTEL['sources']:
        assert rel in sums, rel
    for name in ('NOTICE.txt', 'PATCHES.md'):
        assert (LIBDRM / name).is_file(), name
        assert 'intel subset (fx-i915)' in (LIBDRM / name).read_text(), name
    assert 'No upstream file is modified' in (LIBDRM / 'PATCHES.md').read_text()
    assert not (gallium.ROOT / 'third_party/libdrm-2.4.110-intel').exists()
    print(f'PASS vendored i915: {len(units)} units of libi915/libi915drm, {len(i915)} i915 files with hashes and '
          f'notices in third_party/mesa-21.3.9; {len(sums)} libdrm 2.4.110 files ({len(intel_files)} intel) match SHA256SUMS and '
          f'UPSTREAM.json ({len(gallium.LIBDRM_INTEL["sources"])} units compiled)')


def check_ids():
    glue = (ROOT / 'sdk/gallium/i915.c').read_text()
    body = re.search(r'static bool admitted\(uint32_t id\) \{(.*?)\n\}', glue, re.S)[1]
    reg = (gallium.MESA / 'src/gallium/drivers/i915/i915_reg.h').read_text()
    chip = {m[1]: int(m[2], 16) for m in re.finditer(r'#define (PCI_CHIP_\w+)\s+0x([0-9A-Fa-f]+)', reg)}
    admitted = {chip[name] for name in re.findall(r'(PCI_CHIP_\w+)', body)}
    assert admitted == set(ADMITTED), sorted(hex(i) for i in admitted)
    screen = (gallium.MESA / 'src/gallium/drivers/i915/i915_screen.c').read_text()
    table = re.search(r'switch \(iws->pci_id\) \{(.*?)default:', screen, re.S)[1]
    mesa = {chip[name] for name in re.findall(r'case (PCI_CHIP_\w+):', table)}
    ids = (LINUX / 'include/drm/i915_pciids.h').read_text()
    linux = set()
    for macro in ('INTEL_I915G_IDS', 'INTEL_I915GM_IDS', 'INTEL_I945G_IDS', 'INTEL_I945GM_IDS'):
        block = re.search(r'#define ' + macro + r'\(info\)(.*?)\n\n', ids, re.S)[1]
        linux |= {int(x, 16) for x in re.findall(r'INTEL_VGA_DEVICE\(0x([0-9a-fA-F]{4})', block)}
    assert admitted <= mesa and admitted <= linux, (sorted(map(hex, mesa)), sorted(map(hex, linux)))
    assert admitted == mesa & linux, sorted(hex(i) for i in (mesa & linux) ^ admitted)   # round 5: all of them
    print(f'PASS ids: i915.c admits {", ".join(f"{i:04x} {n}" for i, n in sorted(ADMITTED.items()))}, each in Mesa '
          f"21.3.9's i915_screen_create table and Linux v6.1.100's gen3 ID lists; not admitted: Mesa-only "
          f'{sorted(hex(i) for i in mesa - linux)}, Linux-only {sorted(hex(i) for i in linux - mesa)}, both '
          f'{sorted(hex(i) for i in (mesa & linux) - admitted)} (decision 3)')


def symbols(path, *args):
    out = subprocess.run(['nm', *args, str(path)], check=True, capture_output=True, text=True).stdout
    return {line.split()[-1] for line in out.splitlines() if line.strip() and not line.endswith(':')}


def check_objects(out):
    lib = out / 'lib'
    seen = {}
    for name in ('libi915drm', 'libdrm_intel', 'libi915'):
        undefined = symbols(lib / f'{name}.a', '-u')
        left = undefined & SYSCALLS
        assert not left, f'{name} still calls the C library for {sorted(left)} on its DRM descriptor'
        drm = {s for s in undefined if s.startswith('drm') and not s.startswith('drm_intel')}
        assert drm <= PERSONALITY, f'{name}: libdrm functions without a personality: {sorted(drm - PERSONALITY)}'
        seen[name] = ({s for s in undefined if s.startswith('cg_drm_')}, drm)
    assert seen['libi915drm'][0] == {'cg_drm_ioctl'}, seen['libi915drm'][0]
    assert seen['libdrm_intel'][0] == {'cg_drm_ioctl', 'cg_drm_mmap', 'cg_drm_munmap'}, seen['libdrm_intel'][0]
    assert not seen['libi915'][0] and not seen['libi915'][1], seen['libi915']
    glue = {line.split()[-1] for line in subprocess.run(
        ['nm', '--defined-only', str(lib / 'libciuki-gallium-glue.a')], check=True, capture_output=True,
        text=True).stdout.splitlines() if line.strip() and not line.endswith(':') and line.split()[-2] in 'TDRB'}
    needed = PERSONALITY | {'cg_drm_ioctl', 'cg_drm_mmap', 'cg_drm_munmap', 'cg_i915_family'}
    assert needed <= glue, sorted(needed - glue)
    module = out / 'libciuki-gallium.so'
    exported = symbols(module, '-D', '--defined-only', '--format=just-symbols')
    boundary = core_test.BOUNDARY | core_test.DEVICE
    assert exported == boundary, f'exports differ: {sorted(exported ^ boundary)}'
    local = symbols(module, '--format=just-symbols')
    linked = {'i915_screen_create', 'i915_drm_winsys_create', 'drm_intel_bufmgr_gem_init',
              'drm_intel_bufmgr_gem_set_vma_cache_size', 'cg_i915_family', 'cg_drm_ioctl', 'svga_screen_create',
              'r300_screen_create'}
    assert linked <= local, f'not linked: {sorted(linked - local)}'
    print(f'PASS objects: libi915drm and libdrm_intel make no ioctl/mmap/munmap of their own (bound to '
          f'cg_drm_ioctl, cg_drm_mmap, cg_drm_munmap by drm_platform_ioctl.h/drm_platform.h); the libdrm core '
          f'functions they need ({", ".join(sorted(seen["libi915drm"][1] | seen["libdrm_intel"][1]))}) are all '
          f"the personality's; libi915 calls no system or libdrm function; the module links i915 + i915/drm + "
          f'libdrm_intel beside r300 and svga and exports exactly the {len(core_test.BOUNDARY)} cm_* and '
          f'{len(core_test.DEVICE)} cm_device_* functions')


def scene_flags(sanitize):
    flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE', '-D_FILE_OFFSET_BITS=64',
             '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'), '-isystem', str(gallium.MESA / 'include'),
             # The UAPI of the kernel tree as scripts/headers_install.sh installs it
             # (__user removed): i915_drm.h includes "drm.h" from its own directory.
             # i915_drm.h:2399 closes struct i915_context_engines_parallel_submit with the
             # kernel-only __packed (include/linux/compiler_attributes.h:
             # __attribute__((__packed__))); without it every unit would define
             # a variable named __packed.
             '-D__user=', '-D__packed=__attribute__((__packed__))', '-isystem', str(LINUX / 'include/uapi/drm'), '-isystem', str(LINUX / 'include/uapi')]
    if sanitize:
        flags += gallium.SANITIZE
    return flags


def compile_test(out, sanitize, folder):
    """gallium_i915_test linked with the module in folder (out itself, or a
    control's copy) and the recipe's intel_decode/intel_chipset objects."""
    decode = [out / 'obj/libdrm_intel' / f'intel_{n}.c.o' for n in ('intel_decode', 'intel_chipset')]
    for o in decode:
        assert o.is_file(), o
    binary = folder / 'gallium_i915_test'
    subprocess.run(['clang', *scene_flags(sanitize), str(ROOT / 'tests/host/gallium_i915_test.c'),
                    str(ROOT / 'tests/host/gallium_i915_stub.c'), *map(str, decode), str(folder / 'libciuki-gallium.so'),
                    '-pthread', '-Wl,-rpath,' + str(folder), '-o', str(binary)], check=True, timeout=900)
    return binary


def scene_env(out, sanitize):
    env = dict(os.environ)
    env.pop('GALLIUM_DRIVER', None)
    for key in ('I915_NO_HW', 'I915_NO_TILING', 'I915_DUMP_CMD', 'I915_LOSE_CONTEXT', 'GALLIUM_I915_DUMP',
                'GALLIUM_I915_RAW', 'INTEL_DEBUG'):
        env.pop(key, None)
    if sanitize:
        env['ASAN_OPTIONS'] = env.get('ASAN_OPTIONS', 'detect_leaks=1')
        # Upstream leaks of Mesa 21.3.9's i915 driver, suppressed by name only
        # (the precedent of test_gallium_r300.py; listed in
        # third_party/mesa-21.3.9/PATCHES.md "fx-i915 lane" and reported as a
        # decision in build/codex/i915-gen3-client.md). None is in Mesa 24.1.7's
        # copy of these functions either:
        #  - i915_create_fs_state (i915_state.c:546) creates the draw module's
        #    copy of every fragment shader (draw_create_fragment_shader) and
        #    i915_delete_fs_state (591-603) never deletes it: 3336 bytes per
        #    fragment shader;
        #  - i915_create_vs_state (i915_state.c:622) converts NIR with
        #    nir_to_tgsi and hands the tokens to draw_create_vertex_shader,
        #    which keeps its own copy (draw_vs_exec.c:235): the converted
        #    tokens are never freed;
        #  - i915_create_context creates the two transfer slab pools
        #    (i915_context.c:206-207) and i915_destroy (137-166) never
        #    destroys them: one slab page each per context that mapped a
        #    buffer or texture (i915_resource_buffer.c:75,
        #    i915_resource_texture.c:792).
        # The fourth upstream leak (the vertex buffers a destroyed context keeps)
        # is avoided by sdk/gallium/i915.c context_destroy, so it is not here.
        supp = out / 'lsan-i915.supp'
        supp.write_text('leak:i915_create_fs_state\nleak:i915_create_vs_state\n'
                        'leak:i915_buffer_transfer_map\nleak:i915_texture_transfer_map\n')
        env['LSAN_OPTIONS'] = 'suppressions=' + str(supp) + ':print_suppressions=1'
    return env


def family_test(out, sanitize):
    subprocess.run([str(compile_test(out, sanitize, out))], check=True, env=scene_env(out, sanitize))


def control_0009(out, sanitize):
    """fx-chromeh6 part 7 (review r2 finding 2): core patch 0009 gives every
    driver the draw module's fragment shader scan. Control: draw_fs.c
    compiled again from its recorded command without the forced patched
    nir_to_tgsi_info.h (build.py HEADER_PATCHES), so the vendored header's
    empty inline (upstream's non-LLVM build) is back; the object goes into a
    copy of libgallium, the module is linked into <out>/control-0009
    (build.link_module on the same archives) and gallium_i915_test relinked
    against it; its sprite scene must then fail at the vertex without a
    generated sprite coordinate. Output bounded: the run's last 64 KiB in
    control-0009/run.log."""
    import shutil
    folder = out / 'control-0009'
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    header = 'src:src/gallium/auxiliary/nir/nir_to_tgsi_info.h'
    forced = str(gallium.patched(header))
    cmd = json.loads((out / 'obj/libgallium/src_gallium_auxiliary_draw_draw_fs.c.cmd').read_text())
    pairs = [i for i, (a, b) in enumerate(zip(cmd, cmd[1:])) if a == '-include' and b == forced]
    assert len(pairs) == 1, f'control-0009: draw_fs.c command forces the patched header {len(pairs)} times'
    del cmd[pairs[0]:pairs[0] + 2]
    obj = folder / Path(cmd[cmd.index('-o') + 1]).name
    cmd[cmd.index('-o') + 1] = str(obj)
    cmd[cmd.index('-MF') + 1] = str(obj.with_suffix('.d'))
    subprocess.run(cmd, check=True, timeout=900)
    undefined = subprocess.run(['nm', '-u', str(obj)], check=True, capture_output=True, text=True).stdout
    assert 'nir_tgsi_scan_shader' not in undefined, 'control-0009: draw_fs.c still calls the scan'
    libraries = []
    for archive in gallium.archives(out):
        if archive.stem == 'libgallium':
            copy = folder / archive.name
            shutil.copyfile(archive, copy)
            subprocess.run(['ar', 'r', str(copy), str(obj)], check=True, timeout=300)
            archive = copy
        libraries.append(archive)
    gallium.link_module(folder, sanitize=sanitize, libraries=libraries)
    binary = compile_test(out, sanitize, folder)
    env = scene_env(out, sanitize)
    env['ASAN_OPTIONS'] = 'detect_leaks=0'
    log = folder / 'run.log'
    with open(log, 'wb') as f:
        code = subprocess.run([str(binary), 'sprite'], stdout=f, stderr=f, env=env, timeout=600).returncode
    tail = log.read_bytes()[-65536:].decode(errors='replace')
    failed = next((line for line in tail.splitlines() if 'no generated sprite coordinate' in line), '')
    if code == 0 or not failed or 'PASS gallium_i915_test sprite' in tail:
        raise SystemExit(f'control-0009: exit {code}, the sprite scene did not fail without the scan\n{tail[-4000:]}')
    print(f'PASS control-0009: with draw_fs.c on the vendored empty scan, the i915 sprite scene fails '
          f'({failed.strip()[:160]})', flush=True)
    shutil.rmtree(folder)


def main():
    sanitize = '--no-sanitize' not in sys.argv
    check_vendored()
    check_ids()
    out = ROOT / 'build/host' / ('gallium-core-sanitize' if sanitize else 'gallium-core')
    gallium.build(out, sanitize=sanitize, jobs=int(os.environ.get('GALLIUM_JOBS', '4')))
    check_objects(out)
    family_test(out, sanitize)
    if '--control-0009' in sys.argv:
        control_0009(out, sanitize)
    print('PASS test_gallium_i915' + (' (ASan/UBSan)' if sanitize else ''))


if __name__ == '__main__':
    main()
