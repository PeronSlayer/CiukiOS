"""fx-gpuplat rounds 2-3: the shared Linux v6.1.100 DRM service layer
(docs/design/gpu-platform-complete.md, sections 4 and 5).

Round 3 adds TTM (drivers/gpu/drm/ttm, every unit of its Makefile with
CONFIG_AGP), drm_vblank.c and drm_vblank_work.c, and the glue mem.c (page,
DMA and io-mapping service, shrinkers, client-mapping collector), irq.c
(request_irq on the owner's line or polled, the linuxdrm_irq seam,
interrupt masking), firmware.c (request_firmware family) and agp.c (the
upstream agp_* API over the agpgart port's seam).

The upstream units of third_party/linux-drm-6.1.100 (the DRM core: drm_drv.c,
drm_file.c, drm_ioctl.c, drm_auth.c, drm_gem.c, drm_vma_manager.c, drm_mm.c,
drm_managed.c, drm_print.c; the fences: dma-fence.c, dma-fence-array.c,
dma-fence-chain.c, dma-fence-unwrap.c, dma-resv.c; the libraries: lib/idr.c, lib/radix-tree.c,
lib/xarray.c, lib/rbtree.c) are compiled unmodified against the Linux
service headers of include/ (include/ciuki_linuxdrm.h). port.c implements
those services, device.c the seam (linuxdrm.h) and the registration it
replaces, excluded.c the recorded refusals of the units a later round or a
family lane provides. scripts/linuxdrm_combine.py links everything into one
relocatable object: the seam linuxdrm_* keeps its names, every Linux name is
renamed into the linuxdrm__ namespace for the whole modules that link
against it (combine_module).

The CiukiOS side, the V/drm/drm.h driver linuxdrm_ciuki_driver, is
adapter.c: a normal kernel file (it includes kernel headers, never Linux
ones) that the family owner registers its device with.

Kernel link: added to scripts/build_kernel.py by the first family lane whose
module consumes the layer (doc section 10, round 3): until then no kernel
code calls it. tests/host/test_linuxdrm.py compiles it with the kernel's
flags and checks the combined object."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import importlib.util

ROOT = Path(__file__).resolve().parents[5]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-drm-6.1.100"
DRM = LINUX / "drivers/gpu/drm"
DMABUF = LINUX / "drivers/dma-buf"
CORE_UNITS = ("drm_drv.c", "drm_file.c", "drm_ioctl.c", "drm_auth.c", "drm_gem.c", "drm_vma_manager.c",
              "drm_mm.c", "drm_managed.c", "drm_print.c",
              # round 3 (doc 4.7): vblank counters, events and workers
              "drm_vblank.c", "drm_vblank_work.c",
              # fx-chromeh6 part 3: drm-$(CONFIG_PCI) += drm_pci.o
              # (drivers/gpu/drm/Makefile:30), drm_set_busid's PCI bus id
              "drm_pci.c")
# Round 3 (doc 4.4): TTM compiled once (drivers/gpu/drm/ttm/Makefile: ttm-y
# plus ttm-$(CONFIG_AGP) += ttm_agp_backend.o).
TTM_UNITS = ("ttm_tt.c", "ttm_bo.c", "ttm_bo_util.c", "ttm_bo_vm.c", "ttm_module.c", "ttm_execbuf_util.c",
             "ttm_range_manager.c", "ttm_resource.c", "ttm_pool.c", "ttm_device.c", "ttm_sys_manager.c",
             "ttm_agp_backend.c")
# fx-nv30 round 4 (amendment 9 of gpu-platform-complete.md, lead decision 7
# of fx-nv30 round 4): the GEM helpers of TTM drivers (drivers/gpu/drm/
# Makefile: drm_ttm_helper-y := drm_gem_ttm_helper.o), compiled once here
# for every TTM module (nouveau takes their addresses, nouveau_gem.c:215-217,
# nouveau_drm.c:1269).
TTM_HELPER_UNITS = ("drm_gem_ttm_helper.c",)
# fx-gpuplat round 5 (doc 14.3): the DMA pool allocator (mm/Makefile:
# obj-$(CONFIG_DMA_POOL) += dmapool.o), compiled once for every module that
# carves small coherent blocks (vmwgfx_cmdbuf.c's command-buffer headers).
MM_UNITS = ("dmapool.c",)
FENCE_UNITS = ("dma-fence.c", "dma-fence-array.c", "dma-fence-chain.c", "dma-fence-unwrap.c", "dma-resv.c")
LIB_UNITS = ("idr.c", "radix-tree.c", "xarray.c", "rbtree.c")
# Round 4 (doc 13.2): the KMS object core as drivers/gpu/drm/Makefile v6.1.100
# builds it: the mode-setting units of drm-y and every unit of
# drm_kms_helper-y (drm_fb_helper.o only with CONFIG_DRM_FBDEV_EMULATION, off:
# the display owner keeps the console, doc 4.8), with what they link:
# drivers/video/hdmi.c (CONFIG_HDMI), lib/sort.c, lib/list_sort.c, and the
# DDC bit-banging algorithm the modules' i2c buses use (drivers/i2c/algos/
# i2c-algo-bit.c, CONFIG_I2C_ALGOBIT).
KMS_UNITS = ("drm_crtc.c", "drm_fourcc.c", "drm_modes.c", "drm_edid.c", "drm_displayid.c", "drm_modeset_lock.c",
             "drm_atomic.c", "drm_bridge.c", "drm_framebuffer.c", "drm_connector.c", "drm_blend.c", "drm_encoder.c",
             "drm_mode_object.c", "drm_property.c", "drm_plane.c", "drm_color_mgmt.c", "drm_dumb_buffers.c",
             "drm_mode_config.c", "drm_lease.c", "drm_writeback.c", "drm_client.c", "drm_client_modeset.c",
             "drm_atomic_uapi.c")
KMS_HELPER_UNITS = ("drm_bridge_connector.c", "drm_crtc_helper.c", "drm_encoder_slave.c", "drm_flip_work.c",
                    "drm_probe_helper.c", "drm_plane_helper.c", "drm_atomic_helper.c", "drm_kms_helper_common.c",
                    "drm_simple_kms_helper.c", "drm_modeset_helper.c", "drm_gem_atomic_helper.c",
                    "drm_gem_framebuffer_helper.c", "drm_atomic_state_helper.c", "drm_damage_helper.c",
                    "drm_format_helper.c", "drm_self_refresh_helper.c", "drm_rect.c")
KMS_EXTRA = ("drivers/video/hdmi.c", "lib/sort.c", "lib/list_sort.c", "lib/llist.c", "drivers/i2c/algos/i2c-algo-bit.c")
# Listed changes to upstream code (third_party/linux-drm-6.1.100/PATCHES.md,
# "Patches", round 5): unified diffs against the vendored tree, applied
# exactly (--fuzz=0) to a copy in build/external that every build of the
# layer compiles in place of the vendored file; the vendored files stay
# byte-identical to the release archive. N8 (lead decision, round 5): an
# object moved back into TT is bound into the GATT again.
PATCHES = {"drivers/gpu/drm/ttm/ttm_agp_backend.c": ("0001-ttm-agp-rebind-after-unbind.patch",),
           "drivers/gpu/drm/drm_encoder_slave.c": ("0002-encoder-init-unwind.patch",),
           "drivers/gpu/drm/drm_drv.c": ("0002-drm-minor-failed-device.patch",)}
PATCHED = ROOT / "build/external/linux-drm-6.1.100-ciuki"
GLUE = ("port.c", "device.c", "excluded.c", "mem.c", "irq.c", "firmware.c", "agp.c", "map.c", "kms.c", "shmem.c", "dmi.c", "acpi.c",
        "backlight.c")
# fx-intelops round 2 (lead decisions 4c and item 5): the ACPI backlight-type
# detection, drivers/acpi/video_detect.c of Linux v6.1.100 with its DMI quirk
# table, compiled whole (drivers/acpi/Makefile: video-objs += acpi_video.o
# video_detect.o; acpi_video.c, the ACPI video bus driver, is the kernel's:
# src/kernel/acpi/video.c) from third_party/linux-acpi-6.1.100, with that
# package's headers (acpi/video.h, linux/apple-gmux.h,
# linux/platform_data/x86/nvidia-wmi-ec-backlight.h) and the layer's ACPI
# glue headers (acpi_include: linux/acpi.h, linux/pci.h, linux/pnp.h,
# linux/backlight.h) ahead of the layer's include path for that unit only.
# CONFIG_ACPI_VIDEO is set for it (DRM_I915 selects ACPI_VIDEO with ACPI:
# drivers/gpu/drm/i915/Kconfig 22-29); CONFIG_APPLE_GMUX is not (no gmux
# driver: apple-gmux.h's own !CONFIG_APPLE_GMUX branch answers false).
LINUX_ACPI = ROOT / "third_party/linux-acpi-6.1.100"
ACPI_UNITS = ("drivers/acpi/video_detect.c",)
ACPI_INCLUDE = HERE / "acpi_include"
SEAM = ("linuxdrm_*",)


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
    return ([DRM / n for n in CORE_UNITS] + [DRM / "ttm" / n for n in TTM_UNITS] +
            [DRM / n for n in TTM_HELPER_UNITS] + [LINUX / "mm" / n for n in MM_UNITS] +
            [DMABUF / n for n in FENCE_UNITS] + [LINUX / "lib" / n for n in LIB_UNITS] +
            [DRM / n for n in KMS_UNITS + KMS_HELPER_UNITS] + [LINUX / n for n in KMS_EXTRA] +
            [LINUX_ACPI / n for n in ACPI_UNITS])


def upstream():
    """The upstream units, a patched copy in place of each unit PATCHES
    lists."""
    return [patched(f) if f.is_relative_to(LINUX) and f.relative_to(LINUX).as_posix() in PATCHES else f
            for f in _vendored_upstream()]


def sources():
    import runpy
    runpy.run_path(str(HERE / 'dmi_generate.py'))['generate']()
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"linuxdrm: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-I", str(LINUX / "ciuki"), "-I", str(LINUX / "include"),
            "-I", str(LINUX / "include/uapi"), "-I", str(DRM)]


def unit_name(source) -> str:
    return Path(source).stem.replace("-", "_")


def flags(source=None):
    """Linux v6.1.100 builds these files as gnu11 with -fno-strict-aliasing,
    -fno-strict-overflow and -fno-delete-null-pointer-checks (Makefile
    KBUILD_CFLAGS; the kernel flags already carry -fno-strict-aliasing); the unmodified sources do not clear the
    kernel's -Wall -Wextra -Werror, so the warnings they raise are disabled
    for the upstream units only (the glue keeps every warning but
    -Wunused-parameter, which the kernel flags already disable)."""
    out = ["-std=gnu11", "-D__KERNEL__", "-fno-delete-null-pointer-checks", "-fno-strict-overflow"]
    if source is not None:
        out.append(f"-DCIUKI_LDRM_UNIT={unit_name(source)}")
    if source is not None and Path(source).parent == HERE:
        return out + ["-Wno-missing-field-initializers"]
    # Round 4: lib/sort.c names a struct member swap and includes no header
    # that defines Linux's swap() macro (PATCHES.md).
    if source is not None and Path(source).name == "sort.c":
        out.append("-DCIUKI_LDRM_NO_SWAP")
    if source is not None and Path(source).resolve().is_relative_to(LINUX_ACPI):
        out += ["-I", str(ACPI_INCLUDE), "-I", str(LINUX_ACPI / "include"), "-DCONFIG_ACPI_VIDEO=1"]
    # Kbuild force-includes include/linux/compiler_types.h into every unit
    # (scripts/Makefile.lib c_flags); drm_atomic_uapi.c's first header,
    # drm_atomic_uapi.h, relies on it for __must_check.
    if source is not None and Path(source).name == "drm_atomic_uapi.c":
        out += ["-include", "linux/compiler_types.h"]
    # fx-chromeh6 part 3: drm_pci.c reads PCI_SLOT/PCI_FUNC and
    # pci_domain_nr (include/uapi/linux/pci.h, include/linux/pci.h), which
    # each module port defines for itself; the layer header gives them to
    # this unit only.
    if source is not None and Path(source).name == "drm_pci.c":
        out.append("-DCIUKI_LDRM_PCI_UNIT")
    return out + ["-Wno-sign-compare", "-Wno-unused-function", "-Wno-unused-variable",
                  "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable",
                  "-Wno-unused-const-variable", "-Wno-unneeded-internal-declaration",
                  "-Wno-shift-negative-value", "-Wno-pointer-sign", "-Wno-unknown-warning-option",
                  "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-unused-label", "-Wno-unused-value",
                  "-Wno-address-of-packed-member", "-Wno-tautological-constant-out-of-range-compare",
                  "-Wno-default-const-init-field-unsafe", "-Wno-default-const-init-var-unsafe",
                  "-Wno-unused-but-set-parameter"]


def _combine_helper():
    spec = importlib.util.spec_from_file_location("linuxdrm_combine", ROOT / "scripts/linuxdrm_combine.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy", nm="llvm-nm"):
    """The library object (scripts/linuxdrm_combine.py combine_library);
    returns the output path. The renamed names are in <output>.symbols for
    combine_module of each whole module."""
    _combine_helper().combine_library(run, objects, output, SEAM, linker, objcopy, nm)
    return output
