/* Mach64 owner record shared with the 3D transports (mach64_3d.c, the
 * drm.git DRI1 module through mesa_platform.c). SPDX-License-Identifier: GPL-2.0-only
 *
 * fx-gap61 (mach64ddx): the 2D owner is the X.Org xf86-video-mach64 6.9.7
 * DDX (driver.c, ddx.c, third_party/xf86-video-mach64-6.9.7). The former
 * Haiku-derived drawing, cursor and engine configuration code is gone; this
 * file keeps the owner state, the 3D register transport and the hand-back
 * of the 2D context to the DDX after a 3D window (hooks set by driver.c). */
#include <ciuki/kernel.h>
#include "engine.h"
#include "registers.h"

#define M64_FIFO_ERROR 0x80000000u /* Linux v6.12 mach64.h FIFO_ERR */
static uint32_t rd(struct m64_engine *s, unsigned r) { return s->io.read(s->io.ctx,r); }
static void wr(struct m64_engine *s, unsigned r, uint32_t v) { s->io.write(s->io.ctx,r,v); }
static void drain(struct m64_engine *s) { s->io.drain(s->io.ctx); }

/* Nonwaiting: quarantine is not an idle proof. The owner hides its
 * hardware cursor through the DDX (ATIMach64HideCursor). */
void m64_quarantine(struct m64_engine *s, const char *reason)
{
    s->active=false; s->quarantined=true; s->reason=reason;
    s->cpu_safe=false;
    if (s->touched && s->hide) (void)s->hide(s);
}
/* The 2D owner's proof that the engine is idle and its cursor hidden. */
int m64_idle_proof(struct m64_engine *s)
{
    if (!s->touched) return s->cpu_safe ? 0 : -EIO;
    int e=s->idle ? s->idle(s) : -EIO;
    if (!e && s->hide) e=s->hide(s);
    s->cpu_safe=!e;
    if (!e) drain(s);
    return e;
}
/* fx-e500vid: packed 24 bpp (8-8-8, the Armada E500 BIOS's 1024x768 mode
 * 118h) is a 2D format too. xf86-video-mach64 6.9.7 draws it with the engine
 * at 8 bpp and every x and width tripled (atipreinit.c XModifier =
 * bitsPerPixel / UnitOf(bitsPerPixel) = 3; atimach64accel.c DST_24_ROT_EN
 * with DST_24_ROT = (x / 4) % 6 for fills, copies and patterns; atimach64.c
 * DST_PITCH = displayWidth * XModifier / 8, so the byte pitch / 8 must fit
 * the 10-bit field; atipreinit.c maxPitch ATIMach64MaxX / XModifier). The
 * CRTC pitch stays in 8-pixel units (pitchInc XModifier * 64 * 8 bits). */
bool m64_format(const struct fb_device *d)
{
    if (!d || !d->present || !d->mapped || d->width<16 || d->height<16 || d->width>2048 || d->height>2048) return false;
    bool rgb565=d->bpp==16 && d->red_size==5 && d->red_pos==11 && d->green_size==6 && d->green_pos==5 && d->blue_size==5 && !d->blue_pos;
    bool rgb888=d->red_size==8 && d->red_pos==16 && d->green_size==8 && d->green_pos==8 && d->blue_size==8 && !d->blue_pos;
    if (!rgb565 && !((d->bpp==32 || d->bpp==24) && rgb888)) return false;
    unsigned bytes=d->bpp/8u;
    if (d->pitch<d->width*bytes || d->pitch%(bytes*8u) || d->pitch/(bytes*8u)>1023 || (uint64_t)d->pitch*d->height>d->size) return false;
    return d->bpp!=24 || d->pitch/8u<=1023; /* the engine's 8 bpp DST_PITCH */
}
/* The 3D transports (the setup engine and the Mesa 7.11.2 mach64 driver)
 * render 16 or 32 bpp only; 24 bpp stays a 2D format. */
bool m64_format_3d(const struct fb_device *d)
{
    return m64_format(d) && d->bpp!=24;
}
void m64_attach(struct m64_engine *s,const struct fb_device *d,const struct m64_io *io,uint8_t *cursor,uint32_t offset)
{
    memset(s,0,sizeof(*s)); s->fb=*d; s->io=*io; s->cursor=cursor; s->cursor_offset=offset;
    s->cpu_safe=true; s->reason="pending";
}

