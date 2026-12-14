/* SPDX-License-Identifier: MIT
 * Dispatcher registration for the existing owner. Its default backend remains
 * installed by the existing display owner after its private transport setup. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "rage3d.h"
#include "mesa_drm.h"
#include "mesa_convert.h"
#include "../drm/drm.h"
#include "../drm/dri1_irq.h"
struct client {
    struct render3d_service *service;
    struct r128_mesa_owner *owner;
    struct r128_mesa_config config;
    struct r128_mesa *verifier;
};
static void *allocate(void *ctx,size_t n) {
    struct client *c=ctx;return c->service->host.alloc(c->service->host.ctx,n);
}
static void deallocate(void *ctx,void *p) {
    struct client *c=ctx;c->service->host.free(c->service->host.ctx,p);
}
static void quarantine(struct client *c) {
    c->owner->ready=0;c->service->admission=false;c->service->quarantined=true;
    if(c->service->backend->quarantine)c->service->backend->quarantine(c->service->device);
}
static int submit(void *ctx,const uint32_t *p,unsigned n,const void *vertices,unsigned bytes) {
    struct client *c=ctx;struct r128_mesa_owner *o=c->owner;
    if(!o->ready || o->generation!=c->service->generation) return -EACCES;
    int e=o->transport.submit(o->transport.ctx,p,n,vertices,bytes);
    if(e)quarantine(c);
    return e;
}
static int memory(void *ctx,uint32_t at,void *data,uint32_t bytes,int write) {
    struct client *c=ctx;int e=c->owner->transport.memory(c->owner->transport.ctx,at,data,bytes,write);
    if(e)quarantine(c);return e;
}
static int idle(void *ctx) {
    struct client *c=ctx;int e=c->owner->transport.idle(c->owner->transport.ctx);
    if(e)quarantine(c);return e;
}
/* fx-legacydrm round 4 (L.8.2): the asynchronous transport's operations for
 * the client's verifier, failures quarantined like submit's. -EAGAIN (a
 * suspended transport: the DRI lock) is returned as is. */
static int buffer(void *ctx,uint32_t *bus) {
    struct client *c=ctx;struct r128_mesa_owner *o=c->owner;
    if(!o->ready || o->generation!=c->service->generation) return -EACCES;
    int e=o->transport.buffer(o->transport.ctx,bus);
    if(e && e!=-EAGAIN)quarantine(c);
    return e;
}
static int queue(void *ctx,const uint32_t *p,unsigned n,const void *vertices,unsigned bytes,uint32_t age) {
    struct client *c=ctx;struct r128_mesa_owner *o=c->owner;
    if(!o->ready || o->generation!=c->service->generation) return -EACCES;
    int e=o->transport.queue(o->transport.ctx,p,n,vertices,bytes,age);
    if(e && e!=-EAGAIN)quarantine(c);
    return e;
}
static int ages(void *ctx,uint32_t frame,uint32_t outstanding,uint32_t *hw_frame,uint32_t *hw_dispatch) {
    struct client *c=ctx;struct r128_mesa_owner *o=c->owner;
    int e=o->transport.ages(o->transport.ctx,frame,outstanding,hw_frame,hw_dispatch);
    if(e)quarantine(c);
    return e;
}
static bool asynchronous(const struct r128_mesa_owner *o) {
    return o->transport.buffer && o->transport.queue && o->transport.ages;
}
/* fx-legacydrm round 5 (mesa-drm-port.md L.10): the only registers a flip
 * client's module reaches by MMIO, r128_do_init_pageflip/cleanup_pageflip's
 * CRTC_OFFSET and CRTC_OFFSET_CNTL (Linux v6.1.100 r128_drv.h 226-228).
 * Every other access of the verifier answers 0 / is refused, as before.
 * Allowed after a quarantine too (generation still current), so a failed
 * client's close can still give the console its scanout back. */
