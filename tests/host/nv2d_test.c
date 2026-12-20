/* Fake PIO register boundary, independent pixel interpreter and swdib goldens.
 * This proves command construction, never silicon behavior.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/swdib.h>
#include "../../src/kernel/drivers/video/nv2d/nv2d.h"
#include "../../src/kernel/drivers/video/linuxdrm/stolen_rule.h"   /* fx-gpunv review r1: the shared rule */

#include "nv2d_fixture.h"
static void lent_stop(void);
static unsigned comparisons;
static struct fb_device setup(uint16_t id, unsigned bpp, bool rgb555)
{
    memset(&m,0,sizeof(m)); memset(&engine,0,sizeof(engine));
    m.valid=true; m.width=37; m.height=29; m.bytes=bpp/8;
    m.regs[0x600860/4]=0x1000;
    m.regs[0x100200/4]=0x12345678; m.regs[0x100204/4]=0x76543210;
    m.pitch=(37*m.bytes+63)&~63u; m.tail_offset=8*1024*1024-nv2d_tail_bytes(nv2d_architecture(id));
    m.scratch_offset=nv2d_architecture(id)>=0x40 ? 8*1024*1024-576*1024 : m.tail_offset;
    struct fb_device f={.present=true,.mapped=m.pixels,.width=m.width,.height=m.height,
        .bpp=bpp,.pitch=m.pitch,.size=29*m.pitch,.generation=7,.red_size=bpp==16 ? 5 : 8,
        .red_pos=bpp==16 ? rgb555 ? 10 : 11 : 16,.green_size=bpp==16 ? rgb555 ? 5 : 6 : 8,
        .green_pos=bpp==16 ? 5 : 8,.blue_size=bpp==16 ? 5 : 8};
    int initialized=nv2d_engine_init(&engine,&model_io,&f,id,8*1024*1024,m.tail);
    if (initialized) fprintf(stderr,"init %04x: %d %s get=%x put=%x\n",id,initialized,engine.reason,reg(NV2D_GET),reg(NV2D_PUT));
    assert(!initialized);
    assert(engine.active && engine.cpu_safe && !engine.quarantined);
    assert(engine.ops.capabilities(&engine)==3);
    if (!engine.dma) {
    assert(reg(0x3204)==0 && reg(0x3220)==0 && reg(0x322c)==0); /* PIO, no DMA */
    assert(!reg(0x712090)); /* no command-fetch DMA object */
    assert(reg(0x712010)==(nv2d_architecture(id)==4 ? 0x01008042 : 0x01008062));
    } else {
        assert(reg(0x3204)==(engine.architecture==0x40 ? 0x10000 : 0x100));
        assert(reg(0x3220)==1 && reg(0x3224)==0xf0078);
        assert(reg(0x322c)==(engine.architecture==0x40 ? 0x1213 : 0x1209));
        unsigned object=engine.architecture==0x40 ? 0x712130 : 0x712090;
        assert(reg(object)==0x3002 && reg(object+4)==0x7fff);
        assert(reg(object+8)==(engine.ring_offset|2));
        assert(reg(engine.architecture==0x40 ? 0x7120c0 : 0x712060)==
            (engine.architecture==0x40 ? 0x0208009f : 0x0100809f));
        assert(reg(0x400084)==(engine.architecture==0x40 ? 0x401287c0 : 0x40108700));
        /* fx-nv30 round 5: G70/G71/G72/G73 take the tile config at 0x400df0
         * (nv_hw.c:1342-1347) */
        unsigned g=id&0xfff0;
        bool g7x=g==0x0090 || g==0x01d0 || g==0x0290 || g==0x0390;
        assert(reg(engine.architecture==0x30 || g==0x0040 ? 0x4009a4 : g7x ? 0x400df0 : 0x4009f0)==0x12345678);
        assert(reg(engine.architecture==0x30 || g==0x0040 ? 0x4009a8 : g7x ? 0x400df4 : 0x4009f4)==0x76543210);
        if (engine.architecture==0x40) {
            unsigned group=id&0xfff0;
            assert(reg(group==0x0040 ? 0x100244 : 0x100604)==(8u<<20)-1);
            if (group==0x0040 || group==0x0210) {
                /* NV48's subsequent tile mirror includes 09b8. Check the
                 * initialization write in order, rather than its final value. */
                bool initialized=false;
                for (unsigned i=0;i<m.traced;i++)
                    if (m.trace[i].reg==0x4009b8 && m.trace[i].value==0x0078e366) initialized=true;
                assert(initialized);
            }
            if (group==0x00c0) assert(reg(0x400828)==0x007596ff);
            if (group==0x0140) assert(reg(0x400828)==0x0072cb77);
            if (group==0x0160 || group==0x0220 || group==0x01d0) assert(reg(0x680608)&0x00100000);
            /* fx-nv30 round 5 (nv_hw.c:1214-1255, 1306-1316): G70/G71/G73 */
            if (group==0x0090 || group==0x0290 || group==0x0390)
                assert((reg(0x680608)&0x00100000) && reg(0x400828)==0x07830610 && reg(0x40082c)==0x0000016a);
            if (g7x) assert(reg(0x10060c+14*0x10)==0 && reg(0x100604+14*0x10)==(8u<<20)-1);   /* 15 tile regions */
            if (g7x) assert(reg(0x400d00)==reg(0x100600) && reg(0x400d00+59*4)==reg(0x100600+59*4));
        }
    }
    assert(reg(0x712004)==8*1024*1024-1);
    for (unsigned i=0;i<8;i++) assert(reg(NV2D_FIFO+i*0x2000)==0x80000010+i);
    return f;
}
static void reset_pixels(const struct fb_device *f)
{
    memset(m.pixels,0xa6,sizeof(m.pixels)); memset(m.tail+(m.scratch_offset-m.tail_offset),0xb7,NV2D_SCRATCH_BYTES);
    for (unsigned y=0;y<f->height;y++) for (unsigned x=0;x<f->width;x++)
        put_pixel(m.pixels+y*f->pitch+x*m.bytes,swdib_pack(f,0x17538d+x*17083+y*571));
    memcpy(m.golden,m.pixels,sizeof(m.pixels));
}
static void compare(void) { assert(!memcmp(m.pixels,m.golden,sizeof(m.pixels))); comparisons++; }
static void sequence(uint16_t id, unsigned bpp, bool rgb555)
{
    struct fb_device f=setup(id,bpp,rgb555), ref=f; ref.mapped=m.golden;
    reset_pixels(&f);
    unsigned first=m.traced;
    struct fb_rect r={3,2,23,19};
    uint32_t colour=swdib_pack(&f,0x367a92);
    assert(!engine.ops.fill_rect(&engine,&r,colour)); swdib_fill(&ref,&r,colour); compare();
    const uint32_t methods[]={0x4310,0x4314,0x4318,0x431c,0x2300,0xc3fc,0xc400,0xc404};
    unsigned found=0;
    for (unsigned i=first;i<m.traced;i++) if (m.trace[i].reg!=NV2D_PUT) {
        assert(found<ARRAY_SIZE(methods) && m.trace[i].reg==NV2D_FIFO+methods[found++]);
    }
    assert(found==ARRAY_SIZE(methods));
    assert(reg(NV2D_FIFO+0xc400)==(3u<<16|2) && reg(NV2D_FIFO+0xc404)==(23u<<16|19));
    uint8_t bits[]={0x80,0x42,0x24,0x11,0x08,0x04,0x02,0x81};
    uint32_t fg=swdib_pack(&f,0x1245ac), bg=swdib_pack(&f,0xc75412);
    assert(!engine.ops.pattern_rect(&engine,&r,bits,fg,bg));
    swdib_pattern(&ref,&r,bits,fg,bg); compare();
    assert(reg(NV2D_FIFO+0x4318)==0x88244201);
    for (int dy=-4;dy<=4;dy++) for (int dx=-4;dx<=4;dx++) {
        reset_pixels(&f); struct fb_rect src={5,5,23,17};
        assert(!engine.ops.copy_rect(&engine,&src,src.x+dx,src.y+dy));
        swdib_copy(&ref,&src,src.x+dx,src.y+dy); compare();
    }
    reset_pixels(&f);
    struct fb_rect disjoint={0,0,4,3};
    assert(!engine.ops.copy_rect(&engine,&disjoint,30,24));
    swdib_copy(&ref,&disjoint,30,24); compare();
    uint8_t input[23*160];
    for (unsigned i=0;i<sizeof(input);i++) input[i]=(uint8_t)(i*71+19);
    struct fb_rect dst={-2,-1,31,23}, clip={3,4,19,17};
    assert(!engine.ops.write_rect(&engine,&dst,&clip,input,160));
    swdib_write(&ref,&dst,&clip,input,160); compare();
    assert(reg(NV2D_FIFO+0x304)==(f.pitch|(f.pitch<<16)) && !reg(NV2D_FIFO+0x308));
    assert(!engine.ops.sync(&engine) && engine.ops.cpu_ready(&engine));
    uint8_t saved[sizeof(m.pixels)]; memcpy(saved,m.pixels,sizeof(saved));
    assert(!nv2d_compare(&engine));
    assert(!memcmp(saved,m.pixels,sizeof(saved))); comparisons++;
    unsigned writes=m.traced;
    struct fb_rect bad={-1,0,1,1};
    assert(engine.ops.fill_rect(&engine,&bad,0)==-EOPNOTSUPP);
    assert(engine.ops.copy_rect(&engine,&r,36,28)==-EOPNOTSUPP);
    assert(engine.ops.pattern_rect(&engine,&r,NULL,0,0)==-EOPNOTSUPP);
    assert(engine.ops.write_rect(&engine,&dst,&clip,NULL,160)==-EOPNOTSUPP);
    assert(engine.ops.write_rect(&engine,&dst,&clip,m.pixels,160)==-EOPNOTSUPP);
    assert(engine.ops.write_rect(&engine,&dst,&clip,input,1)==-EOPNOTSUPP);
    assert(m.traced==writes); compare();
    /* mesalock: lent to the nouveau port (mesa_platform.c begin..end), the
     * stopped owner touches nothing: sync has no work, stop refuses. */
    writes=m.traced; engine.lent=true;
    assert(!engine.ops.sync(&engine) && engine.ops.stop(&engine)==-EBUSY && m.traced==writes);
    engine.lent=false;
    assert(!engine.ops.stop(&engine) && engine.ops.cpu_ready(&engine));
    assert(!engine.ops.capabilities(&engine));
    lent_stop();
    printf("nv2d %04x/%u%s: object setup, transport, FILL/COPY(81 overlaps)/PATTERN/WRITE, guards PASS\n",
        id,bpp,rgb555 ? "/555" : "");
}
/* fx-nv30 round 5 (DOS hand-off): engines lent to the Linux 6.1.100 port
 * come back through its owner stop (nouveau61_platform.c
 * nv2d_nv61_owner_stop); the 2D stop then proves PFIFO and PGRAPH stopped.
 * Without an owner stop (the v3.3 port), with one that refuses or with one
 * that does not give the engines back, the stop refuses and touches
 * nothing. */
