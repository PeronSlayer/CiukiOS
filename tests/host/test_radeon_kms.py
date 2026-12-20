#!/usr/bin/env python3
"""Linux v6.1.100 Radeon KMS provider, discrete R100 through R4xx.

1. Pins: every vendored file matches its SHA256SUMS (Linux radeon subset,
   libdrm 2.4.110 radeon_surface, the R100/R200/R300/R420 CP microcode); the Mesa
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
4. The radeon2d handover owner (owner.c): round 4 runs it in the host tier,
   loading the real module on the model through radeon2d's lent accessors.
5. The R300 3D engine model alone (tests/host/radeon_kms_r300_model_test.c):
   the three recorded r300 streams relocated as r300_cs_parse does and
   rendered, pixels checked against the GL scenes and the decoded clear.
--model-only runs only the independent R300/classic CP packet/raster fixtures.
--ubsan selects the UBSan-only tier; --compile-only stops after step 2;
--skip-h1 runs every tier except the i386 host adapter (step 3).
--host-compile-only compiles and links that adapter without executing it.
--gallium-ddx additionally builds/loads the real LP64 Gallium host module
into a separate LP64 instance of the module/DDX model. It preserves the
official ILP32 tier and does not replace its process-mapping/H1 oracle.
With --skip-h1, --gallium-ddx runs only that supplemental LP64 tier.
-tclassic selects the seven connected pre-R300 provider boards at runtime;
the default remains the full board/module suite and all source/target gates."""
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
ENV = dict(os.environ, ASAN_OPTIONS=os.environ.get("ASAN_OPTIONS", "detect_leaks=1"), UBSAN_OPTIONS="print_stacktrace=1")

