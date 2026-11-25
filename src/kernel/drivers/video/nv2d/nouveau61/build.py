"""fx-nv30: the Linux stable v6.1.100 nouveau port for NV30/NV40
(docs/design/f7-family-nvidia-nv30.md).

Round 1 compiles the nvkm and nvif units of the hardware submission path
(core, device, DMA objects, FIFO, PGRAPH, software engine, instance memory,
MMU, framebuffer/RAM, MC, timer, bus and PCI subdevices) and lib/rbtree.c,
unmodified, against the Linux service headers of include/
(ciuki_nv61_linux.h). port.c implements those services, excluded.c the
constructors of every subdevice and engine outside this round's unit list
(each returns -ENODEV, the value nvkm_device_ctor treats as "not present"),
and device.c the seam (nv61.h). Everything is linked into one relocatable
object that exports only nv61_*, so the Linux v3.3 port of nv2d/mesa
(NV04-NV2x) and this port never share a symbol.

Round 2 adds the VBIOS, devinit, clock, GPIO, I2C, thermal, voltage, AGP,
MPEG and performance-counter units (ROUND2) and drivers/i2c/algos/
i2c-algo-bit.c. Units not yet compiled are listed in LATER with the round
that adds them.

Round 3 adds the CiukiOS pushbuffer verifier (verify.c, exports nv61_vfy_*).
The nouveau DRM units of LATER[3] wait for the shared GPU platform's DRM
core, GEM, dma-fence/resv and TTM (fx-gpuplat rounds 2-3, not landed here);
the design document's section 15.6 lists the services they call."""
# SPDX-License-Identifier: MIT
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-nouveau-6.1.100"
NOUVEAU = LINUX / "drivers/gpu/drm/nouveau"


def _units(prefix, names):
    return tuple(f"{prefix}/{n}.c" for n in names.split())


# Round 1: the hardware submission path (paths relative to NOUVEAU).
NVKM_CORE = _units("nvkm/core", "client engine enum event firmware gpuobj ioctl memory mm notify object oproxy option ramht subdev")
NVKM_ENGINE = (
    _units("nvkm/engine/device", "base pci user ctrl acpi")
    + _units("nvkm/engine/dma", "base nv04 user usernv04")
    + _units("nvkm/engine/fifo", "base chan nv04 nv10 nv17 nv40 dmanv04 dmanv10 dmanv17 dmanv40")
    + _units("nvkm/engine/gr", "base nv04 nv10 nv20 nv30 nv34 nv35 nv40 nv44 ctxnv40")
    + _units("nvkm/engine/sw", "base chan nv04 nv10 nvsw")
)
NVKM_SUBDEV = (
    _units("nvkm/subdev/bar", "base")
    + _units("nvkm/subdev/bus", "base nv04 nv31 hwsq")
    + _units("nvkm/subdev/fb", "base nv04 nv10 nv1a nv20 nv25 nv30 nv35 nv36 nv40 nv41 nv44 nv46 nv47 nv49 nv4e "
             "ram ramnv04 ramnv10 ramnv1a ramnv20 ramnv40 ramnv41 ramnv44 ramnv49 ramnv4e")
    + _units("nvkm/subdev/instmem", "base nv04 nv40")
    + _units("nvkm/subdev/mc", "base nv04 nv11 nv17 nv44")
    + _units("nvkm/subdev/mmu", "base nv04 nv41 nv44 mem memnv04 umem ummu uvmm vmm vmmnv04 vmmnv41 vmmnv44")
    + _units("nvkm/subdev/pci", "base nv04 nv40 nv46 nv4c pcie")
    + _units("nvkm/subdev/timer", "base nv04 nv40 nv41")
    + _units("nvkm/subdev/top", "base")
)
NVIF = _units("nvif", "client device driver mem mmu notify object user userc361 vmm")
ROUND1 = NVKM_CORE + NVKM_ENGINE + NVKM_SUBDEV + NVIF

# The complete module (design document, "Kernel port plan"): what each later
# round adds on top of ROUND1. Paths relative to NOUVEAU unless absolute.
# Round 2 (fx-nv30 round 2): VBIOS parsers and shadows, devinit, clocks
# and PLLs, GPIO, I2C (+ the Linux i2c-algo-bit of LIB), thermal, voltage,
# AGP, MPEG, performance counters, nvif fifo/timer.
ROUND2 = (
    _units("nvkm/subdev/bios", "base bit boost conn cstep dcb disp dp extdev fan gpio i2c iccsense image init "
              "M0203 M0205 M0209 mxm npde P0260 pcir perf pll pmu power_budget ramcfg rammap shadow shadowacpi "
              "shadowof shadowpci shadowramin shadowrom therm timing vmap volt vpstate xpio")
       + _units("nvkm/subdev/devinit", "base nv04 nv05 nv10 nv1a nv20")
       + _units("nvkm/subdev/clk", "base nv04 nv40 pllnv04")
       + _units("nvkm/subdev/gpio", "base nv10")
       + _units("nvkm/subdev/i2c", "base bit bus busnv04 busnv4e pad padnv04 padnv4e nv04 nv4e aux")
       + _units("nvkm/subdev/therm", "base fan fannil fanpwm fantog ic nv40 temp")
       + _units("nvkm/subdev/volt", "base gpio nv40")
       + _units("nvkm/subdev/pci", "agp")
       + _units("nvkm/engine/mpeg", "nv31 nv40 nv44")
       + _units("nvkm/engine/pm", "base nv40")
       + _units("nvif", "fifo timer")
       # the VGA register helpers devinit uses (posting check, CR access);
       # the rest of engine/disp is round 4
       + _units("nvkm/engine/disp", "vga"))
