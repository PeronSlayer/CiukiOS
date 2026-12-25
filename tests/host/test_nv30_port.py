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
import threading
from concurrent.futures import ThreadPoolExecutor

ROOT = Path(__file__).resolve().parents[2]
ENV = dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'))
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


def check_link_records(link):
    """Round 9 (lead decision: the nouveau 6.1.100 rows in the About credits
    come with the link switch): with NOUVEAU61_LINK the About rows of
    NOUVEAU61_CREDITS are in docs/credits.md (System, Status image) and
    apps/desktop/credits.inc, and the image carries NOUVEAU61_NOTICES; without
    it none of them, and the retained-source inventory names the switch.
    `link` is the switch value checked (the self-test flips it); the
    findings are returned."""
    import re
    bk = load('bk_records', ROOT / 'scripts/build_kernel.py')
    image = load('image_records', ROOT / 'scripts/build_image.py')
    credits_md = (ROOT / 'docs/credits.md').read_text()
    inc = (ROOT / 'apps/desktop/credits.inc').read_text()
    rows_md = re.findall(r'^\| ([^|]+?) \| ([^|]+?) \| ([^|]+?) \| [^|]+ \| ([^|]+?) \|$', credits_md, re.M)
    rows_inc = re.findall(r'^CREDIT\(0, "([^"]*)", "([^"]*)", "([^"]*)"\)$', inc, re.M)
    notices = image.desktop_license_payloads(link)
    problems = []
    for row in bk.NOUVEAU_DDX_CREDITS:
        if tuple(row) not in rows_inc or not any((n,v,l,st)==(*row,'image') for n,v,l,st in rows_md):
            problems.append(f'common NVIDIA DDX About row {row[0]!r} missing')
    for name,source in bk.NOUVEAU_DDX_NOTICES.items():
        if notices.get(f'/system/licenses/{name}') != ROOT/source:
            problems.append(f'common NVIDIA DDX notice {name} missing')
    for row in bk.NOUVEAU61_CREDITS:
        in_md = any((n, v, l, st) == (*row, 'image') for n, v, l, st in rows_md)
        in_inc = tuple(row) in rows_inc
        if link and not (in_md and in_inc):
            problems.append(f'NOUVEAU61_LINK on: About row {row[0]!r} missing (docs/credits.md {in_md}, '
                            f'credits.inc {in_inc})')
        if not link and (in_inc or any(n == row[0] for n, *_ in rows_md)):
            problems.append(f'NOUVEAU61_LINK off: About row {row[0]!r} present')
    for name, source in bk.NOUVEAU61_NOTICES.items():
        assert (ROOT / source).is_file(), source
        shipped = notices.get(f'/system/licenses/{name}') == ROOT / source
        if shipped != bool(link):
            problems.append(f'notice {name}: shipped {shipped}, NOUVEAU61_LINK {link}')
    if not link and 'NOUVEAU61_LINK' not in credits_md:
        problems.append('docs/credits.md: the retained-source inventory does not name NOUVEAU61_LINK')
    return problems


