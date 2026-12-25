/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the Riva 128 (NV03) 3D session (fx-gpuhist round 16).
 *
 * The same platform glue as the Savage and R300 ports: a render3d backend whose
 * struct drm_driver the shared DRM transport (drivers/video/drm/drm.c) drives for the
 * process that owns the display lease. Client authentication is the transport's own
 * (lease token, generation, process id, one client per service); this file never sees
 * a process pointer. The Utah-GLX module (sdk/utah-historical) is the client:
 *   OPEN      the durable attempt marker, then riva128_3d_open (VRAM partition, claim,
 *             kernel view) inside the presenter section; QUERY plans the layout only.
 *   CONTROL   one verified stream (RIVA128_DRM_CMD_SUBMIT) or the idle proof, copied once
 *             by the transport, verified and executed by nv3_3d_owner.c.
 *   UPLOAD/READ  bounded copies between the client's buffers and a plane of the leased
 *             VRAM through the kernel's own view: the client has no mapping of VRAM
 *             (the same rule as Savage's CIUKI_DRM_UPLOAD/READ).
 *   CLOSE/stop   revoke, idle proof, 2D hand-back, claim release, then the marker.
 * A lease client's swap is the original Utah blit through the verified stream into the leased
 * full-screen front buffer. Round 19 (lead decision 1): a window drawable's OPEN that asks for it
 * (RIVA128_DRM_OPEN_WINDOWED in `resource`) is a windowed session: the desktop's boxes of the window
 * reach the verifier (render3d_backend drm_window_clip, called under the drawable lock before every
 * CONTROL), the client's swap is PRESENT_WINDOW (the kernel composes the back-plane copy into each
 * box), every windowed request ends by giving the 2D objects back to the desktop, and the screen plane
 * is not transferable. An OPEN of a window without the request stays refused (EOPNOTSUPP), so a client
 * that does not know windows (the module of rounds 16-18) keeps the software provider for them.
 * Docs: docs/design/gpu-historical-ports.md, "Round 16" and "Round 19". */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "../render3d.h"
#include "../drm/drm.h"
#include "gl3d.h"
#include "nv3_3d_drm.h"

struct riva_client {
    struct render3d_service *service;
    unsigned token, generation; /* the owner's client token (the display lease) and session generation */
    bool open, marker, windowed;
    /* round 22: the back plane holds a frame the client has started (a stream ran or the CPU wrote it since its last swap): the
     * desktop's exposure repaint, which shows the last completed frame from that same plane, must not show it */
    bool frame_dirty;
    const uint8_t *scope;       /* the transport's copy of the request, valid inside one control */
    unsigned scope_bytes;
};
static struct riva_client rec;
static struct {
    struct render3d_service *consumer;
    uint32_t generation;
    bool lost, stopping;
} plat;

/* The one scoped copy the owner makes: only from the request the transport copied. */
static int scope_copy(void *ctx, void *kernel, const void *client, unsigned bytes)
{
    struct riva_client *c = ctx;
    const uint8_t *p = client;
    if (!c->scope || p < c->scope || bytes > c->scope_bytes ||
        (unsigned)(p - c->scope) > c->scope_bytes - bytes) return -EFAULT;
    memcpy(kernel, p, bytes);
    return 0;
}
/* The client has no mapping of the leased VRAM: nothing to revoke before the idle proof. */
static int no_client_view(void *ctx) { (void)ctx; return 0; }

static int drm_close(void *private);
static int drm_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                    struct ciuki_drm_info *info, void **private)
{
    struct nv3_3d_layout l;
    struct riva128_3d_lease lease;
    struct vfs *vfs = 0;
    int e;
    *private = 0;
    /* The desktop's animation client never uses this family (it draws on the CPU path). */
    if (a->token == CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    e = riva128_3d_query(&l);
    if (e) return e;
    /* The 3D surfaces are the whole screen: a context of another size is the software's. A window drawable's
     * client (round 19) asks for the windowed session explicitly and may be smaller than the screen. */
    /* Round 21: a QUERY naming the windowed session plans it (a window drawable's size, the metadata a client asks
     * before it opens one); a plain QUERY keeps the whole-screen rule of a lease. */
    if (s->window_open || (a->kind == CIUKI_DRM_QUERY && a->resource == RIVA128_DRM_OPEN_WINDOWED)) {
        if (a->resource != RIVA128_DRM_OPEN_WINDOWED || !a->width || !a->height ||
            a->width > l.width || a->height > l.height) return -EOPNOTSUPP;
    } else if (a->width != l.width || a->height != l.height) return -EOPNOTSUPP;
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = RIVA128_DRM_DRIVER_ID,
        .chipset = RIVA128_DRM_CHIPSET, .generation = s->generation, .width = l.width, .height = l.height,
        .color_bits = 16, .depth_bits = 16,
        /* usable VRAM = heap_first + heap_bytes; the cache buffer is the texture heap's start */
        .heap_first = l.back, .heap_bytes = l.usable_bytes - l.back,
        .front = l.front, .back = l.back, .depth = l.depth, .color_pitch = l.pitch, .depth_pitch = l.pitch,
        .texture = l.texture, .texture_bytes = l.texture_bytes};
    if (a->kind == CIUKI_DRM_QUERY) return 0;
    if (rec.open || plat.consumer != s || plat.lost) return -EBUSY;
    riva128_3d_bound_vfs(&vfs);
    if (!vfs) return -ENODEV;
    e = riva128_3d_attempt_begin(vfs);
    if (e) return e;
    /* fx-gpuedges E1: the open claims video memory: the presenter's prepare step first (render3d.h) */
    e = render3d_vram_enter(s->generation, riva128_3d_enter);
    if (!e) {
        struct riva128_3d_client client = {.ctx = &rec, .copy_from = scope_copy, .revoke_view = no_client_view};
        rec = (struct riva_client){.service = s, .token = a->token};
        e = riva128_3d_open(a->token, &client, &lease);
        render3d_vram_leave(riva128_3d_leave);
    }
    if (e) {
        rec = (struct riva_client){0};
        (void)riva128_3d_attempt_end(vfs); /* a refused end stays owed: attempt_retire / the next open */
        return e;
    }
    rec.generation = lease.generation;
    rec.open = rec.marker = true;
    if (s->window_open) {
        /* windowed from the first stream: nothing of the window is visible until the desktop's boxes arrive */
        rec.windowed = true;
        e = riva128_3d_window_clip(a->token, rec.generation, 0, 0);
        if (e) {
            if (!drm_close(&rec)) rec = (struct riva_client){0};
            return e;
        }
    }
    *private = &rec;
    return 0;
}

