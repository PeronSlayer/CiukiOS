/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the Trident 3D session (fx-tridentxp round 3). Glue only: every policy lives in
 * historical/ (dri_owner.c: the retained DRI1 owner; dri_transport.c: file identity, authentication and the
 * copied user scope; trident_3d_owner.c: partition, binding, pins and the verify provider; trident_verify.c and
 * trident_xp_verify.c: the independent grammars; trident_submit.c and trident_xp_dma.c: the executors). The
 * platform entries (presenter section, VRAM view, swap, 2D hand-back, fault) are driver.c's and dri_session.c's
 * (dri.h). It replaces the round-1 i1 frontend (i1_3d_drm.c) and its separate session (i1_3d.c): one Trident
 * owner for every 3D chip, as fx-gpuhist round 18 built it.
 *
 * Wire and lifetime: trident_3d_drm.h. Authentication is the transport's own (display lease token, generation,
 * one client per service); this file never sees a process pointer. The DRI1 order of the X server is kept: the
 * file is opened and authenticated in the trusted server scope, the context created and the buffers granted
 * in the client's scope, and only the verified immutable copy is ever executed. Docs:
 * docs/design/gpu-historical-ports.md, "Round 17c". */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "../render3d.h"
#include "../drm/drm.h"
#include "../historical/dri_owner.h"
#include "../historical/trident_submit.h"
#include "../historical/trident_3d_owner.h"
#include "dri.h"
#include "trident_3d_drm.h"

#define SCOPE_BASE 0x10000u /* the copied request as the transport's user scope: the "client address" of byte 0 */

struct tri_client {
    struct render3d_service *service;
    unsigned token, generation;          /* the display lease token (the transport's process identity) and generation */
    uint32_t owner;                      /* the transport's file token */
    int context;                         /* the DRI1 server context of this client */
    unsigned buffer[TRIDENT_DRM_BUFFERS];/* granted staging buffers */
    bool open, file, windowed, xp;
    bool x1r5g5b5;                       /* round 9: a 5:5:5 desktop (the lease swap converts) */
    const uint8_t *scope;                /* the transport's copy of the request, valid inside one request */
    unsigned scope_bytes;
};
static struct tri_client rec;
static struct {
    struct render3d_service *consumer;
    uint32_t generation;
    bool lost, stopping;
} plat;

static int scope_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    const struct tri_client *c = ctx;
    if (!c->scope || address < SCOPE_BASE || address - SCOPE_BASE > c->scope_bytes ||
        bytes > c->scope_bytes - (address - SCOPE_BASE)) return -EFAULT;
    memcpy(dst, c->scope + (address - SCOPE_BASE), bytes);
    return 0;
}
static int scope_write(void *ctx, uint32_t address, const void *src, uint32_t bytes)
{ (void)ctx; (void)address; (void)src; (void)bytes; return -EFAULT; } /* the owner never writes the client back */

/* fx-tridentxp round 9: the desktop's 16-bit layout is X1R5G5B5 (15 bpp); the 3D planes are R5G6B5 regardless. */
static bool desktop_x1r5g5b5(const struct trident_3d_mode *m) { return m->cpp == 2 && m->green == 5; }

static void fill_info(struct ciuki_drm_info *info, const struct trident_3d_mode *m, uint32_t generation,
                      unsigned buffers)
{
    const struct gpuhist_trident_layout *l = &m->layout;
    if (desktop_x1r5g5b5(m)) buffers |= TRIDENT_DRM_INFO_FRONT_X1R5G5B5;
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = TRIDENT_DRM_DRIVER_ID,
        .chipset = m->device, .generation = generation, .width = m->width, .height = m->height,
        .color_bits = m->cpp * 8u, .depth_bits = m->cpp == 4 ? 24u : 16u,
        .heap_first = l->texture_bytes ? l->texture : l->back,
        .heap_bytes = l->depth + l->buffer_bytes - (l->texture_bytes ? l->texture : l->back),
        .front = 0, .back = l->back, .depth = l->depth, .color_pitch = l->pitch, .depth_pitch = l->pitch,
        .texture = l->texture, .texture_bytes = l->texture_bytes, .aperture_pitch = buffers};
}

