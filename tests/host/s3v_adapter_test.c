/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuhist round 20: the REAL ViRGE DRM frontend (src/kernel/drivers/video/s3virge/s3v_3d_drm.c, #included) on
 * the real shared transport (drm/drm.c, render3d.c), over the REAL ViRGE 3D owner (partition planner, window clip,
 * kernel swap composer: s3v_3d_owner.c, s3v_layout.c, s3v_verify.c, dri_alias.c). Modelled, because they have their
 * own gates: the retained DRI1 owner and its server/transport/DMA calls (recorded, with an injectable failure at
 * every step), and the driver's platform entries (presenter section, VRAM view, 2D hand-back, fault: dri.h).
 * What this shows: the OPEN choreography and its unwinding at every failure, enter/leave and scope balance on
 * every path, the file/session/view lifetime, the request validation (buffer index, sizes, regions, bounds), the
 * windowed session (boxes before every CONTROL, kernel swap per box, hand-back after every request, no screen
 * plane transfer), the lost/stale owner, the stop. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include "drm_transport_model.h"
#include "../../src/kernel/drivers/video/historical/dri_owner.h"
#include "../../src/kernel/drivers/video/historical/s3v_dma.h"
#include "../../src/kernel/drivers/video/historical/s3v_3d_owner.h"
#include "../../src/kernel/drivers/video/s3virge/dri.h"
#include "../../src/kernel/drivers/video/s3virge/s3v_3d_drm.h"
#include "../../src/kernel/drivers/video/s3virge/s3v_3d_drm.c"

#define W 640u
#define H 480u
#define PITCH 1280u
#define VRAM 0x400000u

static struct {
    unsigned steps, fail_at, enters, leaves, sessions, session_closes, views, view_ends, files, file_closes, scopes,
             submits, swaps, idles, transfers, handbacks, faults, windowed_on, staging_uploads, grants, contexts,
             boxes_set, locks, locked, ctx_destroys;
    int in_section, owner_live, available, query_error;
    int enter_error;
    /* fx-gpuedges E1: the presenter's prepare step around the view's claim (render3d.h render3d_vram_*) */
    int pinned, prepare_error;
    unsigned prepares, prepareds, pinned_views, close_pin_after;
    unsigned char vram[VRAM];
    unsigned char staging[2][65536];
    unsigned indices[2];
    struct drm_user_copy user;
    unsigned last_bytes;
    int swap_mode;
} m;
static struct gpuhist_s3v_3d session;
static struct gpuhist_dri_owner fake_owner;

/* the injected failure: not -EIO, which the frontend treats as an engine fault (device lost) */
#define INJECT (-28)
static int step(void) { return ++m.steps == m.fail_at ? INJECT : 0; }
static struct gpuhist_dri_physical physical(void)
{
    return (struct gpuhist_dri_physical){.generation = 7, .registers = 0xe1000000u, .register_bytes = 0x10000,
        .framebuffer = 0xe0000000u, .framebuffer_bytes = VRAM, .visible_bytes = W * H * 2, .width = W, .height = H,
        .pitch = PITCH, .bpp = 16, .device = 0x5631};
}

/* ---- the platform entries (dri.h) ---------------------------------------------------------------------------- */
int s3virge_3d_query(struct s3v_3d_mode *out)
{
    struct gpuhist_dri_physical p = physical();
    struct gpuhist_s3v_plan_request r = {.vram_bytes = p.framebuffer_bytes, .width = W, .height = H, .pitch = PITCH,
        .cpp = 2, .texture_bytes = 0};
    struct gpuhist_s3v_layout l;
    int e = m.query_error ? m.query_error : gpuhist_s3v_layout_plan(&r, &l);
    if (e) return e;
    *out = (struct s3v_3d_mode){.generation = 7, .width = W, .height = H, .pitch = PITCH, .layout = l, .vram_bytes = VRAM};
    return 0;
}
bool s3virge_3d_available(unsigned generation) { return m.available && generation == 7; }
int s3virge_3d_enter(unsigned generation)
{
    assert(!m.in_section && generation == 7);
    if (m.enter_error) return m.enter_error;
    m.in_section = 1; ++m.enters;
    return 0;
}
void s3virge_3d_leave(void) { assert(m.in_section); m.in_section = 0; ++m.leaves; }
/* fx-gpuedges E1: fbdev's pin, taken outside every presenter section (fbdev.c fbdev_render3d_prepare_cancel). */
int fbdev_render3d_prepare(uint32_t generation)
{
    assert(!m.in_section && !m.pinned && generation == 7);
    if (m.prepare_error) return m.prepare_error;
    m.pinned = 1; ++m.prepares;
    m.close_pin_after = m.session_closes;
    return 0;
}
void fbdev_render3d_prepared(void) { assert(m.pinned && !m.in_section); m.pinned = 0; ++m.prepareds; }
const struct gpuhist_s3v_3d *s3virge_3d_session(void) { return session.planned ? &session : NULL; }
int s3virge_3d_session_open(unsigned texture_bytes)
{
    struct gpuhist_dri_physical p = physical();
    int e = step();
    (void)texture_bytes;
    assert(m.in_section && !session.planned);
    if (e) return e;
    e = gpuhist_s3v_3d_plan(&session, &p, 0);
    if (e) return e;
    ++m.sessions;
    m.owner_live = 1;
    m.grants = 0;                       /* a new owner grants its buffers afresh */
    memset(&fake_owner, 0, sizeof fake_owner);
    fake_owner.device.buffer_bytes = 65536;
    return 0;
}
int s3virge_3d_session_close(void)
{
    int e = step();
    if (e) return e;
    m.owner_live = 0;
    if (session.planned) { assert(!gpuhist_s3v_3d_release(&session)); ++m.session_closes; }
    return 0;
}
struct gpuhist_dri_owner *s3virge_dri_current(void) { return m.owner_live ? &fake_owner : NULL; }
int s3virge_3d_view_begin(void)
{
    int e = step();
    assert(m.in_section);
    if (!e) { ++m.views; if (m.pinned) ++m.pinned_views; }   /* fx-gpuedges E1: the claim is made under the pin */
    return e;
}
int s3virge_3d_transfer(unsigned region, unsigned offset, void *buffer, unsigned bytes, bool write)
{
    const struct gpuhist_s3v_3d *s = s3virge_3d_session();
    unsigned base, size = PITCH * H;
    assert(m.in_section && buffer && bytes);
    if (!s) return -ESTALE;
    switch (region) {
    case 1: base = s->layout.texture; size = s->layout.texture_bytes; break;
    case 2: base = 0; break;
    case 3: base = s->layout.back; break;
    case 4: base = s->layout.depth; break;
    default: return -EINVAL;
    }
    if (region == 2 && s->clip.active) return -EPERM;
    if (offset > size || bytes > size - offset) return -EINVAL;
    ++m.transfers;
    if (write) memcpy(m.vram + base + offset, buffer, bytes); else memcpy(buffer, m.vram + base + offset, bytes);
    return 0;
}
void s3virge_3d_set_windowed(bool on) { m.windowed_on = on; }
int s3virge_3d_handback2d(void) { assert(m.in_section); ++m.handbacks; return 0; }
void s3virge_3d_fault(int error) { (void)error; ++m.faults; }
int s3virge_3d_window(const int32_t (*boxes)[4], unsigned count)
{ ++m.boxes_set; return session.planned ? gpuhist_s3v_3d_set_window(&session, boxes, count) : -ESTALE; }
int s3virge_3d_origin(int32_t x, int32_t y) { return session.planned ? gpuhist_s3v_3d_set_origin(&session, x, y) : -ESTALE; }
int s3virge_3d_fullscreen(void) { if (session.planned) gpuhist_s3v_3d_set_fullscreen(&session); return 0; }
int s3virge_3d_swap_mode(bool on) { m.swap_mode = on; return session.planned ? gpuhist_s3v_3d_swap_mode(&session, on) : -ESTALE; }

/* ---- the retained owner's calls (recorded) ------------------------------------------------------------------- */
int gpuhist_dri_file_open(struct gpuhist_dri_transport *t, const void *identity, uint32_t process, uint32_t *owner)
{ (void)t; (void)identity; (void)process; int e = step(); if (e) return e; ++m.files; *owner = 5; return 0; }
int gpuhist_dri_file_close(struct gpuhist_dri_transport *t, const void *identity, uint32_t process)
{ (void)t; (void)identity; (void)process; int e = step(); if (!e) ++m.file_closes; return e; }
int gpuhist_dri_file_magic(struct gpuhist_dri_transport *t, const void *identity, uint32_t process, uint32_t *magic)
{ (void)t; (void)identity; (void)process; int e = step(); *magic = 9; return e; }
int gpuhist_dri_transport_enter_server(struct gpuhist_dri_transport *t)
{ (void)t; int e = step(); if (!e) ++m.scopes; return e; }
int gpuhist_dri_transport_enter(struct gpuhist_dri_transport *t, const void *identity, uint32_t process,
                                const struct drm_user_copy *u)
{ (void)t; (void)identity; (void)process; int e = step(); if (e) return e; ++m.scopes; m.user = *u; return 0; }
int gpuhist_dri_transport_leave(struct gpuhist_dri_transport *t) { (void)t; assert(m.scopes); --m.scopes; return 0; }
int dri1_server_auth(struct dri1_server *s, uint32_t magic) { (void)s; assert(magic == 9); return step(); }
int dri1_server_lock(struct dri1_server *s, uint32_t id, unsigned flags)
{ (void)s; assert(id == 1 && !flags && m.scopes == 0 && !m.locked); int e = step(); if (!e) { m.locked = 1; ++m.locks; } return e; }
int dri1_server_unlock(struct dri1_server *s, uint32_t id) { (void)s; assert(id == 1 && m.locked); m.locked = 0; return 0; }
int dri1_server_context_destroy(struct dri1_server *s, uint32_t id)
{ (void)s; assert(id == 1 && m.contexts > m.ctx_destroys); ++m.ctx_destroys; return 0; }
int dri1_server_context_create_kernel(struct dri1_server *s, uint32_t owner, uint32_t *context)
{ (void)s; assert(owner == 5); int e = step(); if (!e) { *context = 1; ++m.contexts; } return e; }
int dri1_dma_begin(drm_device_t *d, unsigned owner) { (void)d; assert(owner == 5); return step(); }
int dri1_dma_grant(drm_device_t *d, drm_dma_t *r)
{
    int e = step();
    (void)d;
    if (e) return e;
    assert(m.grants < 2 && r->request_count == 1 && r->request_size == 65536);
    m.indices[m.grants] = m.grants ? 5 : 3;
    r->request_indices[0] = (int)m.indices[m.grants];
    r->request_sizes[0] = 65536;
    r->granted_count = 1;
    ++m.grants;
    return 0;
}
int dri1_dma_idle(drm_device_t *d) { (void)d; ++m.idles; return step(); }
int gpuhist_s3v_dma_settle(drm_device_t *d) { return dri1_dma_idle(d); }
int dri1_dma_unpin(drm_device_t *d, unsigned owner) { (void)d; assert(owner == 5); return 0; }
void *dri1_dma_staging(drm_device_t *d, unsigned owner, unsigned index)
{ (void)d; assert(owner == 5); return index == m.indices[0] ? m.staging[0] : index == m.indices[1] ? m.staging[1] : NULL; }
int gpuhist_dri_transport_upload(struct gpuhist_dri_transport *t, int context, unsigned index, unsigned offset,
                                 uint32_t address, unsigned bytes)
{
    unsigned slot = index == m.indices[0] ? 0 : 1;
    (void)t;
    assert(m.scopes && context == 1);
    if ((index != m.indices[0] && index != m.indices[1]) || offset > 65536u || bytes > 65536u - offset) return -EINVAL;
    int e = m.user.read(m.user.ctx, m.staging[slot] + offset, address, bytes);
    if (!e) ++m.staging_uploads;
    return e;
}
int gpuhist_s3v_dma_submit(drm_device_t *d, unsigned owner, const struct gpuhist_s3v_submission *client)
{
    struct gpuhist_s3v_submission r;
    (void)d;
    assert(m.scopes && owner == 5);
    int e = m.user.read(m.user.ctx, &r, (uint32_t)(uintptr_t)client, sizeof r);
    if (e) return e;
    assert(r.context == 1 && (r.index == m.indices[0] || r.index == m.indices[1]));
    e = step();
    if (e) return e;
    ++m.submits;
    m.last_bytes = r.bytes;
    return 0;
}

/* ---- the harness --------------------------------------------------------------------------------------------- */
static struct render3d_service svc;
static struct fb_device fb;
const struct fb_device *fbdev_get(void) { return &fb; }   /* round 26: the screen of the leased CONTROL swap */
static void *host_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void host_free(void *c, void *p) { (void)c; free(p); }
static uint64_t host_now(void *c) { (void)c; return 1; }
static const struct render3d_host host = {.alloc = host_alloc, .free = host_free, .now_us = host_now};
static struct ciuki_w32_render3d_args args(unsigned kind, uint32_t token, uint32_t context, uint32_t bytes)
{
    return (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = kind, .token = token, .generation = 7,
        .context = context, .width = W, .height = H, .bytes = bytes};
}
static int window_client;   /* the OPEN comes from a window drawable (display_drawable.c: verified, not a lease) */
static int call(struct ciuki_w32_render3d_args *a, void *data)
{
    if (window_client && a->kind == CIUKI_DRM_OPEN) return drm_dispatch(&svc, 50, a, data, a->bytes, &fb, true);
    return drm_model_dispatch(&svc, 50, a, data, &fb, true);
}
static void balanced(void)
{ assert(!m.in_section && !m.scopes && m.enters == m.leaves && !m.pinned && m.prepares == m.prepareds); }
static void up(int window)
{
    const struct render3d_backend *b = s3virge_3d_backend();
    memset(&m, 0, sizeof m);
    memset(&session, 0, sizeof session);
    rec = (struct s3v_client){0};
    memset(&plat, 0, sizeof plat);
    memset(&svc, 0, sizeof svc);
    memset(&drm_model, 0, sizeof drm_model);
    m.available = 1;
    fb = (struct fb_device){.generation = 7, .width = W, .height = H, .bpp = 16};
    assert(b->drm == &s3virge_drm_driver && !b->attach(&svc, &host, 7) && svc.backend == b);
    window_client = window != 0;
    assert(b->qualified(svc.device, 7) && !b->qualified(svc.device, 8));
}
static void down(void)
{
    int stopped = s3virge_3d_drm_stop();
    if (stopped) fprintf(stderr, "stop %d open=%d users=%d fail_at=%u steps=%u\n", stopped, rec.open, (int)svc.drm_users, m.fail_at, m.steps);
    assert(!stopped);
    balanced();
}

static void lease_flow(void)
{
    struct ciuki_drm_info info = {0}, plan;
    struct ciuki_w32_render3d_args q, a, c;
    unsigned char words[256], back[64], row[64];
    struct s3v_drm_submit *sub = calloc(1, sizeof *sub);
    up(0);
    q = args(CIUKI_DRM_QUERY, 0, 0, sizeof info);
    assert(!call(&q, &info));
    assert(info.driver == S3V_DRM_DRIVER_ID && info.chipset == S3V_DRM_CHIPSET && info.width == W && info.height == H &&
           info.color_bits == 16 && info.depth_bits == 16 && info.front == 0 && info.color_pitch == PITCH &&
           info.back > 0 && info.depth > info.back && info.texture > info.depth && info.texture_bytes > 0 &&
           info.generation == 7 && info.aperture_pitch == 0);
    assert(!m.sessions && !rec.open);                                     /* QUERY opens nothing */
    plan = info;
    a = args(CIUKI_DRM_OPEN, CIUKI_DRM_DESKTOP_TOKEN, 0, sizeof info);
    assert(call(&a, &info) == -EOPNOTSUPP);                              /* the desktop's own client is the CPU path's */
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info); a.width = 320; a.height = 240;
    assert(call(&a, &info) == -EOPNOTSUPP);                              /* the 3D surfaces are the whole screen */
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    m.query_error = -EOPNOTSUPP; assert(call(&a, &info) == -EOPNOTSUPP && !m.sessions); m.query_error = 0;
    assert(!call(&a, &info));
    assert(rec.open && !rec.windowed && m.sessions == 1 && m.views == 1 && m.files == 1 && m.grants == 2 &&
           info.aperture_pitch == (3u | (5u << 8)) && info.driver == S3V_DRM_DRIVER_ID && info.back == plan.back &&
           info.texture == plan.texture && a.context != 0);
    balanced();
    assert(call(&a, &info) == -EBUSY);                                    /* one client per service */
    c = args(CIUKI_DRM_OPEN, 0x78, 0, sizeof info);
    assert(call(&c, &info) == -EBUSY);
    uint32_t handle = a.context;

    /* UPLOAD to a staging buffer through the transport's copied scope, then SUBMIT it */
    for (unsigned i = 0; i < sizeof words; ++i) words[i] = (unsigned char)(i * 3u + 1u);
    struct ciuki_w32_render3d_args u = args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof words);
    u.format = S3V_DRM_REGION_STAGING; u.resource = 0;
    assert(!call(&u, words) && m.staging_uploads == 1 && !memcmp(m.staging[0], words, sizeof words));
    u.format = S3V_DRM_REGION_STAGING + 1; assert(!call(&u, words) && !memcmp(m.staging[1], words, sizeof words));
    u.format = S3V_DRM_REGION_STAGING + 2; assert(call(&u, words) == -EINVAL);   /* two buffers only */
    u.format = S3V_DRM_REGION_STAGING; u.resource = 4; assert(!call(&u, words) && !memcmp(m.staging[0] + 4, words, sizeof words));
    u.resource = 65536u - 16u; assert(call(&u, words) == -EINVAL);                     /* past the buffer */
    u.resource = 0; assert(!call(&u, words));
    struct ciuki_w32_render3d_args rd = args(CIUKI_DRM_READ, 0x77, handle, sizeof words);
    rd.format = S3V_DRM_REGION_STAGING; assert(call(&rd, words) == -EINVAL);     /* staging is write only */
    balanced();
    c = args(CIUKI_DRM_CONTROL, 0x77, handle, sizeof *sub); c.resource = S3V_DRM_CMD_SUBMIT;
    sub->index = 3; sub->bytes = sizeof words; sub->dirty = 0x55; sub->vertex_prim = 4;
    assert(!call(&c, sub) && m.submits == 1 && m.last_bytes == sizeof words && m.idles >= 1);
    balanced();
    sub->index = 5; assert(!call(&c, sub) && m.submits == 2);
    sub->index = 4; assert(call(&c, sub) == -EINVAL && m.submits == 2);          /* a buffer this file was not granted */
    sub->index = 3;
    struct ciuki_w32_render3d_args f = c; f.bytes = sizeof *sub - 4; assert(call(&f, sub) == -EINVAL);
    f = c; f.token = 0x99; assert(call(&f, sub) == -EACCES);
    f = c; f.generation = 9; assert(call(&f, sub) == -EACCES);
    f = c; f.resource = 99; assert(call(&f, sub) == -ENOTTY);
    balanced();
    /* a refused stream is the DRM's answer and leaves the session usable */
    m.fail_at = m.steps + 1; assert(call(&c, sub) == INJECT && !m.faults);
    m.fail_at = 0; assert(!call(&c, sub));
    /* IDLE and SWAP */
    f = args(CIUKI_DRM_CONTROL, 0x77, handle, 0); f.resource = S3V_DRM_CMD_IDLE;
    unsigned idles = m.idles; assert(!call(&f, NULL) && m.idles == idles + 1);
    f.resource = S3V_DRM_CMD_SWAP;
    unsigned submits = m.submits;
    assert(!call(&f, NULL) && m.submits == submits + 1 && !m.swap_mode && m.last_bytes == GPUHIST_S3V_SWAP_WORDS * 4u);   /* one BitBLT */
    balanced();
    f.bytes = 4; uint32_t junk = 0; assert(call(&f, &junk) == -EINVAL);
    /* bounded transfers through the kernel's own view */
    for (unsigned i = 0; i < sizeof row; ++i) row[i] = (unsigned char)(0xa0 + i);
    u = args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof row);
    u.format = CIUKI_DRM_TEXTURE; u.resource = 512;
    assert(!call(&u, row) && !memcmp(m.vram + plan.texture + 512, row, sizeof row));
    rd = u; rd.kind = CIUKI_DRM_READ; assert(!call(&rd, back) && !memcmp(back, row, sizeof row));
    u.format = CIUKI_DRM_BACK; u.resource = PITCH * (H - 1); assert(!call(&u, row));
    u.format = CIUKI_DRM_DEPTH; u.resource = 0; assert(!call(&u, row) && !memcmp(m.vram + plan.depth, row, sizeof row));
    u.format = CIUKI_DRM_FRONT; u.resource = 0; assert(!call(&u, row));
    u.format = CIUKI_DRM_BACK; u.resource = PITCH * H - 32; assert(call(&u, row) == -EINVAL);   /* one byte over */
    u.format = CIUKI_DRM_TEXTURE; u.resource = plan.texture_bytes - 32; assert(call(&u, row) == -EINVAL);
    u.format = CIUKI_DRM_TEXTURE; u.resource = 0xffffff00u; assert(call(&u, row) == -EINVAL);
    u.format = CIUKI_DRM_AGP_TEXTURE; u.resource = 0; assert(call(&u, row) == -EINVAL);
    u.format = CIUKI_DRM_TEXTURE; u.resource = 0; u.bytes = S3V_DRM_MAX_TRANSFER + 4; assert(call(&u, row) == -EINVAL);
    u.bytes = 0; assert(call(&u, row) == -EINVAL);
    f = u; f.bytes = sizeof row; f.token = 0x99; assert(call(&f, row) == -EACCES);
    balanced();
    /* PRESENT is not this family's way to show a frame */
    struct ciuki_w32_render3d_args pr = args(CIUKI_DRM_PRESENT, 0x77, handle, 0);
    assert(call(&pr, NULL) == -EOPNOTSUPP);
    /* a window swap is not a CONTROL of a lease session, a lease session has no window present */
    /* the owner went away (a 2D operation or a mode change ended the session): every request is stale */
    m.owner_live = 0;
    c.resource = S3V_DRM_CMD_SUBMIT; assert(call(&c, sub) == -ESTALE);
    u = args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof row); u.format = CIUKI_DRM_TEXTURE;
    assert(call(&u, row) == -ESTALE);
    balanced();
    m.owner_live = 1;
    /* CLOSE: file, session, view; a second open works */
    struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, handle, 0);
    assert(!call(&cl, NULL) && !rec.open && m.file_closes == 1 && m.session_closes == 1);
    balanced();
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info) && rec.open && m.sessions == 2);
    down();
    assert(!rec.open && m.session_closes == 2 && m.file_closes == 2);
    free(sub);
    puts("s3v adapter: lease session: QUERY/OPEN/UPLOAD/SUBMIT/IDLE/SWAP/transfers/CLOSE/stop PASS");
}