def check_link_switch_records():
    bk = load('bk_records', ROOT / 'scripts/build_kernel.py')
    # Owner decision 2026-11-25: lift only when X.Org nouveau DDX
    # accelerated 2D lands alongside NV30/NV40/G7x 3D, not on field evidence.
    assert bk.NOUVEAU61_LINK is True, 'accelerated nouveau DDX is integrated in NVIDIA.CKM'
    problems = check_link_records(bk.NOUVEAU61_LINK)
    assert not problems, problems
    # the switch flipped without its About rows: each row is reported (the
    # notices follow the switch in build_image.py by themselves: both values
    # were checked above and below)
    caught = check_link_records(not bk.NOUVEAU61_LINK)
    assert len(caught) == len(bk.NOUVEAU61_CREDITS) and all('About row' in c for c in caught), caught
    print(f'NOUVEAU61_LINK={bk.NOUVEAU61_LINK}: About rows {len(bk.NOUVEAU61_CREDITS)} and image notices '
          f'{len(bk.NOUVEAU61_NOTICES)} follow the switch; the flipped switch without its rows is caught '
          f'({len(caught)} finding) PASS', flush=True)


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
    by_source = dict(zip(recipe.sources(), objs))
    lvds = {'nouveau_acpi_edid', 'ciuki_nv61_acpi_lid_open'}
    assert lvds <= set(combine.undefined(by_source[recipe.patched('nouveau_connector.c')]))
    assert lvds <= set(combine.defined_globals(by_source[PORT / 'acpi.c']))
    assert 'ciuki_nv61_system_supplied' in combine.undefined(by_source[recipe.NOUVEAU / 'nvkm/subdev/clk/base.c'])
    assert 'ciuki_nv61_system_supplied' in combine.defined_globals(by_source[PORT / 'acpi.c'])
    print('original NV61 LVDS connector imports typed owner EDID/lid services (no compiled-out fallback) PASS', flush=True)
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
    display_stage(recipe, combine, kflags, out, objs, symbols)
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
    nvidia_family_object(out, lib, symbols, st['staged'])


def nvidia_family_object(out, lib, symbols, staged):
    """Production NVIDIA.CKM, including both DRM generations and the DDX.

    This is a host link/loader gate; it builds neither VMM nor an image.
    The common linker checks duplicate globals before localization, imports,
    relocations, per-module sizes, FPU/SIMD and the kernel module band.
    """
    bk=load('bk_nvidia_family',ROOT/'scripts/build_kernel.py')
    recipe=load('nv33_family_recipe',PORT.parent/'mesa/build.py')
    folder=out/'nvidia-family'; folder.mkdir(parents=True,exist_ok=True)
    objects=[]
    for source in recipe.sources():
        obj=folder/('nv33_'+source.stem+'.o'); objects.append(obj)
        subprocess.run(['clang',*bk.CFLAGS,*recipe.flags(source),*recipe.includes(),'-c',source,'-o',obj],check=True)
    nv33=recipe.combine(lambda cmd:subprocess.run(cmd,check=True),objects,folder/'nouveau33.o')
    spec=next(m for m in bk.MODULES if m['name']=='NVIDIA.CKM')
    ident={'id':'host-gate','hex':'00000000','version':'host','full':'host',
           'epoch':0,'number':0,'dirty':0}
    result=bk.build_modules(folder,folder/'obj',ident,modules=[spec],
        prebuilt={'nouveau_drm':nv33,'nouveau61':staged},linuxdrm=(lib,symbols))
    print('NVIDIA.CKM production family: both DRM generations + complete DDX, '
          'one imported server/layer, canonical linker/metadata/band/no-FPU gates PASS',flush=True)
    return result


