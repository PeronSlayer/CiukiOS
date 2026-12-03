/* SPDX-License-Identifier: MIT
 * DDX security-contract tests. Negative cases compare the complete live
 * shadow, and re-use persistent state with different submission BO lists.
 */
#include "verify.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if(!(c)){fprintf(stderr,"DDX verifier line %u: %s\n",__LINE__,#c);exit(1);}checks++; }while(0)
static unsigned checks;
struct stream { uint32_t w[1024], n; };
static void m(struct stream *s,uint32_t sub,uint32_t method,uint32_t data)
{ s->w[s->n++]=0x40000u | sub<<13 | method;s->w[s->n++]=data; }
static int submit(struct nv61_vfy *v,struct stream *s,unsigned nb)
{
    const struct nv61_vfy_buffer b[]={{NV61_VFY_VRAM,0x10000,4096},{NV61_VFY_VRAM,0x20000,4096}};
    s->w[s->n]=0x20000;s->w[s->n+1]=0;
    struct nv61_vfy_range range={s->w,s->n+2};
    struct nv61_vfy_fault f;
    int e=nv61_vfy_submit(v,b,nb,&range,1,NULL,&f);
    return e;
}
static void refuse(struct nv61_vfy *v,struct stream *s,unsigned nb)
{
    struct nv61_vfy_state *before=malloc(sizeof(*before));CHECK(before);
    *before=v->live;CHECK(submit(v,s,nb)<0);CHECK(!memcmp(before,&v->live,sizeof(*before)));free(before);
}
static void run(uint32_t chip)
{
    struct nv61_vfy *v=calloc(1,sizeof(*v));CHECK(v);nv61_vfy_init(v,chip);
    CHECK(!nv61_vfy_add_object(v,0,0x30));
    CHECK(!nv61_vfy_add_dma(v,1,NV61_VFY_VRAM,1,0,0xffffff));
    CHECK(!nv61_vfy_add_dma(v,2,NV61_VFY_GART,0,0x100,0x11f));
    const uint32_t cls[]={0x62,0x12,0x72,0x43,0x44,0x19,0x4a,0x9f,0x8a};
    for(unsigned i=0;i<9;i++)CHECK(!nv61_vfy_add_object(v,0x100+i,cls[i]));
    struct stream s={0};
    m(&s,2,0,0x100);m(&s,2,0x180,0);m(&s,2,0x184,1);m(&s,2,0x188,1);
    m(&s,2,0x300,0xb);m(&s,2,0x304,0x01000100);m(&s,2,0x308,0x10000);m(&s,2,0x30c,0x20000);
    for(unsigned i=1;i<=5;i++) {
        m(&s,1,0,0x100+i);m(&s,1,0x180,0);
        m(&s,1,0x300,i==1?0x7f800000:i==2?0xffff0000:i==3?0xcc:i==4?3:0);
        if(i==4){m(&s,1,0x304,1);m(&s,1,0x308,0);m(&s,1,0x30c,1);m(&s,1,0x310,0);m(&s,1,0x314,~0u);m(&s,1,0x318,~0u);m(&s,1,0x31c,~0u);}
        if(i==5)m(&s,1,0x304,0x100010);
    }
    m(&s,6,0,0x106);m(&s,6,0x180,2);m(&s,6,0x184,0);m(&s,6,0x188,0x104);
    m(&s,6,0x18c,0x103);m(&s,6,0x198,0x100);m(&s,6,0x2fc,3);m(&s,6,0x300,3);m(&s,6,0x304,2);
    m(&s,6,0x3fc,0x123456);m(&s,6,0x400,0x00020003);m(&s,6,0x404,0x00080004);
    m(&s,4,0,0x107);m(&s,4,0x180,2);m(&s,4,0x184,0);m(&s,4,0x188,0);
    m(&s,4,0x18c,0x104);m(&s,4,0x190,0x103);m(&s,4,0x19c,0x100);m(&s,4,0x2fc,3);
    m(&s,4,0x300,0);m(&s,4,0x304,0x100010);m(&s,4,0x308,0x40008);
    /* Current destination y16 exceeds a 16-line BO; refuse atomically. */
    refuse(v,&s,2);s.n-=2;m(&s,4,0x304,0);m(&s,4,0x308,0x40008);CHECK(!submit(v,&s,2));
    s.n=0;m(&s,6,0x404,0x00080004);refuse(v,&s,1); /* destination BO omitted */
    s.n=0;m(&s,4,0x308,0x40008);refuse(v,&s,1);
    s.n=0;m(&s,2,0x308,0x0fffc);m(&s,4,0x308,0x40008);refuse(v,&s,2); /* source crosses BO */
    s.n=0;m(&s,6,0x400,0xffff0000);m(&s,6,0x404,0x00010001);refuse(v,&s,2);
    s.n=0;m(&s,6,0x180,1);refuse(v,&s,2); /* notifier cannot name whole VRAM */
    s.n=0;m(&s,6,0x198,0x103);refuse(v,&s,2); /* ROP is not surface */
    s.n=0;m(&s,4,0x190,0x999);refuse(v,&s,2); /* foreign handle */
    s.n=0;m(&s,4,0x2fc,2);refuse(v,&s,2); /* unimplemented blend */
    s.n=0;m(&s,4,0x134,2);refuse(v,&s,2); /* third CRTC */
    for(unsigned i=1;i<9;i++) {
        s.n=0;m(&s,1,0,0x100+i);m(&s,1,0x200,0);refuse(v,&s,2);
    }
    s.n=0;m(&s,1,0,0x103);m(&s,1,0x300,0x100);refuse(v,&s,2);
    s.n=0;m(&s,1,0,0x101);m(&s,1,0x300,0x80000000);refuse(v,&s,2);
    const uint32_t pattern_m[]={0x300,0x304,0x308,0x30c},pattern_bad[]={0,3,3,2};
    for(unsigned i=0;i<4;i++) {
        s.n=0;m(&s,1,0,0x104);m(&s,1,pattern_m[i],pattern_bad[i]);refuse(v,&s,2);
    }
    s.n=0;m(&s,1,0,0x105);m(&s,1,0x300,0x8000);refuse(v,&s,2);
    s.n=0;m(&s,1,0,0x105);m(&s,1,0x304,0x80000000);refuse(v,&s,2);
    s.n=0;m(&s,6,0x300,4);refuse(v,&s,2);
    CHECK(!nv61_vfy_add_object(v,0xdead,0xdead));s.n=0;m(&s,1,0,0xdead);refuse(v,&s,2);
    /* IFC inline count and per-submission destination bounds. */
    s.n=0;m(&s,3,0,0x108);m(&s,3,0x180,2);m(&s,3,0x188,0);m(&s,3,0x18c,0);m(&s,3,0x190,0);
    m(&s,3,0x194,0);m(&s,3,0x198,0);m(&s,3,0x19c,0x100);m(&s,3,0x2fc,3);
    m(&s,3,0x300,4);m(&s,3,0x304,0);m(&s,3,0x308,0x10001);m(&s,3,0x30c,0x10001);
    m(&s,3,0x400,0xabcdef);CHECK(!submit(v,&s,2));
    s.n=0;m(&s,3,0x400,0);refuse(v,&s,2); /* too many words */
    s.n=0;m(&s,3,0x30c,0x10001);m(&s,3,0x400,0);refuse(v,&s,1);
    s.n=0;m(&s,6,0x2fc,1);m(&s,6,0x404,0x00080004);CHECK(!submit(v,&s,2));
    nv61_vfy_remove(v,0x103);
    s.n=0;m(&s,6,0x404,0x00080004);refuse(v,&s,2); /* stale ROP context */
    CHECK(!nv61_vfy_add_object(v,0x103,0x43));s.n=0;m(&s,1,0,0x103);refuse(v,&s,2); /* retired group */
    nv61_vfy_remove(v,0x100);s.n=0;m(&s,4,0x308,0x40008);refuse(v,&s,2);
    printf("DDX verifier NV%02x: context inventory, draws, upload, omitted/crossing BOs, ownership, deletion, rollback PASS\n",chip);
    free(v);
}

