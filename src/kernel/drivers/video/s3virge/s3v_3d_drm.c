/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the S3 ViRGE (5631) 3D session (fx-gpuhist round 20). Glue only: every policy lives
 * in historical/ (dri_owner.c: the retained DRI1 owner; dri_transport.c: file identity, authentication and the
 * copied user scope; s3v_dma.c: the original DMA module; s3v_verify.c and s3v_3d_owner.c: the D5 verifier, pins,
 * clip and swap grammar). The platform entries (presenter section, VRAM view, 2D hand-back, fault) are driver.c's
 * and dri_session.c's (dri.h).
 *
 * Wire and lifetime: s3v_3d_drm.h. Authentication is the transport's own (display lease token, generation,
 * one client per service); this file never sees a process pointer. DRI1 order of the X server is kept: the
 * file is opened and authenticated in the trusted server scope, the context created and the buffers granted
 * in the client's scope, and only the verified staging copy is ever dispatched.
 *
 * A windowed OPEN (S3V_DRM_OPEN_WINDOWED) is the DRI1 windowed client of round 19: the desktop's boxes of the
 * window reach the verifier through render3d_backend.drm_window_clip before every CONTROL (under the drawable
 * lock), the swap is composed by the kernel per box (PRESENT_WINDOW), every windowed request ends by giving the
 * 2D accelerator back, and the screen plane is not transferable. Docs: docs/design/gpu-historical-ports.md,
 * "Round 20". */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "../render3d.h"
#include "../drm/drm.h"
#include "../historical/dri_owner.h"
#include "../historical/s3v_dma.h"
#include "../historical/s3v_3d_owner.h"
#include "dri.h"
#include "s3v_3d_drm.h"

#define SCOPE_BASE 0x10000u /* the copied request as the transport's user scope: the "client address" of word 0 */

struct s3v_client {
    struct render3d_service *service;
    unsigned token, generation;          /* the display lease token (the transport's process identity) and generation */
    uint32_t owner;                      /* the transport's file token */
    int context;                         /* the DRI1 server context of this client */
    unsigned buffer[S3V_DRM_BUFFERS];    /* granted staging buffers */
    bool open, file, windowed;
    const uint8_t *scope;                /* the transport's copy of the request, valid inside one request */
    unsigned scope_bytes;
};
static struct s3v_client rec;
static struct {
    struct render3d_service *consumer;
    uint32_t generation;
    bool lost, stopping;
} plat;

/* The user scope of the DRI transport over the copied request: addresses SCOPE_BASE.. name its bytes. */
static int scope_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    const struct s3v_client *c = ctx;
    if (!c->scope || address < SCOPE_BASE || address - SCOPE_BASE > c->scope_bytes ||
        bytes > c->scope_bytes - (address - SCOPE_BASE)) return -EFAULT;
    memcpy(dst, c->scope + (address - SCOPE_BASE), bytes);
    return 0;
}
static int scope_write(void *ctx, uint32_t address, const void *src, uint32_t bytes)
{ (void)ctx; (void)address; (void)src; (void)bytes; return -EFAULT; } /* the owner never writes the client back */

static void fill_info(struct ciuki_drm_info *info, const struct s3v_3d_mode *m, uint32_t generation, unsigned buffers)
{
    unsigned end = m->layout.texture + m->layout.texture_bytes;
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = S3V_DRM_DRIVER_ID,
        .chipset = S3V_DRM_CHIPSET, .generation = generation, .width = m->width, .height = m->height,
        .color_bits = 16, .depth_bits = 16, .heap_first = m->layout.back, .heap_bytes = end - m->layout.back,
        .front = 0, .back = m->layout.back, .depth = m->layout.depth, .color_pitch = m->pitch,
        .depth_pitch = m->pitch, .texture = m->layout.texture, .texture_bytes = m->layout.texture_bytes,
        .aperture_pitch = buffers};
}

static int settle(int e);
/* The DRI choreography under the owner (presenter held, session open): file, authentication, context, DMA
 * begin, the two grants. On error everything the file took is undone by the caller (end_client). */