# Round 9 (design 21.5): the references of the display units (build.py
# DISPLAY, linked since the bring-up's first step) that neither the module's
# upstream units, the layer nor the kernel define: excluded.c's and
# excluded_drm.c's recorded refusals and no-ops, each with the upstream line
# that keeps it unreachable on NV30-NV4x.
DISPLAY_SEAMS = {
    # NV50+ display and DisplayPort (dispnv50/, nouveau_dp.c, nvkm disp/dp.c
    # and the layer's absent display/drm_dp_helper.c, drm_dp_mst_topology.c)
    'nv50_display_create': 'nouveau_display.c:711-716: the NV04_DISP class (rootnv04) takes nv04_display_create',
    'nv50_disp_root_mthd_': 'nvkm/engine/disp/udisp.c:60-61: card_type >= NV_50 only',
    'nvkm_dp_new': 'nvkm/engine/disp/base.c:268-269: DCB_OUTPUT_DP entries (DCB 4.0, NV50+) only',
    'nvkm_dp_disable': 'nvkm/engine/disp/outp.c:267: a DP output, never created (nvkm_dp_new refused)',
    'nouveau_dp_detect': 'nouveau_connector.c:426: a DP encoder only',
    'nouveau_dp_irq': 'nouveau_connector.c:1194: a DP connector IRQ event only',
    'nv50_dp_mode_valid': 'nouveau_connector.c:1085: DCB_OUTPUT_DP only',
    'nv50_has_mst': 'nouveau_connector.c:1120: after a DP encoder check (short circuit)',
    'drm_dp_mst_root_conn_atomic_check': 'nouveau_connector.c:1123: DP MST only (pre-NV50 is not atomic, disp.c:236-237)',
    'drm_dp_aux_init': 'nouveau_connector.c:1388: DisplayPort/eDP connectors only',
    'drm_dp_aux_register': 'nouveau_connector.c:917: DisplayPort/eDP connectors only',
    'drm_dp_aux_unregister': 'nouveau_connector.c:933: DisplayPort/eDP connectors only',
    # fbdev emulation stays off (build.py DISPLAY_OWNER): no-ops beside
    # nouveau_fbcon_init/fini/set_suspend.
    'nouveau_fbcon_output_poll_changed': 'nouveau_fbcon.c:497-498: upstream returns at once without an fbdev helper',
    'nouveau_fbcon_accel_save_disable': 'dispnv04/crtc.c:920-921: mode_set_base_atomic, an fb_helper debug path',
    'nouveau_fbcon_accel_restore': 'dispnv04/crtc.c:922-923: mode_set_base_atomic, an fb_helper debug path',
    # fx-nvops final round: nouveau_hwmon.c is linked; its power input reads
    # the GF100+ current sensors (no iccsense in the NV30-NV6x chip tables)
    'nvkm_iccsense_read_all': 'nouveau_hwmon.c:246-252, 501-502: no power attribute without iccsense (base.c:1349)',
}
# The excluded.c/excluded_drm.c stubs of rounds 1-8 the display units
# replaced (the headless nouveau_display_create among them): none may come
# back beside the upstream definition. nouveau_bios_init/_takedown are the
# glue's wrappers of the renamed upstream pair (build.py BIOS_RENAMES).
DISPLAY_REPLACES = {'nouveau_display_create', 'nouveau_display_destroy', 'nouveau_display_init',
                    'nouveau_display_fini', 'nouveau_display_hpd_resume', 'nouveau_display_suspend',
                    'nouveau_display_resume', 'nouveau_display_dumb_create', 'nouveau_run_vbios_init',
                    'nv04_disp_new',
                    'nouveau_tv_disable', 'nouveau_ignorelid', 'nouveau_duallink', 'nouveau_hdmimhz',
                    # fx-nvops final round: nouveau_hwmon.c and nouveau_vga.c linked
                    'nouveau_hwmon_init', 'nouveau_hwmon_fini',
                    'nouveau_vga_init', 'nouveau_vga_fini', 'nouveau_vga_lastclose'}


