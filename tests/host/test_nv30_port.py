#!/usr/bin/env python3
"""fx-nv30 rounds 1-2: the Linux stable v6.1.100 nouveau port for NV30/NV40
(src/kernel/drivers/video/nv2d/nouveau61, docs/design/f7-family-nvidia-nv30.md).

1. Verifies every vendored upstream file of the lane (Linux 6.1.100 nouveau,
   libdrm 2.4.110 libdrm_nouveau, xf86-video-nouveau 1.0.1) against its
   SHA256SUMS: no upstream change. The Mesa 21.3.9 nouveau driver lives in
   the shared third_party/mesa-21.3.9 tree since round 2 (its hashes are
   checked by tests/host/test_gallium_nv30.py and test_gallium_core.py).
2. Builds the i686 kernel object with the scripts/build_kernel.py flags:
   every unit compiles, the combined object exports only nv61_* and needs
   only the kernel's memcpy/memset/strlen/strcmp family (so excluded.c
   covers every entry point outside this round).
3. Builds the port for the host with ASan/UBSan (--ubsan: UBSan only) as one
   shared object exporting only nv61_* and linked with -z defs, and runs
   tests/host/nv30_port_test.c on the NV40 and NV34 chips of
   tests/host/nv40_gpu_model.h (bring-up through nvif, DMA channel, objects,
   submission, ring wrap, teardown) plus the refusal of foreign boards.
   Round 2: the VBIOS, devinit, clock, GPIO, I2C (round 7: on the layer's
   I2C core and i2c-algo-bit.c), thermal, voltage, AGP, MPEG and PM units are compiled;
   the models show a VBIOS image through PROM, the owner's PCI ROM copy or
   the platform shadow and a POSTed VGA CRTC.
4. Round 3: methods.h is the output of gen_methods.py (upstream rnndb
   headers); the verifier unit test (tests/host/nv30_verify_test.c) runs with
   ASan/UBSan; the nv2d platform glue (nv2d/nouveau61_platform.c) compiles
   with the kernel flags and every nv61_* it calls is exported by the
   combined object; the nvkm test now also renders a triangle through the
   channel nvkm created (tests/host/nv30_gr3d_model.h behind the model's
   PGRAPH).
5. Round 7 (--mesa): the unmodified Mesa 21.3.9 nv30 driver in a -m32 build of
   the Gallium module (softpipe + nv30) drives GL on the real units of every
   chip (tests/host/nv30_mesa_client.c), MAP/UNMAP through the layer's MAP with
   the D2 amendment (VRAM through BAR1, write-combined), PRESENT through the
   object's kernel view."""
from pathlib import Path
import hashlib
import importlib.util
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = Path(__file__).resolve().parents[2]
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
PORT = ROOT / 'src/kernel/drivers/video/nv2d/nouveau61'
VENDORED = ('linux-nouveau-6.1.100', 'libdrm-2.4.110', 'xf86-video-nouveau-1.0.1')   # round 8: one libdrm tree
ALLOWED_UNDEFINED = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', 'strcmp', 'strncmp',
                     '__stack_chk_fail', '__stack_chk_guard'}


def compile_all(commands):
    """Run compile commands, NV30_JOBS at a time (default 4); the first
    failure is raised."""
    jobs = int(os.environ.get('NV30_JOBS', '4'))
    with ThreadPoolExecutor(max(1, jobs)) as pool:
        for r in pool.map(lambda cmd: subprocess.run(cmd), commands):
            if r.returncode:
                raise subprocess.CalledProcessError(r.returncode, r.args)


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def check_hashes():
    for name in VENDORED:
        base = ROOT / 'third_party' / name
        count = 0
        for line in filter(None, (base / 'SHA256SUMS').read_text().split('\n')):
            digest, rel = line.split(None, 1)
            assert hashlib.sha256((base / rel).read_bytes()).hexdigest() == digest, f'{name}/{rel}'
            count += 1
        for required in ('NOTICE.txt', 'UPSTREAM.json', 'PATCHES.md'):
            assert (base / required).is_file(), f'{name}/{required} missing'
        print(f'{name}: {count} vendored files match their recorded hashes (no upstream change) PASS', flush=True)


