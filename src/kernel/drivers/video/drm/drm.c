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
        if(bytes!=sizeof(struct ciuki_drm_info) || c || s->busy || s->queued) return -EBUSY;
        for(unsigned i=0;i<R3D_CONTEXTS;i++) if(s->contexts[i].live && s->contexts[i].hardware) return -EBUSY;
        if(!a->width || !a->height || a->width>fb->width || a->height>fb->height) return -EINVAL;
        if(a->kind==CIUKI_DRM_OPEN && s->next_handle==UINT32_MAX) return -ENOSPC;
        c=s->host.alloc(s->host.ctx,sizeof(*c)); if(!c) return -ENOMEM;
        memset(c,0,sizeof(*c)); c->driver=s->backend->drm;
        int e=s->backend->reserve ? s->backend->reserve(s->device) : 0;
        if(e) { s->host.free(s->host.ctx,c); return e; }
        e=c->driver->open(s,a,&c->info,&c->private);
        if(e) { if(s->backend->unreserve) s->backend->unreserve(s->device); s->host.free(s->host.ctx,c); return e; }
        c->pid=pid; c->token=a->token; c->generation=a->generation;
        c->handle=++s->next_handle; s->drm=c; a->context=c->handle;
        memcpy(data,&c->info,sizeof(c->info)); return 0;
    }
    if(!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context) return -EACCES;
    switch(a->kind) {
    case CIUKI_DRM_CLOSE: return bytes ? -EINVAL : drm_close_service(s);
    case CIUKI_DRM_CONTROL: return c->driver->control(c->private,a,data,bytes);
    /* fx-q3cpu round 3: data is the transport's drm_control_ref, never the
     * caller's bytes; the record it holds is valid when bytes is its size. */
    case CIUKI_DRM_CONTROL_REF:
        if(bytes && bytes!=sizeof(struct ciuki_drm_cmdbuf_ref)) return -EINVAL;
        if(!data || !((const struct drm_control_ref *)data)->user) return -EINVAL;
        return c->driver->control_ref ? c->driver->control_ref(c->private,a,data) : -EOPNOTSUPP;
    case CIUKI_DRM_UPLOAD: case CIUKI_DRM_READ:
        return c->driver->transfer(c->private,a->format,a->resource,data,bytes,a->kind==CIUKI_DRM_UPLOAD);
    case CIUKI_DRM_PRESENT: return bytes ? -EINVAL : c->driver->present(c->private,fb);
    case CIUKI_DRM_PRESENT_PLANE:
        if(bytes || (a->resource!=CIUKI_DRM_FRONT && a->resource!=CIUKI_DRM_BACK)) return -EINVAL;
        return c->driver->present_plane ? c->driver->present_plane(c->private,fb,a->resource) : -EOPNOTSUPP;
    default: return -EINVAL;
    }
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