static int settle(int e);
/* The DRI choreography under the owner (presenter held, session open): file, authentication, context, DMA
 * begin, the two grants. On error everything the file took is undone by the caller (end_client). */
static int dri_open_client(struct tri_client *c, struct gpuhist_dri_owner *o)
{
    const struct drm_user_copy user = {.ctx = c, .read = scope_read, .write = scope_write};
    uint32_t magic = 0, context = 0;
    unsigned granted[TRIDENT_DRM_BUFFERS];
    int e = gpuhist_dri_file_open(&o->transport, c, c->token, &c->owner);
    if (e) return e;
    c->file = true;
    e = gpuhist_dri_file_magic(&o->transport, c, c->token, &magic);
    if (e) return e;
    e = gpuhist_dri_transport_enter_server(&o->transport);
    if (e) return e;
    e = dri1_server_auth(&o->server, magic);
    int left = gpuhist_dri_transport_leave(&o->transport);
    if (e || left) return e ? e : left;
    e = gpuhist_dri_transport_enter(&o->transport, c, c->token, &user);
    if (e) return e;
    e = dri1_server_context_create(&o->server, c->owner, &context);
    if (!e) {
        c->context = (int)context;
        e = dri1_dma_begin(&o->device, c->owner);
    }
    for (unsigned i = 0; !e && i < TRIDENT_DRM_BUFFERS; ++i) {
        int index = -1, bytes = -1;
        drm_dma_t request = {.request_count = 1, .request_size = (int)o->device.buffer_bytes,
            .request_indices = &index, .request_sizes = &bytes};
        e = dri1_dma_grant(&o->device, &request);
        if (!e && (request.granted_count != 1 || index < 0 || index > 255 || bytes != (int)o->device.buffer_bytes))
            e = -EIO;
        if (!e) granted[i] = (unsigned)index;
    }
    left = gpuhist_dri_transport_leave(&o->transport);
    if (e || left) return e ? e : left;
    for (unsigned i = 0; i < TRIDENT_DRM_BUFFERS; ++i) c->buffer[i] = granted[i];
    return 0;
}

/* Ends what a client took, with the presenter held: the file (idle, alias revocation, grants and contexts
 * reclaimed by the owner), then the session. The owner may already be gone (a 2D operation of the desktop
 * ended a full-screen session): then there is nothing left to close. */
static int end_client(struct tri_client *c)
{
    struct gpuhist_dri_owner *o = trident_dri_current();
    if (o && c->file) {
        int e = gpuhist_dri_file_close(&o->transport, c, c->token);
        if (e) return e;
        c->file = false;
    }
    return trident_3d_session_close();
}

