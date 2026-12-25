/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: seam of the Linux v6.1.100 i915 module port for Intel gen2 (830M,
 * 845G, 852GM/855GM, 865G) and gen3 (915G, E7221, 915GM, 945G, 945GM, 945GME).
 *
 * Round 4: i915 is a whole module of the shared Linux DRM layer
 * (src/kernel/drivers/video/linuxdrm, fx-gpuplat; docs/design/
 * gpu-platform-complete.md sections 4, 5 and 12). Its 58 unmodified upstream
 * units (build.py) are compiled against the layer's Linux service header
 * (linuxdrm/include/ciuki_linuxdrm.h) with the family overlay
 * include/ciuki_i915_overlay.h forced first, and linked by
 * scripts/linuxdrm_combine.py combine_module against the layer's library;
 * only i915_port_* stays global. The DRM core (drm_drv.c, drm_file.c,
 * drm_ioctl.c, drm_gem.c, drm_managed.c, drm_vma_manager.c, drm_mm.c),
 * dma-fence/dma-resv, lib/rbtree.c, idr/xarray, memory and pages, waits,
 * timers, work items, RCU, user copies, the polled interrupt service and
 * the quarantine are the layer's.
 *
 * Ownership (docs/design/f7-family-intel-gen2-gen3.md, "Hand-over"): the
 * display owner (drivers/video/intel2d) proves its ring idle, stops it,
 * restores every register and GTT entry it changed, and leases this port
 * one window of the graphics aperture (decision 2: the free aperture below
 * the owner's own entries) and the GPU function's registers. Pages come
 * from the layer's page service, bounded by the owner's RAM budget
 * (ram_pages; owner decision 2026-11-25: the chip's whole GTT aperture
 * as Linux sizes it, no bound below it).
 *
 * Lifecycle. i915_port_create needs the layer initialised with the
 * platform (linuxdrm_init: the kernel's linuxdrm_kernel_init, or a host
 * test's platform) and no other module bound. It binds the module
 * (linuxdrm_bind): the module's probe glue runs i915_module.c's init
 * functions (slab caches, the PCI table) and the upstream probe sequence on
 * the lease (i915_driver_probe's GEM/GT subset: devm_drm_dev_alloc on the
 * function, GGTT probe and init ballooned to the window, the memory regions,
 * i915_gem_init with intel_gt_init, the polled interrupt, drm_dev_register).
 * Clients are files of the layer: linuxdrm_open/close/ioctl on
 * i915_port_device(port) (the kernel: linuxdrm_ciuki_driver, the adapter of
 * V/drm/drm.h). i915_port_destroy proves the GT idle and unbinds
 * (linuxdrm_unbind: the module's remove runs the upstream teardown, puts
 * back the status-page address, write mask and every window entry it
 * wrote, then module_exit); the owner takes the engine back
 * (intel_engine_takeback). A failed destroy keeps everything.
 *
 * Lost device (gpu-platform-complete.md section 6): an upstream BUG(), an
 * untimed wait past the layer's bound, a gate fault (a TAIL without the
 * chipset-flush proof, a GTT write outside the window) or a lost lease
 * quarantines the device: every later entry answers -EIO and everything
 * allocated stays retained; no register or GTT access follows. */
#ifndef CIUKI_I915_PORT_H
#define CIUKI_I915_PORT_H
#ifndef CIUKI_LINUXDRM_LINUX_H   /* the module side has the Linux types */
#include <stdint.h>
#include <stdbool.h>
#endif
#include <stddef.h>

#include "../../linuxdrm/linuxdrm.h"

/* The family services the shared layer does not provide: the lease.
 * Register offsets are relative to the GPU function's MMIO BAR. The window
 * is GTT entries [gtt_first, gtt_first + gtt_count) of the aperture: the
 * part of it Linux's GEM would manage (gt/intel_ggtt.c init_ggtt "Let GEM
 * Manage all of the aperture"), less what the display owner keeps (lead
 * decision 2, fx-i915 round 3; the owner computes it at hand-over,
 * intel2d/engine.c). The port writes no GTT entry outside it. Memory,
 * pages, the clock, delays, waits and the log are the layer's platform
 * (linuxdrm_init). */
struct i915_port_io {
    void *ctx;
    uint32_t (*mmio_read)(void *ctx, uint32_t offset, unsigned bytes);
    void (*mmio_write)(void *ctx, uint32_t offset, uint32_t value, unsigned bytes);
    /* PCI configuration space: function 0 = the GPU (00:02.0), 1 = the host
     * bridge (00:00.0). Writes are refused by the port. */
    int (*pci_read)(void *ctx, unsigned function, unsigned where, uint32_t *value, unsigned bytes);
    /* One GTT entry (the upstream intel-gtt.c reaches the table through
     * these: gen2 MMIO BAR + 0x10000, gen3 the GTTADR BAR). Writes outside
     * the window are refused by the port before they reach this. */
    uint32_t (*pte_read)(void *ctx, unsigned index);
    void (*pte_write)(void *ctx, unsigned index, uint32_t pte);
    /* x86 WBINVD (wbinvd_on_all_cpus, one CPU) and CLFLUSH of a range of
     * the kernel's write-back direct map (the layer's pages). The chipset
     * write-buffer flush is the upstream intel-gtt.c chipset flush on the
     * MMIO (gen2: I830_HIC) or the IFP page (gen3, decision 5). */
    void (*wbinvd)(void *ctx);
    void (*clflush)(void *ctx, void *address, unsigned long bytes);
    bool (*valid)(void *ctx);           /* the lease is current (generation, ownership) */
    /* Round 4, gen3 (lead decisions 5 and 8: the flush page and the reset as
     * upstream does them; both optional, NULL refuses the path):
     * ifp_write is a 32-bit write at `offset` of the chipset flush page
     * (intel-gtt.c i9xx_chipset_flush: writel(1, i9xx_flush_page));
     * pci_write is a configuration write the gate admitted: the host
     * bridge's I915_IFPADDR (0x60) enable with the page the platform
     * assigned (intel_i915_setup_chipset_flush) and the GPU's I915_GDRST
     * (0xc0) reset request and release (intel_reset.c i915_do_reset);
     * with the display lent (round 11 and fx-intelops' final round, gen2
     * too): the 830M's clock-gate bit, I830_GMCH_ENABLED and the GPU's
     * LBPC (0xf4) legacy backlight byte (glue.c ciuki_i915_pci_write). */
    void (*ifp_write)(void *ctx, uint32_t offset, uint32_t value);
    int (*pci_write)(void *ctx, unsigned function, unsigned where, uint32_t value, unsigned bytes);
    /* Round 8 (appended; both or neither): a kernel CPU view of bytes
     * [offset, offset + bytes) of the aperture inside the window,
     * write-combined (the GTT reads of i915_port_present_gtt: through the
     * GTT and the object's fence register, as the CPU reads a client's GTT
     * mapping), valid until aperture_unmap with the same bytes; NULL when
     * refused (outside the window, or no mapping). NULL hooks: the present
     * answers -EOPNOTSUPP. Round 10: also the CPU path to the module's
     * stolen objects (the ring: i915_vma_pin_iomap's io_mapping_map_wc of
     * the vma's GGTT range), read and written, kept until the vma's
     * io_mapping_unmap; thread context. */
    const void *(*aperture_map)(void *ctx, uint32_t offset, uint32_t bytes);
    void (*aperture_unmap)(void *ctx, const void *view, uint32_t bytes);
    /* Round 11 (appended, optional; port plan P4, contract 22.2 P4.10: the
     * display lease). port_read/port_write: one byte of a legacy VGA port
     * in 0x3c0-0x3df (display/intel_vga.c: the sequencer's SR01 and the
     * miscellaneous output register around VGACNTRL); NULL: reads answer
     * 0xff, writes are dropped and counted. rom: the owner's copy of the
     * shadowed video BIOS image and its size (drivers/pci/rom.c
     * pci_map_rom for display/intel_bios.c's VBT search), valid for the
     * port's life; NULL or 0 bytes: no ROM, the VBT defaults apply. */
    uint8_t (*port_read)(void *ctx, uint16_t port);
    void (*port_write)(void *ctx, uint16_t port, uint8_t value);
    const void *(*rom)(void *ctx, uint32_t *bytes);
    int (*console_enter)(void *ctx);
    void (*console_leave)(void *ctx, int error);
    /* Upstream I915_ERROR/I915_RESET uevents, in the owner's serialized
     * operation. Informational only: never revoke leases or release backing
     * from this callback. `event` is the original NAME=value string. */
    void (*gpu_event)(void *ctx, const char *event);
};
struct i915_port_config {
    uint16_t pci_device, bridge_device, subsystem_vendor, subsystem_device;
    uint8_t revision;
    /* Bus addresses of the GPU function's BARs as its configuration space
     * reports them: the register BAR (gen2 MMADR, gen3 MMADR), the
     * aperture (GMADR) and, on gen3, the GTT (GTTADR; 0 on gen2, whose table
     * is at register offset 0x10000). The port recognises these in ioremap. */
    uint32_t mmio_bus, aperture_bus, aperture_bytes, gtt_bus;
    uint32_t gtt_first, gtt_count;      /* the leased window, in 4 KiB entries */
    /* The most pages the module holds at once (linuxdrm_owner.ram_budget):
     * owner decision 2026-11-25 14:35, the chip's whole GTT aperture as
     * Linux sizes it (intel2d/i915_platform.c i915_ram_budget; the round-4
     * quarter-of-RAM bound is gone). */
    uint32_t ram_pages;
    /* Values the owner restored before the lease; the port puts these back
     * at destroy (HWS_PGA, gen2 16-bit / gen3 32-bit HWSTAM). */
    uint32_t hws_pga, hwstam;
    /* Gen3 (decision 5, round 4): a free page of PCI memory space the
     * platform reserved for the chipset flush page, which upstream's
     * intel_alloc_chipset_flush_resource takes (pci_bus_alloc_resource)
     * when the firmware left the host bridge's I915_IFPADDR (0x60) disabled;
     * 0: none (a firmware-enabled page is read from 0x60 itself; without
     * either, upstream runs without chipset flushing and the gate refuses
     * every gen3 TAIL: no flush, no submission). */
    uint32_t ifp_bus;
    /* ---- round 9 (appended; port plan P4: the module owns the display) ----
     * The firmware's graphics stolen memory the owner lends, from the base
     * it decoded (arch/x86/kernel/early-quirks.c's rule, intel2d/driver.c
     * stolen_valid): gem/i915_gem_stolen.c's region
     * (intel_graphics_stolen_res). Round 10 (contract 21.1): the whole
     * decoded range, as Linux uses it (i915_adjust_stolen trims the GTT
     * when it lies inside; the rings and the scratch take stolen pages:
     * gt/intel_ring.c create_ring_vma, gt/intel_gt.c
     * intel_gt_init_scratch; the CPU reaches them through the aperture,
     * io.aperture_map); 0 bytes: no stolen region. */
    uint32_t stolen_bus, stolen_bytes;
    /* The plane the firmware scans out, as display/i9xx_plane.c
     * i9xx_get_initial_plane_config reads it (DSPCNTR enable, format, pipe
     * select, DSPADDR, DSPSTRIDE; PIPESRC for the size): its GGTT offset,
     * pitch, visible size, bytes per pixel and pipe (0 A, 1 B). The module
     * takes the memory behind it over as the initial plane object
     * (display/intel_plane_initial.c initial_plane_vma: a stolen object at
     * the plane's base) when scan_bytes is nonzero, linear and in stolen;
     * PRESENT then copies into it with the blitter (i915_port_present_blt).
     * Round 10 (contract 21.2): the plane's GTT entries [scan_gtt / 4096,
     * (scan_gtt + scan_pitch * scan_height + 4095) / 4096) are leased to the
     * module with their values: the object is pinned there, at its fixed
     * GGTT address, as initial_plane_vma pins it (PIN_OFFSET_FIXED); the
     * module may write an entry of the lease only with its leased value
     * (the bind of the stolen pages 1:1), and a clear of the lease puts the
     * leased values back (the plane keeps scanning them out). */
    uint32_t scan_gtt, scan_pitch, scan_width, scan_height, scan_cpp, scan_pipe;
    /* ---- round 11 (appended; port plan P4a, contract section 22) ----------
     * Nonzero: the owner lends the display with the device, as Linux owns
     * it: every register of the BAR (pipes, planes, PLLs, outputs, GMBUS
     * and GPIO, panel and backlight, hotplug), the whole GTT ([gtt_first,
     * gtt_first + gtt_count) must then be the whole table; entries the
     * firmware left valid are recorded and put back at destroy instead of
     * being refused, and no entry is ballooned or leased apart), the VGA
     * ports and the ROM (io.port_read/port_write/rom). The module then runs
     * upstream's probe with the display stages (intel_modeset_init_noirq,
     * intel_irq_install, intel_modeset_init_nogem, i915_gem_init,
     * intel_modeset_init, intel_display_driver_register), its drm_device
     * keeps DRIVER_MODESET, and scan_* above are ignored (upstream's own
     * readout, display/i9xx_plane.c i9xx_get_initial_plane_config and
     * display/intel_plane_initial.c, takes the firmware plane over).
     * Zero: a device without display as upstream defines one (no pipe:
     * intel_device_info_runtime_init clears DRIVER_MODESET), on the window
     * lease of rounds 1-10. */
    uint32_t display;
    /* PCI INTx line of this leased function; 0 means no line. The shared
     * IRQ service still has to attach a proven route before IER is enabled. */
    uint32_t irq;
};
struct i915_port_stats {
    uint32_t requests, retired, seqno, ring_bytes, window_pages, pages_used;
    uint32_t flushes, waits, wait_steps, faults, refused_writes, dropped_clears;
    uint32_t files, ioctls, verified_batches, refused_batches, clamped_rects;
    const char *platform;               /* intel_platform_name of the device */
    unsigned graphics_ver;
    bool i830_cs_workaround;            /* engine->emit_bb_start == i830_emit_bb_start */
    bool hws_physical;                  /* HWS_NEEDS_PHYSICAL */
    bool engine;                        /* the render engine is up */
    const char *fault;
    /* round 3 (appended): the RAM budget, runs held now, the most pages held at once */
    uint32_t ram_pages, runs, pages_peak;
    /* round 4 (appended): the layer's view (linuxdrm_get_stats) and the
     * polled interrupt service's runs */
    uint32_t layer_bugs, layer_hangs, quarantined, irq_polls;
    uint32_t ifp_writes;                /* gen3 chipset flushes that reached the flush page */
    /* round 6 (appended): gen3 sequential indirect primitives admitted
     * (Mesa 7.11.2's classic i915 context, verifier.c check_vertices3) */
    uint32_t indirect_prims;
    /* round 8 (appended): presents read through the GTT
     * (i915_port_present_gtt), and those that held a fence register (a
     * tiled colour buffer) */
    uint32_t gtt_presents, fenced_presents;
    /* round 9 (appended): the initial plane object (its stolen offset and
     * pages; 0 without), presents by the blitter, scan-line waits in them,
     * and the stolen region's size */
    uint32_t front_offset, front_pages, blt_presents, scanline_waits, stolen_pages;
    bool front;
    /* round 10 (appended): the initial plane object's GGTT offset (its
     * fixed address: the plane's) and whether it is pinned there; the ring
     * and the scratch in stolen memory; owner views of the aperture made
     * for stolen pages (io_mapping) and live now; lease entries written by
     * the module (binds) and put back at clears; the stolen region's usable
     * size after i915_adjust_stolen, in pages */
    uint32_t front_gtt;
    bool front_fixed, ring_stolen, scratch_stolen;
    uint32_t stolen_views, stolen_views_live, lease_writes, lease_restores, stolen_usable_pages;
    /* round 11 (appended): the display (cfg.display): whether the bound
     * device has DRIVER_MODESET; the mode objects upstream's probe created
     * (CRTCs, planes, encoders, connectors); VGA port accesses without a
     * port lease; ROM bytes handed to the VBT search; the BDB version of
     * the VBT found (0: upstream's defaults); backlight class devices
     * registered; the upstream interrupt handler's runs (the polled
     * service calls it before the breadcrumb signalling) */
    uint32_t display, crtcs, planes, encoders, connectors;
    uint32_t vga_port_refused, rom_bytes, vbt, backlights, irq_upstream;
    /* round 11 (appended): presents on the committed scanout (the internal
     * client), those refused because a master owned the display or no CRTC
     * was active, and the pipe of the last one */
    uint32_t kms_presents, kms_present_refused, kms_present_pipe;
    /* round 11 (appended): completed hand-overs of the display to the
     * firmware and back (i915_port_display_suspend/resume), whether it is
     * handed over now, and resumes that did not restore the saved state */
    uint32_t display_suspends, display_resumes, display_suspended, display_resume_failures;
    /* round 11 (appended): console framebuffers the fbdev emulation
     * registered */
    uint32_t console_registered;
    /* round 11 (appended): Display Properties mode changes committed, those
     * refused before any change (no connected output reaches the size, or
     * no memory for a framebuffer that must grow), those rolled back after
     * a failed attempt, and console framebuffers set up again for growth */
    uint32_t mode_sets, mode_refused, mode_rollbacks, console_regrown;
    /* round 11 (appended): gen2 I830_GMCH_ENABLED writes that reached the
     * owner (intel_gmch_enable_gtt after a firmware session cleared it);
     * requests refused because the firmware had the display (a new file,
     * an ioctl); backlight levels set */
    uint32_t gmch_enables, handover_refused, backlight_sets;
    /* round 11 (appended): connectors probed through i915_port_output */
    uint32_t output_probes;
    /* Upstream reset notifications; a wedge is distinct from a lost lease.
     * In particular a gen2 wedge must leave the KMS console available. */
    uint32_t gpu_errors, gpu_resets, gpu_recovered;
    bool wedged;
    uint32_t irq_mode;
    bool render_wedged;
    /* fx-intelops final round (appended): the ACPI OpRegion as
     * display/intel_opregion.c intel_opregion_setup found it (display.c):
     * its version (major << 16 | minor << 8 | revision; 0 without one), its
     * mailboxes (the header's MBOX bits), where the VBT came from (0 none,
     * 1 mailbox 4, 2 RVDA, 3 the vbt_firmware file), whether it is
     * registered now (ARDY/DRDY set, the ACPI notifier on the chain); LBPC
     * (legacy backlight) configuration writes that reached the owner. */
    uint32_t opregion_version, opregion_mboxes, opregion_vbt, opregion_live, lbpc_writes;
    /* fx-intelops round 2 (appended, lead decision 4b): SWSCI (E8h)
     * configuration writes (intel_opregion.c swsci) that reached the owner. */
    uint32_t swsci_writes;
};
struct i915_port;

/* Matches the device through the upstream PCI table (i915_pci.c) and binds
 * the module on the lease. -ENODEV: not a gen2/gen3 device of the table, or
 * the layer not initialised; -ENOSPC: window or budget too small; -EBUSY: a
 * window entry is in use or another module is bound; -EIO: the engine did
 * not come up (everything already put back) or the probe was unwound (the
 * device stays quarantined and retained by the layer). */
int i915_port_create(const struct i915_port_io *, const struct i915_port_config *, struct i915_port **);
/* The bound layer device: linuxdrm_open/linuxdrm_ciuki_register take it. */
struct linuxdrm_device *i915_port_device(const struct i915_port *);
/* Report an engine hang under the existing owner/DRM operation boundary.
 * Calls Linux's whole error/reset path (including the display bracket).
 * 0: recovered; -EIO: upstream wedged submissions; -EBUSY: firmware owns
 * the display. A wedge never supplies hardware-idle/teardown authority. */
int i915_port_gpu_error(struct i915_port *);
/* The X server's half of DRI2SwapBuffers for the kernel's present hook
 * (intel2d/i915_platform.c): DRM_IOCTL_I915_GEM_PREAD of `bytes` of the
 * file's object `handle` at `offset`, written through `user` at address
 * `to` (i915_gem_pread_ioctl waits for the object's rendering first). The
 * caller then needs no Linux UAPI header. 0 or -errno. */
int i915_port_pread(struct linuxdrm_file *, uint32_t handle, uint64_t offset, uint64_t bytes, uint64_t to,
                    const struct linuxdrm_user *);
/* Round 8 (contract 19.4): the X server's half of DRI2SwapBuffers for the
 * platform's present hook. `rows` rows of `row` bytes of the file's object
 * `handle`, the first at byte `offset`, `pitch` bytes apart, as a CPU read
 * through the object's GTT mapping sees them (the object pinned mappable
 * with its fence register, gem/i915_gem_mman.c vm_fault_gtt's sequence,
 * after the object's rendering and the GTT domain: an X-tiled colour
 * buffer reads as its linear rows on every machine, the fence doing the
 * detiling and the bit-6 swizzle), read through io.aperture_map and
 * written through `user` at `to`, `to_pitch` bytes apart. 0, -ENOENT,
 * -EINVAL (range), -EOPNOTSUPP (no aperture hooks), -ENOMEM (no view),
 * -EFAULT, or the wait's/pin's error. */
int i915_port_present_gtt(struct linuxdrm_file *, uint32_t handle, uint64_t offset, uint32_t pitch, uint32_t row,
                          uint32_t rows, uint64_t to, uint32_t to_pitch, const struct linuxdrm_user *);
/* fx-gpuhist round 25 (lead decision 2): the same read of an object the
 * caller holds (linuxdrm_bo_hold: the window present's frame), never a
 * handle lookup; -EINVAL without an object, else the errors above. */
int i915_port_present_gtt_object(struct linuxdrm_file *, struct drm_gem_object *, uint64_t offset, uint32_t pitch,
                                 uint32_t row, uint32_t rows, uint64_t to, uint32_t to_pitch,
                                 const struct linuxdrm_user *);
/* Round 9 (port plan P4; contract section 20): the X server's DRI2
 * CopyRegion as xf86-video-intel 2.21.15 runs it on gen2/gen3
 * (src/uxa/intel_dri.c I830DRI2CopyRegion: the scan-line wait of the
 * scanout's pipe, swapbuffers_wait on by default, then CopyArea through
 * intel_uxa.c intel_uxa_copy: one XY_SRC_COPY_BLT, ROP copy, both
 * operands relocated fenced, then intel_batch_submit), submitted by the
 * module's present client (a DRM file of the module, as the X server is)
 * with the module's execbuffer: from `width` x `height` pixels of `cpp`
 * bytes of the file's object `handle`, the first at byte `offset`, rows
 * `pitch` apart, into the initial plane object at (0,0), clipped to the
 * plane (intel_uxa_copy's clip); then the copy's completion is awaited
 * (GEM_WAIT on the front object). -ENODEV: no initial plane object (the
 * caller uses i915_port_present_gtt); -ENOENT, -EINVAL, or the ioctls'
 * errors.
 * Round 11 (contract 22.2 P4.1a, P4.10a), with the display lent: the
 * destination is the framebuffer the committed primary plane of the active
 * CRTC scans out at the time of the call (its pitch, size, tiling and pipe;
 * `cpp` must be its bytes per pixel), read under the mode-setting locks in
 * the same layer operation as the copy and its wait, so no present spans a
 * commit; the present client is an internal DRM client of the module.
 * -EAGAIN: a file is the DRM master (it owns the display and presents its
 * own clients), or no CRTC is active (the display is the firmware's);
 * -ENODEV: no present client. */
int i915_port_present_blt(struct linuxdrm_file *, uint32_t handle, uint64_t offset, uint32_t pitch, uint32_t width,
                          uint32_t height, uint32_t cpp);
/* Round 11 (contract 22.2 P4.7a): the DOS/firmware hand-over of the display
 * as one transaction, upstream's system suspend and resume around the
 * firmware's use of the device, with the PCI function powered.
 * i915_port_display_suspend is `begin`: i915_pm_prepare, i915_pm_suspend
 * and i915_pm_suspend_late's steps (i915_driver.c 1154-1278: GEM idle,
 * output polling off, every CRTC off with the state saved, interrupts
 * reset, hotplug work cancelled, the GGTT suspended, DSPARB and the SWF
 * registers saved, the GT suspended), then the firmware's GTT entries and
 * the VGA plane state the module found at its bind. -EBUSY: a file is the
 * DRM master (it owns the display) or the display is already handed over;
 * -ENODEV: no display; an error before the CRTCs went off leaves the
 * display untouched. Between the two calls the device is the firmware's:
 * the owner dispatches no client request, mapping fault or close for it
 * (its reservation, the part Linux's process freezer plays), and what
 * arrives anyway is refused whole: PRESENT -EAGAIN, a new client file and
 * every ioctl of an open one -EBUSY (so no file becomes the DRM master
 * while DOS owns the display), the console requests -ENODEV.
 * i915_port_display_resume is `end`: i915_pm_resume_early and
 * i915_pm_resume's steps (1299-1440: the GTT enabled again as the firmware
 * may have left it, the GGTT's bound entries rewritten, SWF/DSPARB and the
 * VGA plane disable, interrupts before any batch or mode set, the mode
 * configuration reset, GEM and the engine restarted from reset state,
 * clock gating, hotplug, the saved state committed, output polling). 0
 * only when the configuration saved by `begin` is committed again; -EIO
 * otherwise: when the GTT could not be enabled nothing else was touched,
 * the display is still handed over and the call may be repeated; after a
 * failed restore the hand-over is over and the owner contains the device
 * (contract 22.2 P4.8a). -EINVAL without a `begin`. */
int i915_port_display_suspend(struct i915_port *);
int i915_port_display_resume(struct i915_port *);
/* Nonzero only before resume passes GGTT enable. Only this phase permits a
 * firmware retry; a later error retains the hold and requires containment. */
int i915_port_display_firmware_owned(struct i915_port *);
struct i915_port_mode_result {
    int error;
    int rollback_error;
    /* Successful explicit mode transactions; never a device authority token. */
    uint32_t generation;
    bool view_valid;
    bool view_changed;
};
void i915_port_console_mode_result(struct i915_port *, struct i915_port_mode_result *);
/* After the owner published the new view and no CPU drawer holds the old
 * one. No owner hook: the standalone module test owns publication itself. */
int i915_port_console_retire(struct i915_port *);
/* Round 11 (port plan P4b; contract 22.2 P4.6a): the console. With the
 * display lent, upstream's fbdev emulation (display/intel_fbdev.c on
 * drm_fb_helper.c) owns the console framebuffer: the firmware's when every
 * active pipe fits in it (intel_fbdev_init_bios), else a new object
 * (intelfb_alloc: stolen memory when twice its size fits, else system
 * pages), pinned and mapped through the aperture, write-combined
 * (intelfb_create). i915_port_console reports the framebuffer the fbdev
 * registered: a kernel view of its pixels (valid until the next mode
 * change, hand-over or destroy), its layout, and whether it is suspended
 * (the display handed to the firmware); -ENODEV when no console exists.
 * i915_port_console_blank is the fbdev's fb_blank (DPMS off for a nonzero
 * argument, on for 0: drm_client_modeset_dpms), -EBUSY while a file is the
 * DRM master. Mode changes are not made through this view (contract 22.2
 * P4.6a).
 * i915_port_backlight reports the panel backlight's level and maximum as
 * Linux's backlight class does (actual_brightness, max_brightness of the
 * device display/intel_backlight.c registers for the LVDS panel);
 * i915_port_backlight_set is a write of its `brightness` (0..max; -EINVAL
 * beyond). -ENODEV: no panel backlight (a chip without a panel, or the VBT
 * says none), or the display is handed over. */
struct i915_port_console {
    void *pixels;
    uint32_t physical;
    uint32_t refresh;
    bool master;
    /* width x height: the area every active output shows (upstream's
     * console size: the smallest output's mode); surface_width x
     * surface_height: the framebuffer (an output with a larger mode shows
     * more of it). */
    uint32_t bytes, pitch, width, height, bpp;
    uint32_t surface_width, surface_height;
    uint32_t red_offset, red_length, green_offset, green_length, blue_offset, blue_length;
    uint32_t suspended;
};
int i915_port_console(struct i915_port *, struct i915_port_console *);
/* Stop preflight, under the display reservation. Only the server file
 * and the port's own present file may remain. No state is destroyed. */
int i915_port_stop_ready(struct i915_port *, struct linuxdrm_file *server);
/* Idle/lease/IRQ proof without unbind's foreign-file restriction. */
int i915_port_retire_ready(struct i915_port *);
/* Restore the upstream fbdev client after the X master closed even when
 * other render files keep drm_lastclose from running. */
int i915_port_console_restore(struct i915_port *);
/* fx-intelops round 4: the DRM master's scanout, for the owner that runs
 * the master (xf86-video-intel 2.21.15 UXA on this module) and publishes
 * its front as the desktop's framebuffer, as the console's view is
 * published while no file is the master. `handle` names the master's
 * front on `file` (intel->front_buffer, the BO of the driver's
 * drmModeAddFB); every enabled CRTC (drm_crtc_state.enable: configured,
 * powered or blanked by DPMS) must scan out that object (one front,
 * the X screen: a CRTC on another framebuffer is -EBUSY), through the GGTT
 * view the module pinned for the planes (intel_plane_state ggtt_vma,
 * intel_plane_pin_fb), which on gen2/gen3 carries the fence a tiled
 * scanout needs (intel_pin_and_fence_fb_obj): the CPU's aperture view of
 * [offset, offset + bytes) is then linear. -ENOENT: no such object or no
 * enabled CRTC; -EINVAL: not the scanout's layout this owner can publish
 * (a plane offset, an unfenced tiled object, a format other than XRGB8888
 * or RGB565); -ENODEV without the display or while it is suspended. */
struct i915_port_scanout {
    uint32_t offset, physical, bytes;   /* GGTT offset, aperture bus address, object size */
    uint32_t pitch, width, height, bpp, depth, tiling;
    uint32_t crtcs;                     /* enabled CRTCs scanning it out */
    uint32_t red_offset, red_length, green_offset, green_length, blue_offset, blue_length;
};
int i915_port_scanout(struct i915_port *, struct linuxdrm_file *file, uint32_t handle, struct i915_port_scanout *);
/* i915_port_scanout also records `file`, while it is the current DRM
 * master, as the owner's X server and the pipes whose active CRTC scans the
 * front out with their visible lines: the batch verifier admits that file's
 * scan-line wait (two MI_LOAD_SCAN_LINES_INCL of one such pipe inside its
 * lines, then MI_WAIT_FOR_EVENT on that pipe's window, as
 * xf86-video-intel 2.21.15 I830DRI2CopyRegion emits it) as it admits the
 * module's present client's. i915_port_server_clear forgets them: the owner
 * calls it before the server leaves its VT or closes. */
void i915_port_server_clear(struct i915_port *);
int i915_port_console_blank(struct i915_port *, int blank);
int i915_port_backlight(struct i915_port *, uint32_t *level, uint32_t *max);
int i915_port_backlight_set(struct i915_port *, uint32_t level);
/* Round 11 (contract 22.9): the outputs, for Display Properties' list of
 * modes and its rescan. The index-th connector is probed as a DRM client's
 * forced probe probes it (drmModeGetConnector; the layer's own records,
 * linuxdrm_kms_output): its type, status (1 connected, 2 disconnected, 3
 * unknown) and up to `max` modes, the preferred one first. -ENOENT past the
 * last connector; -EBUSY while a file is the DRM master (it probes its
 * outputs itself); -ENODEV without the display or while it is handed over.
 * A status that changed reconfigures the console at once (upstream's
 * delayed hotplug event: an output that appeared is lit, one that went is
 * dropped; the owner fetches the console's view again). Upstream polls
 * only connectors with a hotplug pin, so on every chip but the 945 family a
 * monitor plugged in after the bind is found by this probe. */
int i915_port_output(struct i915_port *, uint32_t index, struct linuxdrm_kms_output *out, struct linuxdrm_kms_mode *modes,
                     uint32_t max);
/* Round 11 (contract 22.2 P4.6a, 22.9): a Display Properties mode change,
 * as a KMS commit of the console's in-kernel DRM client. The requested size
 * (and refresh rate, 0: any) becomes every connector's selected mode the
 * way a `video=` option selects it (struct drm_cmdline_mode, which
 * drm_client_modeset_probe honours: a connector's own mode of that size,
 * else a CVT mode, which a fixed panel scales); the fbdev emulation is
 * reconfigured (drm_fb_helper_hotplug_event) or, when the framebuffer must
 * grow, set up again with a new framebuffer (intel_fbdev_fini/_init/
 * _initial_config: intelfb_alloc), and the commit's own result is taken
 * from drm_fb_helper_restore_fbdev_mode_unlocked. 0: the mode is
 * committed; the console's view changed (i915_port_console). Without any
 * change: -EBUSY, a file is the DRM master; -EINVAL, no connected output
 * reaches the size (a fixed panel scales a smaller mode up but shows
 * nothing larger than itself); -ENOMEM, the framebuffer must grow and
 * there is no memory for the new one beside the current one (taken and
 * given back before anything is reconfigured, the DDX's order:
 * intel_xf86crtc_resize allocates the new front buffer first). Any other
 * error: the previous selection is put back the same way and committed
 * again (rollback); the error is the failed attempt's: the commit's, or
 * -ENODEV when no console came up for a new framebuffer (upstream drops
 * the cause, which is in the log).
 * The owner stops drawing before the call and fetches the view again
 * after it whatever it answered, except the three refusals above: a
 * change that needs a larger framebuffer releases the old one once its
 * memory is assured (its CRTCs go off, as upstream's intel_fbdev_fini does
 * it), so a rollback from there comes back on a new framebuffer whose
 * pixels the owner repaints, and should that not be had either
 * i915_port_console answers -ENODEV until a later request succeeds (the
 * owner's containment case, contract 22.2 P4.8a). */
int i915_port_console_mode(struct i915_port *, uint32_t width, uint32_t height, uint32_t refresh);
int i915_port_console_mode_format(struct i915_port *, uint32_t width, uint32_t height, uint32_t refresh, uint32_t bpp);
int i915_port_console_mode_timing(struct i915_port *, uint32_t width, uint32_t height, uint32_t millihz, uint32_t bpp);
/* fx-gpuhist round 24 (lead decision 4): a window's present, the same X
 * server copy through the window's clip (I830DRI2CopyRegion with the
 * region's extents for the scan-line wait, CopyArea through the clip: one
 * XY_SRC_COPY_BLT per box, as UXA's uxa_copy_n_to_n runs intel_uxa_copy per
 * box), one batch, the copy awaited. Round 25 (lead decision 2): the source
 * is the object the caller holds (linuxdrm_bo_hold: the adapter's window
 * frame), opened in the present client from the object itself as the X
 * server's DRI2 copy uses the pixmap's buffer, never through the client's
 * handle (NULL: -EINVAL). The client's plane is width x height
 * pixels from byte `offset` of that object; rect[i] = {source x, y in that
 * plane, destination x, y on the initial plane object, width, height}, each
 * inside both. 1..I915_PORT_PRESENT_RECTS rectangles; the errors of
 * i915_port_present_blt (-ENODEV: no initial plane object, use
 * i915_port_present_gtt per rectangle). */
#define I915_PORT_PRESENT_RECTS 32u
/* fx-intelops round 4: the GEM_FLINK name of a client's object, by its
 * handle on `file` or (held != NULL) the object the caller holds; for the
 * X server's DRI2 copy while it is the DRM master. A held object's name
 * lives on the port file's handle *kept until i915_port_flink_put(*kept),
 * which the caller makes once the server has opened the name (a name dies
 * with the object's last handle); *kept is 0 for a client handle.
 * -ENOENT, -ENODEV, -EIO. */
int i915_port_flink(struct linuxdrm_file *file, uint32_t handle, struct drm_gem_object *held, uint32_t *name,
                    uint32_t *kept);
int i915_port_flink_put(uint32_t kept);
int i915_port_present_blt_rects(struct linuxdrm_file *, struct drm_gem_object *, uint64_t offset, uint32_t pitch,
                                uint32_t width, uint32_t height, uint32_t cpp, const uint32_t (*rect)[6], unsigned count);
/* Round 3 (port plan P3): the hardware probe of the platform's self-test
 * check (selftest.c): one DRM file, two COLOR_BLT batches through
 * GEM_CREATE, PWRITE, EXECBUFFER2 with a relocation, GEM_WAIT and PREAD,
 * the pixels compared. 0; -EIO for wrong pixels; else the ioctl's error. */
int i915_port_selftest(struct i915_port *, uint32_t pid, uint32_t color);
/* Polled progress outside an ioctl (linuxdrm_poll: the polled interrupt
 * service runs the breadcrumb signalling, due timers and work items). 0,
 * or -EIO once the device is quarantined. */
int i915_port_poll(struct i915_port *);
/* -EBUSY: not proven idle, a file still open, or disabled display interrupt
 * service after failed recovery; nothing torn down. Retry requires those
 * conditions to be resolved; 0: handed back; -EIO: quarantined (everything
 * retained; the owner stays stopped); -ENODEV: the lease is lost (use abandon). */
int i915_port_destroy(struct i915_port *);
/* Only after the lease was revoked (io->valid false): the gate refuses
 * every register and GTT access from now on and the device is quarantined
 * by the layer (everything it allocated stays retained: the hardware may
 * still use the pages). 0, or -EBUSY while the lease is valid. */
int i915_port_abandon(struct i915_port *);
void i915_port_stats(const struct i915_port *, struct i915_port_stats *);
#endif