#define R128_FLIP_CRTC_OFFSET 0x0224u
#define R128_FLIP_CRTC_OFFSET_CNTL 0x0228u
static bool crtc_access(const struct client *c,unsigned reg) {
    const struct r128_mesa_owner *o=c->owner;
    return c->config.flip && (reg==R128_FLIP_CRTC_OFFSET || reg==R128_FLIP_CRTC_OFFSET_CNTL) &&
        o->transport.read && o->transport.write && o->generation==c->service->generation;
}
static uint32_t crtc_read(void *ctx,unsigned reg) {
    struct client *c=ctx;
    return crtc_access(c,reg)?c->owner->transport.read(c->owner->transport.ctx,reg):0;
}
static int crtc_write(void *ctx,unsigned reg,uint32_t value) {
    struct client *c=ctx;
    return crtc_access(c,reg)?c->owner->transport.write(c->owner->transport.ctx,reg,value):-EACCES;
}
/* mesalock (docs/validation/mesalock.md): each DRM operation that reaches the
 * engine is one presenter 3D section of the owner. A refused section touched
 * nothing and is returned as is, without quarantine; errors inside it keep
 * their meaning (a stuck CCE is still a fault). */
static int section(struct r128_mesa_owner *o) { return o->enter?o->enter(o->transport.ctx):0; }
static void unsection(struct r128_mesa_owner *o) { if(o->leave)o->leave(o->transport.ctx); }
static uint32_t page(uint32_t n) { return (n+4095u)&~4095u; }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **out) {
    struct r1283d_device *d=s->device;struct r128_mesa_owner *o=d?d->mesa_owner:NULL;
    if(!o || !o->ready || o->generation!=s->generation || !o->transport.submit || !o->transport.idle ||
       !o->initialize || !o->guards || !o->transfer || (!o->present && !o->scanout) ||
       (a->format!=16 && a->format!=32) || (a->levels!=16 && a->levels!=24) ||
       !a->width || !a->height || a->width>2048 || a->height>2048 ||
       s->heap_first>=s->heap_end || (s->heap_first&4095u) || (s->heap_end&4095u) ||
       s->heap_end>32u*1024*1024) return -EOPNOTSUPP;
    struct r128_mesa_config config={.chipset=o->chipset,.width=a->width,.height=a->height,.color_bits=a->format,
        .depth_bits=a->levels,.heap_first=s->heap_first,.heap_bytes=s->heap_end-s->heap_first};
    config.color_pitch=(a->width*(a->format/8)+31u)&~31u;
    config.depth_pitch=(a->width*(a->levels==16?2:4)+31u)&~31u;
    unsigned rows=(a->height+15)&~15u,color=page(config.color_pitch*rows),depth=page(config.depth_pitch*rows);
    config.front=s->heap_first+4096;config.back=config.front+color+8192;
    config.depth=config.back+color+8192;config.dma_first=config.depth+depth+8192;
    config.texture=config.dma_first+16384+8192;
    if(config.texture+4096>=s->heap_end) return -ENOMEM;
    config.texture_bytes=(s->heap_end-config.texture-4096)&~4095u;
    if(config.texture_bytes<65536) return -ENOMEM;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=6,.chipset=o->chipset,.generation=s->generation,
        .width=a->width,.height=a->height,.color_bits=a->format,.depth_bits=a->levels,
        .heap_first=config.heap_first,.heap_bytes=config.heap_bytes,.front=config.front,.back=config.back,.depth=config.depth,
        .color_pitch=config.color_pitch,.depth_pitch=config.depth_pitch,.texture=config.texture,.texture_bytes=config.texture_bytes,
        .aperture_pitch=8192};
    /* fx-legacydrm round 5 (L.10): a full-screen lease OPEN (drm.c
     * flip_lease) whose planes the CRTC can scan out flips; QUERY never. */
    if(a->kind==CIUKI_DRM_OPEN && s->flip_lease && o->flip_layout && o->transport.read && o->transport.write &&
       !o->flip_layout(o->transport.ctx,&config)) {
        config.flip=1;i->flags=CIUKI_DRM_INFO_PAGE_FLIP;
    }
    if(a->kind==CIUKI_DRM_QUERY) { *out=NULL;return 0; }
    struct client *c=s->host.alloc(s->host.ctx,sizeof(*c));if(!c) return -ENOMEM;
    *c=(struct client){.service=s,.owner=o,.config=config};
    struct r128_mesa_host h={.ctx=c,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,
        .read=config.flip?crtc_read:NULL,.write=config.flip?crtc_write:NULL,
        .dma_address=o->transport.dma_address,.memory=o->transport.memory?memory:NULL,
        .buffer=asynchronous(o)?buffer:NULL,.queue=asynchronous(o)?queue:NULL,.ages=asynchronous(o)?ages:NULL};
    c->verifier=r128_mesa_create(&h,&config);
    if(!c->verifier) { s->host.free(s->host.ctx,c);return -ENOMEM; }
    int e=section(o);
    if(!e) { e=o->initialize(o->transport.ctx,&config);unsection(o); }
    if(e) { r128_mesa_destroy(c->verifier);s->host.free(s->host.ctx,c);return e; }
    /* fx-legacydrm round 3: GETPARAM IRQ_NR of the verifier is the line
     * initialize installed (pdev->irq), as radeon's open does. */
    r128_mesa_set_irq(c->verifier,o->irq);
    *out=c;return 0;
}
static int close_device(void *ctx) {
    struct client *c=ctx;if(!c) return 0;
    if(c->service->busy || c->service->queued) return -EBUSY;
    int e=section(c->owner);if(e) return e;
    e=idle(c);
    /* fx-legacydrm round 5 (L.10, F4): the module's page-flip cleanup (the
     * console's scanout back, proven idle) before the guards, the release
     * and the heap's return; also after a failed idle, so the console's
     * registers are written back at least (the error stands and keeps
     * everything: quarantine, heap retained). */
    bool was_flipping=r128_mesa_flipping(c->verifier);
    int flipped=r128_mesa_flip_cleanup(c->verifier);
    /* fx-legacydrm round 6 (R5-6): the console's registers were written
     * (also after a failure): captures and the pointer follow row 0 again. */
    if(was_flipping && c->owner->shown) c->owner->shown(c->owner->transport.ctx,0,0);
    if(!e) e=flipped;
    if(!e) e=c->owner->guards(c->owner->transport.ctx,&c->config);
    /* fx-legacydrm round 4 (A2): the retained CCE given back before the
     * section is left (not parked) and the client freed. */
    if(!e && c->owner->release) e=c->owner->release(c->owner->transport.ctx);
    /* The engine quarantine hides the cursor: inside the section. */
    if(e) { quarantine(c);unsection(c->owner);return e; } /* Retain client, heap and owner resources. */
    unsection(c->owner);
    r128_mesa_destroy(c->verifier);c->service->host.free(c->service->host.ctx,c);return 0;
}
/* fx-legacydrm round 6 (R5-6): the plane a flipping client's last request
 * left on screen, told to the owner inside the section. */
