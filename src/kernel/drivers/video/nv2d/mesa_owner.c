/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: DRM driver id 8 of the shared dispatcher on the nv2d
 * owner. OPEN loads the Linux v3.3 nouveau port (nv_mesa_create: the
 * original module load, the display server's DRI2 buffers and 2D channel),
 * CONTROL runs one copied wire request through the original ioctl handlers,
 * PRESENT copies the front buffer to the leased scanout with the 2D engine,
 * CLOSE unloads it and gives the engines back to the 2D owner. BO data
 * travels as copied CONTROL requests (BO_WRITE/BO_READ), so TRANSFER is
 * refused, as in the client glue of sdk/mesa/drivers/nouveau.
 * fx-gpunv render minor (drm.h open_render, abi.h CIUKI_DRM_RENDER_TOKEN):
 * a render client is a render file of the owner's retained device
 * (nv_mesa_render_open), opened beside the lease holder's client; CONTROL
 * and CONTROL_REF run under the upstream render-file permission, CLOSE
 * releases the file, every present answers EACCES. */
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
    /* fx-gpunv render minor: a render client (open_render); nv is the
     * owner's retained device, file its render file. */
    bool render;
    struct nv_mesa_render *file;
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
        .color_pitch = pitch, .depth_pitch = zpitch, .aperture_pitch = a->width * 4u,
        /* fx-d3d89 round 3 (abi.h CIUKI_DRM_INFO_PRESENT_PLANE): present_plane serves PRESENT_PLANE. */
        .flags = CIUKI_DRM_INFO_PRESENT_PLANE};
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
    if (c->render) {
        /* fx-gpunv: drm_release of the render file; the device stays the
         * owner's. A refusal (-EBUSY) keeps the client; -EIO retains the
         * file with the lost device and quarantines. */
        e = nv_mesa_render_close(c->file);
        unsection(c->owner);
        if (e) { if (e == -EIO) quarantine(c); return e; }
        c->service->host.free(c->service->host.ctx, c);
        return 0;
    }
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
    if (c->render) {
        /* fx-gpunv: the render file's request under the upstream render
         * permission (ADMISSION and SWAP answer EACCES in the port). */
        int e = section(c->owner);
        if (e) return e;
        e = nv_mesa_render_wire(c->file, a->resource, data, bytes);
        unsection(c->owner);
        if (e == -EIO) quarantine(c);
        return e;
    }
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
    struct nv_mesa_user user = {r->user->ctx, r->user->read, r->user->write};
    if (c->render) {   /* fx-gpunv: as control */
        int e = section(c->owner);
        if (e) return e;
        e = nv_mesa_render_control_ref(c->file, a->resource, r->argument, r->argument_bytes, r->ioctl.data_address,
                                       r->ioctl.data_bytes, &user);
        unsection(c->owner);
        if (e == -EIO) quarantine(c);
        return e;
    }
    if (a->resource == CM_NOUVEAU_ADMISSION && c->checked) return -EINVAL;
    if (c->checked && !c->admitted) return -EACCES;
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

/* fx-gpuhist round 26 (lead decision 2): the 16-bit conversion as the copy. The engine's blit cannot convert, so the
 * DRI2 buffer is waited for and read by the CPU (nv_mesa_present_cpu) and drm_convert_copy writes the screen once. */
struct convert { const struct fb_device *fb; unsigned mode; const uint32_t (*rect)[6]; unsigned count; };
static int convert_copy(void *ctx, const volatile void *plane, uint32_t pitch, uint64_t bytes)
{
    const struct convert *v = ctx;
    return drm_convert_copy(v->fb, plane, pitch, bytes, v->rect, v->count, v->mode);
}
static int convert_present(struct client *c, const struct fb_device *fb, unsigned mode, bool back,
                           const uint32_t (*rect)[6], unsigned count)
{
    struct convert v = {fb, mode, rect, count};
    return nv_mesa_present_cpu(c->nv, back, rect, count, convert_copy, &v);
}

