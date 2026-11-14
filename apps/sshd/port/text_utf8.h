/* SPDX-License-Identifier: MIT
 * Strict bounded UTF-8 recognition for log display. No allocation or SDK. */
#ifndef CIUKI_SSH_TEXT_UTF8_H
#define CIUKI_SSH_TEXT_UTF8_H
#include <stddef.h>
/* Positive: printable scalar length. Zero: malformed/control scalar.
 * -1: a valid prefix which may continue in the next read. */
static inline int ssh_text_span(const unsigned char *s,size_t n)
{
    if(!n)return -1;
    unsigned c=s[0],need=c<128 ? 1 : c>=0xc2 && c<=0xdf ? 2 :
        c>=0xe0 && c<=0xef ? 3 : c>=0xf0 && c<=0xf4 ? 4 : 0;
    if(!need)return 0;
    if(need==1)return c>=32 && c!=127 ? 1 : 0;
    for(unsigned i=1;i<need;i++) {
        if(i==n)return -1;
        if((s[i]&0xc0)!=0x80)return 0;
        if(i==1 && ((c==0xe0 && s[i]<0xa0) || (c==0xed && s[i]>=0xa0) ||
                    (c==0xf0 && s[i]<0x90) || (c==0xf4 && s[i]>=0x90)))return 0;
    }
    /* Encoded C1 controls are controls too, including U+009B (CSI). */
    return c==0xc2 && s[1]<0xa0 ? 0 : (int)need;
}
#endif