static void shown(struct client *c) {
    uint32_t offset,frame;
    if(c->owner->shown && r128_mesa_shown(c->verifier,&offset,&frame))
        c->owner->shown(c->owner->transport.ctx,offset,frame);
}
static int control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct client *c=ctx;if(a->format) return -EINVAL;
    int e=section(c->owner);if(e) return e;
    e=r128_mesa_control(c->verifier,a->resource,data,bytes,&a->sequence_lo,&a->sequence_hi);
    shown(c);
    unsection(c->owner);return e;
}
/* fx-q3cpu round 5: CONTROL_REF (ciuki_drm_ioctl_ref) in the calling thread. */
static int control_ref(void *ctx,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r) {
    struct client *c=ctx;if(a->format || a->bytes!=sizeof(r->ioctl)) return -EINVAL;
    struct r128_mesa_user user={r->user->ctx,r->user->read};
    int e=section(c->owner);if(e) return e;
    e=r128_mesa_control_ref(c->verifier,a->resource,r->argument,r->argument_bytes,r->ioctl.data_address,
                            r->ioctl.data_bytes,&user,&a->sequence_lo,&a->sequence_hi);
    shown(c);
    unsection(c->owner);return e;
}
static int transfer(void *ctx,uint32_t plane,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct client *c=ctx;
    uint32_t limit=plane==CIUKI_DRM_TEXTURE?c->config.texture_bytes:
        (plane>=CIUKI_DRM_FRONT && plane<=CIUKI_DRM_DEPTH)?c->config.width*c->config.height*
        (plane==CIUKI_DRM_DEPTH?(c->config.depth_bits==16?2:4):c->config.color_bits/8):0;
    if(!limit || bytes>limit || at>limit-bytes)return -EINVAL;
    int e=section(c->owner);if(e) return e;
    if(c->owner->transport.memory)e=r128_mesa_transfer(c->verifier,plane,at,data,bytes,write);
    else e=c->owner->transfer(c->owner->transport.ctx,&c->config,plane,at,data,bytes,write);
    unsection(c->owner);return e;
}
/* fx-gpuhist round 26 (lead decision 2): the conversion inside the copy. Linux v6.1 r128_state.c r128_cce_dispatch_swap only
 * blits one format. The X server never lets the CPU read a surface the engine may still write: xorg-server 1.7.7 exa/exa.c
 * ExaDoPrepareAccess -> exaWaitSync (third_party/xorg-server-headers/src/exa.c:338), and xf86-video-r128 6.12.1 src/r128_exa.c
 * installs R128CCESync / R128Sync as the EXA WaitMarker (450, 469). The plane is read through the owner's transport.memory,
 * the bounded CPU accessor of the heap (mesa_platform.c memory: it waits for the CCE and the engine, wait_private, before
 * every access and loses the owner on a timeout, as a failed swap would), row by row into this staging buffer, and
 * drm_convert_copy converts each staged run to the scanout: each plane pixel read once, the screen never read, no packet
 * emitted. The presenter serialises the owner's sections, so one static buffer is enough. -EOPNOTSUPP before any access
 * without that accessor or a linear scanout mapping. */
