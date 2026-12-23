#!/usr/bin/env python3
"""fx-i915: the Linux v6.1.100 i915 port (src/kernel/drivers/video/intel2d/i915)
built for the host from the unmodified upstream units and the CiukiOS glue,
run on the gen2/gen3 command-streamer model of tests/host/i915_port_test.c.
Round 4: the module is a whole module of the shared Linux DRM layer
(src/kernel/drivers/video/linuxdrm, fx-gpuplat): the host build compiles the
layer (its recipe) and the module (the i915 recipe: upstream units with the
family overlay forced first, glue), links them the kernel's way
(scripts/linuxdrm_combine.py combine_library, then combine_module), and the
harness is the layer's platform with its clients as layer files; each
scenario runs in its own process.
Also verifies the vendored upstream bytes against their recorded hashes and
the pinned archive, that the units the layer now compiles (lib/rbtree.c,
drivers/gpu/drm/drm_mm.c) are byte-identical in both imports, and that the
i686 module object (scripts/build_kernel.py flags), linked against the layer
object, exports only i915_port_*, defines no name of the layer and needs
only the layer's names and the kernel's string routines.
Default ASan/UBSan with leak detection; --ubsan for the UBSan-only tier.
--mesa adds the end to end: Mesa 7.11.2 i915 (i830) and libdrm 2.4.33 through
the layer's CiukiOS adapter into the module, plus the original libdrm-intel
CPU file-VMA caller. --native-bufmgr runs that caller without Mesa.
--no-kernel skips the i686
compile (a quicker host iteration)."""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = Path(__file__).resolve().parents[2]
ENV = dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'), UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
PORT = ROOT / 'src/kernel/drivers/video/intel2d/i915'
LINUX = ROOT / 'third_party/linux-i915-6.1.100'
ARCHIVE_SHA256 = 'b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9'
LAYER = ROOT / 'src/kernel/drivers/video/linuxdrm'
JOBS = int(os.environ.get('I915_JOBS', '8'))   # parallel compiles (the runner itself is one host test at a time)
SCENARIOS = ('submit-830', 'submit-845', 'submit-855', 'submit-865', 'faults', 'verifier', 'verifier-state', 'gen3',
             'gen3-945', 'gen3-noflush', 'gen3-upstream-ids', 'gen3-classic', 'handover', 'handover-gen3',
             # Round 8: the GTT mmap path with fence registers.
             'gtt-mmap', 'gtt-mmap-945', 'gtt-mmap-gen2', 'gtt-mmap-unknown',
             # Round 8: USERPTR as the Linux module supports it on these chips.
             # Round 9: the present by the blitter (port plan P4).
             'userptr', 'present-blt',
             # Round 11 (port plan P4a): the display lent with the device.
             'display-gen2', 'display-gen3',
             # Round 11: hotplug across the console and the DOS hand-over;
             # partial probe and the containment of a failed return.
             'display-hotplug', 'display-biosfb', 'display-fail', 'display-rollback-fail', 'lost')
