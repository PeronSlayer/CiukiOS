/* SPDX-License-Identifier: MIT. Attach to the already qualified 300 owner. */
#include <ciuki/kernel.h>
#include "sis3d.h"
#include "mesa_drm.h"
#include "../drm/drm.h"
struct client {
    struct render3d_service *service;
    struct sis3d_device *device;
    struct sis_mesa_config config;
    struct sis_mesa *module;
};
static void *allocate(void *ctx,size_t bytes) {
    struct client *c=ctx;return c->service->host.alloc(c->service->host.ctx,bytes);
}
static void release(void *ctx,void *p) { struct client *c=ctx;c->service->host.free(c->service->host.ctx,p); }
static int submit(void *ctx,const struct cm_sis_pair *p,unsigned n) { return sis3d_mesa_submit(((struct client *)ctx)->device,p,n); }
static int idle_client(void *ctx) {
    struct client *c=ctx;return c->service->backend->idle(c->device);
}
static int open_client(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,
    struct ciuki_drm_info *i,void **out)
{
    struct sis3d_device *d=s->device;
    if(!d || !s->backend->qualified(d,s->generation) || !a->width || !a->height ||
       a->width>d->mode_width || a->height>d->mode_height || a->format!=d->engine->fb.bpp ||
       (a->levels!=16 && a->levels!=24)) return -EOPNOTSUPP;
    /* The client renders at the desktop's own depth, as upstream: Mesa 7.11.2
     * sis_screen.c sisFillInModes builds the visuals of the screen's
     * bytesPerPixel only (16: RGB565, 32: ARGB8888; fx-gpuhist round 25, lead
     * decision 3). Reject differing color formats before WGL selects this
     * provider; no unqualified conversion at PRESENT. */
    uint32_t end=s->heap_end<CM_SIS_SHADOW_END?s->heap_end:CM_SIS_SHADOW_END;
    if(s->heap_first>=end) return -ENOMEM;
    struct sis_mesa_config cfg={.width=a->width,.height=a->height,.color_bits=a->format,.depth_bits=a->levels,
        .heap_first=s->heap_first,.heap_bytes=end-s->heap_first};
    /* Mesa 7.11.2 sis_alloc.c sisAllocBackbuffer / sisAllocZStencilBuffer:
     * pitch = ALIGNMENT(width * cpp, 4) for the back and the depth buffer;
     * the front plane takes the same pitch (sis_context.c front.pitch =
     * fbStride, which the loader sets to color_pitch). At cpp 4 this is
     * width * 4; at cpp 2 an odd width gets two padding bytes. */
    cfg.color_pitch=(cfg.width*(cfg.color_bits/8)+3)&~3u;cfg.depth_pitch=(cfg.width*(cfg.depth_bits==16?2:4)+3)&~3u;
    uint32_t color=(cfg.color_pitch*cfg.height+20+4095)&~4095u;
    uint32_t depth=(cfg.depth_pitch*cfg.height+20+4095)&~4095u;
    cfg.front=cfg.heap_first+4096;cfg.back=cfg.front+color+8192;cfg.depth=cfg.back+color+8192;
    cfg.texture=cfg.depth+depth+8192;
    if((uint64_t)cfg.texture+4096+SIS3D_TEXTURE_MIN>end) return -ENOMEM;
    cfg.texture_bytes=(end-cfg.texture-4096)&~4095u;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=CM_SIS_DRIVER,.chipset=0x0300,.generation=s->generation,
        .width=cfg.width,.height=cfg.height,.color_bits=cfg.color_bits,.depth_bits=cfg.depth_bits,
        .heap_first=cfg.heap_first,.heap_bytes=cfg.heap_bytes,.front=cfg.front,.back=cfg.back,.depth=cfg.depth,
        .color_pitch=cfg.color_pitch,.depth_pitch=cfg.depth_pitch,.texture=cfg.texture,.texture_bytes=cfg.texture_bytes,
        .aperture_pitch=cfg.width*4};
    *out=NULL;if(a->kind==CIUKI_DRM_QUERY) return 0;
    int e=s->backend->reserve ? s->backend->reserve(d) : 0;
    if(e) return e;
    struct client *c=s->host.alloc(s->host.ctx,sizeof(*c));
    if(!c) { if(s->backend->unreserve) s->backend->unreserve(d); return -ENOMEM; }
    *c=(struct client){s,d,cfg,NULL};
    struct sis_mesa_host h={c,allocate,release,submit,idle_client};
    c->module=sis_mesa_create(&h,&cfg);
    if(!c->module) {
        s->host.free(s->host.ctx,c);if(s->backend->unreserve) s->backend->unreserve(d);return -ENOMEM;
    }
    e=sis3d_mesa_memory(d,&cfg,true,false);
    if(e) {
        sis_mesa_destroy(c->module);s->host.free(s->host.ctx,c);
        if(s->backend->unreserve) s->backend->unreserve(d);return e;
    }
    *out=c;return 0;
}
static int close_client(void *ctx) {
    struct client *c=ctx;if(!c) return 0;
    if(c->service->busy || c->service->queued) return -EBUSY;
    int e=idle_client(c);if(!e) e=sis3d_mesa_memory(c->device,&c->config,false,true);
    if(e) return e;
    struct render3d_service *s=c->service;struct sis3d_device *d=c->device;
    sis_mesa_destroy(c->module);release(c,c);
    if(s->backend->unreserve) s->backend->unreserve(d);return 0;
}
static int control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    if(a->format) return -EINVAL;
    int e=sis_mesa_control(((struct client *)ctx)->module,a->resource,data,bytes);
    if(!e && a->resource==4 && bytes==sizeof(struct cm_sis_memory)) {
        struct cm_sis_memory *w=data;a->sequence_lo=w->key;a->sequence_hi=w->offset;
    }
    return e;
}
static int transfer(void *ctx,uint32_t region,uint32_t at,void *p,uint32_t bytes,bool write) {
    struct client *c=ctx;return sis3d_mesa_transfer(c->device,&c->config,region,at,p,bytes,write);
}
/* fx-gpuhist round 26 (lead decision 2): a 16-bit frame on a desktop of the other 16-bit layout is converted by the
 * copy itself: the plane is read by the CPU after the engine's wait and drm_convert_copy writes the screen
 * (sis3d.c sis3d_mesa_present_cpu); the 2D engine's blit, which cannot convert, is not issued. */
