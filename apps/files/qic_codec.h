/* QIC-122B codec. Decoder/encoder adapted from samuel/datarescue
 * qic/qic122.go and internal/testqic/compress.go (MIT).
 * Copyright (c) 2025-2026 Samuel Stauffer. See qic.NOTICE.
 * Native adaptation: bounded buffers, explicit malformed-stream errors.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_QIC_CODEC_H
#define CIUKI_QIC_CODEC_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
struct qic_bits { uint8_t *p; size_t bytes,bit; int error; };
static unsigned qic_get(struct qic_bits *b,unsigned n)
{
    unsigned value=0;
    if(n>b->bytes*8-b->bit){b->error=-EILSEQ;return 0;}
    while(n--){value=(value<<1)|((b->p[b->bit/8]>>(7-b->bit%8))&1);b->bit++;}
    return value;
}
static void qic_put(struct qic_bits *b,unsigned value,unsigned n)
{
    if(n>b->bytes*8-b->bit){b->error=-ENOSPC;return;}
    while(n--){if(value&(1u<<n))b->p[b->bit/8]|=(uint8_t)(1u<<(7-b->bit%8));b->bit++;}
}
static int qic_expand(uint8_t *out,size_t capacity,uint8_t *in,size_t size,size_t *done)
{
    struct qic_bits b={in,size,0,0};size_t count=0;
    while(b.bytes*8-b.bit>=9 && !b.error) {
        if(!qic_get(&b,1)) {
            unsigned value=qic_get(&b,8);
            if(count==capacity){b.error=-EOVERFLOW;break;}out[count++]=(uint8_t)value;
        } else {
            unsigned narrow=qic_get(&b,1),off=qic_get(&b,narrow ? 7 : 11);
            if(b.error)break;if(!off){*done=count;return 0;}
            if(off>count){b.error=-EILSEQ;break;}
            size_t length=2;unsigned value=qic_get(&b,2);
            if(value==3){length+=3;value=qic_get(&b,2);if(value==3){length+=3;do{value=qic_get(&b,4);length+=value;}while(value==15 && !b.error && length<=capacity-count);value=0;}}
            length+=value;
            if(b.error)break;if(length>capacity-count){b.error=-EOVERFLOW;break;}
            while(length--){out[count]=out[count-off];count++;}
        }
    }
    *done=count;return b.error;
}
static void qic_match(struct qic_bits *b,unsigned off,unsigned length)
{
    qic_put(b,1,1);qic_put(b,off<128,1);qic_put(b,off,off<128 ? 7 : 11);
    if(length<=4)qic_put(b,length-2,2);
    else {qic_put(b,3,2);if(length<=7)qic_put(b,length-5,2);
        else {qic_put(b,3,2);length-=8;while(length>=15){qic_put(b,15,4);length-=15;}qic_put(b,length,4);}}
}
/* A bounded 64-candidate hash chain; a full 2047-byte history. Each token
 * reserves the segment terminator before it is admitted. */
static size_t qic_pack(const uint8_t *in,size_t size,uint8_t *out,size_t capacity,size_t *consumed,
                       int32_t *previous,int32_t heads[65536])
{
    memset(out,0,capacity);for(unsigned i=0;i<65536;i++)heads[i]=-1;
    struct qic_bits b={out,capacity,0,0};size_t at=0;
    while(at<size) {
        unsigned length=1,off=0;
        if(at+1<size) {
            unsigned key=in[at]|(unsigned)in[at+1]<<8;int32_t p=heads[key];unsigned probes=0;
            while(p>=0 && at-(size_t)p<2048 && probes++<64) {
                unsigned n=0;while(at+n<size && in[p+n]==in[at+n])n++;
                if(n>length){length=n;off=(unsigned)(at-(size_t)p);}p=previous[p];
            }
        }
        unsigned need=9;
        if(length>=2)need=2+(off<128 ? 7 : 11)+(length<=4 ? 2 : length<=7 ? 4 : 8+4*((length-8)/15));
        if(b.bit+need+9>capacity*8)break;
        if(length<2){qic_put(&b,0,1);qic_put(&b,in[at],8);}else qic_match(&b,off,length);
        for(size_t p=at;p<at+length;p++){previous[p]=-1;if(p+1<size){unsigned key=in[p]|(unsigned)in[p+1]<<8;previous[p]=heads[key];heads[key]=(int32_t)p;}}
        at+=length;
    }
    qic_put(&b,0x180,9);*consumed=at;return (b.bit+7)/8;
}
#endif
