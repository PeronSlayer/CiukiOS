/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: seam of the Linux v6.1.100 i915 port for Intel gen2 (830M, 845G,
 * 852GM/855GM, 865G) and gen3 (915G/GM, E7221). The whole port (the
 * unmodified upstream units listed in build.py, the Linux service layer in
 * include/, port.c, and the platform glue probe.c, drm.c, region.c,
 * verifier.c, excluded.c) is linked into one object that exports only
 * i915_port_* (build.py combine).
 *
 * Ownership (docs/design/f7-family-intel-gen2-gen3.md, "Hand-over"): the
 * display owner (drivers/video/intel2d) proves its ring idle, stops it,
 * restores every register and GTT entry it changed, and leases this port
 * one window of the graphics aperture (decision 2: the free aperture below
 * the owner's own entries) and the GPU function's registers; pages come per
 * object from the owner's run allocator. i915_port_create runs the upstream probe
 * sequence on that lease (i915_driver_probe's GEM/GT subset: GGTT probe
 * and init ballooned to the window, the memory regions, i915_gem_init with
 * intel_gt_init). Clients then open DRM files and send the upstream i915
 * ioctls (the libdrm_intel 2.4.33 subset; drm.c lists the table).
 * i915_port_destroy proves the GT idle, runs the upstream teardown, puts
 * back the status-page address and write mask it found and every window
 * entry it wrote, and only then returns; the owner takes the engine back
 * (intel_engine_takeback). A failed destroy keeps everything (the owner
 * stays quarantined; nothing is freed beneath a live engine).
 *
 * Execution: one call at a time, under the owner's exclusion. No interrupt
 * is armed: waits poll the hardware status page; the port's poll step runs
 * the upstream breadcrumb signalling an interrupt would run. */
#ifndef CIUKI_I915_PORT_H
#define CIUKI_I915_PORT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* The lease. Register offsets are relative to the GPU function's MMIO BAR.
 * The window is GTT entries [gtt_first, gtt_first + gtt_count) of the
 * aperture: the part of it Linux's GEM would manage (gt/intel_ggtt.c
 * init_ggtt "Let GEM Manage all of the aperture"), less what the display
 * owner keeps (lead decision 2, fx-i915 round 3; the owner computes it at
 * hand-over, intel2d/engine.c). The port writes no GTT entry outside it.
 * Pages are not leased up front: an object gets its pages when it first
 * needs them, as gem/i915_gem_shmem.c shmem_get_pages does, through
 * run_alloc, and gives them back when it releases them; ram_pages bounds
 * the pages held at once. The port maps no page it was not given. */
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
     * the owner's write-back direct map. The chipset write-buffer flush
     * (HIC) is the upstream intel-gtt.c i830_chipset_flush on the MMIO. */
    void (*wbinvd)(void *ctx);
    void (*clflush)(void *ctx, void *address, unsigned long bytes);
    uint64_t (*now_ns)(void *ctx);
    void (*relax)(void *ctx);           /* one bounded wait step (host: the model runs) */
    void *(*alloc)(void *ctx, size_t bytes);
    void (*free)(void *ctx, void *pointer);
    void (*log)(void *ctx, const char *line);
    bool (*valid)(void *ctx);           /* the lease is current (generation, ownership) */
    /* Decision 2: `pages` physically contiguous, pinned, zeroed 4 KiB pages
     * below 4 GiB, addressed linearly by the CPU from the returned pointer
     * (one run per object: CiukiOS has no vmap of page lists, and pinned
     * maps of an object need one linear range); NULL when none exists (the
     * caller gets -ENOMEM, as when shmem's shrinker frees nothing). The
     * contract of linuxdrm's dma_alloc_run (gpu-platform-complete.md 12.1).
     * run_free gives a run back; the port calls it only when the hardware no
     * longer uses the run (never from i915_port_abandon). */
    void *(*run_alloc)(void *ctx, uint32_t pages, uint32_t *bus);
    void (*run_free)(void *ctx, void *cpu, uint32_t bus, uint32_t pages);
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
    uint32_t ram_pages;                 /* the most pages held at once (the system region's size) */
    /* Values the owner restored before the lease; the port puts these back
     * at destroy (HWS_PGA, gen2 16-bit / gen3 32-bit HWSTAM). */
    uint32_t hws_pga, hwstam;
};
struct i915_port_stats {
    uint32_t requests, retired, seqno, ring_bytes, window_pages, pages_used;
    uint32_t flushes, waits, wait_steps, faults, refused_writes, dropped_clears;
    uint32_t files, ioctls, verified_batches, refused_batches, clamped_rects;
    const char *platform;               /* intel_platform_name of the device */
    unsigned graphics_ver;
    bool i830_cs_workaround;            /* engine->emit_bb_start == i830_emit_bb_start */
    bool hws_physical;                  /* HWS_NEEDS_PHYSICAL */
    bool engine;                        /* the render engine is up (gen2; gen3 waits for the IFP lease) */
    const char *fault;
    /* round 3 (appended): the RAM budget, runs held now, the most pages held at once */
    uint32_t ram_pages, runs, pages_peak;
};
struct i915_port;
struct i915_port_file;
/* The calling process's memory for one ioctl: the user pointers inside an
 * argument (execbuffer object and relocation arrays, pwrite/pread data) are
 * read and written only through these, at the upstream copy_from_user /
 * copy_to_user sites. 0 or -EFAULT. */
