"""fx-svga: the Linux stable v6.1.100 vmwgfx module as a whole module of the
shared Linux DRM layer (docs/design/f7-family-vmware-svga3d.md, section
"fx-svga", S15; docs/design/gpu-platform-complete.md sections 4.1 and 12).

Round 4: the module's upstream units (every vmwgfx unit except its KMS
display units vmwgfx_kms.c, vmwgfx_ldu.c, vmwgfx_scrn.c, vmwgfx_stdu.c
(decision S11.2 / fx-gpuplat D3), the hypervisor backdoor vmwgfx_msg.c
(decision S11.5) and the Linux client-mmap dirty tracking
vmwgfx_ttm_glue.c, vmwgfx_page_dirty.c (fx-gpuplat D2)) are
compiled unmodified from third_party/linux-vmwgfx-6.1.100 against the
layer's Linux service header (linuxdrm/include/ciuki_linuxdrm.h) with the
family overlay include/ciuki_vmwgfx_overlay.h forced first. TTM, the DRM
core (drm_drv.c, drm_file.c, drm_ioctl.c, drm_auth.c, drm_managed.c,
drm_gem.c, drm_vma_manager.c, drm_mm.c), the GEM TTM helpers
(drm_gem_ttm_helper.c) and the DMA pools (mm/dmapool.c; both fx-gpuplat
round 5), the dma-buf fences and reservations, lib/rbtree.c and every
kernel service are the layer's (fx-gpuplat rounds 2-5); the port's own copies (round 2-3 port.c services,
drm_adapter.c, ciuki_vmwgfx_linux.h, the TTM units) are gone.

glue.c implements the overlay (the PCI function, the I/O-port BAR,
wait entries, refusals), pending.c refuses the entry points of
the units not compiled, device.c is the seam (vmw_port.h): the
struct linuxdrm_module and its probe/remove glue around vmw_probe/vmw_remove.

combine(): scripts/linuxdrm_combine.py combine_module against the layer's
library object: the module's references to the layer's Linux names take
the linuxdrm__ namespace, only vmw_port_* stays global. scripts/
build_kernel.py links it after the layer, whose first module it is."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import importlib.util

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-vmwgfx-6.1.100"
VMWGFX = LINUX / "drivers/gpu/drm/vmwgfx"
LAYER = ROOT / "src/kernel/drivers/video/linuxdrm"
VMWGFX_UNITS = ("vmwgfx_drv.c", "vmwgfx_cmd.c", "vmwgfx_cmdbuf.c", "vmwgfx_irq.c", "vmwgfx_fence.c",
                "vmwgfx_devcaps.c", "ttm_object.c", "vmwgfx_execbuf.c", "vmwgfx_gmr.c", "vmwgfx_ioctl.c",
                "vmwgfx_resource.c", "vmwgfx_ttm_buffer.c", "vmwgfx_overlay.c", "vmwgfx_gmrid_manager.c",
                "vmwgfx_bo.c", "vmwgfx_context.c", "vmwgfx_surface.c", "vmwgfx_prime.c", "vmwgfx_mob.c",
                "vmwgfx_shader.c", "vmwgfx_cmdbuf_res.c", "vmwgfx_cotable.c", "vmwgfx_so.c",
                "vmwgfx_binding.c", "vmwgfx_simple_resource.c", "vmwgfx_va.c", "vmwgfx_blit.c",
                "vmwgfx_validation.c", "vmwgfx_streamoutput.c", "vmwgfx_system_manager.c", "vmwgfx_gem.c")
# Linux 6.1.100 drivers/gpu/drm/vmwgfx/Makefile units NOT compiled (pending.c
# refuses their entry points; design S10/S11): KMS display units, backdoor,
# client mmap dirty tracking.
VMWGFX_EXCLUDED = ("vmwgfx_kms.c", "vmwgfx_ldu.c", "vmwgfx_scrn.c", "vmwgfx_stdu.c", "vmwgfx_msg.c",
                   "vmwgfx_ttm_glue.c", "vmwgfx_page_dirty.c")
# DRM helper library units the module links that the layer does not compile
# (fx-gpuplat round 5: none; drm_gem_ttm_helper.c is the layer's).
HELPER_UNITS = ()
GLUE = ("glue.c", "pending.c", "device.c")
EXPORTS = ("vmw_port_*",)
OVERLAY = HERE / "include/ciuki_vmwgfx_overlay.h"


# Changes to upstream code (third_party/linux-vmwgfx-6.1.100/PATCHES.md,
# "Patches"): unified diffs against the vendored tree, applied exactly
# (--fuzz=0) to a copy in build/external; the vendored files stay
# byte-identical to the release archive.
PATCHES = {"drivers/gpu/drm/vmwgfx/vmwgfx_bo.c": ("0001-kernel-bo-gem-release.patch",)}
PATCHED = ROOT / "build/external/linux-vmwgfx-6.1.100-ciuki"


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def layer():
    """The shared layer's recipe (src/kernel/drivers/video/linuxdrm/build.py)."""
    return _load("linuxdrm_recipe", LAYER / "build.py")


