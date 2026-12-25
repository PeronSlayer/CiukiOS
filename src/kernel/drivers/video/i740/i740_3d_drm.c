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
 * fx-i740win: a window drawable's client (drm.c window_open, the drawable's
 * size) gets a windowed session (i740_3d_plan_window): front, back and depth
 * are private planes of the window's size, as Intel's ICD renders a window
 * into its own offscreen back and Z surfaces, so every client stream, transfer
 * and swap packet stays inside the client's planes (the verifier's binding is
 * the session's) and the screen is never the client's. Its swap (a copy into
 * its private front, then CIUKI_DRM_PRESENT_WINDOW) is shown by the kernel:
 * present_window copies the named plane into each visible box of the window
 * with the 2D blitter (one xf86-video-i740 screen-to-screen copy packet per
 * box, i740_3d_owner.c i740_3d_window_blits, checked by i740_3d_verify_window,
 * executed from the batch buffers up to the fence and the idle proof); count 0
 * is the idle proof. PRESENT and PRESENT_PLANE (the lease's) are refused. A
 * QUERY of a size other than the screen's plans the windowed session (the
 * metadata opengl32 asks for a window drawable before its OPEN). The desktop's
 * 2D and CPU drawing does not end a windowed session (owner.c gl3d_yield_2d);
 * no clip authority is needed (render3d_backend drm_window_clip absent): no
 * client request can reach the screen. Docs: docs/design/i740-3d-commands.md
 * "Windowed session", docs/design/gpu-historical-ports.md "fx-i740win". */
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
    bool windowed;               /* fx-i740win: a window drawable's session */
    unsigned width, height;      /* the client's planes (the window's size when windowed) */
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
    /* fx-i740win: a windowed session's front plane is private, so it belongs to the heap too */
    uint32_t first = l->windowed ? l->front : l->back;
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = I740_DRM_DRIVER_ID,
        .chipset = I740_DRM_CHIPSET, .generation = generation, .width = l->width, .height = l->height,
        .color_bits = 16, .depth_bits = 16,
        /* the client's planes are its local-memory heap; no local texture heap (the
         * i740 textures from AGP memory only) */
        .heap_first = first, .heap_bytes = l->depth + plane - first,
        .front = l->front, .back = l->back, .depth = l->depth, .color_pitch = l->pitch, .depth_pitch = l->pitch,
        .texture = 0, .texture_bytes = 0, .aperture_pitch = l->width * 4u,
        .agp_texture = l->texture_bus, .agp_texture_bytes = l->texture_bytes,
        /* fx-d3d89 round 3 (abi.h CIUKI_DRM_INFO_PRESENT_PLANE): drm_present_plane serves PRESENT_PLANE. */
        .flags = CIUKI_DRM_INFO_PRESENT_PLANE};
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
    /* A lease's 3D surfaces are the whole screen. fx-i740win: a window drawable's client (window_open, the drawable's
     * size) gets the windowed session; a QUERY of another size plans it. Its planes are 16-bit R5G6B5 colour and 16-bit
     * depth, as the lease's. */
    bool windowed = s->window_open;
    if (!windowed) {
        e = i740_3d_query(&l);
        /* A smaller window may fit when the lease's screen-sized back/Z do not.
         * QUERY grants no authority; OPEN still selects its actual session kind. */
        if (a->kind == CIUKI_DRM_QUERY && (e == -ENOSPC || (!e && (a->width != l.width || a->height != l.height))))
            windowed = true;
        else if (e) return e;
    }
    if (windowed) {
        if ((a->format && a->format != 16u) || (a->levels && a->levels != 16u)) return -EOPNOTSUPP;
        e = i740_3d_query_window(a->width, a->height, &l);
        if (e) return e;
    } else if (a->width != l.width || a->height != l.height) return -EOPNOTSUPP;
    fill_info(info, s->generation, &l);
    if (a->kind == CIUKI_DRM_QUERY) return 0;
    if (rec.open || plat.consumer != s || plat.lost) return -EBUSY;
    i740_3d_bound_vfs(&vfs);
    if (!vfs) return -ENODEV;
    e = i740_3d_attempt_begin(vfs);
    if (e) return e;
    /* fx-gpuedges E1: the planes take the video memory past the port's offscreen end, which does not count
     * the resident band: the presenter's prepare step retires that band first (render3d.h) */
    e = render3d_vram_enter(s->generation, i740_3d_enter);
    if (!e) {
        struct i740_3d_client client = {.ctx = &rec, .copy_from = scope_copy};
        rec = (struct i740_client){.service = s, .token = a->token};
        e = i740_3d_open(a->token, &client, windowed ? a->width : 0, windowed ? a->height : 0, &lease);
        render3d_vram_leave(i740_3d_leave);
    }
    if (e) {
        rec = (struct i740_client){0};
        (void)i740_3d_attempt_end(vfs); /* a refused end stays owed: attempt_retire / the next open */
        return e;
    }
    fill_info(info, s->generation, &lease.layout); /* the bound AGP range's bus address */
    rec.generation = lease.generation;
    rec.open = rec.marker = true;
    rec.windowed = lease.layout.windowed != 0;
    rec.width = lease.layout.width; rec.height = lease.layout.height;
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
    if (c->windowed) return -EOPNOTSUPP;   /* fx-i740win: the screen is not a window client's: PRESENT_WINDOW */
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