def display_stage(recipe, combine, kflags, out, objs, symbols):
    """Round 9: the display units are linked (build.py DISPLAY): each
    DISPLAY_SEAMS name is defined by excluded.c/excluded_drm.c and by no
    upstream unit, no DISPLAY_REPLACES stub is left in the glue (each is
    defined by its upstream unit), and nouveau_bios.c defines the renamed
    pair. Independently compile the pristine I2C encoder drivers
    (DISPLAY_I2C) with the kernel's flags, resolve every reference against
    the module/layer/kernel, and require every original definition in the
    actual linked module (whose listed allocation guards are checked
    separately)."""
    module_defined = {}
    for o in objs:
        for n in combine.defined_globals(o):
            module_defined.setdefault(n, []).append(o.name)
    glue = {n for n, os_ in module_defined.items() if any('excluded' in o for o in os_)}
    missing = sorted(n for n in DISPLAY_SEAMS if n not in glue)
    assert not missing, missing
    twice = sorted(n for n, os_ in module_defined.items() if len(os_) > 1)
    assert not twice, twice
    stubs = sorted(DISPLAY_REPLACES & glue)
    assert not stubs, stubs
    absent = sorted(n for n in DISPLAY_REPLACES if n not in module_defined)
    assert not absent, absent
    renamed = set(recipe.BIOS_RENAMES.values())
    assert renamed <= set(module_defined) and not (renamed & glue), sorted(renamed - set(module_defined))
    folder = out / 'display'
    folder.mkdir(parents=True, exist_ok=True)
    sources = recipe.display_sources()
    dobjs = [folder / (recipe.unit_name(c) + '.o') for c in sources]
    compile_all([['clang', *kflags, *recipe.flags(c), *recipe.includes(), '-c', str(c), '-o', str(o)]
                 for c, o in zip(sources, dobjs)])
    defined_staged, wanted = set(), set()
    for o in dobjs:
        defined_staged |= set(combine.defined_globals(o))
        wanted |= set(combine.undefined(o))
    unresolved = sorted(n for n in wanted - defined_staged - set(module_defined) - set(symbols) - KERNEL_UNDEFINED)
    assert not unresolved, unresolved
    # These complete original encoder modules now link into the family.
    # Each staged definition must be present once in that actual module;
    # the module and shared-library duplicate checks run before localization.
    missing = sorted(defined_staged - set(module_defined))
    assert not missing, missing
    sizes = subprocess.run(['llvm-size', '-B', '-t', *map(str, dobjs)], capture_output=True, text=True,
                           check=True).stdout.splitlines()[-1].split()[:3]
    print(f'display link: the {len(recipe.DISPLAY)} display units of LATER[4] linked ({len(recipe.DISPLAY_OWNER)} '
          f'owner-kept: {sorted(recipe.DISPLAY_OWNER)}), their {len(DISPLAY_SEAMS)} NV50+/DP/fbcon references the '
          f'glue\'s recorded refusals and no-ops, the {len(DISPLAY_REPLACES)} stubs of rounds 1-8 gone, '
          f'nouveau_bios.c renamed ({sorted(renamed)}); pristine audit: {len(sources)} linked I2C encoder units compiled unchanged '
          f'with the kernel flags (text/data/bss {"/".join(sizes)}), {len(wanted)} references resolved by the module, '
          f'the layer and the kernel PASS', flush=True)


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


