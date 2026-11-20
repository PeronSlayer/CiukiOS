/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5) Mach64: seam of the drm.git mach64 DRI1 module port
 * (docs/validation/fx-mesamach64.md). One instance is one client of the
 * original module: its own drm_device, SAREA, 16 KiB descriptor ring and
 * DMA buffers in private RAM, initialized with DRM_MACH64_INIT_DMA
 * (is_pci, MACH64_MODE_MMIO). Every copied control runs through the
 * original ioctl table into the module's pseudo-DMA dispatcher, whose
 * register writes reach the owner's bounded MMIO callbacks. Nothing here
 * probes PCI, maps a BAR, enables bus mastering or installs an interrupt. */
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
/* Registers the module may write in pseudo-DMA mode (port allow-list). */
int mach64_mesa_writable(unsigned);
#endif
