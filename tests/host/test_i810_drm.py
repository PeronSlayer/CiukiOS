#!/usr/bin/env python3
"""fx-intelops round 3 item 3 host tests: the whole Linux v6.1.100 i810 DRM
module (src/kernel/drivers/video/i810/i810_drm) against an i810 model
(tests/host/i810_drm_test.c): MMIO register file, aperture with the LP ring
and DMA buffers, status page, and a ring executor that rejects any dword it
does not know. ASan+UBSan by default (--ubsan: UBSan only); then the
canonical i686 kernel objects of the module are built with
scripts/build_kernel.py flags (-fstack-usage, frames <= 4 KiB), combined with
the module recipe (only ci810_* exported, undefined symbols within the
kernel's), and audited for FPU/SIMD instructions with the kernel's rule.
Sequential; every step has a timeout."""
from pathlib import Path
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
I810 = ROOT / "src/kernel/drivers/video/i810/i810_drm"


def host_test(ubsan):
    san = "undefined" if ubsan else "address,undefined"
    out = ROOT / "build/host" / ("i810-drm-ubsan" if ubsan else "i810-drm-sanitize")
    out.mkdir(parents=True, exist_ok=True)
    binary = out / "i810_drm_test"
    subprocess.run(["clang", "-std=gnu17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                    "-fsanitize=" + san, "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer",
                    "-I", str(I810 / "include"), str(ROOT / "tests/host/i810_drm_test.c"), str(I810 / "services.c"),
                    # fx-intelops round 4: the owner glue and the libdrm provider, own units
                    "-DI810_DRM_OWNER_HOST", str(I810.parent / "drm_owner.c"), str(I810.parent / "drm_provider.c"),
                    str(I810.parent / "mesa_module.c"),
                    "-o", str(binary)], check=True, timeout=600)
    subprocess.run([str(binary)], check=True, timeout=600)


def device_claim_test():
    """fx-intelops round 9 item 14: sdk/mesa/device.c, unchanged, against the
    module's shared-heap claim (-ESTALE): replay of every uploaded granule
    from the process's RAM image and a bounded retry
    (tests/host/mesa_device_claim_test.c). ASan+UBSan, leak checking on."""
    out = ROOT / "build/host/mesa-device-claim"
    out.mkdir(parents=True, exist_ok=True)
    binary = out / "mesa_device_claim_test"
    subprocess.run(["clang", "-std=gnu17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-fno-omit-frame-pointer", "-I", str(ROOT / "sdk/mesa"),
                    "-I", str(ROOT / "src/kernel/include"), str(ROOT / "sdk/mesa/device.c"),
                    str(ROOT / "tests/host/mesa_device_claim_test.c"), "-o", str(binary)], check=True, timeout=600)
    subprocess.run([str(binary)], check=True, timeout=600)


def kernel_objects():
    build = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))
    flags = build["CFLAGS"]
    recipe = runpy.run_path(str(I810 / "build.py"))
    out = ROOT / "build/host/i810-drm-kernel"
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for c in recipe["sources"]():
        o = out / ("i810_drm_" + c.stem + ".o")
        subprocess.run(["clang", *flags, "-fstack-usage", *recipe["flags"](), *recipe["includes"](), "-c", str(c),
                        "-o", str(o)], check=True, timeout=600)
        objs.append(o)
    combined = recipe["combine"](lambda a: subprocess.run(a, check=True, timeout=600), objs, out / "i810_drm.o")
    rows = subprocess.check_output(["nm", "-g", "--defined-only", str(combined)], text=True).splitlines()
    exported = [r.split()[2] for r in rows if len(r.split()) == 3]
    assert exported and all(s.startswith("ci810_") for s in exported), exported
    undefined = sorted(r.split()[-1] for r in subprocess.check_output(["nm", "-u", str(combined)], text=True).splitlines())
    allowed = {"__divdi3", "__udivdi3", "memcpy", "memset", "__stack_chk_fail", "__stack_chk_guard"}
    assert set(undefined) <= allowed, set(undefined) - allowed
    for su in out.glob("*.su"):
        for line in su.read_text().splitlines():
            assert int(line.split("\t")[1]) <= 4096, line
    dis = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", str(combined)], capture_output=True, text=True,
                         check=True, timeout=600).stdout
    bad = build["module_audit"](dis)
    assert not bad, bad[:8]
    print(f"i810 DRM module: i686 kernel objects, combine exports {len(exported)} ci810_* only, undefined "
          f"{undefined}, frames <= 4 KiB, no FPU/SIMD PASS", flush=True)


if __name__ == "__main__":
    if "--kernel-only" not in sys.argv:
        host_test("--ubsan" in sys.argv)
        device_claim_test()
    kernel_objects()
