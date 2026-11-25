/* f7-28 preparatory helpers, not a rasterizing 3D fake engine.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../../src/kernel/drivers/video/tdfx/tdfx3d.h"

static uint32_t random_word(uint32_t *seed)
{
    *seed^=*seed<<13; *seed^=*seed>>17; *seed^=*seed<<5;
    return *seed;
}

static void metadata(void)
{
    struct tdfx3d_limits a={0},b={0},saved;
    assert(!tdfx3d_chip_limits(0x121a,5,&a));
    assert(!tdfx3d_chip_limits(0x121a,9,&b));
    assert(a.texture_units==2 && b.texture_units==2);
    assert(a.texture_size==256 && a.texture_levels==9 && a.color_bytes==2 && a.depth_bytes==2);
    assert(b.texture_size==2048 && b.texture_levels==12 && b.color_bytes==4 && b.depth_bytes==4);
    assert(a.address_bytes==0x1000000u && b.address_bytes==0x4000000u);
    saved=a;
    /* fx-tdfxold: Banshee 0003 is H3 with one TMU (Mesa tdfx_context.c
     * MaxTextureUnits, Glide gpci.c num_tmu=1); 0004 is Voodoo3 class. */
    struct tdfx3d_limits banshee={0},velocity={0};
    assert(!tdfx3d_chip_limits(0x121a,3,&banshee));
    assert(banshee.texture_units==1 && banshee.texture_size==256 && banshee.texture_levels==9 &&
        banshee.color_bytes==2 && banshee.depth_bytes==2 && banshee.address_bytes==0x1000000u);
    assert(!tdfx3d_chip_limits(0x121a,4,&velocity) && !memcmp(&velocity,&a,sizeof(a)));
    assert(tdfx3d_chip_limits(0xffff,5,&a) && !memcmp(&a,&saved,sizeof(a)));
    assert(tdfx3d_chip_limits(0x121a,5,0));
    /* fx-tdfxall: 0007 (DDX PCI_CHIP_VOODOO4, Glide IS_NAPALM) is VSA-100;
     * the 3D-only Voodoo Graphics/Voodoo2, 000b and other vendors stay
     * outside the owner. */
    struct tdfx3d_limits c={0};
    assert(!tdfx3d_chip_limits(0x121a,7,&c) && !memcmp(&c,&b,sizeof(c)));
    enum tdfx3d_chip chip=TDFX3D_VSA100;
    assert(!tdfx3d_chip_of(0x121a,5,&chip) && chip==TDFX3D_VOODOO3);
    assert(!tdfx3d_chip_of(0x121a,7,&chip) && chip==TDFX3D_VSA100);
    chip=TDFX3D_VOODOO3;
    assert(!tdfx3d_chip_of(0x121a,9,&chip) && chip==TDFX3D_VSA100);
    assert(!tdfx3d_chip_of(0x121a,3,&chip) && chip==TDFX3D_BANSHEE);
    assert(!tdfx3d_chip_of(0x121a,4,&chip) && chip==TDFX3D_VOODOO3);
    assert(tdfx3d_tmus(TDFX3D_BANSHEE)==1 && tdfx3d_tmus(TDFX3D_VOODOO3)==2 && tdfx3d_tmus(TDFX3D_VSA100)==2);
    assert(tdfx3d_h3(TDFX3D_BANSHEE) && tdfx3d_h3(TDFX3D_VOODOO3) && !tdfx3d_h3(TDFX3D_VSA100));
    static const uint16_t outside[]={1,2,6,8,0xb,0xc};
    for (unsigned i=0;i<sizeof(outside)/sizeof(*outside);i++) {
        chip=TDFX3D_VOODOO3;
        assert(tdfx3d_chip_of(0x121a,outside[i],&chip)==-EOPNOTSUPP && chip==TDFX3D_VOODOO3);
        assert(tdfx3d_chip_limits(0x121a,outside[i],&c)==-EOPNOTSUPP);
    }
    assert(tdfx3d_chip_of(0x1002,9,&chip)==-EOPNOTSUPP && tdfx3d_chip_of(0x121a,9,0)==-EINVAL);
    struct fb_device fb={.bpp=16,.red_pos=11,.green_pos=5,
        .red_size=5,.green_size=6,.blue_size=5};
    assert(tdfx3d_framebuffer_format(TDFX3D_VOODOO3,&fb));
    assert(tdfx3d_framebuffer_format(TDFX3D_BANSHEE,&fb));
    assert(!tdfx3d_framebuffer_format(TDFX3D_VSA100,&fb));
    fb.green_size=5; assert(!tdfx3d_framebuffer_format(TDFX3D_VOODOO3,&fb));
    assert(!tdfx3d_framebuffer_format(TDFX3D_BANSHEE,&fb));
    fb=(struct fb_device){.bpp=32,.red_pos=16,.green_pos=8,
        .red_size=8,.green_size=8,.blue_size=8};
    assert(tdfx3d_framebuffer_format(TDFX3D_VSA100,&fb));
    assert(!tdfx3d_framebuffer_format(TDFX3D_VOODOO3,&fb));
    assert(!tdfx3d_framebuffer_format(TDFX3D_BANSHEE,&fb));
    fb.bpp=24; assert(!tdfx3d_framebuffer_format(TDFX3D_VSA100,&fb));
    fb.bpp=32; fb.blue_pos=1; assert(!tdfx3d_framebuffer_format(TDFX3D_VSA100,&fb));
    assert(!tdfx3d_framebuffer_format(TDFX3D_VSA100,0));
    assert(!tdfx3d_framebuffer_format(3,&fb));
}