SCENARIOS += ('display-reset-gen2', 'display-reset-gen3')
SCENARIOS += ('display-overlay-gen2', 'display-overlay-gen3')
SCENARIOS += ('display-irq', 'display-irq-fallback')
SCENARIOS += ('display-reset-failure',)
SCENARIOS += ('display-cursor-gen2', 'display-cursor-gen3')
SCENARIOS += ('display-reset-failure-irq', 'display-reset-failure-945')
SCENARIOS += ('shmem-failure',)
SCENARIOS += ('native-mmap',)
SCENARIOS += ('display-dmi',)
SCENARIOS += ('display-opregion',)   # fx-intelops final round: the ACPI OpRegion
SCENARIOS += ('display-opregion-video',)   # fx-intelops round 2: video_detect.c on the kernel's ACPI nodes
SCENARIOS += ('ioctl-table',)   # fx-intelops round 2: REG_READ, PERF and QUERY handlers


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def check_hashes():
    up = json.loads((LINUX / 'UPSTREAM.json').read_text())
    assert up['archive_sha256'] == ARCHIVE_SHA256, up['archive_sha256']
    assert up['changes'] == {}, up['changes']
    count = 0
    recorded = {}
    for line in filter(None, (LINUX / 'SHA256SUMS').read_text().split('\n')):
        digest, name = line.split()
        assert hashlib.sha256((LINUX / name).read_bytes()).hexdigest() == digest, name
        assert up['files'][name] == digest, name
        recorded[name] = digest
        count += 1
    assert set(recorded) == set(up['files']), sorted(set(up['files']) ^ set(recorded))
    vendored = {str(p.relative_to(LINUX)) for p in LINUX.rglob('*') if p.is_file()}
    assert vendored - set(recorded) == {'SHA256SUMS', 'UPSTREAM.json', 'NOTICE.txt', 'PATCHES.md', 'README.md'}, \
        sorted(vendored - set(recorded))
    recipe = load('i915_port', PORT / 'build.py')
    assert up['patches'] == {rel: list(names) for rel, names in recipe.PATCHES.items()}
    for rel in recipe.upstream_rel():
        assert rel in recorded, rel
    # Round 4: the one upstream change, applied exactly to a copy.
    for rel, names in recipe.PATCHES.items():
        copy = recipe.patched(rel)
        assert copy.is_file() and copy.read_bytes() != (LINUX / rel).read_bytes(), rel
        assert all((PORT / 'patches' / n).is_file() for n in names), names
        assert all(n in (LINUX / 'PATCHES.md').read_text() for n in names), names
    print(f'linux-i915-6.1.100: {count} vendored files match their recorded hashes and archive '
          f'{ARCHIVE_SHA256[:12]} (no upstream change) PASS', flush=True)
    # Round 4: the library units the layer compiles once are the same bytes
    # in the layer's import (third_party/linux-drm-6.1.100).
    drm = ROOT / 'third_party/linux-drm-6.1.100'
    for rel in ('lib/rbtree.c', 'drivers/gpu/drm/drm_mm.c'):
        assert (LINUX / rel).read_bytes() == (drm / rel).read_bytes(), rel
        assert str(drm / rel) in {str(u) for u in recipe.layer().upstream()}, rel
    print('lib/rbtree.c, drivers/gpu/drm/drm_mm.c: the layer\'s units, byte-identical in both imports PASS', flush=True)
    # The client side imported in round 1 (built from P3 on): Mesa 7.11.2
    # i915/intel and libdrm 2.4.33 libdrm_intel.
    mesa = ROOT / 'third_party/mesa-7.11.2'
    pins = json.loads((mesa / 'UPSTREAM.json').read_text())['files']
    n = 0
    for line in filter(None, (mesa / 'I915-SHA256SUMS').read_text().split('\n')):
        digest, name = line.split()
        assert hashlib.sha256((mesa / name).read_bytes()).hexdigest() == digest == pins[name], name
        n += 1
    assert n == 71 and (mesa / 'src/mesa/drivers/dri/i915/i830_vtbl.c').is_file(), n
    drm = ROOT / 'third_party/libdrm-intel'
    up = json.loads((drm / 'UPSTREAM.json').read_text())
    assert up['archive_sha256'] == '2d7b9d94ada0e3a6ede6243509883df2ded01c2983e24322759a366283898fea' and up['changes'] == {}
    m = 0
    for line in filter(None, (drm / 'SHA256SUMS').read_text().split('\n')):
        digest, name = line.split()
        assert hashlib.sha256((drm / name).read_bytes()).hexdigest() == digest == up['files'][name], name
        m += 1
    print(f'mesa-7.11.2 i915/intel: {n} files, libdrm-intel 2.4.33: {m} files match their hashes PASS', flush=True)