/* fx-i740win: PRESENT_WINDOW of a windowed client (drm.c drm_present_window: the caller's client, the drawable's
 * token and generation; core/display_drawable.c placed the boxes and clipped them to the screen, under the drawable
 * lock). FRONT (the client's swap copied its back plane there; the desktop's exposure repaint names it too, the
 * last completed frame) or BACK. The shared admission first (drm_window_boxes_check: every box non-empty, on the
 * screen and inside the window's client area of the planes' size, at most R3D_WINDOW_BOXES), then the owner's copy
 * inside the presenter section; a refusal touches nothing. The planes are R5G6B5 and a session exists only on an
 * R5G6B5 scanout (owner.c gl3d_scanout; a mode change ends it first), so no frame is converted
 * (drm_present_conversion). Synchronous: complete when it returns (R3D_WINDOW_RELEASE). */
static int window_present(void *private, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    struct i740_client *c = private;
    int32_t boxes[R3D_WINDOW_BOXES][4];
    int e;
    if (c != &rec || !c->open || !c->windowed) return -EOPNOTSUPP;
    if (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK) return -EINVAL;
    if (!fb || fb->generation != c->service->generation) return -EOPNOTSUPP;   /* as present(): not this session's screen */
    if (!w || drm_window_boxes_check(w, fb, c->width, c->height)) return -EINVAL;
    if (drm_present_conversion(c->service, fb) != DRM_CONVERT_NONE) return -EOPNOTSUPP;
    for (unsigned i = 0; i < w->count; ++i) {
        boxes[i][0] = w->box[i].x1; boxes[i][1] = w->box[i].y1; boxes[i][2] = w->box[i].x2; boxes[i][3] = w->box[i].y2;
    }
    e = i740_3d_enter(c->service->generation);
    if (e) return settle(e);
    e = i740_3d_present_window(c->token, c->generation, plane, fb, (const int32_t (*)[4])boxes, w->count, w->x, w->y);
    i740_3d_leave();
    return settle(e);
}

const struct drm_driver i740_drm_driver = {
    .id = I740_DRM_DRIVER_ID, .open = drm_open, .close = drm_close, .control = drm_control,
    .transfer = drm_transfer, .present = drm_present, .present_plane = drm_present_plane,
    .present_window = window_present,   /* fx-i740win */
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
    /* Qualify the minimum window layout, rather than requiring room for a full-screen lease. */
    if (!i740_3d_available(generation) || i740_3d_query_window(1, 1, &l)) return -ENODEV;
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
