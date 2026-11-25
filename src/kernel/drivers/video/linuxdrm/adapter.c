/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: linuxdrm_ciuki_driver, the one V/drm/drm.h driver of
 * every whole Linux module (adapter.h has the wire). A normal kernel file:
 * it includes CiukiOS headers only and reaches the Linux side through the
 * linuxdrm.h seam. */
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "../drm/drm.h"
#include "../render3d.h"
#include "adapter.h"

static const struct linuxdrm_ciuki_owner *registered;

int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *o)
{
    if (!o || !o->service || !o->device || !o->layout) return -EINVAL;
    if (registered && registered != o) return -EBUSY;
    registered = o;
    return 0;
}

void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *o)
{
    if (registered == o) registered = NULL;
}

struct ldrm_client {
    const struct linuxdrm_ciuki_owner *owner;
    struct render3d_service *service;
    struct linuxdrm_file *file;
};

/* QUERY fills the layout and creates nothing; OPEN opens the Linux file.
 * drm_file.pid is 0: the framework names the client's pid only after the
 * open publishes it, and nothing in the layer grants authority by pid. */
static int ld_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *info,
                   void **priv)
{
    const struct linuxdrm_ciuki_owner *o = registered;
    *priv = NULL;
    if (!o || o->service != s) return -ENODEV;
    int e = o->layout(o->ctx, s, a, info);
    if (e || a->kind == CIUKI_DRM_QUERY) return e;
    struct ldrm_client *c = s->host.alloc(s->host.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    memset(c, 0, sizeof(*c));
    c->owner = o;
    c->service = s;
    e = linuxdrm_open(o->device, 0, 0, &c->file);
    if (e) { s->host.free(s->host.ctx, c); return e; }
    *priv = c;
    return 0;
}

/* drm_release; a failed (unwound) release keeps the client (drm.h). */
static int ld_close(void *priv)
{
    struct ldrm_client *c = priv;
    int e = linuxdrm_close(c->file);
    if (e) return e;
    c->service->host.free(c->service->host.ctx, c);
    return 0;
}

static int ld_control(void *priv, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    (void)priv; (void)a; (void)data; (void)bytes;
    return -EOPNOTSUPP;
}

static int ld_control_ref(void *priv, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *r)
{
    struct ldrm_client *c = priv;
    if (r->record_bytes != sizeof(struct ciuki_drm_ioctl_ref) || a->format ||
        r->ioctl.data_address || r->ioctl.data_bytes) return -EINVAL;
    const struct linuxdrm_user user = { r->user->ctx, r->user->read, r->user->write };
    return linuxdrm_ioctl(c->file, a->resource, r->argument, r->argument_bytes, r->ioctl.argument_address, &user);
}

static uint32_t ld_control_out(uint32_t command, const void *record, uint32_t bytes)
{
    (void)record;
    return linuxdrm_ioctl_out(linuxdrm_bound(), command, bytes);
}

static int ld_transfer(void *priv, uint32_t format, uint32_t at, void *data, uint32_t bytes, bool write)
{
    (void)priv; (void)format; (void)at; (void)data; (void)bytes; (void)write;
    return -EOPNOTSUPP;
}

static int ld_present(void *priv, const struct fb_device *fb)
{
    struct ldrm_client *c = priv;
    return c->owner->present ? c->owner->present(c->owner->ctx, c->file, fb) : -EOPNOTSUPP;
}

static int ld_present_plane(void *priv, const struct fb_device *fb, uint32_t plane)
{
    struct ldrm_client *c = priv;
    return c->owner->present_plane ? c->owner->present_plane(c->owner->ctx, c->file, fb, plane) : -EOPNOTSUPP;
}

/* The display worker's poll while the lease is live: the layer's polled
 * progress; nonzero once the module was quarantined (drm_reap faults the
 * service). */
static int ld_poll(void *priv)
{
    struct ldrm_client *c = priv;
    return linuxdrm_poll(c->owner->device);
}

const struct drm_driver linuxdrm_ciuki_driver = {
    .id = 0,   /* the family travels in ciuki_drm_info.driver (the owner's layout); drm.c never reads id */
    .open = ld_open,
    .close = ld_close,
    .control = ld_control,
    .transfer = ld_transfer,
    .present = ld_present,
    .present_plane = ld_present_plane,
    .poll = ld_poll,
    .present_window = NULL,
    .control_ref = ld_control_ref,
    .control_out = ld_control_out,
};