LAYER = ROOT / 'src/kernel/drivers/video/linuxdrm'
LINUXDRM = ROOT / 'third_party/linux-drm-6.1.100'
KERNEL_UNDEFINED = ALLOWED_UNDEFINED | {'__udivdi3', '__umoddi3', '__divdi3', '__moddi3'}


def kernel_object():
    """Round 4: the units of the whole module (nvkm, nvif, the nouveau DRM
    units, the glue; round 7: i2c-algo-bit is the layer's) with the kernel's flags, linked
    against the shared layer's combined object (combine_module): the module
    defines no layer name, its references to the layer take the linuxdrm__
    namespace, it exports only nv61_*, and what stays undefined is the
    layer's seam or the kernel's string/division/stack-protector helpers."""
    recipe = load('nv61_recipe', PORT / 'build.py')
    layer = load('linuxdrm_recipe', LAYER / 'build.py')
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    kflags = load('bk', ROOT / 'scripts/build_kernel.py').CFLAGS
    out = ROOT / 'build/host/nv30-port-i686'
    out.mkdir(parents=True, exist_ok=True)
    lobjs = [out / ('layer_' + layer.unit_name(c) + '.o') for c in layer.sources()]
    compile_all([['clang', *kflags, *layer.flags(c), *layer.includes(), '-c', str(c), '-o', str(o)]
                 for c, o in zip(layer.sources(), lobjs)])
    lib = layer.combine(lambda cmd: subprocess.run(cmd, check=True), lobjs, out / 'linuxdrm.o')
    symbols = combine.library_symbols(lib)
    objs = [out / (str(c.relative_to(ROOT)).replace('/', '_') + '.o') for c in recipe.sources()]
    compile_all([['clang', *kflags, *recipe.flags(c), *recipe.includes(), '-c', str(c), '-o', str(o)]
                 for c, o in zip(recipe.sources(), objs)])
    combined = recipe.combine(lambda cmd: subprocess.run(cmd, check=True), objs, out / 'nouveau61.o', symbols)
    exported = combine.defined_globals(combined)
    undefined = combine.undefined(combined)
    assert exported and all(n.startswith('nv61_') for n in exported), exported
    layer_refs = [n for n in undefined if n.startswith('linuxdrm__')]
    seam = [n for n in undefined if n.startswith('linuxdrm_') and not n.startswith('linuxdrm__')]
    other = sorted(set(undefined) - set(layer_refs) - set(seam))
    assert set(other) <= KERNEL_UNDEFINED, sorted(set(other) - KERNEL_UNDEFINED)
    assert all(n[len('linuxdrm__'):] in set(symbols) for n in layer_refs)
    linked = out / 'linked.o'
    subprocess.run(['ld.lld', '-m', 'elf_i386', '-r', '-o', str(linked), str(lib), str(combined)], check=True)
    leftover = set(combine.undefined(linked)) - KERNEL_UNDEFINED
    assert not leftover, sorted(leftover)
    print(f'i686 kernel object: {len(objs)} units ({len(recipe.upstream())} upstream: '
          f'{len(recipe.upstream()) - len(recipe.PATCHES)} byte-identical, {len(recipe.PATCHES)} with the listed '
          f'changes of PATCHES.md; incl. the {len(recipe.DRM_UNITS)} nouveau DRM units) linked against the layer '
          f'({len(layer_refs)} references in the '
          f'linuxdrm__ namespace, seam {seam}), exports {len(exported)} nv61_* symbols, needs only {other} PASS',
          flush=True)
    # The owner's platform glue against the combined object.
    glue = out / 'nv2d_nouveau61_platform.o'
    subprocess.run(['clang', *kflags, '-I', str(ROOT / 'src/kernel/include'),
                    '-c', str(PORT.parent / 'nouveau61_platform.c'), '-o', str(glue)], check=True)
    wanted = combine.undefined(glue)
    calls = [n for n in wanted if n.startswith('nv61_')]
    assert calls and set(calls) <= set(exported), sorted(set(calls) - set(exported))
    print(f'nv2d/nouveau61_platform.c: kernel flags, calls {len(calls)} nv61_* entry points, all exported PASS', flush=True)
    # Round 7: the kernel build's own stage (scripts/build_kernel.py
    # stage_nouveau61, the object NOUVEAU61_LINK links) against the same layer
    # library: every import is the layer's (namespaced or seam), the kernel
    # libc or a listed kernel name; exports only nv61_*/nv2d_nv61_*; no large
    # static beyond the listed ones; no FPU/SIMD instruction.
    bk = load('bk_stage', ROOT / 'scripts/build_kernel.py')
    st = bk.stage_nouveau61(out / 'stage', library=(lib, symbols), jobs=int(os.environ.get('NV30_JOBS', '4')))
    assert st['exported'] and not st['unexpected_large'], (st['exported'][:8], st['unexpected_large'])
    seam = set(combine.defined_globals(lib))      # the layer library's own (non-namespaced) names
    kernel_names = sorted(n for n in st['undefined'] if not n.startswith('linuxdrm__') and n not in seam and
                          n not in bk.KERNEL_LIBC)
    assert set(kernel_names) == bk.NOUVEAU61_OWNER_KERNEL_IMPORTS, \
        sorted(set(kernel_names) ^ bk.NOUVEAU61_OWNER_KERNEL_IMPORTS)
    print(f'scripts/build_kernel.py stage_nouveau61: {len(st["objects"])} units + nv2d platform glue staged against '
          f'the layer library, exports {st["exported"]}, imports {len(kernel_names)} listed kernel names, '
          f'text/data/bss {st["sizes"]}, large statics {st["large"]}, no FPU/SIMD; NOUVEAU61_LINK={bk.NOUVEAU61_LINK} '
          f'PASS', flush=True)


