"""fx-i915 rounds 1-2: the Linux v6.1.100 i915 port for Intel gen2/gen3
(docs/design/f7-family-intel-gen2-gen3.md).

The upstream files in third_party/linux-i915-6.1.100 (the gen2/gen3 parts of
drivers/gpu/drm/i915: ring submission, requests, timelines, contexts, VMAs,
the GGTT, GEM objects and the ioctls libdrm_intel 2.4.33 uses; the device
tables; drivers/char/agp/intel-gtt.c; lib/rbtree.c and drm_mm.c) are compiled
unmodified against the Linux service headers of include/
(ciuki_i915_linux.h) and the unmodified i915 and DRM headers of the same
tree. port.c implements those services; probe.c, drm.c, region.c,
verifier.c and selftest.c are the platform glue (probe order on the owner's
lease, the DRM core subset until the shared linuxdrm layer is merged, the
memory region on the owner's page runs, the CiukiOS batch verifier, the
hardware probe of round 3's P3); excluded.c holds the functions of units
not compiled. Everything is linked into one relocatable object that
exports only i915_port_* (i915_port.h). scripts/build_kernel.py links it into
the kernel image (as the nouveau port); its DRM driver is
drivers/video/intel2d/i915_drm.c, which no render3d backend registers until
port-plan P3. tests/host/test_i915_port.py builds it with these exact flags
for the host and for the kernel target."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-i915-6.1.100"
I915 = LINUX / "drivers/gpu/drm/i915"
UPSTREAM_I915 = (
    # P1 (round 1): the gen2/gen3 submission core and device tables.
    "gt/gen2_engine_cs.c", "gt/intel_ring.c", "gt/intel_ring_submission.c", "gt/intel_ggtt_gmch.c",
    "i915_pci.c", "intel_device_info.c",
    # P2 (round 2): requests, timelines, contexts and their fences.
    "i915_request.c", "i915_active.c", "i915_sw_fence.c", "i915_scheduler.c", "i915_syncmap.c",
    "gt/intel_timeline.c", "gt/intel_context.c", "gt/intel_breadcrumbs.c", "gt/intel_engine_cs.c",
    "gt/intel_engine_pm.c", "gt/intel_gt_pm.c", "gt/intel_gt_requests.c", "intel_wakeref.c",
    # P2: the GGTT address space, VMAs and fence registers.
    "i915_vma.c", "i915_vma_resource.c", "gt/intel_ggtt.c", "i915_gem_gtt.c", "i915_gem_evict.c",
    "gt/intel_ggtt_fencing.c",
    # P2: GEM objects and the ioctls libdrm_intel 2.4.33 uses.
    "gem/i915_gem_object.c", "gem/i915_gem_internal.c", "gem/i915_gem_pages.c", "gem/i915_gem_domain.c",
    "gem/i915_gem_region.c", "intel_memory_region.c", "gem/i915_gem_clflush.c", "i915_gem_ww.c",
    "gem/i915_gem_create.c", "gem/i915_gem_tiling.c", "gem/i915_gem_wait.c", "gem/i915_gem_busy.c",
    "gem/i915_gem_throttle.c", "gem/i915_gem_context.c", "gem/i915_gem_execbuffer.c", "i915_gem.c",
    "i915_getparam.c",
    # P2: the GT, engine and address-space cores those units call.
    "gt/intel_gt.c", "gt/intel_reset.c", "gt/intel_gtt.c", "gt/intel_engine_user.c", "gt/intel_engine_heartbeat.c",
    "gt/intel_gt_buffer_pool.c", "gt/intel_renderstate.c", "gt/intel_workarounds.c", "intel_uncore.c",
    "i915_drm_client.c", "i915_sw_fence_work.c", "i915_cmd_parser.c", "i915_config.c", "i915_scatterlist.c",
    "i915_user_extensions.c")
UPSTREAM_OTHER = ("drivers/char/agp/intel-gtt.c",
                  # Library code the units call (moves to the shared linuxdrm layer,
                  # docs/design/gpu-platform-complete.md section 5, when it lands).
                  "lib/rbtree.c", "drivers/gpu/drm/drm_mm.c")
GLUE = ("port.c", "probe.c", "drm.c", "region.c", "verifier.c", "excluded.c", "selftest.c")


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
