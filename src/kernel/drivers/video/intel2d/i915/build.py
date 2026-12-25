"""fx-i915: the Linux v6.1.100 i915 module port for Intel gen2/gen3
(docs/design/f7-family-intel-gen2-gen3.md; round 4: section 15).

Round 4: i915 is a whole module of the shared Linux DRM layer
(src/kernel/drivers/video/linuxdrm, fx-gpuplat; docs/design/
gpu-platform-complete.md sections 4, 5 and 12), as fx-svga's vmwgfx. The
upstream units of third_party/linux-i915-6.1.100 (the gen2/gen3 parts of
drivers/gpu/drm/i915: ring submission, requests, timelines, contexts, VMAs,
the GGTT, GEM objects and the ioctls libdrm_intel uses; the device tables;
drivers/char/agp/intel-gtt.c) are compiled unmodified against the layer's
Linux service header (linuxdrm/include/ciuki_linuxdrm.h) with the family
overlay include/ciuki_i915_overlay.h forced first. The DRM core (drm_drv.c,
drm_file.c, drm_ioctl.c, drm_gem.c, drm_managed.c, drm_vma_manager.c,
drm_mm.c), dma-fence/dma-resv, lib/rbtree.c, idr/xarray, memory, pages,
waits, timers, work items, RCU and user copies are the layer's; rounds
1-3's own copies (port.c's services, drm.c, include/ciuki_i915_linux.h and
the local rbtree.c/drm_mm.c units) are gone.

glue.c implements the overlay (the lease: PCI functions, the MMIO gate, the
GTT, the chipset flush page; CPU cache operations; the module's page
record; hrtimers, address wait queues, library helpers); device.c is the
seam (i915_port.h): the struct drm_driver, the struct linuxdrm_module and
its probe/remove glue; probe.c, verifier.c and selftest.c are the
platform glue (probe order on the owner's lease, the CiukiOS batch verifier, the hardware probe); excluded.c holds
the functions of units not compiled.

combine(): scripts/linuxdrm_combine.py combine_module against the layer's
library object: the module's references to the layer's Linux names take
the linuxdrm__ namespace, only i915_port_* stays global. scripts/
build_kernel.py links it after the layer. tests/host/test_i915_port.py
builds it with these exact flags for the host and for the kernel target."""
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
    "gem/i915_gem_region.c", "gem/i915_gem_shmem.c", "gem/i915_gemfs.c", "intel_memory_region.c", "gem/i915_gem_clflush.c", "i915_gem_ww.c",
    "gem/i915_gem_create.c", "gem/i915_gem_tiling.c", "gem/i915_gem_wait.c", "gem/i915_gem_busy.c",
    "gem/i915_gem_throttle.c", "gem/i915_gem_context.c", "gem/i915_gem_execbuffer.c", "i915_gem.c",
    "i915_getparam.c",
    # P2: the GT, engine and address-space cores those units call.
    "gt/intel_gt.c", "gt/intel_reset.c", "gt/intel_gtt.c", "gt/intel_engine_user.c", "gt/intel_engine_heartbeat.c",
    "gt/intel_gt_buffer_pool.c", "gt/intel_renderstate.c", "gt/intel_workarounds.c", "intel_uncore.c",
    "i915_drm_client.c", "i915_sw_fence_work.c", "i915_cmd_parser.c", "i915_config.c", "i915_scatterlist.c",
    "i915_user_extensions.c",
    # Round 8: the GTT mmap path with fence registers (mmap offsets, the GTT
    # and CPU fault handlers, the anonymous mmap file) and its PTE helpers.
    "gem/i915_gem_mman.c", "i915_mm.c",
    # Round 8: USERPTR as the Linux module supports it on these chips
    # (has_snoop: i915_pci.c 187, 208, 247; CONFIG_MMU_NOTIFIER).
    "gem/i915_gem_userptr.c",
    # Round 9 (port plan P4): stolen memory as Linux owns it (the region of
    # the firmware's graphics stolen memory, intel_graphics_stolen_res: the
    # display owner's decode, glue.c), the firmware scanout taken over as
    # the initial plane object (create_region_at) for the blitter present.
    "gem/i915_gem_stolen.c")