def present_record():
    """sdk/mesa/drivers/i915/wire.h keeps private copies of the adapter's
    PRESENT, MAP and UNMAP requests (abi.h's S_IF/PROT names collide with a
    host C library's): they must be abi.h's struct ciuki_drm_present,
    ciuki_drm_map and ciuki_drm_unmap and their request numbers. Checked
    freestanding for i686. Round 8: round 7's GTT_COPY ('C' 4) is gone from
    abi.h, the adapter, wire.h and sdk/gallium/cg_drm.h (no new ABI: the
    GTT mmap path of the module)."""
    snippet = (
        '#include <stddef.h>\n#include "wire.h"\n#include <ciuki/abi.h>\n'
        '_Static_assert(CM_I915_PRESENT == CIUKI_DRM_IOCTL_PRESENT, "request");\n'
        '_Static_assert(sizeof(struct cm_i915_present) == sizeof(struct ciuki_drm_present), "size");\n'
        + ''.join(f'_Static_assert(offsetof(struct cm_i915_present, {f}) == offsetof(struct ciuki_drm_present, {f}), "{f}");\n'
                  for f in ('handle', 'offset', 'pitch', 'width', 'height', 'cpp'))
        + '_Static_assert(CM_I915_MAP == CIUKI_DRM_IOCTL_MAP && CM_I915_UNMAP == CIUKI_DRM_IOCTL_UNMAP, "map");\n'
        '_Static_assert(sizeof(struct cm_i915_map) == sizeof(struct ciuki_drm_map), "map size");\n'
        '_Static_assert(sizeof(struct cm_i915_unmap) == sizeof(struct ciuki_drm_unmap), "unmap size");\n'
        + ''.join(f'_Static_assert(offsetof(struct cm_i915_map, {f}) == offsetof(struct ciuki_drm_map, {f}), "{f}");\n'
                  for f in ('offset', 'bytes', 'prot', 'pad', 'address'))
        + ''.join(f'_Static_assert(offsetof(struct cm_i915_unmap, {f}) == offsetof(struct ciuki_drm_unmap, {f}), "{f}");\n'
                  for f in ('address', 'bytes')))
    run(['clang', '--target=i686-unknown-elf', '-ffreestanding', '-std=c17', '-Wall', '-Werror', '-fsyntax-only',
         '-I', ROOT / 'sdk/mesa/drivers/i915', '-I', ROOT / 'src/kernel/include', '-x', 'c', '-'], input=snippet, text=True)
    gone = [str(f.relative_to(ROOT)) for f in (ROOT / 'src/kernel/include/ciuki/abi.h', LAYER / 'adapter.c', LAYER / 'adapter.h',
                                              ROOT / 'sdk/mesa/drivers/i915/wire.h', ROOT / 'sdk/gallium/cg_drm.h',
                                              ROOT / 'sdk/gallium/i915.c', ROOT / 'sdk/mesa/drivers/i915/i915.c')
            if re.search(r'CIUKI_DRM_IOCTL_GTT_COPY|CM_I915_GTT_COPY|CG_DRM_IOCTL_GTT_COPY|ciuki_drm_gtt_copy|'
                         r'cm_i915_gtt_copy|cg_drm_gtt_copy|i915_port_gtt_copy|\(\*gtt_copy\)', f.read_text())]
    assert not gone, gone
    print('PRESENT, MAP and UNMAP requests: sdk/mesa/drivers/i915/wire.h equals abi.h (numbers, sizes, 6 + 5 + 2 field '
          'offsets); no GTT_COPY left in abi.h, the adapter or the clients PASS', flush=True)


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


# fx-i915 round 5: the kernel files that define the staged object's kernel
# imports (scripts/build_kernel.py I915_KERNEL_IMPORTS), compiled with the
# kernel flags for the dry run of the link.
IMPORT_DEFINERS = ('drivers/video/intel2d/driver.c', 'drivers/video/intel2d/engine.c', 'drivers/fbdev.c',
                   'drivers/video/render3d.c', 'drivers/video/linuxdrm/adapter.c', 'drivers/video/linuxdrm/kernel.c',
                   'drivers/video/linuxdrm/native_ddx.c',
                   'drivers/video/linuxdrm/native_vm_kernel.c',
                   'core/pmm.c', 'core/output.c', 'core/task.c', 'core/display.c', 'vm/biosvm.c',
                   'drivers/video/attempt.c', 'core/render3d_transport.c', 'core/hangdiag.c',
                   # fx-intelops round 2 addendum: the owner stop's client close.
                   'drivers/video/drm/drm.c',
                   # fx-intelops round 4: the provider's X server services
                   # (intel2d/i915_uxa.inc: memory, log text, clock, sleep).
                   'core/kheap.c', 'lib/fmt.c', 'core/sync.c')