static void ieee(void)
{
    uint32_t seed=9;
    for (unsigned i=0;i<200000;i++) {
        int32_t value=(int32_t)random_word(&seed);
        if (i<4) value=(int32_t[]){0,INT32_MIN,INT32_MAX,-1}[i];
        unsigned fraction=random_word(&seed)%31;
        uint32_t actual=0,expected;
        /* Independent host FP oracle; the production object contains no FP. */
        float f=(float)ldexp((double)value,-(int)fraction);
        memcpy(&expected,&f,4);
        assert(!tdfx3d_fixed_ieee(value,fraction,&actual) && actual==expected);
    }
    uint32_t value=0x12345678;
    assert(tdfx3d_fixed_ieee(1,31,&value) && value==0x12345678);
    assert(tdfx3d_fixed_ieee(1,16,0));
    /* Explicit halfway cases: even down, odd up, exponent carry, negative. */
    const int32_t input[]={16777217,16777219,INT32_MAX,-16777217};
    const uint32_t expected[]={0x4b800000,0x4b800002,0x4f000000,0xcb800000};
    for (unsigned i=0;i<4;i++) {
        assert(!tdfx3d_fixed_ieee(input[i],0,&value)); assert(value==expected[i]);
    }
}

static void colors(void)
{
    for (uint32_t i=0;i<65536;i++) {
        uint32_t c=tdfx3d_xrgb8888((uint16_t)i);
        assert((c>>24)==255 && tdfx3d_rgb565(c)==i);
        unsigned r=(c>>16)&255,g=(c>>8)&255,b=c&255;
        assert(r==(i/2048)*8+(i/2048)/4);
        assert(g==((i/32)%64)*4+((i/32)%64)/16);
        assert(b==(i%32)*8+(i%32)/4);
    }
    uint32_t seed=5;
    for (unsigned i=0;i<200000;i++) {
        uint32_t c=random_word(&seed);
        unsigned r=(c>>16)&255,g=(c>>8)&255,b=c&255;
        uint16_t packed=(uint16_t)((r/8)*2048+(g/4)*32+b/8);
        assert(tdfx3d_rgb565(c)==packed);
    }
    assert(tdfx3d_rgb565(0x00ff0000)==0xf800);
    assert(tdfx3d_rgb565(0x0000ff00)==0x07e0);
    assert(tdfx3d_rgb565(0x000000ff)==0x001f);
}

static bool overlap(struct render3d_extent a,struct render3d_extent b)
{ return (uint64_t)a.first+a.bytes>b.first && (uint64_t)b.first+b.bytes>a.first; }