static int port_calls, port_result;
static bool port_unlend;
static int port_stop(void *ctx)
{
    port_calls++;
    if (port_result) return port_result;
    if (port_unlend) ((struct nv2d *)ctx)->lent=false;
    return 0;
}
static void lent_stop(void)
{
    unsigned writes=m.traced;
    engine.lent=true; engine.port_stop=NULL;
    assert(engine.ops.stop(&engine)==-EBUSY && m.traced==writes);
    port_calls=0; port_result=-EBUSY; port_unlend=false;
    engine.port_stop=port_stop; engine.port_ctx=&engine;
    assert(engine.ops.stop(&engine)==-EBUSY && port_calls==1 && engine.lent && m.traced==writes);
    port_result=0;
    assert(engine.ops.stop(&engine)==-EBUSY && port_calls==2 && engine.lent && m.traced==writes);
    /* the port gave the engines back, PGRAPH still busy: the proof fails */
    port_unlend=true; m.stuck=true;
    assert(engine.ops.stop(&engine)==-EIO && port_calls==3 && !engine.lent && !engine.ops.cpu_ready(&engine));
    m.stuck=false; engine.quarantined=false; engine.reason=NULL;
    engine.lent=true; engine.port_stop=port_stop; engine.port_ctx=&engine;
    m.regs[0x3200/4]=m.regs[0x3250/4]=m.regs[0x2500/4]=m.regs[0x3220/4]=1;   /* what nvkm left enabled */
    assert(!engine.ops.stop(&engine) && port_calls==4 && !engine.lent && !engine.port_stop &&
           engine.ops.cpu_ready(&engine) && !engine.active && !reg(0x3200) && !reg(0x3250) && !reg(0x2500) &&
           !reg(0x3220));
}

