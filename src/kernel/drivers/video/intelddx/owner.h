/* Serialized legacy Intel display transaction. Private kernel interface.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_INTEL_DDX_OWNER_H
#define CIUKI_INTEL_DDX_OWNER_H
#include <ciuki/fbdev.h>
#include <ciuki/accel.h>
#include "../xddx/include/resources.h"
#include "../xddx/include/xddx_port.h"

/* Caller-owned storage must survive a refused end. The transaction stops the
 * incumbent accelerator, lends the entire aperture to the single AGP provider
 * and keeps firmware excluded until original DDX state and every firmware
 * PTE have been restored. CPU presentation opens only on an explicitly
 * attached retained native front. No operational registry admission is
 * implied: full DRI1 composition is a separate prerequisite. */
struct intel_ddx_owner {
    struct fb_device firmware;
    struct fb_device front;
    struct accel_ops ops;
    gen_t publication;
    struct fbdev_aperture_lease aperture;
    struct xddx_resource registers, table, font, mono, color;
    struct xddx_pci pci;
    struct xddx_services services;
    struct xddx_services agp;
    struct xddx *ddx;
    /* fx-intelops round 4 item 3: the Linux v6.1.100 i810 DRM module of
     * this transaction (i810/drm_owner.h), the X server's libdrm provider
     * (services.drm/drm_ctx); destroyed before the aperture goes back. */
    struct i810_drm_owner *drm;
    void *frame_window;
    volatile uint8_t *frame;
    uint32_t aperture_bytes, root;
    bool changing; /* owner transaction retained, including while native front is attached */
    bool lent, restored, stopped, checked, closing, faulted;
    bool front_reference, native_pending, attached, callback_busy, cpu_safe;
    const struct pci_func *function;
};
/* Zero-initialized storage, thread context, no display/DRM lock held. Begin
 * attempts rollback on failure; a remaining changing flag requires end retry
 * and retained storage. A failed publication may remain contained by fbdev.
 * Only one transaction is admitted, including during failed rollback. */
int intel_ddx_owner_begin(struct intel_ddx_owner *, const struct pci_func *,
                         const struct xddx_layout *, const struct xddx_mode *);
int intel_ddx_owner_end(struct intel_ddx_owner *);
/* Publish/attach the retained original front through fbdev's native service.
 * Optional continuation of begin; failure keeps the transaction for retry
 * or end. Does not install a display-registry/DRI1 owner. */
int intel_ddx_owner_publish(struct intel_ddx_owner *);
/* Borrow only while the stopped display transaction is held, before native
 * front retention or the first end attempt. The caller serializes borrowed
 * calls against publish/end; attached drawing uses the retained accel_ops. */
struct xddx *intel_ddx_owner_port(struct intel_ddx_owner *);
#endif