def upstream_san(source):
    """Linux units run without UBSan's alignment and shift-base checks, as
    Linux builds them on x86 (lib/Kconfig.ubsan UBSAN_ALIGNMENT off with
    HAVE_EFFICIENT_UNALIGNED_ACCESS; GNU C defines left shifts into the sign
    bit, gcc.gnu.org/onlinedocs/gcc/Integers-implementation.html). The glue
    and the tests keep both."""
    src = Path(source)
    third = ROOT / 'third_party'
    return ['-fno-sanitize=alignment,shift-base'] if third in src.parents else []


def link_flags(common):
    out, skip = [], False
    for f in common:
        if skip:
            skip = False
            continue
        if f == '-mllvm':
            skip = True
            continue
        out.append(f)
    return out


def host_build(san, out):
    """-m32 (the kernel's ILP32 layout, 32-bit user addresses): the layer,
    the whole module plus the test's Linux-side helpers (one combine_module
    object exporting nv61_* and nv30t_*), and the host test."""
    recipe = load('nv61_recipe', PORT / 'build.py')
    layer = load('linuxdrm_recipe', LAYER / 'build.py')
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-m32', '-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    if 'address' in san:
        # ld -r + objcopy (the namespace link) drop ASan's section-based
        # global registration (test_linuxdrm.py host_build).
        common += ['-mllvm', '-asan-globals-live-support=0']
    linux_side = ['-ffreestanding', '-Wall', '-Werror', '-Wno-unused-parameter']
    linker = ('ld.lld', '-m', 'elf_i386')
    lobjs = [out / ('layer_' + layer.unit_name(c) + '.o') for c in layer.sources()]
    compile_all([['clang', *common, *linux_side, *layer.flags(c), *upstream_san(c), *layer.includes(),
                  '-c', str(c), '-o', str(o)] for c, o in zip(layer.sources(), lobjs)])
    lib = out / 'linuxdrm.o'
    combine.combine_library(lambda cmd: subprocess.run(cmd, check=True), lobjs, lib, layer.SEAM, linker)
    symbols = combine.library_symbols(lib)
    helper = ROOT / 'tests/host/nv30_port_linux.c'
    units = recipe.sources() + [helper]
    objs = [out / (str(c.relative_to(ROOT)).replace('/', '_') + '.o') for c in units]
    compile_all([['clang', *common, *linux_side, *recipe.flags(c), *upstream_san(c), *recipe.includes(),
                  '-c', str(c), '-o', str(o)] for c, o in zip(units, objs)])
    module = combine.combine_module(lambda cmd: subprocess.run(cmd, check=True), objs, out / 'nouveau61.o',
                                    ('nv61_*', 'nv30t_*'), symbols, linker)
    # Round 5 (directive item 2): libdrm 2.4.110's libdrm_nouveau compiled
    # unchanged with the gpuplat recipe's flags, defines and forced include
    # (sdk/gallium/build.py LIBDRM_NOUVEAU, drm_platform.h), fx-gpuplat's
    # libdrm personality (sdk/gallium/libdrm.c) and the client, all -m32 with
    # the test's sanitizers: the user side of the same process.
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    spec = gallium.LIBDRM_NOUVEAU
    user = []
    # Meson always compiles with large-file support (-D_FILE_OFFSET_BITS=64,
    # mesonbuild compilers' always-on LFS); libdrm_macros.h:76-80 asserts a
    # 64-bit off_t, which a -m32 build has only with it.
    lfs = ['-D_FILE_OFFSET_BITS=64']
    lib_flags = [f for f in spec['flags'] if f not in ('-O2', '-fPIC')] + lfs
    lib_inc = [a for d in spec['includes'] for a in ('-I', str(d))]
    for src in spec['sources']:
        obj = out / ('libdrm_' + src.replace('/', '_') + '.o')
        # the gpuplat recipe's sanitizer exemptions for these units
        # (build.py SANITIZE: function,shift,pointer-overflow; libdrm_nouveau_
        # commands: nonnull-attribute): pushbuf.c:655 compares push->cur +
        # dwords while cur is still NULL, nouveau.c:277 copies 0 bytes from NULL.
        subprocess.run(['clang', *common, *lib_flags, '-fno-sanitize=function,shift,pointer-overflow',
                        '-fno-sanitize=nonnull-attribute', *spec['defines'],
                        '-include', str(ROOT / 'sdk/gallium/drm_platform.h'), *lib_inc, '-c',
                        str(gallium.LIBDRM_NV / src), '-o', str(obj)], check=True)
        user.append(obj)
    personality_inc = ['-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'),
                       '-I', str(ROOT / 'third_party/libdrm-headers')]
    obj = out / 'gallium_libdrm.o'
    subprocess.run(['clang', *common, *lfs, '-std=gnu11', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror',
                    *personality_inc, '-c', str(ROOT / 'sdk/gallium/libdrm.c'), '-o', str(obj)], check=True)
    user.append(obj)
    obj = out / 'nv30_libdrm_client.o'
    subprocess.run(['clang', *common, *lfs, '-std=gnu11', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror',
                    *personality_inc, '-I', str(gallium.LIBDRM_NV / 'nouveau'), '-I', str(gallium.LIBDRM_NV / 'include/drm'),
                    '-I', str(ROOT / 'tests/host'), '-c', str(ROOT / 'tests/host/nv30_libdrm_client.c'),
                    '-o', str(obj)], check=True)
    user.append(obj)
    test = out / 'nv30_port_test.o'
    subprocess.run(['clang', *common, '-std=gnu11', '-D__user=', '-Wall', '-Wextra', '-Werror', '-I', str(PORT),
                    '-I', str(LAYER), '-I', str(ROOT / 'tests/host'),
                    '-I', str(ROOT / 'third_party/libdrm-2.4.110/include/drm'),
                    '-I', str(ROOT / 'third_party/libdrm-headers'),
                    '-c', str(ROOT / 'tests/host/nv30_port_test.c'), '-o', str(test)], check=True)
    binary = out / 'nv30_port_test'
    subprocess.run(['clang', *link_flags(common), str(test), *map(str, user), str(module), str(lib), '-lm',
                    '-pthread', '-o', str(binary)], check=True)
    # what module_mutants needs to relink the module with one glue unit changed
    link = dict(recipe=recipe, combine=combine, common=common, linux_side=linux_side, linker=linker, units=units,
                objs=objs, lib=lib, symbols=symbols, test=test, user=user)
    return binary, link


