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
     * (0xc0) reset request and release (intel_reset.c i915_do_reset). */
    void (*ifp_write)(void *ctx, uint32_t offset, uint32_t value);
    int (*pci_write)(void *ctx, unsigned function, unsigned where, uint32_t value, unsigned bytes);
    /* Round 8 (appended; both or neither): a kernel CPU view of bytes
     * [offset, offset + bytes) of the aperture inside the window,
     * write-combined (the GTT reads of i915_port_present_gtt: through the
     * GTT and the object's fence register, as the CPU reads a client's GTT
     * mapping), valid until aperture_unmap with the same bytes; NULL when
     * refused (outside the window, or no mapping). NULL hooks: the present
     * answers -EOPNOTSUPP. */
    const void *(*aperture_map)(void *ctx, uint32_t offset, uint32_t bytes);
    void (*aperture_unmap)(void *ctx, const void *view, uint32_t bytes);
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
     * (intel_graphics_stolen_res); this round the pages its scanout
     * occupies (contract 20.2); 0 bytes: no stolen region. */
    uint32_t stolen_bus, stolen_bytes;
    /* The plane the firmware scans out, as display/i9xx_plane.c
     * i9xx_get_initial_plane_config reads it (DSPCNTR enable, format, pipe
     * select, DSPADDR, DSPSTRIDE; PIPESRC for the size): its GGTT offset,
     * pitch, visible size, bytes per pixel and pipe (0 A, 1 B). The module
     * takes the memory behind it over as the initial plane object
     * (display/intel_plane_initial.c initial_plane_vma: a stolen object at
     * the plane's base) when scan_bytes is nonzero, linear and in stolen;
     * PRESENT then copies into it with the blitter (i915_port_present_blt). */
    uint32_t scan_gtt, scan_pitch, scan_width, scan_height, scan_cpp, scan_pipe;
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
 * errors. */
int i915_port_present_blt(struct linuxdrm_file *, uint32_t handle, uint64_t offset, uint32_t pitch, uint32_t width,
                          uint32_t height, uint32_t cpp);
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
/* -EBUSY: not proven idle (or a file still open), nothing torn down (retry
 * later); 0: handed back; -EIO: quarantined (everything retained; the owner
 * stays stopped); -ENODEV: the lease is lost (use abandon). */
int i915_port_destroy(struct i915_port *);
/* Only after the lease was revoked (io->valid false): the gate refuses
 * every register and GTT access from now on and the device is quarantined
 * by the layer (everything it allocated stays retained: the hardware may
 * still use the pages). 0, or -EBUSY while the lease is valid. */
int i915_port_abandon(struct i915_port *);
void i915_port_stats(const struct i915_port *, struct i915_port_stats *);
#endif