/* The OPEN choreography fails at every step in turn: nothing the failed attempt took stays. */
static void open_failures(void)
{
    struct ciuki_drm_info info;
    unsigned clean = 0;
    for (unsigned at = 1; at < 40; ++at) {
        struct ciuki_w32_render3d_args a;
        int e;
        up(0);
        m.fail_at = at;
        a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
        e = call(&a, &info);
        if (!e) { assert(m.steps < at); ++clean; m.fail_at = 0; down(); break; }
        assert(e == INJECT && !rec.open && !m.windowed_on);
        balanced();
        assert(m.files == m.file_closes && m.sessions == m.session_closes && m.views >= m.view_ends);
        assert(!session.planned && !m.owner_live);
        /* the same service opens normally afterwards */
        m.fail_at = 0;
        a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
        assert(!call(&a, &info) && rec.open);
        down();
    }
    assert(clean == 1);
    puts("s3v adapter: OPEN fails at each of its steps in turn: scope balanced, file and session undone, reopen works PASS");
}

static void window_flow(void)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a, c, pr;
    struct render3d_window w;
    struct s3v_drm_submit *sub = calloc(1, sizeof *sub);
    unsigned char row[64] = {1};
    const struct render3d_backend *b;
    up(1);
    b = s3virge_3d_backend();
    a = args(CIUKI_DRM_OPEN, 0x21, 0, sizeof info); a.width = 200; a.height = 150;
    assert(call(&a, &info) == -EOPNOTSUPP && !m.sessions);                 /* a window OPEN says so */
    a.resource = S3V_DRM_OPEN_WINDOWED; a.width = W + 1; assert(call(&a, &info) < 0 && !m.sessions);   /* the transport or the family refuses */
    a.width = 0; assert(call(&a, &info) < 0 && !m.sessions);
    a.width = 200;
    assert(!call(&a, &info) && rec.open && rec.windowed && m.windowed_on && session.clip.active && !session.clip.count);
    balanced();
    uint32_t handle = a.context;
    /* nothing of the window is visible until the desktop's boxes arrive: a draw has no box to land in */
    memset(&w, 0, sizeof w);
    w.x = 100; w.y = 60; w.count = 2;
    w.box[0].x1 = 100; w.box[0].y1 = 60; w.box[0].x2 = 300; w.box[0].y2 = 100;
    w.box[1].x1 = 100; w.box[1].y1 = 100; w.box[1].x2 = 250; w.box[1].y2 = 210;
    assert(!b->drm_window_clip(svc.device, &w) && session.clip.active && session.clip.count == 2 &&
           session.clip.box[1].x2 == 250);
    c = args(CIUKI_DRM_CONTROL, 0x21, handle, sizeof *sub); c.resource = S3V_DRM_CMD_SUBMIT;
    sub->index = 3; sub->bytes = 256;
    unsigned handbacks = m.handbacks;
    assert(!call(&c, sub) && m.handbacks == handbacks + 1);                /* every windowed request hands the 2D engine back */
    c.resource = S3V_DRM_CMD_SWAP; c.bytes = 0; assert(call(&c, NULL) == -EOPNOTSUPP);   /* a window's swap is PRESENT_WINDOW */
    /* the screen plane is the desktop's: no CPU transfer of it */
    struct ciuki_w32_render3d_args u = args(CIUKI_DRM_UPLOAD, 0x21, handle, sizeof row);
    u.format = CIUKI_DRM_FRONT; assert(call(&u, row) == -EPERM);
    struct ciuki_w32_render3d_args rd = u; rd.kind = CIUKI_DRM_READ; assert(call(&rd, row) == -EPERM);
    u.format = CIUKI_DRM_BACK; assert(!call(&u, row));
    /* PRESENT_WINDOW: the kernel composes one BitBLT per visible box with the window's origin */
    pr = args(CIUKI_DRM_PRESENT_WINDOW, 0x21, handle, 0);
    unsigned submits = m.submits;
    assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_BACK, &w) && m.submits == submits + 1 && !m.swap_mode &&
           session.origin_x == 100 && session.origin_y == 60 && m.handbacks == handbacks + 2);
    assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &w) && m.submits == submits + 2);   /* the desktop's repaint */
    assert(s3v_present_window(&rec, &fb, 9, &w) == -EINVAL);
    balanced();
    /* a window with no visible box: nothing to copy, nothing dispatched */
    w.count = 0; submits = m.submits;
    assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_BACK, &w) && m.submits == submits);
    /* a count beyond the record's capacity never reads past the box array (ASan) */
    memset(&w, 0, sizeof w);
    for (unsigned i = 0; i < R3D_WINDOW_BOXES; ++i) { w.box[i].x1 = (int32_t)i * 10; w.box[i].x2 = w.box[i].x1 + 10; w.box[i].y2 = 10; }
    w.count = 1000;
    assert(!b->drm_window_clip(svc.device, &w) && session.clip.count == R3D_WINDOW_BOXES);
    /* the box hook refuses without a windowed client */
    (void)pr;
    down();
    up(0);
    memset(&w, 0, sizeof w);
    assert(b->drm_window_clip(svc.device, &w) == -EACCES);                  /* no client */
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info) && !rec.windowed);
    assert(b->drm_window_clip(svc.device, &w) == -EACCES);                  /* a lease client has no window */
    assert(s3v_present_window(&rec, &fb, CIUKI_DRM_BACK, &w) == -EOPNOTSUPP);
    down();
    free(sub);
    puts("s3v adapter: window session: boxes before every CONTROL, PRESENT_WINDOW per box with the origin, hand-back, no screen plane PASS");
}

