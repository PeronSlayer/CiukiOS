/* SPDX-License-Identifier: GPL-2.0-only
 * fx-tridentxp round 3: the REAL Trident DRM frontend (src/kernel/drivers/video/trident/trident_3d_drm.c,
 * #included) on the real shared transport (drm/drm.c, render3d.c), over the REAL Trident 3D owner (planner,
 * binding, window clip: trident_3d_owner.c, trident_layout.c, dri_alias.c and both verifiers). Modelled, because
 * they have their own gates: the retained DRI1 owner and its server/transport/DMA calls and the two submissions
 * (recorded, with an injectable failure at every step), and the driver's platform entries (presenter section,
 * VRAM view, swap, 2D hand-back, fault, attempt marker: dri.h). Structure of the ViRGE adapter test of fx-gpuhist
 * round 20 (s3v_adapter_test.c). What this shows: the OPEN choreography and its unwinding at every failure, the
 * durable attempt marker around every session, enter/leave and scope balance on every path, the request
 * validation (buffer index, record sizes for the Blade pairs and the XP words, regions, bounds), the engine of each
 * chip reaching its own submission with the kernel binding, the swap, the windowed session (boxes before every
 * CONTROL, swap per box with the window's origin, hand-back after every request, no screen-plane transfer), the
 * stale owner and the stop. */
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
#include "../../src/kernel/drivers/video/historical/trident_submit.h"
#include "../../src/kernel/drivers/video/historical/trident_3d_owner.h"
#include "../../src/kernel/drivers/video/trident/dri.h"
#include "../../src/kernel/drivers/video/trident/trident_3d_drm.h"
#include "../../src/kernel/drivers/video/trident/trident_3d_drm.c"

#define W 640u
#define H 480u
#define VRAM 0x800000u

static struct {
    unsigned chip;
    unsigned steps, fail_at, enters, leaves, sessions, session_closes, views, files, file_closes, scopes,
             blade_submits, xp_submits, swaps, idles, transfers, handbacks, faults, windowed_on, staging_uploads,
             grants, contexts, boxes_set, marks, unmarks;
    int in_section, owner_live, available, query_error, enter_error, mark_error;
    /* fx-gpuedges E1: the presenter's prepare step around the view's claim (render3d.h render3d_vram_*) */
    int pinned, prepare_error;
    unsigned prepares, prepareds, pinned_views, close_pin_after;
    unsigned green;   /* round 8: the desktop's green bits (6 = R5G6B5) */
    unsigned char vram[VRAM];
    unsigned char staging[2][65536];
    unsigned indices[2];
    struct drm_user_copy user;
    unsigned last_count, last_shift;
    int32_t swap_ox, swap_oy;
    unsigned swap_boxes;
    struct gpuhist_trident_binding last_binding;
} m;
static struct gpuhist_trident_3d session;
static struct gpuhist_dri_owner fake_owner;

#define INJECT (-28)   /* not -EIO, which the frontend treats as an engine fault (device lost) */
static int step(void) { return ++m.steps == m.fail_at ? INJECT : 0; }
static struct gpuhist_dri_physical physical(void)
{
    return (struct gpuhist_dri_physical){.generation = 7, .registers = 0xe1000000u, .register_bytes = 0x20000,
        .framebuffer = 0xe0000000u, .framebuffer_bytes = VRAM, .visible_bytes = W * H * 2, .width = W, .height = H,
        .pitch = W * 2, .bpp = 16, .device = m.chip, .revision = 0x0f};
}

