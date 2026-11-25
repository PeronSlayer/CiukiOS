#!/usr/bin/env python3
"""fx-viadrm host tests: the whole Linux v6.1.100 VIA DRM module against a VIA
hardware model (tests/host/via_drm_module_test.c), with the real client PIO
port. ASan+UBSan by default (--ubsan: UBSan only); then the canonical i686
kernel objects of the module are built with scripts/build_kernel.py flags and
combined with the module recipe, which must export only uc_via_*.
Sequential; leak checking is left at the sanitizer default."""
from pathlib import Path
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
VIA = ROOT / "src/kernel/drivers/video/unichrome/via_drm"


def kernel_objects():
    flags = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
    recipe = runpy.run_path(str(VIA / "build.py"))
    out = ROOT / "build/host/via-drm-kernel"
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for c in recipe["sources"]():
        o = out / ("via_drm_" + c.stem + ".o")
        subprocess.run(["clang", *flags, "-fstack-usage", *recipe["flags"](), *recipe["includes"](), "-c", str(c), "-o", str(o)], check=True)
        objs.append(o)
    pio = out / "unichrome_mesa_drm.o"
    subprocess.run(["clang", *flags, "-I", str(ROOT / "src/kernel/include"), "-c",
                    str(ROOT / "src/kernel/drivers/video/unichrome/mesa_drm.c"), "-o", str(pio)], check=True)
    combined = recipe["combine"](lambda a: subprocess.run(a, check=True), objs, out / "via_drm.o")
    exported = [r.split()[2] for r in subprocess.check_output(["nm", "-g", "--defined-only", str(combined)], text=True).splitlines() if len(r.split()) == 3]
    assert exported and all(s.startswith("uc_via_") for s in exported), exported
    undefined = sorted(r.split()[-1] for r in subprocess.check_output(["nm", "-u", str(combined)], text=True).splitlines())
    allowed = {"__divdi3", "memcpy", "memset", "__stack_chk_fail", "__stack_chk_guard",
               "uc_mesa_check", "uc_mesa_owns", "uc_mesa_prologue", "uc_mesa_settle", "uc_mesa_wire_ref"}
    assert set(undefined) <= allowed, set(undefined) - allowed
    pio_syms = {r.split()[2] for r in subprocess.check_output(["nm", "-g", "--defined-only", str(pio)], text=True).splitlines() if len(r.split()) == 3}
    assert {"uc_mesa_check", "uc_mesa_owns", "uc_mesa_prologue", "uc_mesa_settle", "uc_mesa_wire_ref"} <= pio_syms
    assert not (set(exported) & pio_syms)
    for su in out.glob("*.su"):
        for line in su.read_text().splitlines():
            assert int(line.split("\t")[1]) <= 4096, line
    print(f"VIA DRM module: i686 kernel objects, combine exports {len(exported)} uc_via_* only, undefined within the kernel/PIO seam, frames <= 4 KiB PASS", flush=True)


def host_test(ubsan):
    san = "undefined" if ubsan else "address,undefined"
    out = ROOT / "build/host" / ("via-drm-ubsan" if ubsan else "via-drm-sanitize")
    out.mkdir(parents=True, exist_ok=True)
    binary = out / "via_drm_module_test"
    subprocess.run(["clang", "-std=gnu17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                    "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer",
                    "-I", str(VIA / "include"), "-I", str(ROOT / "src/kernel/include"),
                    str(ROOT / "tests/host/via_drm_module_test.c"), str(VIA / "services.c"),
                    str(ROOT / "src/kernel/drivers/video/unichrome/mesa_drm.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=600)


if __name__ == "__main__":
    if "--kernel-only" not in sys.argv:
        host_test("--ubsan" in sys.argv)
    kernel_objects()
