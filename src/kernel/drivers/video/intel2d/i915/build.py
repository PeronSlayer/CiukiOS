"""fx-i915 round 1: the Linux v6.1.100 i915 port for Intel gen2/gen3
(docs/design/f7-family-intel-gen2-gen3.md).

The upstream files in third_party/linux-i915-6.1.100 (the gen2/gen3
submission core of drivers/gpu/drm/i915, the device tables, and
drivers/char/agp/intel-gtt.c) are compiled unmodified against the Linux
service headers of include/ (ciuki_i915_linux.h) and the unmodified i915 and
DRM headers of the same tree. port.c implements those services, seam.c the
round-1 submission seam (the units of the port plan's phase P2 that are not
ported yet), excluded.c the refusal stubs of paths gen2/gen3 never take.
Everything is linked into one relocatable object that exports only
i915_port_* (i915_port.h). scripts/build_kernel.py links it into the kernel
image (as the nouveau port); no production caller exists until the DRM client
lands (port plan P3). tests/host/test_i915_port.py builds it with these exact
flags for the host and for the kernel target."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-i915-6.1.100"
I915 = LINUX / "drivers/gpu/drm/i915"
UPSTREAM_I915 = ("gt/gen2_engine_cs.c", "gt/intel_ring.c", "gt/intel_ring_submission.c", "gt/intel_ggtt_gmch.c",
                 "i915_pci.c", "intel_device_info.c")
UPSTREAM_OTHER = ("drivers/char/agp/intel-gtt.c",)
GLUE = ("port.c", "seam.c", "excluded.c")


def upstream():
    return [I915 / n for n in UPSTREAM_I915] + [LINUX / n for n in UPSTREAM_OTHER]


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"i915 port: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-I", str(I915), "-I", str(LINUX / "include"),
            "-I", str(LINUX / "include/uapi"), "-I", str(LINUX / "arch/x86/include")]


def flags(source=None):
    """Linux v6.1.100 builds these files as GNU C with -Wno-sign-compare,
    -Wno-unused-parameter, -Wno-override-init (initializer overrides in
    i915_pci.c) and -fno-delete-null-pointer-checks. The unmodified sources
    do not clear the kernel's -Wall -Wextra -Werror, so the warnings they
    raise are disabled for the port's units only. BUILD_BUG_ON is checked
    after inlining (ciuki_i915_linux.h), which needs optimisation: the
    kernel's -O2 and the host tests' -O1 both qualify."""
    return ["-std=gnu11", "-D__KERNEL__", '-DKBUILD_MODNAME="i915"', "-fno-delete-null-pointer-checks",
            "-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function", "-Wno-unused-variable",
            "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable", "-Wno-implicit-fallthrough",
            "-Wno-pointer-sign", "-Wno-unused-const-variable", "-Wno-initializer-overrides",
            "-Wno-shift-count-overflow", "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-unknown-warning-option",
            "-Wno-tautological-constant-out-of-range-compare", "-Wno-address-of-packed-member",
            "-Wno-type-limits", "-Wno-unused-value", "-Wno-format", "-Wno-pointer-to-int-cast",
            "-Wno-int-to-pointer-cast", "-Wno-unused-label", "-Wno-tautological-compare",
            "-Wno-enum-conversion", "-Wno-single-bit-bitfield-constant-conversion"]


EXPORTS = ("i915_port_*",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as drivers/agp)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
