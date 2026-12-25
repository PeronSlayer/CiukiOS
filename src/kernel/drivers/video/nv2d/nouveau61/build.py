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
the design document's section 15.6 lists the services they call.

Round 4 (lead decision 7): the port is a whole module of the shared Linux
DRM layer (src/kernel/drivers/video/linuxdrm). Every unit, nvkm/nvif and
the nouveau DRM units of DRM_UNITS alike, is compiled with
include/ciuki_nv61_linux.h forced first, which includes the layer's
ciuki_linuxdrm.h and adds only the nouveau-specific services (MMIO through
the owner, the PCI device model, I2C, DMI, VGA ports, the recorded
PM/switcheroo no-ops); the layer's lib/rbtree.c, DRM core, GEM, TTM and
fences are linked, not compiled again. combine_module() links the module
against the layer's combined object: references to the layer take its
linuxdrm__ namespace and only nv61_* stay global."""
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
# Round 4: the nouveau DRM units (drivers/gpu/drm/nouveau/Kbuild nouveau-y of
# the DRM interface, buffer objects, fences and channels; the pre-NV50 parts
# only, as Kbuild builds them for every chip).
DRM_UNITS = ("nouveau_drm.c", "nouveau_abi16.c", "nouveau_bo.c", "nouveau_bo0039.c", "nouveau_chan.c",
             "nouveau_dma.c", "nouveau_fence.c", "nv04_fence.c", "nv10_fence.c", "nv17_fence.c", "nouveau_gem.c",
             "nouveau_mem.c", "nouveau_ttm.c", "nouveau_vmm.c", "nouveau_sgdma.c", "nouveau_nvif.c",
             "nouveau_usif.c", "nouveau_prime.c")
LATER = {
    4: _units("nvkm/engine/disp", "base chan conn head ior outp nv04 rootnv04 udisp uconn uoutp")
       + ("nouveau_display.c", "nouveau_connector.c", "nouveau_fbcon.c", "nv04_fbcon.c", "nouveau_bios.c",
          "nouveau_backlight.c", "nouveau_acpi.c", "nouveau_hwmon.c", "nouveau_vga.c")
       + _units("dispnv04", "arb crtc cursor dac dfp disp hw overlay tvmodesnv17 tvnv04 tvnv17")
       + _units("nvif", "conn disp outp"),
}
# Round 9 (directive "Round 9": KMS, dispnv04 on fx-gpuplat's KMS core;
# design section 21.5): the display units of LATER[4] the module links
# (DISPLAY, part of upstream() since the bring-up's first step, in place of
# excluded.c's nv04_disp_new and excluded_drm.c's headless
# nouveau_display_create; their NV50+/DisplayPort and fbcon references are
# excluded.c/excluded_drm.c's recorded refusals and no-ops). DISPLAY_OWNER
# are the LATER[4] units whose service the nv2d owner keeps (their entry
# points stay excluded_drm.c's recorded no-ops), each with its reason.
DISPLAY_OWNER = {
    # fx-nvops final round: Kbuild links it (nouveau-y), but its init runs
    # drm_helper_disable_unused_functions (nouveau_fbcon.c:583) even with
    # CONFIG_DRM_FBDEV_EMULATION off, which switches off every CRTC without
    # a bound connector (drm_crtc_helper.c) -- the CRTC the owner scans out
    # from at bind. The module never commits a mode (OBJECTS policy).
    "nouveau_fbcon.c": "fbdev emulation stays off: the owner keeps the console and the scanout (gpu-platform-complete.md 13.2)",
    "nv04_fbcon.c": "the fbcon acceleration of nouveau_fbcon.c (fbdev emulation off)",
    "nouveau_backlight.c": "backlight class device (laptop panels): the owner's power interface",
    "nouveau_acpi.c": "ACPI _DSM/_ROM/MXM and Optimus: CiukiOS's ACPI owner (no switcheroo); LVDS EDID/lid calls use acpi.c owner adapters",
}
# fx-nvops final round: nouveau_hwmon.c (CONFIG_HWMON, the module's hwmon
# class core hwmon.c) and nouveau_vga.c (CONFIG_VGA_ARB and
# CONFIG_VGA_SWITCHEROO off: upstream's own inline stubs of vgaarb.h and
# vga_switcheroo.h, as in the i915 port) are linked.
DISPLAY = tuple(u for u in LATER[4] if u not in DISPLAY_OWNER)
# Complete external encoder modules used by dispnv04. The shared layer
# supplies explicit I2C device/driver lifetime; device.c registers these
# original drivers before probe and unregisters them after display removal.
DISPLAY_I2C = tuple(LINUX / "drivers/gpu/drm/i2c" / n for n in ("ch7006_drv.c", "ch7006_mode.c", "sil164_drv.c"))


def display_sources():
    """Original external encoder units, linked by upstream() and audited separately."""
    return list(DISPLAY_I2C)
# lib/rbtree.c is the shared layer's (round 4: linked, never compiled twice);
# round 7: so is drivers/i2c/algos/i2c-algo-bit.c (fx-gpuplat round 4 compiles
# it once in the layer, linuxdrm/build.py KMS_EXTRA, with the I2C core).
# Round 8: both, and linux/rbtree*.h, are no longer vendored in
# third_party/linux-nouveau-6.1.100 (byte-identical copies of the layer's
# third_party/linux-drm-6.1.100 files; UPSTREAM.json shared_with_layer).
LIB = ()
LAYER = ROOT / "src/kernel/drivers/video/linuxdrm"
# Round 3: verify.c, the CiukiOS pushbuffer verifier (gpuplat D5; methods.h is
# generated from the Mesa 21.3.9 rnndb headers by gen_methods.py).
# Round 4: vpush.c, the verified submissions of listed changes 1 and 2.
# Final round: hwmon.c, drivers/hwmon/hwmon.c's registration for nouveau_hwmon.c.
GLUE = ("port.c", "pci.c", "excluded.c", "excluded_drm.c", "device.c", "verify.c", "vpush.c", "acpi.c", "hwmon.c")


def upstream():
    return [NOUVEAU / u for u in ROUND1 + ROUND2 + DRM_UNITS + DISPLAY] + list(DISPLAY_I2C) + list(LIB)


# Round 4: the listed changes to upstream units
# (third_party/linux-nouveau-6.1.100/PATCHES.md). The vendored files stay
# byte-identical to the release archive (SHA256SUMS); the build compiles a
# patched copy written under PATCHED by apply_patch, which applies each
# unified diff of patches/ exactly (every context and removed line must
# match at its recorded line, no fuzz, no offset), so a patch that no longer
# fits its file stops the build instead of drifting.
PATCHES = {
    "nouveau_gem.c": "0001-gem-pushbuf-verified-copies.patch",
    "nouveau_abi16.c": "0002-abi16-channel-verifier-fini.patch",
    "nvif/driver.c": "0003-nvif-driver-fini-optional.patch",
    # Round 5: engine objects created through NVIF on an abi16 channel.
    "nouveau_usif.c": "0004-usif-verifier-objects.patch",
    # Owner services without changing CONFIG_ACPI-dependent DRM layouts.
    "nouveau_connector.c": "0005-connector-owner-acpi.patch",
}
PATCHED = ROOT / "build/nouveau61-patched"
ENCODER_PATCHES = {"drivers/gpu/drm/i2c/ch7006_drv.c": "0006-ch7006-allocation-failure.patch"}


def apply_patch(text: str, patch: str) -> str:
    """Applies a unified diff (one file) to text exactly; raises ValueError."""
    old = text.splitlines(keepends=True)
    out, at = [], 0
    lines = patch.splitlines(keepends=True)
    i = 0
    while i < len(lines) and not lines[i].startswith("@@"):
        i += 1
    if i == len(lines):
        raise ValueError("no hunk")
    while i < len(lines):
        head = lines[i]
        if not head.startswith("@@ -"):
            raise ValueError(f"bad hunk header {head!r}")
        start = int(head.split()[1][1:].split(",")[0])
        start = max(start, 1) - 1
        if start < at:
            raise ValueError("overlapping hunks")
        out += old[at:start]
        at = start
        i += 1
        while i < len(lines) and not lines[i].startswith("@@"):
            tag, body = lines[i][0], lines[i][1:]
            if tag in " -":
                if at >= len(old) or old[at] != body:
                    raise ValueError(f"context mismatch at line {at + 1}: {body!r}")
                if tag == " ":
                    out.append(body)
                at += 1
            elif tag == "+":
                out.append(body)
            elif tag != "\\":
                raise ValueError(f"bad line {lines[i]!r}")
            i += 1
    return "".join(out + old[at:])


def patched(unit: str) -> Path:
    """The compiled copy of a listed unit (written only when it changes)."""
    src = NOUVEAU / unit
    text = apply_patch(src.read_text(), (HERE / "patches" / PATCHES[unit]).read_text())
    dst = PATCHED / "drivers/gpu/drm/nouveau" / unit
    if not dst.is_file() or dst.read_text() != text:
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(text)
    return dst


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"nouveau61 port: missing {missing}")
    out = []
    for f in files:
        try:
            unit = str(f.relative_to(NOUVEAU))
        except ValueError:
            unit = None
        if unit in PATCHES:
            out.append(patched(unit))
        elif f in DISPLAY_I2C and f.relative_to(LINUX).as_posix() in ENCODER_PATCHES:
            rel = f.relative_to(LINUX).as_posix()
            text = apply_patch(f.read_text(), (HERE / "patches" / ENCODER_PATCHES[rel]).read_text())
            dst = PATCHED / rel
            if not dst.is_file() or dst.read_text() != text:
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_text(text)
            out.append(dst)
        else:
            out.append(f)
    return out


def includes():
    """The Kbuild include order of drivers/gpu/drm/nouveau (include,
    include/nvkm, nvkm, the driver directory), after the service headers;
    the layer's include directories supply linux/rbtree*.h (round 8: the
    module's own copies are gone)."""
    # Round 4: the module's own one-line headers (only those the layer does
    # not provide), then the layer's include order (linuxdrm/build.py
    # includes()), then the nouveau Kbuild order; LINUX/include supplies
    # the nouveau uapi header and the I2C encoder headers.
    return ["-I", str(HERE / "include"), "-I", str(HERE), *_layer().includes(), "-I", str(NOUVEAU / "include"),
            "-I", str(NOUVEAU / "include/nvkm"), "-I", str(NOUVEAU / "nvkm"), "-I", str(NOUVEAU),
            "-I", str(LINUX / "include"), "-I", str(LINUX / "include/uapi"),
            "-I", str(LINUX / "drivers/gpu/drm/i2c"),
            # include/uapi/drm/nouveau_drm.h includes "drm.h" beside it
            # (Linux's uapi directory); the shared tree's copy is that file.
            "-idirafter", str(ROOT / "third_party/linux-drm-6.1.100/include/uapi/drm")]