def kernel_object():
    """The i686 objects as scripts/build_kernel.py builds them: the layer
    library (its recipe, combine_library), then (round 5) the build's own
    stage_i915: the module against it (the i915 recipe, combine_module) and
    the platform glue (intel2d/i915_platform.c) in one staged object, its
    imports checked against the kernel files that define them (the dry run
    of the I915_LINK link), its exports, statics and FPU/SIMD audit."""
    recipe = load('i915_port', PORT / 'build.py')
    layer = recipe.layer()
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    bk = load('bk', ROOT / 'scripts/build_kernel.py')
    kflags = bk.CFLAGS
    out = ROOT / 'build/host/i915-port-i686'
    out.mkdir(parents=True, exist_ok=True)

    def compile_with(rec, prefix):
        def compile_unit(c):
            o = out / (prefix + rec.unit_name(c) + '.o')
            run(['clang', *kflags, *rec.flags(c), *rec.includes(), '-c', c, '-o', o])
            return o
        return compile_unit

    def compile_kernel(rel):
        o = out / ('kernel_' + rel.replace('/', '_').replace('.c', '.o'))
        run(['clang', *kflags, '-I', ROOT / 'src/kernel/include', '-c', ROOT / 'src/kernel' / rel, '-o', o])
        return o
    with ThreadPoolExecutor(JOBS) as pool:
        layer_objs = list(pool.map(compile_with(layer, 'ldrm_'), layer.sources()))
        kernel = list(pool.map(compile_kernel, IMPORT_DEFINERS))
    lib = layer.combine(lambda cmd: run(cmd), layer_objs, out / 'linuxdrm.o')
    symbols = combine.library_symbols(lib)
    # fx-intelops round 4: the kernel's one X server (xddx_dpms), the
    # objects and library interface scripts/build_kernel.py library_specs
    # exports to modules.
    specs = bk.library_specs(out, (lib, symbols))
    server = specs[0]['objects']
    with ThreadPoolExecutor(JOBS) as pool:
        stage = bk.stage_i915(out / 'stage', (lib, symbols), [lib, *kernel, *server], pool.map)
    combined = stage['module']
    exported = combine.defined_globals(combined)
    undefined = combine.undefined(combined)
    assert exported and all(n.startswith('i915_port_') for n in exported), exported
    layer_refs = [n for n in undefined if n.startswith('linuxdrm_')]
    # The kernel's string routines and its libgcc 64-bit division
    # (scripts/build_kernel.py KERNEL_LIBC).
    allowed = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', 'strcmp', 'strncmp', '__stack_chk_fail',
               '__stack_chk_guard', '__udivdi3', '__umoddi3', '__divdi3', '__moddi3'}
    other = sorted(set(undefined) - set(layer_refs))
    assert set(other) <= allowed, sorted(set(other) - allowed)
    seam = sorted(n for n in layer_refs if not n.startswith('linuxdrm__'))
    assert set(seam) <= set(combine.defined_globals(lib)), seam
    renamed = [n for n in layer_refs if n.startswith('linuxdrm__')]
    assert all(n[len('linuxdrm__'):] in set(symbols) for n in renamed)
    dis = subprocess.run(['llvm-objdump', '-d', str(combined)], capture_output=True, text=True, check=True).stdout
    assert not re.search(r'%xmm\d|\t(?:fld|fst|fstp|fadd|fmul|fdiv)\w*\s', dis), 'FPU/SIMD in the module object'
    staged_exports = sorted(n for n in stage['exported'] if not n.startswith('i915_port_'))
    assert staged_exports == sorted(bk.I915_EXPORTS), staged_exports
    # KM14: the family owns this stage, with kernel services resolved only
    # through the real CKM_EXPORT table and the shared Linux library.
    intel = next(m for m in bk.MODULES if m['name'] == 'INTEL.CKM')
    assert intel['prebuilt'] == ['i915', 'intel_uxa', 'i810_drm']
    assert 'drivers/video/intel2d/driver.c' in bk.MODULE_SOURCES
    family = {n for rel, obj in zip(IMPORT_DEFINERS, kernel)
              if rel.startswith('drivers/video/intel2d/') for n in combine.defined_globals(obj)}
    imports = set(stage['undefined']) - family
    exports = load('i915_kmod_exports', ROOT / 'scripts/kmod_exports.py')
    imports -= bk.I915_MODULE_IMPORTS                    # the UXA composition, linked in INTEL.CKM
    libraries = exports.library_exports(specs, imports)
    table = exports.generate(out / 'exports', out / 'exports/exports.tsv', kflags,
                             ['-I', str(ROOT / 'src/kernel/include')], bk.KERNEL_LIBC,
                             libraries=libraries)
    assert not imports - table['exports'].keys(), sorted(imports - table['exports'].keys())
    assert not set(stage['exported']) & table['exports'].keys(), 'family symbols exported by the kernel'
    for name in imports:
        pair = table['exports'][name]['retains']
        if pair and pair[1] != 'none':
            assert pair[1] in imports, (name, pair)
    print(f'KM14 INTEL.CKM: stage only in the family, {len(imports)} kernel imports exported, '
          'registration/release pairs present, no family definitions in the kernel export table PASS', flush=True)
    assert isinstance(bk.I915_LINK, bool)
    builder = (ROOT / 'scripts/build_kernel.py').read_text()
    assert '"intel2d/i915_platform.c"' not in builder.split('def main')[1], 'the platform is staged, not a main source'
    print(f'i686 objects: layer {len(layer_objs)} units, module {len(stage["objects"])} units with the kernel flags '
          f'(frame limit); module exports {exported}, uses {len(renamed)} layer names (linuxdrm__) and the seam '
          f'{seam}, otherwise only {other}; no FPU/SIMD PASS', flush=True)
    print(f'stage_i915 (round 5): module + intel2d platform staged, imports defined by the layer library and '
          f'{len(kernel)} kernel files ({", ".join(IMPORT_DEFINERS)}), nothing defined twice, no static of 16 KiB or '
          f'more, exports i915_port_* + {staged_exports}, text/data/bss {stage["sizes"]}, '
          f'I915_LINK={bk.I915_LINK} PASS', flush=True)
    for o in [*layer_objs, *stage['objects'], *kernel, *server]:
        o.unlink()                                       # keep build/host small: the combined objects stay


