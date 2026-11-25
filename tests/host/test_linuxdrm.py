#!/usr/bin/env python3
"""fx-gpuplat rounds 2-3: host tier of the shared Linux v6.1.100 DRM service
layer (src/kernel/drivers/video/linuxdrm; docs/design/gpu-platform-complete.md
sections 4, 5 and 8).

Round 3 adds TTM, drm_vblank.c/drm_vblank_work.c and the glue mem.c, irq.c,
firmware.c and agp.c to every tier, and a second host binary
(linuxdrm_round3_test.c with the test modules of linuxdrm/round3_driver.c:
TTM placement/moves/eviction/pool/execbuf/vmap/faults/limits, the
use_dma_alloc pool, the AGP TTM backend, interrupt and polled IRQ with
vblank, masking and an asynchronous timer stress, firmware), modes "main"
and "irqbug".

1. The vendored upstream files match the hashes recorded from the
   linux-6.1.100.tar.xz release archive (third_party/linux-drm-6.1.100).
2. The i686 kernel object: every unit with the scripts/build_kernel.py
   flags (4 KiB frame limit, -Werror), linked by scripts/linuxdrm_combine.py:
   only the linuxdrm_* seam keeps its name, every Linux name is in the
   linuxdrm__ namespace, and the object needs only memcpy/memset/strlen,
   the 64-bit division helpers of src/kernel/lib/divdi3.c and the stack
   protector. The adapter (adapter.c) compiles as a kernel file; a whole
   module (the test driver) links against the library with combine_module.
3. The host build (ASan + UBSan, LeakSanitizer on): the same units and
   glue, the vendored upstream suites run unchanged (KUnit drm_mm_test.c,
   lib/test_xarray.c, the dma-buf selftests), the seam and adapter tests
   (linuxdrm_test.c, linuxdrm_adapter_test.c) in three processes: main,
   bug, hang.
4. The Gallium module's libdrm personality end to end, built -m32 (the
   kernel's 32-bit user addresses and ILP32 layer layout): libdrm calls ->
   sdk/mesa/device.c -> CONTROL_REF -> V/drm/drm.c -> adapter -> layer ->
   upstream drm_ioctl -> the test module (gallium_libdrm_test.c,
   gallium_libdrm_kernel.c). --ubsan: the UBSan-only tiers."""
from pathlib import Path
import hashlib
import importlib.util
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
LAYER = ROOT / 'src/kernel/drivers/video/linuxdrm'
LINUX = ROOT / 'third_party/linux-drm-6.1.100'
TESTS = ROOT / 'tests/host/linuxdrm'
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1')
ALLOWED_UNDEFINED = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', 'strcmp', 'strncmp',
                     '__stack_chk_fail', '__stack_chk_guard', '__udivdi3', '__umoddi3', '__divdi3', '__moddi3'}
# Upstream test units compiled for the host tests only (not part of the layer).
TEST_UPSTREAM = ('drivers/gpu/drm/tests/drm_mm_test.c', 'drivers/gpu/drm/lib/drm_random.c', 'lib/test_xarray.c',
                 'drivers/dma-buf/st-dma-fence.c', 'drivers/dma-buf/st-dma-fence-chain.c',
                 'drivers/dma-buf/st-dma-fence-unwrap.c', 'drivers/dma-buf/st-dma-resv.c',
                 'lib/math/prime_numbers.c', 'lib/math/int_sqrt.c')


def upstream_san(source):
    """The vendored Linux units run without UBSan's alignment check, as Linux
    builds them on x86: lib/Kconfig.ubsan:122-130 (v6.1.100) defaults
    UBSAN_ALIGNMENT to !HAVE_EFFICIENT_UNALIGNED_ACCESS ("may produce a lot
    of false positives"), which arch/x86/Kconfig:210 selects. The upstream
    idiom it flags: list_for_each_entry over an empty list forms the entry
    pointer from the head (drm_managed.c:69, an 8-byte aligned struct drmres
    from a 4-byte aligned head on i386). The glue and the tests keep it."""
    return ['-fno-sanitize=alignment'] if LINUX in Path(source).parents else []


def link_flags(common):
    """The compile flags without the code generator option (-mllvm ...),
    which only compiles use."""
    out, skip = [], False
    for f in common:
        if skip: skip = False; continue
        if f == '-mllvm': skip = True; continue
        out.append(f)
    return out


def load(name, path):
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def check_hashes():
    count = 0
    for line in filter(None, (LINUX / 'SHA256SUMS').read_text().split('\n')):
        digest, name = line.split()
        assert hashlib.sha256((LINUX / name).read_bytes()).hexdigest() == digest, name
        count += 1
    print(f'linux-drm-6.1.100: {count} vendored files match their recorded hashes (no upstream change) PASS', flush=True)