/* A single budget covers FIFO room and GUI completion (present_offscreen). */
#define M64_WAIT_US 20000u
#define M64_MAX_POLLS 65536u
static int wait_ready(struct m64_engine *s, unsigned slots, bool idle)
{
    uint64_t start=s->io.now(s->io.ctx);
    uint32_t limit=0x8000u>>slots;
    for (unsigned polls=0;polls<M64_MAX_POLLS;polls++) {
        uint32_t fifo=rd(s,FIFO_STAT);
        if (fifo==UINT32_MAX || (fifo&M64_FIFO_ERROR)) return -EIO;
        if ((fifo&0xffffu)<=limit && !idle) return 0;
        if (!(fifo&0xffffu) && idle) {
            uint32_t gui=rd(s,GUI_STAT);
            if (gui==UINT32_MAX) return -EIO;
            if (!(gui&ENGINE_BUSY)) return 0;
        }
        if (s->io.now(s->io.ctx)-start>=M64_WAIT_US) break;
    }
    s->timeouts++;
    return -ETIMEDOUT;
}
static int fault(struct m64_engine *s, int e)
{
    m64_quarantine(s,e==-ETIMEDOUT ? "engine_timeout" : "engine_fault");
    return e;
}

#include "registers3d.h"
/* After the DRI module ran: the DDX restores its own 2D context
 * (m64_port_dri_sync: upstream ATIMach64Sync's NeedDRISync branch, with the
 * NewHW register images, BUS_CNTL included). bus_cntl is the value the
 * owner recorded at attach; the DDX's NewHW.bus_cntl is authoritative. */
int m64_dri_restore(struct m64_engine *s,uint32_t bus_cntl)
{
    (void)bus_cntl;
    if (!s || !s->touched || s->quarantined || !s->dri_sync) return -EIO;
    int e=wait_ready(s,16,true);
    if (e) return fault(s,e);
    e=s->dri_sync(s);
    if (e) return fault(s,e);
    s->dri_restores++;
    s->cpu_safe=true;
    drain(s);
    return 0;
}
/* fx-gpuhist round 24: one source rectangle per destination rectangle, the
 * scanout's destination context (DST_OFF_PITCH of the DDX). The register
 * form is the one Linux v6.1 mach64_state.c mach64_dma_dispatch_swap writes
 * per cliprect (SRC_Y_X and DST_Y_X as x << 16 | y) and X.Org
 * xf86-video-mach64 6.9.7 atimach64exa.c Mach64Copy (SRC_Y_X SetWord(x, 1) |
 * SetWord(y, 0)). The whole-surface present is the single rectangle at 0,0. */
