"""fx-svga: the Linux stable v6.1.100 vmwgfx port
(docs/design/f7-family-vmware-svga3d.md, section "fx-svga").

Round 2: the whole vmwgfx module except its KMS display units
(vmwgfx_kms.c, vmwgfx_ldu.c, vmwgfx_scrn.c, vmwgfx_stdu.c: decision S11.2 /
fx-gpuplat D3), the hypervisor backdoor (vmwgfx_msg.c: decision S11.5) and
the Linux client-mmap path (vmwgfx_ttm_glue.c, vmwgfx_page_dirty.c and TTM's
ttm_bo_vm.c: page-table faults, replaced by the owner's client mapping of
fx-gpuplat D2), together with the TTM core, the DRM GEM core
(drm_gem.c, drm_vma_manager.c, drm_gem_ttm_helper.c, drm_mm.c), the dma-buf
fence/reservation units and lib/rbtree.c, all compiled unmodified from
third_party/linux-vmwgfx-6.1.100 against the Linux service headers of
include/ (ciuki_vmwgfx_linux.h) and the vendored upstream headers. port.c
implements those services, drm_adapter.c the DRM core subset of drm_drv.c,
drm_file.c, drm_ioctl.c, drm_auth.c and drm_managed.c that vmwgfx calls
(the thin adapter replaced by fx-gpuplat's linuxdrm, PATCHES.md "linuxdrm
adapter"), pending.c the refusals of the units not compiled, device.c the
seam (vmw_port.h). Everything is linked into one relocatable object that
exports only vmw_port_*.

Round 3: scripts/build_kernel.py links the object into the kernel with its
first caller, the SVGA II owner's read-only vmw_port_preflight at start
(vmwaresvga/driver.c, design S14.7); nothing calls vmw_port_create at boot
yet (the DMA, IRQ and client-mapping services come with fx-gpuplat's
linuxdrm platform). tests/host/test_vmwgfx_port.py compiles it with the
kernel flags and checks its exports and undefined symbols."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-vmwgfx-6.1.100"
VMWGFX = LINUX / "drivers/gpu/drm/vmwgfx"
VMWGFX_UNITS = ("vmwgfx_drv.c", "vmwgfx_cmd.c", "vmwgfx_cmdbuf.c", "vmwgfx_irq.c", "vmwgfx_fence.c",
                "vmwgfx_devcaps.c", "ttm_object.c", "vmwgfx_execbuf.c", "vmwgfx_gmr.c", "vmwgfx_ioctl.c",
                "vmwgfx_resource.c", "vmwgfx_ttm_buffer.c", "vmwgfx_overlay.c", "vmwgfx_gmrid_manager.c",
                "vmwgfx_bo.c", "vmwgfx_context.c", "vmwgfx_surface.c", "vmwgfx_prime.c", "vmwgfx_mob.c",
                "vmwgfx_shader.c", "vmwgfx_cmdbuf_res.c", "vmwgfx_cotable.c", "vmwgfx_so.c",
                "vmwgfx_binding.c", "vmwgfx_simple_resource.c", "vmwgfx_va.c", "vmwgfx_blit.c",
                "vmwgfx_validation.c", "vmwgfx_streamoutput.c", "vmwgfx_system_manager.c", "vmwgfx_gem.c")
# Linux 6.1.100 drivers/gpu/drm/vmwgfx/Makefile units NOT compiled (pending.c
# refuses their entry points; design S10/S11): KMS display units, backdoor,
# client mmap and its dirty tracking.
VMWGFX_EXCLUDED = ("vmwgfx_kms.c", "vmwgfx_ldu.c", "vmwgfx_scrn.c", "vmwgfx_stdu.c", "vmwgfx_msg.c",
                   "vmwgfx_ttm_glue.c", "vmwgfx_page_dirty.c")
TTM_UNITS = ("ttm_tt.c", "ttm_bo.c", "ttm_bo_util.c", "ttm_module.c", "ttm_execbuf_util.c",
             "ttm_range_manager.c", "ttm_resource.c", "ttm_pool.c", "ttm_device.c", "ttm_sys_manager.c")
TTM_EXCLUDED = ("ttm_bo_vm.c",)   # page faults of client mappings (fx-gpuplat D2)
CORE_UNITS = ("drivers/gpu/drm/drm_mm.c", "drivers/gpu/drm/drm_gem.c", "drivers/gpu/drm/drm_vma_manager.c",
              "drivers/gpu/drm/drm_gem_ttm_helper.c", "drivers/dma-buf/dma-fence.c",
              "drivers/dma-buf/dma-fence-array.c", "drivers/dma-buf/dma-fence-chain.c",
              "drivers/dma-buf/dma-resv.c", "lib/rbtree.c")
# Round 3 (design S7): the upstream units the port shares with fx-gpuplat's
# linuxdrm layer are compiled from its tree (third_party/linux-drm-6.1.100,
# the same Linux 6.1.100 bytes); this import no longer carries copies. They
# are still compiled against this port's service header until the port binds
# through linuxdrm (fx-gpuplat round 3: TTM, DMA, IRQ).
LINUXDRM = ROOT / "third_party/linux-drm-6.1.100"
SHARED_UNITS = ("drivers/gpu/drm/drm_mm.c", "drivers/gpu/drm/drm_gem.c", "drivers/gpu/drm/drm_vma_manager.c",
                "drivers/dma-buf/dma-fence.c", "drivers/dma-buf/dma-fence-array.c",
                "drivers/dma-buf/dma-fence-chain.c", "drivers/dma-buf/dma-resv.c", "lib/rbtree.c")
GLUE = ("port.c", "drm_adapter.c", "pending.c", "device.c")
EXPORTS = ("vmw_port_*",)


# Changes to upstream code (third_party/linux-vmwgfx-6.1.100/PATCHES.md,
# "Patches"): unified diffs against the vendored tree, applied exactly
# (--fuzz=0) to a copy in build/external; the vendored files stay
# byte-identical to the release archive.
PATCHES = {"drivers/gpu/drm/vmwgfx/vmwgfx_bo.c": ("0001-kernel-bo-gem-release.patch",)}
PATCHED = ROOT / "build/external/linux-vmwgfx-6.1.100-ciuki"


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
    rels = ([f"drivers/gpu/drm/vmwgfx/{n}" for n in VMWGFX_UNITS] + [f"drivers/gpu/drm/ttm/{n}" for n in TTM_UNITS]
            + list(CORE_UNITS))
    return [patched(r) if r in PATCHES else (LINUXDRM if r in SHARED_UNITS else LINUX) / r for r in rels]


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"vmwgfx port: missing {missing}")
    return files


def includes():
    """The service headers first, then the vendored upstream trees as system
    directories: the glue keeps the kernel's -Wall -Wextra -Werror for its own
    code, while warnings Linux does not enable stay off inside the upstream
    inline functions it includes (search order is unchanged: -I before
    -isystem)."""
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-isystem", str(VMWGFX),
            "-isystem", str(LINUX / "include"), "-isystem", str(LINUX / "include/uapi"),
            "-isystem", str(LINUX / "drivers/gpu/drm")]


def flags(source=None):
    """Linux v6.1 builds these files as GNU C (gnu11) with
    -fno-strict-aliasing, -fno-delete-null-pointer-checks and without
    -Wextra (scripts/Makefile.extrawarn adds it only at W=1). The unmodified
    upstream units therefore get the warnings Linux itself does not enable
    turned off; the glue keeps the kernel's -Wall -Wextra -Werror."""
    out = ["-std=gnu11", "-D__KERNEL__", "-fno-delete-null-pointer-checks", "-fno-strict-aliasing"]
    if source is not None and Path(source).parent != HERE:
        out += ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function",
                "-Wno-unused-variable", "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable",
                "-Wno-implicit-fallthrough", "-Wno-pointer-sign", "-Wno-unused-const-variable",
                "-Wno-unused-label", "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-unused-value",
                "-Wno-tautological-compare", "-Wno-shift-negative-value", "-Wno-initializer-overrides",
                "-Wno-unknown-warning-option", "-Wno-tautological-constant-out-of-range-compare",
                "-Wno-address-of-packed-member", "-Wno-gnu-folding-constant", "-Wno-pointer-to-int-cast",
                "-Wno-int-to-pointer-cast", "-Wno-unused-result", "-Wno-missing-braces",
                "-Wno-zero-length-array", "-Wno-microsoft-anon-tag", "-Wno-gnu-zero-variadic-macro-arguments",
                "-Wno-unused-but-set-parameter", "-Wno-null-pointer-arithmetic",
                "-Wno-compare-distinct-pointer-types", "-Wno-format"]
    return out


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as nv2d/mesa)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
