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

/* Requires an admitted native aperture, ACTIVE parent, a retained actual
 * front BO/file and module/binding, and the display/DRM lifecycle exclusion.
 * frame has no mapping and must fit wholly within the aperture. Failure
 * preserves *publication. Success owns a page-covering registry view until
 * withdraw; it creates no alias or second exclusive claim. Legacy drawing
 * remains withdrawn. The provider/function context must outlive withdraw. */
CKM_EXPORT_RETAINS(fbdev_native, fbdev_native_withdraw)
int fbdev_native_publish(const struct fbdev_aperture_lease *, const struct fb_device *frame,
                         fbdev_native_provider_fn provider, void *provider_ctx, gen_t *publication);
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
#endif