def patched(rel):
    import hashlib
    import json
    import shutil
    import subprocess
    src = LINUX / rel
    patches = [HERE / "patches" / n for n in PATCHES[rel]]
    key = hashlib.sha256(src.read_bytes() + b"".join(p.read_bytes() for p in patches)).hexdigest()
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
    rels = [f"drivers/gpu/drm/vmwgfx/{n}" for n in VMWGFX_UNITS] + list(HELPER_UNITS)
    return [patched(r) if r in PATCHES else LINUX / r for r in rels]


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"vmwgfx module: missing {missing}")
    return files


def includes():
    """The family overlay forced first, its few headers, then the layer's
    include path (its service headers and the vendored Linux 6.1.100
    headers of third_party/linux-drm-6.1.100), then the vmwgfx tree for the
    headers only it carries (vmwgfx_drv.h and device_include/, drm_module.h,
    drm_gem_ttm_helper.h, uapi/drm/vmwgfx_drm.h, ...), as system
    directories: the glue keeps the kernel's warnings for its own code."""
    # include/uapi/drm/vmwgfx_drm.h includes "drm.h" from its own directory;
    # that directory's drm.h is the layer tree's copy (this import carries
    # no duplicate), so the quote search names it (-iquote: quote includes
    # only, after the including file's directory).
    return ["-include", str(OVERLAY), "-I", str(HERE / "include"), "-I", str(HERE), *layer().includes(),
            "-iquote", str(layer().LINUX / "include/uapi/drm"),
            "-isystem", str(VMWGFX), "-isystem", str(LINUX / "include"), "-isystem", str(LINUX / "include/uapi")]


def unit_name(source) -> str:
    return Path(source).stem.replace("-", "_")


def is_glue(source) -> bool:
    return Path(source).parent == HERE


# Warnings Linux itself does not enable for these files (Makefile.extrawarn
# adds -Wextra only at W=1); the glue keeps the kernel's -Wall -Wextra -Werror.
UPSTREAM_WARNINGS_OFF = ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function",
                         "-Wno-unused-variable", "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable",
                         "-Wno-implicit-fallthrough", "-Wno-pointer-sign", "-Wno-unused-const-variable",
                         "-Wno-unused-label", "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-unused-value",
                         "-Wno-tautological-compare", "-Wno-shift-negative-value", "-Wno-initializer-overrides",
                         "-Wno-unknown-warning-option", "-Wno-tautological-constant-out-of-range-compare",
                         "-Wno-address-of-packed-member", "-Wno-gnu-folding-constant", "-Wno-pointer-to-int-cast",
                         "-Wno-int-to-pointer-cast", "-Wno-unused-result", "-Wno-missing-braces",
                         "-Wno-zero-length-array", "-Wno-microsoft-anon-tag",
                         "-Wno-gnu-zero-variadic-macro-arguments", "-Wno-unused-but-set-parameter",
                         "-Wno-null-pointer-arithmetic", "-Wno-compare-distinct-pointer-types", "-Wno-format",
                         "-Wno-default-const-init-field-unsafe", "-Wno-default-const-init-var-unsafe",
                         "-Wno-extra-semi",
                         # the overlay is forced first, so a unit's own
                         # `#define pr_fmt` (ttm_object.c) follows the layer's
                         # default instead of preceding it; the unit's
                         # definition applies to its code, as upstream
                         "-Wno-macro-redefined"]


def flags(source=None):
    """Linux v6.1 builds these files as GNU C (gnu11) with
    -fno-strict-aliasing, -fno-strict-overflow and
    -fno-delete-null-pointer-checks (Makefile KBUILD_CFLAGS), the layer's
    flags. CIUKI_LDRM_UNIT names the unit's module_init entry
    (ldrm_init_<unit>, ciuki_linuxdrm.h)."""
    out = ["-std=gnu11", "-D__KERNEL__", "-fno-delete-null-pointer-checks", "-fno-strict-overflow",
           "-fno-strict-aliasing"]
    if source is None:
        return out
    out.append(f"-DCIUKI_LDRM_UNIT={unit_name(source)}")
    if is_glue(source):
        return out + ["-Wno-missing-field-initializers"]
    return out + UPSTREAM_WARNINGS_OFF


def combine(run, objects, output, library_symbols, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy",
            nm="llvm-nm"):
    """The module object: combine_module against the layer library whose
    renamed names are library_symbols (scripts/linuxdrm_combine.py
    library_symbols of the layer object); only vmw_port_* stays global.
    Returns the output path."""
    helper = _load("linuxdrm_combine", ROOT / "scripts/linuxdrm_combine.py")
    return helper.combine_module(run, objects, Path(output), EXPORTS, list(library_symbols), linker, objcopy, nm)