static void check_plan(enum tdfx3d_chip chip,struct render3d_extent heap,
    const struct render3d_extent *excluded,unsigned count,unsigned w,unsigned h,
    const struct tdfx3d_plan *p)
{
    const struct tdfx3d_region *r[]={&p->color[0],&p->color[1],&p->depth,&p->linear,&p->tmu[0],&p->tmu[1]};
    unsigned regions=4+tdfx3d_tmus(chip);
    assert(p->heap.first>=heap.first && p->heap.bytes);
    assert((uint64_t)p->heap.first+p->heap.bytes<=(uint64_t)heap.first+heap.bytes);
    uint32_t limit=tdfx3d_h3(chip) ? 0x1000000 : 0x4000000;
    assert((uint64_t)p->heap.first+p->heap.bytes<=limit);
    assert(!(p->color_pitch%16) && !(p->depth_pitch%16) && !(p->linear_pitch%16));
    unsigned native=tdfx3d_h3(chip) ? 2u : 4u;
    assert(p->color_pitch>=w*native && p->depth_pitch>=w*native && p->linear_pitch>=w*4u);
    assert(p->color[0].payload.bytes==p->color_pitch*h);
    assert(p->color[1].payload.bytes==p->color_pitch*h);
    assert(p->depth.payload.bytes==p->depth_pitch*h);
    assert(p->linear.payload.bytes==p->linear_pitch*h);
    for (unsigned i=0;i<regions;i++) {
        assert(r[i]->reserved.first%4096==0 && r[i]->reserved.bytes%4096==0);
        assert(r[i]->payload.first==r[i]->reserved.first+4096);
        assert(r[i]->reserved.bytes>=r[i]->payload.bytes+8192);
        assert(r[i]->reserved.bytes<r[i]->payload.bytes+8192+4096);
        assert(r[i]->reserved.first>=p->heap.first);
        assert((uint64_t)r[i]->reserved.first+r[i]->reserved.bytes<=(uint64_t)p->heap.first+p->heap.bytes);
        for (unsigned j=0;j<count;j++) assert(!overlap(r[i]->reserved,excluded[j]));
        for (unsigned j=0;j<i;j++) assert(!overlap(r[i]->reserved,r[j]->reserved));
    }
    assert(p->tmu[0].payload.bytes>=128*1024);
    if (regions==5) { /* fx-tdfxold: Banshee, one pool, no TMU1 region */
        assert(!p->tmu[1].reserved.bytes && !p->tmu[1].payload.bytes && !p->tmu[1].reserved.first);
        return;
    }
    assert(p->tmu[1].payload.bytes>=128*1024);
    assert(p->tmu[0].payload.bytes<=p->tmu[1].payload.bytes);
    assert(p->tmu[1].payload.bytes-p->tmu[0].payload.bytes<=4096);
}

static void plans(void)
{
    for (unsigned chip=0;chip<3;chip++) {
        struct render3d_extent heap={0x200000,0xe00000};
        struct tdfx3d_plan plan;
        assert(!tdfx3d_plan_vram(chip,heap,0,0,640,480,&plan));
        check_plan(chip,heap,0,0,640,480,&plan);
        /* Endpoints/exact minimum, not just large configurations. */
        assert(!tdfx3d_plan_vram(chip,heap,0,0,1,1,&plan));
        unsigned units=tdfx3d_tmus(chip);
        uint32_t minimum=4*4096+(8+2*units)*4096+units*128*1024;
        struct render3d_extent exact={4096,minimum};
        assert(!tdfx3d_plan_vram(chip,exact,0,0,1,1,&plan));
        check_plan(chip,exact,0,0,1,1,&plan);
        exact.bytes-=4096;
        struct tdfx3d_plan saved=plan;
        assert(tdfx3d_plan_vram(chip,exact,0,0,1,1,&plan));
        assert(!memcmp(&plan,&saved,sizeof(plan)));
        struct render3d_extent holes[]={{0x300001,0x1001},{0x100000,0x300000},{0x401000,0xfff},{0x800000,0x1000}};
        assert(!tdfx3d_plan_vram(chip,heap,holes,4,64,64,&plan));
        check_plan(chip,heap,holes,4,64,64,&plan);
    }
    uint32_t seed=13;
    for (unsigned i=0;i<20000;i++) {
        unsigned chip=random_word(&seed)%3;
        struct render3d_extent heap={4096u*(1+random_word(&seed)%8192),4096u*(1+random_word(&seed)%8192)};
        struct render3d_extent holes[8];
        unsigned count=random_word(&seed)%9,w=1+random_word(&seed)%1024,h=1+random_word(&seed)%1024;
        for (unsigned j=0;j<count;j++) holes[j]=(struct render3d_extent){
            random_word(&seed)%0x4000000,1+random_word(&seed)%0x400000};
        struct tdfx3d_plan p;
        memset(&p,0x5a,sizeof(p));
        struct tdfx3d_plan saved=p;
        int e=tdfx3d_plan_vram(chip,heap,holes,count,w,h,&p);
        if (!e) check_plan(chip,heap,holes,count,w,h,&p);
        else assert(!memcmp(&p,&saved,sizeof(p)));
    }
    struct tdfx3d_plan p;
    struct render3d_extent heap={4096,0x100000},bad={UINT32_MAX-1,8};
    assert(tdfx3d_plan_vram(3,heap,0,0,64,64,&p));
    assert(tdfx3d_plan_vram(0,heap,&bad,1,64,64,&p));
    assert(tdfx3d_plan_vram(0,heap,0,1,64,64,&p));
    assert(tdfx3d_plan_vram(0,heap,0,65,64,64,&p));
    assert(tdfx3d_plan_vram(0,heap,0,0,1025,64,&p));
    assert(tdfx3d_plan_vram(0,heap,0,0,0,64,&p));
    assert(tdfx3d_plan_vram(0,(struct render3d_extent){UINT32_MAX-4095,8192},0,0,64,64,&p));
    assert(tdfx3d_plan_vram(0,(struct render3d_extent){0x1000000,4096},0,0,1,1,&p));
    assert(tdfx3d_plan_vram(0,heap,0,0,1,1,0));
}