/* ---- the platform entries (dri.h) ---------------------------------------------------------------------------- */
int trident_3d_query(struct trident_3d_mode *out)
{
    struct gpuhist_dri_physical p = physical();
    struct gpuhist_trident_layout l;
    bool xp = false;
    int e = m.query_error ? m.query_error : gpuhist_trident_3d_layout(&p, &l, &xp);
    if (e) return e;
    *out = (struct trident_3d_mode){.generation = 7, .device = m.chip, .revision = p.revision, .width = W,
        .height = H, .pitch = W * 2, .cpp = 2, .layout = l, .vram_bytes = VRAM, .xp = xp, .green = m.green};
    return 0;
}
bool trident_3d_available(unsigned generation) { return m.available && generation == 7; }
int trident_3d_enter(unsigned generation)
{
    assert(!m.in_section && generation == 7);
    if (m.enter_error) return m.enter_error;
    m.in_section = 1; ++m.enters;
    return 0;
}
void trident_3d_leave(void) { assert(m.in_section); m.in_section = 0; ++m.leaves; }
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
const struct gpuhist_trident_3d *trident_3d_session(void) { return session.planned ? &session : NULL; }
int trident_3d_session_open(void)
{
    struct gpuhist_dri_physical p = physical();
    int e = step();
    assert(m.in_section && !session.planned && m.marks > m.unmarks);   /* the marker precedes every session */
    if (e) return e;
    e = gpuhist_trident_3d_plan(&session, &p);
    if (e) return e;
    ++m.sessions;
    m.owner_live = 1;
    m.grants = 0;
    memset(&fake_owner, 0, sizeof fake_owner);
    fake_owner.device.buffer_bytes = 65536;
    return 0;
}
int trident_3d_session_close(void)
{
    int e = step();
    if (e) return e;
    m.owner_live = 0;
    if (session.planned) { assert(!gpuhist_trident_3d_release(&session)); ++m.session_closes; }
    return 0;
}
struct gpuhist_dri_owner *trident_dri_current(void) { return m.owner_live ? &fake_owner : NULL; }
int trident_3d_view_begin(void)
{
    int e = step();
    assert(m.in_section);
    if (!e) { ++m.views; if (m.pinned) ++m.pinned_views; }   /* fx-gpuedges E1: the claim is made under the pin */
    return e;
}
int trident_3d_transfer(unsigned region, unsigned offset, void *buffer, unsigned bytes, bool write)
{
    const struct gpuhist_trident_3d *s = trident_3d_session();
    unsigned base, size;
    assert(m.in_section && buffer && bytes);
    if (!s) return -ESTALE;
    size = s->layout.buffer_bytes;
    switch (region) {
    case 1: base = s->layout.texture; size = s->layout.texture_bytes; break;
    case 2: base = 0; break;
    case 3: base = s->layout.back; break;
    case 4: base = s->layout.depth; break;
    default: return -EINVAL;
    }
    if (region == 2 && s->clip.active) return -EPERM;
    if (!size || offset > size || bytes > size - offset) return -EINVAL;
    ++m.transfers;
    if (write) memcpy(m.vram + base + offset, buffer, bytes); else memcpy(buffer, m.vram + base + offset, bytes);
    return 0;
}
int trident_3d_swap(const int32_t (*boxes)[4], unsigned count, int32_t ox, int32_t oy)
{
    assert(m.in_section && session.planned);
    int e = step();
    if (e) return e;
    ++m.swaps;
    m.swap_boxes = boxes ? count : 0;
    m.swap_ox = ox; m.swap_oy = oy;
    /* round 9: the copy driver.c makes, back plane into the screen (VRAM offset 0, the scanout), unconverted */
    const int32_t whole[1][4] = {{0, 0, (int32_t)W, (int32_t)H}};
    if (!boxes) { boxes = whole; count = 1; ox = oy = 0; }
    for (unsigned i = 0; i < count; ++i)
        for (int32_t y = boxes[i][1]; y < boxes[i][3]; ++y)
            memcpy(m.vram + (size_t)y * W * 2 + (size_t)boxes[i][0] * 2,
                   m.vram + session.layout.back + (size_t)(y - oy) * W * 2 + (size_t)(boxes[i][0] - ox) * 2,
                   (size_t)(boxes[i][2] - boxes[i][0]) * 2);
    return 0;
}
void trident_3d_set_windowed(bool on) { m.windowed_on = on; }
int trident_3d_handback2d(void) { assert(m.in_section); ++m.handbacks; return 0; }
void trident_3d_fault(int error) { (void)error; ++m.faults; }
int trident_3d_window(const int32_t (*boxes)[4], unsigned count)
{ ++m.boxes_set; return session.planned ? gpuhist_trident_3d_set_window(&session, boxes, count) : -ESTALE; }
int trident_3d_fullscreen(void) { if (session.planned) gpuhist_trident_3d_set_fullscreen(&session); return 0; }
int trident_3d_binding(unsigned owner, struct gpuhist_trident_binding *out)
{ return session.planned ? gpuhist_trident_3d_binding(&session, owner, 7, false, out) : -ESTALE; }
int trident_3d_bus_master(void) { return 0; }
int trident_3d_attempt_begin(void)
{
    assert(!m.in_section);                     /* file I/O never under the presenter */
    if (m.mark_error) return m.mark_error;
    ++m.marks;
    return 0;
}
int trident_3d_attempt_end(void) { assert(!m.in_section); if (m.marks > m.unmarks) ++m.unmarks; return 0; }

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
int dri1_server_context_create(struct dri1_server *s, uint32_t owner, uint32_t *context)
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
int gpuhist_trident_dma_submit(drm_device_t *d, unsigned owner, const struct gpuhist_trident_binding *b,
                               const struct gpuhist_trident_submission *client)
{
    struct gpuhist_trident_submission r;
    (void)d;
    assert(m.scopes && owner == 5 && gpuhist_trident_blade_engine(m.chip) && b->owner == 5 && b->generation == 7);
    int e = m.user.read(m.user.ctx, &r, (uint32_t)(uintptr_t)client, sizeof r);
    if (e) return e;
    assert(r.context == 1 && (r.index == m.indices[0] || r.index == m.indices[1]));
    e = step();
    if (e) return e;
    ++m.blade_submits;
    m.last_count = r.pairs;
    m.last_binding = *b;
    return 0;
}
int gpuhist_trident_xp_dma_submit(drm_device_t *d, unsigned owner, const struct gpuhist_trident_binding *b,
                                  const struct gpuhist_trident_xp_submission *client, unsigned shift, unsigned agp)
{
    struct gpuhist_trident_xp_submission r;
    (void)d;
    assert(m.scopes && owner == 5 && gpuhist_trident_xp_engine(m.chip) && b->owner == 5 && !agp);
    int e = m.user.read(m.user.ctx, &r, (uint32_t)(uintptr_t)client, sizeof r);
    if (e) return e;
    assert(r.context == 1 && (r.index == m.indices[0] || r.index == m.indices[1]));
    e = step();
    if (e) return e;
    ++m.xp_submits;
    m.last_count = r.words;
    m.last_shift = shift;
    m.last_binding = *b;
    return 0;
}