FIRMWARE = {"R100_cp.bin": "ed3acccf755c7270dd8893605f44ff8b9e7f6c542f66ed0738c9fb7bbbd75d7c",
            "R200_cp.bin": "2b7b4bf988c3f7c69f98ea2ec6c4155fa85e2c9d5f5aee77912baaf50f5f7bac",
            "R300_cp.bin": "c3e2184fe221a1ee872075fef7e4a1e71860a7f87823801339d5be010d524fe5",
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
    counts = {d: sums(ROOT / "third_party" / d) for d in ("linux-radeon-6.1.100", "libdrm-2.4.110",
                                                         "linux-drm-6.1.100")}
    counts["mesa-21.3.9 (shared, round-1 pins)"] = mesa_shared()
    for name, digest in FIRMWARE.items():
        data = (ROOT / "third_party/linux-firmware/radeon" / name).read_bytes()
        assert hashlib.sha256(data).hexdigest() == digest and len(data) == 2048 and len(data) % 8 == 0, name
    sums(ROOT / "third_party/linux-firmware/radeon")
    # Round 5 (directive item 3): the image's firmware component list ships
    # the same bytes; gpuplat round 6 (N6): at the Linux names the kernel's
    # firmware hook serves, below the FIRMWARE folder (radeon/R300_cp.bin).
    shipped = {r["path"]: r for r in __import__("json").loads((ROOT / "assets/firmware/manifest.json").read_text())["files"]}
    for name, digest in FIRMWARE.items():
        row = shipped["/System/firmware/radeon/" + name]
        assert row["sha256"] == digest and row["size"] == 2048, name
        assert (ROOT / "assets/firmware" / row["source"]).read_bytes() == (ROOT / "third_party/linux-firmware/radeon" / name).read_bytes()
    tables = {f: (gen / f"{f}_reg_safe.h").read_text() for f in recipe["REG_TABLES"]}
    assert "static const unsigned r300_reg_safe_bm[159]" in tables["r300"], "mkregtable r300 table"
    assert "static const unsigned r420_reg_safe_bm[159]" in tables["r420"], "mkregtable r420 table"
    print(f"pins: {counts} files and both CP microcode files match; mkregtable tables generated PASS", flush=True)


def r4xx_ids():
    """Round 6 (directive item 3): the R4xx identities of the two upstream
    tables agree. Linux v6.1.100 include/drm/drm_pciids.h groups the
    X800/X850/X700 parts as CHIP_R420/CHIP_R423/CHIP_RV410 (radeon_asic.c
    binds all three to r420_asic and r100_cp_init_microcode gives them
    R420_cp.bin); Mesa 21.3.9 include/pci_ids/r300_pci_ids.h names the same
    IDs R420/R423/R430/R480/R481/RV410, all is_r400 (r300_chipset.c 170).
    Every Linux R4xx ID of the frozen list must be an R400 chip for Mesa
    (else r300_parse_chipset would abort or pick the R300 limits); radeon2d's
    native R4XX group (radeon2d/driver.c RADEON_CHIPS) must be inside it."""
    import re
    linux = {}
    for dev, fam in re.findall(r"\{0x1002, 0x([0-9a-fA-F]{4}), PCI_ANY_ID, PCI_ANY_ID, 0, 0, CHIP_(\w+)",
                               (ROOT / "third_party/linux-radeon-6.1.100/include/drm/drm_pciids.h").read_text()):
        linux[int(dev, 16)] = fam
    mesa = {int(d, 16): f for d, f in re.findall(r"CHIPSET\(0x([0-9A-Fa-f]{4}),\s*\w+,\s*(\w+)\)",
                                                (ROOT / "third_party/mesa-21.3.9/include/pci_ids/r300_pci_ids.h").read_text())}
    r400 = {"R420", "R423", "R430", "R480", "R481", "RV410"}
    lx = {d: f for d, f in linux.items() if f in ("R420", "R423", "RV410")}
    assert sum(1 for f in lx.values() if f == "R420") == 15 and sum(1 for f in lx.values() if f == "R423") == 22 \
        and sum(1 for f in lx.values() if f == "RV410") == 12, lx
    wrong = {hex(d): (f, mesa.get(d)) for d, f in lx.items() if mesa.get(d) not in r400}
    assert not wrong, f"Linux R4xx IDs Mesa does not treat as R400: {wrong}"
    # The X300-X600 (Linux CHIP_RV380, Mesa RV370/RV380) and the R300/R350/
    # RV350 groups stay R300-class for Mesa (no R400 shader limits).
    r3 = {d: f for d, f in linux.items() if f in ("R300", "R350", "RV350", "RV380")}
    wrong3 = {hex(d): (f, mesa.get(d)) for d, f in r3.items() if mesa.get(d) not in ("R300", "R350", "RV350", "RV370", "RV380")}
    assert not wrong3, f"Linux R3xx IDs Mesa does not treat as R300-class: {wrong3}"
    # Mesa R400 IDs Linux does not list (the kernel identity refuses them).
    extra = sorted(hex(d) for d, f in mesa.items() if f in r400 and d not in lx)
    driver = (ROOT / "src/kernel/drivers/video/radeon2d/driver.c").read_text()
    native = {int(d, 16) for d in re.findall(r"X\(0x([0-9a-f]{4}), R4XX\)", driver)}
    assert native == set(lx), (sorted(hex(d) for d in native - set(lx)), sorted(hex(d) for d in set(lx) - native))
    native3 = {int(d, 16) for d in re.findall(r"X\(0x([0-9a-f]{4}), R300\)", driver)}
    assert native3 == set(r3), (sorted(hex(d) for d in native3 - set(r3)), sorted(hex(d) for d in set(r3) - native3))
    print(f"r4xx ids: Linux CHIP_R420 15 / CHIP_R423 22 / CHIP_RV410 12 = {len(lx)} IDs, every one an R400 chip for "
          f"Mesa ({', '.join(sorted({mesa[d] for d in lx}))}); {len(r3)} R3xx IDs R300-class; Mesa-only R400 IDs "
          f"{extra or 'none'}; native nomination equals all {len(native3)} R3xx and {len(native)} R4xx frozen IDs PASS", flush=True)


def nm(path, *flags):
    return subprocess.check_output(["nm", *flags, str(path)], text=True).splitlines()


def unit_flags(c):
    # Upstream units keep Linux's warning set (build.py flags()); the
    # CiukiOS glue builds with the plain kernel flags, except glue that
    # includes an upstream unit (device.c: radeon_drv.c). Round 4: the
    # call-site interpositions of build.py UNIT_DEFINES.
    upstream = c.parent != PORT or c.name in recipe["GLUE_WITH_UPSTREAM"]
    return [*recipe["base_flags"](), *(recipe["flags"]() if upstream else ["-Wno-missing-field-initializers"]),
            *recipe["unit_defines"](c)]


def kernel_tier():
    """Round 4: scripts/build_kernel.py stage_radeon_kms, the canonical
    build's own recipe (the layer and the module with the kernel CFLAGS,
    combine_module with the trap bindings, the staged relocatable object
    with the owner), then the lane's structural checks on its results."""
    kdir = out / "kernel"
    kdir.mkdir(parents=True, exist_ok=True)
    build = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))
    run(["clang", *build["CFLAGS"], *unit_flags(PORT / "port.c"), *recipe["includes"](gen), "-c",
         ROOT / "tests/host/radeon_kms_userptr_compile_test.c", "-o", kdir / "userptr-width.o"])
    print("i686 USERPTR address width: above-4-GiB values preserved until validation PASS", flush=True)
    import contextlib
    import io
    log = io.StringIO()
    with contextlib.redirect_stdout(log):   # the build script echoes every command
        st = build["stage_radeon_kms"](kdir)
    # Round 5: main()'s path, against the layer library built once for every
    # whole module (no second copy of the layer in the staged object).
    with contextlib.redirect_stdout(log):
        shared = build["stage_radeon_kms"](
            kdir / "on-library", (kdir / "linuxdrm.o", st["library"]))
    assert not shared["layer_objects"]
    on_library = {l.split()[-1] for l in nm(shared["staged"], "-u")}
    assert any(n.startswith("linuxdrm__") for n in on_library) and "linuxdrm_bind" in on_library
    assert not ({l.split()[-1] for l in nm(shared["staged"], "-g", "--defined-only")} &
                {"linuxdrm__" + n for n in st["library"]}), "the staged object carries layer names"
    (out / "kernel-build.log").write_text(log.getvalue())
    library, classes, undefined = st["library"], st["classes"], st["undefined"]
    count = {k: sum(1 for v in classes.values() if v == k) for k in ("excluded", "not_admitted", "shared", "libc")}
    exported = [l.split()[-1] for l in nm(st["whole"], "-g", "--defined-only")]
    seam = sorted(s for s in exported if s.startswith("radeon_kms_"))
    assert {"radeon_kms_bind", "radeon_kms_unbind", "radeon_kms_poll", "radeon_kms_identify", "radeon_kms_load",
            "radeon_kms_unload", "radeon_kms_open", "radeon_kms_close", "radeon_kms_ioctl", "radeon_kms_map",
            "radeon_kms_unmap", "radeon_kms_fault", "radeon_kms_status", "radeon_kms_default_params",
            "radeon_kms_layer_device", "radeon_kms_idle", "radeon_kms_firmware_name",
            # round 5: the CP between sessions, the owner's loss
            "radeon_kms_cp_park", "radeon_kms_cp_unpark", "radeon_kms_cp_halt", "radeon_kms_lost"} <= set(seam), seam
    # Round 5 (review finding 4): the kernel build never takes an absent heap
    # as the whole VRAM.
    assert "CIUKI_RADEON_KMS_TEST_WHOLE_VRAM" not in log.getvalue(), "the test-only heap define reached the kernel tier"
    # The module defines none of the layer's names (no private copy of a
    # shared service is left), and reaches the services it uses there.
    clash = sorted(set(exported) & set(library))
    assert not clash, f"radeon module defines shared-layer names: {clash[:10]}"
    used = sorted(s for s, c in classes.items() if c == "shared")
    missing = [name for name in ("drm_dev_alloc", "drm_dev_register", "drm_gem_handle_create", "drm_gem_object_lookup",
                 "drm_vma_offset_lookup_locked", "dma_fence_init", "dma_fence_signal", "dma_resv_add_fence", "drm_ioctl",
                 "linuxdrm_bind", "linuxdrm_ioctl",
                 # round 4: TTM, pages/DMA, IRQ, firmware, AGP, vblank, the fault collector
                 "ttm_device_init", "ttm_bo_init_validate", "ttm_bo_validate", "ttm_pool_alloc",
                 # drm_gem_ttm_helper.c is the layer's (gpuplat round 5, 14.3; it calls
                 # ttm_bo_mmap_obj there), the module reaches its GEM mmap through drm_gem_ttm_mmap
                 "drm_gem_ttm_mmap",
                 "ttm_bo_vm_fault_reserved", "ttm_range_man_init_nocheck", "ttm_agp_tt_create", "ldrm_alloc_pages",
                 "ldrm_dma_alloc_attrs", "ldrm_dma_map_page", "ldrm_ioremap", "ldrm_request_threaded_irq",
                 "ldrm_free_irq", "request_firmware", "release_firmware", "agp_backend_acquire", "agp_copy_info",
                 "drm_vblank_init", "ldrm_set_fault_sink") if name not in used]
    assert not missing, f"not taken from the shared layer: {missing}"
    # round 4: no family copy of a shared service is left (round 3's thin
    # TTM adapter and the family's DMA/firmware/IRQ glue are gone).
    for gone in ("ttm.c", "adapter.h", "include/ciuki_radeon_kms_ttm.h"):
        assert not (PORT / gone).exists(), f"{gone} still present"
    private = sorted(s for s in exported if s.startswith("ciuki_radeon_kms_") and
                     any(k in s for k in ("dma_alloc", "request_firmware", "request_irq", "alloc_page", "ioremap")))
    assert not private, f"family service copies left: {private}"
    # The staged object: only the kernel libc and the kernel names radeon2d's
    # backend imports left (round 5), the seam exported.
    imports = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["KMS_OWNER_KERNEL_IMPORTS"]
    left = {l.split()[-1] for l in nm(st["staged"], "-u")} - KERNEL_LIBC
    assert left <= imports, sorted(left - imports)
    # Round 5: the backend reaches the layer only through gpuplat's published
    # adapter interface and the kernel platform (adapter.h, kernel.h).
    backend_undefined = {l.split()[-1] for l in nm(st["backend"], "-u")}
    assert {"linuxdrm_ciuki_register", "linuxdrm_ciuki_unregister", "linuxdrm_ciuki_driver",
            "linuxdrm_kernel_init", "radeon_kms_owner_prepare", "radeon_kms_owner_load",
            "radeon_kms_owner_unload", "radeon_kms_owner_stop"} <= backend_undefined, sorted(backend_undefined)
    staged_exports = set(st["exported"])
    assert {"radeon_kms_owner_prepare", "radeon_kms_owner_load", "radeon_kms_owner_stop", "radeon_kms_load",
            "linuxdrm_init", "linuxdrm_irq"} <= staged_exports
    owner_undefined = {l.split()[-1] for l in nm(st["owner"], "-u")}
    (out / "shared-services.txt").write_text("\n".join(used) + "\n")
    # Round 6 (directive item 2): the link of the staged object against
    # the kernel files it meets in VMM.ELF, dry: radeon2d (its driver, the
    # KMS host and VRAM plan of this round) and the layer's kernel platform
    # and adapter, compiled with the kernel CFLAGS. No strong name is
    # defined twice, and every reference of radeon2d into the module
    # (weak until linked) is defined by the staged object.
    build = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))
    video = ROOT / "src/kernel/drivers/video"
    peers = []
    for rel in ("radeon2d/driver.c", "radeon2d/engine.c", "radeon2d/cursor.c", "radeon2d/kms_host.c",
                "radeon2d/kms_vram.c", "radeon2d/kms_front.c", "linuxdrm/adapter.c", "linuxdrm/kernel.c",
                # gpuplat round 6: the kernel platform's interrupt route and
                # firmware hook (N6), linked with it
                "linuxdrm/irq_kernel.c", "linuxdrm/firmware_kernel.c",
                # round 8: the kernel platform's AGP seam over the agpgart port
                "linuxdrm/agp_kernel.c"):
        o = kdir / ("peer_" + rel.replace("/", "_") + ".o")
        run(["clang", *build["CFLAGS"], "-I", ROOT / "src/kernel/include", "-c", video / rel, "-o", o])
        peers.append(o)
    staged_defs = {}
    for line in nm(shared["staged"], "-g", "--defined-only"):
        f = line.split()
        staged_defs[f[-1]] = f[1]
    clash, weak_refs, peer_defs, host_refs = [], set(), set(), {}
    for o in peers:
        for line in nm(o):
            f = line.split()
            if len(f) == 3 and f[1] in "TDBR":
                peer_defs.add(f[2])
                if f[2] in staged_defs and staged_defs[f[2]] not in "wWvV":
                    clash.append(f"{o.name}:{f[2]}")
            if len(f) == 2 and f[0] in "wv" and f[1].startswith("radeon_kms_"):
                weak_refs.add(f[1])
            if len(f) == 2 and "kms_host.c" in o.name and f[1].startswith("radeon_kms_backend"):
                host_refs[f[1]] = f[0]
    assert not clash, clash
    weak_refs -= peer_defs   # radeon2d's own (kms_host.c) resolve inside the module already
    unresolved = sorted(n for n in weak_refs if n not in staged_defs)
    assert weak_refs and not unresolved, unresolved
    # fx-kmod K2 (docs/design/kernel-modules.md KM2, section 5 K2): kms_host.c
    # reaches the backend through its one operation table, an ordinary
    # (strong) reference that the staged object defines; no weak
    # radeon_kms_backend* reference is left (a module may not carry a weak
    # undefined import, KM2).
    assert host_refs == {"radeon_kms_backend_operations": "U"}, host_refs
    assert staged_defs.get("radeon_kms_backend_operations") in ("R", "D"), staged_defs.get("radeon_kms_backend_operations")
    # fx-kmod K2 (KM14 step 3): RADEON_KMS_LINK is retired; RADEON.CKM always
    # links the staged KMS object.
    assert "RADEON_KMS_LINK" not in build, "RADEON_KMS_LINK is retired (K2)"
    radeon = [m for m in build["MODULES"] if m["name"] == "RADEON.CKM"]
    assert len(radeon) == 1 and "radeon_kms" in radeon[0].get("prebuilt", ()), radeon
    assert "drivers/video/radeon2d/kms_host.c" in radeon[0]["sources"], radeon
    assert radeon[0]["sources"].count("drivers/video/radeon2d/kms_front.c") == 1, radeon
    print(f"link dry run: staged object (text/data/bss {'/'.join(map(str, shared['sizes']))}, large statics "
          f"{shared['large']}) against {len(peers)} kernel files of radeon2d and the layer: no name defined twice; "
          f"{len(weak_refs)} weak references of radeon2d into the module all defined by it "
          f"({', '.join(sorted(weak_refs))}); kms_host.c reaches the backend through radeon_kms_backend_operations "
          f"(strong, defined by the staged object); RADEON.CKM links it (no RADEON_KMS_LINK) PASS", flush=True)
    print(f"kernel tier (scripts/build_kernel.py stage_radeon_kms): layer {len(st['layer_objects'])} units combined "
          f"({len(library)} names in its namespace); radeon {len(st['objects'])} units with the kernel CFLAGS, undefined "
          f"{count} (all classified: {len(st['traps'])} bound to the traps, {count['shared']} from the layer); staged "
          f"object (layer + module + owner + radeon2d backend) leaves only the kernel libc and {len(left)} kernel "
          f"imports of the backend, no FPU/SIMD; owner.o imports {len(owner_undefined)} symbols PASS", flush=True)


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
    # Round 5 (review finding 4): only this module tier takes an absent 3D
    # heap as the whole VRAM; the kernel tier (build_kernel.py) refuses it.
    linux = [*common, "-ffreestanding", "-fno-sanitize=shift,alignment", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-parameter", "-DCIUKI_RADEON_KMS_TEST_WHOLE_VRAM", *recipe["includes"](gen), "-I", PORT,
             "-I", ROOT / "tests/host"]
    objects = []
    for c in recipe["sources"]():
        o = hdir / (c.stem + ".o")
        source = c
        if c.name == 'radeon_legacy_crtc.c':
            # Compile the complete production view once. These test-only
            # wrappers expose its two static polls inside a real DRM frame;
            # never link a second copy beside it. Raw nm below checks that.
            source = hdir / 'legacy_crtc_poll_test.c'
            source.write_text('#include "' + str(c) + '"\n#include "linuxdrm.h"\n' + '''
struct radeon_device *ciuki_radeon_kms_rdev(void);
static int rk_pll_call(void *arg)
{
    struct drm_device *dev = ciuki_radeon_kms_rdev()->ddev;
    if (*(int *)arg) radeon_pll2_write_update(dev);
    else radeon_pll_write_update(dev);
    return 0;
}
int rk_pll_update(int second);
int rk_pll_update(int second) { return linuxdrm_call(rk_pll_call, &second); }
''')
        run(["clang", *linux, *unit_flags(c), *recipe["HOST_SANITIZER_EXEMPTIONS"].get(c.name, []), "-c", source, "-o", o])
        objects.append(o)
    return objects, linux


