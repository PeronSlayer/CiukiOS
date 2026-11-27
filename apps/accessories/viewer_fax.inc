/* SPDX-License-Identifier: MIT
 * Bounded TIFF Modified Huffman, T.4 and T.6 decoding. TIFF 6.0 sections
 * 10-11; Huffman tables: libtiff 4.7.1, third_party/tiff/t4.h (its notice).
 * Only static symbols; included once by viewer_tiff.inc. */
#define G3CODES
#include "../../third_party/tiff/t4.h"
#undef G3CODES
struct vf_bits { const uint8_t *p;size_t bytes,at;unsigned reverse; };
static int vf_bit(struct vf_bits *b)
{
    if(b->at/8>=b->bytes)return -1;
    unsigned shift=b->reverse ? b->at%8 : 7-b->at%8;
    return (b->p[b->at++/8]>>shift)&1;
}
static int vf_run(struct vf_bits *b,unsigned black,unsigned limit)
{
    const tableentry *table=black ? TIFFFaxBlackCodes : TIFFFaxWhiteCodes;
    unsigned n=black ? sizeof(TIFFFaxBlackCodes)/sizeof(*table) : sizeof(TIFFFaxWhiteCodes)/sizeof(*table),total=0;
    for(unsigned parts=0;parts<=limit/64+1;parts++) {
        unsigned code=0;int run=-1;
        for(unsigned length=1;length<=13;length++) {
            int bit=vf_bit(b);if(bit<0)return -EINVAL;code=(code<<1)|(unsigned)bit;
            for(unsigned i=0;i<n;i++)if(table[i].length==length && table[i].code==code) { run=table[i].runlen;break; }
            if(run>=0)break;
        }
        if(run<0 || (unsigned)run>limit-total)return -EINVAL;
        total+=(unsigned)run;if(run<64)return (int)total;
    }
    return -EINVAL;
}
static unsigned vf_pixel(const uint8_t *p,unsigned x) { return (p[x/8]>>(7-x%8))&1; }
static void vf_paint(uint8_t *p,unsigned from,unsigned to,unsigned black)
{ if(black)for(unsigned x=from;x<to;x++)p[x/8]|=(uint8_t)(128u>>(x%8)); }
static int vf_line(struct vf_bits *b,uint8_t *line,const uint8_t *reference,unsigned width,int two)
{
    int a0=-1;unsigned black=0;
    for(unsigned steps=0;a0<(int)width && steps<width*4+64;steps++) {
        unsigned start=a0<0 ? 0 : (unsigned)a0;
        if(!two) {
            int run=vf_run(b,black,width-start);if(run<0)return run;
            vf_paint(line,start,start+(unsigned)run,black);a0=(int)(start+(unsigned)run);black^=1;continue;
        }
        unsigned code=0,mode=0;int delta=0;
        for(unsigned length=1;length<=7;length++) {
            int bit=vf_bit(b);if(bit<0)return -EINVAL;code=(code<<1)|(unsigned)bit;
            if(length==1 && code==1) { mode=1;break; }
            if(length==3 && (code==2 || code==3)) { mode=1;delta=code==2 ? -1 : 1;break; }
            if(length==3 && code==1) { mode=2;break; }
            if(length==4 && code==1) { mode=3;break; }
            if(length==6 && (code==2 || code==3)) { mode=1;delta=code==2 ? -2 : 2;break; }
            if(length==7 && (code==2 || code==3)) { mode=1;delta=code==2 ? -3 : 3;break; }
            if(length==7 && code==1)return -ENOTSUP; /* optional uncompressed mode */
        }
        if(!mode)return -EINVAL;
        if(mode==2) {
            int first=vf_run(b,black,width-start);if(first<0)return first;
            unsigned middle=start+(unsigned)first;
            int second=vf_run(b,black^1,width-middle);if(second<0)return second;
            vf_paint(line,start,middle,black);vf_paint(line,middle,middle+(unsigned)second,black^1);
            a0=(int)(middle+(unsigned)second);continue;
        }
        unsigned b1=a0<0 ? 0 : start+1;
        while(b1<width && !(vf_pixel(reference,b1)!=black && (!b1 || vf_pixel(reference,b1-1)==black)))b1++;
        if(mode==3) {
            unsigned b2=b1<width ? b1+1 : width;
            while(b2<width && vf_pixel(reference,b2)!=black)b2++;
            if(b2<=start)return -EINVAL;
            vf_paint(line,start,b2,black);a0=(int)b2;
        } else {
            int a1=(int)b1+delta;
            if(a1<(int)start || a1>(int)width)return -EINVAL;
            vf_paint(line,start,(unsigned)a1,black);a0=a1;black^=1;
        }
    }
    return a0==(int)width ? 0 : -EINVAL;
}
static int vf_decode(const uint8_t *p,size_t n,uint8_t *raw,unsigned width,unsigned rows,unsigned compression,unsigned options,unsigned fill)
{
    size_t stride=(width+7u)/8;memset(raw,0,stride*rows);
    uint8_t *reference=calloc(1,stride);if(!reference)return -ENOMEM;
    struct vf_bits b={p,n,0,fill==2};int e=0;
    for(unsigned y=0;y<rows && !e;y++) {
        int two=compression==4;
        if(compression==3) {
            unsigned zeros=0;int bit;
            while((bit=vf_bit(&b))==0 && zeros<64)zeros++;
            if(bit!=1 || zeros<11 || zeros==64) { e=-EINVAL;break; }
            if(options&1) { int tag=vf_bit(&b);if(tag<0 || (!y && !tag)) { e=-EINVAL;break; }two=!tag; }
        }
        uint8_t *line=raw+stride*y;e=vf_line(&b,line,reference,width,two);
        if(!e)memcpy(reference,line,stride);
        if(compression==2)b.at=(b.at+7)&~(size_t)7;
    }
    free(reference);return e;
}