# Round 11 (port plan P4a; contract section 22): the display of gen2/gen3 as
# drivers/gpu/drm/i915/Makefile v6.1.100 builds it (i915-y display core,
# modesetting and outputs), less the units of later generations and of
# options CiukiOS builds without (excluded_display.c holds what they
# reference): the mode-setting core, planes and cursors, framebuffers, DPLL,
# cdclk, power domains, hotplug, VGA, VBT, GMBUS, the gen2/gen3 encoders
# (LVDS, CRT, DVO with its six transmitter drivers, SDVO, TV-out), panels and
# backlight, FBC (off by upstream's default on these chips), with the
# watermarks (intel_pm.c), the display interrupts (i915_irq.c), the saved
# display registers (i915_suspend.c), physical objects for cursors
# (gem/i915_gem_phys.c) and the GEM suspend/resume halves (gem/i915_gem_pm.c).
DISPLAY = (
    "display/intel_display.c", "display/intel_modeset_setup.c", "display/intel_modeset_verify.c",
    "display/intel_atomic.c", "display/intel_atomic_plane.c", "display/intel_crtc.c",
    "display/intel_crtc_state_dump.c", "display/i9xx_plane.c", "display/intel_sprite.c", "display/intel_cursor.c",
    "display/intel_fb.c",
    "display/intel_fb_pin.c", "display/intel_frontbuffer.c", "display/intel_plane_initial.c",
    "display/intel_dpll.c", "display/intel_cdclk.c", "display/intel_display_power.c",
    "display/intel_display_power_map.c", "display/intel_display_power_well.c", "display/intel_fifo_underrun.c",
    "display/intel_hotplug.c", "display/intel_vga.c", "display/intel_bios.c", "display/intel_gmbus.c",
    "display/intel_quirks.c", "display/intel_connector.c", "display/intel_color.c",
    "display/intel_global_state.c", "display/intel_bw.c", "display/intel_lvds.c", "display/intel_crt.c",
    "display/intel_dvo.c",
    "display/dvo_ch7017.c", "display/dvo_ch7xxx.c", "display/dvo_ivch.c", "display/dvo_ns2501.c",
    "display/dvo_sil164.c", "display/dvo_tfp410.c", "display/intel_sdvo.c", "display/intel_tv.c",
    "display/intel_panel.c", "display/intel_backlight.c", "display/intel_fbc.c", "display/intel_overlay.c",
    "intel_pm.c", "i915_irq.c", "i915_suspend.c", "gem/i915_gem_phys.c", "gem/i915_gem_pm.c",
    # fx-intelops final round: i915-$(CONFIG_ACPI) (drivers/gpu/drm/i915/
    # Makefile 263-265), the ACPI OpRegion (VBT, mailboxes, ASLE requests)
    # and the _DSM/ACPI-ID helpers, with CONFIG_ACPI on (ciuki_i915_display.h).
    "display/intel_acpi.c", "display/intel_opregion.c")
UPSTREAM_I915 += DISPLAY
# Round 11 (port plan P4b): upstream's fbdev emulation for this module
# (drivers/gpu/drm/Makefile: drm_kms_helper-$(CONFIG_DRM_FBDEV_EMULATION) +=
# drm_fb_helper.o; the shared layer leaves it out, gpu-platform-complete.md
# 13.2), compiled into the module's own namespace, with display/intel_fbdev.c.
FBDEV = ("display/intel_fbdev.c",)
UPSTREAM_I915 += FBDEV
# fx-intelops round 2: the handlers of i915_driver.c's ioctl table
# (v6.1.100 1883-1891) the port's table left without one: I915_REG_READ
# (i915_ioctl.c), I915_PERF_OPEN/ADD_CONFIG/REMOVE_CONFIG (i915_perf.c, with
# its init/register/fini and sysctl calls at upstream's places: probe.c,
# device.c) and I915_QUERY (i915_query.c, which reads the SSEU topology of
# gt/intel_sseu.c), all from drivers/gpu/drm/i915/Makefile i915-y.
IOCTLS = ("i915_ioctl.c", "i915_query.c", "i915_perf.c", "gt/intel_sseu.c")
UPSTREAM_I915 += IOCTLS
UPSTREAM_OTHER = ("drivers/char/agp/intel-gtt.c", "drivers/gpu/drm/drm_fb_helper.c")
# Round 4: lib/rbtree.c and drivers/gpu/drm/drm_mm.c are the layer's units
# (linuxdrm/build.py CORE_UNITS/LIB_UNITS; byte-identical in both imports).
# Round 11: display.c (the display stages, leases and interrupt wrapper),
# excluded_display.c (what the display units reference in units not compiled).
GLUE = ("glue.c", "device.c", "probe.c", "verifier.c", "excluded.c", "selftest.c", "present.c",
        "display.c", "excluded_display.c", "fbdev.c")
