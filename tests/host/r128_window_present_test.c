/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 24 (lead decision 4): the Rage 128 owner's window present
 * at packet level, through the real kernel table (rage128/mesa_owner.c
 * present_window) and the real verifier (mesa_drm.c r128_mesa_present_rects,
 * the original r128_cce_dispatch_swap's CCE_PACKET3 R128_CNTL_BITBLT_MULTI per
 * cliprect, Linux v6.1 r128_state.c). The model's transport executes the
 * submitted PM4 stream on a VRAM array (BITBLT_MULTI: source and destination
 * pitch/offset, source and destination corner, size) at 16 bpp and compares
 * every screen pixel. The shared admission (drm.c drm_window_boxes_check) and
 * translation (drm_window_rects) are the real ones; the full-screen present
 * (r128_mesa_present, the original swap) is unchanged. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/rage128/rage3d.h"
#include "src/kernel/drivers/video/rage128/mesa_drm.h"
#include "src/kernel/drivers/video/rage128/mesa_convert.h"

#define SCREEN_W 1024u
#define SCREEN_H 768u
#define PLANE_W 640u
#define PLANE_H 480u
static struct {
    uint8_t *vram;   /* 16 MiB card memory; the scanout at 0 */
    unsigned submits,blits,swaps,idles,guards,last_frames;
    uint32_t last_frame_value;   /* round 27: what the last LAST_FRAME_REG write carried */
    int converted_before_frame;  /* round 27: the screen held the converted frame when LAST_FRAME_REG was written */
    int stuck,fail_submit;
    struct r128_mesa_config config;
} gpu;
static void *allocate(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void deallocate(void *ctx,void *p) { (void)ctx;free(p); }
/* BITBLT_MULTI (GMC SRC/DST_PITCH_OFFSET_CNTL, memory source, ROP3 S): pitch/offset = pitch in 8-pixel units << 21 |
 * offset in 32-byte units; then src x<<16|y, dst x<<16|y, w<<16|h. Type-0 register writes (the swap's
 * LAST_FRAME_REG) are recorded; anything else is unexpected here. */
static uint16_t pixel(uint32_t at);
static void execute(const uint32_t *p,unsigned count)
{
    for(unsigned at=0;at<count;) {
        uint32_t header=p[at++];unsigned kind=header>>30,n=((header>>16)&0x3fffu)+1;
        if(kind==2) continue;
        assert(n<=count-at);
        if(kind==0) { assert((header&0x7ffu)*4==0x15e0u /* R128_LAST_FRAME_REG (GUI_SCRATCH_REG0) */ && n==1);gpu.last_frames++;gpu.last_frame_value=p[at];gpu.converted_before_frame=pixel(0)!=0xaaaau;at+=n;continue; }
        assert(kind==3 && (header&0xff00u)==0x9b00u && n==6);
        const uint32_t *q=p+at;
        assert((q[0]&0x7fff00ffu)==(0x72cc0000u|3u|(15u<<4)) && ((q[0]>>8)&15u)==4u);   /* RGB565 */
        uint32_t src=(q[1]&0x1fffffu)*32,dst=(q[2]&0x1fffffu)*32,sp=(q[1]>>21)*8,dp=(q[2]>>21)*8;
        uint32_t sx=q[3]>>16,sy=q[3]&65535u,dx=q[4]>>16,dy=q[4]&65535u,w=q[5]>>16,h=q[5]&65535u;
        assert(!(q[1]&0x80000000u) && !(q[2]&0x80000000u) && dst==0 && dp==SCREEN_W);
        assert(src==gpu.config.front || src==gpu.config.back);
        for(uint32_t j=0;j<h;j++) for(uint32_t i=0;i<w;i++) {
            uint64_t from=src+((uint64_t)(sy+j)*sp+sx+i)*2,to=dst+((uint64_t)(dy+j)*dp+dx+i)*2;
            assert(from+2<=0x1000000u && to+2<=SCREEN_W*SCREEN_H*2u);
            memcpy(gpu.vram+to,gpu.vram+from,2);
        }
        if(sx || sy || dx || dy || w!=PLANE_W || h!=PLANE_H) gpu.blits++;else gpu.swaps++;
        at+=n;
    }
}
static int submit(void *ctx,const uint32_t *p,unsigned n,const void *vertices,unsigned bytes)
{
    (void)ctx;(void)vertices;(void)bytes;
    if(gpu.fail_submit) return -5;
    execute(p,n);gpu.submits++;return 0;
}
/* fx-gpuhist round 26: the engine stays busy for busy_left idle polls; at each one the screen must still be untouched. */
static unsigned busy_left,busy_polls,dirty_while_busy,memory_reads;
static int idle(void *ctx)
{
    (void)ctx;gpu.idles++;
    while(busy_left) {
        busy_left--;busy_polls++;
        for(uint32_t i=0;i<SCREEN_W*SCREEN_H;i++) { uint16_t v;memcpy(&v,gpu.vram+i*2,2);if(v!=0xaaaau)dirty_while_busy++; }
    }
    return gpu.stuck?-5:0;
}
/* mesa_platform.c memory(): the bounded CPU accessor of the heap, waiting for the engine before every access. */
static int memory(void *ctx,uint32_t at,void *data,uint32_t bytes,int write)
{
    if(at<0x200000 || (uint64_t)at+bytes>0x1000000) return -22;
    int e=idle(ctx);if(e) return e;
    memory_reads++;
    if(write) memcpy(gpu.vram+at,data,bytes);else memcpy(data,gpu.vram+at,bytes);
    return 0;
}
static int initialize(void *ctx,const struct r128_mesa_config *c) { (void)ctx;gpu.config=*c;return 0; }
static int guards(void *ctx,const struct r128_mesa_config *c) { (void)ctx;(void)c;gpu.guards++;return 0; }
static int transfer(void *ctx,const struct r128_mesa_config *c,uint32_t plane,uint32_t at,void *data,uint32_t bytes,int write)
{ (void)ctx;(void)c;(void)plane;(void)at;(void)data;(void)bytes;(void)write;return -95; }
/* mesa_platform.c scanout: the leased mode's generation and format, the scanout at card offset 0. */
static int scanout(void *ctx,const struct r128_mesa_config *c,const struct fb_device *fb,uint32_t *at,uint32_t *pitch)
{
    (void)ctx;if(fb->generation!=7 || (fb->bpp!=c->color_bits && !r128_mesa_convert_mode(c,fb)) || fb->width<c->width || fb->height<c->height) return -13;
    *at=0;*pitch=fb->pitch;return 0;
}
static bool qualified(void *device,uint32_t generation)
{ struct r1283d_device *d=device;return d->mesa_owner->ready && d->mesa_owner->generation==generation; }
static uint16_t pattern(uint32_t x,uint32_t y,uint32_t salt) { return (uint16_t)(x*7u+y*13u+salt); }
static uint16_t pixel(uint32_t at) { uint16_t v;memcpy(&v,gpu.vram+at,2);return v; }
static void fill(void)
{
    const struct r128_mesa_config *c=&gpu.config;
    for(uint32_t i=0;i<SCREEN_W*SCREEN_H;i++) { uint16_t v=0xaaaau;memcpy(gpu.vram+i*2,&v,2); }
    for(uint32_t y=0;y<PLANE_H;y++) for(uint32_t x=0;x<PLANE_W;x++) {
        uint16_t f=pattern(x,y,1),b=pattern(x,y,5);
        memcpy(gpu.vram+c->front+y*c->color_pitch+x*2,&f,2);memcpy(gpu.vram+c->back+y*c->color_pitch+x*2,&b,2);
    }
    gpu.submits=gpu.blits=gpu.swaps=gpu.idles=gpu.last_frames=0;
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
        assert(pixel((y*SCREEN_W+x)*2)==(inside(w,x,y)?pattern((uint32_t)((int32_t)x-w->x),(uint32_t)((int32_t)y-w->y),salt):0xaaaau));
}
static void screen_converted(const struct render3d_window *w,uint32_t salt)
{
    for(uint32_t y=0;y<SCREEN_H;y++) for(uint32_t x=0;x<SCREEN_W;x++)
        assert(pixel((y*SCREEN_W+x)*2)==(inside(w,x,y)?drm_pixel_0565_to_1555(pattern((uint32_t)((int32_t)x-w->x),(uint32_t)((int32_t)y-w->y),salt)):0xaaaau));
}
int main(void)
{
    setbuf(stdout,NULL);
    gpu.vram=calloc(1,0x1000000);assert(gpu.vram);
    struct r128_mesa_owner o={.transport={.ctx=&gpu,.submit=submit,.idle=idle,.memory=memory},.chipset=0x5046,.generation=7,.ready=1,
        .initialize=initialize,.guards=guards,.transfer=transfer,.scanout=scanout};
    struct r1283d_device d={.mesa_owner=&o};
    const struct render3d_backend backend={.drm=&r128_mesa_drm_driver,.qualified=qualified};
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    s->backend=&backend;s->device=&d;s->generation=7;s->admission=true;s->heap_first=0x200000;s->heap_end=0x1000000;
    s->host=(struct render3d_host){.ctx=&gpu,.alloc=allocate,.free=deallocate};
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_OPEN,.width=PLANE_W,.height=PLANE_H,.format=16,.levels=16};
    struct ciuki_drm_info info;void *client=NULL;
    assert(r128_mesa_drm_driver.present_window);
    assert(!r128_mesa_drm_driver.open(s,&a,&info,&client) && client && gpu.config.color_bits==16 && gpu.config.color_pitch==PLANE_W*2);
    struct fb_device screen={.width=SCREEN_W,.height=SCREEN_H,.bpp=16,.pitch=SCREEN_W*2,.green_size=6,.generation=7};

    /* A window at 100,50 whose lower right part is covered: two boxes of the front plane. */
    struct render3d_window w={.x=100,.y=50,.count=2,.flags=R3D_WINDOW_RELEASE,.box={{100,50,420,530},{420,50,740,290}}};
    fill();
    assert(!r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w));
    assert(gpu.submits==1 && gpu.blits==2 && !gpu.last_frames && gpu.idles==1 && !s->quarantined);
    screen_is(&w,1);
    printf("r128 window present: two boxes of a window at 100,50 copied from the private front plane at their offsets "
           "(one original-swap BITBLT_MULTI per box in one submission), every other screen pixel untouched PASS\n");

    /* The back plane, a window partly off the top left corner: its source starts inside the plane. */
    struct render3d_window off={.x=-20,.y=-10,.count=1,.flags=R3D_WINDOW_RELEASE,.box={{0,0,300,200}}};
    fill();
    assert(!r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_BACK,&off) && gpu.blits==1);
    screen_is(&off,5);
    fill();w.flags=R3D_WINDOW_REPAINT;
    assert(!r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w) && gpu.blits==2);
    screen_is(&w,1);
    printf("r128 window present: the back plane of a window partly off the screen from its visible offset; the repaint "
           "of the front plane PASS\n");

    /* Refusals before any submission, no quarantine. */
    fill();
    struct render3d_window bad=w;
    assert(r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_DEPTH,&w)==-22);
    bad.box[1].x2=741;assert(r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22);
    bad=w;bad.box[0].x1=99;assert(r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22);
    bad=w;bad.box[0].y2=50;assert(r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22);
    bad=w;bad.count=R3D_WINDOW_BOXES+1;assert(r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22);
    bad=w;bad.x=500;bad.count=1;bad.box[0].x1=500;bad.box[0].x2=1025;
    assert(r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad)==-22);
    struct fb_device other=screen;other.bpp=32;other.pitch=SCREEN_W*4;
    assert(r128_mesa_drm_driver.present_window(client,&other,CIUKI_DRM_FRONT,&w)==-13);
    other=screen;other.generation=8;
    assert(r128_mesa_drm_driver.present_window(client,&other,CIUKI_DRM_FRONT,&w)==-13);
    assert(!gpu.submits && !gpu.idles && !s->quarantined);
    /* The verifier's own admission (never reached with an admitted box). */
    const struct r128_mesa_host host={.ctx=&gpu,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle};
    struct r128_mesa *verifier=r128_mesa_create(&host,&gpu.config);assert(verifier);
    uint32_t wide[1][6]={{600,0,0,0,100,10}},edge[1][6]={{0,0,1000,0,100,10}},rect[1][6]={{0,0,0,0,10,10}};
    assert(r128_mesa_present_rects(verifier,0,SCREEN_W*2,gpu.config.front,wide,1)==-22);
    assert(r128_mesa_present_rects(verifier,0,SCREEN_W*2,gpu.config.front,edge,1)==-22);
    assert(r128_mesa_present_rects(verifier,0,SCREEN_W*2,gpu.config.depth,rect,1)==-22);
    assert(r128_mesa_present_rects(verifier,16,SCREEN_W*2,gpu.config.front,rect,1)==-22);
    assert(r128_mesa_present_rects(verifier,0,SCREEN_W*2+2,gpu.config.front,rect,1)==-22);
    assert(!gpu.submits);r128_mesa_destroy(verifier);
    /* No box: the idle proof alone. */
    bad=w;bad.count=0;
    assert(!r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&bad) && !gpu.submits && gpu.idles==1 && !s->quarantined);
    printf("r128 window present: another plane, boxes past the window or the screen, empty or too many, another depth or "
           "mode refused before any submission without quarantine; unaddressable rectangles refused by the verifier; no box "
           "is the idle proof alone PASS\n");

    /* The full-screen present is the original swap, unchanged: the whole plane to the top left, LAST_FRAME_REG. */
    fill();
    assert(!r128_mesa_drm_driver.present(client,&screen) && gpu.swaps==1 && !gpu.blits && gpu.last_frames==1);
    const uint32_t blit_frame=gpu.last_frame_value;   /* round 27: the value the converting present must write too */
    for(uint32_t y=0;y<SCREEN_H;y++) for(uint32_t x=0;x<SCREEN_W;x++)
        assert(pixel((y*SCREEN_W+x)*2)==(x<PLANE_W && y<PLANE_H?pattern(x,y,1):0xaaaau));
    printf("r128 full-screen present: the original r128_cce_dispatch_swap of the whole front plane (unchanged) PASS\n");


    /* fx-gpuhist round 26 (lead decision 2): a 5:5:5 desktop gets the converted frame from the family's own copy. */
    {
        struct fb_device x555=screen;
        x555.red_size=x555.green_size=x555.blue_size=5;x555.red_pos=10;x555.green_pos=5;x555.mapped=gpu.vram;x555.size=SCREEN_W*SCREEN_H*2;
        assert(r128_mesa_convert_mode(&gpu.config,&x555)==DRM_CONVERT_0565_TO_1555 && !r128_mesa_convert_mode(&gpu.config,&screen));
        for(unsigned bpp=16;bpp>=15;bpp--) {
            x555.bpp=bpp;
            for(unsigned plane=1;plane<=2;plane++) {
                fill();busy_left=3;busy_polls=dirty_while_busy=memory_reads=0;
                assert(!r128_mesa_drm_driver.present_window(client,&x555,plane==1?CIUKI_DRM_FRONT:CIUKI_DRM_BACK,&w));
                assert(busy_polls==3 && !dirty_while_busy && memory_reads>=480+240);   /* waited before the first screen store; plane read */
                assert(gpu.idles==memory_reads+1);   /* the section's own idle proof, then the accessor's wait before every read */
                assert(!gpu.submits && !gpu.blits && !gpu.swaps && !gpu.last_frames && !s->quarantined);   /* no packet at all */
                screen_converted(&w,plane==1?1:5);
            }
            fill();
            assert(!r128_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_BACK,&off) && !gpu.submits);
            screen_converted(&off,5);
            fill();w.flags=R3D_WINDOW_REPAINT;
            assert(!r128_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_FRONT,&w) && !gpu.submits);
            screen_converted(&w,1);
            struct render3d_window whole={.x=0,.y=0,.count=1,.box={{0,0,PLANE_W,PLANE_H}}};
            fill();busy_left=2;busy_polls=dirty_while_busy=memory_reads=0;
            /* round 27 (lead decision 3): no copy packet, but the swap's LAST_FRAME_REG write, after the converted frame is on the
             * screen, with the value the BLIT path's original swap writes (clients throttle on it) */
            assert(!r128_mesa_drm_driver.present(client,&x555) && busy_polls==2 && !dirty_while_busy && gpu.submits==1 && !gpu.swaps &&
                   !gpu.blits && gpu.last_frames==1 && gpu.last_frame_value==blit_frame && gpu.converted_before_frame);
            assert(gpu.idles==memory_reads+1 && memory_reads>=480);   /* the section's idle proof, then the accessor's wait before every read */
            screen_converted(&whole,1);
            for(uint32_t y=0;y<PLANE_H;y+=11) for(uint32_t x=0;x<PLANE_W;x+=3) {
                uint16_t v;memcpy(&v,gpu.vram+gpu.config.front+y*gpu.config.color_pitch+x*2,2);assert(v==pattern(x,y,1));   /* only read */
            }
        }
        /* no box: the idle proof alone, nothing read */
        fill();bad=w;bad.count=0;memory_reads=0;
        assert(!r128_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_FRONT,&bad) && !gpu.submits && !memory_reads && gpu.idles==1);
        /* an owner without the CPU accessor, or a desktop without a linear mapping: refused before any access, no quarantine */
        int (*saved)(void *,uint32_t,void *,uint32_t,int)=o.transport.memory;o.transport.memory=NULL;fill();
        assert(r128_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_FRONT,&w)==-95 && !gpu.idles && !s->quarantined);
        o.transport.memory=saved;
        struct fb_device unmapped=x555;unmapped.mapped=NULL;
        assert(r128_mesa_drm_driver.present_window(client,&unmapped,CIUKI_DRM_FRONT,&w)==-95 && !gpu.idles && !s->quarantined);
        /* an engine that never goes idle: the owner's fault (quarantine), the screen untouched */
        fill();gpu.stuck=1;
        assert(r128_mesa_drm_driver.present_window(client,&x555,CIUKI_DRM_FRONT,&w)==-5 && s->quarantined && !o.ready);
        for(uint32_t i=0;i<SCREEN_W*SCREEN_H;i++) assert(pixel(i*2)==0xaaaau);
        gpu.stuck=0;o.ready=1;s->quarantined=false;
        /* the layouts equal: the BITBLT_MULTI path as before */
        fill();
        assert(!r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w) && gpu.submits==1 && gpu.blits==2);
        screen_is(&w,1);
        printf("r128 window present on a 5:5:5 desktop (16 and 15 bpp): the owner waits for the engine (3 busy polls, screen "
               "still untouched), then reads the plane through its bounded heap accessor and converts it to the scanout "
               "(boxes of a window, off the left edge, the repaint, the whole present; 5:6:5 -> 5:5:5, every other pixel "
               "untouched, plane unchanged), no packet submitted; without the accessor or a mapping refused untouched; an "
               "engine that never idles quarantines with the screen untouched; a 5:6:5 desktop keeps the swap PASS\n");
    }

    /* A transport failure during the copy is the owner's fault: the service quarantined. */
    fill();gpu.fail_submit=1;
    assert(r128_mesa_drm_driver.present_window(client,&screen,CIUKI_DRM_FRONT,&w)==-5 && s->quarantined && !o.ready);
    printf("r128 window present: a failed submission quarantines the service PASS\n");
    gpu.fail_submit=0;o.ready=1;s->quarantined=false;
    assert(!r128_mesa_drm_driver.close(client));
    free(s);free(gpu.vram);
    return 0;
}
