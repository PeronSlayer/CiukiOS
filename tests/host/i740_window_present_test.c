/* SPDX-License-Identifier: MIT
 * fx-i740win: the Intel740 window present at register level, as the other
 * families' window present tests (tests/host/test_gpuhist_window_present.py).
 * The production owner (i740/owner.c) on the unified X server with the
 * XFree86 i740 DDX and the register model (tests/host/i740_ddx_model.h), the
 * real DRM frontend (i740_3d_drm.c) behind the real dispatcher (drm.c:
 * drm_dispatch for the window drawable's OPEN, drm_present_window with the
 * shared admission drm_window_boxes_check), the real verifier, owner and
 * executor: every request goes through the kernel's batch buffers, which the
 * register model's low-priority FIFO hands to the fixture's batch engine and
 * the 3D chip model (i740_3d_model.h, whose 2D packet takes BR00's two pitch
 * fields and may write the screen the fixture names). The fixture is
 * i740_platform_test.c's (fx-i740 round 3), included whole.
 *
 * A 320x240 window drawable at 100,50 on the 640x480 RGB565 desktop, its
 * lower right part covered (two boxes): the windowed OPEN plans private
 * planes; every screen pixel is compared after each present (the copy lands
 * in the boxes and nowhere else: clipping against the window, damage, boxes
 * that overlap); the client's stream renders into its back plane and its swap
 * into its private front, and cannot name the screen; the desktop's 2D and
 * CPU drawing keeps the session; refusals reach no hardware; a hung copy is
 * the owner's fault (quarantine, device lost); CLOSE and the owner's stop
 * end it. */
#define main i740_platform_main
#include "i740_platform_test.c"
#undef main
#include "src/kernel/drivers/video/i740/gl3d.h"

#define WIN_W 320u
#define WIN_H 240u
#define WIN_TOKEN 0x91u
static unsigned window_height = WIN_H;
static struct ciuki_drm_info winfo;
static uint32_t wcontext;
static uint16_t pattern(unsigned x, unsigned y, unsigned plane) { return (uint16_t)((x * 7u + y * 13u + 1u) ^ (plane << 14)); }
static uint16_t screen16(unsigned x, unsigned y) { return vram16(y * 1280u + x * 2u); }
static void store16(uint32_t at, uint16_t v) { memcpy(model.frame + at, &v, 2); }
/* the desktop all 0xaaaa, the client's front and back planes their patterns */
static void fill_window(void)
{
    for (unsigned y = 0; y < 480u; ++y) for (unsigned x = 0; x < 640u; ++x) store16(y * 1280u + x * 2u, 0xaaaau);
    for (unsigned y = 0; y < WIN_H; ++y)
        for (unsigned x = 0; x < WIN_W; ++x) {
            store16(winfo.front + y * winfo.color_pitch + x * 2u, pattern(x, y, 1));
            store16(winfo.back + y * winfo.color_pitch + x * 2u, pattern(x, y, 2));
        }
}
static int inside(const struct render3d_window *w, unsigned x, unsigned y)
{
    for (unsigned i = 0; i < w->count; ++i)
        if ((int32_t)x >= w->box[i].x1 && (int32_t)x < w->box[i].x2 && (int32_t)y >= w->box[i].y1 && (int32_t)y < w->box[i].y2)
            return 1;
    return 0;
}
/* Every screen pixel: the plane's pixel at (x - w->x, y - w->y) inside a box, the untouched desktop elsewhere. */
static void screen_is(const struct render3d_window *w, unsigned plane)
{
    for (unsigned y = 0; y < 480u; ++y)
        for (unsigned x = 0; x < 640u; ++x) {
            uint16_t want = inside(w, x, y) ? pattern(x - (unsigned)w->x, y - (unsigned)w->y, plane) : 0xaaaau;
            if (screen16(x, y) != want) {
                fprintf(stderr, "screen %u,%u = %04x, want %04x\n", x, y, screen16(x, y), want);
                CHECK(0);
            }
        }
}
static struct ciuki_w32_render3d_args wargs(unsigned kind, uint32_t bytes)
{
    return (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = kind, .token = WIN_TOKEN,
        .generation = live_frame.generation, .context = wcontext, .width = WIN_W, .height = window_height, .format = 16,
        .levels = 16, .bytes = bytes};
}
/* core/display_drawable.c: the drawable authorises its client (render3d_transport.c drm_worker_dispatch). */
static int wcall(struct ciuki_w32_render3d_args *a, void *data)
{
    if (a->kind == CIUKI_DRM_CONTROL && a->bytes && data) {   /* the transport's copy (drm_transport_model.h) */
        void *k = malloc(a->bytes); CHECK(k);
        memcpy(k, data, a->bytes);
        int e = drm_dispatch(&svc, 50, a, k, a->bytes, &live_frame, true);
        free(k);
        return e;
    }
    return drm_dispatch(&svc, 50, a, data, a->bytes, &live_frame, true);
}
static int wpresent(unsigned plane, struct render3d_window *w, const struct fb_device *fb, uint32_t pid)
{
    struct ciuki_w32_render3d_args p = wargs(CIUKI_DRM_PRESENT_WINDOW, 0);
    p.resource = plane;
    return drm_present_window(&svc, pid, &p, fb, w);
}
static void bind_window_chip(void)
{
    struct i740_3d_binding bind = {.owner = 1, .generation = 1, .width = winfo.width, .height = winfo.height, .pitch = winfo.color_pitch,
        .front = winfo.front, .back = winfo.back, .depth = winfo.depth, .local_bytes = I740_RAM,
        .texture_bus = winfo.agp_texture, .texture_bytes = winfo.agp_texture_bytes};
    i740_chip3d_bind(&bind, model.frame, agp_mem);
    i740_chip3d_screen(0, 1280u, 640u, 480u);
}

