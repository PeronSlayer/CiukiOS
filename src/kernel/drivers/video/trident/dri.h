/* SPDX-License-Identifier: MIT
 * Family-private entry to the embedded physical DRI transaction. No SDK ABI. */
#ifndef CIUKI_TRIDENT_DRI_H
#define CIUKI_TRIDENT_DRI_H
#include <stdbool.h>
#include "../historical/dri_physical.h"
/* Native records are already configured for the current modern screen.
 * Preflight does not enter providers or change the borrowed screen. */
bool gpuhist_trident_native_matches(void *, struct xddx *, unsigned device,
                                   unsigned bus, unsigned slot, unsigned function);
int gpuhist_trident_native_attach(void *, struct dri1_server *, struct gpuhist_dri_transport *);
int gpuhist_trident_native_detach(void *);
/* Existing display reservation held. Use this live predicate in
 * config.hardware.live; storage must be NULL (shared kernel provider),
 * budget measured by the caller. All other physical providers are mandatory.
 * Failed open can retain the SAME embedded owner. Always call close before
 * releasing native/provider/resources, including after an open error.
 * current() is borrowed within this reservation, never a process handle. */
int trident_dri_live(void *, unsigned generation);
int trident_dri_describe(struct gpuhist_dri_physical *);
int trident_dri_open(const struct gpuhist_dri_owner_config *);
int trident_dri_close(void);
struct gpuhist_dri_owner *trident_dri_current(void);
#endif