# Round 7 (directive: Mesa nv30 on the real nouveau units): the Gallium
# module -m32 in the module test's process. The layer's transport names
# user memory by 32-bit address (fx-gpuplat 7.6), so the 64-bit host module
# of test_gallium_nv30.py cannot reach the real units; this is the same
# manifest, the same sanitizer tier and the same glue, compiled -m32 with
# what meson would answer for a 32-bit x86 host instead of the oracle's
# x86-64 values (no x86-64 assembly, no SSE4.1 streaming loads, no
# __int128), and only softpipe and the nv30 family (CG_MODULE_FAMILY_NV30,
# the D1 module shape of profiles.py): the r300 and svga families stay out.
HOST64_ONLY = {'-DUSE_X86_64_ASM', '-DUSE_SSE41', '-DHAVE_UINT128'}
MESA32_OMITTED = {'libmesa_sse41', 'libr300', 'libradeonwinsys', 'libsvga', 'libsvgadrm', 'libdrm_radeon'}
MESA32_GLUE_OMITTED = {'r300.c', 'svga.c', 'svga_transfer.c'}


def gallium32(out):
    """The -m32 ASan/UBSan Gallium module (softpipe + nv30) as a shared
    object exporting cm_*; returns its path."""
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    folder = (out / 'gallium32').resolve()
    folder.mkdir(parents=True, exist_ok=True)
    m = gallium.manifest()
    gallium.generate(folder, m)

    def m32(cmd):
        cmd = [a for a in cmd if a not in HOST64_ONLY]
        return [cmd[0], '-m32'] + cmd[1:]

    jobs = [(lib, obj, m32(cmd), path) for lib, obj, cmd, path in gallium.unit_commands(folder, sanitize=True, m=m)
            if lib not in MESA32_OMITTED and not str(path).endswith('.S')]
    # libdrm_nouveau: libdrm_macros.h:76-80 needs a 64-bit off_t (meson's always-on LFS).
    jobs = [(lib, obj, cmd + ['-D_FILE_OFFSET_BITS=64'] if lib == 'libdrm_nouveau' else cmd, path)
            for lib, obj, cmd, path in jobs]
    glue_sources = [g for g in gallium.GLUE if g not in MESA32_GLUE_OMITTED]
    for src in glue_sources:
        obj, cmd = gallium.glue_command(folder, src, True, m)
        cmd = m32(cmd)
        if src == 'families.c':
            cmd.insert(2, '-DCG_MODULE_FAMILY_NV30')
        jobs.append(('glue', obj, cmd, gallium.HERE / src))
    with ThreadPoolExecutor(max(1, int(os.environ.get('NV30_JOBS', '4')))) as pool:
        rebuilt = sum(pool.map(gallium._compile, jobs))
    by_lib = {}
    for lib, obj, _, _ in jobs:
        by_lib.setdefault(lib, []).append(obj)
    libdir = folder / 'lib'
    for lib, objs in by_lib.items():
        target = libdir / (('libciuki-gallium-glue' if lib == 'glue' else lib) + '.a')
        if rebuilt or not target.exists():
            gallium._archive(target, objs)
    exports = folder / 'exports.map'
    exports.write_text('{\n  global:\n    cm_*;\n  local:\n    cm_drivers;\n    cm_device_staging;\n    *;\n};\n')
    module = folder / 'libciuki-gallium32.so'
    libs = [libdir / (lib + '.a') for lib in gallium.LANE_LINK + gallium.LINK_ORDER if lib in by_lib]
    subprocess.run(['clang++', '-m32', '-shared', '-o', str(module), '-Wl,--version-script=' + str(exports),
                    '-Wl,--gc-sections', '-Wl,--whole-archive', str(libdir / 'libciuki-gallium-glue.a'),
                    '-Wl,--no-whole-archive', '-Wl,--start-group', *map(str, libs), '-Wl,--end-group', '-lm',
                    '-pthread', '-ldl', '-fsanitize=address,undefined'], check=True)
    print(f'Gallium module -m32 (softpipe + nv30, ASan/UBSan): {len(jobs) - len(glue_sources)} upstream units + '
          f'{len(glue_sources)} glue units ({rebuilt} compiled) -> {module.relative_to(ROOT)}', flush=True)
    return module


