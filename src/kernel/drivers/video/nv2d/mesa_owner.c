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

struct client {
    struct render3d_service *service;
    struct nv_mesa_owner *owner;
    struct nv_mesa *nv;
    struct nv_mesa_config config;
};

static void quarantine(struct client *c)
{
    c->owner->ready = 0;
    c->service->admission = false;
    c->service->quarantined = true;
    if (c->service->backend->quarantine) c->service->backend->quarantine(c->service->device);
}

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
    int e = o->begin(o->ctx, &c->config);
    if (e) { s->host.free(s->host.ctx, c); return e; }
    e = nv_mesa_create(o->io, &c->config, &c->nv);
    if (e) {
        if (o->end(o->ctx, 0)) quarantine(c);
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
    int lost = nv_mesa_destroy(c->nv) != 0;
    c->nv = NULL;
    if (c->owner->end(c->owner->ctx, lost) || lost) { quarantine(c); return -EIO; } /* client retained */
    c->service->host.free(c->service->host.ctx, c);
    return 0;
}

static int control(void *ctx, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct client *c = ctx;
    return a->format ? -EINVAL : nv_mesa_wire(c->nv, a->resource, data, bytes);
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
    /* The leased scanout is the owner's (offset and pitch from begin). */
    if (!fb || fb->generation != c->owner->generation || fb->bpp != k->cpp * 8u || fb->width < k->width ||
        fb->height < k->height || fb->pitch != k->scanout_pitch) return -EACCES;
    return nv_mesa_present(c->nv);
}

static int present_plane(void *ctx, const struct fb_device *fb, uint32_t plane)
{
    /* A single-buffered context renders into the DRI2 front buffer. */
    return plane == CIUKI_DRM_FRONT ? present(ctx, fb) : -EOPNOTSUPP;
}

static int poll(void *ctx)
{
    struct client *c = ctx;
    int e = nv_mesa_poll(c->nv);
    if (e) quarantine(c);
    return e;
}

const struct drm_driver nv_mesa_drm_driver = {NV_MESA_DRIVER_ID, open_device, close_device, control, transfer,
                                              present, present_plane, poll};