static void cursors(uint16_t id)
{
    setup(id,32,false);
    assert(engine.ops.cursor_show(&engine,true)==-EINVAL);
    assert(engine.ops.cursor_move(&engine,0,0)==-EINVAL);
    struct accel_cursor cursor={.foreground=0x123456,.background=0xabcdef};
    cursor.mask[0]=0xc0000000; cursor.image[0]=0x80000000;
    m.loading_cursor=true;
    assert(!engine.ops.cursor_set(&engine,&cursor));
    m.loading_cursor=false;
    assert(!(m.cursor[0x31]&1) && engine.cursor_hidden);
    if (engine.alpha_cursor) {
        uint32_t p; memcpy(&p,m.tail+(engine.cursor_offset-m.tail_offset),4); assert(p==0xff123456);
        memcpy(&p,m.tail+(engine.cursor_offset-m.tail_offset)+4,4); assert(p==0xffabcdef);
        for (unsigned x=8;x<64*4;x++) assert(m.tail[engine.cursor_offset-m.tail_offset+x]==0);
    } else if (engine.architecture==4) assert(reg(0x717800)==0xd73d88ca);
    else {
        uint32_t p; memcpy(&p,m.tail+(engine.cursor_offset-m.tail_offset),4); assert(p==0xd73d88ca);
    }
    assert(!engine.ops.cursor_move(&engine,-9,-7)); assert(reg(0x680300)==0xfff9fff7);
    unsigned before_show=m.traced;
    assert(!engine.ops.cursor_show(&engine,true) && (m.cursor[0x31]&1));
    if (engine.architecture==0x40) {
        assert(m.traced==before_show+1);
        assert(m.trace[before_show].reg==0x680300 && m.trace[before_show].value==0xfff9fff7);
    } else assert(m.traced==before_show);
    m.loading_cursor=true;
    assert(!engine.ops.cursor_set(&engine,&cursor) && !(m.cursor[0x31]&1));
    m.loading_cursor=false;
    unsigned writes=m.traced;
    assert(engine.ops.cursor_move(&engine,32768,0)==-EOPNOTSUPP && writes==m.traced);
    assert(!engine.ops.cursor_show(&engine,true));
    nv2d_quarantine(&engine,"test");
    assert(!(m.cursor[0x31]&1) && !engine.cpu_safe && !engine.ops.capabilities(&engine));
    assert(!engine.ops.sync(&engine) && engine.cpu_safe);
    assert(engine.ops.cursor_show(&engine,true)==-EIO);
    assert(!engine.ops.stop(&engine));
}
static void failures(void)
{
    setup(0x0250,32,false);
    m.stuck=true; m.frozen=true; engine.ops.set_pause(&engine,pause_wait,&m);
    assert(engine.ops.sync(&engine)==-ETIMEDOUT);
    assert(engine.quarantined && !engine.cpu_safe && m.delays==NV2D_WAIT_POLLS && m.pauses);
    unsigned writes=m.traced; struct fb_rect r={0,0,4,4};
    assert(engine.ops.fill_rect(&engine,&r,0)==-EIO && writes==m.traced);
    assert(engine.ops.stop(&engine)==-EIO && !engine.cpu_safe);
    m.stuck=false; assert(!engine.ops.sync(&engine) && engine.cpu_safe && engine.quarantined);
    assert(!engine.ops.stop(&engine));
    setup(0x0020,16,false); m.hold_fifo=true;
    assert(engine.ops.fill_rect(&engine,&r,0)==-ETIMEDOUT && engine.quarantined && !engine.cpu_safe);
    setup(0x0171,32,false); m.dead=true;
    assert(engine.ops.sync(&engine)==-EIO && !engine.cpu_safe);
    setup(0x0200,32,false); m.ignore_stop=true;
    assert(engine.ops.stop(&engine)==-EIO && !engine.cpu_safe && engine.quarantined);
    setup(0x0100,32,false); m.stuck=true; m.pause_error=-EINTR;
    engine.ops.set_pause(&engine,pause_wait,&m);
    assert(engine.ops.sync(&engine)==-EINTR && engine.quarantined);
    setup(0x0110,32,false); m.stuck=true; m.invalidate_on_pause=true;
    engine.ops.set_pause(&engine,pause_wait,&m);
    assert(engine.ops.sync(&engine)==-EIO && !engine.cpu_safe);
    setup(0x0280,32,false); m.fail_cursor_read=true;
    assert(engine.ops.cursor_show(&engine,false)==-EIO);
    nv2d_quarantine(&engine,"cursor");
    assert(engine.ops.sync(&engine)==-EIO && !engine.cpu_safe);
    setup(0x0250,32,false); m.fault_after=1; m.stop_after=m.methods+8;
    reset_pixels(&engine.fb);
    struct fb_rect src={5,5,23,17};
    int e=engine.ops.copy_rect(&engine,&src,6,6);
    assert(e==-ETIMEDOUT && m.partial && m.blits==1 && engine.quarantined && !engine.cpu_safe);
    writes=m.traced; m.stuck=false; m.hold_fifo=false;
    assert(!engine.ops.sync(&engine));
    assert(engine.ops.copy_rect(&engine,&src,6,6)==-EIO && writes==m.traced);
    setup(0x0028,16,false); m.valid=false; writes=m.traced;
    assert(engine.ops.fill_rect(&engine,&r,0)==-EIO && writes==m.traced && !engine.cpu_safe);
    setup(0x0250,32,false); m.hold_fifo=true; m.quarantine_on_pause=true;
    engine.ops.set_pause(&engine,pause_wait,&m); writes=m.traced;
    assert(engine.ops.fill_rect(&engine,&r,0)==-EIO && writes==m.traced && engine.quarantined);
    setup(0x0200,32,false); m.regs[NV2D_GRAPH_INTR/4]=1;
    assert(engine.ops.fill_rect(&engine,&r,0)==-EIO && engine.quarantined);
    assert(!engine.ops.sync(&engine) && engine.cpu_safe && engine.quarantined);
    setup(0x0171,32,false); reset_pixels(&engine.fb);
    uint8_t saved[sizeof(m.pixels)]; memcpy(saved,m.pixels,sizeof(saved)); m.drop_draw=true;
    assert(!nv2d_compare(&engine) && !engine.quarantined && engine.cpu_safe);
    assert(!memcmp(saved,m.pixels,sizeof(saved))); /* no native execution cannot pass */
    assert(!engine.ops.sync(&engine) && engine.cpu_safe);
}
static void dma_failures(uint16_t id)
{
    struct fb_rect r={0,0,4,4};
    setup(id,32,false);m.hold_get=true;m.frozen=true;
    engine.ops.set_pause(&engine,pause_wait,&m);
    assert(engine.ops.fill_rect(&engine,&r,0x123456)==-ETIMEDOUT);
    assert(engine.quarantined && !engine.cpu_safe && m.delays==NV2D_WAIT_POLLS && m.pauses);
    unsigned packets=m.packets;
    assert(engine.ops.fill_rect(&engine,&r,0)==-EIO && packets==m.packets);
    assert(engine.ops.stop(&engine)==-EIO && !engine.cpu_safe);
    m.hold_get=false;consume();
    assert(!engine.ops.sync(&engine) && engine.cpu_safe && engine.quarantined);
    assert(!engine.ops.stop(&engine) && !reg(0x3220));

    setup(id,32,false);m.malformed_get=true;
    assert(engine.ops.sync(&engine)==-EIO && !engine.cpu_safe && engine.quarantined);
    m.malformed_get=false;assert(!engine.ops.sync(&engine) && engine.cpu_safe);
    setup(id,32,false);m.regs[NV2D_GET/4]=NV2D_RING_WORDS*4;
    assert(engine.ops.sync(&engine)==-EIO && !engine.cpu_safe);
    setup(id,32,false);m.ignore_put=true;
    assert(engine.ops.fill_rect(&engine,&r,0)==-EIO && !engine.cpu_safe);
    assert(engine.ops.sync(&engine)==-EIO && !engine.cpu_safe); /* lost PUT is not idle */
    setup(id,32,false);m.dead=true;
    assert(engine.ops.sync(&engine)==-EIO && !engine.cpu_safe);
    setup(id,32,false);m.ignore_stop=true;
    assert(engine.ops.stop(&engine)==-EIO && !engine.cpu_safe);
    setup(id,32,false);m.hold_get=true;m.pause_error=-EINTR;
    engine.ops.set_pause(&engine,pause_wait,&m);
    assert(engine.ops.fill_rect(&engine,&r,0)==-EINTR && engine.quarantined && !engine.cpu_safe);
    setup(id,32,false);m.hold_get=true;m.invalidate_on_pause=true;
    engine.ops.set_pause(&engine,pause_wait,&m);
    assert(engine.ops.fill_rect(&engine,&r,0)==-EIO && !engine.cpu_safe);
    setup(id,32,false);m.regs[NV2D_FIFO_INTR/4]=1;
    assert(engine.ops.fill_rect(&engine,&r,0)==-EIO && engine.quarantined);
    assert(!engine.ops.sync(&engine) && engine.cpu_safe);
    setup(id,32,false);m.fault_after=1;
    struct fb_rect src={5,5,23,17};
    assert(engine.ops.copy_rect(&engine,&src,6,6)==-ETIMEDOUT && m.blits==1);
    assert(engine.quarantined && !engine.cpu_safe); /* no overlapping replay */
    setup(id,32,false);m.drop_draw=true;
    assert(!nv2d_compare(&engine) && !engine.quarantined && engine.cpu_safe);
    assert(!engine.ops.sync(&engine) && engine.cpu_safe);

    /* A consumer gap is one word, even if a whole method group almost fits. */
    setup(id,32,false);m.hold_get=true;
    engine.current=engine.put=50;m.regs[NV2D_PUT/4]=50*4;m.regs[NV2D_GET/4]=55*4;
    uint32_t saved[5];
    for (unsigned i=0;i<5;i++) saved[i]=engine.ring[50+i];
    assert(engine.ops.fill_rect(&engine,&r,0)==-ETIMEDOUT && engine.quarantined);
    for (unsigned i=0;i<5;i++) assert(saved[i]==engine.ring[50+i]);
    assert(reg(NV2D_PUT)==50*4 && !engine.cpu_safe);

    /* An interrupted wrap has no public completion fence. Retain the guard. */
    setup(id,32,false);m.hold_get=true;m.frozen=true;
    engine.current=engine.put=NV2D_RING_WORDS-1;
    m.regs[NV2D_PUT/4]=engine.put*4;m.regs[NV2D_GET/4]=0;
    assert(engine.ops.fill_rect(&engine,&r,0)==-ETIMEDOUT && engine.wrap_pending);
    assert(engine.ring[NV2D_RING_WORDS-1]==0x20000000 && !engine.cpu_safe);
    m.regs[NV2D_GET/4]=reg(NV2D_PUT);
    assert(engine.ops.sync(&engine)==-EIO && !engine.cpu_safe);
    assert(engine.ops.stop(&engine)==-EIO && !engine.cpu_safe);
}
static void wraps(uint16_t id)
{
    struct fb_device f=setup(id,32,false), ref=f;ref.mapped=m.golden;
    reset_pixels(&f);
    struct fb_rect r={1,1,3,3};
    for (unsigned n=0;n<6000;n++) {
        m.traced=0;
        assert(!engine.ops.fill_rect(&engine,&r,n));
        swdib_fill(&ref,&r,n);
    }
    compare();
    assert(m.wraps>=8 && m.padding_puts==m.wraps && m.packets>20000);
    for (unsigned i=0;i<NV2D_SKIPS;i++) assert(!engine.ring[i]);
    assert(reg(NV2D_GET)==reg(NV2D_PUT) && engine.cpu_safe);
    assert(engine.scratch_offset+NV2D_SCRATCH_BYTES==engine.ring_offset);
    assert(engine.ring_offset+NV2D_RING_WORDS*4==engine.cursor_offset);
    if (engine.architecture==0x40) assert(engine.cursor_offset+0x4000==engine.vram_bytes-0x80000);

    /* Exact last-word jump and low-PUT prefetch corner, independent of load. */
    setup(id,32,false);
    engine.current=engine.put=NV2D_RING_WORDS-1;
    m.regs[NV2D_GET/4]=engine.put*4;m.regs[NV2D_PUT/4]=engine.put*4;
    assert(!engine.ops.fill_rect(&engine,&r,0x123456));
    assert(m.wraps==1 && m.padding_puts==1 && engine.ring[NV2D_RING_WORDS-1]==0x20000000);
    setup(id,32,false);
    for (unsigned i=0;i<NV2D_RING_WORDS;i++) engine.ring[i]=0;
    engine.current=NV2D_RING_WORDS-1;engine.put=NV2D_SKIPS;
    m.regs[NV2D_PUT/4]=NV2D_SKIPS*4;m.regs[NV2D_GET/4]=0;
    assert(!engine.ops.fill_rect(&engine,&r,0xabcdef));
    assert(m.wraps==1 && m.padding_puts==1 && !engine.wrap_pending && engine.cpu_safe);
    bool corner=false;
    for (unsigned i=0;i<m.traced;i++)
        if (m.trace[i].reg==NV2D_PUT && m.trace[i].value==(NV2D_SKIPS+1)*4) corner=true;
    assert(corner);
}
static void dma_refusals(void)
{
    struct fb_device f=setup(0x0040,32,false);
    assert(!engine.ops.stop(&engine));
    memset(&engine,0,sizeof(engine)); unsigned writes=m.traced;
    assert(nv2d_engine_init(&engine,&model_io,&f,0x0040,1<<20,m.tail)==-EOPNOTSUPP);
    assert(nv2d_engine_init(&engine,&model_io,&f,0x0040,8<<20,m.tail+1)==-EOPNOTSUPP);
    f.size=(8<<20)-NV2D_NV40_TAIL_BYTES+1;
    assert(nv2d_engine_init(&engine,&model_io,&f,0x0040,8<<20,m.tail)==-EOPNOTSUPP);
    assert(writes==m.traced);
    f.size=29*f.pitch;m.regs[0x3220/4]=1;
    assert(nv2d_engine_init(&engine,&model_io,&f,0x0322,8<<20,m.tail)==-EBUSY && writes==m.traced);
    m.regs[0x3220/4]=0;
    m.regs[0x1800/4]=0x032210de;
    assert(nv2d_chipset(&model_io,0x00fa)==0x0322);
    assert(nv2d_chipset(&model_io,0x00f5)==0); /* excluded GF7 alias */
    m.regs[0x1800/4]=0xde104000;
    assert(nv2d_chipset(&model_io,0x00f1)==0x0040); /* swapped ID */
    /* fx-nv30 round 5: a G71 behind a bridge resolves now (GeForce 7 in the
     * table), a G80 does not; the 02E0 bridges resolve as the 00F0 ones */
    m.regs[0x1800/4]=0x029010de;assert(nv2d_chipset(&model_io,0x00f1)==0x0290);
    m.regs[0x1800/4]=0x039110de;assert(nv2d_chipset(&model_io,0x02e0)==0x0391);
    m.regs[0x1800/4]=0x019110de;assert(!nv2d_chipset(&model_io,0x00f1) && !nv2d_chipset(&model_io,0x02e0));
    m.regs[0x1800/4]=0x03d010de;assert(nv2d_chipset(&model_io,0x02e0)==0x03d0 && nv2d_uma(0x03d0));
    m.regs[0x1800/4]=0xffffffff;assert(!nv2d_chipset(&model_io,0x00f1));
    m.regs[0x1800/4]=0x00401234;assert(!nv2d_chipset(&model_io,0x00f1));
    const uint16_t older[]={0x0020,0x0028,0x0100,0x0110,0x0150,0x0170,0x0181,0x0200,0x0250,0x0280};
    for (unsigned i=0;i<ARRAY_SIZE(older);i++) {
        m.regs[0x1800/4]=(uint32_t)older[i]<<16 | 0x10de;
        assert(nv2d_chipset(&model_io,0x00f1)==older[i]);
        assert(nv2d_chipset(&model_io,0x02e0)==older[i]);
        uint32_t swapped=(uint32_t)(older[i]&0xff)<<8 | older[i]>>8;
        m.regs[0x1800/4]=0xde100000u | swapped;
        assert(nv2d_chipset(&model_io,0x00f1)==older[i]);
    }
    m.regs[0x10020c/4]=512u<<20;
    /* fx-nv30 round 9: the donor's 256 MiB clamp for every architecture
     * (xf86-video-nv nv_setup.c:319-320); the NV40 instance storage is
     * reached through BAR0's PRAMIN window, never through this layout */
    assert(nv2d_vram(&model_io,0x40)==256u<<20);
    assert(nv2d_vram(&model_io,0x30)==256u<<20);
    m.regs[0x1800/4]=0x004010de;
    m.tail_offset=(8<<20)-NV2D_NV40_TAIL_BYTES;m.scratch_offset=(8<<20)-576*1024;
    assert(!nv2d_engine_init(&engine,&model_io,&f,0x00f1,8<<20,m.tail) && engine.device==0x0040);
    assert(!engine.ops.stop(&engine));
}
static void refusal(void)
{
    struct fb_device f=setup(0x0110,32,false);
    memset(&engine,0,sizeof(engine)); unsigned writes=m.traced;
    f.bpp=24; assert(nv2d_engine_init(&engine,&model_io,&f,0x0110,8<<20,m.tail)==-EOPNOTSUPP);
    f.bpp=32; f.red_pos=0; assert(!nv2d_format(&f)); f.red_pos=16;
    f.pitch++; assert(!nv2d_format(&f)); f.pitch--;
    /* fx-nv30 round 5: GeForce 7 (016a, 0290) joined; G80 0191 stays out.
     * fx-gpunv A3: the sized IGPs (01a0, 01f0, 0240, 03d0, 0531) are the
     * owner's proof (adapter.c uma_owned); the Aladdin TNT2 (00a0) stays out */
    const uint16_t excluded[]={0x0018,0x0329,0x0191,0x032f,0xffff,0x00a0};
    for (unsigned i=0;i<ARRAY_SIZE(excluded);i++)
        assert(nv2d_engine_init(&engine,&model_io,&f,excluded[i],8<<20,m.tail)==-EOPNOTSUPP);
    assert(nv2d_engine_init(&engine,&model_io,&f,0x0110,128<<10,m.tail)==-EOPNOTSUPP);
    assert(writes==m.traced);
    m.regs[0x3220/4]=1;
    assert(nv2d_engine_init(&engine,&model_io,&f,0x0110,8<<20,m.tail)==-EBUSY && writes==m.traced && !engine.touched);
    m.regs[0x3220/4]=0; m.stuck=true;
    assert(nv2d_engine_init(&engine,&model_io,&f,0x0110,8<<20,m.tail)==-EBUSY && writes==m.traced);
    m.stuck=false;m.regs[0x600860/4]=0;
    assert(nv2d_engine_init(&engine,&model_io,&f,0x0110,8<<20,m.tail)==-EOPNOTSUPP && writes==m.traced);
    m.regs[0x602860/4]=0x1000; m.cursor[0x44]=3;
    assert(!nv2d_engine_init(&engine,&model_io,&f,0x0110,8<<20,m.tail) && engine.head_offset==0x2000);
    struct accel_cursor cursor={0};
    assert(!engine.ops.cursor_set(&engine,&cursor));
    assert(!engine.ops.cursor_move(&engine,7,8) && reg(0x682300)==0x00080007);
    assert(!engine.ops.stop(&engine));
    m.regs[0x100000/4]=2; assert(nv2d_vram(&model_io,4)==8<<20);
    m.regs[0x10020c/4]=16<<20; assert(nv2d_vram(&model_io,0x20)==16<<20);
}
/* Resident cache rows are device memory reached by the same FIFO methods.
 * The model interprets the commands into a larger pixel allocation; changing
 * only a reported capacity cannot make these assertions pass. */