def upstream_san(source):
    """GNU C defines left shifts into the sign bit ("1 << 31"), which Linux
    relies on (gcc.gnu.org/onlinedocs/gcc/Integers-implementation.html), and
    Linux builds these units on x86 without UBSAN_ALIGNMENT
    (lib/Kconfig.ubsan:122-130, the layer's host tier does the same);
    gt/intel_ring_submission.c vm_alias (143-149) forms
    &i915_vm_to_ggtt(vm)->alias->vm with no alias on gen2/gen3, NULL under
    Linux's -fno-delete-null-pointer-checks; include/linux/llist.h
    llist_for_each_entry_safe forms container_of() of the list's NULL end
    before testing it, which wraps under Linux's -fno-strict-overflow. The
    glue (the family's and the layer's) keeps every check."""
    path = Path(source)
    if path.parent == PORT or path.parent == LAYER:
        return []
    return ['-fno-sanitize=alignment', '-fno-sanitize=shift-base', '-fno-sanitize=null',
            '-fno-sanitize=pointer-overflow']


def kernel_side(san, out, m32=False):
    """The layer and the module for the host, linked the kernel's way:
    returns (module object, layer object, the compile flags of the code
    linked with them, the link flags). m32: a 32-bit host build (ILP32 like
    the i686 kernel and its clients: the WGL test, whose SDK wire sends
    32-bit CONTROL_REF addresses). Also used by test_gallium_i915_e2e.py
    and test_mesa_i915_wgl_kernel.py."""
    recipe = load('i915_port', PORT / 'build.py')
    layer = recipe.layer()
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    if m32:
        common = ['-m32', '-march=pentiumpro', *common]
    if 'address' in san:
        # The objects go through ld -r and objcopy (the namespace link):
        # globals register through the per-module arrays.
        common += ['-mllvm', '-asan-globals-live-support=0']
    linux_side = ['-ffreestanding', '-fno-builtin', '-Wall', '-Werror', '-Wno-unused-parameter', '-DCIUKI_I915_HOST_TEST']

    def compile_with(rec, prefix):
        def compile_unit(c):
            o = out / (prefix + rec.unit_name(c) + '.o')
            run(['clang', *common, *linux_side, *rec.flags(c), *upstream_san(c), *rec.includes(), '-c', c, '-o', o])
            return o
        return compile_unit
    with ThreadPoolExecutor(JOBS) as pool:
        layer_objs = list(pool.map(compile_with(layer, 'ldrm_'), layer.sources()))
        objs = list(pool.map(compile_with(recipe, 'i915_'), recipe.sources()))
    linker = ('ld.lld', '-m', 'elf_i386' if m32 else 'elf_x86_64')
    lib = out / 'linuxdrm.o'
    combine.combine_library(lambda cmd: run(cmd), layer_objs, lib, layer.SEAM, linker)
    symbols = combine.library_symbols(lib)
    module = recipe.combine(lambda cmd: run(cmd), objs, out / 'i915_port.o', symbols, linker)
    for o in [*layer_objs, *objs]:
        o.unlink()                                       # keep build/host small
    link = [f for f in common if f not in ('-mllvm', '-asan-globals-live-support=0')]
    return module, lib, common, link


