/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the CyberBlade i1 3D session (fx-tridentxp).
 *
 * The same platform glue as the Savage, R300 and Riva 128 ports (nv3_3d_drm.c): a
 * render3d backend whose struct drm_driver the shared DRM transport
 * (drivers/video/drm/drm.c) drives for the process that owns the display lease. Client
 * authentication is the transport's own (lease token, generation, process id, one client
 * per service); this file never sees a process pointer.
 *   OPEN      trident_3d_open (VRAM partition, claim, kernel view) inside the presenter
 *             section; QUERY plans the layout only.
 *   CONTROL   one verified stream (TRIDENT_DRM_CMD_SUBMIT) or the idle proof, copied once
 *             by the transport, verified and executed by i1_3d.c.
 *   UPLOAD/READ  bounded copies between the client's buffers and a plane of the leased
 *             VRAM through the kernel's own view: the client has no mapping of the VRAM.
 *   CLOSE/stop   revoke, idle proof, 2D re-arm, claim release.
 * Windowed drawables are refused (no present_window): the swap of the Mesa module is its
 * own checked blit into the full-screen front buffer. Docs:
 * docs/design/gpu-historical-ports.md, "Round 17". */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "../render3d.h"
#include "../drm/drm.h"
#include "gl3d.h"
#include "i1_3d_drm.h"

struct tri_client {
    struct render3d_service *service;
    unsigned token, generation;
    bool open;
    const uint8_t *scope;       /* the transport's copy of the request, valid inside one control */
    unsigned scope_bytes;
};
static struct tri_client rec;
static struct {
    struct render3d_service *consumer;
    uint32_t generation;
    bool lost, stopping;
} plat;

/* The one scoped copy the owner makes: only from the request the transport copied. */
static int scope_copy(void *ctx, void *kernel, const void *client, unsigned bytes)
{
    struct tri_client *c = ctx;
    const uint8_t *p = client;
    if (!c->scope || p < c->scope || bytes > c->scope_bytes ||
        (unsigned)(p - c->scope) > c->scope_bytes - bytes) return -EFAULT;
    memcpy(kernel, p, bytes);
    return 0;
}
/* The client has no mapping of the leased VRAM: nothing to revoke before the idle proof. */
static int no_client_view(void *ctx) { (void)ctx; return 0; }