def kernel_object():
    recipe = load('linuxdrm_recipe', LAYER / 'build.py')
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    kflags = load('bk', ROOT / 'scripts/build_kernel.py').CFLAGS
    out = ROOT / 'build/host/linuxdrm-i686'
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for c in recipe.sources():
        o = out / (recipe.unit_name(c) + '.o')
        run(['clang', *kflags, *recipe.flags(c), *recipe.includes(), '-c', c, '-o', o])
        objs.append(o)
    lib = recipe.combine(lambda cmd: run(cmd), objs, out / 'linuxdrm.o')
    symbols = combine.library_symbols(lib)
    exported = combine.defined_globals(lib)
    seam = [n for n in exported if not n.startswith('linuxdrm__')]
    assert seam and all(n.startswith('linuxdrm_') for n in seam), seam
    assert all(n.startswith('linuxdrm__') for n in exported if n not in seam)
    assert {'drm_gem_object_init', 'drm_mm_insert_node_in_range', 'dma_fence_signal', 'idr_alloc',
            'drm_ioctl', 'drm_open', 'dma_resv_add_fence', 'xa_store',
            # round 3
            'ttm_device_init', 'ttm_bo_validate', 'ttm_bo_init_validate', 'ttm_pool_alloc', 'ttm_bo_vm_fault',
            'ttm_agp_tt_create', 'ttm_eu_reserve_buffers', 'ttm_range_man_init_nocheck', 'drm_vblank_init',
            'drm_handle_vblank', 'drm_wait_vblank_ioctl', 'drm_vblank_work_schedule', 'request_firmware',
            'release_firmware', 'agp_bind_memory', 'agp_backend_acquire', 'vmap',
            'ldrm_request_threaded_irq', 'ldrm_dma_alloc_attrs'} <= set(symbols)
    assert {'linuxdrm_irq', 'linuxdrm_shrink'} <= set(seam), seam
    missing = set(combine.undefined(lib)) - ALLOWED_UNDEFINED
    assert not missing, sorted(missing)
    # The CiukiOS adapter, as a normal kernel file (build_kernel.py's flags).
    adapter = out / 'linuxdrm_adapter.o'
    run(['clang', *kflags, '-I', ROOT / 'src/kernel/include', '-c', LAYER / 'adapter.c', '-o', adapter])
    # A whole module links against the library: the test driver, compiled
    # for i686 as a module is, renamed into the namespace.
    module_obj = out / 'ciukitest_module.o'
    run(['clang', *kflags, *recipe.flags(TESTS / 'test_driver.c'), '-Wno-missing-field-initializers',
         *recipe.includes(), '-I', TESTS, '-c', TESTS / 'test_driver.c', '-o', module_obj])
    module = combine.combine_module(lambda cmd: run(cmd), [module_obj], out / 'ciukitest.o', ('ciuki_test_*',), symbols)
    refs = combine.undefined(module)
    assert any(r.startswith('linuxdrm__drm_') for r in refs) and not any(r in symbols for r in refs), refs[:10]
    # Round 3: a TTM/AGP/IRQ/vblank/firmware module (the round-3 test
    # modules), for i686 as a whole module is.
    r3_obj = out / 'ciukir3_module.o'
    run(['clang', *kflags, *recipe.flags(TESTS / 'round3_driver.c'), '-Wno-missing-field-initializers',
         *recipe.includes(), '-I', TESTS, '-c', TESTS / 'round3_driver.c', '-o', r3_obj])
    r3_module = combine.combine_module(lambda cmd: run(cmd), [r3_obj], out / 'ciukir3.o', ('ciuki_r3_*',), symbols)
    r3_refs = combine.undefined(r3_module)
    assert {'linuxdrm__ttm_device_init', 'linuxdrm__drm_vblank_init', 'linuxdrm__request_firmware',
            'linuxdrm__ldrm_request_threaded_irq', 'linuxdrm__ttm_agp_tt_create'} <= set(r3_refs), r3_refs[:20]
    linked = out / 'linked.o'
    run(['ld.lld', '-m', 'elf_i386', '-r', '-o', linked, lib, module, r3_module, adapter])
    leftover = set(combine.undefined(linked)) - ALLOWED_UNDEFINED - {'ciuki_test_gpu_step', 'ciuki_r3_fail'}
    assert not leftover, sorted(leftover)
    size = sum(int(x) for x in subprocess.run(['llvm-size', '-B', lib], capture_output=True, text=True,
                                               check=True).stdout.splitlines()[1].split()[:3])
    print(f'i686 kernel object: {len(objs)} units, seam {seam}, {len(symbols)} Linux names in the linuxdrm__ namespace, '
          f'needs only {sorted(set(combine.undefined(lib)))}; text+data+bss {size} bytes; adapter.c builds as a kernel '
          f'file; two modules (the GEM test driver, the round-3 TTM/IRQ/vblank/firmware/AGP test modules) link with '
          f'combine_module PASS', flush=True)