static void resident_surfaces(uint16_t id)
{
    setup(id,32,false);m.height=128;
    assert(!nv2d_resident_rows(&engine,64,128));
    struct fb_rect back={3,64,9,7};
    assert(!engine.ops.fill_rect(&engine,&back,0x325476));
    for(unsigned y=64;y<71;y++)for(unsigned x=3;x<12;x++)
        assert(load_pixel(m.pixels+y*m.pitch+x*4)==0x325476);
    assert(!engine.ops.copy_rect(&engine,&back,3,2));
    for(unsigned y=2;y<9;y++)for(unsigned x=3;x<12;x++)
        assert(load_pixel(m.pixels+y*m.pitch+x*4)==0x325476);
    unsigned before=m.methods;
    struct fb_rect gap={0,28,2,37},end={0,127,2,2};
    assert(engine.ops.fill_rect(&engine,&gap,0)==-EOPNOTSUPP);
    assert(engine.ops.fill_rect(&engine,&end,0)==-EOPNOTSUPP && m.methods==before);
    assert(engine.ops.flip(&engine,63,false)==-EINVAL);
    assert(engine.ops.flip(&engine,100,false)==-EINVAL);
    assert(!engine.ops.flip(&engine,64,true));
    assert(reg(0x600800+engine.head_offset)==64*m.pitch);
    /* Drawing while the back page is visible preserves CRTC ownership. */
    assert(!engine.ops.fill_rect(&engine,&back,0x123456));
    engine.ops.panic_home(&engine);
    assert(!reg(0x600800+engine.head_offset) && !engine.scanout_row);
    m.vblank_stuck=true;m.frozen=true;unsigned polls=m.delays;
    assert(engine.ops.wait_vblank(&engine)==-ETIMEDOUT && m.delays-polls<=65536);
    m.frozen=false;m.vblank_stuck=false;m.vblank_dead=true;
    assert(engine.ops.wait_vblank(&engine)==-EIO);m.vblank_dead=false;
    assert(!nv2d_resident_rows(&engine,0,0));before=m.methods;
    assert(engine.ops.fill_rect(&engine,&back,0)==-EOPNOTSUPP && m.methods==before);
    assert(!engine.ops.stop(&engine));
}
/* fx-gpunv A3: the IGP memory size as the original drivers read it and the
 * derived base (engine.c nv2d_uma_bytes, nv2d_uma_base); fx-gpunv review r1
 * finding 1: the ownership answer over those maps is the shared rule
 * (linuxdrm/stolen_rule.h, the E820 part of display_stolen_memory), so the
 * derived interval is checked against it with its reasons. */
