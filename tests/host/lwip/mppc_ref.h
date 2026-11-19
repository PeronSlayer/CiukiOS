/* Independent MPPC (RFC 2118) reference codec for the host tests. It is written
 * from the encoding tables of RFC 2118 section 4 and shares no code with the
 * FreeBSD port in src/kernel/net/lwip/mppc.c. The history model follows what
 * interoperates with Windows (FreeBSD ng_mppc): a 16384-byte window whose
 * write pointer starts at 8192; bit A (FLUSHED) clears it, bit B moves the
 * upper half to the lower half and puts the pointer back at 8192.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_MPPC_REF_H
#define CIUKI_MPPC_REF_H
#include <stdint.h>
#include <string.h>

#define MREF_HALF 8192u
struct mref {uint8_t w[2*MREF_HALF];unsigned wp,lo;};
static inline void mref_flush(struct mref *m) {memset(m->w,0,sizeof(m->w));m->wp=MREF_HALF;m->lo=MREF_HALF;}
static inline void mref_restart(struct mref *m) {memcpy(m->w,m->w+MREF_HALF,MREF_HALF);m->wp=MREF_HALF;m->lo=MREF_HALF;}

struct mbits {const uint8_t *p;unsigned n,at;};
static inline int mbits_get(struct mbits *b,unsigned k)
{
    int v=0;
    if(b->at+k>b->n*8)return -1;
    while(k--) {v=(v<<1)|((b->p[b->at>>3]>>(7-(b->at&7)))&1);b->at++;}
    return v;
}
/* Decode one MPPC packet body into the window; the new bytes are at
 * w[start..wp). Returns the number of bytes or -1. B (restart) is applied by
 * the caller through mref_restart() before the call. */
static inline int mref_decode(struct mref *m,const uint8_t *in,unsigned n,uint8_t **out)
{
    struct mbits b={in,n,0};unsigned start=m->wp;
    while(b.n*8-b.at>=8) {
        int v=mbits_get(&b,1);
        if(!v) {int x=mbits_get(&b,7);if(m->wp>=2*MREF_HALF)return -1;m->w[m->wp++]=(uint8_t)x;continue;}
        v=mbits_get(&b,1);
        if(!v) {int x=mbits_get(&b,7);if(x<0||m->wp>=2*MREF_HALF)return -1;m->w[m->wp++]=(uint8_t)(0x80|x);continue;}
        unsigned off;int x;
        if(mbits_get(&b,1)) {  /* 111 */
            if(mbits_get(&b,1)) {x=mbits_get(&b,6);if(x<0)return -1;off=(unsigned)x;}          /* 1111 + 6 */
            else {x=mbits_get(&b,8);if(x<0)return -1;off=64u+(unsigned)x;}                      /* 1110 + 8 */
        } else {x=mbits_get(&b,13);if(x<0)return -1;off=320u+(unsigned)x;}                      /* 110 + 13 */
        unsigned ones=0;
        for(;;) {x=mbits_get(&b,1);if(x<0)return -1;if(!x)break;if(++ones>12)return -1;}
        unsigned len;
        if(!ones)len=3;
        else {x=mbits_get(&b,ones+1);if(x<0)return -1;len=(1u<<(ones+1))+(unsigned)x;}
        if(off<1||off>m->wp||m->wp+len>2*MREF_HALF)return -1;
        for(unsigned i=0;i<len;i++) {m->w[m->wp]=m->w[m->wp-off];m->wp++;}
    }
    *out=m->w+start;return (int)(m->wp-start);
}

struct mwrite {uint8_t *p;unsigned at;};
static inline void mw_put(struct mwrite *w,unsigned v,unsigned k)
{while(k--) {unsigned bit=(v>>k)&1;if(!(w->at&7))w->p[w->at>>3]=0;if(bit)w->p[w->at>>3]|=(uint8_t)(0x80>>(w->at&7));w->at++;}}
static inline void mw_literal(struct mwrite *w,uint8_t c) {if(c<0x80)mw_put(w,c,8);else {mw_put(w,2,2);mw_put(w,c&0x7f,7);}}
static inline void mw_offset(struct mwrite *w,unsigned off)
{
    if(off<64) {mw_put(w,0xf,4);mw_put(w,off,6);}
    else if(off<320) {mw_put(w,0xe,4);mw_put(w,off-64,8);}
    else {mw_put(w,6,3);mw_put(w,off-320,13);}
}
static inline void mw_length(struct mwrite *w,unsigned len)
{
    if(len==3) {mw_put(w,0,1);return;}
    unsigned k=0;while((len>>(k+2))!=0)k++;  /* len in [2^(k+1), 2^(k+2)): k ones, a zero, then k+1 bits */
    for(unsigned i=0;i<k;i++)mw_put(w,1,1);
    mw_put(w,0,1);mw_put(w,len-(1u<<(k+1)),k+1);
}
static inline void mw_copy(struct mwrite *w,unsigned off,unsigned len) {mw_offset(w,off);mw_length(w,len);}
/* Greedy longest-match encoder over the window; returns the byte count and
 * sets *restart when bit B must be sent (the caller applies mref_restart()). */
static inline unsigned mref_encode(struct mref *m,const uint8_t *in,unsigned n,uint8_t *out,int *restart)
{
    struct mwrite w={out,0};
    *restart=0;
    if(m->wp+n>=2*MREF_HALF) {*restart=1;mref_restart(m);}
    unsigned i=0;
    while(i<n) {
        unsigned best=0,bestoff=0;
        if(n-i>=3) for(unsigned off=1;off<=8191&&off<=m->wp-m->lo;off++) {
            unsigned len=0;
            while(i+len<n&&len<8191) {
                /* the source of an overlapping copy is a byte just produced */
                uint8_t src=len<off?m->w[m->wp-off+len]:in[i+len-off];
                if(src!=in[i+len])break;
                len++;
            }
            if(len>best) {best=len;bestoff=off;}
        }
        if(best>=3) {mw_copy(&w,bestoff,best);memcpy(m->w+m->wp,in+i,best);m->wp+=best;i+=best;}
        else {mw_literal(&w,in[i]);m->w[m->wp++]=in[i++];}
    }
    return (w.at+7)/8;
}
#endif
