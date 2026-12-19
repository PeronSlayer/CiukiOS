/* Serialized display-owner handover, private kernel interface.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_I81X_OWNER_H
#define CIUKI_I81X_OWNER_H
#include <ciuki/agp.h>

/* The caller holds the display transaction throughout this lifetime: no
 * presenter, firmware, native accelerator or other GTT publisher may run.
 * access checks the retained PCI/MMIO/aperture leases and generation;
 * quiesce proves all GPU users stopped, without revoking those leases.
 * Neither callback may merely report a software wedge as an idle proof. */
struct ciuki_agp_i81x_owner {
    void *ctx;
    int (*access)(void *ctx);
    int (*quiesce)(void *ctx);
};
int ciuki_agp_i81x_handover_begin(const struct ciuki_agp_pci *,
                                const struct ciuki_agp_i81x_owner *,
                                struct ciuki_agp_status *);
/* After the upstream DDX has left/closed and released all AGP objects.
 * Refusal retains the provider, saved table and every lease for retry.
 * Only success permits the caller to publish the restored firmware view. */
int ciuki_agp_i81x_handover_end(void);
#endif
