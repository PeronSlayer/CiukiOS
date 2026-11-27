/* Authored test media, independent of the decoder. Fixed LZH alphabets and
 * stored DEFLATE frames suffice for local/joined transaction fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TEST_PACK_MEDIA_H
#define CIUKI_TEST_PACK_MEDIA_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
static inline int pack_media_bits(uint8_t *out,size_t capacity,size_t *at,unsigned value,unsigned bits)
{
    if(*at>capacity*8 || bits>capacity*8-*at) return -1;
    for(unsigned i=0;i<bits;i++,(*at)++) {
        if(!(*at&7)) out[*at/8]=0;
        out[*at/8]|=(uint8_t)(((value>>(bits-i-1))&1u)<<(7-(*at&7)));
    }
    return 0;
}
static inline size_t pack_media_body(uint8_t *out,size_t capacity,const uint8_t *data,size_t bytes,unsigned method)
{
    size_t at=0;
    if(method==3) {
        if(pack_media_bits(out,capacity,&at,0,24)) return 0; /* fixed alphabets */
        for(size_t i=0;i<bytes;) {
            unsigned n=bytes-i>32?32:(unsigned)(bytes-i);
            if(pack_media_bits(out,capacity,&at,0,4) || pack_media_bits(out,capacity,&at,n-1,5)) return 0;
            for(unsigned j=0;j<n;j++,i++) if(pack_media_bits(out,capacity,&at,data[i],8)) return 0;
        }
        return (at+7)/8;
    }
    if(method==4) {
        for(size_t i=0;i<bytes;) {
            unsigned n=bytes-i>32768?32768:(unsigned)(bytes-i),size=n+7;
            if(at>capacity || n+9>capacity-at) return 0;
            out[at++]=(uint8_t)size;out[at++]=(uint8_t)(size>>8);
            out[at++]='C';out[at++]='K';out[at++]=1; /* final stored DEFLATE */
            out[at++]=(uint8_t)n;out[at++]=(uint8_t)(n>>8);
            out[at++]=(uint8_t)~n;out[at++]=(uint8_t)(~n>>8);
            memcpy(out+at,data+i,n);at+=n;i+=n;
        }
        if(at>capacity || 2>capacity-at) return 0;
        out[at++]=0;out[at++]=0;return at;
    }
    return 0;
}
#endif
