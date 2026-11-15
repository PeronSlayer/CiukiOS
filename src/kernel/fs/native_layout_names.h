/* Header-only syntax for detached OWNER codecs, never ownership authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_NAMES_H
#define CIUKI_NATIVE_LAYOUT_NAMES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../../shared/native_locations.h"
static inline bool nl_name_fold_equal(const char *a,const char *b)
{
    for(unsigned i=0;i<64;i++) {
        unsigned x=(unsigned char)a[i],y=(unsigned char)b[i];
        if(x>='a' && x<='z') x-=32;
        if(y>='a' && y<='z') y-=32;
        if(x!=y) return false;
        if(!x) return true;
    }
    return false;
}
static inline bool nl_name_native_root(const char s[64])
{ return nl_location_native_root(s); }
#endif
