"""fx-mesanv stage 2: the Linux v3.3 nouveau DRM port (docs/validation/fx-mesanv.md).

The upstream files in third_party/linux-nouveau-3.3 (the nouveau units of
the NV04-NV2x 3D path, TTM, drm_gem.c, drm_mm.c, drm_hashtab.c,
drm_global.c and lib/rbtree.c) are compiled against the Linux
service headers of include/ (ciuki_nouveau_linux.h, ciuki_nouveau_drm.h).
fx-nvvieux includes the original VBIOS, clock, GPIO, I2C and NV04-NV2x PM units.
The original TTM AGP unit is included once by agp_ttm.c, with listed lifetime
wrappers; agp.c binds its services to the shared requester-owned OS GART.
port.c, pci.c and kms.c implement the matching v3.3 services and lifecycle adapters.
The original KMS object/mode/EDID helpers, NV04-NV2x output units and five
external monitoring drivers with their VID helper build whole, as does the
generic MXM unit (CONFIG_ACPI off for it, as Linux builds it without ACPI).
nouveau_connector.c builds with CONFIG_ACPI/CONFIG_ACPI_BUTTON (acpi_video.h):
acpi.c supplies its LVDS _DDC EDID and lid services from the kernel's cached
ACPI facts. The nine
listed KMS allocation/unwind patches, PM publication unwind, retained PCI PM
and inaccessible-device wait-cancellation patches, and the render-node
flags of the ioctl table (fx-gpunv), are applied to
derived copies (third_party/linux-nouveau-3.3/PATCHES.md). excluded.c retains
Linux fbcon exclusions (the native console owns that lifetime) and NV30+
engine exclusions; pm.c integrates the original retained PCI PM. device.c
implements the seam (nv_mesa.h). Everything is linked
into one relocatable object that exports only nv_mesa_*."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-nouveau-3.3"
DRM = LINUX / "drivers/gpu/drm"
NOUVEAU_UNITS = (
    "nouveau_drv.c", "nouveau_state.c", "nouveau_channel.c", "nouveau_mem.c", "nouveau_object.c",
    "nouveau_irq.c", "nouveau_notifier.c", "nouveau_sgdma.c", "nouveau_dma.c", "nouveau_util.c",
    "nouveau_bo.c", "nouveau_gem.c", "nouveau_ttm.c", "nouveau_ramht.c",
    "nouveau_mm.c", "nouveau_mxm.c", "nv04_timer.c", "nv04_mc.c", "nv04_fb.c", "nv10_fb.c", "nv04_fifo.c",
    "nv10_fifo.c", "nv04_graph.c", "nv10_graph.c", "nv20_graph.c", "nv04_instmem.c",
    "nouveau_bios.c", "nouveau_hw.c", "nouveau_calc.c", "nouveau_gpio.c", "nv10_gpio.c", "nouveau_i2c.c",
    "nouveau_pm.c", "nouveau_volt.c", "nouveau_perf.c", "nouveau_temp.c", "nv04_pm.c",
    "nouveau_display.c", "nouveau_connector.c", "nouveau_dp.c", "nouveau_hdmi.c",
    "nv04_display.c", "nv04_crtc.c", "nv04_dac.c", "nv04_dfp.c", "nv04_tv.c",
    "nv17_tv.c", "nv17_tv_modes.c", "nv04_cursor.c",
)
TTM_UNITS = ("ttm_bo.c", "ttm_bo_util.c", "ttm_bo_manager.c", "ttm_tt.c", "ttm_memory.c",
             "ttm_page_alloc.c", "ttm_module.c")
CORE_UNITS = ("drm_gem.c", "drm_mm.c", "drm_hashtab.c", "drm_global.c", "drm_auth.c",
              "drm_crtc.c", "drm_modes.c", "drm_edid.c", "drm_crtc_helper.c",
              "drm_encoder_slave.c", "drm_dp_i2c_helper.c")
GLUE = ("port.c", "excluded.c", "device.c", "display.c", "fence.c", "bios_platform.c", "agp.c", "agp_ttm.c", "kms.c", "i2c.c", "scanout.c", "pci.c", "monitor.c", "pm.c", "acpi.c")


PATCHES = {
    "drivers/gpu/drm/drm_auth.c": ("drm_auth.c.patch",),
    "drivers/gpu/drm/nouveau/nouveau_drv.c": ("nouveau_drv.c.patch",),
    "drivers/gpu/drm/nouveau/nouveau_pm.c": ("nouveau_pm.c.patch",),
    "drivers/gpu/drm/nouveau/nouveau_state.c": ("nouveau_state.c.patch", "nouveau_bridge.c.patch"),
    # fx-gpunv render minor: the DRM_RENDER_ALLOW flags of Linux v6.1.100
    # nouveau_drm.c nouveau_ioctls[] (1183-1198) on the v3.3 table.
    "drivers/gpu/drm/nouveau/nouveau_channel.c": ("nouveau_channel.c.patch",),
    "drivers/gpu/drm/drm_crtc_helper.c": ("drm_crtc_helper.c.patch",),
    "drivers/gpu/drm/drm_encoder_slave.c": ("drm_encoder_slave.c.patch",),
    'drivers/gpu/drm/i2c/ch7006_drv.c': ('ch7006_drv.c.patch',),
    'drivers/gpu/drm/drm_crtc.c': ('drm_crtc.c.patch', 'drm_crtc_display.c.patch'),
    'drivers/gpu/drm/nouveau/nouveau_display.c': ('nouveau_display.c.patch',),
    'drivers/gpu/drm/nouveau/nv04_crtc.c': ('nv04_crtc.c.patch',),
    'drivers/gpu/drm/nouveau/nv04_display.c': ('nv04_display.c.patch',),
    'drivers/gpu/drm/nouveau/nv04_tv.c': ('nv04_tv.c.patch',),
    'drivers/gpu/drm/nouveau/nv17_tv.c': ('nv17_tv.c.patch',),
}
PATCHED = ROOT / "build/external/linux-nouveau-3.3-ciuki"


def patched(path):
    """The patched copy of a vendored unit (PATCHES), rebuilt when the
    vendored file or a patch changes; `path` is the vendored file."""
    import hashlib
    import json
    import shutil
    import subprocess
    rel = Path(path).relative_to(LINUX).as_posix()
    patches = [HERE / "patches" / n for n in PATCHES[rel]]
    key = hashlib.sha256(Path(path).read_bytes() + b"".join(p.read_bytes() for p in patches)).hexdigest()
    out = PATCHED / rel
    stamp = out.with_name(out.name + ".stamp")
    if out.is_file() and stamp.is_file() and json.loads(stamp.read_text()).get("key") == key:
        return out
    out.parent.mkdir(parents=True, exist_ok=True)
    staging = out.with_name(out.name + ".new")
    shutil.copyfile(path, staging)
    for patch in patches:
        subprocess.run(["patch", "--batch", "--fuzz=0", "--no-backup-if-mismatch", "-i", str(patch), str(staging)],
                       check=True, stdout=subprocess.DEVNULL)
    staging.replace(out)
    stamp.write_text(json.dumps({"key": key}) + "\n")
    return out


def _vendored_upstream():
    return ([DRM / "nouveau" / n for n in NOUVEAU_UNITS] + [DRM / "ttm" / n for n in TTM_UNITS] +
            [DRM / n for n in CORE_UNITS] +
            [DRM / "i2c" / n for n in ("ch7006_drv.c", "ch7006_mode.c", "sil164_drv.c")] + [LINUX / "lib/rbtree.c", LINUX / "lib/list_sort.c"] +
            [LINUX / "drivers/hwmon" / n for n in ("w83l785ts.c", "w83781d.c", "adt7475.c", "f75375s.c", "lm90.c", "hwmon-vid.c")])


def upstream():
    return [patched(f) if f.relative_to(LINUX).as_posix() in PATCHES else f for f in _vendored_upstream()]


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"nouveau port: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-I", str(DRM / "nouveau"), "-I", str(DRM / "i2c"),
            "-I", str(LINUX / "include/drm"), "-I", str(LINUX / "include")]


def flags(source=None):
    """Linux v3.3 builds these files as GNU C (gnu89) without -Wextra and with
    -Wno-sign-compare and -fno-delete-null-pointer-checks. The unmodified
    sources do not clear the kernel's -Wall -Wextra -Werror, so the warnings
    they raise are disabled for the port's units only. nouveau_mem.c calls
    ttm_bo_init_mm through the port (ciuki_nv_ttm_bo_init_mm, port.c), which
    reserves the owner's VRAM ranges before Linux allocates any object."""
    out = ["-std=gnu11", "-D__KERNEL__", "-D__linux__=1", "-fno-delete-null-pointer-checks",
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
           "-Wno-tautological-pointer-compare", "-Wno-address-of-packed-member", "-Wno-array-parameter"]
    if source is not None:
        # module_init/module_exit name the port's entry per unit (ttm_module, nouveau_drv).
        out.append(f"-DCIUKI_NV_MODULE={Path(source).stem}")
    if source is not None and Path(source).name == "nouveau_connector.c":
        # Before bios_access.h, which includes nouveau_drv.h: its CONFIG_ACPI
        # block declares nouveau_acpi_edid (declarations only, no layout).
        out += ["-include", str(HERE / "acpi_video.h")]
    if source is not None and Path(source).name in NOUVEAU_UNITS:
        out += ["-include", str(HERE / "bios_access.h")]
    if source is not None and Path(source).name == "nouveau_drv.c":
        out += ["-Dnouveau_run_vbios_init=ciuki_nv_pm_run_vbios_init",
                "-Dnouveau_irq_postinstall=ciuki_nv_pm_irq_postinstall"]
    if source is not None and Path(source).name == "nouveau_pm.c":
        out += ["-include", str(HERE / "monitor_pm.h")]
    if source is not None and Path(source).name == "hwmon-vid.c":
        out += ["-include", str(HERE / "monitor_cpu.h")]
    if source is not None and Path(source).name == "nouveau_mem.c":
        out += ["-Dttm_bo_init_mm=ciuki_nv_ttm_bo_init_mm",
                "-Dnouveau_mem_vram_fini=ciuki_nv_linux_mem_vram_fini"]
    if source is not None and Path(source).name == "nouveau_bios.c":
        out.append("-Dnouveau_bios_init=ciuki_nv_linux_bios_init")
    if source is not None and Path(source).name == "nv04_timer.c":
        out.append("-Dnv04_timer_read=ciuki_nv_linux_timer_read")
    if source is not None and Path(source).name == "drm_crtc.c":
        out += ["-Ddrm_connector_cleanup=ciuki_nv_linux_connector_cleanup",
                "-Ddrm_mode_page_flip_ioctl=ciuki_nv_linux_mode_page_flip_ioctl"]
    return out


EXPORTS = ("nv_mesa_*",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as drivers/agp)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
