/* Registry and IRQ owners are copied names, never pointer identities.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_OWNERSHIP_H
#define CIUKI_NDIS_OWNERSHIP_H
#include <stdbool.h>
static inline bool ndis_owner_matches(const char *a,const char *b)
{
    if(!a || !b) return false;
    for(unsigned i=0;i<32;i++) { if(a[i]!=b[i]) return false;if(!a[i]) return true; }
    return false; /* registry.c's copied owner must terminate in 32 bytes */
}
#endif