/* ---- the harness --------------------------------------------------------------------------------------------- */
static struct render3d_service svc;
static struct fb_device fb;
/* round 9: the display's mode (the lease swap's conversion reads it, as drm.c's presents get it from the display) */
const struct fb_device *fbdev_get(void) { return &fb; }
static void *host_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void host_free(void *c, void *p) { (void)c; free(p); }
static uint64_t host_now(void *c) { (void)c; return 1; }
static const struct render3d_host host = {.alloc = host_alloc, .free = host_free, .now_us = host_now};
static struct ciuki_w32_render3d_args args(unsigned kind, uint32_t token, uint32_t context, uint32_t bytes)
{
    return (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = kind, .token = token, .generation = 7,
        .context = context, .width = W, .height = H, .bytes = bytes};
}
static int window_client;
static int call(struct ciuki_w32_render3d_args *a, void *data)
{
    if (window_client && a->kind == CIUKI_DRM_OPEN) return drm_dispatch(&svc, 50, a, data, a->bytes, &fb, true);
    return drm_model_dispatch(&svc, 50, a, data, &fb, true);
}
static void balanced(void)
{ assert(!m.in_section && !m.scopes && m.enters == m.leaves && !m.pinned && m.prepares == m.prepareds); }
static void up(unsigned chip, int window)
{
    const struct render3d_backend *b = trident_3d_backend();
    memset(&m, 0, sizeof m);
    memset(&session, 0, sizeof session);
    rec = (struct tri_client){0};
    memset(&plat, 0, sizeof plat);
    memset(&svc, 0, sizeof svc);
    memset(&drm_model, 0, sizeof drm_model);
    m.available = 1;
    m.chip = chip;
    m.green = 6;
    fb = (struct fb_device){.generation = 7, .width = W, .height = H, .bpp = 16, .green_size = 6, .pitch = W * 2,
                            .size = W * H * 2, .mapped = m.vram};
    assert(b->drm == &trident_drm_driver && !b->attach(&svc, &host, 7) && svc.backend == b);
    window_client = window != 0;
    assert(b->qualified(svc.device, 7) && !b->qualified(svc.device, 8));
}
static void down(void)
{
    int stopped = trident_3d_drm_stop();
    if (stopped) fprintf(stderr, "stop %d open=%d users=%d\n", stopped, rec.open, (int)svc.drm_users);
    assert(!stopped);
    balanced();
}