def native_ddx_objects(hdir, common, peers):
    """Real native libdrm transport, linked with the actual module below.
    One shared X server; no duplicated included-C or driver library.
    Only the same upstream sanitizer exceptions as test_radeon_ddx.py.
    """
    ddx = runpy.run_path(str(ROOT / "src/kernel/drivers/video/radeon2d/ddx_build.py"))
    shared = ddx["XDDX"]
    vendor = ddx["DDX"]
    libdrm = ROOT / "third_party/libdrm-2.4.110"
    sources = [*shared["server_sources"](), vendor / "ciuki/radeon_drm_transport.c",
               vendor / "ciuki/gen/libdrm_mode.c",
               vendor / "ciuki/gen/libdrm_legacy.c",
               vendor / "ciuki/radeon_wait.c",
               vendor / "ciuki/radeon_present.c", vendor / "ciuki/radeon_shadow.c", vendor / "ciuki/gen/radeon_kms.c",
               vendor / "ciuki/gen/radeon_accel.c",
               vendor / "upstream/src/radeon_vbo.c",
               *ddx["libdrm_kms_sources"](),
               ROOT / "tests/host/radeon_kms_ddx_libdrm_test.c"]
    objects = []
    definitions = {}
    for peer in peers:
        for line in nm(peer, '-g', '--defined-only'):
            fields = line.split()
            if len(fields) == 3 and fields[1].upper() not in {'W', 'V', 'C'}:
                definitions[fields[2]] = str(peer)
    server_sources = set(shared["server_sources"]())
    for index, source in enumerate(sources):
        obj = hdir / f"ddx-native-{index}.o"
        is_server = source in server_sources
        upstream = bool({"gen", "upstream", "xorg-server-headers", "libdrm-2.4.110"} & set(source.parts))
        exempt = ["-fno-sanitize=undefined"] if upstream and source.name not in (
            "native_regions.c", "native_region16.c", "native_xvclip.c") else []
        flags = shared["server_flags"](32768) if is_server else ddx["flags"](32768, kms=True)
        includes = shared["server_includes"](False) if is_server else ddx["includes"](False, kms=True)
        if source.name == "radeon_kms_ddx_libdrm_test.c":
            includes = [*includes, "-I", PORT]
        try:
            run(["clang", *common, *exempt, "-ffp-contract=off", "-ffunction-sections", "-fdata-sections",
                 *flags, *includes, "-c", source, "-o", obj], capture_output=True, text=True)
        except subprocess.CalledProcessError as error:
            print(error.stderr, file=sys.stderr)
            raise
        for line in nm(obj, "-g", "--defined-only"):
            fields = line.split()
            if len(fields) != 3 or fields[1].upper() in {"W", "V", "C"} or fields[2].startswith("__asan_"):
                continue
            assert fields[2] not in definitions, (fields[2], definitions.get(fields[2]), str(source))
            definitions[fields[2]] = str(source)
        objects.append(obj)
    print(f"native DDX libdrm: {len(objects)} objects, raw nm has no duplicate strong definitions", flush=True)
    return objects