static void shared(const struct ciuki_e820 *map, unsigned count, uint32_t bytes, int answer, const char *reason)
{
    uint32_t base;
    const char *why;
    assert(!nv2d_uma_base(bytes,map,count,&base,&why) && !strcmp(why,"top_derived"));
    why=NULL;
    assert(linuxdrm_stolen_rule(map,count,base,bytes,&why)==answer && why && !strcmp(why,reason));
}
static void uma_proof(void)
{
    assert(nv2d_uma_sized(0x01a0) && nv2d_uma_sized(0x01f0) && nv2d_uma_sized(0x0240) && nv2d_uma_sized(0x03d0) &&
           nv2d_uma_sized(0x0531) && !nv2d_uma_sized(0x00a0) && !nv2d_uma_sized(0x0110));
    /* nForce 0:0.1 0x7c bits 6-10, nForce2 0:0.1 0x84 bits 4-10, + 1 MiB
     * (nouveau_mem.c 230-236; the nForce readings 170f13d0 -> 16 MiB and
     * 170f17d0 -> 32 MiB of the xbox-linux-devel post) */
    assert(nv2d_uma_bytes(0x01a0,0x170f13d0u,0)==16u<<20 && nv2d_uma_bytes(0x01a0,0x170f17d0u,0)==32u<<20);
    assert(nv2d_uma_bytes(0x01a0,0,0)==1u<<20 && nv2d_uma_bytes(0x01f0,0x7f0u,0)==128u<<20);
    assert(nv2d_uma_bytes(0x01f0,0x70u,0)==8u<<20);
    assert(nv2d_uma_bytes(0x0240,0,0x04000000u)==64u<<20 && nv2d_uma_bytes(0x0531,0,0x0410000fu)==65u<<20);
    assert(!nv2d_uma_bytes(0x03d0,0,UINT32_MAX) && !nv2d_uma_bytes(0x00a0,0,8u<<20) && !nv2d_uma_bytes(0x0240,0,0));
    struct ciuki_e820 map[4];
    uint32_t base;
    const char *proof;
    /* A hole above the OS-visible map (RAM, ACPI data, NVS end at 512 MiB) */
    map[0]=(struct ciuki_e820){0x100000,0x1fef0000,1,0};
    map[1]=(struct ciuki_e820){0x1fff0000,0x8000,3,0};
    map[2]=(struct ciuki_e820){0x1fff8000,0x8000,4,0};
    map[3]=(struct ciuki_e820){0xfec00000,0x01400000,2,0};
    assert(!nv2d_uma_base(32u<<20,map,4,&base,&proof) && base==0x20000000u && !strcmp(proof,"top_derived"));
    shared(map,4,32u<<20,0,"top_of_memory");
    /* The firmware's reserved entry over it */
    map[3]=(struct ciuki_e820){0x20000000,0x02000000,2,0};
    assert(!nv2d_uma_base(32u<<20,map,4,&base,&proof) && base==0x20000000u);
    shared(map,4,32u<<20,0,"e820_reserved");
    /* Larger than the reserved entry: the rest is the hole above it */
    shared(map,4,64u<<20,0,"reserved_to_top");
    /* The shared rule's refusals over the derived interval: an unusable (5)
     * or persistent (7) entry inside it; the derivation does not look at
     * them (a 16 MiB interval ends where that entry begins and is the top). */
    map[3]=(struct ciuki_e820){0x20800000,0x100000,5,0};
    assert(!nv2d_uma_base(32u<<20,map,4,&base,&proof) && base==0x20000000u);
    shared(map,4,32u<<20,-1,"e820_firmware");
    map[3]=(struct ciuki_e820){0x21000000,0x100000,7,0};
    shared(map,4,32u<<20,-1,"e820_firmware");
    shared(map,4,16u<<20,0,"top_of_memory");
    /* The derivation's own refusals: an unaligned top, past 4 GiB, no map,
     * a wrapped entry, a size that is no MiB */
    map[2].length=0x7000;
    assert(nv2d_uma_base(32u<<20,map,3,&base,&proof)==-ERANGE && !base && !strcmp(proof,"uma_top_unaligned"));
    map[2].length=0x8000;
    map[0]=(struct ciuki_e820){0x100000,0xffe00000u,1,0};
    assert(nv2d_uma_base(32u<<20,map,1,&base,&proof)==-ERANGE && !strcmp(proof,"uma_above_4g"));
    map[0]=(struct ciuki_e820){0x100000,0x1fef0000,1,0};
    map[3]=(struct ciuki_e820){0x100000000ull,0x40000000,1,0};       /* RAM above 4 GiB: not the top */
    assert(!nv2d_uma_base(32u<<20,map,4,&base,&proof) && base==0x20000000u);
    shared(map,4,32u<<20,0,"top_of_memory");
    assert(nv2d_uma_base(32u<<20,map,0,&base,&proof)==-ENOENT && !strcmp(proof,"uma_map_absent"));
    map[3]=(struct ciuki_e820){0xffffffffffff0000ull,0x20000,2,0};
    assert(nv2d_uma_base(32u<<20,map,4,&base,&proof)==-EINVAL && !strcmp(proof,"uma_map_invalid"));
    assert(nv2d_uma_base(0,map,3,&base,&proof)==-EINVAL && nv2d_uma_base(0x1800000u+4096u,map,3,&base,&proof)==-EINVAL);
    /* ACPI-undefined types (9-11, 13+) are reserved for the shared rule, as
     * for radeon's RS100-RS300 on the same machine (the old nv2d rule
     * refused them: fx-gpunv review r1 finding 1, item 3). */
    map[3]=(struct ciuki_e820){0x20000000,0x02000000,10,0};
    shared(map,4,32u<<20,0,"e820_reserved");
    puts("nv2d UMA: nForce/nForce2 bridge and C51-C68 PFB sizes, the derived top-of-memory base (unaligned, past "
         "4 GiB, no map, wrapped entry, size refused), the shared stolen-memory rule's classes and refusals over "
         "it (top of memory, reserved, reserved to top, ACPI-undefined type 10 reserved, unusable/persistent "
         "inside refused) PASS");
}
int main(void)
{
    uma_proof();
    const uint16_t devices[]={0x0020,0x0028,0x0100,0x0110,0x0150,0x0171,0x0200,0x0250,0x0280,
        0x0301,0x0311,0x0322,0x0330,0x0341,0x0040,0x00c1,0x0140,0x0161,0x0211,0x0221,
        0x016a,0x0091,0x01d1,0x0291,0x0391};   /* fx-nv30 round 5: GeForce 7 */
    for (unsigned i=0;i<ARRAY_SIZE(devices);i++) {
        sequence(devices[i],16,false); sequence(devices[i],32,false); cursors(devices[i]);
    }
    resident_surfaces(0x0020);resident_surfaces(0x0110);resident_surfaces(0x0322);resident_surfaces(0x0040);
    sequence(0x0250,16,true); sequence(0x0322,16,true); sequence(0x0040,16,true); failures(); refusal();
    wraps(0x0322);wraps(0x0040);dma_failures(0x0322);dma_failures(0x0040);dma_refusals();
    printf("nv2d: %u full-allocation goldens; cursor, repeated wrap/low-GET, GET/PUT faults, timeout, cancellation, quarantine, refusal PASS\n",comparisons);
    return 0;
}
