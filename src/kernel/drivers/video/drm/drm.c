/* SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "drm.h"
#include "../render3d.h"
struct drm_client {
    const struct drm_driver *driver;
    void *private;
    uint32_t pid,token,generation,handle;
    struct ciuki_drm_info info;
    /* fx-anim3d: the desktop's own animation client (CIUKI_DRM_DESKTOP_TOKEN):
     * it holds the heap only while a window animation draws and yields to
     * any other client (drm_yield_desktop). */
    bool desktop;
};
int drm_close_service(struct render3d_service *s) {
    struct drm_client *c=s->drm;
    if(!c) return 0;
    int e=c->driver->close(c->private);
    if(e) return e;
    s->drm=0;
    if(s->backend->unreserve) s->backend->unreserve(s->device);
    s->host.free(s->host.ctx,c); return 0;
}
bool drm_client_owned(const struct render3d_service *s,uint32_t pid) {
    const struct drm_client *c=s->drm; return c && c->pid==pid;
}
uint32_t drm_client_pid(const struct render3d_service *s) {
    const struct drm_client *c=s->drm; return c ? c->pid : 0;
}
bool drm_client_desktop(const struct render3d_service *s) {
    const struct drm_client *c=s ? s->drm : 0; return c && c->desktop;
}
/* fx-anim3d: another process opens the device (a game's lease, a windowed GL
 * client) or a hardware render3d context starts: the desktop's animation
 * client is closed first, as an X server's own 3D use never keeps a DRI
 * client from the hardware lock. Its next request is refused (EACCES: no
 * client) and the desktop shows the rest of its motion on the CPU path.
 * 0: no desktop client is left; otherwise the close's error (an engine that
 * did not prove idle keeps everything, as any refused close). */
static struct drm_desktop_yields yields;
int drm_yield_desktop(struct render3d_service *s,const char *why) {
    struct drm_client *c=s ? s->drm : 0;
    if(!c || !c->desktop) return 0;
    uint32_t pid=c->pid;
    int e=drm_close_service(s);
    yields.count++; yields.pid=pid; yields.error=e; yields.why=why;
    return e;
}
void drm_desktop_yields(struct drm_desktop_yields *out) { *out=yields; }
int drm_dispatch(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                 void *data,uint32_t bytes,const struct fb_device *fb,bool lease_verified) {
    /* QUERY is metadata only. The nominated owner's QUERY branch plans a
     * layout without opening a client or reserving/clearing its heap. It is
     * valid while another process owns the display and grants no authority. */
    if(a->kind==CIUKI_DRM_QUERY) {
        if(!fb || !pid || !s || !s->backend || !s->backend->drm ||
            !s->admission || s->quarantined || s->busy ||
            fb->generation!=s->generation ||
            !s->backend->qualified(s->device,s->generation)) return -EACCES;
        if(bytes!=sizeof(struct ciuki_drm_info) || bytes!=a->bytes || !data ||
            a->context || (a->generation && a->generation!=s->generation) || !a->width || !a->height ||
            a->width>fb->width || a->height>fb->height) return -EINVAL;
        /* fx-anim3d: the desktop asks before a window animation; it never
         * displaces a client (OPEN would yield to one, not take from it). */
        if(a->token==CIUKI_DRM_DESKTOP_TOKEN) {
            if(s->drm) return -EBUSY;
            for(unsigned i=0;i<R3D_CONTEXTS;i++) if(s->contexts[i].live && s->contexts[i].hardware) return -EBUSY;
        }
        struct ciuki_drm_info info={0};
        void *private=NULL;
        int e=s->backend->drm->open(s,a,&info,&private);
        if(e) return e;
        if(private) { s->backend->drm->close(private); return -EIO; }
        memcpy(data,&info,sizeof(info));return 0;
    }
    if(!fb || !lease_verified || !pid || !a->token || !s || !s->backend || !s->backend->drm ||
        a->generation!=s->generation || !s->admission || s->quarantined ||
        !s->backend->qualified(s->device,s->generation)) return -EACCES;
    if(bytes!=a->bytes || (bytes && !data)) return -EINVAL;
    struct drm_client *c=s->drm;
    if(a->kind==CIUKI_DRM_OPEN) {
        bool desktop=a->token==CIUKI_DRM_DESKTOP_TOKEN;
        if(c && c->desktop && !(desktop && c->pid==pid)) {
            if(drm_yield_desktop(s,"open")) return -EBUSY;
            c=s->drm;
        }
        if(bytes!=sizeof(struct ciuki_drm_info) || c || s->busy || s->queued) return -EBUSY;
        for(unsigned i=0;i<R3D_CONTEXTS;i++) if(s->contexts[i].live && s->contexts[i].hardware) return -EBUSY;
        if(!a->width || !a->height || a->width>fb->width || a->height>fb->height) return -EINVAL;
        if(a->kind==CIUKI_DRM_OPEN && s->next_handle==UINT32_MAX) return -ENOSPC;
        c=s->host.alloc(s->host.ctx,sizeof(*c)); if(!c) return -ENOMEM;
        memset(c,0,sizeof(*c)); c->driver=s->backend->drm;
        /* fx-anim3d round 5 (abi.h): the desktop's client names the
         * off-screen rows its 2D cache keeps; the reserve claims the rest. */
        s->keep_rows=desktop ? a->resource : 0;
        int e=s->backend->reserve ? s->backend->reserve(s->device) : 0;
        if(e) { s->keep_rows=0; s->host.free(s->host.ctx,c); return e; }
        e=c->driver->open(s,a,&c->info,&c->private);
        s->keep_rows=0;
        if(e) { if(s->backend->unreserve) s->backend->unreserve(s->device); s->host.free(s->host.ctx,c); return e; }
        c->pid=pid; c->token=a->token; c->generation=a->generation; c->desktop=desktop;
        c->handle=++s->next_handle; s->drm=c; a->context=c->handle;
        memcpy(data,&c->info,sizeof(c->info)); return 0;
    }
    if(!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context) return -EACCES;
    switch(a->kind) {
    case CIUKI_DRM_CLOSE: return bytes ? -EINVAL : drm_close_service(s);
    case CIUKI_DRM_CONTROL: return c->driver->control(c->private,a,data,bytes);
    /* fx-q3cpu round 3: data is the transport's drm_control_ref, never the
     * caller's bytes; the record it holds is valid when bytes is its size.
     * fx-q3cpu round 5: Savage's ciuki_drm_cmdbuf_ref or, for the other
     * ports, a ciuki_drm_ioctl_ref whose argument the transport copied. */
    case CIUKI_DRM_CONTROL_REF: {
        const struct drm_control_ref *r=data;
        if(bytes && bytes!=sizeof(struct ciuki_drm_cmdbuf_ref) && bytes!=sizeof(struct ciuki_drm_ioctl_ref)) return -EINVAL;
        if(!r || !r->user || r->record_bytes!=bytes) return -EINVAL;
        if(bytes==sizeof(struct ciuki_drm_ioctl_ref) &&
           (r->argument_bytes!=r->ioctl.argument_bytes || (r->argument_bytes && !r->argument))) return -EINVAL;
        return c->driver->control_ref ? c->driver->control_ref(c->private,a,data) : -EOPNOTSUPP;
    }
    case CIUKI_DRM_UPLOAD: case CIUKI_DRM_READ:
        return c->driver->transfer(c->private,a->format,a->resource,data,bytes,a->kind==CIUKI_DRM_UPLOAD);
    case CIUKI_DRM_PRESENT: return bytes ? -EINVAL : c->driver->present(c->private,fb);
    case CIUKI_DRM_PRESENT_PLANE:
        if(bytes || (a->resource!=CIUKI_DRM_FRONT && a->resource!=CIUKI_DRM_BACK)) return -EINVAL;
        return c->driver->present_plane ? c->driver->present_plane(c->private,fb,a->resource) : -EOPNOTSUPP;
    default: return -EINVAL;
    }
}

