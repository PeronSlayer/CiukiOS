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
static inline void pack_media_u32(uint8_t *out,uint32_t n)
{ for(unsigned i=0;i<4;i++) out[i]=(uint8_t)(n>>(8*i)); }
/* One folder/block; optional unrelated prefix/member forces exact selection
 * and filtering in the real installer/recovery fixture. */
static inline size_t pack_media_cab(uint8_t *out,size_t capacity,const char *name,const uint8_t *data,size_t bytes,unsigned codec,int multiple)
{
    size_t prefix=multiple?5:0,plain=bytes+prefix,files=44;
    size_t entry=16+strlen(name)+1,table=entry+(multiple?sizeof("unrelated.dat")+16:0);
    size_t block=files+table,payload=codec?7:0,total=block+8+payload+plain;
    if(codec>1 || !plain || plain>32768 || total>capacity) return 0;
    memset(out,0,total);memcpy(out,"MSCF",4);pack_media_u32(out+8,(uint32_t)total);
    pack_media_u32(out+16,(uint32_t)files);out[24]=3;out[25]=1;out[26]=1;out[28]=multiple?2:1;
    pack_media_u32(out+36,(uint32_t)block);out[40]=1;out[42]=(uint8_t)codec;
    if(multiple) {
        pack_media_u32(out+files,5);memcpy(out+files+16,"unrelated.dat",sizeof("unrelated.dat"));
        files+=sizeof("unrelated.dat")+16;
    }
    pack_media_u32(out+files,(uint32_t)bytes);pack_media_u32(out+files+4,(uint32_t)prefix);
    for(const unsigned char *p=(const unsigned char *)name;*p;p++) if(*p>=128) out[files+14]|=0x80;
    memcpy(out+files+16,name,strlen(name)+1);
    size_t packed=plain+payload;
    out[block+4]=(uint8_t)packed;out[block+5]=(uint8_t)(packed>>8);
    out[block+6]=(uint8_t)plain;out[block+7]=(uint8_t)(plain>>8);
    size_t at=block+8;
    if(codec) {
        out[at++]='C';out[at++]='K';out[at++]=1;
        out[at++]=(uint8_t)plain;out[at++]=(uint8_t)(plain>>8);
        out[at++]=(uint8_t)~plain;out[at++]=(uint8_t)(~plain>>8);
    }
    if(multiple) { memcpy(out+at,"guard",5);at+=5; }
    memcpy(out+at,data,bytes);return total;
}
#endif
