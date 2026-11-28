/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 18: the ledger of client aliases of a retained DRI1 owner (the DRM `revoke` provider's
 * proof). The copied transport creates no process alias, so the ledger is normally empty and revoke only
 * proves that; a frontend that ever maps SAREA, DMA or framebuffer pages into a process registers each alias
 * here and supplies the teardown, and revoke succeeds only when the ledger is empty afterwards (never on a
 * teardown that left an alias). Allocation-free, bounded, independent of the display generation. */
#ifndef CIUKI_GPUHIST_DRI_ALIAS_H
#define CIUKI_GPUHIST_DRI_ALIAS_H
#include <stdbool.h>
#define GPUHIST_DRI_ALIAS_OWNERS 8u
struct gpuhist_dri_alias {
    /* Unmaps every alias of `owner`, removing each from the ledger. NULL: nothing can remove an alias. */
    int (*unmap)(void *ctx, unsigned owner);
    void *unmap_ctx;
    struct { unsigned owner, count; } entry[GPUHIST_DRI_ALIAS_OWNERS];
};
/* add: -22 for owner 0, -16 when the table is full. remove: -22 for an unknown alias. */
int gpuhist_dri_alias_add(struct gpuhist_dri_alias *, unsigned owner);
int gpuhist_dri_alias_remove(struct gpuhist_dri_alias *, unsigned owner);
/* owner 0: every owner. -16 when an alias exists and cannot be removed, the teardown's error otherwise
 * (a positive value is -5), -16 again when the teardown left one behind. */
int gpuhist_dri_alias_revoke(struct gpuhist_dri_alias *, unsigned owner);
bool gpuhist_dri_alias_empty(const struct gpuhist_dri_alias *);
#endif
