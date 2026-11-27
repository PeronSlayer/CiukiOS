/* SPDX-License-Identifier: MIT
 * Independent pixel goldens for the DDX engines, including paths which
 * a single default EXA frame need not select. Uses the same PFIFO model
 * as the whole-module test, with explicit RAMHT and context DMA objects.
 */
#include "nv40_gpu_model.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"DDX model line %u: %s\n",__LINE__,#c);exit(1); } checks++; } while (0)
static unsigned checks;

static void object(struct nv40gm *g,uint32_t h,uint32_t inst,uint32_t cls,unsigned engine)
{
    uint32_t hash=(h&511)^(h>>9);
    while (nv40gm_ri32(g,hash*8+4)) hash=(hash+1)&511;
    nv40gm_wi32(g,hash*8,h);
    nv40gm_wi32(g,hash*8+4,(engine<<20)|(inst>>4));
    nv40gm_wi32(g,inst,cls);
}
static void method(struct nv40gm *g,unsigned group,uint32_t m,uint32_t d)
{
    static const uint32_t cls[]={0x62,0x12,0x72,0x43,0x44,0x19,0x4a,0x9f,0x8a,0x3089,0x309e};
    nv40gm_ddx_method(g,0,cls[group],m,d);
    CHECK(!g->errors);
}
static uint32_t pixel(struct nv40gm *g,unsigned x,unsigned y)
{
    uint32_t p;memcpy(&p,g->vram+0x20000+y*64+x*4,4);return p;
}
int main(void)
{
    struct nv40gm *g=calloc(1,sizeof(*g));CHECK(g);
    CHECK(!nv40gm_init(g,0x040000a1,1u<<20));
    object(g,0x20,0x2000,0x30,1); /* NULL */
    object(g,1,0x2100,0x203d,0); /* linear VRAM DMA */
    nv40gm_wi32(g,0x2104,(1u<<20)-1);nv40gm_wi32(g,0x2108,0);
    object(g,2,0x2200,0x203d,0); /* bounded notifier */
    nv40gm_wi32(g,0x2204,31);nv40gm_wi32(g,0x2208,0xf0000);
    static const uint32_t cls[]={0x62,0x12,0x72,0x43,0x44,0x19,0x4a,0x9f,0x8a,0x3089,0x309e};
    for(unsigned i=0;i<11;i++) {
        uint32_t inst=0x3000+0x100*i;
        object(g,0x100+i,inst,cls[i],1);g->ddx[0][i].inst=inst;
        method(g,i,0x100,0);method(g,i,0x180,2);
        memset(g->vram+0xf0000,0xff,16);method(g,i,0x104,0);
        uint32_t status;memcpy(&status,g->vram+0xf000c,4);CHECK(!status);
    }
    method(g,0,0x184,1);method(g,0,0x188,1);method(g,0,0x300,0xb);
    method(g,0,0x304,0x00400040);method(g,0,0x308,0x10000);method(g,0,0x30c,0x20000);
    method(g,1,0x300,0x7fffffff);CHECK(g->ddx[0][1].r[0x300/4]==0x7f800000);
    method(g,2,0x300,0x12345678);CHECK(g->ddx[0][2].r[0x300/4]==0x12345678);
    method(g,3,0x300,0x66); /* XOR */
    method(g,4,0x300,3);method(g,4,0x304,1);method(g,4,0x308,0);method(g,4,0x30c,1);
    method(g,4,0x310,0);method(g,4,0x314,0x00ff00ff);method(g,4,0x318,~0u);method(g,4,0x31c,~0u);
    method(g,6,0x184,0x20);method(g,6,0x188,0x104);method(g,6,0x18c,0x103);method(g,6,0x198,0x100);
    method(g,6,0x2fc,3);method(g,6,0x300,3);method(g,6,0x304,2);method(g,6,0x3fc,0x11223344);
    method(g,6,0x400,0x00010001);method(g,6,0x404,0x00030002);
    CHECK(pixel(g,1,1)==0x11223344);CHECK(pixel(g,3,2)==0x11223344);
    CHECK(!pixel(g,0,1) && !pixel(g,4,1) && !pixel(g,1,3));
    method(g,6,0x2fc,1);method(g,6,0x3fc,0x0000ffff);method(g,6,0x404,0x00030002);
    CHECK(pixel(g,1,1)==0x1122ccbb); /* Independent XOR golden. */
    method(g,3,0x300,0xca);method(g,6,0x3fc,0xabcdef01);method(g,6,0x404,0x00030002);
    CHECK(pixel(g,1,1)==0x11cdcc01); /* (src & pattern) | (dst & ~pattern). */
    for(unsigned y=0;y<4;y++)for(unsigned x=0;x<8;x++) {
        uint32_t p=0x10203040+x+16*y;memcpy(g->vram+0x10000+y*64+x*4,&p,4);
    }
    method(g,5,0x300,0x00010002);method(g,5,0x304,0x00010002);
    method(g,7,0x184,0x20);method(g,7,0x188,0x105);method(g,7,0x18c,0x104);method(g,7,0x190,0x103);
    method(g,7,0x19c,0x100);method(g,7,0x2fc,3);method(g,7,0x300,0);method(g,7,0x304,0);method(g,7,0x308,0x00040008);
    CHECK(pixel(g,2,1)==0x10203052);CHECK(pixel(g,3,1)==0x10203053);
    CHECK(!pixel(g,4,1) && !pixel(g,2,0));
    method(g,7,0x120,0);method(g,7,0x124,1);method(g,7,0x128,2);
    method(g,7,0x12c,0);method(g,7,0x134,1);method(g,7,0x130,0);
    CHECK(g->ddx[0][7].flip_read==1 && g->ddx[0][7].flip_write==2);
    CHECK(g->ddx[0][7].flip_head==1 && !g->ddx[0][7].flip_pending && g->now_ns>=16666667);
    method(g,8,0x188,0x20);method(g,8,0x19c,0x100);method(g,8,0x2fc,3);method(g,8,0x300,4);
    method(g,8,0x304,0x00030002);method(g,8,0x308,0x00010002);method(g,8,0x30c,0x00010002);
    method(g,8,0x400,0xaabbccdd);method(g,8,0x404,0x12345678);
    CHECK(pixel(g,2,3)==0xaabbccdd && pixel(g,3,3)==0x12345678);
    method(g,5,0x300,0x00030003);method(g,5,0x304,0x00010001);method(g,8,0x188,0x105);
    method(g,8,0x30c,0x00010002);method(g,8,0x400,0);method(g,8,0x404,0xdeadbeef);
    CHECK(pixel(g,2,3)==0xaabbccdd && pixel(g,3,3)==0xdeadbeef);
    /* A scaled copy with clipping and actual source pixels. */
    method(g,9,0x184,1);method(g,9,0x194,0x102);method(g,9,0x198,0x100);
    method(g,9,0x2fc,1);method(g,9,0x300,3);method(g,9,0x304,3);
    method(g,9,0x308,0x00040000);method(g,9,0x30c,0x00020004);
    method(g,9,0x310,0x00040000);method(g,9,0x314,0x00020004);
    method(g,9,0x318,1u<<19);method(g,9,0x31c,1u<<19);
    method(g,9,0x400,0x00010002);method(g,9,0x404,0x00010040);method(g,9,0x408,0x10000);method(g,9,0x40c,0);
    CHECK(pixel(g,0,4)==0x10203040 && pixel(g,1,4)==0x10203040 && pixel(g,2,5)==0x10203041);
    method(g,10,0x184,1);method(g,10,0x300,0x0202000b);method(g,10,0x304,0x30000);
    method(g,9,0x198,0x10a);method(g,9,0x308,0);method(g,9,0x310,0);method(g,9,0x40c,0);
    uint32_t p;memcpy(&p,g->vram+0x30000+gr3d_swz(2,1,4,4)*4,4);CHECK(p==0x10203041);
    /* M2MF buffer and generic NOTIFY effects on the same context DMAs. */
    nv40gm_m2mf(g,0,0x180,2);nv40gm_m2mf(g,0,0x184,1);nv40gm_m2mf(g,0,0x188,1);
    nv40gm_m2mf(g,0,0x30c,0x10000);nv40gm_m2mf(g,0,0x310,0x40000);
    nv40gm_m2mf(g,0,0x314,64);nv40gm_m2mf(g,0,0x318,64);
    nv40gm_m2mf(g,0,0x31c,8);nv40gm_m2mf(g,0,0x320,1);nv40gm_m2mf(g,0,0x324,0x101);nv40gm_m2mf(g,0,0x328,1);
    CHECK(!memcmp(g->vram+0x40000,g->vram+0x10000,8));CHECK(g->m2mf_copies==1);
    memset(g->vram+0x40000,0xee,16);
    nv40gm_m2mf(g,0,0x31c,3);nv40gm_m2mf(g,0,0x324,0x402);nv40gm_m2mf(g,0,0x328,0);
    CHECK(g->vram[0x40000]==0x40 && g->vram[0x40004]==0x20 && g->vram[0x40008]==0x41);
    CHECK(g->vram[0x40001]==0xee); /* Increment gaps remain untouched. */
    nv40gm_m2mf(g,0,0x30c,0x10040);nv40gm_m2mf(g,0,0x310,0x40040);
    nv40gm_m2mf(g,0,0x314,(uint32_t)-64);nv40gm_m2mf(g,0,0x318,(uint32_t)-64);
    nv40gm_m2mf(g,0,0x31c,4);nv40gm_m2mf(g,0,0x320,2);nv40gm_m2mf(g,0,0x324,0x101);nv40gm_m2mf(g,0,0x328,0);
    CHECK(!memcmp(g->vram+0x40000,g->vram+0x10000,4));
    CHECK(!memcmp(g->vram+0x40040,g->vram+0x10040,4));
    nv40gm_m2mf(g,0,0x31c,0);nv40gm_m2mf(g,0,0x328,0);CHECK(!g->errors);
    memset(g->vram+0xf0000,0xff,16);nv40gm_m2mf(g,0,0x104,0);
    CHECK(!g->errors && !g->vram[0xf000c]);
    nv40gm_ddx_method(g,0,0x44,0x200,0);CHECK(g->errors); /* Undefined must fail. */
    g->errors=0;g->error[0]=0;
    nv40gm_ddx_method(g,1,0x44,0x180,2);CHECK(g->errors); /* Foreign RAMHT. */
    nv40gm_free(g);free(g);
    printf("DDX engine model: %u checks, contexts/ROP/planemask/clip/solid/blit/IFC/SIFM/swizzle/M2MF/notify/vblank goldens PASS\n",checks);
    return 0;
}
