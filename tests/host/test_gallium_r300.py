#!/usr/bin/env python3
"""fx-r300 round 2 host tier: Mesa 21.3.9 Gallium r300 + radeon DRM winsys in
the CiukiOS Gallium module, built from the shared third_party/mesa-21.3.9.

1. Vendored inputs: the whole shared Mesa tree and Mako (test_gallium_core's
   check), the lane's libraries and Mesa's r300 compiler tests among them,
   and the pinned libdrm 2.4.110 files (SHA256SUMS).
2. Identity tables: Mesa's include/pci_ids/r300_pci_ids.h restricted to the
   families sdk/gallium/r300.c admits names exactly the IDs of Linux v6.1.100
   include/drm/drm_pciids.h whose family is in the frozen list of
   docs/design/f7-family-radeon-r300.md (CHIP_R300/R350/RV350/RV380/R420/
   R423/RV410, no IGP flag): user space and kernel admit the same boards.
3. Build (sdk/gallium/build.py, ASan/UBSan unless --no-sanitize) and the
   module's exports: exactly the 11 cm_* functions.
4. tests/host/gallium_r300_test.c through cm_* against a scripted radeon KMS
   device (families, refusals, no leaks; round 3: buffer object mappings
   through the personality, the first triangle; round 4: present = blit
   into a linear GTT object + one CG_DRM_IOCTL_PRESENT, refusals; round 7:
   the GPU present, one blit stream into the owner's scanout object imported
   by its GEM flink name, with the CPU path as the fallback) plus
   gallium_r300_seam.c (the module's device seam for CG_FAMILY_R300); the
   recorded glClear and triangle command streams must equal the fixtures the
   kernel half replays.
4b. Round 3: gallium_r300_wire.c, -m32 with sdk/gallium/drm_wire.c: the
   registry's CG_FAMILY_R300 buffer-object driver and its CONTROL_REF wire
   with 32-bit argument addresses.
5. Mesa's own r300 compiler unit tests (meson `r300_compiler_test`,
   src/gallium/drivers/r300/meson.build), built from the vendored sources
   against the lane's libr300.
"""
from pathlib import Path
import hashlib
import importlib.util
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

LINUX_FROZEN = {'CHIP_R300', 'CHIP_R350', 'CHIP_RV350', 'CHIP_RV380', 'CHIP_R420', 'CHIP_R423', 'CHIP_RV410'}


def check_vendored():
    core_test.check_vendored()
    m = gallium.manifest()
    lane = derive.LANE_LIBRARIES['r300']
    # fx-nv30 round 8: a library two lanes share (libgalliumvl_stub: r300 and
    # nouveau) is listed once, as derive_manifest.ALL_LIBRARIES writes it.
    assert m['libraries'] == derive.ALL_LIBRARIES
    assert m['libraries'][len(derive.CORE_LIBRARIES):][:len(lane)] == lane, m['libraries']
    assert [lib for lib in gallium.LANE_LINK if lib != 'libdrm_radeon'] == lane
    files = __import__('json').loads((gallium.MESA / 'UPSTREAM.json').read_text())['files']
    units = [src.split(':', 1)[1] for lib in lane for g in m['units'][lib] for src in g['sources']]
    for rel in units + derive.LANE_TEST_FILES['r300']:
        assert rel in files, rel
    n = 0
    for line in (gallium.LIBDRM / 'SHA256SUMS').read_text().splitlines():
        digest, name = line.split(None, 1)
        assert hashlib.sha256((gallium.LIBDRM / name).read_bytes()).hexdigest() == digest, name
        n += 1
    assert not (ROOT / 'third_party/mesa-21.3.9-r300').exists(), 'second Mesa copy still present'
    print(f'PASS lane vendored: {len(units)} r300/winsys/vl-stub units and {len(derive.LANE_TEST_FILES["r300"])} '
          f'compiler-test files in the shared tree; {n} libdrm 2.4.110 files match SHA256SUMS')


