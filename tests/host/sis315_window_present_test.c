/* SPDX-License-Identifier: GPL-2.0-only
 * fx-sis315win: the SiS 315/330 window present, on the contract every family follows (docs/design/
 * gpu-historical-ports.md "Round 24", decision 4, and "fx-sis315win"). The production session unit
 * (src/kernel/drivers/video/sis/sis315_3d_gl.c), owner, verifier and executor, and the shared transport
 * (drm/drm.c: drm_dispatch for the window drawable's OPEN with render3d_service window_open, drm_present_window,
 * drm_window_boxes_check, drm_window_rects, drm_convert_copy), over the fake kernel of
 * tests/host/sis315_session_fixture.h: the chip model executes the 3D words, the DDX's plane copy
 * (sis_engine.ddx_copy3d, whose real queue words tests/host/sis_ddx_test.c checks on the release DDX)
 * executes on the simulated video memory. Covered, both chip classes:
 *  - the windowed session: QUERY and OPEN of a window's size, one private picture (front == back) away from the
 *    scanout, the first-use test on it, the lease's PRESENT refused, the lease still whole-screen;
 *  - the verifier bounds of a window's requests: the scanout is no surface of the binding (colour address,
 *    2D fill, a screen-sized clip refused), the binding check itself, and a bounded single-word mutation sweep
 *    whose accepted mutants write only the session's planes (the chip model's containment oracle);
 *  - the copy: two boxes of a window at 100,50 partly covered by another window (overlap), FRONT and BACK
 *    naming the one picture, windows clipped at every screen edge (clipping), every screen pixel compared;
 *  - damage: the desktop's exposure repaint of the last frame, skipped (-EAGAIN) while the client has begun its
 *    next one (a stream or a CPU write since its present), shown again after the client's own present;
 *  - refusals before any access (boxes past the window or screen, empty, too many, a depth plane, another process,
 *    generation, depth or scanout); count 0, the idle proof alone; the screen never transferable;
 *  - fault containment: a copy refused before the queue fails that request alone; an engine fault or a hang after
 *    the queue quarantines the provider and the device is lost; a source/destination overlap is refused;
 *  - 16 bpp R5G6B5 desktops, and the 5:5:5 conversion path (the converted CPU copy, never the blit).
 * One line per phase. */
#include "sis315_session_fixture.h"

#define WW 200u
#define WH 120u
#define WPITCH 832u   /* 200 * 4 rounded up to 64 */

/* A pixel of the window's plane (its own pitch; the fixture's px() is the screen's). */
static uint32_t wpx(const struct ciuki_drm_info *info, unsigned x, unsigned y)
{ uint32_t v; memcpy(&v, vram + info->back + y * info->color_pitch + x * 4u, 4); return v; }
static uint32_t bg(unsigned x, unsigned y) { return 0x55000000u | (x * 3u + y * 1031u); }
static uint32_t pattern(unsigned x, unsigned y, unsigned k) { return (x * 7u + y * 13u + 1u) ^ (k << 24); }
static void screen_fill(void)
{
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x) memcpy(vram + y * PITCH + x * 4u, &(uint32_t){bg(x, y)}, 4);
}
static void plane_fill(const struct ciuki_drm_info *info, unsigned k)
{
    for (unsigned y = 0; y < info->height; ++y)
        for (unsigned x = 0; x < info->width; ++x)
            memcpy(vram + info->back + y * info->color_pitch + x * 4u, &(uint32_t){pattern(x, y, k)}, 4);
}
static int inside(const struct render3d_window *w, unsigned x, unsigned y)
{
    for (unsigned i = 0; i < w->count; ++i)
        if ((int32_t)x >= w->box[i].x1 && (int32_t)x < w->box[i].x2 && (int32_t)y >= w->box[i].y1 && (int32_t)y < w->box[i].y2)
            return 1;
    return 0;
}
/* Every screen pixel: the plane's pixel (x - w.x, y - w.y) inside a box, the untouched background elsewhere. */
static void screen_is(const struct render3d_window *w, unsigned k)
{
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x)
            CHECK(px(0, x, y) == (inside(w, x, y) ? pattern((unsigned)((int32_t)x - w->x), (unsigned)((int32_t)y - w->y), k) :
                                                    bg(x, y)));
}
static int screen_untouched(void)
{
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x) if (px(0, x, y) != bg(x, y)) return 0;
    return 1;
}
/* A window drawable's OPEN: core/display_drawable.c calls drm_dispatch (not the present lease's
 * drm_dispatch_lease), so the transport marks the OPEN render3d_service window_open. */
