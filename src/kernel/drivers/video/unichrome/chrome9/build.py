"""fx-chromeh6 part 2: the VIA Chrome9 HD (VX900, PCI 1106:7122) DRM module of
rxrbln/via-chrome9 f27a5925 as a whole module of the shared Linux DRM layer
(docs/design/gpu-platform-complete.md sections 4.1 and 12;
docs/validation/fx-chromeh6.md).

Every one of the twelve units the upstream Makefile selects
(third_party/via-chrome9-f27a5925/linux/drivers/gpu/drm/chrome9/Makefile) is
compiled from the pristine import, with the family overlay
include/ciuki_chrome9_overlay.h forced first. The upstream module targets
Linux 7.2; the shared layer is Linux 6.1.100. The overlay supplies the 7.2
kernel interfaces the units use on top of the layer's 6.1.100 services (the
allocation helpers kzalloc_obj & co., drm_gem_is_imported, the 7.2 shmem
helper spellings that map to the 6.1.100 helper's own locking, the PCI
function, VGA arbitration and legacy VGA ports through the display owner,
uniprocessor SMP and kernel-thread answers, x86 CLFLUSH through the owner,
writeq/readq of the 64-bit host build, debugfs/sysfs registration as
records), each with the upstream definition it follows. Four interface
differences the overlay cannot express (a 6.1.100 structure field or
callback type) are unified diffs in patches/, applied exactly (--fuzz=0)
to copies in build/external; the import stays byte-identical. Every
difference from Linux is listed in third_party/via-chrome9-f27a5925/
PATCHES.md, section "fx-chromeh6 part 2".

DRM helper units the module links that the layer does not compile come
from third_party/linux-chrome9-support (pristine, verified upstream files,
UPSTREAM.json there): the Linux 6.1.100 GEM shmem and DMA helpers
(drm_shmem_helper and drm_dma_helper of drivers/gpu/drm/Makefile),
lib/xxhash.c (CONFIG_XXHASH, selected by the module's Kconfig), the Linux
7.2 drm_exec.c (CONFIG_DRM_EXEC; drm_exec appeared in 6.6 and compiles
unchanged on the 6.1.100 reservation core) and the 7.2
drm_dumb_buffers.c for drm_mode_size_dumb (its other entry points renamed
away, UNIT_DEFINES).

glue.c implements the overlay (PCI, owner MMIO/port/CLFLUSH accessors, VGA
arbitration, module references, kernel threads, sysfs/debugfs records,
scatterlists, PRIME refusals, remap_pfn_range through the layer's fault
service); device.c is the seam (chrome9_port.h): the struct linuxdrm_module
and the probe/remove glue around chrome9_pci_probe/chrome9_pci_remove.

combine(): scripts/linuxdrm_combine.py combine_module against the layer's
library object: only chrome9_port_* stays global."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import importlib.util

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
UPSTREAM = ROOT / "third_party/via-chrome9-f27a5925"
CHROME9 = UPSTREAM / "linux/drivers/gpu/drm/chrome9"
SUPPORT = ROOT / "third_party/linux-chrome9-support"
SUPPORT61 = SUPPORT / "linux-6.1.100"
SUPPORT72 = SUPPORT / "linux-7.2"
LAYER = ROOT / "src/kernel/drivers/video/linuxdrm"
# chrome9-y of the upstream Makefile, in its order.
CHROME9_UNITS = ("chrome9_cbu.c", "chrome9_drv.c", "chrome9_engine.c", "chrome9_fragment.c", "chrome9_gem.c",
                 "chrome9_kms.c", "chrome9_progcache.c", "chrome9_query.c", "chrome9_snoop.c",
                 "chrome9_vertex.c", "chrome9_vx900_display.c", "chrome9_hdmi.c")
# Helper units of the module's Kconfig selections the layer does not
# compile (DRM_GEM_SHMEM_HELPER, DRM_GEM_DMA_HELPER, XXHASH, DRM_EXEC).
HELPER_UNITS = (SUPPORT61 / "drivers/gpu/drm/drm_gem_shmem_helper.c",
                SUPPORT61 / "drivers/gpu/drm/drm_gem_dma_helper.c",
                SUPPORT61 / "lib/xxhash.c",
                SUPPORT72 / "drivers/gpu/drm/drm_exec.c",
                SUPPORT72 / "drivers/gpu/drm/drm_dumb_buffers.c")
# Linux 7.2 drm_dumb_buffers.c is compiled for drm_mode_size_dumb (added
# after 6.1.100; chrome9_gem_dumb_create sizes its dumb objects with it).
# Its other public entry points are the layer's 6.1.100 units (one copy of
# each ioctl): they are renamed into a private namespace in this unit and
# are never reached.
UNIT_DEFINES = {
    "drm_dumb_buffers.c": ["-Ddrm_mode_create_dumb=ciuki_chrome9_v72_drm_mode_create_dumb",
                           "-Ddrm_mode_create_dumb_ioctl=ciuki_chrome9_v72_drm_mode_create_dumb_ioctl",
                           "-Ddrm_mode_mmap_dumb_ioctl=ciuki_chrome9_v72_drm_mode_mmap_dumb_ioctl",
                           "-Ddrm_mode_destroy_dumb=ciuki_chrome9_v72_drm_mode_destroy_dumb",
                           "-Ddrm_mode_destroy_dumb_ioctl=ciuki_chrome9_v72_drm_mode_destroy_dumb_ioctl"],
}
# Changes to upstream code (third_party/via-chrome9-f27a5925/PATCHES.md,
# "fx-chromeh6 part 2"): unified diffs against the pristine import, applied
# exactly (--fuzz=0) to a copy in build/external; the imported files stay
# byte-identical to the upstream commit. 0001-0004 are Linux 7.2 -> 6.1.100
# interface differences the overlay cannot express (a structure field or a
# callback type of the 6.1.100 core). fx-chromeh6 part 4: 0005 factors the
# body of chrome9_gem_cpu_access_ioctl after its handle lookup into
# chrome9_gem_cpu_access_object (the ioctl unchanged: same checks, same
# order, same answers), so the kernel owner's window present reads an object
# the adapter holds through the driver's own wait and cache maintenance
# (device.c chrome9_port_cpu_read_object; PATCHES.md "fx-chromeh6 part 4").
PATCHES = {
    "chrome9_drv.c": ("0001-drv-linux61-driver-fields.patch",),
    "chrome9_engine.c": ("0002-engine-linux61-seqno64-fence.patch", "0005-engine-cpu-access-object.patch"),
    "chrome9_kms.c": ("0003-kms-linux61-fb-create.patch", "0007-kms-cursor-sl-on-demand.patch"),
    "chrome9_hdmi.c": ("0004-hdmi-linux61-mode-valid.patch",),
    # fx-chromeh6 part 4: the local (SL) pool mapped on demand, range by
    # range, instead of whole (the kernel vmap region cannot hold it).
    "chrome9_gem.c": ("0006-gem-sl-pool-on-demand.patch",),
    "chrome9_cbu.c": ("0008-cbu-sl-on-demand.patch",),
}
PATCHED = ROOT / "build/external/via-chrome9-f27a5925-ciuki"
GLUE = ("glue.c", "device.c")
EXPORTS = ("chrome9_port_*",)
OVERLAY = HERE / "include/ciuki_chrome9_overlay.h"


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def layer():
    """The shared layer's recipe (src/kernel/drivers/video/linuxdrm/build.py)."""
    return _load("linuxdrm_recipe", LAYER / "build.py")