struct i915_port_user {
    void *ctx;
    int (*read)(void *ctx, void *dst, uint64_t address, uint32_t bytes);
    int (*write)(void *ctx, uint64_t address, const void *src, uint32_t bytes);
};

/* Matches the device through the upstream PCI table (i915_pci.c) and runs
 * the upstream probe on the lease. -ENODEV: not a gen2/gen3 device of the
 * table; -ENOSPC: window too small; -EBUSY: a window entry is in use;
 * -EIO: the engine did not come up (everything already put back). */
int i915_port_create(const struct i915_port_io *, const struct i915_port_config *, struct i915_port **);
/* A DRM client (Linux drm_open: drm_file, i915_driver_open = i915_gem_open
 * with its default context). pid names the client. */
int i915_port_open(struct i915_port *, uint32_t pid, struct i915_port_file **);
/* Linux drm_release: GEM handles closed, i915_driver_postclose. */
int i915_port_close(struct i915_port_file *);
/* One i915 or core DRM ioctl with Linux v6.1.100 drm_ioctl semantics:
 * `argument` is the kernel's copy of the caller's argument, exactly
 * _IOC_SIZE(cmd) bytes, read and written in place; the caller copies back
 * i915_port_ioctl_out(cmd) bytes afterwards (also after an error, as
 * drm_ioctl does). 0 or -errno. */
int i915_port_ioctl(struct i915_port_file *, uint32_t cmd, void *argument, uint32_t bytes, const struct i915_port_user *);
uint32_t i915_port_ioctl_out(uint32_t cmd, uint32_t bytes);
/* The X server's half of DRI2SwapBuffers for the kernel's DRM driver
 * (intel2d/i915_drm.c): DRM_IOCTL_I915_GEM_PREAD of `bytes` of the client's
 * object `handle` at `offset`, written through `user` at address `to`
 * (i915_gem_pread_ioctl waits for the object's rendering first). The
 * driver then needs no Linux UAPI header. 0 or -errno. */
int i915_port_pread(struct i915_port_file *, uint32_t handle, uint64_t offset, uint64_t bytes, uint64_t to,
                    const struct i915_port_user *);
/* Round 3 (port plan P3): the hardware probe of the platform's self-test
 * check (selftest.c): one DRM file, two COLOR_BLT batches through
 * GEM_CREATE, PWRITE, EXECBUFFER2 with a relocation, GEM_WAIT and PREAD,
 * the pixels compared. 0; -EIO for wrong pixels; else the ioctl's error. */
int i915_port_selftest(struct i915_port *, uint32_t pid, uint32_t color);
/* Polled progress outside an ioctl: the breadcrumb signalling an interrupt
 * would run, due timers and work items (request retirement). 0, or -EIO
 * once the port faulted. */
int i915_port_poll(struct i915_port *);
/* -EBUSY: not proven idle, nothing torn down (retry later); 0: handed back;
 * -EIO: handed back after a fault (the owner stays quarantined until its own
 * start proves the engine); -ENODEV: the lease is lost (use abandon). Every
 * file must be closed first (-EBUSY otherwise). */
int i915_port_destroy(struct i915_port *);
/* Only after the lease was revoked (io->valid false): frees the port's
 * software state without any register or GTT access. */
int i915_port_abandon(struct i915_port *);
void i915_port_stats(const struct i915_port *, struct i915_port_stats *);
#endif