/* The close of the session, with the presenter held by the stopping owner or taken here. */
static int drm_close(void *private)
{
    struct riva_client *c = private;
    int e;
    if (c != &rec) return -EINVAL;
    if (!c->open) return 0;
    if (plat.stopping) e = riva128_3d_close(c->token, c->generation);
    else {
        e = riva128_3d_enter(c->service->generation);
        if (!e) { e = riva128_3d_close(c->token, c->generation); riva128_3d_leave(); }
    }
    if (e) return e;
    c->open = false;
    /* fx-gpuedges E1: the 2D rows re-planned without the session's claim (not inside a stop) */
    if (!plat.stopping) render3d_vram_returned(c->service->generation);
    if (c->marker && !plat.stopping) {
        struct vfs *vfs = 0;
        riva128_3d_bound_vfs(&vfs);
        if (vfs && !riva128_3d_attempt_end(vfs)) c->marker = false;
        /* otherwise the marker is owed: riva128_attempt_retire clears it outside the presenter */
    }
    return 0;
}

/* A failure that left the engine in an unknown state ends the device for this boot. */
static int settle(int e)
{
    if (e == -EBUSY && !riva128_3d_available(plat.generation)) e = -EIO; /* mid-stream stall: quarantined */
    if (e == -EIO && plat.consumer) {
        plat.lost = true;
        render3d_device_lost(plat.consumer);
    }
    return e;
}

static int drm_control(void *private, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct riva_client *c = private;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    switch (a->resource) {
    case RIVA128_DRM_CMD_SUBMIT:
        if (!data || !bytes || bytes % 8u || bytes / 8u > 4096u) return -EINVAL;
        e = riva128_3d_enter(c->service->generation);
        if (e) return settle(e); /* a failed engine proof at entry is a lost device */
        c->scope = data; c->scope_bytes = bytes;
        e = riva128_3d_submit(c->token, c->generation, data, bytes / 8u);
        c->scope = 0; c->scope_bytes = 0;
        if (e != -EINVAL && e != -EFAULT) c->frame_dirty = true;   /* a refused or uncopied stream wrote nothing */
        /* a windowed request shares the engine with the desktop's 2D accelerator: its objects go back */
        if (c->windowed && e != -EINVAL && e != -EFAULT) { /* a refused or uncopied stream wrote nothing */
            int h = riva128_3d_handback2d(c->token, c->generation);
            if (!e) e = h;
        }
        riva128_3d_leave();
        return settle(e);
    case RIVA128_DRM_CMD_IDLE:
        if (bytes) return -EINVAL;
        e = riva128_3d_enter(c->service->generation);
        if (e) return settle(e); /* a failed engine proof at entry is a lost device */
        e = riva128_3d_idle(c->token, c->generation);
        riva128_3d_leave();
        return settle(e);
    default:
        return -ENOTTY;
    }
}

static int drm_transfer(void *private, uint32_t region, uint32_t offset, void *data, uint32_t bytes, bool write)
{
    struct riva_client *c = private;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    e = riva128_3d_enter(c->service->generation);
    if (e) return settle(e);
    e = riva128_3d_transfer(c->token, c->generation, region, offset, data, bytes, write);
    if (!e && write && region == CIUKI_DRM_BACK) c->frame_dirty = true;   /* the CPU painted the back plane */
    riva128_3d_leave();
    return e;
}

/* No CPU presentation of a plane (a lease client's swap is its own verified blit), no
 * page flip, no interrupt: the answers of a family without them. */
static int drm_present(void *private, const struct fb_device *fb) { (void)private; (void)fb; return -EOPNOTSUPP; }