struct model {
    uint32_t status[8],used,reads,writes,delays,drains;
    uint64_t clock;
    bool frozen,reverse,fail_delay;
};
static uint32_t read_reg(void *ctx,uint32_t reg)
{
    struct model *m=ctx;
    assert(reg==0);
    uint32_t i=m->reads++;
    if (i>=m->used) i=m->used-1;
    return m->status[i];
}
static void write_reg(void *ctx,uint32_t reg,uint32_t value)
{
    struct model *m=ctx;
    assert(reg==0x200120 && !value && m->drains==1);
    m->writes++;
}
static uint64_t now(void *ctx)
{ struct model *m=ctx; return m->reverse ? m->clock-- : m->clock; }
static int delay(void *ctx,uint32_t us)
{
    struct model *m=ctx;
    assert(us==5); m->delays++;
    if (!m->frozen) m->clock+=us;
    return m->fail_delay ? -1 : 0;
}
static void drain(void *ctx) { ((struct model *)ctx)->drains++; }
static void waits(void)
{
    struct model m={.status={31},.used=1};
    struct tdfx_io io={&m,read_reg,write_reg,now,delay,drain};
    struct tdfx3d_wait_result result;
    assert(!tdfx3d_fence(&io,&result));
    assert(result.touched && result.reads==4 && m.writes==1 && m.drains==2 && result.elapsed_us==10);
    m=(struct model){.status={31,31,31|512,31,31,31},.used=6};
    assert(!tdfx3d_fence(&io,&result) && result.reads==6 && result.elapsed_us==20);
    m=(struct model){.status={0},.used=1};
    assert(tdfx3d_fence(&io,&result) && !result.touched && !m.writes && m.drains==1);
    assert(m.reads<=4001 && result.elapsed_us==20000);
    m=(struct model){.status={31|512},.used=1,.frozen=true};
    assert(tdfx3d_fence(&io,&result) && result.touched && m.writes==1 && m.drains==1);
    assert(result.reads==4002 && result.elapsed_us==0);
    m=(struct model){.status={UINT32_MAX},.used=1};
    assert(tdfx3d_fence(&io,&result) && !m.writes && result.reads==1);
    m=(struct model){.status={31,UINT32_MAX},.used=2};
    assert(tdfx3d_fence(&io,&result) && result.touched && m.writes==1 && result.reads==2);
    m=(struct model){.status={0},.used=1,.fail_delay=true};
    assert(tdfx3d_fence(&io,&result) && !m.writes && m.delays==1);
    m=(struct model){.status={31},.used=1,.reverse=true,.clock=100};
    assert(tdfx3d_fence(&io,&result) && !m.writes && result.reads==1);
    assert(tdfx3d_wait(&io,32,false,&result));
    assert(tdfx3d_wait(0,0,false,&result));
    assert(tdfx3d_wait(&io,0,false,0));
    io.write=0; assert(tdfx3d_fence(&io,&result));
    io.write=write_reg; io.drain=0; assert(tdfx3d_fence(&io,&result));
    uint32_t seed=4;
    for (unsigned i=0;i<2000;i++) {
        m=(struct model){.used=8,.frozen=true};
        for (unsigned j=0;j<8;j++) m.status[j]=random_word(&seed);
        io.drain=drain;
        (void)tdfx3d_fence(&io,&result);
        assert(m.reads<=8002 && m.writes<=1 && m.drains>=1 && m.drains<=2);
    }
}
int main(void)
{
    metadata(); ieee(); colors(); plans(); waits();
    puts("PASS f7-28 preparation: PCI limits; 200000 IEEE cases; all RGB565 values; 20000 guarded layouts; bounded status/fence model and 2000 status fuzz cases");
    puts("NOT TESTED: triangle rasterization, state validation, texture upload, Q1-Q4, H1 replay, real hardware");
    return 0;
}