def linux_helper(common, out, lib):
    """fx-h6vma: the harness's Linux-side helper (tests/host/
    i915_port_linux.c), compiled against the layer's service headers as a
    whole module is and linked as its own module object (combine_module
    against the layer library: its layer references take the namespace,
    only i915t_* stays global), as test_linuxdrm.py links round3_driver.c."""
    layer = load('linuxdrm_recipe', LAYER / 'build.py')
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    source = ROOT / 'tests/host/i915_port_linux.c'
    obj = out / 'i915_port_linux.o'
    run(['clang', *common, '-ffreestanding', '-fno-builtin', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
         *layer.flags(), '-DCIUKI_LDRM_UNIT=i915_port_linux', *layer.includes(), '-c', source, '-o', obj])
    helper = combine.combine_module(lambda cmd: run(cmd), [obj], out / 'i915t.o', ('i915t_*',),
                                    combine.library_symbols(lib), ('ld.lld', '-m', 'elf_x86_64'))
    obj.unlink()
    return helper


def host_build(san, out):
    module, lib, common, link = kernel_side(san, out)
    helper = linux_helper(common, out, lib)
    binary = out / 'i915_port_test'
    # The hand-over scenario runs the real 2D owner (intel2d/engine.c) on the
    # same model, as the kernel's intel2d driver leases the engine.
    harness = []
    for src in (ROOT / 'tests/host/i915_port_test.c', ROOT / 'src/kernel/drivers/video/intel2d/engine.c',
                ROOT / 'tests/host/display_driver_stubs.c'):
        o = out / (src.stem + '.harness.o')
        run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-D__user=', '-I', ROOT / 'src/kernel/include', '-I', LINUX / 'include/uapi', '-c', src, '-o', o])
        harness.append(o)
    run(['clang', *link, *harness, module, helper, lib, '-pthread', '-o', binary])
    return module, lib, common, link, binary


def main():
    ubsan = '--ubsan' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('i915-port-ubsan' if ubsan else 'i915-port-sanitize')
    check_hashes()
    present_record()
    if not ubsan and '--no-kernel' not in sys.argv:
        kernel_object()
    module, lib, common, link, binary = host_build(san, out)
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    for scenario in SCENARIOS:
        if only and scenario not in only:
            continue
        result = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=ENV, cwd=ROOT, timeout=300)
        sys.stdout.write(result.stdout)
        if result.returncode:
            sys.stdout.write(result.stderr[-6000:])
            raise SystemExit(f'scenario {scenario}: exit {result.returncode}')
    print(f'PASS i915 port ({san}): {len(only) if only else len(SCENARIOS)} scenarios, one process each', flush=True)
    if '--mesa' in sys.argv:
        mesa_end_to_end(san, ubsan, common, link, module, lib, out)
    if '--native-bufmgr' in sys.argv or '--mesa' in sys.argv:
        native_bufmgr(common, link, module, lib, out)
    if '--freestanding-bufmgr' in sys.argv:
        native_bufmgr(common, link, module, lib, out, freestanding=True)


