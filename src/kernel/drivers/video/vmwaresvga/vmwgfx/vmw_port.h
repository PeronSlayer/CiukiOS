/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: seam of the Linux stable v6.1.100 vmwgfx port. The whole
 * port (the vmwgfx FIFO, command-buffer, IRQ, fence, devcaps and TTM base
 * object units, drm_mm.c, dma-fence.c, lib/rbtree.c and the CiukiOS glue)
 * is linked into one object that exports only vmw_port_* (build.py).
 * Design and every adaptation: docs/design/f7-family-vmware-svga3d.md,
 * section "fx-svga"; third_party/linux-vmwgfx-6.1.100/PATCHES.md.
 *
 * Lifecycle. vmw_port_preflight reads the device without writing anything
 * and refuses before any side effect when the upstream module itself would
 * refuse to load (vmw_detect_version, the pitchlock check of
 * vmw_driver_load) or when the device has no SVGA3D (stock QEMU).
 * vmw_port_create runs the device bring-up of vmw_driver_load and
 * vmw_request_device (vmwgfx_drv.c) that round 1 covers: SVGA ID, caps,
 * limits, IRQ install, fence manager, devcaps, vmw_device_init with the
 * original vmw_fifo_create, vmw_fence_fifo_up, vmw_cmdbuf_man_create and
 * the command-buffer pool. TTM, GMR/MOB managers, KMS, surfaces, contexts
 * and execbuf are later rounds: until then has_gmr/has_mob stay false and
 * the upstream display-unit selection is the legacy unit, so
 * vmw_port_supports_3d (the original vmw_supports_3d) is false. The display
 * owner must have stopped its own FIFO user (vmwaresvga/engine.c) before
 * create; vmw_port_destroy runs vmw_release_device_* / vmw_device_fini and
 * restores ENABLE, CONFIG_DONE and TRACES as the module found them. */
#ifndef CIUKI_VMW_PORT_H
#define CIUKI_VMW_PORT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Owner services. port_read/port_write reach the SVGA I/O BAR (absolute port
 * numbers, inside [io_base, io_base + 16)). dma_alloc returns pinned,
 * physically contiguous, coherent memory below 4 GiB and its bus address
 * (the SVGA device reads command buffers and headers there by guest
 * physical address); the owner reserves at least ram_budget bytes for it.
 * irq_attach wires the PCI interrupt line to vmw_port_interrupt (optional:
 * without it the port delivers interrupts by polling SVGA_IRQSTATUS_PORT at
 * its wait points, which is only safe on an unshared, masked line).
 * step is one wait step of the owner (on the host: the device model runs). */
struct vmw_port_io {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    uint32_t (*port_read)(void *, uint32_t port);
    void (*port_write)(void *, uint32_t port, uint32_t value);
    uint64_t (*now_ns)(void *);
    void (*delay_us)(void *, unsigned);
    void *(*dma_alloc)(void *, size_t bytes, uint64_t *bus);
    void (*dma_free)(void *, void *, size_t bytes, uint64_t bus);
    int (*irq_attach)(void *, uint32_t irq);
    void (*irq_detach)(void *, uint32_t irq);
    void (*step)(void *);
    void (*log)(void *, const char *);
};

/* The adapter as the owner found and claimed it (15ad:0405, BAR layout of
 * vmw_setup_pci_resources for VMWGFX_PCI_ID_SVGA2). fifo is the owner's
 * mapping of BAR2 (fifo_bytes long). scanout_in_vram: the owner's
 * framebuffer lives in VRAM at offset 0 (the firmware/VBE mode), so the
 * port calls the vmw_svga_enable equivalent after vmw_device_init, as the
 * Linux legacy display unit / fbdev console does. */
struct vmw_port_config {
    uint16_t pci_device, subsystem_vendor, subsystem_device;
    uint32_t io_base;
    uint64_t vram_base, vram_bytes;
    uint64_t fifo_base;
    uint32_t fifo_bytes;
    volatile uint32_t *fifo;
    uint32_t irq;
    uint32_t ram_budget;
    bool scanout_in_vram;
};

