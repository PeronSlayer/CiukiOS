#!/usr/bin/env python3
"""fx-r300 rounds 1-2: the Linux v6.1.100 radeon KMS port for R300/R4xx.

1. Pins: every vendored file matches its SHA256SUMS (Linux radeon subset,
   libdrm 2.4.110 radeon_surface, the R300/R420 CP microcode); the Mesa
   21.3.9 r300 driver and radeon winsys files are in the shared
   third_party/mesa-21.3.9 (UPSTREAM.json) with the hashes round 1 pinned
   (no second copy); the register-safety tables come from mkregtable.
2. Kernel tier: every upstream unit and the glue with the kernel CFLAGS
   (i686, -Werror, 4 KiB frames); one relocatable object; every undefined
   symbol classified (build.py classify); the seam exported.
3. Host tier (ASan/UBSan, leak checking): the unchanged units and the
   CiukiOS glue (thin TTM/GEM/fence adapters, device, dispatch) on the
   CP/GART/BIOS model of tests/host/radeon_kms_cp_test.c; each excluded or
   not-admitted symbol is a named trap (a trap that runs fails the test).
4. The radeon2d handover owner (owner.c) on a fake radeon2d.
--ubsan selects the UBSan-only tier; --compile-only stops after step 2."""
from pathlib import Path
import hashlib
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / "src/kernel/drivers/video/radeon_kms"
recipe = runpy.run_path(str(PORT / "build.py"))
ubsan = "--ubsan" in sys.argv
san = "undefined" if ubsan else "address,undefined"
out = ROOT / "build/host" / ("radeon-kms-ubsan" if ubsan else "radeon-kms-sanitize")
out.mkdir(parents=True, exist_ok=True)
gen = recipe["generate"](ROOT / "build/host/radeon-kms-gen")