def check_ids():
    mesa = {}
    for m in re.finditer(r'CHIPSET\(0x([0-9A-Fa-f]{4}),\s*\w+,\s*(\w+)\)',
                         (gallium.MESA / 'include/pci_ids/r300_pci_ids.h').read_text()):
        mesa[int(m[1], 16)] = m[2]
    glue = (ROOT / 'sdk/gallium/r300.c').read_text()
    block = re.search(r'admitted_families\[\] = \{(.*?)\};', glue, re.S)[1]
    admitted = set(re.findall(r'"(\w+)"', block))
    linux = {}
    text = (ROOT / 'third_party/linux-radeon-6.1.100/include/drm/drm_pciids.h').read_text()
    for m in re.finditer(r'\{0x1002, 0x([0-9a-fA-F]{4}), PCI_ANY_ID, PCI_ANY_ID, 0, 0, ([^}]*)\}', text):
        flags = m[2]
        family = flags.split('|')[0].strip()
        if family in LINUX_FROZEN and 'RADEON_IS_IGP' not in flags:
            linux[int(m[1], 16)] = family
    user = {i for i, fam in mesa.items() if fam in admitted}
    assert len(linux) == 93, len(linux)
    assert user == set(linux), (f'Mesa-only {sorted(hex(i) for i in user - set(linux))} '
                                f'Linux-only {sorted(hex(i) for i in set(linux) - user)}')
    pairs = sorted({(linux[i], mesa[i]) for i in user})
    print(f'PASS ids: the {len(user)} IDs r300.c admits (Mesa families {sorted(admitted)}) are exactly the '
          f'{len(linux)} frozen Linux v6.1.100 IDs; family pairs {pairs}')


def compiler_tests(out, sanitize):
    """meson's r300_compiler_test: the six test sources with libr300's flags,
    TEST_PATH, the compiler directory, linked with libr300 and the core."""
    m = gallium.manifest()
    gen = out / 'gen'
    g = m['units']['libr300'][0]
    flags = [f for f in g['flags'] if f != '-fvisibility=hidden']
    if sanitize:
        flags = ['-O1' if f in ('-O2', '-O3') else f for f in flags] + gallium.SANITIZE + gallium.UPSTREAM_SANITIZE
    tests = gallium.MESA / 'src/gallium/drivers/r300/compiler/tests'
    includes = [a for ref in g['includes'] for d in gallium._includes(ref, gen, 'libr300') for a in ('-I', d)]
    includes += ['-I', str(gallium.MESA / 'src/gallium/drivers/r300/compiler')]
    objs = []
    for name in ('r300_compiler_tests.c', 'radeon_compiler_optimize_tests.c', 'radeon_compiler_regalloc_tests.c',
                 'radeon_compiler_util_tests.c', 'rc_test_helpers.c', 'unit_test.c'):
        obj = out / 'r300-compiler-tests' / (name + '.o')
        obj.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', *flags, '-g', *m['host_profile']['defines'], *gallium.HOST_C_EXTRA,
                        f'-DTEST_PATH="{tests}"', *includes, '-c', str(tests / name), '-o', str(obj)], check=True)
        objs.append(str(obj))
    binary = out / 'r300_compiler_test'
    libdir = out / 'lib'
    link = ['clang++', '-o', str(binary), *objs, '-Wl,--start-group',
            *[str(libdir / (lib + '.a')) for lib in ['libr300'] + gallium.LINK_ORDER], '-Wl,--end-group',
            '-lm', '-pthread', '-ldl']
    if sanitize:
        link += ['-fsanitize=address,undefined']
    subprocess.run(link, check=True)
    env = dict(os.environ)
    # Leak checking off for upstream's test program only: its helpers never
    # release the compiler state they set up per case (rc_test_helpers.c
    # init_compiler -> rc_init_regalloc_state, ~4 MB over the run); the
    # module's own leak check is gallium_r300_test above. ASan and UBSan
    # errors stay fatal.
    env['ASAN_OPTIONS'] = 'detect_leaks=0'
    result = subprocess.run([str(binary)], env=env, capture_output=True, text=True)
    if result.returncode:
        sys.stdout.write(result.stdout[-3000:])
        sys.stderr.write(result.stderr[-3000:])
    assert result.returncode == 0, f'r300_compiler_test exit {result.returncode}'
    cases = re.findall(r'^Test (.*) \((\d+)/(\d+)\) pass$', result.stdout, re.M)
    assert len(cases) == 3 and all(a == b for _, a, b in cases), cases
    subtests = sum(int(b) for _, _, b in cases)
    print(f'PASS r300 compiler unit tests (Mesa 21.3.9 r300_compiler_test): {len(cases)} tests, '
          f'{subtests}/{subtests} subtests')