static int drm_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                    struct ciuki_drm_info *info, void **private)
{
    struct trident_3d_mode m;
    int e;
    *private = 0;
    /* The desktop's animation client never uses this family (it draws on the CPU path). */
    if (a->token == CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    e = trident_3d_query(&m);
    if (e) return e;
    /* The 3D buffers are R5G6B5 at 16 bpp (trident_dri.c of the trident-0-0-2 DRI branch, Mesa 6.5.3
     * trident_context.c). Round 8 refused a 5:5:5 desktop here; round 9 (lead decision 1, after fx-gpuhist round 25)
     * admits it: the kernel converts what it copies onto the screen as the X server's pixman composite does (a window
     * present: drm.c drm_present_window; the lease swap: swap() below), and the reply's
     * TRIDENT_DRM_INFO_FRONT_X1R5G5B5 tells the client that its screen plane is 5:5:5. Any other 16-bit layout is
     * not a mode the Trident DDX sets (ddx.c: 5:6:5 or 5:5:5 only). */
    if (m.cpp == 2 && m.green != 6 && m.green != 5) return -EOPNOTSUPP;
    /* A lease is the whole screen; a window drawable's client asks for the windowed session explicitly and may be
     * smaller than the screen (a QUERY naming it plans it). */
    if (s->window_open || (a->kind == CIUKI_DRM_QUERY && a->resource == TRIDENT_DRM_OPEN_WINDOWED)) {
        if (a->resource != TRIDENT_DRM_OPEN_WINDOWED || !a->width || !a->height || a->width > m.width ||
            a->height > m.height) return -EOPNOTSUPP;
    } else if (a->width != m.width || a->height != m.height) return -EOPNOTSUPP;
    fill_info(info, &m, s->generation, 0);
    if (a->kind == CIUKI_DRM_QUERY) return 0;
    if (rec.open || plat.consumer != s || plat.lost) return -EBUSY;
    e = trident_3d_attempt_begin();   /* the durable marker, outside the presenter section */
    if (e) return e;
    /* fx-gpuedges E1: the view claims video memory: the presenter's prepare step first (render3d.h) */
    e = render3d_vram_enter(s->generation, trident_3d_enter);
    if (e) { (void)trident_3d_attempt_end(); return e; }
    rec = (struct tri_client){.service = s, .token = a->token, .xp = m.xp, .x1r5g5b5 = desktop_x1r5g5b5(&m)};
    e = trident_3d_session_open();
    if (!e) {
        struct gpuhist_dri_owner *o = trident_dri_current();
        e = o ? trident_3d_view_begin() : -EIO;
        if (!e) e = dri_open_client(&rec, o);
        if (!e && s->window_open) {
            /* windowed from the first stream: nothing of the window is visible until the desktop's boxes arrive */
            rec.windowed = true;
            trident_3d_set_windowed(true);
            e = trident_3d_window(NULL, 0);
        }
        if (e && end_client(&rec)) {
            /* the owner refused to close: the session is retained for the boot, the client unusable */
            rec.open = false;
            render3d_vram_leave(trident_3d_leave);
            return e;
        }
    }
    render3d_vram_leave(trident_3d_leave);
    if (e) {
        rec = (struct tri_client){0};
        (void)trident_3d_attempt_end();   /* a refused end stays owed: attempt_retire */
        return e;
    }
    rec.generation = s->generation;
    rec.open = true;
    fill_info(info, &m, s->generation, rec.buffer[0] | (rec.buffer[1] << 8));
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
    if (plat.stopping) e = end_client(c);
    else {
        e = trident_3d_enter(c->service->generation);
        if (!e) { e = end_client(c); trident_3d_leave(); }
    }
    if (e) return e;
    const bool stopping = plat.stopping;
    const uint32_t generation = c->service->generation;
    *c = (struct tri_client){0};
    if (!stopping) {
        render3d_vram_returned(generation);   /* fx-gpuedges E1: the 2D rows re-planned without the view's claim */
        (void)trident_3d_attempt_end();   /* else owed to attempt_retire (no file I/O under the presenter) */
    }
    return 0;
}

/* A failure that left the engine in an unknown state ends the device for this boot. */
static int settle(int e)
{
    if (e == -EBUSY || e == -ETIMEDOUT) {   /* a stalled engine proof quarantined the core: the device is lost */
        struct gpuhist_dri_owner *o = trident_dri_current();
        if (o && o->device.quarantined) e = -EIO;
    }
    if (e == -EIO && plat.consumer) {
        plat.lost = true;
        trident_3d_fault(e);
        render3d_device_lost(plat.consumer);
    }
    return e;
}

/* The owner and its client scope for one request, presenter held. */
static int request_begin(struct tri_client *c, struct gpuhist_dri_owner **o)
{
    int e = trident_3d_enter(c->service->generation);
    if (e) return settle(e);
    *o = trident_dri_current();
    if (!*o) { trident_3d_leave(); return -ESTALE; } /* a 2D operation or a mode change ended the session */
    return 0;
}
static int request_end(struct tri_client *c, int e)
{
    /* a windowed request shares the engine with the desktop's 2D accelerator: its state goes back */
    if (c->windowed && e != -EINVAL && e != -EFAULT && e != -ESTALE) {
        int h = trident_3d_handback2d();
        if (!e) e = h;
    }
    trident_3d_leave();
    return settle(e);
}
static int stream_idle(struct gpuhist_dri_owner *o)
{
    int e = dri1_dma_idle(&o->device);
    return e > 0 ? -EIO : e;
}

/* One verified execution of a staged stream inside a client scope whose record is the kernel's submission. */
static int submit(struct tri_client *c, struct gpuhist_dri_owner *o, const void *data, uint32_t bytes)
{
    const struct trident_drm_submit *w = data;
    struct gpuhist_trident_binding binding;
    bool known = false;
    if (!w || bytes != sizeof(*w) || !w->bytes || w->bytes > o->device.buffer_bytes) return -EINVAL;
    for (unsigned i = 0; i < TRIDENT_DRM_BUFFERS; ++i) known = known || w->index == c->buffer[i];
    if (!known) return -EINVAL; /* a buffer this file was not granted */
    if (c->xp ? (w->bytes & 3u) : (w->bytes % sizeof(struct gpuhist_trident_pair))) return -EINVAL;
    int e = trident_3d_binding(c->owner, &binding);
    if (e) return e;
    const struct drm_user_copy user = {.ctx = c, .read = scope_read, .write = scope_write};
    e = gpuhist_dri_transport_enter(&o->transport, c, c->token, &user);
    if (e) return e;
    if (c->xp) {
        const struct gpuhist_trident_3d *s = trident_3d_session();
        struct gpuhist_trident_xp_submission sub = {.context = c->context, .index = w->index, .words = w->bytes / 4u};
        c->scope = (const uint8_t *)&sub;
        c->scope_bytes = sizeof(sub);
        e = s ? gpuhist_trident_xp_dma_submit(&o->device, c->owner, &binding,
                    (const struct gpuhist_trident_xp_submission *)(uintptr_t)SCOPE_BASE, s->xp_shift, s->xp_agp)
              : -ESTALE;
    } else {
        struct gpuhist_trident_submission sub = {.context = c->context, .index = w->index,
            .pairs = w->bytes / (uint32_t)sizeof(struct gpuhist_trident_pair)};
        c->scope = (const uint8_t *)&sub;
        c->scope_bytes = sizeof(sub);
        e = gpuhist_trident_dma_submit(&o->device, c->owner, &binding,
                                       (const struct gpuhist_trident_submission *)(uintptr_t)SCOPE_BASE);
    }
    c->scope = 0;
    c->scope_bytes = 0;
    int left = gpuhist_dri_transport_leave(&o->transport);
    if (!e) e = left;
    return e;
}

/* fx-gpumerge round 2: fx-gpuhist round 26 (lead decision 2) on the Trident. Since round 26 drm.c no longer converts
 * the screen after a family's copy: the conversion is the family's copy (drm.h drm_frame_conversion, drm_convert_copy),
 * as pixman fetches the source and stores the destination in one pass (pixman 0.42.2 pixman-access.c convert_pixel).
 * The Trident's 3D planes are R5G6B5 (trident_3d_drm.h; round 9), so on a 5:5:5 desktop the copy below replaces
 * trident_3d_swap: the engine is idle (the caller's stream_idle), each row of the back plane is read once through the
 * kernel's CPU view (trident_3d_transfer, region BACK) and written once, converted, to the screen; the screen is never
 * read and no unconverted pixel reaches it. boxes NULL: the whole plane at 0,0 (the lease); otherwise each visible box
 * of a window whose screen position is (ox, oy), with trident_3d_swap's checks, all made before any pixel is written. */
static uint16_t convert_row[1024];
static int swap_converted(const struct fb_device *fb, unsigned mode, const int32_t (*boxes)[4], unsigned count,
                          int32_t ox, int32_t oy)
{
    const struct gpuhist_trident_3d *s = trident_3d_session();
    if (!s) return -ESTALE;
    if (!fb || s->layout.cpp != 2) return -EOPNOTSUPP;
    const int32_t w = (int32_t)s->physical.width, h = (int32_t)s->physical.height;
    const int32_t whole[1][4] = {{0, 0, w, h}};
    if (!boxes) { boxes = whole; count = 1; ox = oy = 0; }
    if (count > R3D_WINDOW_BOXES) return -EINVAL;
    for (unsigned i = 0; i < count; ++i) {
        int32_t x1 = boxes[i][0], y1 = boxes[i][1], x2 = boxes[i][2], y2 = boxes[i][3];
        if (x1 < 0 || y1 < 0 || x2 > w || y2 > h || x1 >= x2 || y1 >= y2 || x1 < ox || y1 < oy ||
            (uint32_t)x2 > fb->width || (uint32_t)y2 > fb->height) return -EINVAL;
    }
    int e = 0;
    for (unsigned i = 0; !e && i < count; ++i)
        for (int32_t y = boxes[i][1]; !e && y < boxes[i][3]; ++y)
            for (int32_t x = boxes[i][0]; !e && x < boxes[i][2]; ) {
                uint32_t n = (uint32_t)(boxes[i][2] - x);
                if (n > sizeof(convert_row) / 2u) n = sizeof(convert_row) / 2u;
                e = trident_3d_transfer(CIUKI_DRM_BACK, (unsigned)(y - oy) * s->layout.pitch + (unsigned)(x - ox) * 2u,
                                        convert_row, n * 2u, false);
                const uint32_t row[1][6] = {{0, 0, (uint32_t)x, (uint32_t)y, n, 1}};
                if (!e) e = drm_convert_copy(fb, convert_row, sizeof(convert_row), n * 2u, row, 1, mode);
                x += (int32_t)n;
            }
    return e;
}

/* The kernel's swap of a full-screen lease: the engine drained, then the back plane into the screen. Round 9: on a
 * 5:5:5 desktop the R5G6B5 frame is converted with pixman's rule (since fx-gpuhist round 26, inside the copy:
 * swap_converted; a lease's swap is this CONTROL, which drm.c does not see). The copy is a CPU copy of the drained
 * engine's plane, complete at return. */
static int swap(struct tri_client *c, struct gpuhist_dri_owner *o)
{
    int e = stream_idle(o);
    if (e) return e;
    if (!c->x1r5g5b5) return trident_3d_swap(NULL, 0, 0, 0);
    const struct fb_device *fb = fbdev_get();
    /* the desktop is still the 5:5:5 mode the session was opened on (a mode change ends the session first) */
    if (!fb || drm_present_conversion(c->service, fb) != DRM_CONVERT_0565_TO_1555) return -EOPNOTSUPP;
    return swap_converted(fb, DRM_CONVERT_0565_TO_1555, NULL, 0, 0, 0);
}

static int drm_control(void *private, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct tri_client *c = private;
    struct gpuhist_dri_owner *o;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    switch (a->resource) {
    case TRIDENT_DRM_CMD_SUBMIT:
        e = request_begin(c, &o);
        if (e) return e;
        e = submit(c, o, data, bytes);
        return request_end(c, e);
    case TRIDENT_DRM_CMD_IDLE:
        if (bytes) return -EINVAL;
        e = request_begin(c, &o);
        if (e) return e;
        e = stream_idle(o);
        return request_end(c, e);
    case TRIDENT_DRM_CMD_SWAP:
        if (bytes) return -EINVAL;
        if (c->windowed) return -EOPNOTSUPP; /* a window's swap is PRESENT_WINDOW: the boxes arrive with it */
        e = request_begin(c, &o);
        if (e) return e;
        e = swap(c, o);
        return request_end(c, e);
    default:
        return -ENOTTY;
    }
}

static int drm_transfer(void *private, uint32_t region, uint32_t offset, void *data, uint32_t bytes, bool write)
{
    struct tri_client *c = private;
    struct gpuhist_dri_owner *o;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    if (!data || !bytes || bytes > TRIDENT_DRM_MAX_TRANSFER) return -EINVAL;
    e = request_begin(c, &o);
    if (e) return e;
    if (region >= TRIDENT_DRM_REGION_STAGING && region < TRIDENT_DRM_REGION_STAGING + TRIDENT_DRM_BUFFERS) {
        /* one stream into the granted staging buffer, through the transport's copied scope */
        const struct drm_user_copy user = {.ctx = c, .read = scope_read, .write = scope_write};
        unsigned index = c->buffer[region - TRIDENT_DRM_REGION_STAGING];
        if (!write) e = -EINVAL;
        else e = gpuhist_dri_transport_enter(&o->transport, c, c->token, &user);
        if (write && !e) {
            c->scope = data;
            c->scope_bytes = bytes;
            e = gpuhist_dri_transport_upload(&o->transport, c->context, index, offset, SCOPE_BASE, bytes);
            c->scope = 0;
            c->scope_bytes = 0;
            int left = gpuhist_dri_transport_leave(&o->transport);
            if (!e) e = left;
        }
    } else {
        /* the planes are read or written only with the engine drained */
        e = stream_idle(o);
        if (!e) e = trident_3d_transfer(region, offset, data, bytes, write);
    }
    trident_3d_leave();
    return e == -EIO ? settle(e) : e;
}

/* No CPU presentation of a plane (a lease client's swap is its own CONTROL SWAP), no page flip. */
static int drm_present(void *private, const struct fb_device *fb) { (void)private; (void)fb; return -EOPNOTSUPP; }

static void window_boxes(const struct render3d_window *w, int32_t out[R3D_WINDOW_BOXES][4], unsigned *count)
{
    *count = w->count > R3D_WINDOW_BOXES ? R3D_WINDOW_BOXES : w->count;
    for (unsigned i = 0; i < *count; ++i) {
        out[i][0] = w->box[i].x1; out[i][1] = w->box[i].y1; out[i][2] = w->box[i].x2; out[i][3] = w->box[i].y2;
    }
}
/* PRESENT_WINDOW: the back plane into each visible box (the plane argument names the frame's plane: FRONT, the
 * desktop's repaint of the last frame, and BACK both copy the back plane, which keeps the last swapped frame),
 * then the 2D accelerator back to the desktop. fx-gpumerge round 2: a desktop of the other 16-bit layout (fb, the
 * screen drm.c presents on) gets the converted copy (swap_converted), drm.c no longer converts afterwards. */
static int tri_present_window(void *private, const struct fb_device *fb, uint32_t plane,
                              const struct render3d_window *w)
{
    struct tri_client *c = private;
    struct gpuhist_dri_owner *o;
    int32_t boxes[R3D_WINDOW_BOXES][4];
    unsigned count;
    int e;
    if (c != &rec || !c->open || !c->windowed) return -EOPNOTSUPP;
    if (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK) return -EINVAL;
    unsigned mode = fb ? drm_present_conversion(c->service, fb) : DRM_CONVERT_NONE;
    if (mode != DRM_CONVERT_NONE && mode != DRM_CONVERT_0565_TO_1555) return -EOPNOTSUPP;   /* the planes are R5G6B5 */
    window_boxes(w, boxes, &count);
    e = request_begin(c, &o);
    if (e) return e;
    e = trident_3d_window(boxes, count);
    if (!e) e = stream_idle(o);
    if (!e && count)
        e = mode ? swap_converted(fb, mode, (const int32_t (*)[4])boxes, count, w->x, w->y)
                 : trident_3d_swap((const int32_t (*)[4])boxes, count, w->x, w->y);
    return request_end(c, e);
}
/* render3d_backend drm_window_clip: before every CONTROL of a windowed client, under the drawable lock. */
static int backend_window_clip(void *device, const struct render3d_window *w)
{
    int32_t boxes[R3D_WINDOW_BOXES][4];
    unsigned count;
    (void)device;
    if (!rec.open || !rec.windowed) return -EACCES;
    window_boxes(w, boxes, &count);
    return trident_3d_window((const int32_t (*)[4])boxes, count);
}

static const struct drm_driver trident_drm_driver = {
    .id = TRIDENT_DRM_DRIVER_ID, .open = drm_open, .close = drm_close, .control = drm_control,
    .transfer = drm_transfer, .present = drm_present, .present_window = tri_present_window,
};

/* ---- the render3d backend (DRM only, like the Riva 128's and the ViRGE's) ------------------------------------ */
static bool backend_qualified(void *device, uint32_t generation)
{
    (void)device;
    return plat.consumer && !plat.lost && plat.generation == generation && trident_3d_available(generation);
}
static void backend_quarantine(void *device) { (void)device; plat.lost = true; }
static int backend_attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    struct trident_3d_mode m;
    if (!trident_3d_available(generation) || trident_3d_query(&m)) return -ENODEV;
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
        .quarantine = backend_quarantine, .attach = backend_attach, .detach = backend_detach,
        .drm_window_clip = backend_window_clip};
    return &backend;
}

/* The owner's stop (presenter held): the client is closed as its CLOSE closes it (the session, its claim and
 * its view end), the service closes, and the qualification of this generation ends. A client request at work
 * refuses the stop. */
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