EXPORTS = ("i915_port_*",)
OVERLAY = HERE / "include/ciuki_i915_overlay.h"
LAYER = ROOT / "src/kernel/drivers/video/linuxdrm"


def _load(name, path):
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def layer():
    """The shared layer's recipe (src/kernel/drivers/video/linuxdrm/build.py)."""
    return _load("linuxdrm_recipe", LAYER / "build.py")


# Changes to upstream code (third_party/linux-i915-6.1.100/PATCHES.md,
# "Patches"; round 4): unified diffs against the vendored tree, applied
# exactly (--fuzz=0) to a copy in build/external, as fx-svga's vmwgfx recipe
# does; the vendored files stay byte-identical to the release archive.
PATCHES = {"drivers/gpu/drm/i915/gem/i915_gem_shmem.c": ("0005-shmem-release-partial-first-segment.patch",),
           "drivers/gpu/drm/i915/gem/i915_gem_phys.c": ("0006-phys-free-sg-on-page-read-error.patch",),
           "drivers/gpu/drm/i915/display/intel_overlay.c": ("0004-overlay-source-offset-overflow.patch",),
           "drivers/gpu/drm/i915/display/intel_fbdev.c": ("0003-fbdev-transaction-seam.patch",),
           "drivers/char/agp/intel-gtt.c": ("0001-intel-gtt-scratch-page-teardown-once.patch",),
           # Round 11: i830_enable_pipe runs from intel_power_domains_init_hw
           # before any CRTC exists on an 830M whose firmware left a pipe off
           # and then waits on a NULL crtc (PATCHES.md, round 11).
           "drivers/gpu/drm/i915/display/intel_display.c": ("0002-i830-enable-pipe-before-crtc-init.patch",)}
PATCHED = ROOT / "build/external/linux-i915-6.1.100-ciuki"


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


def upstream_rel():
    """The upstream units as paths relative to the vendored tree."""
    return [f"drivers/gpu/drm/i915/{n}" for n in UPSTREAM_I915] + list(UPSTREAM_OTHER)


def upstream():
    return [patched(r) if r in PATCHES else LINUX / r for r in upstream_rel()]


def sources():
    files = [HERE / n for n in GLUE] + upstream()
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"i915 port: missing {missing}")
    return files


def includes():
    """The family overlay forced first, its few headers, then the layer's
    include path (its service headers and the vendored Linux 6.1.100
    headers of third_party/linux-drm-6.1.100), then the i915 tree for the
    headers only it carries (the i915 units' own headers, drm/i915_drm.h,
    drm/i915_pciids.h, drm/intel-gtt.h, uapi/drm/i915_drm.h,
    linux/pci_ids.h), as system directories after the layer's: the glue
    keeps the kernel's warnings for its own code."""
    # The patched copy of drivers/char/agp/intel-gtt.c (build/external)
    # includes "intel-agp.h" from its own directory, which only the
    # vendored tree carries.
    return ["-include", str(OVERLAY), f'-DCIUKI_I915_LINUX_FB_H="{LINUX / "include/linux/fb.h"}"',
            "-I", str(HERE / "include"), "-I", str(HERE), *layer().includes(),
            "-isystem", str(I915), "-isystem", str(LINUX / "include"),
            "-isystem", str(LINUX / "include/uapi"), "-isystem", str(LINUX / "drivers/char/agp")]


def unit_name(source) -> str:
    """The unit's name (object files, CIUKI_LDRM_UNIT). drivers/char/agp/
    intel-gtt.c and gt/intel_gtt.c would both be intel_gtt: the AGP one
    takes its directory's name."""
    path = Path(source)
    stem = path.stem.replace("-", "_")
    return "agp_" + stem if path.parent.name == "agp" else stem