static void stop_and_lost(void)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a, c;
    struct s3v_drm_submit *sub = calloc(1, sizeof *sub);
    up(0);
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info));
    c = args(CIUKI_DRM_CONTROL, 0x77, a.context, sizeof *sub); c.resource = S3V_DRM_CMD_SUBMIT;
    sub->index = 3; sub->bytes = 128;
    /* an engine fault (-EIO) loses the device for this boot */
    m.fail_at = m.steps + 1;
    int e = call(&c, sub);
    assert(e == INJECT && !m.faults);                                      /* not an engine fault: only EIO quarantines */
    m.fail_at = 0;
    struct ciuki_w32_render3d_args idle = args(CIUKI_DRM_CONTROL, 0x77, a.context, 0); idle.resource = S3V_DRM_CMD_IDLE;
    assert(!call(&idle, NULL));
    /* the owner's stop closes the client as CLOSE does */
    assert(!s3virge_3d_drm_stop() && !rec.open && m.session_closes == 1 && m.file_closes == 1);
    balanced();
    assert(call(&c, sub) < 0);
    /* a second attach after the stop, on a new generation, serves again */
    up(0);
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info));
    m.enter_error = -EBUSY;                                                /* the presenter section is busy */
    assert(call(&c, sub) < 0 && rec.open);
    m.enter_error = 0;
    down();
    free(sub);
    puts("s3v adapter: stop closes the client like CLOSE; a busy presenter section leaves the session alone PASS");
}

