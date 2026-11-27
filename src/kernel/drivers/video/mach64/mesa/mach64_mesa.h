/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5) Mach64: seam of the drm.git mach64 DRI1 module port
 * (docs/validation/fx-mesamach64.md). One instance is one client of the
 * original module: its own drm_device, SAREA, 16 KiB descriptor ring and
 * DMA buffers in private RAM, initialized with DRM_MACH64_INIT_DMA
 * (is_pci, MACH64_MODE_MMIO). Every copied control runs through the
 * original ioctl table into the module's pseudo-DMA dispatcher, whose
 * register writes reach the owner's bounded MMIO callbacks. Nothing here
 * probes PCI, maps a BAR or enables bus mastering; the interrupt is the
 * owner's device instance below (fx-legacydrm). */
#ifndef CIUKI_MACH64_MESA_H
#define CIUKI_MACH64_MESA_H
#include <stdint.h>
#include <stddef.h>

/* Original DMA buffer pool (each MACH64_BUFFER_SIZE). Pseudo-DMA completes
 * every queued buffer before the ioctl returns, so the pool only needs the
 * buffers of one ioctl: state, scissor and the copied vertex buffer. */
#define MACH64_MESA_BUFFERS 8u
#define MACH64_MESA_BUFFER_BYTES 16384u
#define MACH64_MESA_RING_BYTES 16384u
/* DRM register offsets (mach64_drv.h): block 1 at 0x000, block 0 at 0x400. */
#define MACH64_MESA_REGISTER_BYTES 0x800u

struct mach64_mesa;
struct mach64_mesa_host {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    /* DRM register offset (< 0x800, dword aligned). A write the owner
     * refuses returns an error; the instance then stops writing. */
    uint32_t (*read)(void *, unsigned);
    int (*write)(void *, unsigned, uint32_t);
    void (*delay)(void *, unsigned);
    /* Optional: heap copies for attachment transfers (after idle). */
    int (*memory)(void *, uint32_t, void *, uint32_t, int);
    /* Optional: after every completed ioctl (the module has gone idle),
     * the owner restores its 2D register context, as X.Org's
     * ATIMach64Sync does when NeedDRISync is set. */
    int (*restore)(void *);
    /* Optional: one original DRM_INFO/DRM_ERROR line, without newline. */
    void (*log)(void *, const char *);
    /* fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.4), optional,
     * both or neither: pinned, physically contiguous DMA memory below 4 GiB
     * whose bus address is a multiple of align (the 16 KiB descriptor ring,
     * the DMA buffers, mach64_bm_dma_test's page). With them the instance
     * requests the DDX's default MACH64_MODE_DMA_ASYNC on a PCI board
     * (xf86-video-mach64 6.9.7 aticonfig.c 375): the module's own
     * mach64_bm_dma_test decides, and falls back to pseudo-DMA by itself.
     * The host must have PCI bus mastering on before mach64_mesa_create. */
    void *(*dma_alloc)(void *, uint32_t bytes, uint32_t align, uint32_t *bus);
    void (*dma_free)(void *, void *, uint32_t bytes, uint32_t bus);
};
/* Offsets are absolute VRAM bytes; pitches are pixels (multiples of 8), as
 * ATIDRIServerInfoRec front/back/depthPitch. Depth is always 16-bit
 * (atidri.c ATIDRIKernelInit depth_bpp = 16). */
struct mach64_mesa_config {
    uint32_t chipset, width, height, color_bits;
    uint32_t heap_first, heap_bytes, front, back, depth, pitch;
    uint32_t texture, texture_bytes, texture_log2_granularity;
};
struct mach64_mesa_stats {
    uint64_t submissions, draws, blits, clears, swaps, register_writes, rejected;
    /* Failures after the module queued or wrote anything (timeouts, refused
     * or dead registers): the engine state is unknown; the owner
     * quarantines. Preflight and the module's own vertex verification
     * refusals are counted in rejected only. */
    uint64_t faults;
    uint32_t last_error;
};
uint32_t mach64_mesa_resident_bytes(void);
int mach64_mesa_config_valid(const struct mach64_mesa_config *);
/* Runs the original DRM_MACH64_INIT_DMA. Null on any failure. */
struct mach64_mesa *mach64_mesa_create(const struct mach64_mesa_host *, const struct mach64_mesa_config *);
/* Original DRM_MACH64_CLEANUP_DMA, then frees the private RAM. */
void mach64_mesa_destroy(struct mach64_mesa *);
/* One copied wire record (sdk/mesa/drivers/mach64/wire.h). The record is
 * checked completely before the module runs; result receives GETPARAM's
 * value (zero otherwise). */