static int drm_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                    struct ciuki_drm_info *info, void **private)
{
    struct tri1_layout l;
    struct trident_3d_lease lease;
    int e;
    *private = 0;
    /* The desktop's animation client never uses this family (it draws on the CPU path). */
    if (a->token == CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    e = trident_3d_query(&l);
    if (e) return e;
    /* The 3D surfaces are the whole screen: a context of another size is the software's. */
    if (a->width != l.width || a->height != l.height) return -EOPNOTSUPP;
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = TRIDENT_DRM_DRIVER_ID,
        .chipset = TRIDENT_DRM_CHIPSET, .generation = s->generation, .width = l.width, .height = l.height,
        .color_bits = l.cpp * 8, .depth_bits = l.depth_cpp == 4 ? 24 : 16,
        .heap_first = l.back, .heap_bytes = l.vram_bytes - 4096u - l.back,
        .front = l.front, .back = l.back, .depth = l.depth, .color_pitch = l.pitch,
        .depth_pitch = l.depth_pitch, .texture = l.texture, .texture_bytes = l.texture_bytes};
    if (a->kind == CIUKI_DRM_QUERY) return 0;
    if (rec.open || plat.consumer != s || plat.lost) return -EBUSY;
    e = trident_3d_enter(s->generation);
    if (!e) {
        struct trident_3d_client client = {.ctx = &rec, .copy_from = scope_copy, .revoke_view = no_client_view};
        rec = (struct tri_client){.service = s, .token = a->token};
        e = trident_3d_open(a->token, &client, &lease);
        trident_3d_leave();
    }
    if (e) { rec = (struct tri_client){0}; return e; }
    rec.generation = lease.generation;
    rec.open = true;
    *private = &rec;
    return 0;
}
/* The close of the session, with the presenter held by the stopping owner or taken here. */
static int drm_close(void *private)
{
    struct tri_client *c = private;
    int e;
    if (c != &rec) return -EINVAL;
    if (!c->open) return 0;
    if (plat.stopping) e = trident_3d_close(c->token, c->generation);
    else {
        e = trident_3d_enter(c->service->generation);
        if (!e) { e = trident_3d_close(c->token, c->generation); trident_3d_leave(); }
    }
    if (e) return e;
    c->open = false;
    return 0;
}
/* A failure that left the engine in an unknown state ends the device for this boot. */
static int settle(int e)
{
    if (e == -EBUSY && !trident_3d_available(plat.generation)) e = -EIO; /* mid-stream stall: quarantined */
    if (e == -EIO && plat.consumer) {
        plat.lost = true;
        render3d_device_lost(plat.consumer);
    }
    return e;
}
static int drm_control(void *private, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct tri_client *c = private;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    switch (a->resource) {
    case TRIDENT_DRM_CMD_SUBMIT:
        if (!data || !bytes || bytes % 12u || bytes / 12u > GPUHIST_TRIDENT_MAX_PAIRS) return -EINVAL;
        e = trident_3d_enter(c->service->generation);
        if (e) return settle(e); /* a failed engine proof at entry is a lost device */
        c->scope = data; c->scope_bytes = bytes;
        e = trident_3d_submit(c->token, c->generation, data, bytes / 12u);
        c->scope = 0; c->scope_bytes = 0;
        trident_3d_leave();
        return settle(e);
    case TRIDENT_DRM_CMD_IDLE:
        if (bytes) return -EINVAL;
        e = trident_3d_enter(c->service->generation);
        if (e) return settle(e);
        e = trident_3d_idle(c->token, c->generation);
        trident_3d_leave();
        return settle(e);
    default:
        return -ENOTTY;
    }
}
static int drm_transfer(void *private, uint32_t region, uint32_t offset, void *data, uint32_t bytes, bool write)
{
    struct tri_client *c = private;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    e = trident_3d_enter(c->service->generation);
    if (e) return settle(e);
    e = trident_3d_transfer(c->token, c->generation, region, offset, data, bytes, write);
    trident_3d_leave();
    return e;
}
/* No CPU presentation of a plane, no windowed swap, no page flip, no interrupt. */
static int drm_present(void *private, const struct fb_device *fb) { (void)private; (void)fb; return -EOPNOTSUPP; }
const struct drm_driver trident_drm_driver = {
    .id = TRIDENT_DRM_DRIVER_ID, .open = drm_open, .close = drm_close, .control = drm_control,
    .transfer = drm_transfer, .present = drm_present,
};

/* ---- the render3d backend (DRM only, like nouveau's and the Riva 128's) ---- */
static bool backend_qualified(void *device, uint32_t generation)
{
    (void)device;
    return plat.consumer && !plat.lost && plat.generation == generation && trident_3d_available(generation);
}
static void backend_quarantine(void *device) { (void)device; plat.lost = true; }
static int backend_attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    struct tri1_layout l;
    if (!trident_3d_available(generation) || trident_3d_query(&l)) return -ENODEV;
    if (plat.consumer && plat.consumer != s && rec.open) return -ENODEV; /* another service's client holds it */
    plat.generation = generation;
    plat.lost = false;
    render3d_init(s, host, generation, trident_3d_backend(), &plat, (struct render3d_extent){0, 0});
    plat.consumer = s;
    return 0;
}
static void backend_detach(struct render3d_service *s, void *device)
{
    (void)device;
    if (plat.consumer == s) plat.consumer = 0;
}
const struct render3d_backend *trident_3d_backend(void)
{
    static const struct render3d_backend backend = {
        .drm = &trident_drm_driver, .features = 0, .qualified = backend_qualified,
        .quarantine = backend_quarantine, .attach = backend_attach, .detach = backend_detach};
    return &backend;
}
/* The owner's stop (presenter held): the client is closed as its CLOSE closes it, the service
 * closes, and the qualification of this generation ends. A client request at work refuses it. */
int trident_3d_drm_stop(void)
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
        s->admission = false; /* retained for the boot, as a lost device */
        return 0;
    }
    {
        int closed = render3d_close(s);
        if (closed && render3d_close_retained(s, closed)) s->admission = false;
    }
    return 0;
}