static int window_open(unsigned ww, unsigned wh, unsigned format, unsigned levels, struct ciuki_drm_info *info, uint32_t *handle)
{
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof(*info));
    a.width = ww; a.height = wh; a.format = format; a.levels = levels;
    int e = drm_dispatch(&svc, 50, &a, info, sizeof(*info), &fb, true);
    *handle = a.context;
    return e;
}
static int present(uint32_t handle, unsigned plane, const struct render3d_window *w, const struct fb_device *f, uint32_t pid)
{
    struct ciuki_w32_render3d_args p = args(CIUKI_DRM_PRESENT_WINDOW, 0x77, handle, 0);
    p.resource = plane;
    return drm_present_window(&svc, pid, &p, f, w);
}
static int submit(uint32_t handle, const uint32_t *words, unsigned n)
{
    struct ciuki_w32_render3d_args c = args(CIUKI_DRM_CONTROL, 0x77, handle, n * 4u);
    c.resource = SIS315_DRM_CMD_SUBMIT;
    return call(&c, (void *)words, 50);
}
static int window_close(uint32_t handle)
{
    struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, handle, 0);
    return call(&cl, 0, 50);
}

/* ---- the windowed session and the verifier bounds of its requests -------------------------- */

static uint32_t mutant[SIS315_3D_MAX_WORDS];
static uint32_t containment_first, containment_end;
static int contained(void *ctx, unsigned long offset, unsigned bytes)
{ (void)ctx; return offset >= containment_first && offset + bytes <= containment_end; }

