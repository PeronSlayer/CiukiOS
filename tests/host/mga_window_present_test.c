/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 24 (lead decision 4): the MGA owner's window present at
 * register level, through the real kernel table (matrox/mesa_owner.c
 * present_window) and the real 2D/3D owner (matrox3d.c
 * matrox3d_mesa_present_rects, engine.c). The model executes the BITBLT the
 * owner programs (Linux v6.1 mga_state.c mga_dma_dispatch_swap's per-cliprect
 * AR0/AR3/FXBNDRY/YDSTLEN form: linear source from SRCORG + AR3 with AR5 per
 * line, destination YDSTLEN y and FXBNDRY x on DSTORG/PITCH, inside the
 * CXBNDRY/YTOP/YBOT clipper) on a VRAM array at 16 bpp and compares every
 * screen pixel. The shared admission (drm.c drm_window_boxes_check) and the
 * box -> rectangle translation (drm_window_rects) are the real ones. */
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/cpu.h>
#include "src/kernel/drivers/video/matrox/matrox3d.h"
#include "src/kernel/drivers/video/matrox/registers.h"
#include "mga_drm.h"
/* WARP 32 KiB, the 64 KiB ring, 4 x 64 KiB buffers (mesa_owner.c DMA_BYTES). */
static unsigned char dma_ram[360448];
#undef P2V
#define P2V(p) ((void *)(dma_ram+((uint32_t)(p)-0x1000000u)))
#include "src/kernel/drivers/video/matrox/mesa_owner.c"

