/* SPDX-License-Identifier: MIT
 * Production family registration (mesa_owner.c), shared dispatcher (drm.c)
 * and the real module port, over a RAM owner fixture and the register mock. */
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/mach64/mesa_drm.h"
#include "sdk/mesa/drivers/mach64/wire.h"
#include "mesa_mach64_mock.h"
static struct mock gpu;
static struct mach64_mesa_config active;
static unsigned initialized, guards_checked, presented, reserves, unreserves, idles, losses;
static int idle_error;
static void extents(const struct mach64_mesa_config *c, uint32_t at[4], uint32_t bytes[4])
{
    at[0] = c->front; at[1] = c->back; at[2] = c->depth; at[3] = c->texture;
    bytes[0] = bytes[1] = (c->pitch * (c->color_bits / 8) * c->height + 4095u) & ~4095u;
    bytes[2] = (c->pitch * 2 * c->height + 4095u) & ~4095u; bytes[3] = c->texture_bytes;
}
static int init(void *ctx, const struct mach64_mesa_config *c)
{
    struct mock *m = ctx; m->config = *c; active = *c; initialized++;
    memset(m->vram + c->heap_first, 0, c->heap_bytes);
    uint32_t at[4], bytes[4]; extents(c, at, bytes);
    for (unsigned i = 0; i < 4; i++) { memset(m->vram + at[i] - 4096, 0x5a, 4096); memset(m->vram + at[i] + bytes[i], 0x5a, 4096); }
    return 0;
}
static int guards(void *ctx, const struct mach64_mesa_config *c)
{
    struct mock *m = ctx; guards_checked++;
    uint32_t at[4], bytes[4]; extents(c, at, bytes);
    for (unsigned i = 0; i < 4; i++) for (unsigned j = 0; j < 4096; j++)
        if (m->vram[at[i] - 4096 + j] != 0x5a || m->vram[at[i] + bytes[i] + j] != 0x5a) return -5;
    return 0;
}
static int present(void *ctx, const struct mach64_mesa_config *c, const struct fb_device *fb)
{ (void)ctx; assert(c->width <= fb->width && c->height <= fb->height && fb->bpp == c->color_bits); presented++; return 0; }
static int owner_idle(void *ctx) { (void)ctx; idles++; return idle_error; }
static void lost(void *ctx, const char *why, int e) { (void)ctx; (void)why; (void)e; losses++; }
static bool qualified(void *device, uint32_t gen)
{ struct mach64_mesa_device *d = device; return d->owner->ready && d->owner->generation == gen; }
static int reserve(void *device) { (void)device; reserves++; return 0; }
static void unreserve(void *device) { (void)device; unreserves++; }
static bool gone(uint32_t p, uint32_t t, uint32_t g) { (void)p; (void)t; (void)g; return false; }
/* fx-legacydrm round 6 (L.12.4): the platform's bus-master ops, modelled:
 * the PCI bus-master bit, the retained run (released by drop and poll with
 * the real module's mach64_mesa_release). */