/* What the device offers, read without any device write (preflight), and
 * the first upstream refusal that applies (NULL: the module would load). */
struct vmw_port_caps {
    uint32_t svga_id, capabilities, capabilities2, fifo_caps, mem_regs, fifo_min;
    uint32_t hwversion;
    bool pitchlock, extended_fifo, svga3d, gbobjects, command_buffers, irqmask;
    const char *refusal;     /* e.g. "no_pitchlock", "no_svga3d", "svga_id" */
};

struct vmw_port_stats {
    uint32_t capabilities, capabilities2, fifo_caps, fifo_min, fifo_max;
    uint32_t irq_mask, irqs, irq_threads, works, wait_steps, warnings;
    uint32_t pending_calls;  /* calls into units later rounds port (pending.c) */
    uint32_t cmdbuf_contexts;
    bool cmdbuf, cmdbuf_pool, has_fences, irq_installed, supports_3d, lost;
    uint32_t last_seqno, marker_seqno;
    uint64_t heap_bytes, dma_bytes, dma_retained;
    const char *fault;       /* first BUG/lockup site, NULL when healthy */
};

struct vmw_port;
int vmw_port_preflight(const struct vmw_port_io *, const struct vmw_port_config *, struct vmw_port_caps *);
/* 0, or the upstream load error (-ENOSYS no pitchlock / unsupported ID,
 * -ENOMEM, -ENXIO unusable FIFO, ...) with nothing left allocated or
 * armed. A failure after the device was touched restores what
 * vmw_device_fini restores. */
int vmw_port_create(const struct vmw_port_io *, const struct vmw_port_config *, struct vmw_port **);
/* Releases everything; a lost device (lockup, BUG) is torn down as far as
 * no further device access is needed and reported with -EIO. */
int vmw_port_destroy(struct vmw_port *);
/* Interrupt entry (top half: the original vmw_irq_handler); the thread
 * part runs at the next poll or wait step. Callable from IRQ context. */
int vmw_port_interrupt(struct vmw_port *);
/* Deliver pending interrupts and due work; nonzero after a lost device. */
int vmw_port_poll(struct vmw_port *);
/* Transport: copy bytes of SVGA commands into space reserved with the
 * original vmw_cmd_ctx_reserve and commit them (vmw_cmd_commit, or
 * vmw_cmd_commit_flush when flush), ctx_id as upstream
 * (SVGA3D_INVALID_ID = the device context of the FIFO/command buffers). */
int vmw_port_submit(struct vmw_port *, const void *cmds, uint32_t bytes, uint32_t ctx_id, bool flush);
/* The original vmw_cmd_send_fence; then vmw_port_wait waits for it with
 * vmw_fallback_wait semantics through the fence manager (timeout in ms). */
int vmw_port_fence(struct vmw_port *, uint32_t *seqno);
int vmw_port_wait(struct vmw_port *, uint32_t seqno, unsigned timeout_ms);
bool vmw_port_seqno_passed(struct vmw_port *, uint32_t seqno);
/* vmw_cmd_flush, then vmw_fallback_wait(fifo_idle) as vmw_device_fini's
 * callers use it: everything submitted has completed. */
int vmw_port_idle(struct vmw_port *, unsigned timeout_ms);
/* The original vmw_devcap_get (legacy FIFO caps block or SVGA_REG_DEV_CAP). */
uint32_t vmw_port_devcap(struct vmw_port *, uint32_t index);
/* The original vmw_devcaps_size/vmw_devcaps_copy, the bytes the
 * DRM_VMW_GET_3D_CAP ioctl returns (legacy hosts: the FIFO 3D caps block;
 * guest-backed hosts: the devcap array, or its compatibility record when
 * !gb_aware). size receives the byte count; dst may be NULL. */
int vmw_port_devcaps(struct vmw_port *, bool gb_aware, void *dst, uint32_t bytes, uint32_t *size);
bool vmw_port_supports_3d(struct vmw_port *);
void vmw_port_get_stats(const struct vmw_port *, struct vmw_port_stats *);
#ifdef CIUKI_VMW_HOST_TEST
int vmw_port_test_bug(struct vmw_port *);
#endif
#endif