static void lease_flow(unsigned chip)
{
    struct ciuki_drm_info info = {0}, plan;
    struct ciuki_w32_render3d_args q, a, c, u, rd, f;
    unsigned char words[240], back[64], row[64];
    struct trident_drm_submit sub;
    const int xp = gpuhist_trident_xp_engine(chip);
    up(chip, 0);
    q = args(CIUKI_DRM_QUERY, 0, 0, sizeof info);
    assert(!call(&q, &info));
    assert(info.driver == TRIDENT_DRM_DRIVER_ID && info.driver == 21 && info.chipset == chip && info.width == W &&
           info.height == H && info.color_bits == 16 && info.depth_bits == 16 && info.front == 0 &&
           info.color_pitch == W * 2 && info.back > 0 && info.depth > info.back && info.generation == 7 &&
           info.aperture_pitch == 0 && info.texture_bytes > 0 /* round 5: both engines */ &&
           info.heap_first + info.heap_bytes == info.depth + W * 2 * H);
    assert(!m.sessions && !rec.open && !m.marks);                         /* QUERY opens and marks nothing */
    plan = info;
    a = args(CIUKI_DRM_OPEN, CIUKI_DRM_DESKTOP_TOKEN, 0, sizeof info);
    assert(call(&a, &info) == -EOPNOTSUPP);
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info); a.width = 320; a.height = 240;
    assert(call(&a, &info) == -EOPNOTSUPP);                              /* a lease is the whole screen */
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    m.mark_error = -EIO; assert(call(&a, &info) == -EIO && !m.sessions); m.mark_error = 0;   /* a previous attempt */
    assert(!call(&a, &info));
    assert(rec.open && !rec.windowed && rec.xp == xp && m.sessions == 1 && m.views == 1 && m.files == 1 &&
           m.grants == 2 && m.marks == 1 && !m.unmarks && info.aperture_pitch == (3u | (5u << 8)) &&
           info.back == plan.back && a.context != 0);
    balanced();
    assert(call(&a, &info) == -EBUSY);
    uint32_t handle = a.context;
    for (unsigned i = 0; i < sizeof words; ++i) words[i] = (unsigned char)(i * 3u + 1u);
    u = args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof words);
    u.format = TRIDENT_DRM_REGION_STAGING; u.resource = 0;
    assert(!call(&u, words) && m.staging_uploads == 1 && !memcmp(m.staging[0], words, sizeof words));
    u.format = TRIDENT_DRM_REGION_STAGING + 1; assert(!call(&u, words) && !memcmp(m.staging[1], words, sizeof words));
    u.format = TRIDENT_DRM_REGION_STAGING + 2; assert(call(&u, words) == -EINVAL);
    u.format = TRIDENT_DRM_REGION_STAGING; u.resource = 65536u - 16u; assert(call(&u, words) == -EINVAL);
    rd = args(CIUKI_DRM_READ, 0x77, handle, sizeof words);
    rd.format = TRIDENT_DRM_REGION_STAGING; assert(call(&rd, words) == -EINVAL);
    balanced();
    /* SUBMIT: the engine of the chip, the kernel binding of the file, whole records only */
    c = args(CIUKI_DRM_CONTROL, 0x77, handle, sizeof sub); c.resource = TRIDENT_DRM_CMD_SUBMIT;
    sub = (struct trident_drm_submit){.index = 3, .bytes = sizeof words};
    assert(!call(&c, &sub));
    assert(xp ? m.xp_submits == 1 && m.last_count == sizeof words / 4 && m.last_shift == 13
              : m.blade_submits == 1 && m.last_count == sizeof words / 12);
    assert(m.last_binding.colour.offset == 0 && m.last_binding.back.offset == plan.back &&
           m.last_binding.depth.offset == plan.depth && m.last_binding.device == chip);
    balanced();
    sub.index = 5; assert(!call(&c, &sub));
    sub.index = 4; assert(call(&c, &sub) == -EINVAL);                     /* a buffer this file was not granted */
    sub.index = 3; sub.bytes = xp ? 6 : 16; assert(call(&c, &sub) == -EINVAL);   /* not whole words / pairs */
    sub.bytes = 0; assert(call(&c, &sub) == -EINVAL);
    sub.bytes = 65540; assert(call(&c, &sub) == -EINVAL);
    sub.bytes = sizeof words;
    f = c; f.bytes = sizeof sub - 4; assert(call(&f, &sub) == -EINVAL);
    f = c; f.token = 0x99; assert(call(&f, &sub) == -EACCES);
    f = c; f.generation = 9; assert(call(&f, &sub) == -EACCES);
    f = c; f.resource = 99; assert(call(&f, &sub) == -ENOTTY);
    balanced();
    m.fail_at = m.steps + 2; assert(call(&c, &sub) == INJECT && !m.faults);   /* a refused stream leaves it usable */
    m.fail_at = 0; assert(!call(&c, &sub));
    /* IDLE and SWAP */
    f = args(CIUKI_DRM_CONTROL, 0x77, handle, 0); f.resource = TRIDENT_DRM_CMD_IDLE;
    unsigned idles = m.idles; assert(!call(&f, NULL) && m.idles == idles + 1);
    f.resource = TRIDENT_DRM_CMD_SWAP;
    idles = m.idles;
    assert(!call(&f, NULL) && m.swaps == 1 && !m.swap_boxes && m.idles == idles + 1);   /* drained, whole plane */
    f.bytes = 4; uint32_t junk = 0; assert(call(&f, &junk) == -EINVAL);
    balanced();
    /* bounded transfers through the kernel's own view (the planes only with the engine drained) */
    for (unsigned i = 0; i < sizeof row; ++i) row[i] = (unsigned char)(0xa0 + i);
    u = args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof row);
    u.format = CIUKI_DRM_BACK; u.resource = W * 2 * (H - 1);
    idles = m.idles;
    assert(!call(&u, row) && m.idles == idles + 1 && !memcmp(m.vram + plan.back + W * 2 * (H - 1), row, sizeof row));
    rd = u; rd.kind = CIUKI_DRM_READ; assert(!call(&rd, back) && !memcmp(back, row, sizeof row));
    u.format = CIUKI_DRM_DEPTH; u.resource = 0; assert(!call(&u, row));
    u.format = CIUKI_DRM_FRONT; assert(!call(&u, row));
    u.format = CIUKI_DRM_BACK; u.resource = W * 2 * H - 32; assert(call(&u, row) == -EINVAL);
    u.format = CIUKI_DRM_TEXTURE; u.resource = 0;
    assert(!call(&u, row));                                               /* round 5: both engines have the heap */
    u.format = CIUKI_DRM_BACK; u.bytes = TRIDENT_DRM_MAX_TRANSFER + 4; assert(call(&u, row) == -EINVAL);
    balanced();
    struct ciuki_w32_render3d_args pr = args(CIUKI_DRM_PRESENT, 0x77, handle, 0);
    assert(call(&pr, NULL) == -EOPNOTSUPP);
    m.owner_live = 0;                                                      /* a 2D operation ended the session */
    assert(call(&c, &sub) == -ESTALE);
    balanced();
    m.owner_live = 1;
    struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, handle, 0);
    assert(!call(&cl, NULL) && !rec.open && m.file_closes == 1 && m.session_closes == 1 && m.unmarks == 1);
    balanced();
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info) && rec.open && m.sessions == 2 && m.marks == 2);
    down();
    assert(!rec.open && m.session_closes == 2 && m.file_closes == 2);
    printf("trident adapter: %04x lease session: QUERY/OPEN/marker/UPLOAD/SUBMIT (%s)/IDLE/SWAP/transfers/CLOSE/stop PASS\n",
           chip, xp ? "XP words" : "Blade pairs");
}

