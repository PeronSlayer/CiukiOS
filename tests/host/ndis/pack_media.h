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
    size_t block=files+table,packed=codec==3?((1013+plain*8+15)/16)*2:plain+(codec==2?16+(plain&1):codec?7:0);
    size_t total=block+8+packed;
    if(codec>3 || !plain || plain>32768 || total>capacity) return 0;
    memset(out,0,total);memcpy(out,"MSCF",4);pack_media_u32(out+8,(uint32_t)total);
    pack_media_u32(out+16,(uint32_t)files);out[24]=3;out[25]=1;out[26]=1;out[28]=multiple?2:1;
    pack_media_u32(out+36,(uint32_t)block);out[40]=1;out[42]=(uint8_t)(codec>=2?3:codec);out[43]=codec>=2?15:0;
    if(multiple) {
        pack_media_u32(out+files,5);memcpy(out+files+16,"unrelated.dat",sizeof("unrelated.dat"));
        files+=sizeof("unrelated.dat")+16;
    }
    pack_media_u32(out+files,(uint32_t)bytes);pack_media_u32(out+files+4,(uint32_t)prefix);
    for(const unsigned char *p=(const unsigned char *)name;*p;p++) if(*p>=128) out[files+14]|=0x80;
    memcpy(out+files+16,name,strlen(name)+1);
    out[block+4]=(uint8_t)packed;out[block+5]=(uint8_t)(packed>>8);
    out[block+6]=(uint8_t)plain;out[block+7]=(uint8_t)(plain>>8);
    size_t at=block+8;
    if(codec==1) {
        out[at++]='C';out[at++]='K';out[at++]=1;
        out[at++]=(uint8_t)plain;out[at++]=(uint8_t)(plain>>8);
        out[at++]=(uint8_t)~plain;out[at++]=(uint8_t)(~plain>>8);
    }
    if(codec>=2) {
        uint8_t *body=out+at;size_t bits=0,cap=capacity-at;
        if(pack_media_bits(body,cap,&bits,0,1) || pack_media_bits(body,cap,&bits,codec==2?3:1,3) ||
           pack_media_bits(body,cap,&bits,(unsigned)plain,24)) return 0;
        if(codec==2) {
            if(pack_media_bits(body,cap,&bits,0,16-(unsigned)(bits&15))) return 0;
            at+=bits/8;
            for(unsigned i=0;i<3;i++) { pack_media_u32(out+at,1);at+=4; }
        } else {
            /* Literal main alphabet (256 codes of length 8), no length
             * footer symbols. Pretree codes 0 and 9 are each one bit. */
            for(unsigned group=0;group<3;group++) {
                for(unsigned i=0;i<20;i++) if(pack_media_bits(body,cap,&bits,i==0 || i==9?1:0,4)) return 0;
                unsigned entries=group==0?256:group==1?240:249;
                for(unsigned i=0;i<entries;i++) if(pack_media_bits(body,cap,&bits,group==0,1)) return 0;
            }
            const uint8_t *guard=(const uint8_t *)"guard";
            for(size_t i=0;i<plain;i++) if(pack_media_bits(body,cap,&bits,i<prefix?guard[i]:data[i-prefix],8)) return 0;
            if(bits&15) if(pack_media_bits(body,cap,&bits,0,16-(unsigned)(bits&15))) return 0;
            /* The bit writer is byte-oriented; LZX serializes 16-bit words
             * little-endian. This conversion applies only to encoded bits. */
            for(size_t i=0;i<bits/8;i+=2) { uint8_t b=body[i];body[i]=body[i+1];body[i+1]=b; }
            return total;
        }
        for(size_t i=0;i<bits/8;i+=2) { uint8_t b=body[i];body[i]=body[i+1];body[i+1]=b; }
    }
    if(multiple) { memcpy(out+at,"guard",5);at+=5; }
    memcpy(out+at,data,bytes);return total;
}
#endif