static int dri_open_client(struct s3v_client *c, struct gpuhist_dri_owner *o)
{
    const struct drm_user_copy user = {.ctx = c, .read = scope_read, .write = scope_write};
    uint32_t magic = 0, context = 0;
    unsigned granted[S3V_DRM_BUFFERS];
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
    for (unsigned i = 0; !e && i < S3V_DRM_BUFFERS; ++i) {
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
    for (unsigned i = 0; i < S3V_DRM_BUFFERS; ++i) c->buffer[i] = granted[i];
    return 0;
}

/* Ends what a client took, with the presenter held: the file (idle, alias revocation, grants and contexts
 * reclaimed by the owner), then the session. The owner may already be gone (a 2D operation of the desktop
 * ended a full-screen session): then there is nothing left to close. */
static int end_client(struct s3v_client *c)
{
    struct gpuhist_dri_owner *o = s3virge_dri_current();
    if (o && c->file) {
        int e = gpuhist_dri_file_close(&o->transport, c, c->token);
        if (e) return e;
        c->file = false;
    }
    return s3virge_3d_session_close();
}

static int drm_close(void *private);
static int drm_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                    struct ciuki_drm_info *info, void **private)
{
    struct s3v_3d_mode m;
    int e;
    *private = 0;
    /* The desktop's animation client never uses this family (it draws on the CPU path). */
    if (a->token == CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    e = s3virge_3d_query(&m);
    if (e) return e;
    /* The 3D surfaces are the whole screen: a context of another size is the software's. A window drawable's
     * client asks for the windowed session explicitly and may be smaller than the screen. */
    /* Round 21: a QUERY naming the windowed session plans it (a window drawable's size, the metadata a client asks
     * before it opens one); a plain QUERY keeps the whole-screen rule of a lease. */
    if (s->window_open || (a->kind == CIUKI_DRM_QUERY && a->resource == S3V_DRM_OPEN_WINDOWED)) {
        if (a->resource != S3V_DRM_OPEN_WINDOWED || !a->width || !a->height || a->width > m.width ||
            a->height > m.height) return -EOPNOTSUPP;
    } else if (a->width != m.width || a->height != m.height) return -EOPNOTSUPP;
    fill_info(info, &m, s->generation, 0);
    if (a->kind == CIUKI_DRM_QUERY) return 0;
    if (rec.open || plat.consumer != s || plat.lost) return -EBUSY;
    e = s3virge_3d_enter(s->generation);
    if (e) return e;
    rec = (struct s3v_client){.service = s, .token = a->token};
    e = s3virge_3d_session_open(0);
    if (!e) {
        struct gpuhist_dri_owner *o = s3virge_dri_current();
        e = o ? s3virge_3d_view_begin() : -EIO;
        if (!e) e = dri_open_client(&rec, o);
        if (!e && s->window_open) {
            /* windowed from the first stream: nothing of the window is visible until the desktop's boxes arrive */
            rec.windowed = true;
            s3virge_3d_set_windowed(true);
            e = s3virge_3d_window(NULL, 0);
        }
        if (e) {
            if (end_client(&rec)) {
                /* the owner refused to close: the session is retained for the boot, the client unusable */
                rec.open = false;
                s3virge_3d_leave();
                return e;
            }
        }
    }
    s3virge_3d_leave();
    if (e) { rec = (struct s3v_client){0}; return e; }
    rec.generation = s->generation;
    rec.open = true;
    fill_info(info, &m, s->generation, rec.buffer[0] | (rec.buffer[1] << 8));
    *private = &rec;
    return 0;
}

/* The close of the session, with the presenter held by the stopping owner or taken here. */
static int drm_close(void *private)
{
    struct s3v_client *c = private;
    int e;
    if (c != &rec) return -EINVAL;
    if (!c->open) return 0;
    if (plat.stopping) e = end_client(c);
    else {
        e = s3virge_3d_enter(c->service->generation);
        if (!e) { e = end_client(c); s3virge_3d_leave(); }
    }
    if (e) return e;
    *c = (struct s3v_client){0};
    return 0;
}

/* A failure that left the engine in an unknown state ends the device for this boot. */
static int settle(int e)
{
    if (e == -EIO && plat.consumer) {
        plat.lost = true;
        s3virge_3d_fault(e);
        render3d_device_lost(plat.consumer);
    }
    return e;
}

/* The owner and its client scope for one request, presenter held. */
static int request_begin(struct s3v_client *c, struct gpuhist_dri_owner **o)
{
    int e = s3virge_3d_enter(c->service->generation);
    if (e) return settle(e);
    *o = s3virge_dri_current();
    if (!*o) { s3virge_3d_leave(); return -ESTALE; } /* a 2D operation or a mode change ended the session */
    return 0;
}
static int request_end(struct s3v_client *c, int e)
{
    /* a windowed request shares the engine with the desktop's 2D accelerator: its state goes back */
    if (c->windowed && e != -EINVAL && e != -EFAULT && e != -ESTALE) {
        int h = s3virge_3d_handback2d();
        if (!e) e = h;
    }
    s3virge_3d_leave();
    return settle(e);
}
static int stream_idle(struct gpuhist_dri_owner *o)
{
    int e = dri1_dma_idle(&o->device);
    return e > 0 ? -EIO : e;
}

/* One verified dispatch of a staged buffer (the original module's DMA through the owner's pins and verifier),
 * inside a client scope whose record is `sub`. */
static int dispatch(struct s3v_client *c, struct gpuhist_dri_owner *o, struct gpuhist_s3v_submission *sub)
{
    const struct drm_user_copy user = {.ctx = c, .read = scope_read, .write = scope_write};
    int e = gpuhist_dri_transport_enter(&o->transport, c, c->token, &user);
    if (e) return e;
    c->scope = (const uint8_t *)sub;
    c->scope_bytes = sizeof(*sub);
    e = gpuhist_s3v_dma_submit(&o->device, c->owner, (const struct gpuhist_s3v_submission *)(uintptr_t)SCOPE_BASE);
    c->scope = 0;
    c->scope_bytes = 0;
    int left = gpuhist_dri_transport_leave(&o->transport);
    if (!e) e = left;
    if (!e) e = stream_idle(o);
    return e;
}

static int submit(struct s3v_client *c, struct gpuhist_dri_owner *o, const void *data, uint32_t bytes)
{
    const struct s3v_drm_submit *w = data;
    struct gpuhist_s3v_submission sub;
    bool known = false;
    _Static_assert(sizeof(sub.sarea) == S3V_DRM_SAREA_BYTES, "client SAREA record");
    if (!w || bytes != sizeof(*w)) return -EINVAL;
    for (unsigned i = 0; i < S3V_DRM_BUFFERS; ++i) known = known || w->index == c->buffer[i];
    if (!known) return -EINVAL; /* a buffer this file was not granted */
    memset(&sub, 0, sizeof(sub));
    sub.context = c->context; /* the kernel's context of this file, never the client's value */
    sub.index = w->index;
    sub.bytes = w->bytes;
    sub.dirty = w->dirty;
    sub.vertex_prim = w->vertex_prim;
    memcpy(&sub.sarea, w->sarea, sizeof(sub.sarea));
    return dispatch(c, o, &sub);
}

/* The kernel's own swap: one canonical BitBLT packet per visible box, verified as such (s3v_verify.c). */
static int swap(struct s3v_client *c, struct gpuhist_dri_owner *o)
{
    uint32_t words[GPUHIST_S3V_SWAP_MAX_WORDS];
    const struct gpuhist_s3v_3d *s = s3virge_3d_session();
    if (!s) return -ESTALE;
    int n = gpuhist_s3v_3d_swap_stream(s, c->owner, words, GPUHIST_S3V_SWAP_MAX_WORDS);
    if (n < 0) return n;
    if (!n) return 0; /* a window with nothing visible: nothing to copy */
    uint32_t *staging = dri1_dma_staging(&o->device, c->owner, c->buffer[0]);
    if (!staging) return -EACCES;
    struct gpuhist_s3v_submission sub;
    memset(&sub, 0, sizeof(sub));
    sub.context = c->context;
    sub.index = c->buffer[0];
    sub.bytes = (unsigned)n * 4u;
    sub.vertex_prim = -1;
    memcpy(staging, words, sub.bytes);
    int e = s3virge_3d_swap_mode(true);
    if (!e) {
        e = dispatch(c, o, &sub);
        int off = s3virge_3d_swap_mode(false);
        if (!e) e = off;
    }
    return e;
}

static int drm_control(void *private, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct s3v_client *c = private;
    struct gpuhist_dri_owner *o;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    switch (a->resource) {
    case S3V_DRM_CMD_SUBMIT:
        e = request_begin(c, &o);
        if (e) return e;
        e = submit(c, o, data, bytes);
        return request_end(c, e);
    case S3V_DRM_CMD_IDLE:
        if (bytes) return -EINVAL;
        e = request_begin(c, &o);
        if (e) return e;
        e = stream_idle(o);
        return request_end(c, e);
    case S3V_DRM_CMD_SWAP:
        if (bytes) return -EINVAL;
        /* a window's swap is PRESENT_WINDOW: the desktop's boxes arrive with it */
        if (c->windowed) return -EOPNOTSUPP;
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
    struct s3v_client *c = private;
    struct gpuhist_dri_owner *o;
    int e;
    if (c != &rec || !c->open) return -EACCES;
    if (!data || !bytes || bytes > S3V_DRM_MAX_TRANSFER) return -EINVAL;
    e = request_begin(c, &o);
    if (e) return e;
    if (region >= S3V_DRM_REGION_STAGING && region < S3V_DRM_REGION_STAGING + S3V_DRM_BUFFERS) {
        /* the words of a DMA stream into the granted staging buffer, through the transport's copied scope */
        const struct drm_user_copy user = {.ctx = c, .read = scope_read, .write = scope_write};
        unsigned index = c->buffer[region - S3V_DRM_REGION_STAGING];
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
    } else e = s3virge_3d_transfer(region, offset, data, bytes, write);
    s3virge_3d_leave();
    return e == -EIO ? settle(e) : e;
}

/* No CPU presentation of a plane (a lease client's swap is its own verified CONTROL SWAP), no page flip. */
static int drm_present(void *private, const struct fb_device *fb) { (void)private; (void)fb; return -EOPNOTSUPP; }

/* The window's boxes as the verifier's 4-tuples; the same boxes are the clip authority and the present's. */
static void window_boxes(const struct render3d_window *w, int32_t out[R3D_WINDOW_BOXES][4], unsigned *count)
{
    *count = w->count > R3D_WINDOW_BOXES ? R3D_WINDOW_BOXES : w->count;
    for (unsigned i = 0; i < *count; ++i) {
        out[i][0] = w->box[i].x1; out[i][1] = w->box[i].y1; out[i][2] = w->box[i].x2; out[i][3] = w->box[i].y2;
    }
}
/* PRESENT_WINDOW: the back plane into each visible box, composed by the kernel (the plane argument names the
 * frame's plane: FRONT, the desktop's repaint of the last frame, and BACK both copy the back plane, which keeps the
 * last swapped frame), then the 2D accelerator back to the desktop. */
static int s3v_present_window(void *private, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    struct s3v_client *c = private;
    struct gpuhist_dri_owner *o;
    int32_t boxes[R3D_WINDOW_BOXES][4];
    unsigned count;
    int e;
    (void)fb;
    if (c != &rec || !c->open || !c->windowed) return -EOPNOTSUPP;
    if (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK) return -EINVAL;
    window_boxes(w, boxes, &count);
    e = request_begin(c, &o);
    if (e) return e;
    e = s3virge_3d_window(boxes, count);
    if (!e) e = s3virge_3d_origin(w->x, w->y);
    if (!e) e = swap(c, o);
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
    return s3virge_3d_window(boxes, count);
}

static const struct drm_driver s3virge_drm_driver = {
    .id = S3V_DRM_DRIVER_ID, .open = drm_open, .close = drm_close, .control = drm_control,
    .transfer = drm_transfer, .present = drm_present, .present_window = s3v_present_window,
};

/* ---- the render3d backend (DRM only, like the Riva 128's and nouveau's) ----------------------------------- */
static bool backend_qualified(void *device, uint32_t generation)
{
    (void)device;
    return plat.consumer && !plat.lost && plat.generation == generation && s3virge_3d_available(generation);
}
static void backend_quarantine(void *device) { (void)device; plat.lost = true; }
static int backend_attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    struct s3v_3d_mode m;
    if (!s3virge_3d_available(generation) || s3virge_3d_query(&m)) return -ENODEV;
    if (plat.consumer && plat.consumer != s && rec.open) return -ENODEV; /* another service's client holds it */
    plat.generation = generation;
    plat.lost = false;
    render3d_init(s, host, generation, s3virge_3d_backend(), &plat, (struct render3d_extent){0, 0});
    plat.consumer = s;
    return 0;
}
static void backend_detach(struct render3d_service *s, void *device)
{
    (void)device;
    if (plat.consumer == s) plat.consumer = 0;
}
const struct render3d_backend *s3virge_3d_backend(void)
{
    static const struct render3d_backend backend = {
        .drm = &s3virge_drm_driver, .features = 0, .qualified = backend_qualified,
        .quarantine = backend_quarantine, .attach = backend_attach, .detach = backend_detach,
        .drm_window_clip = backend_window_clip};
    return &backend;
}

/* The owner's stop (presenter held): the client is closed as its CLOSE closes it (the session, its claim and
 * its view end), the service closes, and the qualification of this generation ends. A client request at work
 * refuses the stop. */
int s3virge_3d_drm_stop(void)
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