static void window_session(uint16_t device)
{
    struct ciuki_drm_info info = {0}, plan = {0}, lease = {0};
    uint32_t handle;
    boot(device);
    screen_fill();
    CHECK(!drm_window_open_refused(&svc));
    /* QUERY of the window's size: the windowed layout, no session, no marker. */
    struct ciuki_w32_render3d_args q = args(CIUKI_DRM_QUERY, 0, 0, sizeof(plan));
    q.width = WW; q.height = WH;
    CHECK(!call(&q, &plan, 50));
    CHECK(plan.driver == SIS315_DRM_DRIVER_ID && plan.width == WW && plan.height == WH && plan.color_bits == 32 &&
          plan.front == plan.back && plan.back >= PITCH * H && plan.color_pitch == WPITCH && plan.depth > plan.back &&
          plan.texture > plan.depth && plan.aperture_pitch == WW * 4u);
    CHECK(!marker_exists && !rec && claim_handle < 0 && !view_maps);
    /* QUERY of the screen's size keeps the lease's layout (front is the scanout). */
    q.width = W; q.height = H;
    CHECK(!call(&q, &lease, 50) && lease.front == 0 && lease.back != lease.front && lease.color_pitch == PITCH);
    /* Window OPENs the session cannot take: larger than the screen (the transport), smaller than the engine's
     * 64x64 minimum, another depth than the desktop's: refused, nothing on the chip. */
    CHECK(window_open(W + 1u, WH, 32, 24, &info, &handle) == -EINVAL);
    CHECK(window_open(63, WH, 32, 24, &info, &handle) == -EOPNOTSUPP);
    CHECK(window_open(WW, WH, 16, 16, &info, &handle) == -EOPNOTSUPP);
    CHECK(!queue_writes && !copies && !rec && !marker_exists);
    /* The window drawable's OPEN: the planned layout, the session, its first-use test (3D and 2D copy) on the
     * window's own plane. */
    CHECK(!window_open(WW, WH, 32, 24, &info, &handle) && !memcmp(&info, &plan, sizeof(info)) && handle);
    CHECK(client.windowed && rec->layout.windowed && rec->binding.windowed && rec->layout.front == rec->layout.back &&
          rec->layout.screen == 0 && rec->layout.screen_bytes == PITCH * H && rec->binding.screen_bytes == PITCH * H);
    CHECK(resources[claim_handle].start == FRAME + info.back && marker_retained() && model_runs == 1 && copies == 1 &&
          last_copy.src == info.back && last_copy.dst == info.back + 8u * WPITCH && last_copy.src_pitch == WPITCH);
    CHECK(screen_untouched() && !sis315_fx_quarantines && !lost3d);
    /* The lease's PRESENT is not a window's swap. */
    struct ciuki_w32_render3d_args pr = args(CIUKI_DRM_PRESENT, 0x77, handle, 0);
    CHECK(drm_dispatch(&svc, 50, &pr, 0, 0, &fb, true) == -EOPNOTSUPP && copies == 1);
    /* A frame in the window's plane. */
    unsigned n = client_stream(&info, device, 0xff102030u, 0xff00ff00u);
    CHECK(!submit(handle, stream, n) && model_runs == 2 && screen_untouched());
    CHECK(wpx(&info, 10, WH - 10) == 0xff00ff00u && wpx(&info, WW - 10, 10) == 0xff102030u);
    /* The verifier bounds: the scanout is none of the binding's surfaces. */
    {
        unsigned runs = model_runs, writes = queue_writes, refused = 0;
        memcpy(mutant, stream, n * 4u);
        for (unsigned i = 0; i + 1 < n; ++i)
            if (mutant[i] == (SIS315_W3D | 0x8b28u)) { mutant[i + 1] = 0; refused++; }      /* colour address: the scanout */
        CHECK(refused && submit(handle, mutant, n) == -EINVAL);
        memcpy(mutant, stream, n * 4u); refused = 0;
        for (unsigned i = 0; i + 2 < n; ++i)
            if (mutant[i] == 0x968A0005u) { mutant[i + 3] = 0; refused++; }                 /* the 2D fill onto the scanout */
        CHECK(refused && submit(handle, mutant, n) == -EINVAL);
        /* The screen's clip in the window's plane (a client that took the screen's size for its window's). */
        for (unsigned reg = 0x8b64; reg <= 0x8b68; reg += 4u) {
            memcpy(mutant, stream, n * 4u); refused = 0;
            for (unsigned i = 0; i + 1 < n; ++i)
                if (mutant[i] == (SIS315_W3D | reg) && mutant[i + 1] != 0x60000000u) {
                    mutant[i + 1] = reg == 0x8b64 ? H - 1u : W - 1u; refused++;
                }
            CHECK(refused && submit(handle, mutant, n) == -EINVAL);
        }
        CHECK(model_runs == runs && queue_writes == writes && screen_untouched());
        n = client_stream(&info, device, 0xff102030u, 0xff00ff00u);
    }
    /* The window planner alone: the free region must leave the scanout alone, the engine's 64x64 minimum, room
     * for the 256 KiB texture heap. */
    {
        struct sis315_3d_layout l;
        const unsigned cls = sis315_3d_class(device);
        CHECK(!sis315_3d_plan_window(cls, WW, WH, 32, 32, 0, PITCH * H, rec->layout.free_first, rec->layout.free_end, VRAM, &l) &&
              l.windowed && l.front == l.back && l.pitch == WPITCH && l.back == info.back && l.screen_bytes == PITCH * H);
        CHECK(sis315_3d_plan_window(cls, WW, WH, 32, 32, 0, PITCH * H, PITCH * H - 4096u, 4u << 20, VRAM, &l) == -EINVAL);
        CHECK(sis315_3d_plan_window(cls, WW, WH, 32, 32, 2u << 20, 4096u, 1u << 20, 4u << 20, VRAM, &l) == -EINVAL);
        CHECK(sis315_3d_plan_window(cls, 63, WH, 32, 32, 0, PITCH * H, 1u << 20, 4u << 20, VRAM, &l) == -EOPNOTSUPP);
        CHECK(sis315_3d_plan_window(cls, WW, WH, 24, 32, 0, PITCH * H, 1u << 20, 4u << 20, VRAM, &l) == -EOPNOTSUPP);
        CHECK(sis315_3d_plan_window(cls, WW, WH, 32, 32, 0, PITCH * H, 1u << 20, (1u << 20) + 64u * 1024u, VRAM, &l) == -ENOSPC);
        CHECK(sis315_3d_plan_window(cls, WW, WH, 32, 32, 0, 0, 1u << 20, 4u << 20, VRAM, &l) == -EINVAL);
    }
    /* The binding check itself: a windowed binding whose plane, depth tail or heap meets the scanout, or with two
     * colour surfaces, is refused; the lease's binding (colour[0] the scanout) is unchanged. */
    {
        struct sis315_3d_binding b = rec->binding;
        CHECK(sis315_3d_binding_valid(&b));
        b.screen_offset = info.back; CHECK(!sis315_3d_binding_valid(&b));
        b = rec->binding; b.screen_offset = info.texture + 4096u; b.screen_bytes = 4096u; CHECK(!sis315_3d_binding_valid(&b));
        b = rec->binding; b.screen_offset = info.depth + info.depth_pitch * WH; b.screen_bytes = 64u;
        CHECK(!sis315_3d_binding_valid(&b));                                     /* the one-past depth tail */
        b = rec->binding; b.colour[0].offset = 0; CHECK(!sis315_3d_binding_valid(&b));
        b = rec->binding; b.screen_bytes = 0; CHECK(!sis315_3d_binding_valid(&b));
        b = rec->binding; b.windowed = 0; b.colour[0].offset = 0; CHECK(sis315_3d_binding_valid(&b));   /* a lease's */
    }
    /* A bounded single-word mutation sweep of the window's stream: every accepted mutant, executed by the chip
     * model, writes only the session's planes (never the scanout). */
    {
        static const uint32_t flips[4] = {0x1u, 0x00100000u, 0x80000000u, 0x0000ffffu};
        unsigned accepted = 0, refused = 0, total = 0;
        unsigned long violations = 0;
        containment_first = rec->layout.back; containment_end = rec->layout.free_end;
        for (unsigned i = 0; i < n && total < 4000u; ++i)
            for (unsigned f = 0; f < 5u; ++f, ++total) {
                memcpy(mutant, stream, n * 4u);
                mutant[i] = f < 4u ? mutant[i] ^ flips[f] : 0u;
                if (sis315_3d_verify(&rec->binding, mutant, n)) { refused++; continue; }
                accepted++;
                struct sis315_model check;
                sis315_model_init(&check, vram, VRAM, 0, sis315_3d_class(device));
                check.allowed = contained;
                (void)sis315_model_run(&check, mutant, n);
                violations += check.violations;
            }
        CHECK(!violations && accepted && refused && screen_untouched());
        printf("sis315 window class 0x%x: %u single-word mutants of a window's stream, %u refused, %u accepted, "
               "0 writes outside the window's planes PASS\n", sis315_3d_class(device), total, refused, accepted);
    }
    CHECK(!submit(handle, stream, n));
    /* PRESENT_WINDOW: a window at 100,50 whose lower right part another window covers: two boxes. */
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 180, 170}, {180, 50, 300, 110}}};
    unsigned before = copies;
    CHECK(!present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) && copies == before + 1 && last_copy.count == 2);
    CHECK(last_copy.src == info.back && last_copy.src_pitch == WPITCH && last_copy.dst == 0 && last_copy.dst_pitch == PITCH &&
          last_copy.bpp == 32);
    CHECK(last_copy.rect[0][0] == 0 && last_copy.rect[0][1] == 0 && last_copy.rect[0][2] == 100 && last_copy.rect[0][3] == 50 &&
          last_copy.rect[0][4] == 80 && last_copy.rect[0][5] == 120 && last_copy.rect[1][0] == 80 && last_copy.rect[1][1] == 0 &&
          last_copy.rect[1][2] == 180 && last_copy.rect[1][3] == 50 && last_copy.rect[1][4] == 120 && last_copy.rect[1][5] == 60);
    CHECK(px(0, 110, 50 + WH - 10) == 0xff00ff00u && px(0, 100 + WW - 10, 60) == 0xff102030u);
    CHECK(px(0, 100 + WW - 10, 50 + WH - 10) == bg(100 + WW - 10, 50 + WH - 10));     /* the covered corner */
    /* Every screen pixel against a known picture, FRONT and BACK both naming it. */
    plane_fill(&info, 1);
    screen_fill();
    CHECK(!present(handle, CIUKI_DRM_FRONT, &w, &fb, 50));
    screen_is(&w, 1);
    plane_fill(&info, 2);
    CHECK(!present(handle, CIUKI_DRM_BACK, &w, &fb, 50));
    screen_is(&w, 2);
    /* An L-shaped visible region (three boxes around a window above it). */
    screen_fill();
    struct render3d_window l3 = {.x = 100, .y = 50, .count = 3, .flags = R3D_WINDOW_RELEASE,
                                 .box = {{100, 50, 300, 70}, {100, 70, 140, 170}, {260, 70, 300, 170}}};
    CHECK(!present(handle, CIUKI_DRM_FRONT, &l3, &fb, 50) && last_copy.count == 3);
    screen_is(&l3, 2);
    printf("sis315 window class 0x%x: windowed session (one private picture, the scanout excluded), the verifier's "
           "window bounds, two- and three-box presents of a partly covered window from FRONT and BACK, every screen "
           "pixel PASS\n", sis315_3d_class(device));

    /* Clipping: a window across each screen edge, only the visible part boxed, its source inside the plane. */
    {
        const struct render3d_window edges[4] = {
            {.x = -30, .y = -20, .count = 1, .box = {{0, 0, 170, 100}}},
            {.x = (int32_t)W - 50, .y = 100, .count = 1, .box = {{(int32_t)W - 50, 100, (int32_t)W, 220}}},
            {.x = 300, .y = (int32_t)H - 40, .count = 1, .box = {{300, (int32_t)H - 40, 500, (int32_t)H}}},
            {.x = -150, .y = (int32_t)H - 20, .count = 1, .box = {{0, (int32_t)H - 20, 50, (int32_t)H}}}};
        for (unsigned i = 0; i < 4; ++i) {
            screen_fill();
            plane_fill(&info, 3 + i);
            CHECK(!present(handle, CIUKI_DRM_FRONT, &edges[i], &fb, 50));
            screen_is(&edges[i], 3 + i);
        }
    }
    /* Damage: the desktop's exposure repaint shows the last frame again; while the client has begun its next
     * frame (a stream, a CPU write of the picture) the repaint copies nothing; the client's present shows it. */
    {
        struct render3d_window rep = w;
        rep.flags = R3D_WINDOW_RELEASE | R3D_WINDOW_REPAINT;
        plane_fill(&info, 7);
        CHECK(!present(handle, CIUKI_DRM_FRONT, &w, &fb, 50));
        screen_fill();
        before = copies;
        CHECK(!present(handle, CIUKI_DRM_FRONT, &rep, &fb, 50) && copies == before + 1);
        screen_is(&w, 7);
        CHECK(!submit(handle, stream, n));                                   /* the next frame begins */
        screen_fill();
        before = copies;
        CHECK(present(handle, CIUKI_DRM_FRONT, &rep, &fb, 50) == -EAGAIN && copies == before && screen_untouched());
        CHECK(!present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) && copies == before + 1);   /* the client's own present */
        CHECK(px(0, 110, 50 + WH - 10) == 0xff00ff00u);
        screen_fill();
        CHECK(!present(handle, CIUKI_DRM_FRONT, &rep, &fb, 50) && copies == before + 2 && px(0, 110, 50 + WH - 10) == 0xff00ff00u);
        /* A CPU write of the picture is a begun frame too; a depth write is not. */
        static uint8_t row[WW * 4u];
        memset(row, 0x3c, sizeof row);
        struct ciuki_w32_render3d_args up = args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof row);
        up.format = CIUKI_DRM_DEPTH;
        CHECK(!call(&up, row, 50) && !present(handle, CIUKI_DRM_FRONT, &rep, &fb, 50));
        up.format = CIUKI_DRM_FRONT;
        CHECK(!call(&up, row, 50) && present(handle, CIUKI_DRM_FRONT, &rep, &fb, 50) == -EAGAIN);
        /* FRONT is the window's picture, never the screen: the upload landed in the plane, the screen untouched. */
        CHECK(!memcmp(vram + info.back, row, sizeof row));
        CHECK(!present(handle, CIUKI_DRM_FRONT, &w, &fb, 50));
        CHECK(px(0, 100, 50) == 0x3c3c3c3cu && px(0, 199, 50) == 0x3c3c3c3cu);
    }
    /* Refusals before any access: nothing copied, nothing queued, no fault. */
    {
        unsigned c0 = copies, q0 = queue_writes, s0 = sis315_fx_syncs;
        struct render3d_window bad = w;
        screen_fill();
        bad.box[1].x2 = 301; CHECK(present(handle, CIUKI_DRM_FRONT, &bad, &fb, 50) == -EINVAL);      /* past the window */
        bad = w; bad.box[0].x1 = 99; CHECK(present(handle, CIUKI_DRM_FRONT, &bad, &fb, 50) == -EINVAL);  /* left of it */
        bad = w; bad.box[0].y2 = 50; CHECK(present(handle, CIUKI_DRM_FRONT, &bad, &fb, 50) == -EINVAL);  /* empty */
        bad = w; bad.x = 500; bad.count = 1; bad.box[0].x1 = 500; bad.box[0].y1 = 50; bad.box[0].x2 = 601; bad.box[0].y2 = 90;
        CHECK(present(handle, CIUKI_DRM_FRONT, &bad, &fb, 50) == -EINVAL);                             /* past the screen */
        bad = w; bad.count = R3D_WINDOW_BOXES + 1; CHECK(present(handle, CIUKI_DRM_FRONT, &bad, &fb, 50) == -EINVAL);
        CHECK(present(handle, CIUKI_DRM_DEPTH, &w, &fb, 50) == -EINVAL);
        CHECK(present(handle, CIUKI_DRM_FRONT, &w, &fb, 51) == -EACCES);                               /* another process */
        struct fb_device other = fb; other.generation = GEN + 1;
        CHECK(present(handle, CIUKI_DRM_FRONT, &w, &other, 50) == -EACCES);
        other = fb; other.bpp = 16; other.pitch = 1216u;
        CHECK(present(handle, CIUKI_DRM_FRONT, &w, &other, 50) == -EACCES);                            /* another depth */
        other = fb; other.phys = FRAME + 0x100000u;
        CHECK(present(handle, CIUKI_DRM_FRONT, &w, &other, 50) == -EACCES);                            /* another scanout */
        CHECK(copies == c0 && queue_writes == q0 && sis315_fx_syncs == s0 && screen_untouched() && !sis315_fx_quarantines);
        /* No box: the idle proof alone. */
        bad = w; bad.count = 0;
        CHECK(!present(handle, CIUKI_DRM_FRONT, &bad, &fb, 50) && copies == c0 && sis315_fx_syncs == s0 + 1 && screen_untouched());
        /* The owner's own admission: a destination overlapping the picture, a rectangle outside it, too many. */
        const uint32_t one[1][6] = {{0, 0, 0, 0, 10, 10}}, outside[1][6] = {{WW - 5u, 0, 0, 0, 10, 10}};
        const struct sis315_3d_surface2d self = {info.back + 64u * WPITCH, WPITCH, WW, WH}, screen = {0, PITCH, W, H};
        CHECK(sis315_3d_owner_present(rec, rec->client, rec->generation, &self, one, 1) == -EINVAL);
        CHECK(sis315_3d_owner_present(rec, rec->client, rec->generation, &screen, outside, 1) == -EINVAL);
        CHECK(sis315_3d_owner_present(rec, rec->client, rec->generation, &screen, one, SIS315_3D_PRESENT_RECTS + 1u) == -EINVAL);
        CHECK(sis315_3d_owner_present(rec, rec->client + 1u, rec->generation, &screen, one, 1) == -EPERM);
        CHECK(copies == c0 && screen_untouched());
    }
    /* A copy refused before the queue (a busy DDX) fails that request alone; the next present works. */
    copy_mode = 1;
    CHECK(present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) == -EINVAL && !sis315_fx_quarantines && !plat.lost && screen_untouched());
    copy_mode = 0;
    CHECK(!present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) && px(0, 100, 50) == 0x3c3c3c3cu);
    printf("sis315 window class 0x%x: windows clipped at every screen edge, the exposure repaint (skipped while a frame "
           "is begun, by stream or CPU write), FRONT never the screen, refusals before any access, count 0 the idle "
           "proof, a refused copy failing that request alone PASS\n", sis315_3d_class(device));
    /* CLOSE, and the lease afterwards is the whole-screen session again. */
    CHECK(!window_close(handle) && STATE() == SIS315_3D_CLOSED && !view && resources_released() && !marker_size && !client.open);
    struct ciuki_drm_info whole = {0};
    CHECK(!open_client(&whole, &handle) && !rec->layout.windowed && whole.front == 0 && whole.back == lease.back);
    CHECK(present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) == -EOPNOTSUPP);              /* a lease has no window present */
    CHECK(!window_close(handle));
}