def host_build(san, out, ddx=False, ddx_lp64=False):
    """Canonical -m32 (ILP32) or explicit supplemental DDX LP64 model: the layer,
    the whole module plus the test's Linux-side helpers (one combine_module
    object exporting nv61_* and nv30t_*), and the host test."""
    recipe = load('nv61_recipe', PORT / 'build.py')
    layer = load('linuxdrm_recipe', LAYER / 'build.py')
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-m64' if ddx_lp64 else '-m32', '-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    if 'address' in san:
        # ld -r + objcopy (the namespace link) drop ASan's section-based
        # global registration (test_linuxdrm.py host_build).
        common += ['-mllvm', '-asan-globals-live-support=0']
    linux_side = ['-ffreestanding', '-Wall', '-Werror', '-Wno-unused-parameter']
    linker = ('ld.lld', '-m', 'elf_x86_64' if ddx_lp64 else 'elf_i386')
    lobjs = [out / ('layer_' + layer.unit_name(c) + '.o') for c in layer.sources()]
    compile_all([['clang', *common, *linux_side, *layer.flags(c), *upstream_san(c), *layer.includes(),
                  '-c', str(c), '-o', str(o)] for c, o in zip(layer.sources(), lobjs)])
    lib = out / 'linuxdrm.o'
    combine.combine_library(lambda cmd: subprocess.run(cmd, check=True), lobjs, lib, layer.SEAM, linker)
    symbols = combine.library_symbols(lib)
    helper = ROOT / 'tests/host/nv30_port_linux.c'
    units = recipe.sources() + [helper, ROOT / 'tests/host/nv61_i2c_test.c']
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
    if ddx:
        ddx_recipe=load('nouveau_ddx_recipe',ROOT/'src/kernel/drivers/video/nv2d/ddx/build.py')
        render=load('nv30_ddx_render',ROOT/'tests/host/xddx_render_host.py')
        ddx_objects=[]
        ddx_sources=[*ddx_recipe.sources(), ROOT/'tests/host/nv30_ddx_client.c']
        for i,source in enumerate(ddx_sources):
            obj=out/f'ddx_{i}.o';ddx_objects.append(obj)
            subprocess.run(['clang',*common,'-ffp-contract=off',*lfs,
                            '-fno-sanitize=function,shift,pointer-overflow,nonnull-attribute',
                            *ddx_recipe.flags(32768),*ddx_recipe.includes(False),
                            '-I',str(PORT),'-I',str(LAYER),'-I',str(ROOT/'tests/host'),
                            '-c',str(source),'-o',str(obj)],check=True)
        # fx-nvfslife: the screen's master is the server's KMS master
        # (N-DRIMASTER); only dri.c may reference the DRI1 master accessors.
        stray=ddx_recipe.dri1_master_references(ddx_objects)
        assert not stray, {str(ddx_sources[ddx_objects.index(Path(o))]):n for o,n in stray.items()}
        ddx_objects.extend(render.objects([*common,*lfs],out/'pixman'))
        render.unique(ddx_objects)
        # Link every definition before localization, then keep only the
        # native port interface. Its libdrm stays private beside Gallium's.
        obj=out/'nouveau_ddx.o'
        whole=obj.with_suffix('.whole.o')
        subprocess.run([*linker,'-r','-o',str(whole),*map(str,ddx_objects)],check=True)
        subprocess.run(['llvm-objcopy','--wildcard','--keep-global-symbol=nouveau_ddx_*',
                        '--keep-global-symbol=___asan_globals_registered',str(whole),str(obj)],check=True)
        whole.unlink()
        user.append(obj)
    obj = out / 'nv30_libdrm_client.o'
    subprocess.run(['clang', *common, *lfs, '-std=gnu11', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror',
                    *personality_inc, '-I', str(gallium.LIBDRM_NV / 'nouveau'), '-I', str(gallium.LIBDRM_NV / 'include/drm'),
                    '-I', str(ROOT / 'tests/host'), '-c', str(ROOT / 'tests/host/nv30_libdrm_client.c'),
                    '-o', str(obj)], check=True)
    user.append(obj)
    test = out / 'nv30_port_test.o'
    subprocess.run(['clang', *common, *(['-DNV30_DDX_LP64_MODEL'] if ddx_lp64 else []), '-std=gnu11', '-D__user=', '-Wall', '-Wextra', '-Werror', '-I', str(PORT),
                    '-I', str(LAYER), '-I', str(ROOT / 'tests/host'),
                    '-I', str(ROOT / 'third_party/libdrm-2.4.110/include/drm'),
                    '-I', str(ROOT / 'third_party/libdrm-headers'),
                    '-c', str(ROOT / 'tests/host/nv30_port_test.c'), '-o', str(test)], check=True)
    binary = out / 'nv30_port_test'
    subprocess.run(['clang', *link_flags(common), str(test), *map(str, user), str(module), str(lib), '-lm',
                    '-pthread', '-o', str(binary)], check=True)
    # LP64 DDX mode exercises the real GPU model without claiming ILP32 ABI
    # evidence. The canonical personality, Mesa and H1 gates remain i386.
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
    # PCX bridges retain their PCIe identity but the NV3x GPU still uses
    # NV04 instance memory/MMU. Keep their per-boot records independent.
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(env, NV30_CHIP_SET='pcx'))
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(env, NV30_CHIP_SET='hsi'))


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
    units.update({path: (path, patch) for path, patch in recipe.ENCODER_PATCHES.items()})
    assert set(rows) == set(units), (sorted(rows), sorted(units))
    for path, (unit, patch) in units.items():
        listed_patch, up, patched = rows[path]
        assert listed_patch == patch, (path, listed_patch, patch)
        src = (recipe.LINUX / unit if path in recipe.ENCODER_PATCHES else recipe.NOUVEAU / unit).read_bytes()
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
    # Round 10 (design 22.2): a reader's -EAGAIN (an object moved below BAR1)
    # becomes a refusal instead of the client's restart
    ('a moved object\'s -EAGAIN taken for a refusal', '        c->restart = 1;\n', '        (void)0;\n',
     'restart read'),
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
    # Round 9 (display units linked; design 21.5)
    ('port.c', 'a BAR1 ioremap gets a port cookie again instead of the layer\'s io_map (dispnv04\'s text-mode '
     'font save reaches VRAM outside the 3D heap; the owner loses the port on such an access)',
     '    if (bar == 1)\n        return ldrm_ioremap(offset, (size_t)size, caching);\n', '    (void)caching;\n',
     'BAR1 io maps'),
    ('port.c', 'no shared cookie for an identical BAR range: the display\'s device map takes a third BAR0 from the '
     'board\'s cookie reservation', 'if (win->size && !win->ram && win->bar == bar && win->size == size &&',
     'if (0 && win->size && !win->ram && win->bar == bar && win->size == size &&', 'cookie bytes used'),
    ('excluded_drm.c', 'nouveau_bios_init without the owner\'s VRAM reservation (the renamed upstream parse only)',
     'int ret = ciuki_nv61_reserve_vram(nouveau_drm(dev));', 'int ret = 0;', 'owner heap'),
    # Round 10 (VRAM above BAR1; design 22.2)
    ('device.c', 'the VRAM above BAR1 kept reserved (round 9): nothing for the GPU above the window',
     '           ? mappable : ram_user;', '           ? ram_user : ram_user;', 'above BAR1: heap'),
    ('device.c', 'no hold of the GPU-only VRAM during the bind: drm_mm\'s best fit places the fence page and the '
     'cursors above BAR1, where the kernel cannot map them',
     '            ret = reserve_one(drm, ram_user - end, end, &nv->reserved[2]);', '            ret = 0;',
     'above BAR1'),
    ('device.c', 'the PRESENT view without upstream\'s CPU access rule (no move below BAR1)',
     '    fault = nouveau_ttm_fault_reserve_notify(&nvbo->bo);', '    fault = 0;', 'nv61_cpu_reach'),
    ('vpush.c', 'a kernel read of a pushed range above BAR1 without the move and restart',
     '            ret = cpu_reachable(nvbo);       /* round 10 */', '            ret = 0;', 'pushed range'),
)