static int window_present(void)
{
    setup(); live_frame = frame(); live_gpu = gpu(); g_boot.display.vram_bytes = I740_RAM;
    model.width = 640; model.height = 480; model.pitch = 1280;
    model.cr[1] = 79; model.cr[0x12] = 0xdf; model.cr[0x31] = 1; model.cr[0x13] = 160; model.xr[0x81] = 5; model.xr[0x20] = 0x10;
    resources[0].end = I740_FB + live_frame.size;
    memset(&volume_vfs, 0, sizeof(volume_vfs)); memset(&volume, 0, sizeof(volume));
    volume.mounted = true; volume_vfs.volumes[2] = &volume;
    dma_mem = calloc(1, DMA_PAGES * 4096u); agp_mem = calloc(1, AGP_BYTES);
    g_current = &fixture_task;
    model.batch = batch_engine;
    const struct display_driver *d = display_driver_bind(&live_frame); CHECK(d == &i740_driver);
    CHECK(d->eligible(&live_frame) && !d->attempt_begin(&volume_vfs));
    owner_ops = d->start(&live_frame, &volume_vfs); CHECK(owner_ops && !d->attempt_end(&volume_vfs));
    const struct render3d_backend *b = d->render3d->backend();
    CHECK(b->drm && b->drm->id == 19 && b->drm->present_window && !b->drm_window_clip && !b->drm_window_x1r5g5b5);
    CHECK(!b->attach(&svc, &drm_host, live_frame.generation) && !drm_window_open_refused(&svc));

    /* QUERY of the window's size (opengl32's metadata request before the drawable's OPEN): the windowed plan, no session */
    struct ciuki_w32_render3d_args a = wargs(CIUKI_DRM_QUERY, sizeof(winfo)); a.context = 0; a.generation = 0;
    CHECK(!drm_dispatch(&svc, 50, &a, &winfo, sizeof(winfo), &live_frame, false));
    CHECK(winfo.driver == 19 && winfo.width == WIN_W && winfo.height == WIN_H && winfo.color_pitch == 640u &&
          winfo.front >= 640u * 480u * 2u && !(winfo.front & 4095u) && winfo.back > winfo.front && winfo.depth > winfo.back &&
          winfo.heap_first == winfo.front && winfo.depth + 640u * WIN_H <= I740_RAM && winfo.aperture_pitch == WIN_W * 4u);
    CHECK(!marker_present && !dma_live && !i740_3d_active());
    struct ciuki_drm_info lease_info = {0};
    a = drm_args(CIUKI_DRM_QUERY, 0, 0, sizeof(lease_info)); a.generation = 0;
    CHECK(!drm_call(&a, &lease_info, false) && lease_info.front == 0 && lease_info.width == 640u);   /* the screen's: the lease */
    a = wargs(CIUKI_DRM_QUERY, sizeof(winfo)); a.context = 0; a.generation = 0; a.format = 32;
    struct ciuki_drm_info refused = {0};
    CHECK(drm_dispatch(&svc, 50, &a, &refused, sizeof(refused), &live_frame, false) == -EOPNOTSUPP);   /* 16-bit planes only */

    /* the window drawable's OPEN (drm.c window_open): marker, batch pages, the windowed session */
    struct ciuki_drm_info planned = winfo;
    a = wargs(CIUKI_DRM_OPEN, sizeof(winfo)); a.context = 0;
    CHECK(!wcall(&a, &winfo) && a.context && i740_3d_active() && marker_present && dma_live);
    wcontext = a.context;
    CHECK(winfo.front == planned.front && winfo.back == planned.back && winfo.depth == planned.depth &&
          winfo.color_pitch == 640u && winfo.agp_texture_bytes == AGP_BYTES);
    printf("i740 windowed session: QUERY and OPEN of a 320x240 window drawable on 640x480: private front %#x back %#x depth "
           "%#x pitch %u (the screen ends at %#x) PASS\n", winfo.front, winfo.back, winfo.depth, winfo.color_pitch, 640u * 480u * 2u);
    bind_window_chip();

    /* PRESENT_WINDOW FRONT: two boxes of a window at 100,50, one xf86-video-i740 copy packet per box */
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 260, 290}, {260, 50, 420, 170}}};
    fill_window();
    unsigned runs = batch_runs, kicks = model.batches;
    CHECK(!wpresent(CIUKI_DRM_FRONT, &w, &live_frame, 50));
    CHECK(batch_runs == runs + 1 && model.batches == kicks + 1 && !batch_errors && !i740_chip3d_violations());
    CHECK(i740_chip3d_screen_writes() == 240u * 160u + 120u * 160u);
    /* the batch held the kernel's stream: flush, then i740_accel.c's twelve dwords per box, flush */
    CHECK(batch_words[0] == I740_3D_FLUSH && batch_words[1] == 0x6000000Au && batch_words[2] == ((1280u << 16) | 640u) &&
          batch_words[3] == 0 && batch_words[6] == 0x000000CCu && batch_words[8] == winfo.front &&
          batch_words[9] == 50u * 1280u + 100u * 2u && batch_words[12] == ((240u << 16) | 320u) &&
          batch_words[13] == 0x6000000Au && batch_words[20] == winfo.front + 160u * 2u &&
          batch_words[21] == 50u * 1280u + 260u * 2u && batch_words[24] == ((120u << 16) | 320u) &&
          batch_words[25] == I740_3D_FLUSH);
    uint32_t fence; memcpy(&fence, dma_mem + I740_3D_BATCH_BYTES, 4); CHECK(fence != 0);
    screen_is(&w, 1);
    /* BACK names the back plane */
    fill_window();
    CHECK(!wpresent(CIUKI_DRM_BACK, &w, &live_frame, 50) && batch_runs == runs + 2);
    screen_is(&w, 2);
    /* a window partly off the left edge: only its visible part is boxed, its source starts inside the plane */
    struct render3d_window left = {.x = -20, .y = 10, .count = 1, .flags = R3D_WINDOW_RELEASE, .box = {{0, 10, 200, 100}}};
    fill_window();
    CHECK(!wpresent(CIUKI_DRM_FRONT, &left, &live_frame, 50));
    screen_is(&left, 1);
    /* the desktop's exposure repaint names FRONT, which the synchronous copy left intact: the same frame again */
    fill_window(); left.flags = R3D_WINDOW_RELEASE | R3D_WINDOW_REPAINT;
    CHECK(!wpresent(CIUKI_DRM_FRONT, &left, &live_frame, 50));
    screen_is(&left, 1);
    /* boxes that overlap (a box list the desktop never sends, admitted by the shared check): the union, nothing else */
    struct render3d_window overlap = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                      .box = {{100, 50, 300, 200}, {200, 100, 420, 290}}};
    fill_window();
    CHECK(!wpresent(CIUKI_DRM_FRONT, &overlap, &live_frame, 50));
    screen_is(&overlap, 1);
    /* sixteen one-row strips at the window's right edge: the column past the last box keeps the desktop */
    struct render3d_window strips = {.x = 100, .y = 50, .count = 16, .flags = R3D_WINDOW_RELEASE};
    for (unsigned i = 0; i < 16; ++i) strips.box[i] = (typeof(strips.box[0])){100 + (int32_t)i, 60 + (int32_t)i * 3, 420, 61 + (int32_t)i * 3};
    fill_window();
    CHECK(!wpresent(CIUKI_DRM_BACK, &strips, &live_frame, 50));
    screen_is(&strips, 2);
    printf("i740 window present: two boxes of a window at 100,50 copied from the private front or back plane (one "
           "i740_accel.c screen-to-screen packet per box, BR00 = screen pitch << 16 | plane pitch, from the kernel's batch "
           "buffers up to the fence), a window off the left edge, the repaint of FRONT, overlapping boxes, 16 strips; every "
           "other screen pixel untouched PASS\n");

    /* the client's frame: its stream renders into the back plane, its swap copies into the private front, the present
     * shows it; a stream that names the screen is refused whole and reaches nothing */
    uint32_t words[1024];
    struct i740_emit e;
    i740_emit_init(&e, words, 1024);
    i740_emit_flush(&e);
    i740_emit_colour(&e, winfo.back, winfo.color_pitch, WIN_H);
    i740_emit_fill(&e, winfo.color_pitch, winfo.back, 0x0010, WIN_W, WIN_H);
    uint32_t *v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1);
    i740_vertex(v, 20, 20, 0.5f, 1, 0xffff0000u, 0xff000000u, 0, 0);
    i740_vertex(v + 8, 200, 20, 0.5f, 1, 0xffff0000u, 0xff000000u, 0, 0);
    i740_vertex(v + 16, 20, 200, 0.5f, 1, 0xffff0000u, 0xff000000u, 0, 0);
    i740_emit_flush(&e);
    i740_emit_copy(&e, winfo.color_pitch, winfo.back, winfo.front, WIN_W, WIN_H);
    CHECK(!e.overflow);
    fill_window();
    struct ciuki_w32_render3d_args c = wargs(CIUKI_DRM_CONTROL, e.n * 4u); c.resource = I740_DRM_CMD_SUBMIT;
    runs = batch_runs;
    CHECK(!wcall(&c, words) && batch_runs == runs + 2 && !batch_errors && !i740_chip3d_violations());   /* prologue, stream */
    for (unsigned y = 0; y < 480u; ++y) for (unsigned x = 0; x < 640u; ++x) CHECK(screen16(x, y) == 0xaaaau);   /* nothing yet */
    CHECK(vram16(winfo.front + 50u * winfo.color_pitch + 50u * 2u) == 0xf800 &&
          vram16(winfo.front + 230u * winfo.color_pitch + 300u * 2u) == 0x0010);
    CHECK(!wpresent(CIUKI_DRM_FRONT, &w, &live_frame, 50));
    CHECK(screen16(150, 100) == 0xf800 && screen16(400, 160) == 0x0010 && screen16(400, 200) == 0xaaaau &&
          screen16(99, 100) == 0xaaaau && screen16(150, 49) == 0xaaaau);
    unsigned screen_writes = i740_chip3d_screen_writes();
    static const uint32_t forged[][12] = {
        {I740_3D_BLT, 1280u << 16, 0x1234, 0, 0, I740_3D_BLT_FILL, 0, 0, 50u * 1280u + 200u, 0, 0, (16u << 16) | 32u},  /* fill the screen */
        {I740_3D_BLT, (640u << 16) | 640u, 0, 0, 0, I740_3D_BLT_COPY, 0, 0, 0, 0, 0, (240u << 16) | 640u},           /* copy onto it */
    };
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t f[12]; memcpy(f, forged[i], sizeof f);
        if (i == 1) f[7] = winfo.back;
        c = wargs(CIUKI_DRM_CONTROL, sizeof f); c.resource = I740_DRM_CMD_SUBMIT;
        runs = batch_runs;
        CHECK(wcall(&c, f) == -EINVAL && batch_runs == runs);
    }
    i740_emit_init(&e, words, 1024); i740_emit_colour(&e, 0, 1280u, 480u);   /* the screen as a colour buffer */
    c = wargs(CIUKI_DRM_CONTROL, e.n * 4u); c.resource = I740_DRM_CMD_SUBMIT; runs = batch_runs;
    CHECK(wcall(&c, words) == -EINVAL && batch_runs == runs && i740_chip3d_screen_writes() == screen_writes);
    CHECK(screen16(150, 100) == 0xf800 && screen16(500, 300) == 0xaaaau);
    /* the CPU view of the planes is the client's own: FRONT is the private front */
    uint8_t row[640];
    struct ciuki_w32_render3d_args t = wargs(CIUKI_DRM_READ, sizeof row); t.format = CIUKI_DRM_FRONT; t.resource = 50u * 640u;
    CHECK(!wcall(&t, row));
    uint16_t px; memcpy(&px, row + 50u * 2u, 2); CHECK(px == 0xf800);
    t = wargs(CIUKI_DRM_READ, 64); t.format = CIUKI_DRM_FRONT; t.resource = 640u * WIN_H - 32u;
    CHECK(wcall(&t, row) == -EINVAL);   /* past the window's plane */
    /* the lease's presents are not a window client's */
    struct ciuki_w32_render3d_args pr = wargs(CIUKI_DRM_PRESENT, 0);
    CHECK(wcall(&pr, NULL) == -EOPNOTSUPP);
    pr = wargs(CIUKI_DRM_PRESENT_PLANE, 0); pr.resource = CIUKI_DRM_BACK;
    CHECK(wcall(&pr, NULL) == -EOPNOTSUPP);
    printf("i740 windowed client: a stream into its back plane and its swap into the private front reach the screen only "
           "through PRESENT_WINDOW; a fill, a copy or a colour record naming the screen refused whole (no batch); READ of "
           "FRONT is the private plane; PRESENT and PRESENT_PLANE refused PASS\n");

    /* the desktop keeps drawing with the 2D engine and the CPU: the windowed session stays */
    CHECK(owner_ops->cpu_ready(owner_ops->ctx));
    CHECK(!owner_ops->fill_rect(owner_ops->ctx, &(struct fb_rect){500, 400, 8, 8}, 0x1234));
    CHECK(i740_3d_active() && model_pixel(&model, 503, 403) == 0x1234 && dma_live);
    CHECK(!owner_ops->copy_rect(owner_ops->ctx, &(struct fb_rect){500, 400, 8, 8}, 520, 420) && i740_3d_active());
    CHECK(model_pixel(&model, 523, 423) == 0x1234);
    CHECK(!owner_ops->sync(owner_ops->ctx) && i740_3d_active());
    fill_window();
    CHECK(!wpresent(CIUKI_DRM_FRONT, &w, &live_frame, 50));
    screen_is(&w, 1);
    printf("i740 windowed session and the desktop: CPU drawing ready, 2D fill, copy and sync keep the session, the next "
           "present is whole PASS\n");

    /* refusals before the chip */
    fill_window();
    runs = batch_runs; kicks = model.batches;
    unsigned enters_before = enters;
    struct render3d_window bad = w;
    bad.box[1].x2 = 421; CHECK(wpresent(CIUKI_DRM_FRONT, &bad, &live_frame, 50) == -EINVAL);   /* past the window */
    bad = w; bad.box[0].x1 = 99; CHECK(wpresent(CIUKI_DRM_FRONT, &bad, &live_frame, 50) == -EINVAL);   /* left of it */
    bad = w; bad.box[0].y2 = 50; CHECK(wpresent(CIUKI_DRM_FRONT, &bad, &live_frame, 50) == -EINVAL);   /* empty */
    bad = w; bad.x = 500; bad.count = 1; bad.box[0] = (typeof(bad.box[0])){500, 50, 641, 100};
    CHECK(wpresent(CIUKI_DRM_FRONT, &bad, &live_frame, 50) == -EINVAL);                             /* past the screen */
    bad = w; bad.count = R3D_WINDOW_BOXES + 1; CHECK(wpresent(CIUKI_DRM_FRONT, &bad, &live_frame, 50) == -EINVAL);
    CHECK(wpresent(CIUKI_DRM_DEPTH, &w, &live_frame, 50) == -EINVAL);                               /* a depth plane */
    struct fb_device other = live_frame; other.generation++;
    CHECK(wpresent(CIUKI_DRM_FRONT, &w, &other, 50) == -EOPNOTSUPP);                                 /* another screen */
    other = live_frame; other.green_size = 5; other.red_pos = 10;
    CHECK(wpresent(CIUKI_DRM_FRONT, &w, &other, 50) == -EOPNOTSUPP);                                 /* a 5:5:5 desktop */
    CHECK(wpresent(CIUKI_DRM_FRONT, &w, &live_frame, 51) == -EACCES);                                /* another process */
    CHECK(batch_runs == runs && model.batches == kicks && enters == enters_before);
    screen_is(&(struct render3d_window){.count = 0}, 1);
    /* another geometry inside the section: the owner refuses before the chip */
    other = live_frame; other.width = 800; other.height = 600; other.pitch = 1600;
    CHECK(wpresent(CIUKI_DRM_FRONT, &w, &other, 50) == -EINVAL && batch_runs == runs && model.batches == kicks);
    /* nothing visible: the idle proof alone */
    struct render3d_window none = w; none.count = 0;
    CHECK(!wpresent(CIUKI_DRM_FRONT, &none, &live_frame, 50) && batch_runs == runs && model.batches == kicks);
    screen_is(&none, 1);
    printf("i740 window present: boxes past the window or the screen, empty, too many, a depth plane, another generation, "
           "a 5:5:5 desktop or another process refused before the section; another geometry refused by the owner before "
           "the chip; no box is the idle proof alone PASS\n");

    /* CLOSE ends the session (idle proof, memory returned, the marker cleared); a second windowed session opens */
    struct ciuki_w32_render3d_args cl = wargs(CIUKI_DRM_CLOSE, 0);
    CHECK(!wcall(&cl, NULL) && !i740_3d_active() && !dma_live && !marker_present);
    a = wargs(CIUKI_DRM_OPEN, sizeof(winfo)); a.context = 0;
    CHECK(!wcall(&a, &winfo) && i740_3d_active() && marker_present);
    wcontext = a.context;
    /* the owner's stop (a mode change) ends a windowed session too; the marker is owed to attempt_retire */
    CHECK(!owner_ops->stop(owner_ops->ctx) && !i740_3d_active() && !dma_live);
    CHECK(d->attempt_retire && !d->attempt_retire(&volume_vfs) && !marker_present);

    /* a copy that never completes (the chip hangs inside the section): the owner's fault, the device lost for the boot */
    resources[0].generation++; live_frame.generation++;
    CHECK(d->eligible(&live_frame) && !d->attempt_begin(&volume_vfs));
    owner_ops = d->start(&live_frame, &volume_vfs); CHECK(owner_ops && !d->attempt_end(&volume_vfs));
    memset(&svc, 0, sizeof(svc));
    CHECK(!b->attach(&svc, &drm_host, live_frame.generation));
    wcontext = 0;
    a = wargs(CIUKI_DRM_OPEN, sizeof(winfo)); a.context = 0;
    CHECK(!wcall(&a, &winfo) && i740_3d_active());
    wcontext = a.context;
    bind_window_chip();
    fill_window();
    hang_in_section = true;
    int hung = wpresent(CIUKI_DRM_FRONT, &w, &live_frame, 50);
    hang_in_section = false;
    CHECK(hung == -EIO && svc.quarantined && marker_present);
    screen_is(&(struct render3d_window){.count = 0}, 1);   /* the hung copy wrote nothing */
    model.hang = false;
    CHECK(wpresent(CIUKI_DRM_FRONT, &w, &live_frame, 50) == -EACCES);   /* the service refuses everything now */
    cl = wargs(CIUKI_DRM_CLOSE, 0);
    (void)wcall(&cl, NULL);
    (void)owner_ops->stop(owner_ops->ctx);
    CHECK(marker_present);   /* the next boot does not retry */
    printf("i740 window present: CLOSE and the owner's stop end a windowed session; a copy that never completes is the "
           "owner's fault: quarantined, the device lost, nothing written, the marker kept PASS\n");
    model_fini(&model);
    free(dma_mem); free(agp_mem);
    return 0;
}

