"""fx-svga round 1: the Linux stable v6.1.100 vmwgfx port, transport layer
(docs/design/f7-family-vmware-svga3d.md, section "fx-svga").

The upstream files in third_party/linux-vmwgfx-6.1.100 listed below (the
vmwgfx FIFO, command-buffer, IRQ, fence, device-capability and TTM base
object units, and the DRM core drm_mm.c, drivers/dma-buf/dma-fence.c and
lib/rbtree.c they need) are compiled unmodified against the Linux service
headers of include/ (ciuki_vmwgfx_linux.h, ciuki_vmwgfx_drm.h) and the
vendored upstream DRM/TTM headers. port.c implements those services,
pending.c the refusal stubs of the vmwgfx units that later rounds port
(buffer objects, TTM placement, execbuf, KMS, surfaces/contexts), and
device.c the seam (vmw_port.h). Everything is linked into one relocatable
object that exports only vmw_port_*.

Round 1 does not wire the object into scripts/build_kernel.py: no display
owner binds it yet (see the design document); tests/host/test_vmwgfx_port.py
compiles it with the kernel flags and checks its exports."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-vmwgfx-6.1.100"
VMWGFX = LINUX / "drivers/gpu/drm/vmwgfx"
VMWGFX_UNITS = ("vmwgfx_cmd.c", "vmwgfx_cmdbuf.c", "vmwgfx_irq.c", "vmwgfx_fence.c",
                "vmwgfx_devcaps.c", "ttm_object.c")
CORE_UNITS = ("drivers/gpu/drm/drm_mm.c", "drivers/dma-buf/dma-fence.c", "lib/rbtree.c")
GLUE = ("port.c", "pending.c", "device.c")
EXPORTS = ("vmw_port_*",)


def upstream():
    return [VMWGFX / n for n in VMWGFX_UNITS] + [LINUX / n for n in CORE_UNITS]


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
            "-isystem", str(LINUX / "include"), "-isystem", str(LINUX / "include/uapi")]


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