# fx-nvops round A6 (design section 33): Stand by of the module. Each runs
# only the power tests (NV30_PM_ONLY: test_power on the NV40; NV30_PM_FAULT:
# the failed resume) and must fail with the named check.
PM_MUTANTS = (
    ('device.c', 'resume without the dispatch resumed (resume_device_irqs)',
     'ret = linuxdrm_irq_resume(nv->ldev);', 'ret = 0;', 'dispatch suspended', 'NV30_PM_ONLY'),
    ('device.c', 'a suspend kept in D0 (the owner\'s boundary refused) taken for a sleep',
     '    if (nv->env.pci_d3)\n        return 0;\n    if (!pci_find', '    if (1)\n        return 0;\n    if (!pci_find',
     'refused boundary', 'NV30_PM_ONLY'),
    ('device.c', 'a function without a PM capability refused (Linux sleeps it in D0)',
     'if (!pci_find_capability(&nv->pdev, 1 /* PCI_CAP_ID_PM */) && !nv->env.pci_failed &&',
     'if (0 && !nv->env.pci_failed &&', 'no PM capability', 'NV30_PM_ONLY'),
    ('device.c', 'engine work admitted in system sleep',
     '        return nv->suspended > 1 ? -EIO : -EBUSY;   /* round A6: no engine work in system sleep */',
     '        (void)0;', 'system sleep', 'NV30_PM_ONLY'),
    ('device.c', 'resume without D0 (pci_set_power_state skipped)',
     'int ret = pci_set_power_state(&nv->pdev, PCI_D0);', 'int ret = 0;', 'power: resume', 'NV30_PM_ONLY'),
    ('pci.c', 'D3hot without the owner\'s proof (power_ready not asked)',
     '    int ret = e->io.power_ready(e->io.ctx, state);\n    if (ret) return ret;', '    int ret = 0;\n    (void)ret;',
     'power_ready', 'NV30_PM_ONLY'),
    ('device.c', 'a failed resume leaves the device in service',
     '        nv->suspended = 2;', '        nv->suspended = 0;', 'power fault', 'NV30_PM_FAULT'),
)


