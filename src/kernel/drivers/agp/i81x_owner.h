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
/* fx-intelops round 11 (lead decision 1 of R10.8): exported to INTEL.CKM,
 * whose i810/i815 DDX owner (intelddx/owner.c) runs the handover. begin
 * keeps the caller's owner record (its context and the two callbacks, module
 * code) until a successful end: a RETAINS export of table ciuki_agp_i81x,
 * released by ciuki_agp_i81x_handover_end (docs/design/kernel-modules.md
 * KM10.7, "Registration exports"). */
CKM_EXPORT_RETAINS(ciuki_agp_i81x, ciuki_agp_i81x_handover_end)
int ciuki_agp_i81x_handover_begin(const struct ciuki_agp_pci *,
                                const struct ciuki_agp_i81x_owner *,
                                struct ciuki_agp_status *);
/* After the upstream DDX has left/closed and released all AGP objects.
 * Refusal retains the provider, saved table and every lease for retry.
 * Only success permits the caller to publish the restored firmware view. */
CKM_EXPORT int ciuki_agp_i81x_handover_end(void);
/* KM10.7 scanner of the ciuki_agp_i81x table: the retained owner's context
 * and callbacks lying in [lo, hi) (0 outside a handover). No lock, no side
 * effect; the display class's slot scan sums it (fbdev.c). */
unsigned ciuki_agp_i81x_references(uint32_t lo, uint32_t hi);
#endif
