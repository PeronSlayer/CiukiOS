/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5) Mach64: shared DRM dispatcher client for the drm.git mach64
 * module port. The dispatcher (drivers/video/drm/drm.c) owns process, lease,
 * token, generation and handle binding; this file plans the client's private
 * extents, creates one module instance (mesa/port.c) on the existing owner's
 * transport and retains everything when an idle or guard proof fails. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "mesa_drm.h"
#include "../drm/drm.h"
#include "../render3d.h"
#include "../drm/dri1_irq.h"
struct client {
    struct render3d_service *service;
    struct mach64_mesa_owner *owner;
    struct mach64_mesa_config config;
    struct mach64_mesa *module;
    bool master;   /* fx-legacydrm round 6: PCI bus mastering turned on for this client */
};
/* fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.4): the owner
 * offers bus-master DMA. */
static bool bus_master_ops(const struct mach64_mesa_owner *o)
{
    return o->dma_alloc && o->dma_free && o->master && o->retain && o->drop && o->poll;
}
/* A retained bus-master run ended before the engine or the heap is used
 * any other way (inside the section). */
static int drop(struct mach64_mesa_owner *o) { return o->drop?o->drop(o->ctx):0; }
static uint32_t page(uint32_t n) { return (n+4095u)&~4095u; }
/* mesalock (docs/validation/mesalock.md): each DRM operation that reaches the
 * engine is one presenter 3D section of the owner; the module's register
 * stream and the 2D context restore that ends it never interleave with a 2D
 * request. A refused section touched nothing and is returned as is, without
 * quarantine; errors inside it keep their meaning. */
static int section(struct mach64_mesa_owner *o) { return o->enter?o->enter(o->ctx):0; }
static void unsection(struct mach64_mesa_owner *o) { if(o->leave)o->leave(o->ctx); }
int mach64_mesa_layout(uint32_t chipset,uint32_t first,uint32_t end,uint32_t width,uint32_t height,
                       uint32_t color_bits,struct mach64_mesa_config *c)
{
    if(!c || !width || !height || width>2048 || height>2048 || (color_bits!=16 && color_bits!=32) ||
       first>=end || (first&4095u) || (end&4095u) || end>0x800000u) return -EOPNOTSUPP;
    uint32_t pitch=(width+7u)&~7u,cpp=color_bits/8u;
    uint32_t color=page(pitch*cpp*height),depth=page(pitch*2u*height);
    *c=(struct mach64_mesa_config){.chipset=chipset,.width=width,.height=height,.color_bits=color_bits,
        .heap_first=first,.heap_bytes=end-first,.pitch=pitch};
    uint64_t at=(uint64_t)first+4096u;
    c->front=(uint32_t)at;at+=color+8192u;
    c->back=(uint32_t)at;at+=color+8192u;
    c->depth=(uint32_t)at;at+=depth+8192u;
    if(at+4096u+65536u>end) return -ENOMEM;
    c->texture=(uint32_t)at;
    uint32_t bytes=(end-c->texture-4096u)&~4095u;
    c->texture_log2_granularity=mach64_mesa_granularity(bytes);
    c->texture_bytes=(bytes>>c->texture_log2_granularity)<<c->texture_log2_granularity;
    /* atimach64exa.c: at least two 256x256 textures, else DRI is off. */
    return mach64_mesa_config_valid(c)?0:-ENOMEM;
}
static void *allocate(void *ctx,size_t n) { struct client *c=ctx;return c->service->host.alloc(c->service->host.ctx,n); }
static void deallocate(void *ctx,void *p) { struct client *c=ctx;c->service->host.free(c->service->host.ctx,p); }
static void quarantine(struct client *c,const char *why,int e) {
    c->owner->ready=0;c->service->admission=false;c->service->quarantined=true;
    if(c->owner->lost)c->owner->lost(c->owner->ctx,why,e);
    if(c->service->backend->quarantine)c->service->backend->quarantine(c->service->device);
}
/* The module instance's transport: the owner's callbacks with this client's
 * context, refused once the owner is no longer ready for this generation. */