/* ---- fault containment -------------------------------------------------------------------- */

static void window_faults(uint16_t device)
{
    struct ciuki_drm_info info = {0};
    uint32_t handle;
    struct render3d_window w = {.x = 100, .y = 50, .count = 1, .flags = R3D_WINDOW_RELEASE, .box = {{100, 50, 300, 170}}};
    /* An engine fault after the copy's first queue write: the provider is quarantined, the device lost. */
    boot(device);
    screen_fill();
    CHECK(!window_open(WW, WH, 32, 24, &info, &handle));
    copy_mode = 2;
    CHECK(present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) == -EIO && sis315_fx_quarantines == 1 &&
          !strcmp(sis315_fx_reason, "sis315_3d_present_failed") && sis315_fx_engine.quarantined && plat.lost);
    copy_mode = 0;
    CHECK(present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) != 0 && submit(handle, stream, 4) != 0);
    in_section = true; CHECK(!sis315_3d_stop()); in_section = false;
    CHECK(STATE() == SIS315_3D_CLOSED && resources_released() && marker_retained());
    /* The copy was queued but the engine never reports idle: the same. */
    boot(device);
    screen_fill();
    CHECK(!window_open(WW, WH, 32, 24, &info, &handle));
    copy_mode = 3;
    CHECK(present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) == -EIO && sis315_fx_quarantines == 1 && plat.lost);
    copy_mode = 0; copy_hang_pending = false;
    in_section = true; CHECK(!sis315_3d_stop()); in_section = false;
    /* The presenter section is busy (a mode change, DOS full screen): refused, nothing touched, no fault. */
    boot(device);
    screen_fill();
    CHECK(!window_open(WW, WH, 32, 24, &info, &handle));
    section_busy = true;
    unsigned c0 = copies;
    CHECK(present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) == -EBUSY && copies == c0 && !sis315_fx_quarantines && screen_untouched());
    section_busy = false;
    CHECK(!window_close(handle));
    printf("sis315 window class 0x%x: a copy fault or a copy that never completes quarantines the provider and loses "
           "the device; a busy presenter refuses without a fault PASS\n", sis315_3d_class(device));
}