static int present(void *ctx, const struct fb_device *fb)
{
    struct client *c = ctx;
    const struct nv_mesa_config *k = &c->config;
    if (c->render || !c->admitted) return -EACCES;   /* fx-gpunv: the lease holder's (drm.c never sends it) */
    /* The leased scanout is the owner's (offset and pitch from begin). */
    if (!fb || fb->generation != c->owner->generation || fb->bpp != k->cpp * 8u || fb->width < k->width ||
        fb->height < k->height || fb->pitch != k->scanout_pitch) return -EACCES;
    unsigned mode = drm_frame_conversion(fb, false);
    int e = section(c->owner);
    if (e) return e;
    if (mode) {
        /* fx-gpuhist round 26: a 5:5:5 desktop; the whole front buffer converted by the CPU (convert_present). */
        const uint32_t rect[1][6] = {{0, 0, 0, 0, k->width, k->height}};
        e = convert_present(c, fb, mode, false, rect, 1);
    } else
        e = nv_mesa_present(c->nv);
    unsection(c->owner);
    if (e == -EIO) quarantine(c);
    return e;
}

static int present_plane(void *ctx, const struct fb_device *fb, uint32_t plane)
{
    if (((struct client *)ctx)->render) return -EACCES;   /* fx-gpunv, as present */
    /* A single-buffered context renders into the DRI2 front buffer. */
    return plane == CIUKI_DRM_FRONT ? present(ctx, fb) : -EOPNOTSUPP;
}

