/* Serialized legacy Intel display transaction. Private kernel interface.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_INTEL_DDX_OWNER_H
#define CIUKI_INTEL_DDX_OWNER_H
#include <ciuki/fbdev.h>
#include "../xddx/include/resources.h"
#include "../xddx/include/xddx_port.h"

/* Caller-owned storage must survive a refused end. The transaction stops the
 * incumbent accelerator, lends the entire aperture to the single AGP provider
 * and keeps CPU presentation/firmware excluded until original DDX state and
 * every firmware PTE have been restored. No operational registry admission is
 * implied: full DRI1 composition is a separate prerequisite. */
struct intel_ddx_owner {
    struct fb_device firmware;
    struct fbdev_aperture_lease aperture;
    struct xddx_resource registers, table, font, mono, color;
    struct xddx_pci pci;
    struct xddx_services services;
    struct xddx_services agp;
    struct xddx *ddx;
    void *frame_window;
    volatile uint8_t *frame;
    uint32_t aperture_bytes, root;
    bool changing, lent, restored, stopped, checked, closing, faulted;
    const struct pci_func *function;
};
/* Zero-initialized storage, thread context, no display/DRM lock held. Begin
 * attempts rollback on failure; a remaining changing flag requires end retry
 * and retained storage. A failed publication may remain contained by fbdev.
 * Only one transaction is admitted, including during failed rollback. */
int intel_ddx_owner_begin(struct intel_ddx_owner *, const struct pci_func *,
                         const struct xddx_layout *, const struct xddx_mode *);
int intel_ddx_owner_end(struct intel_ddx_owner *);
/* Borrow only while the stopped display transaction is held, before the
 * first end attempt. The caller serializes borrowed calls against end. */
struct xddx *intel_ddx_owner_port(struct intel_ddx_owner *);
#endif
