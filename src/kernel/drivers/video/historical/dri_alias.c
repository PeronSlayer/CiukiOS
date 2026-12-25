/* SPDX-License-Identifier: MIT
 * Client alias ledger (round 18). See dri_alias.h. */
#include "dri_alias.h"
#include <ciuki/abi.h>

int gpuhist_dri_alias_add(struct gpuhist_dri_alias *a, unsigned owner)
{
    if (!a || !owner) return -EINVAL;
    unsigned free_slot = GPUHIST_DRI_ALIAS_OWNERS;
    for (unsigned i = 0; i < GPUHIST_DRI_ALIAS_OWNERS; ++i) {
        if (a->entry[i].count && a->entry[i].owner == owner) { ++a->entry[i].count; return 0; }
        if (!a->entry[i].count && free_slot == GPUHIST_DRI_ALIAS_OWNERS) free_slot = i;
    }
    if (free_slot == GPUHIST_DRI_ALIAS_OWNERS) return -EBUSY;
    a->entry[free_slot].owner = owner;
    a->entry[free_slot].count = 1;
    return 0;
}

int gpuhist_dri_alias_remove(struct gpuhist_dri_alias *a, unsigned owner)
{
    if (!a) return -EINVAL;
    for (unsigned i = 0; i < GPUHIST_DRI_ALIAS_OWNERS; ++i)
        if (a->entry[i].count && a->entry[i].owner == owner) { --a->entry[i].count; return 0; }
    return -EINVAL;
}

int gpuhist_dri_alias_revoke(struct gpuhist_dri_alias *a, unsigned owner)
{
    if (!a) return -EINVAL;
    for (unsigned i = 0; i < GPUHIST_DRI_ALIAS_OWNERS; ++i) {
        unsigned who = a->entry[i].owner;
        if (!a->entry[i].count || (owner && who != owner)) continue;
        if (!a->unmap) return -EBUSY;
        int e = a->unmap(a->unmap_ctx, who);
        if (e) return e < 0 ? e : -EIO;
        if (a->entry[i].count) return -EBUSY;
    }
    return 0;
}

bool gpuhist_dri_alias_empty(const struct gpuhist_dri_alias *a)
{
    for (unsigned i = 0; i < GPUHIST_DRI_ALIAS_OWNERS; ++i) if (a && a->entry[i].count) return false;
    return true;
}