static void open_failures(void)
{
    struct ciuki_drm_info info;
    unsigned clean = 0;
    for (unsigned at = 1; at < 40; ++at) {
        struct ciuki_w32_render3d_args a;
        int e;
        up(0x8500, 0);
        m.fail_at = at;
        a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
        e = call(&a, &info);
        if (!e) { assert(m.steps < at); ++clean; m.fail_at = 0; down(); break; }
        assert(e == INJECT && !rec.open && !m.windowed_on);
        balanced();
        assert(m.files == m.file_closes && m.sessions == m.session_closes && m.marks == m.unmarks);
        assert(!session.planned && !m.owner_live);
        m.fail_at = 0;
        a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
        assert(!call(&a, &info) && rec.open);
        down();
    }
    assert(clean == 1);
    puts("trident adapter: OPEN fails at each of its steps in turn: scope balanced, file, session and marker undone, reopen works PASS");
}

static void window_flow(void)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a, c;
    struct render3d_window w;
    struct trident_drm_submit sub = {.index = 3, .bytes = 240};
    unsigned char row[64] = {1};
    const struct render3d_backend *b;
    up(0x8500, 1);
    b = trident_3d_backend();
    a = args(CIUKI_DRM_OPEN, 0x21, 0, sizeof info); a.width = 200; a.height = 150;
    assert(call(&a, &info) == -EOPNOTSUPP && !m.sessions);
    a.resource = TRIDENT_DRM_OPEN_WINDOWED;
    assert(!call(&a, &info) && rec.open && rec.windowed && m.windowed_on && session.clip.active && !session.clip.count);
    balanced();
    uint32_t handle = a.context;
    memset(&w, 0, sizeof w);
    w.x = 100; w.y = 60; w.count = 2;
    w.box[0].x1 = 100; w.box[0].y1 = 60; w.box[0].x2 = 300; w.box[0].y2 = 100;
    w.box[1].x1 = 100; w.box[1].y1 = 100; w.box[1].x2 = 250; w.box[1].y2 = 210;
    assert(!b->drm_window_clip(svc.device, &w) && session.clip.count == 2 && session.clip.box[1].x2 == 250);
    c = args(CIUKI_DRM_CONTROL, 0x21, handle, sizeof sub); c.resource = TRIDENT_DRM_CMD_SUBMIT;
    unsigned handbacks = m.handbacks;
    assert(!call(&c, &sub) && m.handbacks == handbacks + 1 && m.last_binding.clip.active &&
           m.last_binding.clip.count == 2);
    c.resource = TRIDENT_DRM_CMD_SWAP; c.bytes = 0; assert(call(&c, NULL) == -EOPNOTSUPP);
    struct ciuki_w32_render3d_args u = args(CIUKI_DRM_UPLOAD, 0x21, handle, sizeof row);
    u.format = CIUKI_DRM_FRONT; assert(call(&u, row) == -EPERM);
    u.format = CIUKI_DRM_BACK; assert(!call(&u, row));
    handbacks = m.handbacks;
    assert(!tri_present_window(&rec, &fb, CIUKI_DRM_BACK, &w) && m.swaps == 1 && m.swap_boxes == 2 &&
           m.swap_ox == 100 && m.swap_oy == 60 && m.handbacks == handbacks + 1);
    assert(!tri_present_window(&rec, &fb, CIUKI_DRM_FRONT, &w) && m.swaps == 2);
    assert(tri_present_window(&rec, &fb, 9, &w) == -EINVAL);
    w.count = 0;
    assert(!tri_present_window(&rec, &fb, CIUKI_DRM_BACK, &w) && m.swaps == 2);   /* nothing visible: nothing copied */
    memset(&w, 0, sizeof w);
    for (unsigned i = 0; i < R3D_WINDOW_BOXES; ++i) { w.box[i].x1 = (int32_t)i * 10; w.box[i].x2 = w.box[i].x1 + 10; w.box[i].y2 = 10; }
    w.count = 1000;
    assert(!b->drm_window_clip(svc.device, &w) && session.clip.count == R3D_WINDOW_BOXES);
    balanced();
    down();
    up(0x8500, 0);
    memset(&w, 0, sizeof w);
    assert(b->drm_window_clip(svc.device, &w) == -EACCES);
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info) && !rec.windowed);
    assert(b->drm_window_clip(svc.device, &w) == -EACCES);
    assert(tri_present_window(&rec, &fb, CIUKI_DRM_BACK, &w) == -EOPNOTSUPP);
    down();
    puts("trident adapter: window session: boxes in the binding, swap per box with the origin, hand-back, no screen plane PASS");
}