def host_build(san, out):
    recipe = load('linuxdrm_recipe', LAYER / 'build.py')
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    if 'address' in san:
        # The objects go through ld -r and objcopy (the namespace link, as
        # in the kernel); ASan's section-based global registration
        # (asan_globals, ___asan_globals_registered) does not survive that,
        # so globals register through the per-module arrays instead. Global,
        # heap and stack checks stay on.
        common += ['-mllvm', '-asan-globals-live-support=0']
    linux_side = ['-ffreestanding', '-Wall', '-Werror', '-Wno-unused-parameter']
    objs = []
    for c in recipe.sources():
        flags = list(recipe.flags(c)) + upstream_san(c)
        o = out / (recipe.unit_name(c) + '.o')
        run(['clang', *common, *linux_side, *flags, *recipe.includes(), '-c', c, '-o', o])
        objs.append(o)
    host_linker = ('ld.lld', '-m', 'elf_x86_64')
    lib = out / 'linuxdrm.o'
    combine.combine_library(lambda cmd: run(cmd), objs, lib, recipe.SEAM, host_linker)
    symbols = combine.library_symbols(lib)
    # Linux-side test units: upstream suites unchanged, the runner, the
    # selftest wrapper, the test driver (test-only headers first).
    test_inc = ['-I', TESTS / 'include', '-I', TESTS, *recipe.includes(), '-I', LINUX / 'drivers/dma-buf']
    test_objs = []
    upstream_flags = recipe.flags(LINUX / 'lib/idr.c')
    for rel in TEST_UPSTREAM:
        c = LINUX / rel
        unit = recipe.unit_name(c)
        o = out / ('t_' + unit + '.o')
        flags = [f for f in upstream_flags if not f.startswith('-DCIUKI_LDRM_UNIT=')] + [f'-DCIUKI_LDRM_UNIT={unit}']
        run(['clang', *common, *linux_side, *flags, *upstream_san(c), '-Wno-unused-but-set-variable', *test_inc,
             '-c', c, '-o', o])
        test_objs.append(o)
    for name, unit in (('runner.c', 'runner'), ('selftest_wrap.c', 'selftest'), ('test_driver.c', 'test_driver')):
        o = out / ('t_' + Path(name).stem + '.o')
        flags = [f for f in upstream_flags if not f.startswith('-DCIUKI_LDRM_UNIT=')] + [f'-DCIUKI_LDRM_UNIT={unit}']
        run(['clang', *common, *linux_side, *flags, *test_inc, '-c', TESTS / name, '-o', o])
        test_objs.append(o)
    # Host-side units: the harness, the adapter test, the CiukiOS adapter and
    # the render3d DRM framework (as tests/host/test_mesa_savage.py builds it).
    host_inc = ['-I', ROOT, '-I', ROOT / 'src/kernel/include']
    for c in (ROOT / 'tests/host/linuxdrm_test.c', ROOT / 'tests/host/linuxdrm_adapter_test.c', LAYER / 'adapter.c',
              ROOT / 'src/kernel/drivers/video/drm/drm.c', ROOT / 'src/kernel/drivers/video/render3d.c',
              ROOT / 'src/kernel/drivers/video/render3d_scalar.c'):
        o = out / ('h_' + c.stem + '.o')
        std = '-std=gnu11' if c.parent == ROOT / 'tests/host' else '-std=c17'
        # The raw uapi headers carry __user (headers_install strips it).
        run(['clang', *common, std, '-D__user=', '-Wall', '-Wextra', '-Werror', *host_inc, '-c', c, '-o', o])
        test_objs.append(o)
    tests = combine.combine_module(lambda cmd: run(cmd), test_objs, out / 'tests.o', ('main',), symbols, host_linker)
    binary = out / 'linuxdrm_test'
    run(['clang', *link_flags(common), tests, lib, '-lm', '-o', binary])
    # Round 3: the TTM/IRQ/vblank/firmware/AGP modules and their harness.
    r3_objs = []
    o = out / 't_round3_driver.o'
    flags = [f for f in upstream_flags if not f.startswith('-DCIUKI_LDRM_UNIT=')] + ['-DCIUKI_LDRM_UNIT=round3_driver']
    run(['clang', *common, *linux_side, *flags, *test_inc, '-c', TESTS / 'round3_driver.c', '-o', o])
    r3_objs.append(o)
    o = out / 'h_linuxdrm_round3_test.o'
    run(['clang', *common, '-std=gnu11', '-D__user=', '-Wall', '-Wextra', '-Werror', *host_inc, '-c',
         ROOT / 'tests/host/linuxdrm_round3_test.c', '-o', o])
    r3_objs.append(o)
    r3_tests = combine.combine_module(lambda cmd: run(cmd), r3_objs, out / 'tests_r3.o', ('main',), symbols, host_linker)
    r3_binary = out / 'linuxdrm_round3_test'
    run(['clang', *link_flags(common), r3_tests, lib, '-lm', '-o', r3_binary])
    return binary, r3_binary


