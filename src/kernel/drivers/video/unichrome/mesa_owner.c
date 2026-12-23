/* SPDX-License-Identifier: MIT; existing-owner registration for the VIA port. */
#include <ciuki/kernel.h>
#include "unichrome3d.h"
#include "mesa_drm.h"
#include "via_drm/uc_via_drm.h"
#include "../drm/drm.h"
#include "ddx.h"
#include "../../../../../third_party/xf86-video-openchrome-0.6.0/ciuki/chrome_port.h"
/* Standalone PIO-owner compositions have no native DDX application service.
 * The canonical module supplies both strong definitions. */
extern int uc_ddx_xvmc(struct uc_engine *,struct chrome_application **,uint32_t,
                        struct ciuki_drm_xvmc *,void *,unsigned,const struct chrome_application_clip *) __attribute__((weak));
extern int uc_ddx_xvmc_close(struct uc_engine *,struct chrome_application *,uint32_t) __attribute__((weak));
struct uc_client {
    struct render3d_service *service;
    struct uc3d_device *device;
    struct uc_mesa_config config;
    struct uc_mesa_drm *drm;
    struct uc_via_file *file;
    void *sarea_map;
    struct chrome_application *application;
    uint32_t application_pid;
    bool media, present_lease;
};
extern int uc3d_media_enter(uint32_t) __attribute__((weak));
extern void uc3d_media_leave(void) __attribute__((weak));
/* drivers/fbdev.c (<ciuki/fbdev.h>): weak for compositions without fbdev. */
extern bool fbdev_stop_task(void) __attribute__((weak));
static bool session_paused(struct uc3d_device *d)
{
    if (!d || !d->engine || !d->engine->drm) return false;
    if (__atomic_load_n(&d->engine->session_away,__ATOMIC_ACQUIRE)) return true;
    struct uc_via_stats stats;uc_via_stats_get(d->engine->drm,&stats);
    return stats.clients_paused;
}
static int paused_error(const struct uc_client *m)
{
    return m->service->recovery_failed && !m->service->recovery_attempting ? -EIO : -EAGAIN;
}
static int media_enter(struct uc_client *m)
{
    if(session_paused(m->device))return paused_error(m);
    bool native=uc3d_media_enter && uc3d_media_leave;
    int e=native ? uc3d_media_enter(m->device->generation) :
        m->device->memory.enter(m->device->memory.ctx,m->device->generation);
    /* The presenter acquisition may have slept behind the VT transition. */
    if(!e && session_paused(m->device)) {
        if(native)uc3d_media_leave();else m->device->memory.leave(m->device->memory.ctx);
        return paused_error(m);
    }
    return e;
}
static void media_leave(struct uc_client *m)
{
    if(uc3d_media_enter && uc3d_media_leave)uc3d_media_leave();
    else m->device->memory.leave(m->device->memory.ctx);
}
static void *allocate(void *ctx,size_t bytes) { struct uc_client *c=ctx;return c->service->host.alloc(c->service->host.ctx,bytes); }
static void deallocate(void *ctx,void *p) { struct uc_client *c=ctx;c->service->host.free(c->service->host.ctx,p); }
static int submit(void *ctx,const uint32_t *p,unsigned n) { struct uc_client *c=ctx;return uc3d_mesa_submit(c->device,&c->config,p,n); }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,void **out)
{
    struct uc3d_device *d=s->device;
    bool media=s->media_open;
    if(!d || !d->qualified || !d->fullsize_qualified || !d->perspective_qualified || d->lost ||
       !uc3d_chip_class(0x1106,d->mesa_chipset) || !a->width || !a->height ||
       a->width>d->mode_width || a->height>d->mode_height || !d->engine || !d->engine->fb || a->format!=d->engine->fb->bpp ||
       (!media && a->levels!=16 && a->levels!=24)) return -EOPNOTSUPP;
    if(session_paused(d))return -EAGAIN;
    struct uc_client *m=s->host.alloc(s->host.ctx,sizeof(*m));if(!m) return -ENOMEM;
    memset(m,0,sizeof(*m));m->service=s;m->device=d;struct uc_mesa_config *c=&m->config;
    m->media=media;m->present_lease=s->screen_lease;
    if(media) {
        c->width=a->width;c->height=a->height;
        *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=5,.chipset=d->mesa_chipset,
            .generation=s->generation,.width=a->width,.height=a->height,.color_bits=a->format};
        if(!d->engine->drm || !uc_ddx_xvmc || !uc_ddx_xvmc_close) { s->host.free(s->host.ctx,m);return -EOPNOTSUPP; }
        if(a->kind==CIUKI_DRM_QUERY) { *out=NULL;s->host.free(s->host.ctx,m);return 0; }
        *out=m;return 0;
    }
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
        .depth_pitch=c->depth_pitch,.texture=c->texture,.texture_bytes=c->texture_bytes,.aperture_pitch=8192,
        /* fx-d3d89 round 3 (abi.h CIUKI_DRM_INFO_PRESENT_PLANE): present_plane serves PRESENT_PLANE. */
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE};
    if(a->kind==CIUKI_DRM_QUERY) { *out=NULL;s->host.free(s->host.ctx,m);return 0; }
    struct uc_mesa_host host={m,allocate,deallocate,submit};m->drm=uc_mesa_create(&host,c);
    int e=m->drm?uc3d_mesa_initialize(d,c):-ENOMEM;
    if(e) { uc_mesa_destroy(m->drm);s->host.free(s->host.ctx,m);return e; }
    struct uc_engine *engine=d->engine;
    if(engine->drm_start) {
        e=d->memory.enter(d->memory.ctx,d->generation);
        if(!e) { e=engine->drm_start(engine,c->heap_first,c->heap_bytes);d->memory.leave(d->memory.ctx); }
        if(!e && engine->drm) { m->file=uc_via_open(engine->drm,m->drm);if(!m->file) e=-ENOMEM; }
        if(e) {
            /* The platform retains a failed master independently; none of
             * this unopened client's RAM has been submitted to the device. */
            if(engine->drm_stop) (void)engine->drm_stop(engine);
            uc_mesa_destroy(m->drm);s->host.free(s->host.ctx,m);return e;
        }
    }
    *out=m;return 0;
}
static int close_device(void *ctx) {
    if(!ctx) return 0;
    struct uc_client *m=ctx;if(m->service->busy || m->service->queued) return -EBUSY;
    struct uc_engine *engine=m->device->engine;
    struct uc_via_stats stats={0};
    if (engine->drm) uc_via_stats_get(engine->drm,&stats);
    bool failed=stats.lost && !stats.recovering && !stats.ring_up &&
        !stats.pinned_pages && !stats.staging_buffers && engine->cpu_safe;
    if(session_paused(m->device) && !failed)return -EBUSY;
    int e=0;
    if(m->application) {
        if(!uc_ddx_xvmc_close)return -EOPNOTSUPP;
        /* As uc3d_mesa_retire: the presenter section is taken whenever it
         * is granted. Only a presenter-owned accelerator stop (mode or
         * recovery admission, power or batch recovery, fbdev_stop_task), which
         * already holds the presenter with submissions stopped, retires the
         * session without it. On a quarantined engine the DDX also requires
         * the stop's cpu_safe proof (review r4); any other refusal keeps the
         * session. fx-chromerec: a stopped lost device (failed) has no
         * presenter section to take; its CPU-only close runs without it. */
        int entered=failed ? 0 : media_enter(m);
        bool held=!failed && !entered;
        if(!failed && !held && !(entered==-EBUSY && fbdev_stop_task && fbdev_stop_task()))return entered;
        e=uc_ddx_xvmc_close(engine,m->application,m->application_pid);
        if(held)media_leave(m);
        if(e)return e;
        m->application=NULL;
    }
    if(m->media) { m->service->host.free(m->service->host.ctx,m);return 0; }
    e=m->sarea_map && engine->drm_map_close ? engine->drm_map_close(m->sarea_map) : 0;
    if(e) return e;
    m->sarea_map=NULL;
    /* A stopped lost device has no live command stream to retire. Its
     * file preclose reclaims CPU allocator records; never submit guards. */
    e=failed ? 0 : uc3d_mesa_retire(m->device,&m->config);if(e) return e;
    if(m->file) { e=uc_via_close(m->file);if(e) return e;m->file=NULL; }
    if(!failed && engine->drm_stop) { e=engine->drm_stop(engine);if(e) return e; }
    struct render3d_service *s=m->service;uc_mesa_destroy(m->drm);s->host.free(s->host.ctx,m);return 0;
}
struct via_call {
    struct uc_client *client;
    unsigned command;
    void *record;
    uint32_t bytes, address, data_bytes;
    const struct uc_mesa_user *user;
};
static int call_via(void *ctx)
{
    struct via_call *c=ctx;
    return uc_via_wire(c->client->file,c->command,c->record,c->bytes,c->address,c->data_bytes,c->user);
}
static int client_wire(struct uc_client *m,unsigned command,void *record,uint32_t bytes,
                       uint32_t address,uint32_t data_bytes,const struct uc_mesa_user *user)
{
    if(command==CIUKI_DRM_IOCTL_MAP || command==CIUKI_DRM_IOCTL_UNMAP) {
        struct uc_engine *engine=m->device->engine;
        if(!m->file || !engine->drm_map_create || !engine->drm_map_control) return -EOPNOTSUPP;
        if(!m->sarea_map) m->sarea_map=engine->drm_map_create(uc_via_sarea(engine->drm));
        if(!m->sarea_map) return -ENOMEM;
        return engine->drm_map_control(m->sarea_map,drm_client_pid(m->service),command,record,bytes);
    }
    if(((command>>8)&255u)==CIUKI_DRM_IOCTL_TYPE) return -ENOTTY;
    if(!m->file) return uc_mesa_wire_ref(m->drm,command,record,bytes,address,data_bytes,user);
    struct via_call c={m,command,record,bytes,address,data_bytes,user};
    /* via_drm.h: CMDBUFFER=8, DMA_BLIT=14. All hardware writers run
     * inside the same save/execute/quiesce/restore transaction as PIO. */
    if(command==8 || command==9 || command==14) return uc3d_mesa_call(m->device,&m->config,call_via,&c);
    return call_via(&c);
}
struct inline_data { const void *data; uint32_t bytes; };
static int inline_read(void *ctx,void *out,uint32_t address,uint32_t bytes)
{
    const struct inline_data *c=ctx;
    if(address!=1 || bytes>c->bytes) return -EFAULT;
    memcpy(out,c->data,bytes);return 0;
}
static int control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t n)
{
    struct uc_client *m=ctx;if(a->format) return -EINVAL;
    if(session_paused(m->device))return paused_error(m);
    if(m->media)return -EOPNOTSUPP;
    if(!m->file) return uc_mesa_wire(m->drm,a->resource,data,n);
    if(a->resource==8 || a->resource==10) {
        struct inline_data c={data,n};const struct uc_mesa_user u={&c,inline_read,NULL};
        return client_wire(m,a->resource,NULL,0,1,n,&u);
    }
    return client_wire(m,a->resource,data,n,0,0,NULL);
}
static int control_ref(void *ctx,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r)
{
    struct uc_client *m=ctx;
    /* The drawable module's clip (drm_window_clip) belongs to this request
     * alone, whatever its outcome: consumed before any refusal, so a refused
     * request never leaves it to a later one (fx-chromefin part 9). */
    struct uc3d_device *d=m->device;
    bool clipped=d->xvmc_clip_valid;d->xvmc_clip_valid=false;
    if(session_paused(m->device))return paused_error(m);
    if(a->format || (a->bytes && a->bytes!=sizeof(r->ioctl))) return -EINVAL;
    if(a->resource==CIUKI_DRM_IOCTL_XVMC) {
        if(!uc_ddx_xvmc)return -EOPNOTSUPP;
        if(!a->bytes || !r->argument || r->argument_bytes!=sizeof(struct ciuki_drm_xvmc) ||
           !r->user || !r->user->read || !r->user->write)return -EINVAL;
        struct ciuki_drm_xvmc request;memcpy(&request,r->argument,sizeof(request));
        uint32_t pid=drm_client_pid(m->service);
        if(!pid || (m->application && m->application_pid!=pid))return -EACCES;
        if(request.bytes!=r->ioctl.data_bytes || request.bytes>R3D_RAM_LIMIT ||
            (request.bytes && !r->ioctl.data_address))return -EINVAL;
        bool output=request.operation==CIUKI_XVMC_ATTRIBUTES ||
            (request.operation>=CIUKI_XVMC_QUERY_VERSION && request.operation<=CIUKI_XVMC_LIST_SUBPICTURES) ||
            (request.operation==CIUKI_XVMC_COPY && !request.format);
        void *payload=NULL;
        if(request.bytes) {
            payload=allocate(m,request.bytes);if(!payload)return -ENOMEM;
            memset(payload,0,request.bytes);
            if(!output && r->user->read(r->user->ctx,payload,r->ioctl.data_address,request.bytes)) {
                deallocate(m,payload);return -EFAULT;
            }
        }
        const struct fb_device *fb=d->engine->fb;
        int32_t boxes[R3D_WINDOW_BOXES][4]={{0,0,fb->width,fb->height}};
        struct chrome_application_clip clip={0,0,m->config.width,m->config.height,1,boxes};
        if(!drm_client_desktop(m->service) && !m->present_lease) {
            if(!clipped) { deallocate(m,payload);return -EACCES; }
            clip.x=d->xvmc_window.x;clip.y=d->xvmc_window.y;clip.count=d->xvmc_window.count;
            for(unsigned i=0;i<clip.count;i++) {
                boxes[i][0]=d->xvmc_window.box[i].x1;boxes[i][1]=d->xvmc_window.box[i].y1;
                boxes[i][2]=d->xvmc_window.box[i].x2;boxes[i][3]=d->xvmc_window.box[i].y2;
            }
        }
        int error=media_enter(m);
        if(!error) {
            error=uc_ddx_xvmc(d->engine,&m->application,pid,&request,payload,request.bytes,&clip);
            if(m->application)m->application_pid=pid;
            media_leave(m);
        }
        if(!error && output && request.bytes &&
            r->user->write(r->user->ctx,r->ioctl.data_address,payload,request.bytes))error=-EFAULT;
        if(!error)memcpy(r->argument,&request,sizeof(request));
        deallocate(m,payload);return error;
    }
    if(m->media)return -EOPNOTSUPP;
    struct uc_mesa_user user={r->user->ctx,r->user->read,r->user->write};
    return client_wire(m,a->resource,a->bytes ? r->argument : NULL,a->bytes ? r->argument_bytes : 0,
                       a->bytes ? r->ioctl.data_address : 0,a->bytes ? r->ioctl.data_bytes : 0,&user);
}
static uint32_t control_out(uint32_t command,const void *record,uint32_t bytes)
{
    (void)record;
    if(command==CIUKI_DRM_IOCTL_MAP) return bytes==sizeof(struct ciuki_drm_map) ? bytes : 0;
    if(command==CIUKI_DRM_IOCTL_XVMC) return bytes==sizeof(struct ciuki_drm_xvmc) ? bytes : 0;
    return uc_via_reply_bytes(command,bytes);
}
static int wait_vblank(void *ctx,struct ciuki_drm_wait_vblank *w)
{
    struct uc_client *m=ctx;if(!m->file) return -EOPNOTSUPP;
    if(session_paused(m->device))return paused_error(m);
    uint32_t wire[4]={w->type,w->sequence,0,0};
    int e=uc_via_wait_vblank(m->file,wire);
    w->type=wire[0];w->sequence=wire[1];w->tval_sec=wire[2];w->tval_usec=wire[3];return e;
}
static int poll(void *ctx)
{ struct uc_client *m=ctx;if(m->file) uc_via_poll(m->device->engine->drm);return 0; }
static int transfer(void *ctx,uint32_t plane,uint32_t at,void *data,uint32_t n,bool write) {
    struct uc_client *m=ctx;if(session_paused(m->device))return paused_error(m);
    return m->media?-EOPNOTSUPP:uc3d_mesa_transfer(m->device,&m->config,plane,at,data,n,write);
}
static int present(void *ctx,const struct fb_device *fb) {
    struct uc_client *m=ctx;if(session_paused(m->device))return paused_error(m);
    return m->media?-EOPNOTSUPP:uc3d_mesa_present(m->device,&m->config,fb);
}
static int present_plane(void *ctx,const struct fb_device *fb,uint32_t plane) {
    struct uc_client *m=ctx;if(session_paused(m->device))return paused_error(m);
    return m->media?-EOPNOTSUPP:uc3d_mesa_present_plane(m->device,&m->config,fb,plane);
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
    if(session_paused(m->device))return paused_error(m);
    if(m->media)return -EOPNOTSUPP;
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    if(!fb || drm_window_boxes_check(w,fb,m->config.width,m->config.height)) return -EINVAL;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    return uc3d_mesa_present_rects(m->device,&m->config,fb,plane==CIUKI_DRM_BACK?m->config.back:m->config.front,
                                   rect,drm_window_rects(w,rect));
}
/* fx-chromerec Part 7 (review r4 finding 1; drm.h drm_driver unlock): the
 * Mesa client's DRM_IOCTL_UNLOCK of its own SAREA lock. Linux v6.1.100
 * drm_legacy_unlock (DRM_AUTH only) frees the lock whatever the device is
 * doing, so neither the owner's session pause nor the module's client
 * admission applies; the module refuses any context but the holder's
 * (uc_via_native_unlock, drm_legacy_lock_free's check). An XvMC media file
 * and a PIO client without a module file hold no kernel lock. */
static int unlock(void *ctx,const void *record,uint32_t bytes)
{
    struct uc_client *m=ctx;
    if(!m || m->media || !m->file) return -EOPNOTSUPP;
    if(!record || bytes!=8) return -EINVAL;
    uint32_t w[2];memcpy(w,record,sizeof(w));
    return w[1] ? -EINVAL : uc_via_native_unlock(m->file,w[0]);
}
const struct drm_driver unichrome_mesa_drm_driver={.id = 5, .open = open_device, .close = close_device,
    .control = control, .transfer = transfer, .present = present, .present_plane = present_plane, .poll = poll,
    .present_window = present_window /* fx-glwindow; fx-gpuhist round 24 */, .control_ref = control_ref,
    .control_out = control_out, .wait_vblank = wait_vblank, .ages = NULL /* fx-legacydrm round 5 ages */,
    .unlock_command = UC_VIA_CORE_UNLOCK, .unlock = unlock};