def native_bufmgr(common, link, module, lib, out, freestanding=False):
    """All five unchanged libdrm_intel_la_SOURCES on the original GEM_MMAP
    handler, through the unified xddx libdrm core and native file transport.
    A real shared-page host alias, not the SDK's CPU shadow. The production
    owner seam is tested separately; kernel lazy VM remains an obligation.
    """
    drm = ROOT / 'third_party/libdrm-intel'
    makefile = (drm / 'intel/Makefile.am').read_text()
    block = makefile.split('libdrm_intel_la_SOURCES =', 1)[1].split('\n\n', 1)[0]
    sources = re.findall(r'\b[a-z_]+\.c\b', block)
    assert sources == ['intel_bufmgr.c', 'intel_bufmgr_fake.c', 'intel_bufmgr_gem.c', 'intel_decode.c', 'mm.c']
    includes = [a for p in (drm / 'intel', drm / 'include/drm', drm,
                            ROOT / 'third_party/libdrm-headers') for a in ('-I', str(p))]
    objects = []
    bo_recipe = load('native_bo_build', ROOT / 'src/kernel/drivers/video/intelddx/bufmgr_build.py')
    for source in bo_recipe.sources() if freestanding else [drm / 'intel' / n for n in sources]:
        obj = out / ('native-' + source.name + '.o')
        flags = [*bo_recipe.flags(32768), *bo_recipe.includes(False)] if freestanding else [
            '-Dioctl=i915_native_ioctl', '-Dmmap=i915_native_mmap', '-Dmunmap=i915_native_munmap', *includes]
        run(['clang', *common, '-std=gnu99', '-D_GNU_SOURCE', '-DHAVE_LIBDRM_ATOMIC_PRIMITIVES=1',
             '-DdrmIoctl=i915_native_drm_ioctl', '-Wno-everything', *flags, '-c', source, '-o', obj])
        objects.append(obj)
    for source in (ROOT / 'tests/host/i915_native_bufmgr_test.c',
                   ROOT / 'src/kernel/drivers/video/linuxdrm/native_ddx.c',
                   ROOT / 'src/kernel/drivers/video/intel2d/engine.c',
                   ROOT / 'tests/host/display_driver_stubs.c'):
        obj = out / ('native-' + source.stem + '.o')
        run(['clang', *common, '-std=gnu11', '-D_GNU_SOURCE', '-D__user=',
             *(['-DNATIVE_FREESTANDING'] if freestanding else []),
             '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-I', ROOT / 'src/kernel/include', '-I', LINUX / 'include/uapi',
             '-I', drm / 'intel', '-c', source, '-o', obj])
        objects.append(obj)
    # The same core as every DDX port, not a second drmIoctl personality.
    xddx = load('native_xddx_build', ROOT / 'src/kernel/drivers/video/xddx/build.py')
    for i, source in enumerate([*xddx.server_sources(), ROOT / 'tests/host/i915_native_xddx_test.c']):
        obj = out / ('native-server-' + str(i) + '.o')
        upstream = bool({'gen', 'upstream', 'xorg-server-headers'} & set(source.parts))
        san = ['-fno-sanitize=undefined'] if upstream else []
        run(['clang', *common, *san, '-std=gnu99', '-ffunction-sections', '-fdata-sections',
             *xddx.server_flags(32768), *xddx.server_includes(False), '-I', drm / 'intel',
             '-c', source, '-o', obj])
        objects.append(obj)
    # Raw symbols, before the final link: no original BO library or test
    # definition may duplicate a provider/layer definition. Undefined
    # references and local/static symbols do not count as definitions.
    definitions = {}
    for obj in [*objects, module, lib]:
        nm = subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True)
        for line in nm.splitlines():
            fields = line.split()
            if len(fields) != 3 or fields[1] in ('W', 'V'): continue
            name = fields[2]
            if name in definitions: raise AssertionError(f'duplicate {name}: {obj}, {definitions[name]}')
            definitions[name] = obj
    binary = out / 'i915_native_bufmgr_test'
    run(['clang', *link, *objects, module, lib, '-pthread', '-Wl,--gc-sections', '-lm', '-o', binary])
    run([binary], env=ENV)
    for obj in objects: obj.unlink()
    print('PASS unified xddx core, native DRM transport, original five-unit libdrm-intel GEM_MMAP caller and raw nm uniqueness' +
          ('; native freestanding runtime, no host allocator/thread/stdio personality' if freestanding else ''), flush=True)