def activation_ddx_object(hdir, common):
    """Continuation 16 (design 21.23): the whole ATI 6.14.6 KMS composition
    (radeon2d/ddx_build.py sources(kms=True): UMS, DRI1, EXA and KMS units,
    the libdrm radeon units and the one server) with the activation fixture,
    compiled for the host with the native DDX tier's flags and sanitizer
    exemptions, audited for duplicate strong definitions, then combined as
    the kernel combines a port (xddx/build.py combine): one relocatable
    object whose only global names are rk_ddx_activation*. Its undefined
    names are the module's eleven radeon_kms_ddx_* transport operations,
    the host C library and the sanitizer runtime."""
    from concurrent.futures import ThreadPoolExecutor
    ddx = runpy.run_path(str(ROOT / "src/kernel/drivers/video/radeon2d/ddx_build.py"))
    shared = ddx["XDDX"]
    server_sources = set(shared["server_sources"]())
    # Continuation 18 (design 21.29): RADEON.CKM's display-owner accel_ops
    # (a kernel file, compiled with the kernel headers as the other radeon2d
    # files of this tier) and its fixture, on the activated server.
    kernel_units = {ROOT / "src/kernel/drivers/video/radeon2d/kms_ddx.c", ROOT / "tests/host/radeon_kms_ddx_ops_test.c",
                    # Continuation 19 (design 21.30): RADEON.CKM's KMS scanout
                    # worker and its fixture (display/fbdev service models).
                    ROOT / "src/kernel/drivers/video/radeon2d/kms_worker.c",
                    ROOT / "tests/host/radeon_kms_worker_test.c"}
    # Continuation c21 (design 21.33): step 3b, ATI's R300 Composite hooks
    # on this server (server headers, as the activation fixture).
    fixtures = {"radeon_kms_activation_test.c", "radeon_kms_composite_test.c"}
    sources = [*ddx["sources"](kms=True), ROOT / "tests/host/radeon_kms_activation_test.c",
               ROOT / "tests/host/radeon_kms_composite_test.c", *sorted(kernel_units)]
    folder = hdir / "activation"
    folder.mkdir(exist_ok=True)
    worker_cpu = folder / "worker_cpu.h"
    worker_cpu.write_text("#define CIUKI_CPU_H\n#include <stdint.h>\n"
                          "uint32_t rk_worker_eflags(void);\n#define read_eflags rk_worker_eflags\n")

    def build(item):
        index, source = item
        obj = folder / f"{index:03d}-{source.stem}.o"
        is_server = source in server_sources
        upstream = bool({"gen", "upstream", "xorg-server-headers", "libdrm-2.4.110"} & set(source.parts))
        exempt = ["-fno-sanitize=undefined"] if upstream and source.name not in (
            "native_regions.c", "native_region16.c", "native_xvclip.c") else []
        flags = shared["server_flags"](32768) if is_server else ddx["flags"](32768, kms=True)
        includes = shared["server_includes"](False) if is_server else ddx["includes"](False, kms=True)
        if source.name in fixtures:
            includes = [*includes, "-I", PORT]
        if source in kernel_units:
            exempt, flags = [], ["-std=c17", "-D__user=", "-Wall", "-Wextra", "-Werror"]
            includes = ["-I", ROOT, "-I", ROOT / "src/kernel/include"]
        if source.name == "kms_worker.c":
            # Failure injection at the platform lifetime boundaries only;
            # successful calls still execute the actual module/DDX release.
            flags += ["-Dradeon_kms_ddx_front_release=rk_worker_front_release",
                      "-Dciuki_radeon_kms_deactivate=rk_worker_deactivate",
                      "-Dradeon_kms_provider_unload=rk_worker_unload", "-include", worker_cpu]
        result = subprocess.run([str(a) for a in ["clang", *common, *exempt, "-ffp-contract=off",
                                 "-ffunction-sections", "-fdata-sections", *flags, *includes, "-c", source, "-o", obj]],
                                capture_output=True, text=True)
        if result.returncode:
            sys.stderr.write(result.stderr[-6000:])
            raise subprocess.CalledProcessError(result.returncode, str(source))
        return obj

    jobs = max(1, min(8, int(os.environ.get("GALLIUM_JOBS", "4"))))
    with ThreadPoolExecutor(jobs) as pool:
        objects = list(pool.map(build, enumerate(sources)))
    definitions = {}
    for source, obj in zip(sources, objects):
        for line in nm(obj, "-g", "--defined-only"):
            fields = line.split()
            if len(fields) != 3 or fields[1].upper() in {"W", "V", "C"} or fields[2].startswith("__asan_"):
                continue
            assert fields[2] not in definitions, (fields[2], definitions.get(fields[2]), str(source))
            definitions[fields[2]] = str(source)
    combined = folder / "activation.o"
    whole = folder / "activation.whole.o"
    run(["ld", "-m", "elf_i386" if "-m32" in common else "elf_x86_64", "-r", "-o", whole, *objects])
    run(["llvm-objcopy", "--wildcard", "--keep-global-symbol=rk_ddx_activation*", whole, combined])
    whole.unlink()
    exported = sorted(line.split()[-1] for line in nm(combined, "-g", "--defined-only")
                      if len(line.split()) == 3 and not line.split()[-1].startswith("__"))
    assert exported == ["rk_ddx_activation", "rk_ddx_activation_worker"], exported
    undefined = {line.split()[-1] for line in nm(combined, "-u") if line.split()}
    module = sorted(n for n in undefined if n.startswith("radeon_kms_"))
    # The worker (continuation 19) also calls the provider (provider.c), the
    # module's front state and the native front provider (kms_front.c), all
    # RADEON.CKM objects of the same module.
    allowed = ("radeon_kms_ddx_", "radeon_kms_provider_", "radeon_kms_front_live", "radeon_kms_native_front_access")
    assert all(n.startswith(allowed) for n in module), module
    print(f"ATI KMS activation composition: {len(objects)} objects, no duplicate strong definitions, "
          f"one global entry, module imports {module}", flush=True)
    return combined