def mesa_tier(link, out):
    """Round 7: the module test rebuilt with -DNV30_MESA (its mesa_frame
    section per chip, tests/host/nv30_mesa_client.c) and linked with the -m32
    Gallium module; run on both chip sets. Returns nothing; raises on failure."""
    module32 = gallium32(out)
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    common = link['common']
    inc = ['-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'tests/host')]
    client = out / 'nv30_mesa_client.o'
    subprocess.run(['clang', *common, '-std=gnu11', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror', *inc,
                    '-isystem', str(gallium.MESA / 'include'), '-c', str(ROOT / 'tests/host/nv30_mesa_client.c'),
                    '-o', str(client)], check=True)
    test = out / 'nv30_port_test_mesa.o'
    subprocess.run(['clang', *common, '-std=gnu11', '-D__user=', '-DNV30_MESA', '-Wall', '-Wextra', '-Werror',
                    '-I', str(PORT), '-I', str(LAYER), *inc,
                    '-I', str(ROOT / 'third_party/libdrm-2.4.110/include/drm'),
                    '-I', str(ROOT / 'third_party/libdrm-headers'),
                    '-c', str(ROOT / 'tests/host/nv30_port_test.c'), '-o', str(test)], check=True)
    binary = out / 'nv30_port_test_mesa'
    subprocess.run(['clang', *link_flags(common), str(test), str(client), *map(str, link['user']),
                    str(out / 'nouveau61.o'), str(link['lib']), str(module32), '-Wl,-rpath,' + str(module32.parent),
                    '-lm', '-pthread', '-o', str(binary)], check=True)
    env = dict(ENV)
    for key in ('GALLIUM_DRIVER', 'NOUVEAU_LIBDRM_DEBUG', 'NV30_MAX_MSAA', 'NOUVEAU_LIBDRM_VRAM_LIMIT_PERCENT',
                'NOUVEAU_LIBDRM_GART_LIMIT_PERCENT', 'NOUVEAU_SVM', 'NOUVEAU_MESA_DEBUG', 'NV30_CHIP_SET'):
        env.pop(key, None)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=env)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(env, NV30_CHIP_SET='g7x'))