#define SCREEN_W 1024u
#define SCREEN_H 768u
#define PLANE_W 640u
#define PLANE_H 480u
void klog(const char *fmt,...) { (void)fmt; }
static struct pci_func owner_pci={.irq_pin=1};
const struct pci_func *display_driver_owner(void) { return &owner_pci; }
static int k_attach(void *c,unsigned s,unsigned irq) { (void)c;(void)s;(void)irq;return 0; }
static int k_detach(void *c,unsigned s,unsigned irq) { (void)c;(void)s;(void)irq;return 0; }
static uint64_t k_now(void *c) { (void)c;return 0; }
static uint32_t k_lock(void *c) { (void)c;return 0; }
static void k_unlock(void *c,uint32_t f) { (void)c;(void)f; }
static int k_wait(void *c,unsigned s,unsigned q,const volatile uint32_t *w,uint32_t seen,uint32_t ms) { (void)c;(void)s;(void)q;(void)w;(void)seen;(void)ms;return 0; }
static void k_wake(void *c,unsigned s,unsigned q) { (void)c;(void)s;(void)q; }
const struct dri1_platform dri1_kernel_platform={NULL,k_attach,k_detach,k_now,k_lock,k_unlock,k_wait,k_wake};
/* No proven interrupt route: the irq-free path. */
int dri1_kernel_claim(unsigned slot,const struct pci_func *p,const char *owner) { (void)slot;(void)p;(void)owner;return -19; }
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { (void)slot;(void)d;return 0; }
int dri1_kernel_release(unsigned slot) { (void)slot;return 0; }
static struct {
    uint32_t reg[0x4000/4];
    uint16_t *vram;   /* 16 MiB as 16-bit pixels */
    uint64_t time;
    unsigned pages,pins,locks,writes,blits,hang_after;
    bool master,hung;
} gpu;
static void *host_alloc(void *ctx,size_t bytes) { (void)ctx;return calloc(1,bytes); }
static void host_free(void *ctx,void *p) { (void)ctx;free(p); }
uint32_t pmm_alloc_contig(uint32_t pages) { assert(pages==88 && !gpu.pages);gpu.pages=pages;return 0x1000000; }
void pmm_free(uint32_t physical) { assert(physical>=0x1000000 && gpu.pages);gpu.pages--; }
int mm_pin(struct mm_pin *p) { p->ticket=1;gpu.pins++;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { (void)generation;p->ticket=0;gpu.pins--;return 0; }
bool mm_pin_valid(const struct mm_pin *p,uint32_t generation) { (void)generation;return p->ticket && gpu.pins; }
void kpreempt_point(void) {}
int matrox_dma_master(struct matrox_engine *engine,bool enable,uint16_t *command) {
    (void)engine;*command=enable?3:0;gpu.master=enable;return 0;
}
/* BITBLT at 16 bpp, left to right, top to bottom (DWGCTL SGNZERO): row j of
 * the source starts at SRCORG/2 + AR3 + j*AR5, its last pixel is AR0 + j*AR5;
 * the destination row YDST + j from FXBNDRY left to right on DSTORG with
 * PITCH, each pixel written only inside the clipper. */
static void blit(uint32_t ydstlen)
{
    uint32_t dwg=gpu.reg[M_DWGCTL/4];
    assert((dwg&15u)==M_DWG_BITBLT && (dwg&M_DWG_SGNZERO) && (dwg&M_DWG_SHIFTZERO) && (dwg&M_DWG_BFCOL) && (dwg&0x000f0000u)==0x000c0000u);
    assert(gpu.reg[M_PLNWT/4]==UINT32_MAX && !gpu.reg[M_DSTORG/4] && !gpu.reg[M_YDSTORG/4]);
    assert((gpu.reg[M_MACCESS/4]&3u)==1u);   /* 16 bpp */
    uint32_t src=gpu.reg[M_SRCORG/4],ar0=gpu.reg[M_AR0/4],ar3=gpu.reg[M_AR3/4],ar5=gpu.reg[M3D_AR5/4];
    uint32_t pitch=gpu.reg[M_PITCH/4],fx=gpu.reg[M_FXBNDRY/4],cx=gpu.reg[M_CXBNDRY/4];
    uint32_t left=fx&0xffffu,right=fx>>16,y=ydstlen>>16,h=ydstlen&0xffffu;
    assert(!(src&1u) && right>=left && ar0>=ar3 && ar0-ar3==right-left);
    for(uint32_t j=0;j<h;j++) for(uint32_t i=0;i<=right-left;i++) {
        uint32_t x=left+i,linear=(y+j)*pitch+x;
        if(x<(cx&0xffffu) || x>(cx>>16) || (y+j)*pitch<gpu.reg[M_YTOP/4] || (y+j)*pitch>gpu.reg[M_YBOT/4]) continue;
        uint32_t from=src/2+ar3+j*ar5+i;
        assert(from<0x800000u && linear<SCREEN_W*SCREEN_H);
        gpu.vram[linear]=gpu.vram[from];
    }
    gpu.blits++;
}
/* fx-gpuhist round 26: the engine stays busy for busy_left status reads; at each one the screen must still be untouched
 * (the CPU read of the plane and the screen stores come after the owner's idle wait). */
static unsigned busy_left,busy_polls,dirty_while_busy;
static void busy_poll(void)
{
    busy_left--;busy_polls++;
    for(uint32_t i=0;i<SCREEN_W*SCREEN_H;i++) if(gpu.vram[i]!=0xaaaau) dirty_while_busy++;
}
static uint32_t read32(void *ctx,unsigned reg) {
    assert(ctx==&gpu && reg<0x4000 && !(reg&3));
    if(reg==M_FIFOSTATUS) return gpu.hung?0:M_FIFO_EMPTY|16;   /* hung: no free entry, never idle */
    if(reg==M_STATUS && busy_left) { busy_poll();return M_BUSY|0x20000u; }
    if(reg==M_STATUS) return gpu.hung?M_BUSY|0x20000u:0x20000u;
    return gpu.reg[reg/4];
}
static void write32(void *ctx,unsigned reg,uint32_t value) {
    assert(ctx==&gpu && reg<0x4000 && !(reg&3) && gpu.locks==1);
    gpu.writes++;
    if(reg&M_EXEC) {
        assert(reg==(M_YDSTLEN|M_EXEC) && !gpu.hung);
        blit(value);
        if(gpu.hang_after && gpu.blits==gpu.hang_after) gpu.hung=true;   /* the engine stops answering */
        return;
    }
    gpu.reg[reg/4]=value;
}
static uint8_t read8(void *ctx,unsigned reg) { (void)ctx;(void)reg;return 0; }
static void write8(void *ctx,unsigned reg,uint8_t value) { (void)ctx;(void)reg;(void)value; }
static uint64_t now(void *ctx) { (void)ctx;return gpu.time+=7; }
static void drain(void *ctx) { (void)ctx; }
static int enter_memory(void *ctx,uint32_t generation) { assert(ctx==&gpu && generation==7 && !gpu.locks);gpu.locks++;return 0; }
static void leave_memory(void *ctx) { assert(ctx==&gpu && gpu.locks==1);gpu.locks--; }
static void park_memory(void *ctx) { (void)ctx;assert(0); }
static int resume_memory(void *ctx,uint32_t generation) { (void)ctx;(void)generation;return -5; }
static uint32_t read_memory(void *ctx,uint32_t at,unsigned n) { assert(ctx==&gpu && at+n<=0x1000000);uint32_t v=0;memcpy(&v,(uint8_t *)gpu.vram+at,n);return v; }
static void write_memory(void *ctx,uint32_t at,uint32_t v,unsigned n) { assert(ctx==&gpu && gpu.locks && at+n<=0x1000000);memcpy((uint8_t *)gpu.vram+at,&v,n); }
static uint16_t pattern(uint32_t x,uint32_t y,uint32_t salt) { return (uint16_t)(x*7u+y*13u+salt); }
/* The screen grey, the client's planes (pitch 640 pixels) with distinct patterns. */
static void fill(const struct mga_mesa_config *c)
{
    for(uint32_t i=0;i<SCREEN_W*SCREEN_H;i++) gpu.vram[i]=0xaaaau;
    for(uint32_t y=0;y<PLANE_H;y++) for(uint32_t x=0;x<PLANE_W;x++) {
        gpu.vram[c->front/2+y*(c->color_pitch/2)+x]=pattern(x,y,1);
        gpu.vram[c->back/2+y*(c->color_pitch/2)+x]=pattern(x,y,5);
    }
    gpu.writes=gpu.blits=0;
}

static int inside(const struct render3d_window *w,uint32_t x,uint32_t y)
{
    for(unsigned i=0;i<w->count;i++)
        if((int32_t)x>=w->box[i].x1 && (int32_t)x<w->box[i].x2 && (int32_t)y>=w->box[i].y1 && (int32_t)y<w->box[i].y2) return 1;
    return 0;
}
static void screen_is(const struct render3d_window *w,uint32_t salt)
{
    for(uint32_t y=0;y<SCREEN_H;y++) for(uint32_t x=0;x<SCREEN_W;x++)
        assert(gpu.vram[y*SCREEN_W+x]==(inside(w,x,y)?pattern((uint32_t)((int32_t)x-w->x),(uint32_t)((int32_t)y-w->y),salt):0xaaaau));
}
static void screen_conv(const struct render3d_window *w,uint32_t salt)
{
    for(uint32_t y=0;y<SCREEN_H;y++) for(uint32_t x=0;x<SCREEN_W;x++)
        assert(gpu.vram[y*SCREEN_W+x]==(inside(w,x,y)?drm_pixel_0565_to_1555(pattern((uint32_t)((int32_t)x-w->x),(uint32_t)((int32_t)y-w->y),salt)):0xaaaau));
}
int main(void) {
    setbuf(stdout,NULL);
    gpu.vram=calloc(1,0x1000000);assert(gpu.vram);
    struct matrox_engine engine={.active=true,.cpu_safe=true,.touched=true,.pitch=SCREEN_W,.maccess=0x40000001u,
        .fb={.width=SCREEN_W,.height=SCREEN_H,.bpp=16,.pitch=SCREEN_W*2,.green_size=6},.io={&gpu,read32,write32,read8,write8,now,drain}};
    struct matrox3d_device device={.engine=&engine,.generation=7,.heap={0x200000,0x800000},.g400=true,
        .qualified=true,.fullsize_qualified=true,.mode_width=SCREEN_W,.mode_height=SCREEN_H,
        .memory={&gpu,read_memory,write_memory,enter_memory,leave_memory,park_memory,resume_memory}};
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    s->device=&device;s->backend=matrox3d_backend();s->host=(struct render3d_host){.alloc=host_alloc,.free=host_free};
    s->generation=7;s->heap_first=device.heap.first;s->heap_end=0x800000;
    struct ciuki_w32_render3d_args request={.kind=CIUKI_DRM_OPEN,.width=PLANE_W,.height=PLANE_H,.format=16,.levels=16};
    struct ciuki_drm_info info;void *client=NULL;
    assert(matrox_mesa_drm_driver.present_window);
    assert(!matrox_mesa_drm_driver.open(s,&request,&info,&client) && client);
    struct mga_client *m=client;
    assert(m->config.color_bits==16 && m->config.color_pitch==PLANE_W*2 && !gpu.locks);
    struct fb_device screen={.width=SCREEN_W,.height=SCREEN_H,.bpp=16,.pitch=SCREEN_W*2,.green_size=6,.generation=7};

    /* A window at 100,50 whose lower right part is covered: two boxes of the front plane. */
    struct render3d_window w={.x=100,.y=50,.count=2,.flags=R3D_WINDOW_RELEASE,.box={{100,50,420,530},{420,50,740,290}}};
    fill(&m->config);
    assert(!matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w));
    assert(gpu.blits==2 && !gpu.locks && engine.cpu_safe && !engine.dma_pending && !engine.quarantined && !device.dirty && !device.lost);
    assert(gpu.reg[M_CXBNDRY/4]==0xffff0000u && gpu.reg[M_PITCH/4]==SCREEN_W && gpu.reg[M_MACCESS/4]==engine.maccess);   /* 2D state back */
    screen_is(&w,1);
    printf("mga window present: two boxes of a window at 100,50 blitted from the private front plane at their offsets "
           "(one BITBLT per box, mga_dma_dispatch_swap's form), every other screen pixel untouched, the 2D owner's state restored PASS\n");

    /* The back plane, a window partly off the top left corner: only the visible part is boxed, its source starts inside the plane. */
    struct render3d_window off={.x=-20,.y=-10,.count=1,.flags=R3D_WINDOW_RELEASE,.box={{0,0,300,200}}};
    fill(&m->config);
    assert(!matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_BACK,&off) && gpu.blits==1);
    screen_is(&off,5);
    /* The repaint of the intact front plane (R3D_WINDOW_REPAINT) is the same synchronous copy. */
    fill(&m->config);w.flags=R3D_WINDOW_REPAINT;
    assert(!matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w) && gpu.blits==2);
    screen_is(&w,1);
    printf("mga window present: the back plane of a window partly off the screen from its visible offset; the repaint of "
           "the front plane PASS\n");

    /* Refusals before any register write or claim. */
    fill(&m->config);
    struct render3d_window bad=w;
    assert(matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_DEPTH,&w)==-22);
    bad.box[1].x2=741;assert(matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22);   /* past the window */
    bad=w;bad.box[0].y1=49;assert(matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22); /* above it */
    bad=w;bad.box[0].y2=50;assert(matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22); /* empty */
    bad=w;bad.count=R3D_WINDOW_BOXES+1;assert(matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22);
    bad=w;bad.x=500;bad.count=1;bad.box[0].x1=500;bad.box[0].x2=1025;
    assert(matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22);                       /* past the screen */
    struct fb_device other=screen;other.bpp=32;other.pitch=SCREEN_W*4;
    assert(matrox_mesa_drm_driver.present_window(client,&other,CIUKI_DRM_FRONT,&w)==-13);                         /* another depth */
    other=screen;other.generation=8;
    assert(matrox_mesa_drm_driver.present_window(client,&other,CIUKI_DRM_FRONT,&w)==-13);                         /* another mode */
    /* The owner's own admission of a rectangle (the window present never reaches it with an admitted box). */
    uint32_t wide[1][6]={{600,0,0,0,100,10}};
    assert(matrox3d_mesa_present_rects(&device,&m->config,&screen,m->config.front,wide,1)==-22);
    uint32_t edge[1][6]={{0,0,1000,0,100,10}};
    assert(matrox3d_mesa_present_rects(&device,&m->config,&screen,m->config.front,edge,1)==-22);
    assert(matrox3d_mesa_present_rects(&device,&m->config,&screen,m->config.depth,edge,0)==-22);
    assert(!gpu.writes && !gpu.blits && !gpu.locks && !device.lost && !engine.quarantined);
    /* No box: the engine's idle proof alone, nothing drawn, no register written. */
    bad=w;bad.count=0;
    assert(!matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad) && !gpu.blits && !gpu.writes && engine.cpu_safe);
    printf("mga window present: another plane, boxes past the window or the screen, empty or too many, another depth or "
           "mode refused before any claim or register write; unaddressable rectangles refused by the owner; no box is the "
           "idle proof alone PASS\n");

    /* The full-screen present is the single rectangle at 0,0 (register values of before). */
    fill(&m->config);
    struct fb_device mode=screen;
    assert(!matrox_mesa_drm_driver.present(client,&mode) && gpu.blits==1);
    for(uint32_t y=0;y<SCREEN_H;y++) for(uint32_t x=0;x<SCREEN_W;x++)
        assert(gpu.vram[y*SCREEN_W+x]==(x<PLANE_W && y<PLANE_H?pattern(x,y,1):0xaaaau));
    printf("mga full-screen present: one BITBLT of the whole front plane to the top left (unchanged) PASS\n");


    /* fx-gpuhist round 26 (lead decision 2): a 5:5:5 desktop gets the converted frame from the family's own copy. */
    {
        struct fb_device x555=screen;
        x555.red_size=x555.blue_size=x555.green_size=5;x555.red_pos=10;x555.green_pos=5;x555.mapped=(uint8_t *)gpu.vram;x555.size=SCREEN_W*SCREEN_H*2;
        assert(matrox3d_mesa_convert_mode(&m->config,&x555)==DRM_CONVERT_0565_TO_1555 && !matrox3d_mesa_convert_mode(&m->config,&screen));
        for(unsigned bpp=16;bpp>=15;bpp--) {
            x555.bpp=bpp;
            for(unsigned plane=1;plane<=2;plane++) {
                fill(&m->config);busy_left=3;busy_polls=dirty_while_busy=0;
                assert(!matrox_mesa_drm_driver.present_window(client,&x555,plane==1?CIUKI_DRM_FRONT:CIUKI_DRM_BACK,&w));
                assert(busy_polls==3 && !dirty_while_busy && !gpu.blits && !gpu.writes && !gpu.locks && !device.lost && engine.cpu_safe);
                screen_conv(&w,plane==1?1:5);
            }
            fill(&m->config);
            assert(!matrox_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_BACK,&off) && !gpu.blits && !gpu.writes);
            screen_conv(&off,5);
            fill(&m->config);w.flags=R3D_WINDOW_REPAINT;
            assert(!matrox_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_FRONT,&w) && !gpu.blits && !gpu.writes);
            screen_conv(&w,1);
            struct render3d_window whole={.x=0,.y=0,.count=1,.box={{0,0,PLANE_W,PLANE_H}}};
            fill(&m->config);busy_left=2;busy_polls=dirty_while_busy=0;
            assert(!matrox_mesa_drm_driver.present(client,&x555) && busy_polls==2 && !dirty_while_busy && !gpu.blits && !gpu.writes);
            screen_conv(&whole,1);
            for(unsigned plane=1;plane<=2;plane++) {
                fill(&m->config);
                assert(!matrox_mesa_drm_driver.present_plane(client,&x555,plane==1?CIUKI_DRM_FRONT:CIUKI_DRM_BACK) && !gpu.blits && !gpu.writes);
                screen_conv(&whole,plane==1?1:5);
            }
            for(uint32_t y=0;y<PLANE_H;y+=11) for(uint32_t x=0;x<PLANE_W;x+=3)
                assert(gpu.vram[m->config.front/2+y*(m->config.color_pitch/2)+x]==pattern(x,y,1));   /* the plane is only read */
        }
        /* a 32-bit or odd-layout desktop is not a conversion */
        struct fb_device odd=x555;odd.red_pos=9;
        assert(matrox_mesa_drm_driver.present_window(client,&odd,CIUKI_DRM_FRONT,&w)==-13 && !gpu.writes);
        fill(&m->config);bad=w;bad.count=0;
        assert(!matrox_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_FRONT,&bad) && !gpu.blits && !gpu.writes && engine.cpu_safe);
        /* the layouts equal: the BITBLT path as before */
        fill(&m->config);
        assert(!matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w) && gpu.blits==2);
        screen_is(&w,1);
        printf("mga window present on a 5:5:5 desktop (16 and 15 bpp): the owner waits for the engine (3 busy polls, screen still "
               "untouched), then the plane is read once through the memory accessor and converted to the scanout (boxes of a "
               "window, the repaint, the whole present and present_plane; 5:6:5 -> 5:5:5, every other pixel untouched, plane "
               "unchanged), no BITBLT, no register write; a 5:6:5 desktop keeps the BITBLT PASS\n");
        /* an engine that never goes idle: the idle wait times out as the blit's would (3D lost), nothing converted */
        const struct matrox3d_device saved_device=device;const struct matrox_engine saved_engine=engine;
        fill(&m->config);gpu.hung=true;
        assert(matrox_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_FRONT,&w)==-110 && device.lost && engine.quarantined && !gpu.locks);
        for(uint32_t i=0;i<SCREEN_W*SCREEN_H;i++) assert(gpu.vram[i]==0xaaaau);
        printf("mga window present on a 5:5:5 desktop: an engine that never goes idle is the owner's fault (3D lost, engine "
               "quarantined), the screen untouched PASS\n");
        device=saved_device;engine=saved_engine;gpu.hung=false;   /* the fault's state undone for the next case */
    }

    /* An engine that stops answering after the first box: the owner's fault (device lost, the 2D engine charged). */
    fill(&m->config);gpu.hang_after=1;
    int e=matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w);
    assert(e==-110 && device.lost && engine.quarantined && !gpu.locks);
    assert(matrox_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w)<0 && gpu.blits==1);
    printf("mga window present: an engine hang during the copy is the owner's fault (3D lost, engine quarantined), later "
           "presents refused PASS\n");
    free(s);free(gpu.vram);
    return 0;
}