def host_tier(common=None):
    common = host_common() if common is None else common
    connected = "--gallium-ddx" in sys.argv and "-m32" not in common
    hdir = out / ("host64-ddx" if connected else "host")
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
    # fx-radeonops row 4: the IGP fixtures apply the linuxdrm stolen-memory
    # rule (linuxdrm/stolen_rule.h over <ciuki/boot_info.h> E820 entries).
    run(["clang", *plain, "-I", LAYER, "-I", ROOT / "src/kernel/include", "-c", ROOT / "tests/host/radeon_kms_cp_test.c",
         "-o", test])
    model = hdir / "radeon_kms_r300_model.o"
    run(["clang", *plain, "-c", ROOT / "tests/host/radeon_kms_r300_model.c", "-o", model])
    classic_model = hdir / 'radeon_kms_classic_model.o'
    run(['clang', *plain, '-c', ROOT / 'tests/host/radeon_kms_classic_model.c', '-o', classic_model])
    surface = runpy.run_path(str(ROOT / 'tests/host/radeon_classic_surface.py'))['build'](ROOT, hdir, plain)
    objects.append(surface)
    gallium_bridge = hdir / "radeon_kms_gallium_ddx_test.o"
    run(["clang", *plain, "-I", ROOT / "sdk/mesa", "-I", ROOT / "sdk/gallium",
         "-isystem", ROOT / "third_party/libdrm-2.4.110/include/drm", "-c",
         ROOT / "tests/host/radeon_kms_gallium_ddx_test.c", "-o", gallium_bridge])
    # Round 4: the radeon2d handover owner runs the real module on the model
    # (owner tests of radeon_kms_cp_test.c, which replace round 1's
    # radeon_kms_owner_test.c fake).
    owner = hdir / "owner.o"
    run(["clang", *plain, "-DCIUKI_RADEON_KMS_OWNER_HOST", "-I", LAYER, "-c", PORT / "owner.c", "-o", owner])
    objects.append(owner)
    # Continuation 18 (design 21.29): the module as the display's KMS provider.
    provider = hdir / "provider.o"
    run(["clang", *plain, "-I", LAYER, "-c", PORT / "provider.c", "-o", provider])
    objects.append(provider)
    # Round 5 (directive item 2): radeon2d's render3d backend (a kernel file,
    # built as tests/host/test_linuxdrm.py builds adapter.c) and its host
    # glue (the kernel names it imports, plain-C wrappers for the test).
    kernel_host = [*common, "-D__user=", "-Wall", "-Wextra", "-Werror", "-I", ROOT, "-I", ROOT / "src/kernel/include"]
    backend = hdir / "kms_owner.o"
    run(["clang", *kernel_host, "-std=c17", "-DCIUKI_RADEON_KMS_BACKEND_HOST", "-I", PORT, "-I", LAYER, "-c",
         ROOT / "src/kernel/drivers/video/radeon2d/kms_owner.c", "-o", backend])
    glue = hdir / "radeon_kms_backend_glue.o"
    run(["clang", *kernel_host, "-std=gnu11", "-I", ROOT / "tests/host", "-c",
         ROOT / "tests/host/radeon_kms_backend_glue.c", "-o", glue])
    # Round 6: radeon2d's VRAM plan and hold (a kernel file), driven by the
    # glue over fake kernel ops.
    vram = hdir / "kms_vram.o"
    run(["clang", *kernel_host, "-std=c17", "-c", ROOT / "src/kernel/drivers/video/radeon2d/kms_vram.c", "-o", vram])
    # fx-r300 c24 (design 21.41): the real shared DRM framework and the real
    # Linux DRM adapter, for the end-to-end window client of
    # radeon_kms_drm_e2e.c. The glue defines the adapter's registration
    # names for the owner tests, so every global the adapter defines is
    # renamed e2e_<name> (its references to the layer and drm.c stay).
    drm_framework = hdir / "drm_framework.o"
    run(["clang", *kernel_host, "-std=c17", "-c", ROOT / "src/kernel/drivers/video/drm/drm.c", "-o", drm_framework])
    adapter = hdir / "linuxdrm_adapter_e2e.o"
    run(["clang", *kernel_host, "-std=c17", "-c", ROOT / "src/kernel/drivers/video/linuxdrm/adapter.c", "-o", adapter])
    # ASan's one-definition indicators (__odr_asan_gen_<name>) follow their
    # variable's new name.
    odr = "__odr_asan_gen_"
    adapter_defs = sorted({line.split()[2] for line in nm(adapter, "-g", "--defined-only")
                           if len(line.split()) == 3 and (line.split()[2].startswith(odr)
                                                          or not line.split()[2].startswith("__"))})
    assert "linuxdrm_ciuki_driver" in adapter_defs and "linuxdrm_ciuki_register" in adapter_defs, adapter_defs
    adapter_rename = hdir / "linuxdrm_adapter_e2e.syms"
    adapter_rename.write_text("".join(f"{name} {odr}e2e_{name[len(odr):]}\n" if name.startswith(odr) else
                                      f"{name} e2e_{name}\n" for name in adapter_defs))
    run(["llvm-objcopy", "--redefine-syms=" + str(adapter_rename), adapter])
    drm_e2e = hdir / "radeon_kms_drm_e2e.o"
    run(["clang", *kernel_host, "-std=gnu11", "-I", ROOT / "tests/host", "-c", ROOT / "tests/host/radeon_kms_drm_e2e.c",
         "-o", drm_e2e])
    native_front = hdir / "kms_front.o"
    run(["clang", *kernel_host, "-std=c17", "-c", ROOT / "src/kernel/drivers/video/radeon2d/kms_front.c", "-o", native_front])
    native_front_test = hdir / "kms_front_test.o"
    run(["clang", *kernel_host, "-std=c17", "-I", ROOT / "tests/host", "-c",
         ROOT / "tests/host/radeon_kms_native_front_test.c", "-o", native_front_test])
    # The fbdev fixture and the model's existing kernel boundary each define
    # scheduler/registry stubs. Isolate the former once, retaining only its
    # explicit test entry; all actual BO/module/provider objects stay shared.
    # Audit raw definitions before ld -r so neither namespace nor GC hides
    # duplicate definitions within the included-C composition.
    front_fixture_objects, front_definitions = [], {}
    for index, name in enumerate(("radeon_kms_native_fbdev_test.c", "fbdev_aperture_registry.c")):
        obj = hdir / f"native-fbdev-{index}.o"
        run(["clang", *kernel_host, "-std=c17", "-ffunction-sections", "-fdata-sections",
             "-c", ROOT / "tests/host" / name, "-o", obj])
        for line in nm(obj, "-g", "--defined-only"):
            fields = line.split()
            if len(fields) != 3 or fields[1].upper() in {"W", "V", "C"} or fields[2].startswith("__asan_"):
                continue
            assert fields[2] not in front_definitions, (fields[2], name, front_definitions.get(fields[2]))
            front_definitions[fields[2]] = name
        front_fixture_objects.append(obj)
    front_fixture = hdir / "native-fbdev.o"
    run(["ld", "-m", "elf_i386" if "-m32" in common else "elf_x86_64", "-r", *front_fixture_objects, "-o", front_fixture])
    rename = hdir / "native-fbdev-symbols.txt"
    rename.write_text("".join(f"{name} rkfb_{name}\n" for name in sorted(front_definitions)
                              if name != "rk_native_fbdev_test"))
    run(["llvm-objcopy", "--redefine-syms=" + str(rename), front_fixture])
    # Linked into the binary, outside the module's symbol classification
    # (the glue uses the host C library).
    # fx-gpuhist round 26 (lead decision 2): the shared DRM framework's converted copy (drm_convert_copy,
    # drm_frame_conversion, the pure pixel functions) is the kernel's own drm.c (drm_framework above).
    backend_objects = [backend, glue, drm_framework, adapter, drm_e2e, vram, native_front, native_front_test, front_fixture,
                       *native_ddx_objects(hdir, common, objects + lobjs + [native_front, native_front_test, front_fixture]),
                       activation_ddx_object(hdir, common)]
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
    # clang links an i386 ASan executable with --export-dynamic (x86_64 uses
    # the runtime's .syms dynamic list), which makes every global function a
    # --gc-sections root: the native DDX/fbdev fixture objects' unreached
    # definitions then demand services this executable never calls. GNU ld
    # still exports the symbols the linked shared libraries reference (the
    # sanitizer's malloc interposition), so the ILP32 roots match LP64's.
    exports = ["-Wl,--no-export-dynamic"] if "-m32" in common else []
    run(["clang", *link_flags(common), "-Wno-incompatible-library-redeclaration", "-fno-builtin", test, model, classic_model, stubs,
         *objects, *backend_objects, *lobjs, gallium_bridge, "-Wl,--gc-sections", *exports, "-lm", "-ldl", "-pthread",
         "-Wl,--wrap=ldrm_warn", "-o", binary])
    if "--host-compile-only" in sys.argv:
        print("Radeon i386 host adapter: compile/link and raw nm audits PASS; execution omitted", flush=True)
        return
    runtime_env = dict(ENV)
    runtime_env.pop("CIUKI_R300_GALLIUM_DDX_MODULE", None)
    runtime_env.pop("CIUKI_RADEON_CLASSIC_DDX_MODULE", None)
    if connected:
        gallium = runpy.run_path(str(ROOT / "sdk/gallium/build.py"))
        module = gallium["build"](ROOT / "build/host" / ("gallium-r300" if ubsan else "gallium-r300-sanitize"), sanitize=not ubsan,
                                  jobs=int(os.environ.get("GALLIUM_JOBS", "2")))
        # The actual dynamic loader sees only the public cm boundary. The
        # upstream libdrm/driver internals are hidden in the existing module.
        exports = {line.split()[-1] for line in nm(module, "-D", "--defined-only") if line.split()}
        executable = {line.split()[-1] for line in nm(binary, "-g", "--defined-only") if line.split()}
        assert exports and all(s.startswith("cm_") for s in exports), sorted(exports)
        assert not exports & executable, sorted(exports & executable)
        print(f"live Gallium: nm dynamic boundary {len(exports)} cm_* exports, no duplicate executable definition PASS",
              flush=True)
        runtime_env["CIUKI_R300_GALLIUM_DDX_MODULE"] = str(module)
        classic = runpy.run_path(str(ROOT / 'tests/host/radeon_classic_module.py'))['build'](ROOT, san)
        classic_exports = {line.split()[-1] for line in nm(classic, '-D', '--defined-only') if line.split()}
        assert classic_exports and all(s.startswith('cm_') for s in classic_exports), sorted(classic_exports)
        assert not classic_exports & executable, sorted(classic_exports & executable)
        runtime_env['CIUKI_RADEON_CLASSIC_DDX_MODULE'] = str(classic)
        suppression = hdir / "gallium-r300-lsan.supp"
        suppression.write_text("leak:r300_plug_in_stencil_ref_fallback\n")
        runtime_env["LSAN_OPTIONS"] = "suppressions=" + str(suppression) + ":print_suppressions=1"
    execution = subprocess.run([str(binary), *[a for a in sys.argv[1:] if a.startswith("-t")]], cwd=ROOT,
                               env=runtime_env, capture_output=True, text=True)
    print(execution.stdout, end="", flush=True)
    sys.stderr.write(execution.stderr)
    execution.check_returncode()
    assert "commands larger than predicted size" not in execution.stderr, "Mesa command-space prediction underflow"
    bits = "LP64 Gallium/DDX" if connected else "-m32"
    print(f"host tier ({bits}, {san}): layer {len(lobjs)} + radeon {len(objects)} objects, {len(traps)} symbols bound "
          f"to the two traps PASS", flush=True)
    if "--gallium-ddx" in sys.argv and "-m32" in common:
        # The official ILP32 tier above is unchanged. The Gallium host
        # profile is LP64: load it only into an additional LP64 executable,
        # never attempt dlopen of that module from the i386/H1 oracle.
        host_tier([f for f in common if f != "-m32"] + ["-DCONFIG_COMPILE_TEST"])