/* fx-gpuedges E1: the OPEN section that claims the view runs inside the presenter's prepare step, the CLOSE section
 * is followed by one more pin (the 2D rows re-planned without the claim), a refused pin refuses the OPEN with nothing
 * done and never fails a CLOSE, and a stop's close takes no pin. */
static void vram_bracket(void)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a, cl;
    up(0);
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info) && rec.open && m.views == 1 && m.pinned_views == 1 && m.prepares == 1);
    balanced();
    cl = args(CIUKI_DRM_CLOSE, 0x77, a.context, 0);
    assert(!call(&cl, NULL) && !rec.open && m.session_closes == 1 && m.prepares == 2 && m.close_pin_after == 1);
    balanced();
    m.prepare_error = -EBUSY;
    unsigned enters = m.enters;
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(call(&a, &info) == -EBUSY && !rec.open && m.enters == enters && m.sessions == 1 && m.views == 1);
    m.prepare_error = 0;
    balanced();
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info) && rec.open && m.pinned_views == 2 && m.prepares == 3);
    m.prepare_error = -EBUSY;   /* the desktop is drawing: the CLOSE still ends the session */
    cl = args(CIUKI_DRM_CLOSE, 0x77, a.context, 0);
    assert(!call(&cl, NULL) && !rec.open && m.session_closes == 2 && m.prepares == 3);
    m.prepare_error = 0;
    balanced();
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info) && rec.open && m.prepares == 4);
    assert(!s3virge_3d_drm_stop() && !rec.open && m.session_closes == 3 && m.prepares == 4);   /* presenter held */
    balanced();
    puts("fx-gpuedges E1 s3virge: OPEN claims the view under the presenter's prepare pin, CLOSE re-plans the 2D rows "
         "after the claim went, a refused pin refuses OPEN and never CLOSE, a stop takes no pin PASS");
}

int main(void)
{
    vram_bracket();
    lease_flow();
    open_failures();
    window_flow();
    stop_and_lost();
    puts("s3v adapter: PASS");
    return 0;
}