/* ---- 16-bit desktops ---------------------------------------------------------------------- */

#define PITCH16 1216u   /* 600 * 2 rounded up to 64 */
static uint16_t px16(unsigned offset, unsigned pitch, unsigned x, unsigned y)
{ uint16_t v; memcpy(&v, vram + offset + y * pitch + x * 2u, 2); return v; }
static uint16_t bg16(unsigned x, unsigned y) { return (uint16_t)(0x5500u ^ (x * 3u + y * 1031u)); }
static uint16_t pattern16(unsigned x, unsigned y, unsigned k) { return (uint16_t)((x * 7u + y * 13u + 1u) ^ (k << 13)); }
static void boot16(uint16_t device, unsigned green)
{
    boot(device);
    fb.bpp = 16; fb.pitch = PITCH16; fb.size = PITCH16 * H; fb.mapped = vram;
    fb.red_size = 5; fb.red_pos = green == 6 ? 11 : 10; fb.green_size = (uint8_t)green; fb.green_pos = 5; fb.blue_size = 5;
    fb.blue_pos = 0;
    sis315_fx_engine.fb = fb;
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x) memcpy(vram + y * PITCH16 + x * 2u, &(uint16_t){bg16(x, y)}, 2);
}
static void plane16(const struct ciuki_drm_info *info, unsigned k)
{
    for (unsigned y = 0; y < info->height; ++y)
        for (unsigned x = 0; x < info->width; ++x)
            memcpy(vram + info->back + y * info->color_pitch + x * 2u, &(uint16_t){pattern16(x, y, k)}, 2);
}
static void desktop16(uint16_t device)
{
    struct ciuki_drm_info info = {0};
    uint32_t handle;
    const unsigned ww = 147u, wh = 90u;   /* an odd width: plane pitch 294 rounded up to 320 */
    struct render3d_window w = {.x = 101, .y = 51, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{101, 51, 200, 141}, {200, 51, 248, 100}}};
    /* R5G6B5 (the SiS provider's only 16 bpp mode): the 2D engine's BLIT at depth 16. */
    boot16(device, 6);
    CHECK(!window_open(ww, wh, 16, 16, &info, &handle));
    CHECK(info.color_bits == 16 && info.depth_bits == 16 && info.color_pitch == 320u && info.front == info.back && copies == 1 &&
          last_copy.bpp == 16);
    plane16(&info, 1);
    CHECK(!present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) && copies == 2 && last_copy.bpp == 16 && last_copy.dst_pitch == PITCH16 &&
          last_copy.src_pitch == 320u && last_copy.count == 2);
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x)
            CHECK(px16(0, PITCH16, x, y) == (inside(&w, x, y) ? pattern16(x - 101u, y - 51u, 1) : bg16(x, y)));
    CHECK(!window_close(handle));
    /* X1R5G5B5 (never set by the SiS provider, engine.c sis_mode_supported; the class is closed for a caller
     * that presents on such a screen): the converted CPU copy of the idle plane, no blit, every other pixel kept. */
    boot16(device, 5);
    CHECK(!window_open(ww, wh, 16, 16, &info, &handle));
    plane16(&info, 2);
    unsigned c0 = copies, s0 = sis315_fx_syncs;
    CHECK(!present(handle, CIUKI_DRM_BACK, &w, &fb, 50) && copies == c0 && sis315_fx_syncs == s0 + 1);
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x)
            CHECK(px16(0, PITCH16, x, y) == (inside(&w, x, y) ? drm_pixel_0565_to_1555(pattern16(x - 101u, y - 51u, 2)) :
                                             bg16(x, y)));
    /* A hung engine before the conversion: nothing read or written, quarantined. */
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x) memcpy(vram + y * PITCH16 + x * 2u, &(uint16_t){bg16(x, y)}, 2);
    sis315_fx_sync_error = -ETIMEDOUT;
    CHECK(present(handle, CIUKI_DRM_FRONT, &w, &fb, 50) == -EIO && sis315_fx_quarantines == 1 &&
          !strcmp(sis315_fx_reason, "sis315_3d_present_idle"));
    sis315_fx_sync_error = 0;
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x) CHECK(px16(0, PITCH16, x, y) == bg16(x, y));
    in_section = true; CHECK(!sis315_3d_stop()); in_section = false;
    printf("sis315 window class 0x%x: an R5G6B5 desktop (odd window width, 16-bit 2D copy, every screen pixel), an "
           "X1R5G5B5 one (drm_convert_copy of the idle plane, no blit; a hung engine writes nothing) PASS\n",
           sis315_3d_class(device));
}

int main(void)
{
    static const uint16_t devices[2] = {0x0325, 0x0330};
    vram = aligned_alloc(4096, VRAM);
    CHECK(vram);
    for (unsigned i = 0; i < 2; ++i) {
        window_session(devices[i]);
        window_faults(devices[i]);
        desktop16(devices[i]);
    }
    if (rec) kpages_free(rec, sizeof(*rec));
    free(window_cookie);
    free(vram);
    printf("sis315 window present: all checks PASS\n");
    return 0;
}