def vram_tier():
    """Round 6 (directive item 1): radeon2d's VRAM plan and hold for the
    module (src/kernel/drivers/video/radeon2d/kms_vram.c) against the ati
    6.14.6 DDX and Linux radeon sizes (tests/host/radeon_kms_vram_test.c)."""
    vdir = out / "vram"
    vdir.mkdir(exist_ok=True)
    binary = vdir / "radeon_kms_vram_test"
    run(["clang", "-O1", "-g", "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-std=gnu11", "-Wall", "-Wextra",
         "-Werror", ROOT / "tests/host/radeon_kms_vram_test.c", ROOT / "src/kernel/drivers/video/radeon2d/kms_vram.c",
         "-o", binary])
    run([binary], cwd=ROOT, env=ENV)


def host_stop_tier():
    """fx-gpuedges E5: radeon2d's KMS host (kms_host.c) reports a failed VRAM give-back as the 2D stop's
    failure, once (tests/host/radeon_kms_host_stop_test.c; the backend and the hold are models there)."""
    sdir = out / "host-stop"
    sdir.mkdir(exist_ok=True)
    binary = sdir / "radeon_kms_host_stop_test"
    run(["clang", "-O1", "-g", "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-std=gnu11", "-Wall", "-Wextra",
         "-Werror", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-fno-pie", "-no-pie",
         "-Wl,--unresolved-symbols=ignore-all", "-I", ROOT / "src/kernel/include", "-I", ROOT,
         ROOT / "tests/host/radeon_kms_host_stop_test.c", "-o", binary])
    run([binary], cwd=ROOT, env=ENV)