FIRMWARE = {"R300_cp.bin": "c3e2184fe221a1ee872075fef7e4a1e71860a7f87823801339d5be010d524fe5",
            "R420_cp.bin": "76ca2621fe624524e4c09f4b1e7f71ae84bce435abcb50cc8e52814f7b54ca14"}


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
    SHA256SUMS at HEAD) must be in the shared tree's UPSTREAM.json with the
    same hash, and the second copy must be gone."""
    import json
    assert not (ROOT / "third_party/mesa-21.3.9-r300").exists(), "second Mesa copy still present"
    shared = json.loads((ROOT / "third_party/mesa-21.3.9/UPSTREAM.json").read_text())
    assert shared["archive_sha256"] == "91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c"
    old = subprocess.run(["git", "-C", str(ROOT), "show", "HEAD:third_party/mesa-21.3.9-r300/SHA256SUMS"],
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
    counts = {d: sums(ROOT / "third_party" / d) for d in ("linux-radeon-6.1.100", "libdrm-2.4.110-radeon")}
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


def kernel_tier():
    flags = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
    kdir = out / "kernel"
    kdir.mkdir(exist_ok=True)
    objects = []
    for c in recipe["sources"]():
        o = kdir / (c.stem + ".o")
        # Upstream units keep Linux's warning set (build.py flags()); the
        # CiukiOS glue builds with the plain kernel flags, except glue that
        # includes an upstream unit (device.c: radeon_drv.c).
        extra = recipe["flags"]() if c.parent != PORT or c.name in recipe["GLUE_WITH_UPSTREAM"] else []
        subprocess.run(["clang", *flags, *extra, *recipe["includes"](gen), "-I", str(PORT), "-c", str(c), "-o", str(o)],
                       check=True)
        objects.append(o)
    owner = kdir / "owner.o"
    subprocess.run(["clang", *flags, "-I", str(PORT), "-c", str(PORT / "owner.c"), "-o", str(owner)], check=True)
    whole = kdir / "radeon_kms.whole.o"
    subprocess.run(["ld.lld", "-m", "elf_i386", "-r", "-o", str(whole), *map(str, objects)], check=True)
    undefined = {l.split()[-1] for l in nm(whole, "-u")}
    classes = recipe["classify"](undefined)
    count = {k: sum(1 for v in classes.values() if v == k) for k in ("excluded", "not_admitted", "shared", "libc")}
    exported = [l.split()[-1] for l in nm(whole, "-g", "--defined-only")]
    seam = sorted(s for s in exported if s.startswith("radeon_kms_"))
    assert {"radeon_kms_bind", "radeon_kms_unbind", "radeon_kms_poll", "radeon_kms_identify", "radeon_kms_load",
            "radeon_kms_unload", "radeon_kms_open", "radeon_kms_close", "radeon_kms_ioctl", "radeon_kms_map",
            "radeon_kms_unmap", "radeon_kms_status", "radeon_kms_default_params"} <= set(seam), seam
    assert classes and not any(c == "shared" for c in classes.values()), "a shared service is still unresolved"
    owner_undefined = {l.split()[-1] for l in nm(owner, "-u")}
    print(f"kernel tier: {len(objects)} units with the kernel CFLAGS, undefined {count} (all classified), "
          f"owner.o imports {len(owner_undefined)} kernel symbols PASS", flush=True)
    shared = sorted(s for s, c in classes.items() if c == "shared")
    (out / "shared-services.txt").write_text("\n".join(shared) + "\n")


def host_tier():
    common = ["-std=gnu11", "-O1", "-g", "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer"]
    # Linux builds these as GNU C with defined shifts into the sign bit
    # ((1 << 31) register masks) and -fwrapv-like kernel arithmetic.
    linux = [*common, "-ffreestanding", "-fno-sanitize=shift", "-Wall", "-Wextra", "-Werror", *recipe["flags"](),
             *recipe["includes"](gen), "-I", str(PORT), "-I", str(ROOT / "tests/host")]
    hdir = out / "host"
    hdir.mkdir(exist_ok=True)
    objects = []
    for c in recipe["sources"]():
        o = hdir / (c.stem + ".o")
        subprocess.run(["clang", *linux, *recipe["HOST_SANITIZER_EXEMPTIONS"].get(c.name, []), "-c", str(c), "-o", str(o)],
                       check=True)
        objects.append(o)
    harness = hdir / "radeon_kms_harness.o"
    subprocess.run(["clang", *linux, "-c", str(ROOT / "tests/host/radeon_kms_harness.c"), "-o", str(harness)], check=True)
    objects.append(harness)
    test = hdir / "radeon_kms_cp_test.o"
    subprocess.run(["clang", *common, "-Wall", "-Wextra", "-Werror", "-I", str(PORT), "-I", str(recipe["RADEON"]),
                    "-I", str(ROOT / "tests/host"), "-c", str(ROOT / "tests/host/radeon_kms_cp_test.c"), "-o", str(test)],
                   check=True)
    defined, undefined = set(), set()
    for o in objects:
        for line in nm(o):
            f = line.split()
            if len(f) == 2 and f[0] in "Uw":
                undefined.add(f[1])
            elif len(f) == 3 and f[1] in "TDBRCVW":
                defined.add(f[2])
    runtime = ("__asan", "__ubsan", "__start_", "__stop_", "__sanitizer")
    traps = recipe["trap_symbols"]({s for s in undefined - defined if not s.startswith(runtime)})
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
    subprocess.run(["clang", *common, "-Wno-incompatible-library-redeclaration", "-fno-builtin", str(test), str(stubs),
                    *map(str, objects), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT)
    print(f"host tier ({san}): {len(objects)} objects, {len(traps)} symbols bound to the two traps PASS", flush=True)


def owner_tier():
    common = ["-std=gnu11", "-O1", "-g", "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-Wall", "-Wextra",
              "-Werror", "-DCIUKI_RADEON_KMS_OWNER_HOST"]
    port = out / "owner_port.o"
    subprocess.run(["clang", *common, "-ffreestanding", "-fno-sanitize=shift", *recipe["flags"](), *recipe["includes"](gen),
                    "-c", str(PORT / "port.c"), "-o", str(port)], check=True)
    binary = out / "radeon_kms_owner_test"
    subprocess.run(["clang", *common, "-I", str(PORT), "-I", str(ROOT / "tests/host"),
                    str(ROOT / "tests/host/radeon_kms_owner_test.c"), str(PORT / "owner.c"), str(port), "-o", str(binary)],
                   check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT)


pins()
kernel_tier()
if "--compile-only" in sys.argv:
    sys.exit(0)
host_tier()
owner_tier()
print("test_radeon_kms: PASS")
