/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 1: seam of the Linux v6.1.100 i915 port for Intel gen2
 * (830M, 845G, 852GM/855GM, 865G) and gen3 (915G/GM, E7221). The whole
 * port (the unmodified upstream units listed in build.py, the Linux service
 * layer in include/, port.c, seam.c and excluded.c) is linked into one
 * object that exports only i915_port_* (build.py combine).
 *
 * Ownership (docs/design/f7-family-intel-gen2-gen3.md, "Hand-over"): the
 * display owner (drivers/video/intel2d) proves its ring idle, stops it,
 * restores every register and GTT entry it changed, and leases this port
 * one window of the graphics aperture with its pinned backing pages and
 * the GPU function's registers. i915_port_create then runs the upstream
 * engine set-up (intel_ring_submission_setup and the engine's resume,
 * xcs_resume) on that window. i915_port_destroy proves the last request
 * retired, stops the ring with the upstream reset_prepare/stop_ring
 * sequence, puts back the status-page address and write mask it found and
 * every window entry it wrote, and only then returns; the owner takes the
 * engine back (intel_engine_takeback). A failed destroy keeps everything
 * (the owner stays quarantined; nothing is freed beneath a live engine).
 *
 * Execution: one call at a time, under the owner's exclusion. No interrupt
 * is armed: waits poll the hardware status page and call io->relax. */
#ifndef CIUKI_I915_PORT_H
#define CIUKI_I915_PORT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* The lease. Register offsets are relative to the GPU function's MMIO BAR.
 * The window is GTT entries [gtt_first, gtt_first + gtt_count) of the
 * aperture; pages_cpu/pages_bus are its pinned, physically contiguous
 * backing (gtt_count pages, below 4 GiB). The port writes no GTT entry
 * outside the window and maps no page outside the backing. */
struct i915_port_io {
    void *ctx;
    uint32_t (*mmio_read)(void *ctx, uint32_t offset, unsigned bytes);
    void (*mmio_write)(void *ctx, uint32_t offset, uint32_t value, unsigned bytes);
    /* PCI configuration space: function 0 = the GPU (00:02.0), 1 = the host
     * bridge (00:00.0). Writes are refused by the port in round 1. */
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
    void *pages_cpu;
    uint32_t pages_bus;
    /* Values the owner restored before the lease; the port puts these back
     * at destroy (HWS_PGA, gen2 16-bit / gen3 32-bit HWSTAM). */
    uint32_t hws_pga, hwstam;
};
struct i915_port_stats {
    uint32_t requests, retired, seqno, ring_bytes, window_pages, pages_used;
    uint32_t flushes, waits, wait_steps, faults, refused_writes;
    const char *platform;               /* intel_platform_name of the device */
    unsigned graphics_ver;
    bool i830_cs_workaround;            /* engine->emit_bb_start == i830_emit_bb_start */
    bool hws_physical;                  /* HWS_NEEDS_PHYSICAL */
    const char *fault;
};
struct i915_port;
/* Matches the device through the upstream PCI table (i915_pci.c), runs the
 * upstream ring-submission set-up on the window and resumes the engine.
 * -ENODEV: not a gen2/gen3 device of the table; -ENOSPC: window too small;
 * -EIO: the engine did not come up (everything already put back). */
int i915_port_create(const struct i915_port_io *, const struct i915_port_config *, struct i915_port **);
/* Round 1 submission path (the execbuffer seam): copies `dwords` of a batch
 * into a fresh internal object of the window, binds it, and runs the
 * upstream request flow: ring_request_alloc (gen2_emit_flush invalidate),
 * engine->emit_bb_start (i830_emit_bb_start on 830/845G, with the CS TLB
 * scratch copy unless `pinned`; gen3_emit_bb_start otherwise), the request
 * commit, gen3_emit_breadcrumb and i9xx_submit_request. *seqno is the
 * request's fence seqno. The batch must end with MI_BATCH_BUFFER_END.
 * Relocations name dwords of the batch that receive the batch's own GPU
 * address plus a delta (gem/i915_gem_execbuffer.c relocate_entry, gen2/3
 * 32-bit form); handles of other objects arrive with the GEM ioctls (P2). */
struct i915_port_reloc { uint32_t offset, delta; };   /* batch-internal: dword at offset = batch GPU address + delta */
int i915_port_submit(struct i915_port *, const uint32_t *batch, uint32_t dwords, const struct i915_port_reloc *relocs,
                     unsigned nrelocs, bool pinned, uint32_t *seqno);
/* i915_request_wait on the request with that seqno; retires it.
 * 0, -ETIME (still running: nothing freed) or -EIO (lease lost). */
int i915_port_wait(struct i915_port *, uint32_t seqno, uint64_t timeout_ns);
/* The GPU address of the request's batch object (for host models). */
int i915_port_batch_address(struct i915_port *, uint32_t seqno, uint32_t *gpu_address);
/* -EBUSY: not proven idle, nothing torn down (retry later); 0: handed back;
 * -EIO: handed back after a fault (the owner stays quarantined until its own
 * start proves the engine); -ENODEV: the lease is lost (use abandon). */
int i915_port_destroy(struct i915_port *);
/* Only after the lease was revoked (io->valid false): frees the port's
 * software state without any register or GTT access. */
int i915_port_abandon(struct i915_port *);
void i915_port_stats(const struct i915_port *, struct i915_port_stats *);
#endif