def patched(name):
    """The patched copy of chrome9 unit `name` (PATCHES), regenerated when
    the pristine file or a patch changes."""
    import hashlib
    import json
    import shutil
    import subprocess
    src = CHROME9 / name
    patches = [HERE / "patches" / n for n in PATCHES[name]]
    key = hashlib.sha256(src.read_bytes() + b"".join(p.read_bytes() for p in patches)).hexdigest()
    rel = src.relative_to(UPSTREAM)
    out = PATCHED / rel
    stamp = out.with_name(out.name + ".stamp")
    if out.is_file() and stamp.is_file() and json.loads(stamp.read_text()).get("key") == key:
        return out
    out.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, out)
    for patch in patches:
        subprocess.run(["patch", "--batch", "--fuzz=0", "--no-backup-if-mismatch", "-p1", "-i", str(patch)],
                       cwd=PATCHED, check=True, stdout=subprocess.DEVNULL)
    stamp.write_text(json.dumps({"key": key}) + "\n")
    return out


def upstream():
    return [patched(n) if n in PATCHES else CHROME9 / n for n in CHROME9_UNITS] + list(HELPER_UNITS)


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"chrome9 module: missing {missing}")
    return files


def includes():
    """The family overlay forced first, its headers, the layer's include
    path (service headers and the vendored Linux 6.1.100 headers), then the
    verified support headers (6.1.100 first, the 7.2 drm_exec.h after),
    the chrome9 private headers and its UAPI as system directories."""
    return ["-include", str(OVERLAY), "-I", str(HERE / "include"), "-I", str(HERE), *layer().includes(),
            "-iquote", str(layer().LINUX / "include/uapi/drm"),
            "-isystem", str(SUPPORT61 / "include"), "-isystem", str(SUPPORT72 / "include"),
            "-isystem", str(CHROME9), "-isystem", str(UPSTREAM / "linux/include/uapi")]