def aperture_host(common, out):
    """Round 8: the host half of the client GTT maps
    (tests/host/i915_aperture_host.c, no CiukiOS header), for the harnesses
    that include i915_aperture_host.h. Also used by test_gallium_i915_e2e.py
    and test_mesa_i915_wgl_kernel.py."""
    o = out / 'i915_aperture_host.o'
    run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-c', ROOT / 'tests/host/i915_aperture_host.c',
         '-o', o])
    return o


def mesa_end_to_end(san, ubsan, common, link, module, lib, out):
    """The complete Mesa 7.11.2 classic i915 driver and libdrm 2.4.33
    libdrm_intel (sdk/mesa/drivers/i915) through the copied ioctl records
    into the production kernel path: the layer's CiukiOS adapter
    (linuxdrm/adapter.c) and the intel2d owner's i915 platform
    (intel2d/i915_platform.c), on the module and the same model
    (tests/host/mesa_i915_kernel_test.c)."""
    mesa = load('mesa_build', ROOT / 'sdk/mesa/build.py')
    i915 = load('i915_recipe', ROOT / 'sdk/mesa/drivers/i915/recipe.py')
    mlib = mesa.build(ROOT / 'build/host' / ('mesa-r128-ubsan' if ubsan else 'mesa-r128-sanitize'), sanitize=san)
    includes = [a for p in [str(ROOT), str(ROOT / 'tests/host'), *mesa.includes(), *i915.i915_includes(ROOT)] for a in ('-I', p)]
    e2e = out / 'mesa_i915_kernel_test'
    objs = []
    for src in (ROOT / 'tests/host/mesa_i915_kernel_test.c', ROOT / 'src/kernel/drivers/video/intel2d/engine.c',
                ROOT / 'src/kernel/drivers/video/intel2d/i915_platform.c',
                ROOT / 'src/kernel/drivers/video/linuxdrm/native_ddx.c', ROOT / 'tests/host/i915_admission_stubs.c',
                ROOT / 'src/kernel/drivers/video/linuxdrm/adapter.c', ROOT / 'tests/host/display_driver_stubs.c',
                # fx-gpuhist rounds 24-26: the adapter's window present and frame conversion call the DRM
                # framework's box and conversion helpers (drm.c drm_window_boxes_check, drm_window_rects,
                # drm_frame_conversion, drm_convert_copy), as tests/host/test_mesa_i915_wgl_kernel.py links them.
                ROOT / 'src/kernel/drivers/video/drm/drm.c'):
        o = out / (src.stem + '.mesa.o')
        run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE', '-D__user=',
             '-Wno-unused-parameter', '-Wno-unused-function', *includes, '-I', ROOT / 'src/kernel/include',
             '-c', src, '-o', o])
        objs.append(o)
    objs.append(aperture_host(common, out))
    run(['clang', *link, *objs, module, lib, mlib, '-lm', '-pthread', '-o', e2e])
    for o in objs:
        o.unlink()
    # Round 7: the E7221 runs Mesa 7.11.2's i915 context, the first context of
    # this lane that keeps fixed-function fragment programs; round 6 found the
    # shared classic core's prog_cache.c keysize over-read there and suppressed
    # it. The core now compiles the listed backport of upstream Mesa commit
    # c4629ad3f944 (third_party/mesa-7.11.2/CORE-PATCHES.md, its own test
    # tests/host/test_mesa_prog_cache.py): no suppression, every ASan report
    # is fatal.
    env = dict(ENV)
    subprocess.run([str(e2e)], check=True, cwd=ROOT, env=env)
    print('PASS i915 module: Mesa 7.11.2 end to end through the layer adapter and the intel2d platform', flush=True)


if __name__ == '__main__':
    main()
