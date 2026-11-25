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
              "drm_vblank.c", "drm_vblank_work.c")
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
FENCE_UNITS = ("dma-fence.c", "dma-fence-array.c", "dma-fence-chain.c", "dma-fence-unwrap.c", "dma-resv.c")
LIB_UNITS = ("idr.c", "radix-tree.c", "xarray.c", "rbtree.c")
GLUE = ("port.c", "device.c", "excluded.c", "mem.c", "irq.c", "firmware.c", "agp.c")
SEAM = ("linuxdrm_*",)


def upstream():
    return ([DRM / n for n in CORE_UNITS] + [DRM / "ttm" / n for n in TTM_UNITS] +
            [DRM / n for n in TTM_HELPER_UNITS] +
            [DMABUF / n for n in FENCE_UNITS] + [LINUX / "lib" / n for n in LIB_UNITS])


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"linuxdrm: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-I", str(LINUX / "include"),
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