static void inventory(uint32_t chip)
{
    /* Every admitted class alias gets a fresh channel: no singleton's
     * previous state can make the ownership/unknown-method checks pass. */
    const uint32_t classes[] = {0x12,0x72,0x43,0x44,0x19,0x4a,0x5f,0x9f,0x61,0x8a,
        0x42,0x62,0x52,0x9e,0x39e,0x309e,0x39,0x77,0x63,0x89,0x389,0x3089,
        chip<0x40?0x397:0x4097,chip<0x40?0x497:0x4497};
    for (unsigned i=0;i<sizeof(classes)/sizeof(*classes);i++) {
        struct nv61_vfy *v=calloc(1,sizeof(*v));CHECK(v);nv61_vfy_init(v,chip);
        CHECK(!nv61_vfy_add_object(v,0,0x30));
        CHECK(!nv61_vfy_add_object(v,0x100,classes[i]));
        CHECK(!nv61_vfy_add_dma(v,1,NV61_VFY_VRAM,1,0,0xffffff));
        CHECK(!nv61_vfy_add_dma(v,2,NV61_VFY_GART,0,0x100,0x11f));
        CHECK(!nv61_vfy_add_dma(v,3,NV61_VFY_GART,0,0x200,0x203));
        struct stream s={0};
        m(&s,1,0,0x100);m(&s,1,0x100,0);m(&s,1,0x180,2);m(&s,1,0x104,0);
        CHECK(!submit(v,&s,2));
        s.n=0;m(&s,1,0x140,0);refuse(v,&s,2); /* PM trigger is kernel-only. */
        s.n=0;m(&s,1,0x50,0);refuse(v,&s,2); /* Fence spoofing. */
        s.n=0;m(&s,1,0x180,1);refuse(v,&s,2); /* Whole-aperture notifier. */
        s.n=0;m(&s,1,0x180,3);m(&s,1,0x104,0);refuse(v,&s,2);
        s.n=0;m(&s,1,0,0x999);refuse(v,&s,2); /* Another channel's object. */
        nv61_vfy_remove(v,2);
        CHECK(!nv61_vfy_add_dma(v,2,NV61_VFY_GART,0,0x300,0x31f));
        s.n=0;m(&s,1,0x104,0);refuse(v,&s,2); /* Reuse needs a new RAMHT lookup. */
        s.n=0;m(&s,1,0x180,2);m(&s,1,0x104,0);CHECK(!submit(v,&s,2));
        free(v);
    }
}

