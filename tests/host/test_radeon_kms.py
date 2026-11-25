#!/usr/bin/env python3
"""fx-r300 rounds 1-3: the Linux v6.1.100 radeon KMS port for R300/R4xx.

1. Pins: every vendored file matches its SHA256SUMS (Linux radeon subset,
   libdrm 2.4.110 radeon_surface, the R300/R420 CP microcode); the Mesa
   21.3.9 r300 driver and radeon winsys files are in the shared
   third_party/mesa-21.3.9 (UPSTREAM.json) with the hashes round 1 pinned
   (no second copy); the register-safety tables come from mkregtable.
2. Kernel tier: the shared Linux DRM layer (src/kernel/drivers/video/
   linuxdrm) compiled and combined as its own recipe does it; every
   upstream radeon unit and the glue with the kernel CFLAGS (i686, -Werror,
   4 KiB frames) against the layer's headers plus the family overlay; one
   relocatable object; every undefined symbol classified (build.py
   classify: excluded, not admitted, shared = defined by the layer, libc);
   the excluded and not-admitted ones bound to the two traps (--defsym);
   combine_module renames the layer's names into its namespace; module and
   layer link with nothing left but the kernel's libc.
3. Host tier, -m32 (round 3: the layer's user addresses are 32-bit, as on
   CiukiOS), ASan/UBSan with leak checking: the layer, the unchanged radeon
   units and the CiukiOS glue (port, device, thin TTM) on the CP/GART/BIOS
   model of tests/host/radeon_kms_cp_test.c, with the R300 3D engine model
   (tests/host/radeon_kms_r300_model.c) behind the CP; each excluded or
   not-admitted symbol is a named trap (a trap that runs fails the test).
4. The radeon2d handover owner (owner.c) on a fake radeon2d.
5. The R300 3D engine model alone (tests/host/radeon_kms_r300_model_test.c):
   the three recorded r300 streams relocated as r300_cs_parse does and
   rendered, pixels checked against the GL scenes and the decoded clear.
--ubsan selects the UBSan-only tier; --compile-only stops after step 2."""
from pathlib import Path
import hashlib
import os
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / "src/kernel/drivers/video/radeon_kms"
LAYER = ROOT / "src/kernel/drivers/video/linuxdrm"
LINUX_DRM = ROOT / "third_party/linux-drm-6.1.100"
recipe = runpy.run_path(str(PORT / "build.py"))
layer = runpy.run_path(str(LAYER / "build.py"))
combine = runpy.run_path(str(ROOT / "scripts/linuxdrm_combine.py"))
ubsan = "--ubsan" in sys.argv
san = "undefined" if ubsan else "address,undefined"
out = ROOT / "build/host" / ("radeon-kms-ubsan" if ubsan else "radeon-kms-sanitize")
out.mkdir(parents=True, exist_ok=True)
gen = recipe["generate"](ROOT / "build/host/radeon-kms-gen")
ENV = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="print_stacktrace=1")

FIRMWARE = {"R300_cp.bin": "c3e2184fe221a1ee872075fef7e4a1e71860a7f87823801339d5be010d524fe5",
            "R420_cp.bin": "76ca2621fe624524e4c09f4b1e7f71ae84bce435abcb50cc8e52814f7b54ca14"}
