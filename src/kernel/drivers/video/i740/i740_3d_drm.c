/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the Intel740 3D session (fx-i740 round 3).
 *
 * The platform glue of the Riva 128 port (riva128/nv3_3d_drm.c): a render3d
 * backend whose struct drm_driver the shared DRM transport (drivers/video/drm/
 * drm.c) drives for the process that owns the display lease. Client
 * authentication is the transport's (lease token, generation, process id, one
 * client per service). The client is the Mesa 6.5.3 i740 renderer through the
 * shared copied device (sdk/mesa/device.c, sdk/mesa-historical/i740/i740_dri.c):
 *   QUERY     the layout only; OPEN the durable attempt marker, then
 *             i740_3d_open (planes after the DDX's offscreen end, batch pages,
 *             AGP texture range) inside the presenter section.
 *   CONTROL   one stream (I740_DRM_CMD_SUBMIT), copied once by the transport,
 *             verified and executed from the kernel's batch buffers, or the
 *             idle proof (I740_DRM_CMD_IDLE).
 *   UPLOAD/READ  bounded copies between the client's buffers and a plane
 *             (packed rows, the shared client's spans) or the AGP texture range
 *             (CIUKI_DRM_AGP_TEXTURE): the client has no mapping of either.
 *   PRESENT   the front plane is the scanout (the client's swap packet already
 *             copied the frame); PRESENT_PLANE BACK is the kernel's own copy.
 *   CLOSE/stop   revoke, idle proof, 2D hand-back, memory returned, the marker.
 * Windowed drawables are refused (no present_window). */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "../render3d.h"
#include "../drm/drm.h"
#include "gl3d.h"
#include "i740_3d_drm.h"

struct i740_client {
    struct render3d_service *service;
    unsigned token, generation;  /* the client token (the display lease) and session generation */
    bool open, marker;
    const uint8_t *scope;        /* the transport's copy of the request, valid inside one control */
    unsigned scope_bytes;
};
static struct i740_client rec;
static struct {
    struct render3d_service *consumer;
    uint32_t generation;
    bool lost, stopping;
} plat;

static int scope_copy(void *ctx, void *kernel, const void *client, unsigned bytes)
{
    struct i740_client *c = ctx;
    const uint8_t *p = client;
    if (!c->scope || p < c->scope || bytes > c->scope_bytes ||
        (unsigned)(p - c->scope) > c->scope_bytes - bytes) return -EFAULT;
    memcpy(kernel, p, bytes);
    return 0;
}

static void fill_info(struct ciuki_drm_info *info, uint32_t generation, const struct i740_3d_layout *l)
{
    uint32_t plane = l->pitch * l->height;
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = I740_DRM_DRIVER_ID,
        .chipset = I740_DRM_CHIPSET, .generation = generation, .width = l->width, .height = l->height,
        .color_bits = 16, .depth_bits = 16,
        /* the client's planes are its local-memory heap; no local texture heap (the
         * i740 textures from AGP memory only) */
        .heap_first = l->back, .heap_bytes = l->depth + plane - l->back,
        .front = l->front, .back = l->back, .depth = l->depth, .color_pitch = l->pitch, .depth_pitch = l->pitch,
        .texture = 0, .texture_bytes = 0, .aperture_pitch = l->width * 4u,
        .agp_texture = l->texture_bus, .agp_texture_bytes = l->texture_bytes};
}