static int master_bit, master_calls;
static struct mach64_mesa *retained_run;
static unsigned retains, drops, released_runs;
static int bm_master(void *ctx, int on) { (void)ctx; master_bit = on; master_calls++; return 0; }
static void bm_retain(void *ctx, struct mach64_mesa *m) { (void)ctx; retained_run = m; if (m) retains++; }
static int bm_drop(void *ctx)
{
    (void)ctx; drops++;
    if (!retained_run) return 0;
    struct mach64_mesa *m = retained_run; retained_run = NULL;
    int e = mach64_mesa_release(m);
    if (!e) released_runs++;
    return e;
}
static int bm_poll(void *ctx) { return bm_drop(ctx); }   /* the hold expired */
static bool live_lease(uint32_t p, uint32_t t, uint32_t g) { (void)p; (void)t; (void)g; return true; }
static void bus_master_owner(void)
{
    struct mock *m = &gpu; memset(m, 0, sizeof(*m));
    m->vram = malloc(MOCK_VRAM); assert(m->vram); memset(m->vram, 0xdd, MOCK_VRAM);
    struct mach64_mesa_host bm = mock_bus_master(m, 2);
    struct mach64_mesa_owner o = {.ctx = m, .chipset = 0x4c4d, .generation = 7, .ready = 1, .read = mock_read,
        .write = mock_write, .delay = mock_delay, .memory = mock_memory, .restore = mock_restore, .log = mock_log,
        .idle = owner_idle, .initialize = init, .guards = guards, .present = present, .lost = lost,
        .dma_alloc = bm.dma_alloc, .dma_free = bm.dma_free, .master = bm_master, .retain = bm_retain,
        .drop = bm_drop, .poll = bm_poll};
    struct mach64_mesa_device d = {.owner = &o, .heap_first = 0x96000, .heap_bytes = 0x7fe000 - 0x96000};
    const struct render3d_backend backend = {.drm = &mach64_mesa_drm_driver, .qualified = qualified, .reserve = reserve, .unreserve = unreserve};
    struct render3d_service *s = calloc(1, sizeof(*s)); assert(s);
    s->backend = &backend; s->device = &d; s->generation = 7; s->admission = true; s->heap_first = 0x96000; s->heap_end = 0x7fe000;
    s->host = (struct render3d_host){.ctx = m, .alloc = mock_alloc, .free = mock_free};
    struct fb_device fb = {.width = 640, .height = 480, .bpp = 16, .generation = 7}; struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = 4, .generation = 7,
        .width = 640, .height = 480, .format = 16, .levels = 16, .bytes = sizeof(info)};
    unsigned presented_before = presented;
    /* OPEN: bus mastering on before the module's DMA test; the DDX's
     * asynchronous mode kept. */
    assert(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && master_bit == 1 && m->bm_kicks == 1);
    assert(mock_logged(m, "[3d] mach64-mesa dma mode=bus-master-async") || mock_logged(m, "DMA test succeeded"));
    /* CONTROL: the run continues after the request and is handed to the
     * platform (its claim would park). */
    struct cm_mach64_wire w = {.version = 1, .argument = {MACH64_BACK | MACH64_DEPTH, 0, 0, 640, 480, 0x1234, 0xffff},
        .state = {.boxes = {{0, 0, 640, 480}}, .nbox = 1, .context_state = {.dp_write_mask = 0xffffffffu,
            .sc_left_right = 639u << 16, .sc_top_bottom = 479u << 16}}};
    a.kind = CIUKI_DRM_CONTROL; a.resource = DRM_MACH64_CLEAR; a.format = 0; a.bytes = sizeof(w);
    unsigned restores = m->restores;
    assert(!drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) && retained_run && retains == 1 && m->restores == restores);
    /* The display worker's poll ends the run (the module's idle, the 2D
     * context restored). */
    drm_reap(s, live_lease);
    assert(s->drm && !retained_run && released_runs == 1 && !m->bm_running && m->restores == restores + 1);
    a.resource = DRM_MACH64_CLEAR;
    assert(!drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) && retained_run);
    /* PRESENT drops the run before the 2D blit to the scanout. */
    a.kind = CIUKI_DRM_PRESENT; a.bytes = 0;
    assert(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !retained_run && presented == presented_before + 1);
    assert(!m->bm_running && m->clears >= 4 && m->restores > restores);
    /* A transfer drops it too; then CLOSE: dropped, proven idle, the DMA
     * memory returned and bus mastering off. */
    a.kind = CIUKI_DRM_CONTROL; a.resource = DRM_MACH64_SWAP; a.bytes = sizeof(w);
    struct cm_mach64_wire swap = {.version = 1, .state = {.boxes = {{0, 0, 640, 480}}, .nbox = 1}};
    assert(!drm_dispatch(s, 10, &a, &swap, sizeof(swap), &fb, true) && retained_run);
    uint32_t pixel = 0; a.kind = CIUKI_DRM_READ; a.format = CIUKI_DRM_BACK; a.bytes = 4; a.resource = 0;
    assert(!drm_dispatch(s, 10, &a, &pixel, 4, &fb, true) && !retained_run && !m->bm_running);
    assert(!drm_dispatch(s, 10, &a, &pixel, 4, &fb, true));
    a.kind = CIUKI_DRM_CONTROL; a.resource = DRM_MACH64_SWAP; a.format = 0; a.bytes = sizeof(swap);
    assert(!drm_dispatch(s, 10, &a, &swap, sizeof(swap), &fb, true) && retained_run);
    assert(!drm_close_service(s) && !s->drm && !retained_run && master_bit == 0 && !m->allocations && !m->bm_running);
    assert(released_runs >= 3 && drops > released_runs && master_calls == 2 && !s->quarantined);
    free(s); free(m->vram);
    puts("mach64 owner bus master (fx-legacydrm round 6): PCI bus mastering on before the DMA test, the run handed to the platform after each request with no restore, PRESENT/transfer/close ending it first (idle, 2D restored), DMA memory returned and bus mastering off at close PASS");
}
/* fx-gpuhist round 24: the owner's windowed swap (mesa_platform.c present_window), recorded. */
static unsigned window_calls, window_boxes; static uint32_t window_offset; static int window_error;
static int owner_present_window(void *ctx, const struct mach64_mesa_config *c, const struct fb_device *fb, uint32_t offset,
                                const struct render3d_window *w)
{
    (void)ctx; assert(!drm_window_boxes_check(w, fb, c->width, c->height));
    window_calls++; window_boxes += w->count; window_offset = offset; return window_error;
}
int main(void)
{
    setbuf(stdout, NULL);
    struct mock *m = &gpu; m->vram = malloc(MOCK_VRAM); assert(m->vram); memset(m->vram, 0xdd, MOCK_VRAM);
    struct mach64_mesa_owner o = {.ctx = m, .chipset = 0x4c4d, .generation = 7, .ready = 1, .read = mock_read,
        .write = mock_write, .delay = mock_delay, .memory = mock_memory, .restore = mock_restore, .log = mock_log,
        .idle = owner_idle, .initialize = init, .guards = guards, .present = present, .lost = lost};
    struct mach64_mesa_device d = {.owner = &o, .heap_first = 0x96000, .heap_bytes = 0x7fe000 - 0x96000};
    const struct render3d_backend backend = {.drm = &mach64_mesa_drm_driver, .qualified = qualified, .reserve = reserve, .unreserve = unreserve};
    struct render3d_service *s = calloc(1, sizeof(*s)); assert(s);
    s->backend = &backend; s->device = &d; s->generation = 7; s->admission = true; s->heap_first = 0x96000; s->heap_end = 0x7fe000;
    s->host = (struct render3d_host){.ctx = m, .alloc = mock_alloc, .free = mock_free};
    struct fb_device fb = {.width = 640, .height = 480, .bpp = 16, .generation = 7}; struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = 4, .generation = 7,
        .width = 640, .height = 480, .format = 16, .levels = 16, .bytes = sizeof(info)};
    assert(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, false) == -13 && !m->allocations);
    o.ready = 0; assert(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -13); o.ready = 1;
    /* Mach64 has one 16-bit depth format: D24 queries are refused, so
     * ChoosePixelFormat's accelerated set holds D16 formats only. */
    a.kind = CIUKI_DRM_QUERY; a.levels = 24; assert(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -95); a.levels = 16;
    a.format = 24; assert(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -95); a.format = 16;
    assert(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && info.driver == 8 && info.depth_bits == 16 &&
           info.color_pitch == 1280 && info.depth_pitch == 1280 && !s->drm && !m->allocations && !initialized);
    a.kind = CIUKI_DRM_OPEN; assert(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && a.context == 1 && initialized == 1);
    assert(info.front == active.front && info.back == active.back && info.depth == active.depth && info.texture == active.texture);
    assert(!m->vram[active.front] && !m->vram[active.back] && !m->vram[active.depth] && !m->vram[active.texture]);
    assert(mock_logged(m, "Forcing pseudo-DMA mode"));
    assert(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -16);
    struct cm_mach64_wire w = {.version = 1, .argument = {MACH64_BACK | MACH64_DEPTH, 0, 0, 640, 480, 0x1234, 0xffff},
        .state = {.boxes = {{0, 0, 640, 480}}, .nbox = 1, .context_state = {.dp_write_mask = 0xffffffffu,
            .sc_left_right = 639u << 16, .sc_top_bottom = 479u << 16}}};
    a.kind = CIUKI_DRM_CONTROL; a.resource = DRM_MACH64_CLEAR; a.format = 0; a.bytes = sizeof(w);
    assert(drm_dispatch(s, 11, &a, &w, sizeof(w), &fb, true) == -13);
    a.token++; assert(drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) == -13); a.token--;
    a.context++; assert(drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) == -13); a.context--;
    a.generation++; assert(drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) == -13); a.generation--;
    assert(!drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) && m->clears == 2 && m->depth_clears == 1);
    assert(*(uint16_t *)(m->vram + active.depth) == 0xffff && *(uint16_t *)(m->vram + active.back) == 0x1234);
    a.format = 1; assert(drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) == -22); a.format = 0;
    /* A preflight refusal changes nothing and does not quarantine. */
    w.state.boxes[0].x2 = 641; assert(drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) == -22 && s->admission && !losses);
    w.state.boxes[0].x2 = 640;
    uint32_t pixel = 0xcafebabe; a.kind = CIUKI_DRM_UPLOAD; a.format = CIUKI_DRM_TEXTURE; a.bytes = 4; a.resource = 0;
    assert(!drm_dispatch(s, 10, &a, &pixel, 4, &fb, true)); pixel = 0; a.kind = CIUKI_DRM_READ;
    assert(!drm_dispatch(s, 10, &a, &pixel, 4, &fb, true) && pixel == 0xcafebabe);
    a.resource = info.texture_bytes - 3; assert(drm_dispatch(s, 10, &a, &pixel, 4, &fb, true) == -22); a.resource = 0;
    for (unsigned plane = CIUKI_DRM_FRONT; plane <= CIUKI_DRM_DEPTH; plane++) {
        a.format = plane; a.kind = CIUKI_DRM_UPLOAD; pixel = 0x98765432;
        assert(!drm_dispatch(s, 10, &a, &pixel, 4, &fb, true)); a.kind = CIUKI_DRM_READ; pixel = 0;
        assert(!drm_dispatch(s, 10, &a, &pixel, 4, &fb, true) && pixel == 0x98765432);
        a.resource = 640u * 480u * 2 - 3; assert(drm_dispatch(s, 10, &a, &pixel, 4, &fb, true) == -22); a.resource = 0;
    }
    a.format = 99; assert(drm_dispatch(s, 10, &a, &pixel, 4, &fb, true) == -22); a.format = 0;
    a.kind = CIUKI_DRM_PRESENT; a.bytes = 0; assert(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && presented == 1);
    {   /* fx-gpuhist round 24: PRESENT_WINDOW through the real mesa_owner.c (drm.c drm_present_window). */
        struct fb_device screen = {.width = 1024, .height = 768, .bpp = 16, .generation = 7};
        struct render3d_window win = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                      .box = {{100, 50, 420, 530}, {420, 50, 740, 290}}};
        a.kind = CIUKI_DRM_PRESENT_WINDOW; a.resource = CIUKI_DRM_FRONT; a.format = 0; a.bytes = 0;
        assert(drm_present_window(s, 10, &a, &screen, &win) == -95 && !window_calls);   /* owner without the hook */
        o.present_window = owner_present_window;
        assert(!drm_present_window(s, 10, &a, &screen, &win) && window_calls == 1 && window_boxes == 2 &&
               window_offset == active.front);
        a.resource = CIUKI_DRM_BACK;
        assert(!drm_present_window(s, 10, &a, &screen, &win) && window_calls == 2 && window_offset == active.back);
        a.resource = CIUKI_DRM_DEPTH; assert(drm_present_window(s, 10, &a, &screen, &win) == -22 && window_calls == 2);
        a.resource = CIUKI_DRM_FRONT;
        /* Boxes the glue itself refuses: the owner is never called, nothing quarantined. */
        win.box[1].x2 = 741; assert(drm_present_window(s, 10, &a, &screen, &win) == -22 && window_calls == 2);
        win.box[1].x2 = 740; win.box[0].y1 = 49; assert(drm_present_window(s, 10, &a, &screen, &win) == -22 && window_calls == 2);
        win.box[0].y1 = 50; win.count = R3D_WINDOW_BOXES + 1;
        assert(drm_present_window(s, 10, &a, &screen, &win) == -22 && window_calls == 2); win.count = 2;
        /* An owner refusal (screen format or generation) fails that request alone. */
        window_error = -13; assert(drm_present_window(s, 10, &a, &screen, &win) == -13 && window_calls == 3);
        window_error = 0;
        win.count = 0; assert(!drm_present_window(s, 10, &a, &screen, &win) && window_calls == 4);   /* the finish */
        assert(s->admission && !s->quarantined && !losses && o.ready);
        o.present_window = NULL; a.kind = CIUKI_DRM_PRESENT; a.resource = 0;
        puts("mach64 owner PRESENT_WINDOW (fx-gpuhist round 24): front/back plane offsets to the owner's per-box copy, "
             "boxes past the window or too many refused by the glue before the owner, owner refusals without quarantine, "
             "no box = the proof alone PASS");
    }
    unsigned held = m->allocations, unreserved = unreserves;
    m->vram[active.back - 1] ^= 1; a.kind = CIUKI_DRM_CLOSE;
    assert(drm_dispatch(s, 10, &a, NULL, 0, &fb, true) == -5 && s->drm && m->allocations == held && unreserves == unreserved);
    assert(s->quarantined && !s->admission && !o.ready && losses == 1);
    m->vram[active.back - 1] ^= 1; idle_error = -5; assert(drm_close_service(s) == -5 && s->drm && m->allocations == held); idle_error = 0;
    o.ready = 1; /* the instance's transport refuses a quarantined owner; requalified in the fixture */
    assert(!drm_close_service(s) && !s->drm && !m->allocations && unreserves == reserves);
    s->quarantined = false; s->admission = true;
    a.kind = CIUKI_DRM_OPEN; a.format = 16; a.bytes = sizeof(info);
    assert(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true));
    /* The module's own vertex verification refusal (a register outside the
     * setup engine) queues and writes nothing: an error, no quarantine. */
    unsigned lost_before = losses;
    struct { struct cm_mach64_wire w; uint32_t v[2]; } bad = {.w = w};
    bad.w.payload_bytes = 8; bad.w.argument[0] = MACH64_PRIM_TRIANGLES; bad.w.argument[1] = 8; bad.w.argument[2] = 1;
    bad.w.argument[3] = bad.w.argument[4] = bad.w.argument[5] = bad.w.argument[6] = 0;
    bad.w.state.context_state.dst_off_pitch = mock_offset_pitch(active.back, active.pitch);
    bad.w.state.context_state.z_off_pitch = mock_offset_pitch(active.depth, active.pitch);
    bad.w.state.context_state.dp_pix_width = 4; bad.w.state.context_state.scale_3d_cntl = 3u << 6;
    bad.v[0] = 0x01c1u; /* SETUP_CNTL */
    unsigned writes = m->writes;
    a.kind = CIUKI_DRM_CONTROL; a.resource = DRM_MACH64_VERTEX; a.format = 0; a.bytes = sizeof(bad);
    assert(drm_dispatch(s, 10, &a, &bad, sizeof(bad), &fb, true) == -13 && s->admission && losses == lost_before && m->writes == writes);
    /* The owner refusing a register write after the module queued work is a
     * fault: quarantine. */
    m->fail_write = 1; a.resource = DRM_MACH64_CLEAR; a.bytes = sizeof(w);
    assert(drm_dispatch(s, 10, &a, &w, sizeof(w), &fb, true) == -5 && !s->admission && s->quarantined && !o.ready);
    m->fail_write = 0;
    /* (Requalified in the fixture.) A hung engine is a fault, too. */
    o.ready = 1; s->quarantined = false; s->admission = true;
    struct cm_mach64_wire swap = {.version = 1, .state = {.boxes = {{0, 0, 640, 480}}, .nbox = 1}};
    m->busy = 1; a.resource = DRM_MACH64_SWAP; a.bytes = sizeof(swap);
    assert(drm_dispatch(s, 10, &a, &swap, sizeof(swap), &fb, true) < 0 && !s->admission && s->quarantined && !o.ready);
    m->busy = 0;
    o.ready = 1; idle_error = -5; drm_reap(s, gone); assert(s->drm && m->allocations && !o.ready); idle_error = 0;
    o.ready = 1; drm_reap(s, gone); /* requalified in the fixture */
    assert(!s->drm && !m->allocations && unreserves == reserves && guards_checked >= 4 && idles >= 4);
    free(s); free(m->vram);
    puts("mach64 owner/dispatcher: lease, pid, token, generation, handles, D16-only query, extents, guards, retention and quarantine PASS");
    bus_master_owner();
}
