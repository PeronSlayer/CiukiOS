/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 6 (directive items 1-2): radeon2d's kernel side of the
 * R300/R4xx KMS render3d backend (kms_owner.c, staged with the module).
 * driver.c reaches these through weak references; until the staged
 * object is linked (only the kernel firmware hook, gpuplat N6, is left)
 * radeon_kms_host_start finds no backend and does nothing. */
#ifndef CIUKI_RADEON2D_KMS_HOST_H
#define CIUKI_RADEON2D_KMS_HOST_H
#include <stdbool.h>
#include <stdint.h>

struct radeon_engine;
struct fb_device;
struct pci_func;
struct render3d_backend;

/* After radeon2d's activation of a start on an R300/R4xx board: the
 * backend configured with the engine, the function, radeon2d's register
 * window (the whole 64 KiB BAR2) and the VRAM radeon2d vouches for; the
 * heap and the aperture window are taken at the module's load (kms_vram.h). */
void radeon_kms_host_start(struct radeon_engine *engine, const struct fb_device *fb, const struct pci_func *pci,
                           void *registers, uint32_t register_bytes, uint32_t vram);
/* The 3D backend of this start when the KMS module serves it, else NULL. */
const struct render3d_backend *radeon_kms_host_backend(void);
/* Before radeon2d's runtime_stop releases its claims: 0, -EBUSY
 * (transient) or -EIO (the module keeps the device and its VRAM). */
int radeon_kms_host_stop(void);
/* After radeon2d's stop released its claims. */
void radeon_kms_host_forget(void);
/* Round 7 (D23): the store of the module's attempt marker (radeon2d's
 * attempt_begin binds it, as radeon3d_bind_vfs), and whether an earlier
 * boot's unfinished attempt keeps 3D off for this one. */
struct vfs;
void radeon_kms_host_bind_vfs(struct vfs *vfs);
bool radeon_kms_host_attempt_retained(void);

struct radeon_kms_host_stats {
    bool started, held;
    const char *reason;
    uint32_t heap_first, heap_end, holds, refusals;
    /* round 7: the module's on-demand aperture mappings (round 8: the
     * kernel's freeable ioremap, kms_vram.h; no io window) */
    uint32_t io_live, io_total, io_wc, io_refusals, io_peak_pages;
};
void radeon_kms_host_get_stats(struct radeon_kms_host_stats *);
/* fx-r300 continuation 19 (design 21.30): after radeon_kms_host_start on
 * the firmware frame radeon2d serves, the KMS scanout worker (kms_worker.h)
 * registered with the display when the KMS module is selected, the layout
 * is one ATI's KMS driver accepts and the scanout is admitted (pending the
 * lead's decision). Idempotent. */
void radeon_kms_host_worker_start(const struct fb_device *fb, const struct pci_func *pci);
/* A read-only native qualification refusal, after releasing its claims.
 * Nominate the independent KMS worker without a native engine or mapping.
 * No rendering backend is selected until that worker supplies a provider. */
int radeon_kms_host_nominate(const struct fb_device *, const struct pci_func *, uint32_t vram);
/* RADEON.CKM's exit: 0, or -EBUSY while the scanout is attached. */
int radeon_kms_host_worker_stop(void);
const char *radeon_kms_host_worker_reason(void);
#endif