/* fx-q3cpu round 5: Linux v6.1.100 drm_ioctl copies out_size bytes of
 * kdata back after drm_ioctl_kernel, whatever the handler returned (also
 * after its permission refusal); out_size comes from the driver's ioctl
 * table, never from the handler. Here the table is the driver's
 * control_out, consulted under the service reservation. */
uint32_t drm_control_out(const struct render3d_service *s,uint32_t command,const void *record,uint32_t bytes)
{
    const struct drm_driver *d=s && s->backend ? s->backend->drm : 0;
    uint32_t n=d && d->control_out && record && bytes ? d->control_out(command,record,bytes) : 0;
    return n<bytes ? n : bytes;
}

int drm_present_window(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                       const struct fb_device *fb,const struct render3d_window *w)
{
    if(!fb || !w || !pid || !a->token || !s || !s->backend || !s->backend->drm ||
        a->generation!=s->generation || !s->admission || s->quarantined ||
        !s->backend->qualified(s->device,s->generation)) return -EACCES;
    struct drm_client *c=s->drm;
    if(!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context) return -EACCES;
    if(a->bytes || (a->resource!=CIUKI_DRM_FRONT && a->resource!=CIUKI_DRM_BACK)) return -EINVAL;
    return c->driver->present_window ? c->driver->present_window(c->private,fb,a->resource,w) : -EOPNOTSUPP;
}
void drm_reap(struct render3d_service *s,bool (*lease_live)(uint32_t,uint32_t,uint32_t))
{
    struct drm_client *c=s->drm;
    if(c && !lease_live(c->pid,c->token,c->generation)) {
        int e=drm_close_service(s);
        if(e) { s->quarantined=true; s->admission=false; }
    } else if (c && c->driver->poll) {
        int e=c->driver->poll(c->private);
        if(e) { s->quarantined=true; s->admission=false; }
    }
}