/* fx-tridentxp round 9 (lead decision 1, replacing round 8's refusal): a 5:5:5 desktop (green 5, 15 bpp). QUERY and
 * OPEN succeed for the lease and the window and the reply says the screen plane is X1R5G5B5; the planes stay R5G6B5.
 * The lease's CONTROL SWAP converts every screen pixel with pixman's rule (drm.c, the shared function); a window's
 * PRESENT_WINDOW through drm.c converts exactly the visible boxes; the 5:6:5 desktop converts nothing; a desktop that
 * changed layout under an open lease is refused at the swap. fx-gpumerge round 2 (fx-gpuhist round 26, lead decision
 * 2): the conversion is the copy itself (trident_3d_drm.c swap_converted: one CPU read of each back-plane row through
 * trident_3d_transfer, drm_convert_copy to the screen); the plain copy (trident_3d_swap) never runs, so no
 * unconverted pixel reaches the screen. */
static uint16_t pixman_0565_to_1555(uint16_t p)   /* pixman 0.42.2 convert_pixel: unorm_to_unorm per channel */
{
    unsigned r = p >> 11, g = p >> 5 & 63, b = p & 31;
    return (uint16_t)(r << 10 | (g >> 1) << 5 | b);
}
static uint16_t px(unsigned x, unsigned y) { uint16_t v; memcpy(&v, m.vram + (y * W + x) * 2, 2); return v; }
static void fill_back(void)
{
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x) {
            uint16_t v = (uint16_t)(x * 97u + y * 31u + (x ^ y) * 1021u);
            memcpy(m.vram + session.layout.back + (y * W + x) * 2, &v, 2);
        }
}
static uint16_t back_px(unsigned x, unsigned y)
{ uint16_t v; memcpy(&v, m.vram + session.layout.back + (y * W + x) * 2, 2); return v; }
static void desktop_555(void)
{
    static const unsigned chips[] = {0x8500, 0x9910};
    for (unsigned i = 0; i < 2; ++i) {
        struct ciuki_drm_info info;
        struct ciuki_w32_render3d_args a, c;
        /* the lease */
        up(chips[i], 0);
        m.green = 5; fb.green_size = 5; fb.red_pos = 10;
        a = args(CIUKI_DRM_QUERY, 0x77, 0, sizeof info);
        assert(!call(&a, &info) && info.aperture_pitch == TRIDENT_DRM_INFO_FRONT_X1R5G5B5 && info.color_bits == 16 &&
               !m.marks && !m.sessions);
        a.kind = CIUKI_DRM_OPEN;
        assert(!call(&a, &info) && rec.open && !rec.windowed && rec.x1r5g5b5 && m.sessions == 1 &&
               info.aperture_pitch == (TRIDENT_DRM_INFO_FRONT_X1R5G5B5 | m.indices[0] | m.indices[1] << 8));
        fill_back();
        memset(m.vram, 0xee, W * H * 2);
        c = args(CIUKI_DRM_CONTROL, 0x77, a.context, 0); c.resource = TRIDENT_DRM_CMD_SWAP;
        unsigned transfers = m.transfers;
        assert(!call(&c, NULL) && m.swaps == 0 && m.transfers == transfers + H);   /* one read per row */
        for (unsigned y = 0; y < H; ++y)
            for (unsigned x = 0; x < W; ++x) assert(px(x, y) == pixman_0565_to_1555(back_px(x, y)));
        /* the mode changed under the lease (a 5:6:5 desktop): the swap refuses rather than converting the wrong way */
        fb.green_size = 6; fb.red_pos = 11;
        assert(call(&c, NULL) == -EOPNOTSUPP && m.swaps == 0);
        fb.green_size = 5; fb.red_pos = 10;
        balanced();
        down();
        /* the same lease on the 5:6:5 desktop: the copy only, no flag */
        up(chips[i], 0);
        a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
        assert(!call(&a, &info) && !rec.x1r5g5b5 && !(info.aperture_pitch & TRIDENT_DRM_INFO_FRONT_X1R5G5B5));
        fill_back();
        c = args(CIUKI_DRM_CONTROL, 0x77, a.context, 0); c.resource = TRIDENT_DRM_CMD_SWAP;
        assert(!call(&c, NULL) && m.swaps == 1);
        for (unsigned y = 0; y < H; y += 7)
            for (unsigned x = 0; x < W; x += 3) assert(px(x, y) == back_px(x, y));
        down();
        /* the window: drm.c's PRESENT_WINDOW converts the visible boxes and nothing else */
        up(chips[i], 1);
        m.green = 5; fb.green_size = 5; fb.red_pos = 10;
        a = args(CIUKI_DRM_QUERY, 0x21, 0, sizeof info); a.width = 200; a.height = 150;
        a.resource = TRIDENT_DRM_OPEN_WINDOWED;
        assert(!call(&a, &info) && info.aperture_pitch == TRIDENT_DRM_INFO_FRONT_X1R5G5B5);
        a.kind = CIUKI_DRM_OPEN;
        assert(!call(&a, &info) && rec.open && rec.windowed && (info.aperture_pitch & TRIDENT_DRM_INFO_FRONT_X1R5G5B5));
        struct render3d_window w;
        memset(&w, 0, sizeof w);
        w.x = 101; w.y = 60; w.count = 2;
        w.box[0].x1 = 101; w.box[0].y1 = 60; w.box[0].x2 = 300; w.box[0].y2 = 100;   /* odd x and width */
        w.box[1].x1 = 102; w.box[1].y1 = 100; w.box[1].x2 = 251; w.box[1].y2 = 210;
        fill_back();
        memset(m.vram, 0xee, W * H * 2);
        struct ciuki_w32_render3d_args pw = args(CIUKI_DRM_PRESENT_WINDOW, 0x21, a.context, 0);
        pw.resource = CIUKI_DRM_BACK;
        unsigned window_transfers = m.transfers;
        assert(!drm_present_window(&svc, 50, &pw, &fb, &w) && m.swaps == 0 && m.transfers == window_transfers + 40 + 110);
        for (unsigned y = 0; y < H; ++y)
            for (unsigned x = 0; x < W; ++x) {
                int in = (x >= 101 && x < 300 && y >= 60 && y < 100) || (x >= 102 && x < 251 && y >= 100 && y < 210);
                assert(px(x, y) == (in ? pixman_0565_to_1555(back_px(x - 101, y - 60)) : 0xeeee));
            }
        balanced();
        down();
    }
    puts("trident adapter: round 9: a 5:5:5 desktop opens the lease and the window with the X1R5G5B5 flag; the lease swap "
         "and the window present convert every copied pixel as pixman does, nothing else; 5:6:5 copies only PASS");
}

