/* Private delegated native-front service; no userspace/SDK ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FBDEV_NATIVE_H
#define CIUKI_FBDEV_NATIVE_H
#include <ciuki/fbdev.h>

/* Provider invokes map exactly once, synchronously under the actual BO's
 * reservation, with authoritative applied VMM_CACHE_UC/WC metadata. Every
 * reader/writer fence must have signaled. It unmaps/unreserves on all exits.
 * It must not retain map/map_ctx or allow transport mutation during access. */
/* mapped describes the actual BO's geometry, format and accessible extent,
 * not a copy of the requested publication. Its handle/generation/mode_id
 * are ignored. The service compares every layout field before CPU access. */
typedef int (*fbdev_native_map_fn)(void *map_ctx, const struct fb_device *mapped, int applied);
typedef int (*fbdev_native_provider_fn)(void *provider_ctx, fbdev_native_map_fn map, void *map_ctx);
/* frame and its pixels are borrowed only for this call. Never save either
 * or enter another display/DRM service. A descriptor copy cannot be used to
 * bypass the next access's view, owner, BO and fence checks. */
typedef int (*fbdev_native_pixels_fn)(void *ctx, const struct fb_device *frame);
/* A native DDX start replaces its firmware frame through the existing
 * aperture transaction. Only the current accelerator activation worker
 * may lend its initialization guard to this synchronous callback. Other
 * callers continue to see initialization in progress. Nothing retained. */
CKM_EXPORT int fbdev_native_start(int (*activate)(void *), void *ctx);

/* Requires an admitted native aperture, ACTIVE parent, a retained actual
 * front BO/file and module/binding, and the display/DRM lifecycle exclusion.
 * frame has no mapping and must fit wholly within the aperture. Failure
 * preserves *publication. Success owns a page-covering registry view until
 * withdraw; it creates no alias or second exclusive claim. Legacy drawing
 * remains withdrawn. The provider/function context must outlive withdraw. */
CKM_EXPORT_RETAINS(fbdev_native, fbdev_native_withdraw)
int fbdev_native_publish(const struct fbdev_aperture_lease *, const struct fb_device *frame,
                         fbdev_native_provider_fn provider, void *provider_ctx, gen_t *publication);
/* Optional handback of this publication's provider_ctx. After an attached
 * scanout's stop and CPU revocation, change_begin calls it OUTSIDE the
 * presenter, inside that same change. It must withdraw the publication and
 * restore/release its aperture, without ending the caller's change.
 * A failure retains the closed transaction and all dependent backing. */
CKM_EXPORT_RETAINS(fbdev_native, fbdev_native_withdraw)
int fbdev_native_handback(gen_t publication, int (*handback)(void *));
/* Snapshot contains no CPU pointer; failure leaves output unchanged. */
CKM_EXPORT int fbdev_native_snapshot(gen_t publication, struct fb_device *out);
/* Synchronous pixels under presenter + provider BO reservation. No callback
 * retained. Busy/unsignaled fences refuse access; no completion wait. */
CKM_EXPORT int fbdev_native_access(gen_t publication, fbdev_native_pixels_fn, void *ctx);
/* Drain publication and close its view before releasing the actual front BO
 * and stopping DMA. Does not release that BO or the aperture. On failure
 * callbacks stay retained and access stays refused; retry with the token.
 * Token 0 is only for cleanup of a failed publish whose view could not close.
 * All services are thread-only, IF=1, no presenter held; reentry is refused. */
CKM_EXPORT int fbdev_native_withdraw(const struct fbdev_aperture_lease *, gen_t publication);
unsigned fbdev_native_references(uint32_t lo, uint32_t hi);

/* fx-r300 continuation 19, P1 (design f7-family-radeon-r300.md 21.30; Linux
 * radeonfb_create_pinned_object/radeonfb_create and drm_fb_helper): attach a
 * LIVE publication of a pinned front as the display's frame buffer, so the
 * console, the desktop presenter and DOS windows draw straight into it.
 * Inside the stopped change that took the aperture, from the lifecycle
 * worker. One provider access proves the BO first (geometry, range, fences,
 * applied UC/WC); fbdev then maps the front through its own change window
 * with that same memory type (radeonfb: screen_base = kptr of the pinned BO
 * through the aperture). accel: the owner's accel_ops on this front, or NULL.
 * FBDEV_NATIVE_SHADOW (a BO the CPU cannot map, drm_fbdev_use_shadow_fb):
 * the writers draw into a kernel RAM shadow and the damage union is copied
 * into the front every 50 ms through fbdev_native_access (deferred I/O); no
 * accelerator then. Success ends the change; the aperture stays held until
 * a later change (fbdev_change_begin revokes the mapping, the publication
 * stays live) and the hand-back. Failure: nothing mapped, change admitted.
 * fbdev_native_withdraw refuses -EBUSY while attached. */
#define FBDEV_NATIVE_SHADOW 1u
struct accel_ops;
/* accel is retained as the live accelerator (scanned with the display's
 * slots) until the next change; the hand-back then withdraws. */
CKM_EXPORT_RETAINS(fbdev_native, fbdev_native_withdraw)
int fbdev_native_attach(const struct fbdev_aperture_lease *, gen_t publication, unsigned flags,
                                   const struct accel_ops *accel);
/* True between a successful attach and the next fbdev_change_begin. */
CKM_EXPORT bool fbdev_native_attached(void);
/* One deferred-I/O round of a shadow scanout (the scanout task runs it every
 * 50 ms): 0 copied or nothing to copy, -ENODEV not a shadow scanout, or the
 * access error (the damage is kept for the next round). */
int fbdev_native_shadow_round(void);
#endif