def wire_test(out, sanitize):
    """4b: gallium_r300_wire.c -m32 with drm_wire.c (no Mesa code)."""
    header = (gallium.LIBDRM / 'include/drm/radeon_drm.h').read_text()
    info = int(re.search(r'#define DRM_RADEON_INFO\s+0x([0-9a-fA-F]+)', header)[1], 16)
    test = (ROOT / 'tests/host/gallium_r300_wire.c').read_text()
    assert f"('d' << 8) | 0x{0x40 + info:02x}u" in test, 'RADEON_INFO_REQUEST differs from radeon_drm.h'
    flags = ['-m32', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE',
             '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'src/kernel/include')]
    if sanitize:
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    binary = out / 'gallium_r300_wire'
    subprocess.run(['clang', *flags, str(ROOT / 'tests/host/gallium_r300_wire.c'), str(ROOT / 'sdk/gallium/drm_wire.c'),
                    '-o', str(binary)], check=True)
    if os.environ.get('CIUKI_SKIP_H1') == '1' or os.environ.get('CIUKI_SKIP_I386') == '1':
        print('SKIP H1 R300 wire execution: CIUKI_SKIP_H1=1 or CIUKI_SKIP_I386=1', flush=True)
    else:
        subprocess.run([str(binary)], check=True)


def main():
    sanitize = '--no-sanitize' not in sys.argv
    check_vendored()
    check_ids()
    out = ROOT / 'build/host' / ('gallium-r300-sanitize' if sanitize else 'gallium-r300')
    module = gallium.build(out, sanitize=sanitize, jobs=int(os.environ.get('GALLIUM_JOBS', '4')))
    retained = out / 'gallium_mapping_retire_test'
    retained_flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE',
                      '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'),
                      '-I', str(gallium.LIBDRM), '-I', str(gallium.LIBDRM / 'include/drm')]
    if sanitize:
        retained_flags += gallium.SANITIZE
    subprocess.run(['clang', *retained_flags, str(ROOT / 'tests/host/gallium_mapping_retire_test.c'),
                    str(ROOT / 'sdk/gallium/libdrm.c'), '-o', str(retained)], check=True)
    subprocess.run([str(retained)], check=True)
    exported = set(subprocess.run(['nm', '-D', '--defined-only', '--format=just-symbols', str(module)],
                                  check=True, capture_output=True, text=True).stdout.split())
    boundary = core_test.BOUNDARY | core_test.DEVICE  # fx-gpuplat round 2: the device adapter is in the module
    assert exported == boundary, f'exports differ: {sorted(exported ^ boundary)}'
    linked = subprocess.run(['nm', '--defined-only', '--format=just-symbols', str(module)],
                            check=True, capture_output=True, text=True).stdout.split()
    for symbol in ('r300_screen_create', 'radeon_drm_winsys_create', 'radeon_surface_manager_new', 'drmIoctl'):
        assert symbol in linked, symbol
    print(f'PASS module: {module.name} links r300 + radeon winsys + libdrm_radeon and exports exactly the '
          f'{len(core_test.BOUNDARY)} cm_* functions and the {len(core_test.DEVICE)} cm_device_* functions')
    binary = out / 'gallium_r300_test'
    flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE',
             '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'src/kernel/include'),
             '-isystem', str(gallium.MESA / 'include'), '-isystem', str(gallium.LIBDRM / 'include/drm')]
    if sanitize:
        flags += gallium.SANITIZE
    subprocess.run(['clang', *flags, str(ROOT / 'tests/host/gallium_r300_test.c'),
                    str(ROOT / 'tests/host/gallium_r300_seam.c'), str(module), '-pthread',
                    '-Wl,-rpath,' + str(out), '-o', str(binary)], check=True)
    env = dict(os.environ)
    env.pop('GALLIUM_DRIVER', None)
    env['ASAN_OPTIONS'] = env.get('ASAN_OPTIONS', 'detect_leaks=1')
    # One upstream leak, suppressed by name only: Mesa 21.3.9 r300 allocates
    # r300->stencilref_fallback for every pre-R500 context
    # (r300_render_stencilref.c:130, called from r300_context.c:422) and no
    # path frees it (r300_destroy_context has no FREE for it): 24 bytes per
    # GL context. Reported in build/codex/r300-gallium-notes.md (decision).
    supp = out / 'lsan.supp'
    supp.write_text('leak:r300_plug_in_stencil_ref_fallback\n')
    env['LSAN_OPTIONS'] = 'suppressions=' + str(supp) + ':print_suppressions=1'
    subprocess.run([str(binary)], check=True, env=env)
    # The glClear command stream the kernel half replays through the real
    # radeon_cs_ioctl/r300_cs_parse (tests/host/radeon_kms_cp_test.c
    # test_replay) is the fixture tests/host/radeon_kms_r300_glclear.cs: the
    # stream this build records now must equal it byte for byte.
    # Round 3: the first triangle's streams, inline vertices
    # (radeon_kms_r300_triangle.cs) and from the vertex buffer object with its
    # CPU-written contents (radeon_kms_r300_triangle_vbuf.cs), likewise.
    fixtures = {'R300_CS_DUMP': ROOT / 'tests/host/radeon_kms_r300_glclear.cs',
                'R300_TRIANGLE_DUMP': ROOT / 'tests/host/radeon_kms_r300_triangle.cs',
                'R300_TRIANGLE_VBUF_DUMP': ROOT / 'tests/host/radeon_kms_r300_triangle_vbuf.cs',
                # Round 4: the triangle swapped (cm_swap -> the family's present): the
                # same scene, the blit stream into the linear GTT target and the
                # CG_DRM_IOCTL_PRESENT record (radeon_kms_r300_present.cs).
                'R300_PRESENT_DUMP': ROOT / 'tests/host/radeon_kms_r300_present.cs',
                # Round 6 (directive item 3): the triangle on an R4xx board (R420
                # 0x4A49), the fragment shader through the R400 path
                # (R400_US_CODE_BANK/EXT), replayed by the kernel half on R420.
                'R300_TRIANGLE_R420_DUMP': ROOT / 'tests/host/radeon_kms_r420_triangle.cs',
                # Round 7 (D18 replaced: PRESENT by the GPU blit as Mesa r300 does
                # it): the triangle swapped on a display naming the owner's scanout
                # object (GEM flink name 7, pitch 256): its GEM_OPEN ("open" record)
                # and the blit stream writing it, no PRESENT record; replayed by the
                # kernel half into its scanout object.
                'R300_PRESENT_GPU_DUMP': ROOT / 'tests/host/radeon_kms_r300_present_gpu.cs'}
    recorded = {var: out / path.name for var, path in fixtures.items()}
    subprocess.run([str(binary)], check=True, env={**env, **{v: str(p) for v, p in recorded.items()}},
                   stdout=subprocess.DEVNULL)
    for var, fixture in fixtures.items():
        assert recorded[var].read_bytes() == fixture.read_bytes(), f'{recorded[var]} differs from {fixture}'
        print(f'PASS replay fixture: the recorded {var} command stream equals {fixture.relative_to(ROOT)}')
    wire_test(out, sanitize)
    if '--no-compiler-tests' not in sys.argv:
        compiler_tests(out, sanitize)
    print('PASS test_gallium_r300' + (' (ASan/UBSan)' if sanitize else ''))


if __name__ == '__main__':
    main()