struct convert { const struct fb_device *fb; unsigned mode; const uint32_t (*rect)[6]; unsigned count; };
static int convert_copy(void *ctx,const volatile void *plane,uint32_t pitch,uint64_t bytes) {
    const struct convert *v=ctx;return drm_convert_copy(v->fb,plane,pitch,bytes,v->rect,v->count,v->mode);
}
static int present(void *ctx,const struct fb_device *fb) {
    struct client *c=ctx;
    unsigned mode=c->config.color_bits==16 ? drm_frame_conversion(fb,false) : DRM_CONVERT_NONE;
    if(mode) {
        if(!fb || fb->generation!=c->device->generation || fb->width<c->config.width || fb->height<c->config.height)
            return -EINVAL;
        const uint32_t rect[1][6]={{0,0,0,0,c->config.width,c->config.height}};
        struct convert v={fb,mode,rect,1};
        return sis3d_mesa_present_cpu(c->device,&c->config,fb,c->config.front,rect,1,convert_copy,&v);
    }
    return sis3d_mesa_present(c->device,&c->config,fb);
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window, boxes placed and clipped by
 * core/display_drawable.c): the named private plane copied by the 2D engine
 * into the window's visible boxes, Mesa 7.11.2 sis_screen.c sisCopyBuffer's
 * per-cliprect blit, under the same owner section, guard proof and
 * save/restore as present (sis3d.c sis3d_mesa_submit). No box: the idle and
 * guard proof alone. The copy is synchronous, so R3D_WINDOW_RELEASE and
 * R3D_WINDOW_ASYNC are complete when it returns, and FRONT stays intact for
 * R3D_WINDOW_REPAINT. A refused box set touches nothing; an engine fault is
 * the owner's (sis3d.c quarantine), as for present. */
static int present_window(void *ctx,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    struct client *c=ctx;
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    if(!fb || drm_window_boxes_check(w,fb,c->config.width,c->config.height)) return -EINVAL;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    unsigned count=drm_window_rects(w,rect);
    unsigned mode=c->config.color_bits==16 ? drm_frame_conversion(fb,false) : DRM_CONVERT_NONE;
    if(mode && count) {   /* no box: the idle and guard proof alone, below */
        struct convert v={fb,mode,rect,count};
        return sis3d_mesa_present_cpu(c->device,&c->config,fb,plane==CIUKI_DRM_BACK?c->config.back:c->config.front,
            rect,count,convert_copy,&v);
    }
    return sis3d_mesa_present_rects(c->device,&c->config,fb,plane==CIUKI_DRM_BACK?c->config.back:c->config.front,
        rect,count);
}
const struct drm_driver sis_mesa_drm_driver={.id = CM_SIS_DRIVER, .open = open_client, .close = close_client,
    .control = control, .transfer = transfer, .present = present, .present_window = present_window};