LATER = {
    3: ("nouveau_drm.c", "nouveau_abi16.c", "nouveau_bo.c", "nouveau_bo0039.c", "nouveau_chan.c", "nouveau_dma.c",
        "nouveau_fence.c", "nv04_fence.c", "nv10_fence.c", "nv17_fence.c", "nouveau_gem.c", "nouveau_mem.c",
        "nouveau_ttm.c", "nouveau_vmm.c", "nouveau_sgdma.c", "nouveau_nvif.c", "nouveau_usif.c", "nouveau_prime.c"),
    4: _units("nvkm/engine/disp", "base chan conn head ior outp nv04 rootnv04 udisp uconn uoutp")
       + ("nouveau_display.c", "nouveau_connector.c", "nouveau_fbcon.c", "nv04_fbcon.c", "nouveau_bios.c",
          "nouveau_backlight.c", "nouveau_acpi.c", "nouveau_hwmon.c", "nouveau_vga.c")
       + _units("dispnv04", "arb crtc cursor dac dfp disp hw overlay tvmodesnv17 tvnv04 tvnv17")
       + _units("nvif", "conn disp outp"),
}
LIB = (LINUX / "lib/rbtree.c", LINUX / "drivers/i2c/algos/i2c-algo-bit.c")
# Round 3: verify.c, the CiukiOS pushbuffer verifier (gpuplat D5; methods.h is
# generated from the Mesa 21.3.9 rnndb headers by gen_methods.py).
GLUE = ("port.c", "excluded.c", "device.c", "verify.c")


def upstream():
    return [NOUVEAU / u for u in ROUND1 + ROUND2] + list(LIB)


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"nouveau61 port: missing {missing}")
    return files


def includes():
    """The Kbuild include order of drivers/gpu/drm/nouveau (include,
    include/nvkm, nvkm, the driver directory), after the service headers;
    LINUX/include supplies the vendored linux/rbtree*.h."""
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-I", str(NOUVEAU / "include"),
            "-I", str(NOUVEAU / "include/nvkm"), "-I", str(NOUVEAU / "nvkm"), "-I", str(NOUVEAU),
            "-I", str(LINUX / "include")]


def flags(source=None):
    """Linux v6.1 builds these files as GNU C11 with -fno-strict-aliasing,
    -fno-delete-null-pointer-checks and without -Wextra; the unmodified
    sources do not clear the kernel's -Wall -Wextra -Werror, so the warnings
    they raise are disabled for the port's units only (the glue keeps them)."""
    out = ["-std=gnu11", "-D__KERNEL__", "-fno-delete-null-pointer-checks", "-fno-strict-aliasing",
           "-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function", "-Wno-unused-variable",
           "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable", "-Wno-implicit-fallthrough",
           "-Wno-pointer-sign", "-Wno-unused-const-variable", "-Wno-unused-label", "-Wno-format",
           "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-unused-value", "-Wno-tautological-compare",
           "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast", "-Wno-shift-negative-value",
           "-Wno-initializer-overrides", "-Wno-parentheses-equality", "-Wno-self-assign",
           "-Wno-constant-conversion", "-Wno-enum-conversion", "-Wno-incompatible-pointer-types-discards-qualifiers",
           "-Wno-null-pointer-arithmetic", "-Wno-unknown-warning-option", "-Wno-compare-distinct-pointer-types",
           "-Wno-tautological-constant-out-of-range-compare", "-Wno-string-plus-int", "-Wno-empty-body",
           "-Wno-gnu-folding-constant", "-Wno-unused-result", "-Wno-misleading-indentation",
           "-Wno-tautological-pointer-compare", "-Wno-address-of-packed-member", "-Wno-array-parameter",
           "-Wno-single-bit-bitfield-constant-conversion", "-Wno-default-const-init-field-unsafe",
           "-Wno-default-const-init-var-unsafe", "-Wno-gnu-zero-variadic-macro-arguments",
           "-Wno-unknown-pragmas", "-Wno-bitwise-instead-of-logical", "-Wno-enum-enum-conversion"]
    return out


EXPORTS = ("nv61_*",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as nv2d/mesa)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