static void stop_and_refusals(void)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a, c;
    struct trident_drm_submit sub = {.index = 3, .bytes = 120};
    up(0x8500, 0);
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info));
    c = args(CIUKI_DRM_CONTROL, 0x77, a.context, sizeof sub); c.resource = TRIDENT_DRM_CMD_SUBMIT;
    assert(!trident_3d_drm_stop() && !rec.open && m.session_closes == 1 && m.file_closes == 1);
    assert(m.unmarks == 0);                    /* no file I/O under the presenter: the marker is owed to retire */
    balanced();
    assert(call(&c, &sub) < 0);
    up(0x8500, 0);
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info));
    m.enter_error = -EBUSY;
    c.context = a.context;
    assert(call(&c, &sub) < 0 && rec.open);
    m.enter_error = 0;
    down();
    /* XP4/XP5 and other chips: no 3D engine, the backend does not attach and nothing is marked */
    memset(&m, 0, sizeof m);
    memset(&svc, 0, sizeof svc);
    memset(&plat, 0, sizeof plat);
    m.available = 1;
    m.chip = 0x2100;
    assert(trident_3d_backend()->attach(&svc, &host, 7) == -ENODEV && !plat.consumer && !m.marks);
    puts("trident adapter: stop closes the client like CLOSE (marker owed), busy presenter leaves it, XP4 refused PASS");
}