/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window, boxes placed and clipped by
 * core/display_drawable.c): the named DRI2 buffer (the client's planes have
 * the window's size) copied into the window's visible boxes on the leased
 * scanout by the server's 2D channel, as the X server's DRI2 copy region
 * (nv_mesa_present_window). Same checks as present; a refusal (-EINVAL,
 * -EACCES, -EOPNOTSUPP, or a refused section) touched nothing and fails that
 * request alone; any other failure of the copy or its fence quarantines.
 * fx-gpumerge round 2 (lead decision 1): like the full-screen present, the
 * window present waits for the client's provisional check
 * (CM_NOUVEAU_ADMISSION, fx-nvvieux); the client sends it from its device
 * bootstrap before its first application context (sdk/mesa/device.c
 * cm_device_context, nouveau.c bootstrap), windowed or not. */
static int present_window(void *ctx, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    struct client *c = ctx;
    const struct nv_mesa_config *k = &c->config;
    if (c->render || !c->admitted) return -EACCES;   /* fx-gpunv, as present */
    if (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK) return -EINVAL;
    if (!fb || drm_window_boxes_check(w, fb, k->width, k->height)) return -EINVAL;
    if (fb->generation != c->owner->generation || fb->bpp != k->cpp * 8u || fb->pitch != k->scanout_pitch) return -EACCES;
    /* The 2D owner also runs X1R5G5B5 desktops (engine.c nv2d_format); the client's 16-bit buffers are R5G6B5
     * (Mesa nouveau_get_configs) and IMAGE_BLIT does not convert: on a 5:5:5 screen the copy is the CPU's
     * conversion (fx-gpuhist round 26, lead decision 2, below). */
    unsigned mode = drm_frame_conversion(fb, false);
    if (!mode && fb->bpp == 16 && (fb->red_size != 5 || fb->red_pos != 11 || fb->green_size != 6 ||
                                   fb->green_pos != 5 || fb->blue_size != 5 || fb->blue_pos)) return -EACCES;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    unsigned count = drm_window_rects(w, rect);
    int e = section(c->owner);
    if (e) return e;
    if (mode && count)
        e = convert_present(c, fb, mode, plane == CIUKI_DRM_BACK, rect, count);   /* fx-gpuhist round 26: no engine copy */
    else
        e = nv_mesa_present_window(c->nv, plane == CIUKI_DRM_BACK, rect, count);   /* no box: the fence wait alone */
    unsection(c->owner);
    if (e && e != -EINVAL && e != -EACCES && e != -EOPNOTSUPP) quarantine(c);
    return e;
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

/* fx-gpunv render minor (drm.h open_render; abi.h CIUKI_DRM_RENDER_TOKEN;
 * Linux v6.1.100 drm_file.c drm_open_helper on DRM_MINOR_RENDER): the
 * request is laid out as for QUERY (the same refusals: owner, generation,
 * format, size, heap) and names no lease object, so front, back,
 * color_pitch and flags are 0. The file opens on the device the owner
 * retains (render_device, the native display's), inside one presenter
 * section; nothing is handed over, borrowed or loaded, and no provisional
 * session starts (the native display's covers the device's lifetime). */
static int open_render(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i,
                       void **out)
{
    *out = NULL;
    struct ciuki_w32_render3d_args q = *a;
    q.kind = CIUKI_DRM_QUERY;
    void *none = NULL;
    int e = open_device(s, &q, i, &none);
    if (e) return e;
    i->front = i->back = i->color_pitch = i->flags = 0;
    struct nv_mesa_owner *o = s->device;
    if (!o->render_device) return -EOPNOTSUPP;
    struct client *c = s->host.alloc(s->host.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    memset(c, 0, sizeof(*c));
    c->service = s;
    c->owner = o;
    c->render = true;
    e = section(o);
    if (e) { s->host.free(s->host.ctx, c); return e; }
    e = o->render_device(o->ctx, &c->nv);
    if (!e) e = nv_mesa_render_open(c->nv, &c->file);
    unsection(o);
    if (e) {
        if (e == -EIO) quarantine(c);
        s->host.free(s->host.ctx, c);
        return e;
    }
    *out = c;
    return 0;
}

/* fx-gpunv A9: DRM_IOCTL_WAIT_VBLANK (drm.h wait_vblank; Linux v3.3
 * drm_irq.c drm_wait_vblank, DRM_UNLOCKED) for the WGL client, in the
 * calling thread after the transport released its reservation. Each check
 * runs in one presenter section and the wait sleeps outside it, so the
 * display worker, the cursor and other CONTROLs keep running: upstream
 * DRM_WAIT_ON sleeps without the struct_mutex and the lock. The bound is
 * DRM_WAIT_ON's 3 * DRM_HZ; its expiry is upstream's -EBUSY with the
 * reply filled. fx-gpunv review r1 finding 4: -EBUSY is only that expiry
 * (the client withdraws its swap control on it); a presenter still busy at
 * the bound and the transient refusals of nv_mesa_wait_vblank (Stand by,
 * the scanout lent) answer -EAGAIN, which fails that frame only. The
 * render file has no lease, so no vblank wait. */
static int wait_vblank(void *ctx, struct ciuki_drm_wait_vblank *w)
{
    struct client *c = ctx;
    struct nv_mesa_owner *o = c->owner;
    if (c->render) return -EACCES;
    if (!o->pause || !o->io || !o->io->now_ns) return -EOPNOTSUPP;
    if (!c->checked || !c->admitted) return -EACCES;
    struct nv_mesa_vblank v = {w->type, w->sequence, 0, 0};
    uint64_t end = o->io->now_ns(o->io->ctx) + 3000000000ull;
    for (;;) {
        int last = o->io->now_ns(o->io->ctx) >= end;
        int e = section(o);
        /* The presenter busy (a 2D presenter draw, a mode change): the wait
         * sleeps outside it as the IRQ-driven Linux wait does, within the
         * same 3 s bound (DRM_WAIT_ON 3 * DRM_HZ). */
        if (e == -EBUSY && !last) { o->pause(o->ctx); continue; }
        if (e == -EBUSY) return -EAGAIN;   /* busy through the whole bound: transient */
        if (e) return e;
        e = nv_mesa_wait_vblank(c->nv, &v, last ? 2 : 1);
        unsection(o);
        if (e == NV_MESA_VBLANK_PENDING && !last) { o->pause(o->ctx); continue; }
        if (e == NV_MESA_VBLANK_PENDING) e = -EBUSY;   /* never at poll 2: DRM_WAIT_ON's expiry */
        if (e == -EIO) quarantine(c);
        if (!e || e == -EBUSY) *w = (struct ciuki_drm_wait_vblank){v.type, v.sequence, v.tval_sec, v.tval_usec};
        return e;
    }
}

const struct drm_driver nv_mesa_drm_driver = {.id = NV_MESA_DRIVER_ID, .open = open_device, .close = close_device,
    .control = control, .transfer = transfer, .present = present, .present_plane = present_plane, .poll = poll,
    .present_window = present_window, .control_ref = control_ref, .control_out = nv_mesa_reply_bytes,
    .open_render = open_render, .wait_vblank = wait_vblank};