/* A 4 MiB board at 1024x768 has no room for a lease's three screen planes.
 * Its private 320x240 window planes fit: attachment, metadata and OPEN must
 * not depend on the lease planner succeeding. Runs in a fresh process. */
static int small_memory(unsigned height)
{
    window_height = height;
    setup(); live_frame = frame(); live_gpu = gpu(); g_boot.display.vram_bytes = I740_RAM;
    live_frame.width = 1024; live_frame.height = 768; live_frame.pitch = 2048; live_frame.size = 2048u * 768u;
    resources[0].end = I740_FB + live_frame.size;
    model.width = 1024; model.height = 768; model.pitch = 2048;
    model.cr[1] = 127; model.cr[0x12] = 0xff; model.cr[0x31] = 2; model.cr[0x13] = 0; model.cr[0x41] = 1;
    model.xr[0x80] = 0x80; model.xr[0x81] = 5; model.xr[0x20] = 0x10;
    volume.mounted = true; volume_vfs.volumes[2] = &volume;
    dma_mem = calloc(1, DMA_PAGES * 4096u); agp_mem = calloc(1, AGP_BYTES);
    CHECK(dma_mem && agp_mem);
    g_current = &fixture_task; model.batch = batch_engine;
    const struct display_driver *d = display_driver_bind(&live_frame);
    CHECK(d == &i740_driver && d->eligible(&live_frame) && !d->attempt_begin(&volume_vfs));
    owner_ops = d->start(&live_frame, &volume_vfs); CHECK(owner_ops && !d->attempt_end(&volume_vfs));
    struct i740_3d_layout lease;
    CHECK(i740_3d_query(&lease) == -ENOSPC);
    struct i740_3d_layout planned;
    CHECK(!i740_3d_query_window(WIN_W, height, &planned));
    unsigned physical_bytes = planned.pitch * ((height + 3u) & ~3u);
    CHECK(planned.height == height && planned.back >= planned.front + physical_bytes &&
          planned.depth >= planned.back + physical_bytes && planned.depth + physical_bytes <= I740_RAM);
    const struct render3d_backend *b = d->render3d->backend();
    CHECK(!b->attach(&svc, &drm_host, live_frame.generation));
    struct ciuki_w32_render3d_args a = wargs(CIUKI_DRM_QUERY, sizeof(winfo)); a.generation = 0;
    CHECK(!drm_dispatch(&svc, 50, &a, &winfo, sizeof(winfo), &live_frame, false));
    CHECK(winfo.width == WIN_W && winfo.height == height && winfo.front >= live_frame.size &&
          winfo.depth + winfo.depth_pitch * height <= I740_RAM);
    a = wargs(CIUKI_DRM_OPEN, sizeof(winfo));
    CHECK(!wcall(&a, &winfo) && a.context && i740_3d_active()); wcontext = a.context;
    bind_window_chip(); i740_chip3d_screen(0, 2048, 1024, 768);
    for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < WIN_W; ++x)
        store16(winfo.front + y * winfo.color_pitch + x * 2u, pattern(x, y, 1));
    struct render3d_window w = {.x = 100, .y = 50, .count = 1, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 420, 50 + (int32_t)height}}};
    CHECK(!wpresent(CIUKI_DRM_FRONT, &w, &live_frame, 50) && !batch_errors && !i740_chip3d_violations());
    struct render3d_window padding = w; padding.box[0].y2++;
    CHECK(wpresent(CIUKI_DRM_FRONT, &padding, &live_frame, 50) == -EINVAL);   /* physical padding is not client area */
    for (unsigned y = 0; y < 768; ++y) for (unsigned x = 0; x < 1024; ++x)
        CHECK(vram16(y * 2048u + x * 2u) == (inside(&w, x, y) ? pattern(x - 100u, y - 50u, 1) : 0));
    a = wargs(CIUKI_DRM_CLOSE, 0);
    CHECK(!wcall(&a, NULL) && !i740_3d_active() && !marker_present && !dma_live);
    CHECK(!owner_ops->stop(owner_ops->ctx));
    model_fini(&model); free(dma_mem); free(agp_mem);
    printf("i740 window present: 4 MiB 1024x768 lease refused ENOSPC, 320x%u window QUERY/OPEN/present succeeds; "
           "four-row physical spans disjoint, padding not presentable, every screen pixel checked PASS\n", height);
    return 0;
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    kfam_load(&ckm_module, module_metas, 4, NULL, 0);
    kfam_declarations(&ckm_module, 0, &module_metas[0]);
    if (argc == 2 && !strcmp(argv[1], "small-memory")) return small_memory(WIN_H);
    if (argc == 2 && !strcmp(argv[1], "odd-height")) return small_memory(241);
    return window_present();
}