def unit_name(source) -> str:
    return Path(source).stem.replace("-", "_")


def is_glue(source) -> bool:
    return Path(source).parent == HERE


UPSTREAM_WARNINGS_OFF = ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function",
                         "-Wno-unused-variable", "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable",
                         "-Wno-implicit-fallthrough", "-Wno-pointer-sign", "-Wno-unused-const-variable",
                         "-Wno-unused-label", "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-unused-value",
                         "-Wno-tautological-compare", "-Wno-shift-negative-value", "-Wno-initializer-overrides",
                         "-Wno-unknown-warning-option", "-Wno-tautological-constant-out-of-range-compare",
                         "-Wno-address-of-packed-member", "-Wno-gnu-folding-constant",
                         "-Wno-unused-result", "-Wno-missing-braces", "-Wno-zero-length-array",
                         "-Wno-gnu-zero-variadic-macro-arguments", "-Wno-unused-but-set-parameter",
                         "-Wno-compare-distinct-pointer-types", "-Wno-format",
                         "-Wno-default-const-init-field-unsafe", "-Wno-default-const-init-var-unsafe",
                         "-Wno-extra-semi", "-Wno-macro-redefined"]


def flags(source=None):
    """GNU C as Kbuild builds it (gnu11, -fno-strict-aliasing,
    -fno-strict-overflow, -fno-delete-null-pointer-checks). CIUKI_LDRM_UNIT
    names the unit's module_init entry (ldrm_init_<unit>, ciuki_linuxdrm.h);
    KBUILD_MODNAME is the module's (chrome9.ko)."""
    out = ["-std=gnu11", "-D__KERNEL__", "-fno-delete-null-pointer-checks", "-fno-strict-overflow",
           "-fno-strict-aliasing"]
    if source is None:
        return out
    out.append(f"-DCIUKI_LDRM_UNIT={unit_name(source)}")
    # Units written for Linux 7.2 see its spellings (overlay section
    # "GEM: Linux 7.2 interfaces"); the 6.1.100 helper units keep theirs.
    driver_unit = Path(source).name in CHROME9_UNITS and not is_glue(source)
    if driver_unit or SUPPORT72 in Path(source).parents:
        out.append("-DCIUKI_CHROME9_UPSTREAM_72")
    if driver_unit:
        out.append("-DCIUKI_CHROME9_DRIVER_UNIT")
    out += UNIT_DEFINES.get(Path(source).name, [])
    if is_glue(source):
        return out + ["-Wno-missing-field-initializers"]
    return out + UPSTREAM_WARNINGS_OFF


def combine(run, objects, output, library_symbols, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy",
            nm="llvm-nm"):
    """The module object: combine_module against the layer library whose
    renamed names are library_symbols; only chrome9_port_* stays global."""
    helper = _load("linuxdrm_combine", ROOT / "scripts/linuxdrm_combine.py")
    return helper.combine_module(run, objects, Path(output), EXPORTS, list(library_symbols), linker, objcopy, nm)
