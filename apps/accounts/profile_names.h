/* Recover the raw ASCII FAT alias from file-info's case-preserved spelling.
 * NTRes case flags affect presentation; they do not change the 11 directory
 * bytes. The alias number comes from the filesystem, never this conversion.
 * SPDX-License-Identifier: MIT */
#ifndef ACCT_PROFILE_NAMES_H
#define ACCT_PROFILE_NAMES_H
#include <stdint.h>
static inline int acct_profile_short_raw(const char *name,uint8_t out[11])
{
    unsigned part=0,at=0;
    for(unsigned i=0;i<11;i++) out[i]=' ';
    for(unsigned i=0;i<16;i++) {
        unsigned c=(unsigned char)name[i];
        if(!c) return at>0;
        if(c=='.') { if(part || !at) return 0;part=1;at=0;continue; }
        if(at>=(part?3u:8u) || c>=128 || c<33) return 0;
        if(c>='a' && c<='z') c-=32;
        out[(part?8:0)+at++]=(uint8_t)c;
    }
    return 0;
}
#endif