KERNEL_LIBC = {"memcpy", "memset", "memmove", "memcmp", "strlen", "strcmp", "strncmp", "__stack_chk_fail",
               "__stack_chk_guard", "__udivdi3", "__umoddi3", "__divdi3", "__moddi3"}


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def sums(directory):
    n = 0
    for line in (directory / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split(None, 1)
        actual = hashlib.sha256((directory / name.strip()).read_bytes()).hexdigest()
        assert actual == digest, f"{directory}/{name}: {actual} != {digest}"
        n += 1
    return n


# Files of round 1's Mesa copy that no build or test reads (fx-r300 round 2
# Gallium notes): not vendored in the shared tree.
MESA_UNUSED = {"src/gallium/drivers/r300/.editorconfig", "src/gallium/drivers/r300/meson.build", "src/gallium/winsys/radeon/drm/meson.build"}


def mesa_shared():
    """Round 1 pinned the r300 driver and radeon winsys in its own copy; round
    2 builds them from the shared tree. Every file round 1 pinned (its
    SHA256SUMS in the commit that still had it) must be in the shared tree's
    UPSTREAM.json with the same hash, and the second copy must be gone."""
    import json
    assert not (ROOT / "third_party/mesa-21.3.9-r300").exists(), "second Mesa copy still present"
    shared = json.loads((ROOT / "third_party/mesa-21.3.9/UPSTREAM.json").read_text())
    assert shared["archive_sha256"] == "91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c"
    # Round 1's commit (the copy is removed from round 2 on).
    old = subprocess.run(["git", "-C", str(ROOT), "show", "ef3da3779:third_party/mesa-21.3.9-r300/SHA256SUMS"],
                         capture_output=True, text=True)
    checked = 0
    if old.returncode == 0:
        for line in old.stdout.splitlines():
            digest, name = line.split(None, 1)
            name = name.strip()
            if name in MESA_UNUSED:
                continue
            assert shared["files"].get(name) == digest, f"shared Mesa tree: {name}"
            checked += 1
    for rel in ("src/gallium/drivers/r300/r300_screen.c", "src/gallium/winsys/radeon/drm/radeon_drm_winsys.c",
                "src/gallium/winsys/radeon/drm/radeon_drm_cs.c", "include/pci_ids/r300_pci_ids.h"):
        assert rel in shared["files"], rel
        digest = hashlib.sha256((ROOT / "third_party/mesa-21.3.9" / rel).read_bytes()).hexdigest()
        assert digest == shared["files"][rel], rel
    return checked


def pins():
    counts = {d: sums(ROOT / "third_party" / d) for d in ("linux-radeon-6.1.100", "libdrm-2.4.110-radeon",
                                                         "linux-drm-6.1.100")}
    counts["mesa-21.3.9 (shared, round-1 pins)"] = mesa_shared()
    for name, digest in FIRMWARE.items():
        data = (ROOT / "third_party/linux-firmware/radeon" / name).read_bytes()
        assert hashlib.sha256(data).hexdigest() == digest and len(data) == 2048 and len(data) % 8 == 0, name
    sums(ROOT / "third_party/linux-firmware/radeon")
    tables = {f: (gen / f"{f}_reg_safe.h").read_text() for f in recipe["REG_TABLES"]}
    assert "static const unsigned r300_reg_safe_bm[159]" in tables["r300"], "mkregtable r300 table"
    assert "static const unsigned r420_reg_safe_bm[159]" in tables["r420"], "mkregtable r420 table"
    print(f"pins: {counts} files and both CP microcode files match; mkregtable tables generated PASS", flush=True)


def nm(path, *flags):
    return subprocess.check_output(["nm", *flags, str(path)], text=True).splitlines()


def unit_flags(c):
    # Upstream units keep Linux's warning set (build.py flags()); the
    # CiukiOS glue builds with the plain kernel flags, except glue that
    # includes an upstream unit (device.c: radeon_drv.c).
    upstream = c.parent != PORT or c.name in recipe["GLUE_WITH_UPSTREAM"]
    return [*recipe["base_flags"](), *(recipe["flags"]() if upstream else ["-Wno-missing-field-initializers"])]


def kernel_tier():
    kflags = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
    kdir = out / "kernel"
    kdir.mkdir(exist_ok=True)
    # The shared layer, exactly as its recipe builds it.
    lobjs = []
    for c in layer["sources"]():
        o = kdir / ("ldrm_" + layer["unit_name"](c) + ".o")
        run(["clang", *kflags, *layer["flags"](c), *layer["includes"](), "-c", c, "-o", o])
        lobjs.append(o)
    lib = kdir / "linuxdrm.o"
    combine["combine_library"](lambda cmd: run(cmd), lobjs, lib, layer["SEAM"])
    library = combine["library_symbols"](lib)
    objects = []
    for c in recipe["sources"]():
        o = kdir / (c.stem + ".o")
        run(["clang", *kflags, *unit_flags(c), *recipe["includes"](gen), "-I", PORT, "-c", c, "-o", o])
        objects.append(o)
    owner = kdir / "owner.o"
    run(["clang", *kflags, "-I", PORT, "-c", PORT / "owner.c", "-o", owner])
    whole = kdir / "radeon_kms.whole.o"
    run(["ld.lld", "-m", "elf_i386", "-r", "-o", whole, *objects])
    undefined = {l.split()[-1] for l in nm(whole, "-u")}
    classes = recipe["classify"](undefined, library)
    count = {k: sum(1 for v in classes.values() if v == k) for k in ("excluded", "not_admitted", "shared", "libc")}
    exported = [l.split()[-1] for l in nm(whole, "-g", "--defined-only")]
    seam = sorted(s for s in exported if s.startswith("radeon_kms_"))
    assert {"radeon_kms_bind", "radeon_kms_unbind", "radeon_kms_poll", "radeon_kms_identify", "radeon_kms_load",
            "radeon_kms_unload", "radeon_kms_open", "radeon_kms_close", "radeon_kms_ioctl", "radeon_kms_map",
            "radeon_kms_unmap", "radeon_kms_status", "radeon_kms_default_params", "radeon_kms_irq_poll",
            "radeon_kms_layer_device"} <= set(seam), seam
    # The module defines none of the layer's names (no private copy of a
    # shared service is left), and reaches the services it uses there.
    clash = sorted(set(exported) & set(library))
    assert not clash, f"radeon module defines shared-layer names: {clash[:10]}"
    used = sorted(s for s, c in classes.items() if c == "shared")
    for name in ("drm_dev_alloc", "drm_dev_register", "drm_gem_handle_create", "drm_gem_object_lookup",
                 "drm_vma_offset_add", "dma_fence_init", "dma_fence_signal", "dma_resv_add_fence", "drm_ioctl",
                 "linuxdrm_bind", "linuxdrm_ioctl"):
        assert name in used, f"{name} is not taken from the shared layer"
    # Traps bound as the kernel link will bind them; then the namespace.
    traps = recipe["trap_symbols"](undefined, library)
    linker = ("ld.lld", "-m", "elf_i386", *(f"--defsym={s}={t}" for s, t in sorted(traps.items())))
    module = combine["combine_module"](lambda cmd: run(cmd), objects, kdir / "radeon_kms.o", recipe["EXPORTS"], library,
                                       linker)
    linked = kdir / "radeon_kms.linked.o"
    run(["ld.lld", "-m", "elf_i386", "-r", "-o", linked, lib, module])
    leftover = {l.split()[-1] for l in nm(linked, "-u")} - KERNEL_LIBC
    assert not leftover, sorted(leftover)
    owner_undefined = {l.split()[-1] for l in nm(owner, "-u")}
    (out / "shared-services.txt").write_text("\n".join(used) + "\n")
    print(f"kernel tier: layer {len(lobjs)} units combined ({len(library)} names in its namespace); radeon "
          f"{len(objects)} units with the kernel CFLAGS, undefined {count} (all classified: {len(traps)} bound to the "
          f"traps, {count['shared']} from the layer); combine_module + layer link leaves only the kernel libc; "
          f"owner.o imports {len(owner_undefined)} kernel symbols PASS", flush=True)


def host_common():
    common = ["-m32", "-O1", "-g", "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer"]
    if "address" in san:
        common += ["-mllvm", "-asan-globals-live-support=0"]
    return common


def link_flags(common):
    flags, skip = [], False
    for f in common:
        if skip:
            skip = False
            continue
        if f == "-mllvm":
            skip = True
            continue
        flags.append(f)
    return flags


def layer_host_objects(hdir, common):
    """The shared layer for the host, as tests/host/test_linuxdrm.py builds
    it (-m32; UBSan's alignment check off for the vendored Linux units, as
    Linux builds them on x86)."""
    objs = []
    for c in layer["sources"]():
        o = hdir / ("ldrm_" + layer["unit_name"](c) + ".o")
        upstream_san = ["-fno-sanitize=alignment"] if LINUX_DRM in Path(c).parents else []
        run(["clang", *common, "-ffreestanding", "-Wall", "-Werror", "-Wno-unused-parameter", *layer["flags"](c),
             *upstream_san, *layer["includes"](), "-c", c, "-o", o])
        objs.append(o)
    return objs


def radeon_host_objects(hdir, common):
    # Linux builds these as GNU C with defined shifts into the sign bit
    # ((1 << 31) register masks); UBSan's alignment check is off for the
    # Linux units as in the layer (list_for_each_entry over an empty list).
    linux = [*common, "-ffreestanding", "-fno-sanitize=shift,alignment", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-parameter", *recipe["includes"](gen), "-I", PORT, "-I", ROOT / "tests/host"]
    objects = []
    for c in recipe["sources"]():
        o = hdir / (c.stem + ".o")
        run(["clang", *linux, *unit_flags(c), *recipe["HOST_SANITIZER_EXEMPTIONS"].get(c.name, []), "-c", c, "-o", o])
        objects.append(o)
    return objects, linux


def host_tier():
    common = host_common()
    hdir = out / "host"
    hdir.mkdir(exist_ok=True)
    lobjs = layer_host_objects(hdir, common)
    objects, linux = radeon_host_objects(hdir, common)
    harness = hdir / "radeon_kms_harness.o"
    run(["clang", *linux, *recipe["base_flags"](), "-Wno-missing-field-initializers", "-c",
         ROOT / "tests/host/radeon_kms_harness.c", "-o", harness])
    objects.append(harness)
    plain = [*common, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", PORT, "-I", recipe["RADEON"],
             "-I", ROOT / "tests/host"]
    test = hdir / "radeon_kms_cp_test.o"
    run(["clang", *plain, "-c", ROOT / "tests/host/radeon_kms_cp_test.c", "-o", test])
    model = hdir / "radeon_kms_r300_model.o"
    run(["clang", *plain, "-c", ROOT / "tests/host/radeon_kms_r300_model.c", "-o", model])
    defined, undefined = set(), set()
    for o in objects + lobjs:
        for line in nm(o):
            f = line.split()
            if len(f) == 2 and f[0] in "Uw":
                undefined.add(f[1])
            elif len(f) == 3 and f[1] in "TDBRCVW":
                defined.add(f[2])
    runtime = ("__asan", "__ubsan", "__start_", "__stop_", "__sanitizer", "__lsan", "_GLOBAL_OFFSET_TABLE_",
               "__x86.get_pc_thunk")
    traps = recipe["trap_symbols"]({s for s in undefined - defined if not s.startswith(runtime)}, defined)
    # One named stub per trapped symbol (the kernel tier binds them to the two
    # traps with --defsym): a trap that runs names itself and fails the test.
    stubs = hdir / "radeon_kms_traps.c"
    lines = ["/* generated by tests/host/test_radeon_kms.py */", "#include <stdio.h>", "extern int rk_trap_failures;",
             "int ciuki_radeon_kms_excluded(void);", "int ciuki_radeon_kms_not_admitted(void);"]
    for s, target in sorted(traps.items()):
        if s in ("sprintf",):
            continue  # the host C library's own (the kernel tier traps it)
        lines.append(f'int {s}(void);\nint {s}(void) {{ fprintf(stderr, "trap ran: {s}\\n"); rk_trap_failures++; '
                     f'return {target}(); }}')
    stubs.write_text("\n".join(lines) + "\n")
    binary = hdir / "radeon_kms_cp_test"
    run(["clang", *link_flags(common), "-Wno-incompatible-library-redeclaration", "-fno-builtin", test, model, stubs,
         *objects, *lobjs, "-lm", "-o", binary])
    run([binary, *[a for a in sys.argv[1:] if a.startswith("-t")]], cwd=ROOT, env=ENV)
    print(f"host tier (-m32, {san}): layer {len(lobjs)} + radeon {len(objects)} objects, {len(traps)} symbols bound "
          f"to the two traps PASS", flush=True)


def owner_tier():
    common = host_common()
    hdir = out / "owner"
    hdir.mkdir(exist_ok=True)
    lobjs = layer_host_objects(hdir, common)
    flags = [*common, "-Wall", "-Wextra", "-Werror", "-DCIUKI_RADEON_KMS_OWNER_HOST"]
    port = hdir / "owner_port.o"
    run(["clang", *flags, "-ffreestanding", "-fno-sanitize=shift,alignment", "-Wno-unused-parameter",
         *recipe["base_flags"](), "-Wno-missing-field-initializers", *recipe["includes"](gen), "-I", PORT,
         "-c", PORT / "port.c", "-o", port])
    objs = [port]
    for c in (ROOT / "tests/host/radeon_kms_owner_test.c", PORT / "owner.c"):
        o = hdir / (c.stem + ".o")
        run(["clang", *flags, "-std=gnu11", "-I", PORT, "-I", ROOT / "tests/host", "-c", c, "-o", o])
        objs.append(o)
    binary = hdir / "radeon_kms_owner_test"
    run(["clang", *link_flags(common), *objs, *lobjs, "-o", binary])
    run([binary], cwd=ROOT, env=ENV)


def model_tier():
    mdir = out / "model"
    mdir.mkdir(exist_ok=True)
    binary = mdir / "model_test"
    run(["clang", "-O1", "-g", "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-std=gnu11", "-Wall", "-Wextra",
         "-Werror", ROOT / "tests/host/radeon_kms_r300_model.c", ROOT / "tests/host/radeon_kms_r300_model_test.c", "-lm",
         "-o", binary])
    run([binary], cwd=ROOT, env=ENV)


pins()
kernel_tier()
if "--compile-only" in sys.argv:
    sys.exit(0)
model_tier()
host_tier()
owner_tier()
print("test_radeon_kms: PASS")
