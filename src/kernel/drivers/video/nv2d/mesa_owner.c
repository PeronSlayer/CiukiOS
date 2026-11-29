/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: DRM driver id 8 of the shared dispatcher on the nv2d
 * owner. OPEN loads the Linux v3.3 nouveau port (nv_mesa_create: the
 * original module load, the display server's DRI2 buffers and 2D channel),
 * CONTROL runs one copied wire request through the original ioctl handlers,
 * PRESENT copies the front buffer to the leased scanout with the 2D engine,
 * CLOSE unloads it and gives the engines back to the 2D owner. BO data
 * travels as copied CONTROL requests (BO_WRITE/BO_READ), so TRANSFER is
 * refused, as in the client glue of sdk/mesa/drivers/nouveau. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "../render3d.h"
#include "../drm/drm.h"
#include "mesa_owner.h"
#include "../../../../../sdk/mesa/drivers/nouveau/protocol.h"

struct client {
    struct render3d_service *service;
    struct nv_mesa_owner *owner;
    struct nv_mesa *nv;
    struct nv_mesa_config config;
    bool checked, admitted;
    bool borrowed;
};

static void quarantine(struct client *c)
{
    c->owner->ready = 0;
    c->service->admission = false;
    c->service->quarantined = true;
    c->service->faulted = true;
    if (c->service->backend->quarantine) c->service->backend->quarantine(c->service->device);
}

/* mesalock (docs/validation/mesalock.md): each DRM operation that reaches the
 * engines is one presenter 3D section of the owner. A refused section touched
 * nothing and is returned as is, without quarantine. */
static int section(struct nv_mesa_owner *o) { return o->enter ? o->enter(o->ctx) : 0; }
static void unsection(struct nv_mesa_owner *o) { if (o->leave) o->leave(o->ctx); }

static int open_device(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i,
                       void **out)
{
    struct nv_mesa_owner *o = s->device;
    if (!o || !o->ready || o->generation != s->generation || !o->io || !o->begin || !o->end ||
        (a->format != 16 && a->format != 32) || (a->levels != 16 && a->levels != 24) ||
        !a->width || !a->height || a->width > 2048 || a->height > 2048 ||
        s->heap_first >= s->heap_end || (s->heap_first & 4095u) || (s->heap_end & 4095u)) return -EOPNOTSUPP;
    uint32_t cpp = a->format / 8u, zcpp = a->levels == 16 ? 2u : 4u;
    uint32_t pitch = (a->width * cpp + 63u) & ~63u, zpitch = (a->width * zcpp + 63u) & ~63u;
    uint32_t end = s->heap_end > NV_MESA_INFO_LIMIT ? NV_MESA_INFO_LIMIT : s->heap_end;
    if (s->heap_first >= end) return -ENOMEM;
    /* The DRI2 buffers are GEM objects named 1, 2, 3 (wire.h); their VRAM
     * offsets belong to TTM, so the layout carries the pitches only. */
    *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = NV_MESA_DRIVER_ID, .chipset = o->pci_device,
        .generation = s->generation, .width = a->width, .height = a->height, .color_bits = a->format,
        .depth_bits = a->levels, .heap_first = s->heap_first, .heap_bytes = end - s->heap_first,
        .color_pitch = pitch, .depth_pitch = zpitch, .aperture_pitch = a->width * 4u};
    if (a->kind == CIUKI_DRM_QUERY) { *out = NULL; return 0; }
    struct client *c = s->host.alloc(s->host.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    memset(c, 0, sizeof(*c));
    c->service = s;
    c->owner = o;
    c->config = (struct nv_mesa_config){.pci_device = o->pci_device, .width = a->width, .height = a->height,
                                        .cpp = cpp, .zcpp = zcpp};
    int armed = o->session_begin ? o->session_begin(o->ctx) : 0;
    if (armed) { s->host.free(s->host.ctx, c); return armed; }
    int e = section(o);
    if (e) {
        /* No hardware access; cancel this fresh BEGIN without blaming it. */
        int cancel = o->session_end ? o->session_end(o->ctx, 1) : 0;
        s->host.free(s->host.ctx, c);
        return cancel ? cancel : e;
    }
    if (o->borrow) {
        e = o->return_device ? o->borrow(o->ctx, &c->config, &c->nv) : -EOPNOTSUPP;
        if (!e) c->borrowed = true;
    } else e = o->begin(o->ctx, &c->config);
    if (e) {
        unsection(o);
        if (e == -EIO) quarantine(c);
        if (o->session_end) (void)o->session_end(o->ctx, 0);
        s->host.free(s->host.ctx, c); return e;
    }
    if (!c->borrowed) e = nv_mesa_create(o->io, &c->config, &c->nv);
    unsection(o);
    if (e) {
        int cleanup = o->end(o->ctx, e == -EIO);
        if (cleanup || e == -EIO) { quarantine(c); e = -EIO; }
        if (o->session_end) (void)o->session_end(o->ctx, 0);
        s->host.free(s->host.ctx, c);
        return e;
    }
    *out = c;
    return 0;
}

static int close_device(void *ctx)
{
    struct client *c = ctx;
    if (!c) return 0;
    if (c->service->busy || c->service->queued) return -EBUSY;
    int e = section(c->owner);
    if (e) return e; /* refused: the port stays loaded, untouched */
    if (c->borrowed) {
        e = c->owner->return_device(c->owner->ctx, c->nv);
        unsection(c->owner);
        if (e) { if (e == -EIO) quarantine(c); return e; }
        e = c->owner->session_end ? c->owner->session_end(c->owner->ctx, c->admitted) : 0;
        if (e) { quarantine(c); return e; }
        c->service->host.free(c->service->host.ctx, c);
        return 0;
    }
    int lost = nv_mesa_destroy(c->nv) != 0;
    unsection(c->owner);
    c->nv = NULL;
    if (c->owner->end(c->owner->ctx, lost) || lost) { quarantine(c); return -EIO; } /* client retained */
    int marker = c->owner->session_end ? c->owner->session_end(c->owner->ctx, c->admitted) : 0;
    if (marker) { quarantine(c); return marker; }
    c->service->host.free(c->service->host.ctx, c);
    return 0;
}

/* Only the transport-validated client may finish its provisional check.
 * The port validates the copied record and kernel-observed evidence first.
 * No disk I/O is allowed in this notification (CONTROL can run under stop). */
static void checked(struct client *c, uint32_t command, const void *data, uint32_t bytes, int error)
{
    if (command != CM_NOUVEAU_ADMISSION || error || bytes != sizeof(struct cm_nouveau_wire) + sizeof(int32_t)) return;
    int32_t result;
    memcpy(&result, (const uint8_t *)data + sizeof(struct cm_nouveau_wire), sizeof(result));
    c->checked = true;
    c->admitted = !result;
    if (c->owner->checked) c->owner->checked(c->owner->ctx, result);
}

static int control(void *ctx, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct client *c = ctx;
    if (a->format) return -EINVAL;
    if (a->resource == CM_NOUVEAU_ADMISSION && c->checked) return -EINVAL;
    if (c->checked && !c->admitted) return -EACCES;
    int e = section(c->owner);
    if (e) return e;
    e = nv_mesa_wire(c->nv, a->resource, data, bytes);
    checked(c, a->resource, data, bytes, e);
    unsection(c->owner);
    if (e == -EIO) quarantine(c);
    return e;
}

/* fx-q3cpu round 5: CONTROL_REF (ciuki_drm_ioctl_ref) in the calling
 * thread: the argument is the transport's copy, the pointers and the data
 * range are the caller's, copied by the port through r->user. */
static int control_ref(void *ctx, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *r)
{
    struct client *c = ctx;
    if (a->format || a->bytes != sizeof(r->ioctl)) return -EINVAL;
    if (a->resource == CM_NOUVEAU_ADMISSION && c->checked) return -EINVAL;
    if (c->checked && !c->admitted) return -EACCES;
    struct nv_mesa_user user = {r->user->ctx, r->user->read, r->user->write};
    int e = section(c->owner);
    if (e) return e;
    e = nv_mesa_control_ref(c->nv, a->resource, r->argument, r->argument_bytes, r->ioctl.data_address,
                            r->ioctl.data_bytes, &user);
    checked(c, a->resource, r->argument, r->argument_bytes, e);
    unsection(c->owner);
    if (e == -EIO) quarantine(c);
    return e;
}

static int transfer(void *ctx, uint32_t plane, uint32_t at, void *data, uint32_t bytes, bool write)
{
    (void)ctx; (void)plane; (void)at; (void)data; (void)bytes; (void)write;
    return -EINVAL;
}

static int present(void *ctx, const struct fb_device *fb)
{
    struct client *c = ctx;
    const struct nv_mesa_config *k = &c->config;
    if (!c->admitted) return -EACCES;
    /* The leased scanout is the owner's (offset and pitch from begin). */
    if (!fb || fb->generation != c->owner->generation || fb->bpp != k->cpp * 8u || fb->width < k->width ||
        fb->height < k->height || fb->pitch != k->scanout_pitch) return -EACCES;
    int e = section(c->owner);
    if (e) return e;
    e = nv_mesa_present(c->nv);
    unsection(c->owner);
    if (e == -EIO) quarantine(c);
    return e;
}

static int present_plane(void *ctx, const struct fb_device *fb, uint32_t plane)
{
    /* A single-buffered context renders into the DRI2 front buffer. */
    return plane == CIUKI_DRM_FRONT ? present(ctx, fb) : -EOPNOTSUPP;
}

static int poll(void *ctx)
{
    struct client *c = ctx;
    /* A refused poll section is skipped; the next poll runs it. */
    if (section(c->owner)) return 0;
    int e = nv_mesa_poll(c->nv);
    unsection(c->owner);
    if (e) quarantine(c);
    return e;
}

const struct drm_driver nv_mesa_drm_driver = {NV_MESA_DRIVER_ID, open_device, close_device, control, transfer,
                                              present, present_plane, poll,NULL /* fx-glwindow present_window */,
                                              control_ref, nv_mesa_reply_bytes,NULL /* fx-legacydrm wait_vblank */, NULL /* fx-legacydrm round 5 ages */};