/* fx-gpuedges E1: the OPEN section that claims the view runs inside the presenter's prepare step (the resident 2D
 * rows retired first), the CLOSE section is followed by one more pin (the rows re-planned without the claim), a refused
 * pin refuses the OPEN with nothing done (marker undone) and never fails a CLOSE, and a stop's close takes no pin. */
static void vram_bracket(void)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a, cl;
    up(0x8500, 0);
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(!call(&a, &info) && rec.open && m.views == 1 && m.pinned_views == 1 && m.prepares == 1);
    balanced();
    cl = args(CIUKI_DRM_CLOSE, 0x77, a.context, 0);
    assert(!call(&cl, NULL) && !rec.open && m.session_closes == 1 && m.prepares == 2 && m.close_pin_after == 1);
    balanced();
    m.prepare_error = -EBUSY;
    unsigned enters = m.enters, marks = m.marks;
    a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof info);
    assert(call(&a, &info) == -EBUSY && !rec.open && m.enters == enters && m.marks == marks + 1 &&
           m.marks == m.unmarks && m.sessions == 1 && m.views == 1);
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
    assert(!trident_3d_drm_stop() && !rec.open && m.session_closes == 3 && m.prepares == 4);   /* presenter held */
    balanced();
    puts("fx-gpuedges E1 trident: OPEN claims the view under the presenter's prepare pin, CLOSE re-plans the 2D rows "
         "after the claim went, a refused pin refuses OPEN (marker undone) and never CLOSE, a stop takes no pin PASS");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    vram_bracket();
    lease_flow(0x8500);
    lease_flow(0x9880);
    lease_flow(0x9910);
    lease_flow(0x8820);
    open_failures();
    window_flow();
    desktop_555();
    stop_and_refusals();
    puts("trident adapter: PASS");
    return 0;
}
