/* NT NDIS private configuration identities. No allocation or expanding folds.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_NDIS_NAMES_H
#define CIUKI_PRIVATE_NDIS_NAMES_H
#include "system_ansi.h"
#include "../../src/shared/unicode_upper.inc"
static inline uint16_t ciuki_ndis_ansi_upper(uint8_t c)
{ return cu_unicode_upper(c<128?c:ciuki_ansi_1252[c-128]); }
/* Prefixes end at a complete relative registry component. */
static inline int ciuki_ndis_ansi_compare(const char *a,const char *b,int prefix)
{
    while(*b) {
        if(!*a || ciuki_ndis_ansi_upper((uint8_t)*a++)!=ciuki_ndis_ansi_upper((uint8_t)*b++)) return 0;
    }
    return !*a || (prefix && *a=='\\');
}
#endif