/* The window's boxes as the verifier's 4-tuples; the same boxes are the clip authority and the present's. */
static void window_boxes(const struct render3d_window *w, int32_t out[R3D_WINDOW_BOXES][4], unsigned *count)
{
    *count = w->count > R3D_WINDOW_BOXES ? R3D_WINDOW_BOXES : w->count;
    for (unsigned i = 0; i < *count; ++i) {
        out[i][0] = w->box[i].x1; out[i][1] = w->box[i].y1; out[i][2] = w->box[i].x2; out[i][3] = w->box[i].y2;
    }
}
/* PRESENT_WINDOW: the back plane into each visible box (FRONT, the desktop's repaint of the last frame, names
 * the same plane: the screen plane is not the client's own and the back plane keeps the last swapped frame),
 * composed by the kernel, then the 2D objects back to the desktop. Returns 0; the boxes copied are the
 * window's count. */
static int riva_present_window(void *private, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    struct riva_client *c = private;
    int32_t boxes[R3D_WINDOW_BOXES][4];
    unsigned count;
    int e, h;
    if (c != &rec || !c->open || !c->windowed) return -EOPNOTSUPP;
    if (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK) return -EINVAL;
    /* round 22: the desktop's exposure repaint shows the last completed frame from the back plane; while the client has begun
     * the next one that plane is a partial frame, and the client's own swap follows: nothing is copied (-EAGAIN) */
    if ((w->flags & R3D_WINDOW_REPAINT) && c->frame_dirty) return -EAGAIN;
    window_boxes(w, boxes, &count);
    e = riva128_3d_enter(c->service->generation);
    if (e) return settle(e);
    e = riva128_3d_window_clip(c->token, c->generation, boxes, count);
    if (!e) {
        /* fx-gpuhist round 26 (lead decision 2): x1r5g5b5 frames on a r5g6b5 desktop are converted inside the copy
         * (the CPU reads the back plane once after the engine's idle proof, drm_convert_copy writes the screen once),
         * never blitted as they are; equal layouts keep the engine's blit unchanged. */
        unsigned mode = drm_frame_conversion(fb, true);
        e = mode ? riva128_3d_present_convert(c->token, c->generation, boxes, count, w->x, w->y, fb, mode) :
            riva128_3d_present_window(c->token, c->generation, boxes, count, w->x, w->y);
    }
    h = riva128_3d_handback2d(c->token, c->generation);
    if (!e) e = h;
    if (!e && !(w->flags & R3D_WINDOW_REPAINT)) c->frame_dirty = false;   /* the client's swap completed its frame */
    riva128_3d_leave();
    return settle(e);
}
/* render3d_backend drm_window_clip: before every CONTROL of a windowed client, under the drawable lock. */
static int backend_window_clip(void *device, const struct render3d_window *w)
{
    int32_t boxes[R3D_WINDOW_BOXES][4];
    unsigned count;
    (void)device;
    if (!rec.open || !rec.windowed) return -EACCES;
    window_boxes(w, boxes, &count);
    return riva128_3d_window_clip(rec.token, rec.generation, boxes, count);
}

const struct drm_driver riva128_drm_driver = {
    .id = RIVA128_DRM_DRIVER_ID, .open = drm_open, .close = drm_close, .control = drm_control,
    .transfer = drm_transfer, .present = drm_present, .present_window = riva_present_window,
};

/* ---- the render3d backend (DRM only, like nouveau's) ------------------- */
static bool backend_qualified(void *device, uint32_t generation)
{
    (void)device;
    return plat.consumer && !plat.lost && plat.generation == generation && riva128_3d_available(generation);
}
static void backend_quarantine(void *device) { (void)device; plat.lost = true; }
static int backend_attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    struct nv3_3d_layout l;
    if (!riva128_3d_available(generation) || riva128_3d_query(&l)) return -ENODEV;
    if (plat.consumer && plat.consumer != s && rec.open) return -ENODEV; /* another service's client holds it */
    plat.generation = generation;
    plat.lost = false;
    render3d_init(s, host, generation, riva128_3d_backend(), &plat, (struct render3d_extent){0, 0});
    plat.consumer = s;
    return 0;
}
static void backend_detach(struct render3d_service *s, void *device)
{
    (void)device;
    if (plat.consumer == s) plat.consumer = 0;
}
const struct render3d_backend *riva128_3d_backend(void)
{
    static const struct render3d_backend backend = {
        .drm = &riva128_drm_driver, .features = 0, .qualified = backend_qualified,
        .quarantine = backend_quarantine, .attach = backend_attach, .detach = backend_detach,
        .drm_window_clip = backend_window_clip,
        .drm_window_x1r5g5b5 = true /* fx-gpuhist round 24: 16-bit windows are X1R5G5B5 */};
    return &backend;
}

/* The owner's stop (presenter held): the nv2d/Savage pattern. The client is closed as its
 * CLOSE closes it (the session, its claim and its view end; the marker is owed to
 * attempt_retire because no file I/O runs under the presenter), the service closes, and
 * the qualification of this generation ends. A client request at work refuses the stop. */
int riva128_3d_drm_stop(void)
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