def personality_tier(san):
    """4. The Gallium module's libdrm personality end to end, -m32 (32-bit
    user addresses, the kernel's ILP32 layout of the layer): sdk/gallium
    libdrm.c and drm_wire.c with sdk/mesa/device.c (user half,
    gallium_libdrm_test.c) over the transport, V/drm/drm.c, the adapter, the
    layer and the test module (kernel half, gallium_libdrm_kernel.c)."""
    recipe = load('linuxdrm_recipe', LAYER / 'build.py')
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    out = ROOT / 'build/host' / ('linuxdrm-i386-ubsan' if san == 'undefined' else 'linuxdrm-i386')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-m32', '-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    if 'address' in san:
        common += ['-mllvm', '-asan-globals-live-support=0']
    linux_side = ['-ffreestanding', '-Wall', '-Werror', '-Wno-unused-parameter']
    objs = []
    for c in recipe.sources():
        o = out / (recipe.unit_name(c) + '.o')
        run(['clang', *common, *linux_side, *recipe.flags(c), *upstream_san(c), *recipe.includes(), '-c', c, '-o', o])
        objs.append(o)
    linker = ('ld.lld', '-m', 'elf_i386')
    lib = out / 'linuxdrm.o'
    combine.combine_library(lambda cmd: run(cmd), objs, lib, recipe.SEAM, linker)
    symbols = combine.library_symbols(lib)
    test_objs = []
    o = out / 't_test_driver.o'
    flags = [f for f in recipe.flags(LINUX / 'lib/idr.c') if not f.startswith('-DCIUKI_LDRM_UNIT=')]
    run(['clang', *common, *linux_side, *flags, '-DCIUKI_LDRM_UNIT=test_driver', '-I', TESTS / 'include', '-I', TESTS,
         *recipe.includes(), '-c', TESTS / 'test_driver.c', '-o', o])
    test_objs.append(o)
    kernel_inc = ['-I', ROOT, '-I', ROOT / 'src/kernel/include']
    for c in (ROOT / 'tests/host/gallium_libdrm_kernel.c', LAYER / 'adapter.c',
              ROOT / 'src/kernel/drivers/video/drm/drm.c', ROOT / 'src/kernel/drivers/video/render3d.c',
              ROOT / 'src/kernel/drivers/video/render3d_scalar.c'):
        o = out / ('k_' + c.stem + '.o')
        std = '-std=gnu11' if c.parent == ROOT / 'tests/host' else '-std=c17'
        run(['clang', *common, std, '-D__user=', '-Wall', '-Wextra', '-Werror', *kernel_inc, '-c', c, '-o', o])
        test_objs.append(o)
    # The user process: the module's personality and device registry, the
    # classic module's device adapter, the test (the module's own glue
    # flags: -Wall -Wextra -Werror).
    user_inc = ['-I', ROOT / 'sdk/gallium', '-I', ROOT / 'sdk/mesa', '-I', ROOT / 'third_party/libdrm-headers',
                '-I', ROOT / 'src/kernel/include', '-I', ROOT]
    for c in (ROOT / 'sdk/gallium/libdrm.c', ROOT / 'sdk/gallium/drm_wire.c', ROOT / 'sdk/mesa/device.c',
              ROOT / 'tests/host/gallium_libdrm_device.c', ROOT / 'tests/host/gallium_libdrm_test.c'):
        o = out / ('u_' + c.stem + '.o')
        run(['clang', *common, '-std=gnu11', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror', *user_inc,
             '-c', c, '-o', o])
        test_objs.append(o)
    tests = combine.combine_module(lambda cmd: run(cmd), test_objs, out / 'tests.o', ('main',), symbols, linker)
    binary = out / 'gallium_libdrm_test'
    run(['clang', *link_flags(common), tests, lib, '-o', binary])
    run([binary], cwd=ROOT, env=ENV)


def main():
    ubsan = '--ubsan' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('linuxdrm-ubsan' if ubsan else 'linuxdrm-sanitize')
    check_hashes()
    if not ubsan and '--no-kernel' not in sys.argv:
        kernel_object()
    binary, r3_binary = host_build(san, out)
    for mode in ('main', 'bug', 'hang'):
        run([binary, mode], cwd=ROOT, env=ENV)
    for mode in ('main', 'irqbug'):
        run([r3_binary, mode], cwd=ROOT, env=ENV)
    personality_tier(san)
    print(f'linuxdrm host tier ({san}) PASS', flush=True)


main()