static void texture_matrices(void)
{
    const uint32_t classes[]={0x397,0x497,0x697,0x4097,0x4497};
    for (unsigned cls=0;cls<sizeof(classes)/sizeof(*classes);cls++) {
        struct nv61_vfy *v=calloc(1,sizeof(*v));CHECK(v);
        nv61_vfy_init(v,cls<3?0x34:0x40);
        CHECK(!nv61_vfy_add_object(v,0x100,classes[cls]));
        struct stream s={0};m(&s,7,0,0x100);CHECK(!submit(v,&s,0));
        for (unsigned unit=0;unit<8;unit++) {
            s.n=0;
            for (unsigned word=0;word<16;word++)
                m(&s,7,0x6c0+0x40*unit+4*word,word%5==0?0x3f800000:0);
            if (cls<3) CHECK(!submit(v,&s,0));
            else refuse(v,&s,0);
        }
        s.n=0;m(&s,7,0,0x999);m(&s,7,0x6c0,0);refuse(v,&s,0);
        /* Accepted coefficient writes followed by forbidden fence spoofing
         * must leave the entire live transaction unchanged. */
        s.n=0;m(&s,7,0x6c0,0x40400000);m(&s,7,0x50,0);refuse(v,&s,0);
        free(v);
    }
    puts("DDX TEX_MATRIX: all 8x16 coefficients on each Rankine class, Curie/foreign refusal, atomic rollback PASS");
}