def check_listed_changes():
    """Round 4: every listed change of PATCHES.md applies exactly to the
    vendored unit whose upstream SHA-256 the table records and gives the
    patched SHA-256 it records; no other unit is patched."""
    recipe = load('nv61_recipe', PORT / 'build.py')
    rows = {}
    for line in (ROOT / 'third_party/linux-nouveau-6.1.100/PATCHES.md').read_text().splitlines():
        cells = [c.strip().strip('`') for c in line.split('|')[1:-1]]
        if len(cells) >= 5 and cells[0].isdigit():
            rows[cells[1]] = cells[2:5]
    units = {'drivers/gpu/drm/nouveau/' + u: (u, patch) for u, patch in recipe.PATCHES.items()}
    assert set(rows) == set(units), (sorted(rows), sorted(units))
    for path, (unit, patch) in units.items():
        listed_patch, up, patched = rows[path]
        assert listed_patch == patch, (path, listed_patch, patch)
        src = (recipe.NOUVEAU / unit).read_bytes()
        assert hashlib.sha256(src).hexdigest() == up, f'{path}: upstream hash'
        text = recipe.apply_patch(src.decode(), (PORT / 'patches' / patch).read_text())
        assert hashlib.sha256(text.encode()).hexdigest() == patched, f'{path}: patched hash'
    print(f'PATCHES.md: {len(units)} listed changes apply exactly and give their recorded hashes PASS', flush=True)