static int drm_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                    struct ciuki_drm_info *info, void **private)
{
    struct i740_3d_layout l;
    struct i740_3d_lease lease;
    struct vfs *vfs = 0;
    int e;
    *private = 0;
    /* The desktop's animation client never uses this family (it draws on the CPU path). */
    if (a->token == CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    e = i740_3d_query(&l);
    if (e) return e;
    /* The 3D surfaces are the whole screen: a context of another size is the software's. */
    if (a->width != l.width || a->height != l.height) return -EOPNOTSUPP;
    fill_info(info, s->generation, &l);
    if (a->kind == CIUKI_DRM_QUERY) return 0;
    if (rec.open || plat.consumer != s || plat.lost) return -EBUSY;
    i740_3d_bound_vfs(&vfs);
    if (!vfs) return -ENODEV;
    e = i740_3d_attempt_begin(vfs);
    if (e) return e;
    e = i740_3d_enter(s->generation);
    if (!e) {
        struct i740_3d_client client = {.ctx = &rec, .copy_from = scope_copy};
        rec = (struct i740_client){.service = s, .token = a->token};
        e = i740_3d_open(a->token, &client, &lease);
        i740_3d_leave();
    }
    if (e) {
        rec = (struct i740_client){0};
        (void)i740_3d_attempt_end(vfs); /* a refused end stays owed: attempt_retire / the next open */
        return e;
    }
    fill_info(info, s->generation, &lease.layout); /* the bound AGP range's bus address */
    rec.generation = lease.generation;
    rec.open = rec.marker = true;
    *private = &rec;
    return 0;
}

static int drm_close(void *private)
{
    struct i740_client *c = private;
    int e;
    if (c != &rec) return -EINVAL;
    if (!c->open) return 0;
    if (plat.stopping) e = i740_3d_close(c->token, c->generation);
    else {
        e = i740_3d_enter(c->service->generation);
        if (!e) { e = i740_3d_close(c->token, c->generation); i740_3d_leave(); }
    }
    if (e) return e;
    c->open = false;
    if (c->marker && !plat.stopping) {
        struct vfs *vfs = 0;
        i740_3d_bound_vfs(&vfs);
        if (vfs && !i740_3d_attempt_end(vfs)) c->marker = false;
        /* otherwise the marker is owed: i740_attempt_retire clears it outside the presenter */
    }
    return 0;
}

/* A failure that left the engine in an unknown state ends the device for this boot. */
static int settle(int e)
{
    if (e == -EBUSY && !i740_3d_available(plat.generation)) e = -EIO; /* mid-stream stall: quarantined */
    if (e == -EIO && plat.consumer) {
        plat.lost = true;
        render3d_device_lost(plat.consumer);
    }
    return e;
}

static int drm_control(void *private, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct i740_client *c = private;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    switch (a->resource) {
    case I740_DRM_CMD_SUBMIT:
        if (!data || !bytes || bytes % 4u || bytes / 4u > I740_3D_MAX_DWORDS) return -EINVAL;
        e = i740_3d_enter(c->service->generation);
        if (e) return settle(e);
        c->scope = data; c->scope_bytes = bytes;
        e = i740_3d_submit(c->token, c->generation, data, bytes / 4u);
        c->scope = 0; c->scope_bytes = 0;
        i740_3d_leave();
        return settle(e);
    case I740_DRM_CMD_IDLE:
        if (bytes) return -EINVAL;
        e = i740_3d_enter(c->service->generation);
        if (e) return settle(e);
        e = i740_3d_idle(c->token, c->generation);
        i740_3d_leave();
        return settle(e);
    default:
        return -ENOTTY;
    }
}

static int drm_transfer(void *private, uint32_t region, uint32_t offset, void *data, uint32_t bytes, bool write)
{
    struct i740_client *c = private;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    e = i740_3d_enter(c->service->generation);
    if (e) return settle(e);
    e = i740_3d_transfer(c->token, c->generation, region, offset, data, bytes, write);
    i740_3d_leave();
    return e;
}

static int present(struct i740_client *c, const struct fb_device *fb, uint32_t plane)
{
    int e;
    if (c != &rec || !c->open) return -EACCES;
    if (!fb || fb->generation != c->service->generation) return -EOPNOTSUPP;
    e = i740_3d_enter(c->service->generation);
    if (e) return settle(e);
    e = i740_3d_present_plane(c->token, c->generation, plane);
    i740_3d_leave();
    return settle(e);
}
static int drm_present(void *private, const struct fb_device *fb) { return present(private, fb, CIUKI_DRM_FRONT); }
static int drm_present_plane(void *private, const struct fb_device *fb, uint32_t plane)
{ return present(private, fb, plane); }

const struct drm_driver i740_drm_driver = {
    .id = I740_DRM_DRIVER_ID, .open = drm_open, .close = drm_close, .control = drm_control,
    .transfer = drm_transfer, .present = drm_present, .present_plane = drm_present_plane,
};

/* ---- the render3d backend (DRM only, like Riva 128's) ------------------ */
static bool backend_qualified(void *device, uint32_t generation)
{
    (void)device;
    return plat.consumer && !plat.lost && plat.generation == generation && i740_3d_available(generation);
}
static void backend_quarantine(void *device) { (void)device; plat.lost = true; }
static int backend_attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    struct i740_3d_layout l;
    if (!i740_3d_available(generation) || i740_3d_query(&l)) return -ENODEV;
    if (plat.consumer && plat.consumer != s && rec.open) return -ENODEV;
    plat.generation = generation;
    plat.lost = false;
    render3d_init(s, host, generation, i740_3d_backend(), &plat, (struct render3d_extent){0, 0});
    plat.consumer = s;
    return 0;
}
static void backend_detach(struct render3d_service *s, void *device)
{
    (void)device;
    if (plat.consumer == s) plat.consumer = 0;
}
const struct render3d_backend *i740_3d_backend(void)
{
    static const struct render3d_backend backend = {
        .drm = &i740_drm_driver, .features = 0, .qualified = backend_qualified,
        .quarantine = backend_quarantine, .attach = backend_attach, .detach = backend_detach};
    return &backend;
}

/* The owner's stop (presenter held), the Riva 128 pattern: the client closes as its
 * CLOSE closes it (the marker is owed to attempt_retire: no file I/O under the
 * presenter), the service closes, this generation's qualification ends. */
int i740_3d_drm_stop(void)
{
    struct render3d_service *s = plat.consumer;
    int e = 0;
    plat.generation = 0;
    if (!s) return 0;
    if (!render3d_drm_exclude(s)) return -EBUSY;
    if (__atomic_load_n(&s->drm_users, __ATOMIC_SEQ_CST)) e = -EBUSY;
    else {
        plat.stopping = true;
        e = drm_close_excluded(s);
        plat.stopping = false;
    }
    render3d_drm_unexclude(s);
    if (e) {
        if (!render3d_close_retained(s, e)) return e;
        s->admission = false;
        return 0;
    }
    {
        int closed = render3d_close(s);
        if (closed && render3d_close_retained(s, closed)) s->admission = false;
    }
    return 0;
}
