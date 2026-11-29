/* SPDX-License-Identifier: MIT. Independently encoded test diagrams, MS-WMF/MS-EMF.
 * Deliberately does not use production record identifiers or the renderer. */
#ifndef METAVIEW_FIXTURE_H
#define METAVIEW_FIXTURE_H
#include <assert.h>
#include <stdint.h>
#include <string.h>
struct mf_fixture { uint8_t b[4096]; unsigned n,records; };
static inline void mf16(uint8_t *b,unsigned v) { b[0]=(uint8_t)v;b[1]=(uint8_t)(v>>8); }
static inline void mf32(uint8_t *b,uint32_t v) { mf16(b,v);mf16(b+2,v>>16); }
static inline void mf_w(struct mf_fixture *f,unsigned op,const unsigned *v,unsigned count)
{
    unsigned n=6+count*2;assert(f->n+n<=sizeof(f->b));uint8_t *b=f->b+f->n;
    mf32(b,n/2);mf16(b+4,op);for (unsigned k=0;k<count;k++) mf16(b+6+2*k,v[k]);f->n+=n;
}
#define MF_W(f,op,...) do { const unsigned values[]={__VA_ARGS__};mf_w(f,op,values,sizeof(values)/sizeof(*values)); } while (0)
static inline void mf_e(struct mf_fixture *f,unsigned op,const unsigned *v,unsigned count)
{
    unsigned n=8+count*4;assert(f->n+n<=sizeof(f->b));uint8_t *b=f->b+f->n;
    mf32(b,op);mf32(b+4,n);for (unsigned k=0;k<count;k++) mf32(b+8+4*k,v[k]);f->n+=n;f->records++;
}
#define MF_E(f,op,...) do { const unsigned values[]={__VA_ARGS__};mf_e(f,op,values,sizeof(values)/sizeof(*values)); } while (0)
static inline void mf_dib(uint8_t *b)
{
    memset(b,0,56);mf32(b,40);mf32(b+4,2);mf32(b+8,2);mf16(b+12,1);mf16(b+14,24);
    /* bottom row blue, white; top row red, green. */
    b[40]=255;b[43]=b[44]=b[45]=255;b[50]=255;b[52]=255;
}
static inline struct mf_fixture mf_wmf(void)
{
    struct mf_fixture f={.n=18};
    mf16(f.b,1);mf16(f.b+2,9);mf16(f.b+4,0x300);mf16(f.b+10,1);
    MF_W(&f,0x0103,8);MF_W(&f,0x020c,24,32);mf_w(&f,0x001e,NULL,0);
    MF_W(&f,0x0416,11,13,3,4); /* intersect clip (4,3)-(13,11) */
    MF_W(&f,0x02fc,0,255,0,0);MF_W(&f,0x012d,0);MF_W(&f,0x012d,0x8008); /* red brush/null pen */
    MF_W(&f,0x041b,12,14,2,2);
    MF_W(&f,0x0127,0xffff); /* restore clip, brush, pen */
    MF_W(&f,0x0214,23,0);MF_W(&f,0x0213,23,31);
    MF_W(&f,0x0102,1);MF_W(&f,0x0521,1,'A',1,16); /* transparent text at 16,1 */
    unsigned at=f.n;uint8_t *r=f.b+at;mf32(r,40);mf16(r+4,0x0f43);
    mf32(r+6,0xcc0020);mf16(r+10,0);mf16(r+12,2);mf16(r+14,2);mf16(r+16,0);mf16(r+18,0);
    mf16(r+20,4);mf16(r+22,4);mf16(r+24,18);mf16(r+26,16);mf_dib(r+28);f.n+=84;
    /* Record is 84 bytes (42 words). */mf32(r,42);
    mf_w(&f,0,NULL,0);mf32(f.b+6,f.n/2);mf32(f.b+12,42);return f;
}
static inline struct mf_fixture mf_emf(void)
{
    struct mf_fixture f={.n=88,.records=1};mf32(f.b,1);mf32(f.b+4,88);mf32(f.b+16,31);mf32(f.b+20,23);
    mf32(f.b+32,846);mf32(f.b+36,635);mf32(f.b+40,0x464d4520);mf32(f.b+44,0x10000);mf16(f.b+56,2);
    mf32(f.b+72,960);mf32(f.b+76,960);mf32(f.b+80,254);mf32(f.b+84,254);
    MF_E(&f,17,8);MF_E(&f,9,32,24);MF_E(&f,11,32,24);mf_e(&f,33,NULL,0);
    MF_E(&f,30,4,3,13,11);MF_E(&f,39,1,0,255,0);MF_E(&f,37,1);MF_E(&f,37,0x80000008);
    MF_E(&f,43,2,2,14,12);MF_E(&f,34,0xffffffff);MF_E(&f,27,0,23);MF_E(&f,54,31,23);MF_E(&f,18,1);
    uint8_t *r=f.b+f.n;memset(r,0,80);mf32(r,84);mf32(r+4,80);mf32(r+24,1);mf32(r+28,0x3f800000);mf32(r+32,0x3f800000);
    mf32(r+36,16);mf32(r+40,1);mf32(r+44,1);mf32(r+48,76);mf16(r+76,'A');f.n+=80;f.records++;
    r=f.b+f.n;memset(r,0,136);mf32(r,81);mf32(r+4,136);mf32(r+24,16);mf32(r+28,18);
    mf32(r+40,2);mf32(r+44,2);mf32(r+48,80);mf32(r+52,40);mf32(r+56,120);mf32(r+60,16);
    mf32(r+68,0xcc0020);mf32(r+72,4);mf32(r+76,4);mf_dib(r+80);f.n+=136;f.records++;
    MF_E(&f,14,0,0,20);mf32(f.b+48,f.n);mf32(f.b+52,f.records);return f;
}
static inline unsigned mf_clip_wmf(uint8_t *out,const struct mf_fixture *f,int mode,int x,int y)
{
    mf32(out,(unsigned)mode);mf32(out+4,(unsigned)x);mf32(out+8,(unsigned)y);memcpy(out+12,f->b,f->n);return f->n+12;
}
static inline uint32_t mf_expected(unsigned x,unsigned y)
{
    /* fx-pointprint c36: a fresh DC's font is SYSTEM_FONT, Windows 98's 16-pixel bold "System" (it was a regular face before):
     * the bold 'A' of the bundled face, 9 pixels wide, one row word per scan line (bit 15 is the left column). */
    static const unsigned a[16]={0,0,0x1c00,0x1c00,0x1400,0x3600,0x3600,0x2200,0x7f00,0x6300,0x6300,0xc180,0,0,0,0};
    if (y==23 && x<31) return 0;
    if (x>=4 && x<13 && y>=3 && y<11) return 0xff0000;
    if (x>=16 && x<25 && y>=1 && y<17 && (a[y-1]&(0x8000u>>(x-16)))) return 0;
    if (x>=16 && x<20 && y>=18 && y<22) return y<20?(x<18?0xff0000:0x00ff00):(x<18?0x0000ff:0xffffff);
    return 0xffffff;
}
static inline void mf_check(const uint32_t *px,unsigned w,unsigned h)
{
    assert(w==32 && h==24);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) assert(px[y*w+x]==mf_expected(x,y));
}
#endif