def check_methods():
    subprocess.run([sys.executable, '-B', str(PORT / 'gen_methods.py'), '--check'], check=True, cwd=ROOT,
                   capture_output=True)
    print('methods.h: identical to gen_methods.py output from the Mesa 21.3.9 rnndb headers PASS', flush=True)


# Round 5: mutants of the index copies (round-4 lead decision 3, second
# half; design section 17.1) and of the program copies. Each takes one
# safeguard out of a scratch copy of the source; the test that covers it
# must fail, with the named check in its output. The vendored and glue
# sources are never touched.
VERIFIER_MUTANTS = (
    ('IDXBUF_OFFSET not rewritten to the area', 'rd->rewrite(rd->ctx, c->range, c->word, (uint32_t)address)', '0',
     'own index (a)'),
    ('indices not copied into the area', 'own && c->rd->idx_copy(c->rd->ctx, c->idx_pos + n * isz, idx, k * isz)',
     '0', 'own index (a)'),
    ('batch START not rebased to the copy', '(data & 0xff000000u) | (c->idx_pos / isz)', 'data', 'own index (b)'),
    ('area not refilled from its start per burst', 'c->idx_pos = 0;\n', '\n', 'own index (b)'),
    ('no reach check at the batch', '!c->s->idxfmt || !area_slot(c, adomain, c->s->idxsel)', '0',
     "out of the GPU's reach"),
    ('no area bound', '(uint64_t)c->idx_pos + (uint64_t)count * isz > abytes || ', '', 'larger than'),
    ('batch before any IDXBUF_OFFSET of the channel', 'if (!c->s->idxown)', 'if (0)', 'without an IDXBUF_OFFSET'),
)
MODULE_MUTANTS = (
    ('vpush.c', 'vpush.c without index copies: the GPU fetches the client\'s index buffer',
     'own_begin, own_append, own_end, idx_area, rewrite,\n                                      idx_copy}',
     'own_begin, own_append, own_end, NULL, NULL,\n                                      NULL}', 'indexed frame'),
    ('vpush.c', 'vpush.c without program copies: the GPU fetches the client\'s fragment program',
     'own_begin, own_append, own_end, idx_area', 'NULL, NULL, NULL, idx_area', 'FP_ACTIVE_PROGRAM'),
    ('vpush.c', 'listed change 4 hook ignored at NVIF NEW: libdrm\'s 3D object unknown to the verifier',
     'vusifs[i] = (struct vusif){key, chan, handle, oclass};', '(void)i;', 'libdrm indexed triangle'),
    ('vpush.c', 'listed change 4 hook ignored at NVIF DEL: the freed 3D object stays bound',
     'nv61_vfy_remove(vc->vfy, vusifs[i].handle);', '(void)vc;', 'libdrm refusals'),
    ('device.c', 'no idle of the kernel channel at the end of the bind: the restore\'s teardown executes SET_OBJECT '
     'of a destroyed M2MF object', 'ret = linuxdrm_call(kernel_idle, nv);', 'ret = 0;', 'DOS hand-off'),
)


