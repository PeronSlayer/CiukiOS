/* SPDX-License-Identifier: MIT
 * Clean a bounded, NUL-terminated caption after snprintf: retain UTF-8,
 * discard a scalar cut by the byte limit, replace controls/malformed bytes. */
#ifndef CIUKI_CAPTION_H
#define CIUKI_CAPTION_H
#include "theme.h"
#include <string.h>
static inline void desk_caption_clean(char *text)
{
    char *out=text;const char *s=text;
    while(*s) {
        unsigned lead=(unsigned char)*s;
        unsigned need=lead>=0xc2 && lead<=0xdf ? 2 : lead>=0xe0 && lead<=0xef ? 3 : lead>=0xf0 && lead<=0xf4 ? 4 : 1;
        unsigned available=1;
        while(available<need && ((unsigned char)s[available]&0xc0)==0x80)available++;
        if(available<need && !s[available])break;
        size_t used;unsigned cp=desk_utf8_decode(s,&used);
        if(cp<32 || (cp>=127 && cp<160) || (cp==0xfffd && used==1)) *out++='?';
        else { memmove(out,s,used);out+=used; }
        s+=used;
    }
    *out=0;
}
#endif
