/* Serialized legacy Intel display transaction. Private kernel interface.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_INTEL_DDX_OWNER_H
#define CIUKI_INTEL_DDX_OWNER_H
#include <ciuki/fbdev.h>
#include <ciuki/accel.h>
#include "../xddx/include/resources.h"
#include "../xddx/include/xddx_port.h"
#include "../xddx/include/bios.h"

/* Caller-owned storage must survive a refused end. The transaction stops the
 * incumbent accelerator, lends the entire aperture to the single AGP provider
 * and keeps firmware excluded until original DDX state and every firmware
 * PTE have been restored. CPU presentation opens only on an explicitly
 * attached retained native front. driver.c registers this transaction;
 * successful DRI1 publication is additionally required for its DRM backend. */
struct task;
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
    struct xddx_services firmware_ddc;
    struct xddx_bios_lease bios;
    uint8_t monitor_edid[128];
    bool monitor_valid;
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
    bool automatic_handback;
    /* fx-intelops round 10 (review r3 finding 3): the task inside
     * intel_ddx_owner_end (one teardown at a time) and whether it is in
     * fbdev_change_begin, whose automatic handback re-enters on that task. */
    struct task *ending;
    bool ending_change;
    int (*before_stop)(void *);
    void *stop_ctx;
    const struct pci_func *function;
};
/* Zero-initialized storage, thread context, no display/DRM lock held. Begin
 * attempts rollback on failure; a remaining changing flag requires end retry
 * and retained storage. A failed publication may remain contained by fbdev.
 * Only one transaction is admitted, including during failed rollback. */
int intel_ddx_owner_begin(struct intel_ddx_owner *, const struct pci_func *,
                         const struct xddx_layout *, const struct xddx_mode *);
int intel_ddx_owner_end(struct intel_ddx_owner *);
int intel_ddx_owner_end_in_change(struct intel_ddx_owner *);
/* Publish/attach the retained original front through fbdev's native service.
 * Optional continuation of begin; failure keeps the transaction for retry
 * or end. driver.c installs the display descriptor and automatic handback. */
int intel_ddx_owner_publish(struct intel_ddx_owner *);
/* Borrow only while the stopped display transaction is held, before native
 * front retention or the first end attempt. The caller serializes borrowed
 * calls against publish/end; attached drawing uses the retained accel_ops. */
struct xddx *intel_ddx_owner_port(struct intel_ddx_owner *);
#endif