int mach64_mesa_control(struct mach64_mesa *, unsigned, void *, uint32_t, uint32_t *);
/* Original DRM_MACH64_IDLE (mach64_do_dma_idle). */
int mach64_mesa_idle(struct mach64_mesa *);
/* Packed-row attachment / texture transfers: plane is CIUKI_DRM_TEXTURE,
 * _FRONT, _BACK or _DEPTH. Mach64 attachments are linear. */
int mach64_mesa_transfer(struct mach64_mesa *, uint32_t, uint32_t, void *, uint32_t, int);
void mach64_mesa_get_stats(const struct mach64_mesa *, struct mach64_mesa_stats *);
/* log2 texture granularity the DDX chooses for a local texture heap
 * (xf86-video-mach64 6.9.6 atiscreen.c: ATIMinBits((size-1)/64), at least
 * MACH64_LOG_TEX_GRANULARITY); the heap is then rounded down to it. */
unsigned mach64_mesa_granularity(uint32_t);
/* fx-legacydrm (docs/design/mesa-drm-port.md L.6): the owner's device
 * instance, where the original mach64_irq.c runs on the shared DRI1 core
 * (src/kernel/drivers/video/drm/dri1_irq.h). host needs read/write only;
 * its write must admit MACH64_CRTC_INT_CNTL (0x418), the one register this
 * instance writes, from the IRQ callback too; a read of all ones means the
 * owner is gone. As the X.Org DDX installs after DRM_MACH64_INIT
 * (xf86-video-mach64 6.9.6 atidri.c 923-955 ATIDRIIrqInit, called at 1277):
 * irq_init runs dri1_init(vbl) with the module's hooks and one CRTC, the
 * platform binds its chain slot to vbl, irq_install runs
 * drm_legacy_irq_install; irq_uninstall is drmCtlUninstHandler. vbl is the
 * platform's and must outlive a refused removal. set_irq gives a client the
 * line its original mach64_getparam reports for MACH64_PARAM_IRQ_NR. */
struct dri1_device;
struct dri1_platform;
struct dri1_wait_vblank;
struct mach64_mesa *mach64_mesa_irq_create(const struct mach64_mesa_host *);
void mach64_mesa_irq_destroy(struct mach64_mesa *);
int mach64_mesa_irq_init(struct mach64_mesa *, struct dri1_device *, const struct dri1_platform *, unsigned slot);
int mach64_mesa_irq_install(struct mach64_mesa *, unsigned irq);
int mach64_mesa_irq_uninstall(struct mach64_mesa *);
unsigned mach64_mesa_irq_line(const struct mach64_mesa *);
int mach64_mesa_irq_wait_vblank(struct mach64_mesa *, struct dri1_wait_vblank *);
uint32_t mach64_mesa_irq_vblanks(const struct mach64_mesa *);
void mach64_mesa_set_irq(struct mach64_mesa *client, unsigned line);
/* Registers the module may write in pseudo-DMA mode (port allow-list). */
int mach64_mesa_writable(unsigned);
/* fx-legacydrm round 6 (L.12.4): the registers a bus-master instance also
 * writes by MMIO: DST_HEIGHT_WIDTH (mach64_ring_resume's kick) and
 * PAT_REG0/PAT_REG1 (mach64_bm_dma_test, restored at its end). */
int mach64_mesa_bm_register(unsigned);
/* 1 when the module runs bus-master DMA (its DMA test passed): requests
 * return without waiting for the engine and the descriptor ring keeps
 * running between them; 0 in pseudo-DMA mode (every request synchronous,
 * the 2D context restored at its end, as before). */
int mach64_mesa_bus_master(const struct mach64_mesa *);
/* The end of a bus-master instance's run (the owner's release, L.8.1 A2):
 * the original mach64_do_dma_idle (ring drained, mach64_ring_stop: SRC_CNTL
 * 0 and BUS_MASTER_DIS, the used buffers released), then the host's
 * restore (the 2D context, ATIMach64Sync). A failure is a fault: the engine
 * state is unknown and the owner quarantines. Pseudo-DMA: 0. */
int mach64_mesa_release(struct mach64_mesa *);
/* Descriptors queued and not yet fetched, or the engine active (register
 * reads; inside the owner's section). Pseudo-DMA: 0. */
int mach64_mesa_busy(struct mach64_mesa *);
#endif