static void scaled(uint32_t chip)
{
    struct nv61_vfy *v=calloc(1,sizeof(*v));CHECK(v);nv61_vfy_init(v,chip);
    CHECK(!nv61_vfy_add_object(v,0,0x30));
    CHECK(!nv61_vfy_add_dma(v,1,NV61_VFY_VRAM,1,0,0xffffff));
    CHECK(!nv61_vfy_add_object(v,0x100,0x62));
    CHECK(!nv61_vfy_add_object(v,0x101,chip<0x40?0x89:0x3089));
    CHECK(!nv61_vfy_add_object(v,0x102,0x72));
    struct stream s={0};
    m(&s,2,0,0x100);m(&s,2,0x184,1);m(&s,2,0x188,1);
    m(&s,2,0x300,0xa);m(&s,2,0x304,0x01000100);m(&s,2,0x30c,0x20000);
    m(&s,3,0,0x101);m(&s,3,0x184,1);m(&s,3,0x194,0x102);m(&s,3,0x198,0x100);
    m(&s,3,0x300,3);m(&s,3,0x304,3);m(&s,3,0x308,0);m(&s,3,0x30c,0x40008);
    m(&s,3,0x310,0);m(&s,3,0x314,0x40008);m(&s,3,0x318,1u<<20);m(&s,3,0x31c,1u<<20);
    m(&s,3,0x400,0x40008);m(&s,3,0x404,0x10040);m(&s,3,0x408,0x10000);m(&s,3,0x40c,0);
    CHECK(!submit(v,&s,2));
    s.n=0;m(&s,3,0x40c,0);refuse(v,&s,1); /* Unchanged destination omitted. */
    s.n=0;m(&s,3,0x408,0x10fc0);m(&s,3,0x40c,0);refuse(v,&s,2);
    s.n=0;m(&s,3,0x194,0x100);refuse(v,&s,2); /* Surface is not Beta4. */
    s.n=0;m(&s,3,0x198,0x102);refuse(v,&s,2); /* Beta4 is not surface. */
    s.n=0;m(&s,3,0x404,0x40);refuse(v,&s,2); /* Origin zero is undefined. */
    s.n=0;m(&s,3,0x404,0x2010040);refuse(v,&s,2); /* Unknown filter. */
    s.n=0;m(&s,3,0x304,2);refuse(v,&s,2);
    s.n=0;m(&s,3,0x310,0x80000000);m(&s,3,0x40c,0);refuse(v,&s,2);
    s.n=0;m(&s,3,0x30c,0x80000008);m(&s,3,0x40c,0);refuse(v,&s,2);
    s.n=0;m(&s,2,0x300,0x1000a);refuse(v,&s,2); /* Reserved surface-format bits. */
    s.n=0;m(&s,3,0x300,5);m(&s,3,0x400,0x40007);m(&s,3,0x40c,0);refuse(v,&s,2);
    s.n=0;m(&s,3,0x300,5);m(&s,3,0x40c,0);CHECK(!submit(v,&s,2)); /* Complete YUV pairs. */
    nv61_vfy_remove(v,0x100);
    CHECK(!nv61_vfy_add_object(v,0x100,0x62));
    s.n=0;m(&s,3,0x40c,0);refuse(v,&s,2);
    free(v);
}
int main(void)
{
    texture_matrices();
    const uint32_t chips[]={0x34,0x40,0x46,0x47,0x49,0x4a,0x4b};
    for(unsigned i=0;i<sizeof(chips)/sizeof(*chips);i++) {
        run(chips[i]);inventory(chips[i]);scaled(chips[i]);
    }
    printf("DDX verifier: %u checks PASS\n",checks);return 0;
}
