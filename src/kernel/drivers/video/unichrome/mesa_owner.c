/* SPDX-License-Identifier: MIT; existing-owner registration for the VIA port. */
#include <ciuki/kernel.h>
#include "unichrome3d.h"
#include "mesa_drm.h"
#include "../drm/drm.h"
struct uc_client {
    struct render3d_service *service;
    struct uc3d_device *device;
    struct uc_mesa_config config;
    struct uc_mesa_drm *drm;
};
static void *allocate(void *ctx,size_t bytes) { struct uc_client *c=ctx;return c->service->host.alloc(c->service->host.ctx,bytes); }
static void deallocate(void *ctx,void *p) { struct uc_client *c=ctx;c->service->host.free(c->service->host.ctx,p); }
static int submit(void *ctx,const uint32_t *p,unsigned n) { struct uc_client *c=ctx;return uc3d_mesa_submit(c->device,&c->config,p,n); }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,void **out)
{
    struct uc3d_device *d=s->device;
    if(!d || !d->qualified || !d->fullsize_qualified || !d->perspective_qualified || d->lost ||
       !uc3d_chip_class(0x1106,d->mesa_chipset) || !a->width || !a->height ||
       a->width>d->mode_width || a->height>d->mode_height || !d->engine || !d->engine->fb || a->format!=d->engine->fb->bpp ||
       (a->levels!=16 && a->levels!=24)) return -EOPNOTSUPP;
    struct uc_client *m=s->host.alloc(s->host.ctx,sizeof(*m));if(!m) return -ENOMEM;
    memset(m,0,sizeof(*m));m->service=s;m->device=d;struct uc_mesa_config *c=&m->config;
    *c=(struct uc_mesa_config){.chipset=d->mesa_chipset,.width=a->width,.height=a->height,.color_bits=a->format,
        .depth_bits=a->levels,.heap_first=s->heap_first,.heap_bytes=s->heap_end-s->heap_first};
    /* The shared copied-device shadow already ends at 32 MiB. Use the
     * intersection of that existing contract and the claimed UMA heap;
     * a 64 MiB owner remains one owner and keeps its full reservation. */
    uint32_t end=s->heap_end>32u*1024u*1024u?32u*1024u*1024u:s->heap_end;
    if(c->heap_first>=end) { s->host.free(s->host.ctx,m);return -ENOMEM; }
    c->heap_bytes=end-c->heap_first;
    /* fx-gpuhist round 25 (lead decision 3): the client renders at the
     * desktop's depth (16: RGB565, 32: ARGB8888; Mesa 7.11.2 via_screen.c
     * viaFillInModes builds the screen depth's visuals only). The colour
     * pitch is 32-byte aligned: at cpp 2 exactly Mesa's buffer_align(w) <<
     * shift (via_context.c calculate_buffer_parameters, 16-pixel alignment,
     * shift = bitsPerPixel / 16); at cpp 4 the alignment used since fx-viaport. */
    c->color_pitch=(c->width*(c->color_bits/8)+31)&~31u;c->depth_pitch=(c->width*(c->depth_bits==16?2:4)+31)&~31u;
    uint32_t color=(c->color_pitch*c->height+4095)&~4095u,depth=(c->depth_pitch*c->height+4095)&~4095u;
    c->front=c->heap_first+12288;c->back=c->front+color+8192;c->depth=c->back+color+8192;
    c->texture=c->depth+depth+8192;
    c->texture_bytes=c->texture<end && end-c->texture>4096?
        (end-c->texture-4096)&~4095u:0;
    if(c->texture_bytes<UC3D_TEXTURE_MIN) { s->host.free(s->host.ctx,m);return -ENOMEM; }
    *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=5,.chipset=c->chipset,.generation=s->generation,
        .width=c->width,.height=c->height,.color_bits=c->color_bits,.depth_bits=c->depth_bits,.heap_first=c->heap_first,
        .heap_bytes=c->heap_bytes,.front=c->front,.back=c->back,.depth=c->depth,.color_pitch=c->color_pitch,
        .depth_pitch=c->depth_pitch,.texture=c->texture,.texture_bytes=c->texture_bytes,.aperture_pitch=8192};
    if(a->kind==CIUKI_DRM_QUERY) { *out=NULL;s->host.free(s->host.ctx,m);return 0; }
    struct uc_mesa_host host={m,allocate,deallocate,submit};m->drm=uc_mesa_create(&host,c);
    int e=m->drm?uc3d_mesa_initialize(d,c):-ENOMEM;
    if(e) { uc_mesa_destroy(m->drm);s->host.free(s->host.ctx,m);return e; }
    *out=m;return 0;
}
static int close_device(void *ctx) {
    if(!ctx) return 0;
    struct uc_client *m=ctx;if(m->service->busy || m->service->queued) return -EBUSY;
    int e=uc3d_mesa_retire(m->device,&m->config);if(e) return e;
    struct render3d_service *s=m->service;uc_mesa_destroy(m->drm);s->host.free(s->host.ctx,m);return 0;
}
static int control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t n) {
    struct uc_client *m=ctx;if(a->format) return -EINVAL;return uc_mesa_wire(m->drm,a->resource,data,n);
}
/* fx-q3cpu round 5: CONTROL_REF (ciuki_drm_ioctl_ref, or no record). */
static int control_ref(void *ctx,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r) {
    struct uc_client *m=ctx;
    if(a->format || (a->bytes && a->bytes!=sizeof(r->ioctl))) return -EINVAL;
    struct uc_mesa_user user={r->user->ctx,r->user->read};
    return uc_mesa_wire_ref(m->drm,a->resource,a->bytes ? r->argument : NULL,a->bytes ? r->argument_bytes : 0,
                            a->bytes ? r->ioctl.data_address : 0,a->bytes ? r->ioctl.data_bytes : 0,&user);
}
static int transfer(void *ctx,uint32_t plane,uint32_t at,void *data,uint32_t n,bool write) {
    struct uc_client *m=ctx;return uc3d_mesa_transfer(m->device,&m->config,plane,at,data,n,write);
}
static int present(void *ctx,const struct fb_device *fb) { struct uc_client *m=ctx;return uc3d_mesa_present(m->device,&m->config,fb); }
static int present_plane(void *ctx,const struct fb_device *fb,uint32_t plane) {
    struct uc_client *m=ctx;return uc3d_mesa_present_plane(m->device,&m->config,fb,plane);
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window, boxes placed and clipped by
 * core/display_drawable.c): the named private plane copied by the 2D engine
 * into the window's visible boxes (Mesa 7.11.2 via_ioctl.c viaDoSwapBuffers,
 * one copy per cliprect), under the owner section and guard proof of
 * present_plane. No box: the guard proof and idle drain alone. The copy is
 * synchronous (R3D_WINDOW_RELEASE / R3D_WINDOW_ASYNC complete on return) and
 * FRONT stays intact for R3D_WINDOW_REPAINT. A refused box set touches
 * nothing; engine faults are the owner's (unichrome3d_backend.c quarantine). */
static int present_window(void *ctx,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    struct uc_client *m=ctx;
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    if(!fb || drm_window_boxes_check(w,fb,m->config.width,m->config.height)) return -EINVAL;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    return uc3d_mesa_present_rects(m->device,&m->config,fb,plane==CIUKI_DRM_BACK?m->config.back:m->config.front,
                                   rect,drm_window_rects(w,rect));
}
const struct drm_driver unichrome_mesa_drm_driver={5,open_device,close_device,control,transfer,present,present_plane,NULL,present_window /* fx-glwindow; fx-gpuhist round 24 */,
    control_ref,uc_mesa_reply_bytes,NULL /* fx-legacydrm wait_vblank */, NULL /* fx-legacydrm round 5 ages */, NULL /* fx-r300 c24 buffers */};