static int blit_rects(struct m64_engine *s,uint32_t offset,uint32_t pitch,const uint32_t (*rect)[6],unsigned count)
{
    if (!s->active || s->quarantined || !s->dri_sync) return -EIO;
    if (s->fb.bpp==24) return -EOPNOTSUPP; /* fx-e500vid: no 3D present at 24 bpp (unrotated blit) */
    if (!pitch || (pitch&7u) || (offset&7u) || pitch/8u>1023) return -EOPNOTSUPP;
    for (unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        if (!r[4] || !r[5] || r[4]>pitch || r[0]>pitch-r[4] || r[2]>s->fb.width || r[4]>s->fb.width-r[2] ||
            r[3]>s->fb.height || r[5]>s->fb.height-r[3] || r[0]>0x7fffu || r[1]>0x7fffu) return -EOPNOTSUPP;
    }
    drain(s);
    int e=wait_ready(s,9,false);
    if (e) return fault(s,e);
    wr(s,SRC_OFF_PITCH,((pitch/8u)<<22)|(offset>>3));
    wr(s,DP_SRC,FRGD_SRC_BLIT);
    wr(s,DP_MIX,MIX_SRC<<16);
    wr(s,DST_CNTL,DST_X_LEFT_TO_RIGHT|DST_Y_TOP_TO_BOTTOM|DST_LAST_PEL);
    for (unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        if (i) { e=wait_ready(s,4,false); if (e) return fault(s,e); }
        wr(s,SRC_Y_X,(r[0]<<16)|r[1]);
        wr(s,SRC_HEIGHT1_WIDTH1,(r[4]<<16)|r[5]);
        wr(s,DST_Y_X,(r[2]<<16)|r[3]);
        s->cpu_safe=false;
        wr(s,DST_HEIGHT_WIDTH,(r[4]<<16)|r[5]);
        s->commands++;
    }
    /* The blit used the scanout's destination context; the DDX restores
     * every register it caches or relies on, then proves the engine idle. */
    e=wait_ready(s,16,true);
    if (e) return fault(s,e);
    e=s->dri_sync(s);
    if (e) return fault(s,e);
    s->cpu_safe=true;
    drain(s);
    return 0;
}
int m64_present_offscreen(struct m64_engine *s,uint32_t offset,uint32_t pitch,uint32_t width,uint32_t height)
{
    if (!s->active || s->quarantined || !s->dri_sync) return -EIO;
    if (!width || !height || width>s->fb.width || height>s->fb.height || pitch<width) return -EOPNOTSUPP;
    const uint32_t rect[1][6]={{0,0,0,0,width,height}};
    return blit_rects(s,offset,pitch,rect,1);
}
int m64_present_rects(struct m64_engine *s,uint32_t offset,uint32_t pitch,const uint32_t (*rect)[6],unsigned count)
{
    if (!rect && count) return -EINVAL;
    return blit_rects(s,offset,pitch,rect,count);
}

/* f7-27 3D transport. Register writes go through the same GUI FIFO as the
 * 2D path (X.Org atimach64render.c:724-741 and :775-790 program the setup
 * engine with outf after ATIMach64WaitForFIFO). The DRM's MMIO pseudo-DMA
 * path waits for FIFO room before each group of at most 16 writes
 * (FreeBSD 8.4 mach64_dma.c:1324-1341). No sliced pause: the presenter is
 * retained across a 3D window, and one deadline/read budget covers it. */