#define R128_STAGE 1024u
static uint16_t convert_stage[R128_STAGE];
static int convert_ready(struct client *c,const struct fb_device *fb,unsigned mode)
{
    return mode && (!c->owner->transport.memory || !c->owner->scanout || !fb->mapped || fb->windowed) ? -EOPNOTSUPP : 0;
}
static int convert_rects(struct client *c,const struct fb_device *fb,uint32_t plane,const uint32_t (*rect)[6],unsigned count,unsigned mode)
{
    int e=0;
    for(unsigned i=0;!e && i<count;i++) {
        const uint32_t *r=rect[i];
        for(uint32_t y=0;!e && y<r[5];y++)
            for(uint32_t x=0;!e && x<r[4];) {
                uint32_t n=r[4]-x;if(n>R128_STAGE)n=R128_STAGE;
                e=c->owner->transport.memory(c->owner->transport.ctx,plane+(r[1]+y)*c->config.color_pitch+(r[0]+x)*2u,convert_stage,n*2u,0);
                if(!e) {
                    const uint32_t one[1][6]={{0,0,r[2]+x,r[3]+y,n,1}};
                    e=drm_convert_copy(fb,convert_stage,sizeof(convert_stage),sizeof(convert_stage),one,1,mode);
                }
                x+=n;
            }
    }
    return e;
}
static int present(void *ctx,const struct fb_device *fb) {
    struct client *c=ctx;
    /* fx-legacydrm round 5 (L.10): a client that flipped shows its frames
     * by flipping (abi.h CIUKI_DRM_INFO_PAGE_FLIP); nothing is touched. */
    if(r128_mesa_flipping(c->verifier)) return -EINVAL;
    /* fx-d3d89 round 4 (lead decision 3): a screen of another depth than the client's plane is refused before
     * the engine is touched, as present_window does: a request error, not a device fault (driver rule 1), so it
     * does not quarantine the service (drm.c refuses the pair at OPEN; a later mode is a new generation). */
    if(fb && !drm_depth_matches(fb,c->config.color_bits)) return -EACCES;
    unsigned mode=fb?r128_mesa_convert_mode(&c->config,fb):DRM_CONVERT_NONE;
    int e=convert_ready(c,fb,mode);if(e) return e;
    e=section(c->owner);if(e) return e;
    e=idle(c);
    if(!e) e=c->owner->guards(c->owner->transport.ctx,&c->config);
    if(!e && mode) {
        /* round 26: the lease check of the scanout hook, then the converting copy of the whole front plane */
        uint32_t at=0,pitch=0;
        const uint32_t whole[1][6]={{0,0,0,0,c->config.width,c->config.height}};
        e=c->owner->scanout?c->owner->scanout(c->owner->transport.ctx,&c->config,fb,&at,&pitch):-EOPNOTSUPP;
        if(!e) e=convert_rects(c,fb,c->config.front,whole,1,mode);
        /* round 27 (lead decision 3): the swap's LAST_FRAME_REG write, which clients throttle on, as the BLIT path emits it */
        if(!e) e=r128_mesa_present_frame(c->verifier);
    } else if(!e && c->owner->scanout) {
        /* fx-legacydrm round 3: the original r128_cce_dispatch_swap into the
         * leased scanout, submitted through the owner's transport. */
        uint32_t at=0,pitch=0;
        e=c->owner->scanout(c->owner->transport.ctx,&c->config,fb,&at,&pitch);
        if(!e)e=r128_mesa_present(c->verifier,at,pitch);
        /* fx-legacydrm round 4 (L.8.2): on the asynchronous transport the
         * swap is queued; PRESENT ends when it has written the scanout, so
         * the parked claim never holds a pending scanout write (the
         * desktop's CPU presents and pointer may then go through it). */
        if(!e && asynchronous(c->owner))e=c->owner->transport.idle(c->owner->transport.ctx);
    } else if(!e)e=c->owner->present(c->owner->transport.ctx,&c->config,fb);
    if(e)quarantine(c);
    unsection(c->owner);return e;
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window; boxes placed and clipped by
 * core/display_drawable.c): as present, inside one section, the engine
 * proven idle and the guards checked, then the owner's leased scanout and
 * one original-swap BITBLT_MULTI per visible box of the named plane
 * (r128_mesa_present_rects, Linux v6.1 r128_state.c r128_cce_dispatch_swap
 * per cliprect); on the asynchronous transport PRESENT_WINDOW also ends when
 * the copies have written the scanout (R3D_WINDOW_RELEASE: the desktop draws
 * with the CPU next; ASYNC and REPAINT need nothing else, FRONT is intact).
 * No box: the idle proof alone. A refusal before the copy (plane, boxes, the
 * screen's format or generation, a rectangle the packet cannot address)
 * touched nothing and fails that request alone (round 23 decision 4);
 * everything else quarantines as present does. A flipping client shows its
 * frames by flipping; an owner without the scanout hook has no window path. */
_Static_assert(R128_MESA_WINDOW_RECTS>=R3D_WINDOW_BOXES,"one packet per box");
static int present_window(void *ctx,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    struct client *c=ctx;
    if(!c->owner->scanout) return -EOPNOTSUPP;
    if(r128_mesa_flipping(c->verifier) || (plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK)) return -EINVAL;
    if(!fb || drm_window_boxes_check(w,fb,c->config.width,c->config.height)) return -EINVAL;
    unsigned mode=r128_mesa_convert_mode(&c->config,fb);
    if(fb->generation!=c->owner->generation || (fb->bpp!=c->config.color_bits && !mode)) return -EACCES;
    int e=convert_ready(c,fb,mode);if(e) return e;
    e=section(c->owner);if(e) return e;
    e=c->owner->transport.idle(c->owner->transport.ctx);
    if(!e) e=c->owner->guards(c->owner->transport.ctx,&c->config);
    if(e) { quarantine(c);unsection(c->owner);return e; }
    uint32_t at=0,pitch=0,rect[R3D_WINDOW_BOXES][6];
    unsigned count=drm_window_rects(w,rect);
    if(count) {
        /* The owner's lease check: -EACCES for another mode, touched nothing. */
        e=c->owner->scanout(c->owner->transport.ctx,&c->config,fb,&at,&pitch);
        if(!e && mode) e=convert_rects(c,fb,plane==CIUKI_DRM_BACK?c->config.back:c->config.front,rect,count,mode);
        else if(!e) e=r128_mesa_present_rects(c->verifier,at,pitch,plane==CIUKI_DRM_BACK?c->config.back:c->config.front,rect,count);
        if(!e && !mode && asynchronous(c->owner)) e=c->owner->transport.idle(c->owner->transport.ctx);
    }
    if(e && e!=-EINVAL && e!=-EACCES) quarantine(c);
    unsection(c->owner);return e;
}
/* fx-legacydrm: DRM_IOCTL_WAIT_VBLANK (drm.h wait_vblank) on the module's
 * installed interrupt, in the calling thread without the reservation. */
static int wait_vblank(void *ctx,struct ciuki_drm_wait_vblank *w) {
    struct client *c=ctx;
    if(!c || !c->owner->wait_vblank || !c->owner->irq) return -EOPNOTSUPP;
    struct dri1_wait_vblank v={w->type,w->sequence,0,0};
    int e=c->owner->wait_vblank(c->owner->transport.ctx,&v);
    *w=(struct ciuki_drm_wait_vblank){v.type,v.sequence,v.tval_sec,v.tval_usec};
    return e;
}
/* fx-legacydrm round 4 (L.8.2): the display worker's maintenance of the
 * retained claim (drm_reap; an error quarantines the service). */
static int poll(void *ctx) {
    struct client *c=ctx;
    return c && c->owner->poll ? c->owner->poll(c->owner->transport.ctx) : 0;
}
/* No control_out: results travel in the arguments, no record reply. */
const struct drm_driver r128_mesa_drm_driver={.id = 6, .open = open_device, .close = close_device,
    .control = control, .transfer = transfer, .present = present, .poll = poll, .present_window = present_window,
    .control_ref = control_ref, .wait_vblank = wait_vblank};