def run_bounded(cmd, env, needle, timeout=600, limit=16 << 20, keep=4096):
    """fx-nvops round A6: run a mutant with its output streamed, never kept
    whole: the lines containing `needle` (at most 64, 512 bytes each) and the
    last `keep` bytes. Past `limit` bytes or `timeout` seconds the mutant is
    killed; returns (returncode, matching lines, tail, killed)."""
    lines, tail, partial, total, killed = [], b'', b'', 0, False
    want = needle.encode()
    with subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as p:
        timer = threading.Timer(timeout, p.kill)
        timer.start()
        try:
            for chunk in iter(lambda: p.stdout.read1(65536), b''):
                total += len(chunk)
                tail = (tail + chunk)[-keep:]
                parts = (partial + chunk).split(b'\n')
                partial = parts.pop()[-512:]
                lines += [l[:512].decode(errors='replace') for l in parts if want in l][:64 - len(lines)]
                if total > limit:
                    killed = True
                    p.kill()
                    break
        finally:
            timer.cancel()
        if p.poll() is None:
            p.kill()
        rc = p.wait()
    killed = killed or rc == -9
    if partial and want in partial and len(lines) < 64:
        lines.append(partial.decode(errors='replace'))
    return rc, lines, tail.decode(errors='replace'), killed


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
        rc, hits, tail, killed = run_bounded([str(binary)], ENV, expect)
        assert rc != 0 and not killed and hits, (what, rc, killed, tail[-400:])
        print(f'verifier mutant {n} ({what}): caught by "{expect}" PASS', flush=True)


def module_mutants(link, out):
    folder = out / 'mutants'
    folder.mkdir(parents=True, exist_ok=True)
    recipe = link['recipe']
    mutants = [(*m, 'NV30_MUTANT_RUN') for m in MODULE_MUTANTS] + list(PM_MUTANTS)
    for n, (unit, what, old, new, expect, selector) in enumerate(mutants):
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
        rc, hits, tail, killed = run_bounded([str(binary)], dict(ENV, **{selector: '1'}), expect)
        fails = [l for l in hits if l.startswith('FAIL')]
        assert rc != 0 and not killed and fails, (what, rc, killed, tail[-600:])
        print(f'module mutant {n} ({what}): caught, {len(fails)} failing checks, first: {fails[0][:160]} PASS',
              flush=True)