static const uint16_t writable3d[]={
    M64_DST_OFF_PITCH,M64_DST_Y_X,M64_DST_HEIGHT_WIDTH,M64_DST_CNTL,
    M64_Z_OFF_PITCH,M64_Z_CNTL,M64_ALPHA_TST_CNTL,
    M64_SRC_OFF_PITCH,M64_SRC_Y_X,M64_SRC_HEIGHT1_WIDTH1,M64_SCALE_3D_CNTL,
    M64_SC_LEFT_RIGHT,M64_SC_TOP_BOTTOM,M64_DP_FRGD_CLR,M64_DP_WRITE_MASK,
    M64_DP_PIX_WIDTH,M64_DP_MIX,M64_DP_SRC,M64_CLR_CMP_CNTL,
    M64_TEX_SIZE_PITCH,M64_TEX_CNTL,M64_SECONDARY_TEX_OFF,
    M64_ONE_OVER_AREA,M64_SETUP_CNTL
};
static const uint16_t readable3d[]={
    M64_FIFO_STAT,M64_GUI_STAT,M64_BUS_CNTL,M64_CONFIG_CHIP_ID,M64_CONFIG_CHIP_ID_LOW,
    M64_DST_OFF_PITCH,M64_DST_CNTL,M64_SRC_OFF_PITCH,M64_SCALE_3D_CNTL,
    M64_SC_LEFT,M64_SC_RIGHT,M64_SC_TOP,M64_SC_BOTTOM,M64_DP_FRGD_CLR,
    M64_DP_WRITE_MASK,M64_DP_PIX_WIDTH,M64_DP_MIX,M64_DP_SRC,M64_CLR_CMP_CNTL,
    M64_TEX_SIZE_PITCH,M64_TEX_CNTL
};
bool m64_render3d_writable(unsigned reg)
{
    if (reg&3u) return false;
    /* Vertex 1..3 S,T,W,SPEC_ARGB,Z,ARGB,X_Y: the DRM's verified setup
     * range (FreeBSD 8.4 mach64_state.c:521-526), plus the secondaries. */
    for (unsigned v=0;v<3;v++) {
        unsigned first=M64_VERTEX_1_S+v*M64_VERTEX_STRIDE;
        if (reg>=first && reg<=first+0x18u) return true;
    }
    if ((reg>=M64_VERTEX_3_SECONDARY && reg<=M64_VERTEX_3_SECONDARY+8u) ||
        (reg>=M64_VERTEX_1_SECONDARY && reg<=M64_VERTEX_2_SECONDARY+8u)) return true;
    if (reg>=M64_TEX_0_OFF && reg<=M64_TEX_0_OFF+40u) return true;
    for (unsigned i=0;i<ARRAY_SIZE(writable3d);i++) if (writable3d[i]==reg) return true;
    return false;
}
bool m64_render3d_readable(unsigned reg)
{
    if (reg&3u) return false;
    if (reg>=M64_TEX_0_OFF && reg<=M64_TEX_0_OFF+40u) return true;
    for (unsigned i=0;i<ARRAY_SIZE(readable3d);i++) if (readable3d[i]==reg) return true;
    return false;
}
static int wait3d(struct m64_engine *s,unsigned slots,bool idle,struct m64_budget *b)
{
    uint32_t limit=0x8000u>>slots;
    for (;;) {
        if (b->reads>=M64_3D_READ_LIMIT) { s->reason="render3d_poll_limit"; return -ETIMEDOUT; }
        if (s->io.now(s->io.ctx)-b->start>=M64_3D_WINDOW_US) { s->reason="render3d_deadline"; return -ETIMEDOUT; }
        b->reads++;
        uint32_t fifo=rd(s,FIFO_STAT);
        if (fifo==UINT32_MAX || (fifo&M64_FIFO_ERROR)) { s->reason="render3d_fifo"; return -EIO; }
        if (!idle && (fifo&0xffffu)<=limit) return 0;
        if (idle && !(fifo&0xffffu)) {
            if (b->reads>=M64_3D_READ_LIMIT) { s->reason="render3d_poll_limit"; return -ETIMEDOUT; }
            b->reads++;
            uint32_t gui=rd(s,GUI_STAT);
            if (gui==UINT32_MAX) { s->reason="render3d_dead_mmio"; return -EIO; }
            if (!(gui&ENGINE_BUSY)) return 0;
        }
    }
}
int m64_render3d_write(struct m64_engine *s,const struct m64_write *w,unsigned n,struct m64_budget *b)
{
    if (!s || !w || !b || !n || n>M64_3D_WRITE_LIMIT) return -EINVAL;
    for (unsigned i=0;i<n;i++) if (!m64_render3d_writable(w[i].reg)) return -EINVAL;
    if (!s->active || s->quarantined || !s->render3d_qualified) return -EIO;
    while (n) {
        unsigned group=n<16 ? n : 16;
        int e=wait3d(s,group,false,b);
        if (e) return e;
        s->cpu_safe=false; s->touched=true;
        for (unsigned i=0;i<group;i++) wr(s,w[i].reg,w[i].value);
        s->render3d_writes+=group; w+=group; n-=group;
    }
    return 0;
}
int m64_render3d_idle(struct m64_engine *s,struct m64_budget *b)
{
    if (!s || !b) return -EINVAL;
    drain(s);
    int e=wait3d(s,16,true,b);
    if (!e) { drain(s); s->cpu_safe=true; }
    return e;
}
int m64_render3d_read(struct m64_engine *s,unsigned reg,uint32_t *out)
{
    if (!s || !out || !m64_render3d_readable(reg)) return -EINVAL;
    *out=rd(s,reg);
    /* All-ones status or identity proves a dead/unclaimed window. State
     * registers can hold all-ones legitimately (2D DP_WRITE_MASK). */
    bool status=reg==M64_FIFO_STAT || reg==M64_GUI_STAT || reg==M64_BUS_CNTL ||
        reg==M64_CONFIG_CHIP_ID || reg==M64_CONFIG_CHIP_ID_LOW;
    return status && *out==UINT32_MAX ? -EIO : 0;
}