def _layer():
    import importlib.util
    spec = importlib.util.spec_from_file_location("linuxdrm_recipe", LAYER / "build.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def unit_name(source) -> str:
    """A unit's name for its module_init entry: its path below the nouveau
    directory (or the glue's stem), '/' and '-' as '_'; a patched copy keeps
    its upstream unit's name."""
    path = Path(source)
    try:
        rel = path.relative_to(PATCHED / "drivers/gpu/drm/nouveau")
        return str(rel.with_suffix("")).replace("/", "_").replace("-", "_")
    except ValueError:
        pass
    try:
        rel = path.relative_to(NOUVEAU)
    except ValueError:
        return "nv61_" + path.stem.replace("-", "_")
    return str(rel.with_suffix("")).replace("/", "_").replace("-", "_")


def flags(source=None):
    """Linux v6.1 builds these files as GNU C11 with -fno-strict-aliasing,
    -fno-delete-null-pointer-checks and without -Wextra; the unmodified
    sources do not clear the kernel's -Wall -Wextra -Werror, so the warnings
    they raise are disabled for the port's units only (the glue keeps them)."""
    out = ["-std=gnu11", "-D__KERNEL__", "-fno-delete-null-pointer-checks", "-fno-strict-aliasing",
           "-fno-strict-overflow", "-include", str(HERE / "include/ciuki_nv61_linux.h"),
           # module_init/module_exit entries are named after the unit
           # (ciuki_linuxdrm.h ldrm_init_<unit>): nouveau_drm.c's is
           # ldrm_init_nouveau_drm.
           f"-DCIUKI_LDRM_UNIT={unit_name(source)}" if source is not None else "-DCIUKI_LDRM_UNIT=unit",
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
    # Round 9: the drm/i2c encoder drivers are other Linux modules (their
    # module parameters keep their own namespace, ciuki_nv61_linux.h).
    if source is not None and Path(source).parent in (LINUX / "drivers/gpu/drm/i2c", PATCHED / "drivers/gpu/drm/i2c"):
        out.append("-DCIUKI_NV61_OTHER_MODULE")
    # Round 9 (display linked): nouveau_bios.c's entry points are renamed in
    # that unit only (no source change; PATCHES.md "Build-time adaptations"),
    # so excluded_drm.c's nouveau_bios_init/_takedown keep the owner's VRAM
    # reservation in their slot and call them (BIOS_RENAMES).
    if source is not None and Path(source) == NOUVEAU / "nouveau_bios.c":
        out += [f"-D{old}={new}" for old, new in BIOS_RENAMES.items()]
    # The original lid condition needs only BUTTON. CONFIG_ACPI changes
    # nouveau_drm's layout and must stay consistent across every unit.
    if source is not None and unit_name(source) == "nouveau_connector":
        out += ["-DCONFIG_ACPI_BUTTON"]
    return out


# Round 9: the build rename of nouveau_bios.c (flags above).
BIOS_RENAMES = {"nouveau_bios_init": "ciuki_nv61_bios_init_upstream",
                "nouveau_bios_takedown": "ciuki_nv61_bios_takedown_upstream"}


EXPORTS = ("nv61_*",)


def combine(run, objects, output, library, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy",
            nm="llvm-nm"):
    """The whole module against the shared layer (scripts/linuxdrm_combine.py
    combine_module): references to the layer's names (`library`, the
    names its combine_library renamed) take the linuxdrm__ namespace, the
    module may define none of them, and only the seam stays global."""
    return _layer()._combine_helper().combine_module(run, objects, output, EXPORTS, library, linker, objcopy, nm)