def verifier_test(san, out):
    out.mkdir(parents=True, exist_ok=True)
    binary = out / 'nv30_verify_test'
    subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san,
                    '-fno-sanitize-recover=undefined', '-I', str(PORT), str(ROOT / 'tests/host/nv30_verify_test.c'),
                    str(PORT / 'verify.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=ENV)


def acpi_test(san, out):
    recipe = load('nv61_acpi_recipe', PORT / 'build.py')
    connector = recipe.patched('nouveau_connector.c')
    # Per-unit CONFIG_ACPI would change nouveau_drm after fbcon_new_state.
    # Keep a uniform Linux layout; only the layout-independent lid guard
    # differs for the connector's original source view.
    for source in recipe.sources():
        assert not {'-DCONFIG_ACPI', '-DCONFIG_X86'} & set(recipe.flags(source))
    assert '-DCONFIG_ACPI_BUTTON' in recipe.flags(connector)
    out.mkdir(parents=True, exist_ok=True)
    binary = out / 'nv61_acpi_test'
    subprocess.run(['clang', '-ffreestanding', '-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=all',
                    *recipe.flags(PORT / 'acpi.c'), *recipe.includes(), '-I', str(ROOT),
                    str(ROOT / 'tests/host/nv61_acpi_test.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, env=ENV)


def pci_test(san, out):
    recipe = load('nv61_pci_recipe', PORT / 'build.py')
    out.mkdir(parents=True, exist_ok=True)
    binary = out / 'nv61_pci_test'
    subprocess.run(['clang', '-ffreestanding', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                    '-fsanitize=' + san, '-fno-sanitize-recover=all',
                    *recipe.flags(PORT / 'pci.c'), *recipe.includes(), '-I', str(ROOT),
                    str(ROOT / 'tests/host/nv61_pci_test.c'), '-o', str(binary)], check=True)
    # This fixture includes two .c units. Inspect the external definitions
    # before executing; the complete module gate also compares the layer.
    symbols = subprocess.check_output(['nm', '-g', '--defined-only', str(binary)], text=True)
    names = [s.split()[-1] for s in symbols.splitlines() if len(s.split()) == 3]
    assert len(names) == len(set(names))
    subprocess.run([str(binary)], check=True, env=ENV)


def main():
    ubsan = '--ubsan' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('nv30-port-ubsan' if ubsan else 'nv30-port-sanitize')
    check_hashes()
    if '--pci-only' in sys.argv:
        pci_test(san, out)
        return
    acpi_test(san, out)
    if '--acpi-only' in sys.argv:
        return
    pci_test(san, out)
    check_link_switch_records()
    check_listed_changes()
    check_methods()
    verifier_test(san, out)
    verifier_mutants(san, out)
    if not ubsan and '--no-kernel' not in sys.argv:
        kernel_object()
    ddx_lp64='--ddx-lp64' in sys.argv
    ddx=ddx_lp64 or '--ddx' in sys.argv or '--ddx-compile-only' in sys.argv
    if ddx_lp64: out=ROOT/'build/host/nv30-ddx-lp64'
    binary, link = host_build(san, out, ddx=ddx, ddx_lp64=ddx_lp64)
    if '--ddx-compile-only' in sys.argv:
        print('whole Nouveau DDX i386 model executable compiled and linked (not executed)',flush=True)
        return
    if os.environ.get('CIUKI_SKIP_I386') == '1' and not ddx_lp64:
        print('SKIP i386 NV30 adapter execution: compiled and linked; lead reruns outside sandbox', flush=True)
        return
    env=dict(ENV, NV30_DDX_MODEL='1') if ddx else ENV
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=env)
    # Round 6: the GeForce 7 / NV44A models in a second process, i.e. a
    # second boot: the layer's per-boot record budget (linuxdrm port.h
    # LDRM_RECORDS, 512) is the production rate limit and is not reset.
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(env, NV30_CHIP_SET='g7x'))
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(env, NV30_CHIP_SET='pcx'))
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(env, NV30_CHIP_SET='hsi'))
    if ddx:
        subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(env,NV30_DDX_FAULT='1'),timeout=90)
    # fx-nvops round A6: a failed resume retains its device (its own boot).
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=dict(ENV, NV30_PM_FAULT='1'), timeout=90)
    if not ddx and '--no-mutants' not in sys.argv:
        module_mutants(link, out)
    if '--mesa' in sys.argv and not ubsan:
        mesa_tier(link, out)


if __name__ == '__main__':
    main()