# Round 11: build-level renames of references in one unit (listed in
# third_party/linux-i915-6.1.100/PATCHES.md, round 11). gt/intel_reset.c
# intel_gt_reset (1150-1161) resets and reinstalls the interrupts around a
# gen2/gen3 GPU reset ("gpu_reset_clobbers_display"): through display.c's
# wrappers, which run upstream's functions when the owner lent the display
# and nothing on the window lease of rounds 1-10 (whose reset wrote no
# interrupt, error-mask or PIPESTAT register).
UNIT_RENAMES = {
    "intel_reset": ["-Dintel_runtime_pm_disable_interrupts=ciuki_i915_reset_irq_disable",
                    "-Dintel_runtime_pm_enable_interrupts=ciuki_i915_reset_irq_enable"],
}


def is_glue(source) -> bool:
    return Path(source).parent == HERE


# Warnings Linux itself does not enable for these files (Makefile.extrawarn
# adds -Wextra only at W=1; drivers/gpu/drm/i915/Makefile subdir-ccflags-y
# disables -Wunused-parameter, -Wtype-limits, -Wmissing-field-initializers,
# -Wimplicit-fallthrough, -Wunused-but-set-variable,
# -Wframe-address/-Woverride-init at W=1); the glue keeps the kernel's
# -Wall -Wextra -Werror.
UPSTREAM_WARNINGS_OFF = ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function", "-Wno-unused-variable",
                         "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable", "-Wno-implicit-fallthrough",
                         "-Wno-pointer-sign", "-Wno-unused-const-variable", "-Wno-initializer-overrides",
                         "-Wno-shift-count-overflow", "-Wno-gnu-variable-sized-type-not-at-end",
                         "-Wno-unknown-warning-option", "-Wno-tautological-constant-out-of-range-compare",
                         "-Wno-address-of-packed-member", "-Wno-type-limits", "-Wno-unused-value", "-Wno-format",
                         "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast", "-Wno-unused-label",
                         "-Wno-tautological-compare", "-Wno-enum-conversion",
                         "-Wno-single-bit-bitfield-constant-conversion", "-Wno-default-const-init-field-unsafe",
                         "-Wno-default-const-init-var-unsafe", "-Wno-shift-negative-value",
                         "-Wno-unused-but-set-parameter", "-Wno-gnu-folding-constant", "-Wno-missing-braces",
                         "-Wno-null-pointer-arithmetic", "-Wno-compare-distinct-pointer-types", "-Wno-extra-semi",
                         # the overlay is forced first, so a unit's own
                         # `#define pr_fmt` follows the layer's default
                         # instead of preceding it; the unit's definition
                         # applies to its code, as upstream
                         "-Wno-macro-redefined"]


def flags(source=None):
    """Linux v6.1 builds these files as GNU C (gnu11) with
    -fno-strict-aliasing, -fno-strict-overflow and
    -fno-delete-null-pointer-checks (Makefile KBUILD_CFLAGS), the layer's
    flags. CIUKI_LDRM_UNIT names the unit's module_init entry
    (ldrm_init_<unit>, ciuki_linuxdrm.h). BUILD_BUG_ON is checked after
    inlining (the overlay), which needs optimisation: the kernel's -O2 and
    the host tests' -O1 both qualify."""
    out = ["-std=gnu11", "-D__KERNEL__", '-DKBUILD_MODNAME="i915"', "-fno-delete-null-pointer-checks",
           "-fno-strict-overflow", "-fno-strict-aliasing"]
    if source is None:
        return out
    out.append(f"-DCIUKI_LDRM_UNIT={unit_name(source)}")
    out += UNIT_RENAMES.get(unit_name(source), [])
    # A patched copy (build/external) includes its sibling headers by name
    # ("intel_de.h"): its own vendored directory, after the copy's.
    if PATCHED in Path(source).parents:
        out += ["-iquote", str(LINUX / Path(source).parent.relative_to(PATCHED))]
    if is_glue(source):
        return out + ["-Wno-missing-field-initializers"]
    return out + UPSTREAM_WARNINGS_OFF


def combine(run, objects, output, library_symbols, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy",
            nm="llvm-nm"):
    """The module object: combine_module against the layer library whose
    renamed names are library_symbols (scripts/linuxdrm_combine.py
    library_symbols of the layer object); only i915_port_* stays global.
    Returns the output path."""
    helper = _load("linuxdrm_combine", ROOT / "scripts/linuxdrm_combine.py")
    return helper.combine_module(run, objects, Path(output), EXPORTS, list(library_symbols), linker, objcopy, nm)