def model_tier():
    mdir = out / "model"
    mdir.mkdir(exist_ok=True)
    binary = mdir / "model_test"
    run(["clang", "-O1", "-g", "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-std=gnu11", "-Wall", "-Wextra",
         "-Werror", ROOT / "tests/host/radeon_kms_r300_model.c", ROOT / "tests/host/radeon_kms_r300_model_test.c", "-lm",
         "-o", binary])
    run([binary], cwd=ROOT, env=ENV)
    classic = mdir / 'classic_model_test'
    surface = runpy.run_path(str(ROOT / 'tests/host/radeon_classic_surface.py'))['build'](
        ROOT, mdir, ['-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-std=gnu11',
                     '-Wall', '-Wextra', '-Werror'])
    run(['clang', '-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-std=gnu11',
         '-Wall', '-Wextra', '-Werror', ROOT / 'tests/host/radeon_kms_classic_model.c',
         ROOT / 'tests/host/radeon_kms_classic_model_test.c', surface, '-lm', '-o', classic])
    run([classic], cwd=ROOT, env=ENV)


def display3d_tier():
    binary = out / "display3d_test"
    run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined",
         "-fsanitize=" + san, "-fno-sanitize-recover=all", "-ffunction-sections", "-fdata-sections",
         "-Wl,--gc-sections", "-I", ROOT, "-I", ROOT / "src/kernel/include",
         # update_main.c includes the machine trust store (BearSSL headers),
         # as build_desktop.py's ciuki-update flags do (fx-updatedist round 3).
         "-I", ROOT / "third_party/bearssl/inc", "-idirafter",
         ROOT / "sdk/sysroot-overlay/include", ROOT / "tests/host/radeon_kms_display3d_test.c", "-o", binary])
    run([binary], cwd=ROOT, env=ENV)


if "--model-only" in sys.argv:
    model_tier()
    print("test_radeon_kms: independent CP/raster models PASS")
    sys.exit(0)

pins()
r4xx_ids()
kernel_tier()
if "--compile-only" in sys.argv:
    sys.exit(0)
vram_tier()
host_stop_tier()
model_tier()
display3d_tier()
if "--skip-h1" in sys.argv:
    print("SKIP Radeon i386 host adapter: lead reruns outside sandbox", flush=True)
    if "--gallium-ddx" in sys.argv:
        host_tier([f for f in host_common() if f != "-m32"] + ["-DCONFIG_COMPILE_TEST"])
else:
    host_tier()
print("test_radeon_kms: PASS")