def mutate(source, old, new, target):
    text = Path(source).read_text()
    assert text.count(old) == 1, (source, old)
    target.write_text(text.replace(old, new))
    return target


def verifier_mutants(san, out):
    folder = out / 'mutants'
    folder.mkdir(parents=True, exist_ok=True)
    for n, (what, old, new, expect) in enumerate(VERIFIER_MUTANTS):
        src = mutate(PORT / 'verify.c', old, new, folder / f'verify_m{n}.c')
        binary = folder / f'nv30_verify_m{n}'
        subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-I', str(PORT),
                        str(ROOT / 'tests/host/nv30_verify_test.c'), str(src), '-o', str(binary)], check=True)
        r = subprocess.run([str(binary)], cwd=ROOT, env=ENV, capture_output=True, text=True)
        assert r.returncode != 0 and expect in r.stdout + r.stderr, (what, r.returncode, (r.stdout + r.stderr)[-400:])
        print(f'verifier mutant {n} ({what}): caught by "{expect}" PASS', flush=True)


def module_mutants(link, out):
    folder = out / 'mutants'
    folder.mkdir(parents=True, exist_ok=True)
    recipe = link['recipe']
    for n, (unit, what, old, new, expect) in enumerate(MODULE_MUTANTS):
        glue = PORT / unit
        index = [i for i, u in enumerate(link['units']) if Path(u) == glue]
        assert len(index) == 1, unit
        src = mutate(glue, old, new, folder / f'{glue.stem}_m{n}.c')
        obj = folder / f'{glue.stem}_m{n}.o'
        subprocess.run(['clang', *link['common'], *link['linux_side'], *recipe.flags(glue), *recipe.includes(),
                        '-c', str(src), '-o', str(obj)], check=True)
        objs = list(link['objs'])
        objs[index[0]] = obj
        module = link['combine'].combine_module(lambda cmd: subprocess.run(cmd, check=True), objs,
                                                folder / f'nouveau61_m{n}.o', ('nv61_*', 'nv30t_*'),
                                                link['symbols'], link['linker'])
        binary = folder / f'nv30_port_m{n}'
        subprocess.run(['clang', *link_flags(link['common']), str(link['test']), *map(str, link['user']), str(module),
                        str(link['lib']), '-lm', '-pthread', '-o', str(binary)], check=True)
        r = subprocess.run([str(binary)], cwd=ROOT, env=dict(ENV, NV30_MUTANT_RUN='1'), capture_output=True,
                           text=True)
        fails = [l for l in r.stdout.splitlines() if l.startswith('FAIL') and expect in l]
        assert r.returncode != 0 and fails, (what, r.returncode, r.stdout[-600:])
        print(f'module mutant {n} ({what}): caught, {len(fails)} failing checks, first: {fails[0][:160]} PASS',
              flush=True)


def verifier_test(san, out):
    out.mkdir(parents=True, exist_ok=True)
    binary = out / 'nv30_verify_test'
    subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san,
                    '-fno-sanitize-recover=undefined', '-I', str(PORT), str(ROOT / 'tests/host/nv30_verify_test.c'),
                    str(PORT / 'verify.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=ENV)


def main():
    ubsan = '--ubsan' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('nv30-port-ubsan' if ubsan else 'nv30-port-sanitize')
    check_hashes()
    check_listed_changes()
    check_methods()
    verifier_test(san, out)
    verifier_mutants(san, out)
    if not ubsan and '--no-kernel' not in sys.argv:
        kernel_object()
    binary, link = host_build(san, out)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=ENV)
    # Round 6: the GeForce 7 / NV44A models in a second process, i.e. a
    # second boot: the layer's per-boot record budget (linuxdrm port.h
    # LDRM_RECORDS, 512) is the production rate limit and is not reset.
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(ENV, NV30_CHIP_SET='g7x'))
    if '--no-mutants' not in sys.argv:
        module_mutants(link, out)
    if '--mesa' in sys.argv and not ubsan:
        mesa_tier(link, out)


main()