static uint32_t read_register(void *ctx,unsigned reg) {
    struct client *c=ctx;struct mach64_mesa_owner *o=c->owner;
    return o->ready && o->generation==c->service->generation?o->read(o->ctx,reg):UINT32_MAX;
}
static int write_register(void *ctx,unsigned reg,uint32_t value) {
    struct client *c=ctx;struct mach64_mesa_owner *o=c->owner;
    return o->ready && o->generation==c->service->generation?o->write(o->ctx,reg,value):-EACCES;
}
static void delay(void *ctx,unsigned us) { struct client *c=ctx;c->owner->delay(c->owner->ctx,us); }
static int memory(void *ctx,uint32_t at,void *data,uint32_t bytes,int write) {
    struct client *c=ctx;
    if(at<c->config.heap_first || bytes>c->config.heap_bytes || at-c->config.heap_first>c->config.heap_bytes-bytes) return -EINVAL;
    return c->owner->memory(c->owner->ctx,at,data,bytes,write);
}
static int restore(void *ctx) { struct client *c=ctx;return c->owner->restore(c->owner->ctx); }
static void log_line(void *ctx,const char *line) { struct client *c=ctx;if(c->owner->log)c->owner->log(c->owner->ctx,line); }
static void *dma_alloc(void *ctx,uint32_t bytes,uint32_t align,uint32_t *bus) {
    struct client *c=ctx;return c->owner->dma_alloc(c->owner->ctx,bytes,align,bus);
}
static void dma_free(void *ctx,void *p,uint32_t bytes,uint32_t bus) { struct client *c=ctx;c->owner->dma_free(c->owner->ctx,p,bytes,bus); }
static void master_off(struct client *c) {
    if(c->master && !c->owner->master(c->owner->ctx,0)) c->master=false;
}
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **out) {
    struct mach64_mesa_device *d=s->device;struct mach64_mesa_owner *o=d?d->owner:NULL;
    if(!o || !o->ready || o->generation!=s->generation || !o->read || !o->write || !o->delay || !o->memory ||
       !o->restore || !o->idle || !o->initialize || !o->guards || !o->present ||
       (a->format!=16 && a->format!=32) || a->levels!=16 || s->heap_first>=s->heap_end) return -EOPNOTSUPP;
    struct mach64_mesa_config config;
    int e=mach64_mesa_layout(o->chipset,s->heap_first,s->heap_end,a->width,a->height,a->format,&config);
    if(e) return e;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=MACH64_MESA_DRIVER_ID,.chipset=o->chipset,
        .generation=s->generation,.width=a->width,.height=a->height,.color_bits=a->format,.depth_bits=16,
        .heap_first=config.heap_first,.heap_bytes=config.heap_bytes,.front=config.front,.back=config.back,
        .depth=config.depth,.color_pitch=config.pitch*(a->format/8u),.depth_pitch=config.pitch*2u,
        .texture=config.texture,.texture_bytes=config.texture_bytes,.aperture_pitch=8192};
    if(a->kind==CIUKI_DRM_QUERY) { *out=NULL;return 0; }
    struct client *c=s->host.alloc(s->host.ctx,sizeof(*c));if(!c) return -ENOMEM;
    *c=(struct client){.service=s,.owner=o,.config=config};
    e=section(o);
    if(e) { s->host.free(s->host.ctx,c);return e; }
    e=drop(o);   /* fx-legacydrm round 6: another client's bus-master run first */
    if(!e) e=o->initialize(o->ctx,&config);
    if(e) { unsection(o);s->host.free(s->host.ctx,c);return e; }
    struct mach64_mesa_host h={.ctx=c,.alloc=allocate,.free=deallocate,.read=read_register,.write=write_register,
        .delay=delay,.memory=memory,.restore=restore,.log=log_line};
    /* fx-legacydrm round 6 (L.12.4): the DDX's default DMAMode "async" when
     * the owner offers pinned DMA memory and bus mastering; the module's
     * own DMA test decides. */
    if(bus_master_ops(o) && !o->master(o->ctx,1)) {
        c->master=true;h.dma_alloc=dma_alloc;h.dma_free=dma_free;
    }
    c->module=mach64_mesa_create(&h,&config);
    if(!c->module) {
        /* The module ran DRM_MACH64_INIT_DMA on the engine; prove the 2D owner
         * idle before the client's memory is reused. */
        e=o->idle(o->ctx);
        if(e) quarantine(c,"open_idle",e);
        else master_off(c);
        if(o->release) o->release(o->ctx);   /* fx-legacydrm: the device's interrupt */
        unsection(o);
        s->host.free(s->host.ctx,c);return e?e:-EIO;
    }
    if(c->master && !mach64_mesa_bus_master(c->module)) master_off(c);   /* the module fell back to pseudo-DMA */
    if(o->log) o->log(o->ctx,mach64_mesa_bus_master(c->module)?"[3d] mach64-mesa dma mode=bus-master-async":
                                                             "[3d] mach64-mesa dma mode=pseudo-dma");
    unsection(o);
    *out=c;return 0;
}
static int proof(struct client *c) {
    int e=mach64_mesa_idle(c->module);
    if(!e) e=c->owner->idle(c->owner->ctx);
    if(!e) e=c->owner->guards(c->owner->ctx,&c->config);
    return e;
}
static int close_device(void *ctx) {
    struct client *c=ctx;if(!c) return 0;
    if(c->service->busy || c->service->queued) return -EBUSY;
    int e=section(c->owner);if(e) return e; /* refused: client, heap and module untouched */
    e=drop(c->owner);   /* fx-legacydrm round 6: the bus-master run ended first */
    if(!e) e=proof(c);
    if(e) { quarantine(c,"close_proof",e);unsection(c->owner);return e; } /* Retain client, heap and owner resources. */
    mach64_mesa_destroy(c->module); /* DRM_MACH64_CLEANUP_DMA */
    master_off(c);   /* fx-legacydrm round 6: the ring and buffers are gone */
    if(c->owner->release) c->owner->release(c->owner->ctx);   /* fx-legacydrm: drmCtlUninstHandler */
    unsection(c->owner);
    c->service->host.free(c->service->host.ctx,c);return 0;
}
static int control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct client *c=ctx;if(a->format) return -EINVAL;
    struct mach64_mesa_stats before,after;
    int e=section(c->owner);if(e) return e;
    mach64_mesa_get_stats(c->module,&before);
    mach64_mesa_set_irq(c->module,c->owner->irq);   /* fx-legacydrm: MACH64_PARAM_IRQ_NR */
    e=mach64_mesa_control(c->module,a->resource,data,bytes,&a->sequence_lo);
    mach64_mesa_get_stats(c->module,&after);
    /* A refusal (preflight or the module's vertex verification) leaves the
     * engine as it was; a failure after the module queued or wrote anything
     * (timeout, refused or dead register) does not. */
    bool fault=e && after.faults!=before.faults;
    if(fault) quarantine(c,"control",e);
    /* fx-legacydrm round 6 (L.12.4): a bus-master run continues after the
     * request; the section parks instead of leaving (the module's fault
     * path reset the engine and the ring: nothing runs). */
    if(c->owner->retain) c->owner->retain(c->owner->ctx,!fault && mach64_mesa_bus_master(c->module)?c->module:NULL);
    unsection(c->owner);
    return e;
}
static int transfer(void *ctx,uint32_t plane,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct client *c=ctx;
    int e=section(c->owner);if(e) return e;
    e=drop(c->owner);   /* fx-legacydrm round 6 */
    if(!e) e=mach64_mesa_transfer(c->module,plane,at,data,bytes,write);
    if(e && e!=-EINVAL) quarantine(c,"transfer",e);
    unsection(c->owner);
    return e;
}
static int present(void *ctx,const struct fb_device *fb) {
    struct client *c=ctx;
    /* fx-d3d89 round 4 (lead decision 3): a screen of another depth than the client's plane is refused before
     * the section, touching nothing: a request error, not a device fault (driver rule 1), so it does not
     * quarantine the service (drm.c refuses the pair at OPEN; a later mode is a new generation). */
    if(fb && !drm_depth_matches(fb,c->config.color_bits)) return -EACCES;
    int e=section(c->owner);if(e) return e;
    /* fx-legacydrm round 6: the frame's bus-master run drained and the 2D
     * context back before the 2D blit to the scanout (L.8.1). */
    e=drop(c->owner);
    if(!e) e=proof(c);
    if(!e) e=c->owner->present(c->owner->ctx,&c->config,fb);
    if(e) quarantine(c,"present",e);
    unsection(c->owner);
    return e;
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window, boxes placed and clipped by
 * core/display_drawable.c): the same section, bus-master drain and idle /
 * guard proof as present, then the owner's per-box copy of the named plane.
 * No box: the proof alone (the desktop's finish). A refused box set touched
 * nothing; an engine failure quarantines as present does. */
static int present_window(void *ctx,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    struct client *c=ctx;
    if(!c->owner->present_window) return -EOPNOTSUPP;
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    if(!fb || drm_window_boxes_check(w,fb,c->config.width,c->config.height)) return -EINVAL;
    int e=section(c->owner);if(e) return e;
    e=drop(c->owner);
    if(!e) e=proof(c);
    if(!e) e=c->owner->present_window(c->owner->ctx,&c->config,fb,plane==CIUKI_DRM_BACK?c->config.back:c->config.front,w);
    /* A refusal before the copy (format or generation of the screen, a
     * pitch the blitter cannot address) touched nothing: that request fails
     * alone (round 23 decision 4); everything else is a fault. */
    if(e && e!=-EINVAL && e!=-EACCES && e!=-EOPNOTSUPP) quarantine(c,"present_window",e);
    unsection(c->owner);
    return e;
}
/* fx-legacydrm: DRM_IOCTL_WAIT_VBLANK on the device's installed interrupt,
 * in the calling thread without the reservation (Linux DRM_UNLOCKED). */
static int wait_vblank(void *ctx,struct ciuki_drm_wait_vblank *w) {
    struct client *c=ctx;
    if(!c || !c->owner->wait_vblank || !c->owner->irq) return -EOPNOTSUPP;
    struct dri1_wait_vblank v={w->type,w->sequence,0,0};
    int e=c->owner->wait_vblank(c->owner->ctx,&v);
    *w=(struct ciuki_drm_wait_vblank){v.type,v.sequence,v.tval_sec,v.tval_usec};
    return e;
}
/* fx-legacydrm round 6 (L.12.4): the display worker's maintenance of a
 * parked bus-master run (drm_reap, under the service reservation). */
static int poll(void *ctx) {
    struct client *c=ctx;
    return c && c->owner->poll?c->owner->poll(c->owner->ctx):0;
}
const struct drm_driver mach64_mesa_drm_driver={.id = MACH64_MESA_DRIVER_ID, .open = open_device,
    .close = close_device, .control = control, .transfer = transfer, .present = present, .poll = poll,
    .present_window = present_window, .wait_vblank = wait_vblank};
