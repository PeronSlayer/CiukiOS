/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 24 (lead decision 4): the Radeon R100/R200 owner's window
 * present at register level, through the real kernel table
 * (radeon2d/mesa_owner.c present_window) and the real Linux v4.4 verifier port
 * (radeon2d/mesa/verifier.c radeon_mesa_present_rects: radeon_cp_dispatch_swap's
 * PACKET0 runs per cliprect). The model's transport executes the submitted CP
 * stream on a VRAM array: DP_GUI_MASTER_CNTL, SRC/DST_PITCH_OFFSET,
 * SRC_X_Y/DST_X_Y, and DST_WIDTH_HEIGHT starting the blit, at 16 bpp, and
 * compares every screen pixel. The shared admission (drm.c
 * drm_window_boxes_check) and translation (drm_window_rects) are the real
 * ones; the full-screen present (radeon_mesa_present, the original swap) is
 * unchanged. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/radeon2d/radeon3d.h"
#include "src/kernel/drivers/video/radeon2d/mesa_owner.h"

#define SCREEN_W 1024u
#define SCREEN_H 768u
#define PLANE_W 640u
#define PLANE_H 480u
#define FB_BASE 0xe0000000u
#define TEST_FB_LOCATION 0xe3ffe000u /* 64 MiB at 0xe0000000 */
static struct {
    uint8_t *vram, *gart;
    uint32_t reg[0x4000 / 4];
    unsigned submits, blits, swaps, idles, frames, waits3d, waits2d;
    int stuck, fail_submit;
    struct radeon_mesa_config config;
} gpu;
static void *allocate(void *ctx, size_t n) { (void)ctx; return calloc(1, n); }
static void deallocate(void *ctx, void *p) { (void)ctx; free(p); }
/* DST_WIDTH_HEIGHT starts a blit programmed by registers: SRC/DST_PITCH_OFFSET (pitch in 64-byte units << 22 | GPU
 * address >> 10), SRC_X_Y and DST_X_Y (x << 16 | y), the colour format from DP_GUI_MASTER_CNTL bits 8-11. */
static void blit(uint32_t wh)
{
    uint32_t gmc = gpu.reg[0x146c / 4], so = gpu.reg[0x1428 / 4], dpo = gpu.reg[0x142c / 4];
    assert(((gmc >> 8) & 15u) == 4u && (gmc & 3u) == 3u);   /* RGB565, SRC/DST_PITCH_OFFSET_CNTL */
    uint32_t src = ((so & 0x3fffffu) << 10) - FB_BASE, dst = ((dpo & 0x3fffffu) << 10) - FB_BASE;
    uint32_t sp = (so >> 22) * 64u, dp = (dpo >> 22) * 64u;
    uint32_t sx = gpu.reg[0x1590 / 4] >> 16, sy = gpu.reg[0x1590 / 4] & 0xffffu;
    uint32_t dx = gpu.reg[0x1594 / 4] >> 16, dy = gpu.reg[0x1594 / 4] & 0xffffu, w = wh >> 16, h = wh & 0xffffu;
    assert(src == gpu.config.front || src == gpu.config.back);
    assert(dst == 0 && dp == SCREEN_W * 2);
    for (uint32_t j = 0; j < h; j++)
        for (uint32_t i = 0; i < w; i++) {
            uint64_t from = src + (uint64_t)(sy + j) * sp + (sx + i) * 2u, to = dst + (uint64_t)(dy + j) * dp + (dx + i) * 2u;
            assert(from + 2 <= 0x1000000u && to + 2 <= SCREEN_W * SCREEN_H * 2u);
            memcpy(gpu.vram + to, gpu.vram + from, 2);
        }
    if (sx || sy || dx || dy || w != PLANE_W || h != PLANE_H) gpu.blits++; else gpu.swaps++;
}
static void execute(const uint32_t *p, unsigned count)
{
    for (unsigned at = 0; at < count;) {
        uint32_t header = p[at++];
        unsigned kind = header >> 30, n = ((header >> 16) & 0x3fffu) + 1;
        if (kind == 2) { assert(header == 0x80000000u); continue; }
        assert(kind == 0 && n <= count - at);
        unsigned reg = (header & 0x1fffu) * 4;
        int one = !!(header & 0x8000u);
        for (unsigned i = 0; i < n; i++) {
            unsigned r = one ? reg : reg + 4 * i;
            assert(r < sizeof(gpu.reg) && r != 0x224 && r != 0x228);   /* no CRTC, no flip */
            gpu.reg[r / 4] = p[at + i];
            if (r == 0x1598) blit(p[at + i]);
            if (r == 0x15e0) gpu.frames++;                              /* LAST_FRAME_REG */
            if (r == 0x1720) { if (p[at + i] & (1u << 17)) gpu.waits3d++; if (p[at + i] & (1u << 16)) gpu.waits2d++; }
        }
        at += n;
    }
}
static int submit(void *ctx, const uint32_t *p, unsigned n, const struct radeon_mesa_dma *d, unsigned nd)
{
    (void)ctx; (void)d; (void)nd;
    if (gpu.fail_submit) return -5;
    execute(p, n); gpu.submits++; return 0;
}
/* fx-gpuhist round 26: the engine stays busy for busy_left idle polls; at each one the screen must still be untouched. */
static unsigned busy_left, busy_polls, dirty_while_busy, memory_reads;
static int idle(void *ctx)
{
    (void)ctx; gpu.idles++;
    while (busy_left) {
        busy_left--; busy_polls++;
        for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) { uint16_t v; memcpy(&v, gpu.vram + i * 2, 2); if (v != 0xaaaau) dirty_while_busy++; }
    }
    return gpu.stuck ? -5 : 0;
}
static int gart_write(void *ctx, uint32_t at, const void *data, uint32_t bytes)
{
    (void)ctx; assert(at <= RADEON_MESA_HEAP_BYTES && bytes <= RADEON_MESA_HEAP_BYTES - at);
    memcpy(gpu.gart + at, data, bytes); return 0;
}
static int idle(void *ctx);
static int memory(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    (void)ctx; assert((uint64_t)at + bytes <= 0x1000000u);
    if (!write) {   /* mesa_platform.c memory(): the CP and the engine idle before every access (wait_idle) */
        int e = idle(ctx); if (e) return e;
        memory_reads++;
    }
    if (write) memcpy(gpu.vram + at, data, bytes); else memcpy(data, gpu.vram + at, bytes);
    return 0;
}
static int initialize(void *ctx, const struct radeon_mesa_config *c) { (void)ctx; gpu.config = *c; return 0; }
static int guards(void *ctx, const struct radeon_mesa_config *c) { (void)ctx; (void)c; return 0; }
static int release(void *ctx) { (void)ctx; return 0; }
static bool qualified(void *ctx, uint32_t generation) { (void)ctx; return generation == 7; }
static uint16_t pattern(uint32_t x, uint32_t y, uint32_t salt) { return (uint16_t)(x * 7u + y * 13u + salt); }
static uint16_t pixel(uint32_t at) { uint16_t v; memcpy(&v, gpu.vram + at, 2); return v; }
static void fill(void)
{
    const struct radeon_mesa_config *c = &gpu.config;
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) { uint16_t v = 0xaaaau; memcpy(gpu.vram + i * 2, &v, 2); }
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < PLANE_W; x++) {
            uint16_t f = pattern(x, y, 1), b = pattern(x, y, 5);
            memcpy(gpu.vram + c->front + y * c->color_pitch + x * 2, &f, 2);
            memcpy(gpu.vram + c->back + y * c->color_pitch + x * 2, &b, 2);
        }
    gpu.submits = gpu.blits = gpu.swaps = gpu.idles = gpu.frames = gpu.waits3d = gpu.waits2d = 0;
}
static int inside(const struct render3d_window *w, uint32_t x, uint32_t y)
{
    for (unsigned i = 0; i < w->count; i++)
        if ((int32_t)x >= w->box[i].x1 && (int32_t)x < w->box[i].x2 && (int32_t)y >= w->box[i].y1 && (int32_t)y < w->box[i].y2)
            return 1;
    return 0;
}
static void screen_is(const struct render3d_window *w, uint32_t salt)
{
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(pixel((y * SCREEN_W + x) * 2) ==
                   (inside(w, x, y) ? pattern((uint32_t)((int32_t)x - w->x), (uint32_t)((int32_t)y - w->y), salt) : 0xaaaau));
}
static void screen_converted(const struct render3d_window *w, uint32_t salt)
{
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(pixel((y * SCREEN_W + x) * 2) == (inside(w, x, y) ?
                   drm_pixel_0565_to_1555(pattern((uint32_t)((int32_t)x - w->x), (uint32_t)((int32_t)y - w->y), salt)) : 0xaaaau));
}
int main(void)
{
    setbuf(stdout, NULL);
    gpu.vram = calloc(1, 0x1000000); gpu.gart = calloc(1, RADEON_MESA_HEAP_BYTES);
    assert(gpu.vram && gpu.gart);
    struct radeon_mesa_owner o = {.transport = {.ctx = &gpu, .submit = submit, .idle = idle, .gart_write = gart_write,
        .memory = memory}, .chip = {.pci_id = 0x5157, .family = 3 /* RV200 */, .mc_fb_location = TEST_FB_LOCATION,
        .config_aper_size = 0x04000000u}, .generation = 7, .ready = 1, .initialize = initialize, .guards = guards,
        .release = release};
    struct radeon_engine engine = {.fb = {.width = SCREEN_W, .height = SCREEN_H, .bpp = 16, .pitch = SCREEN_W * 2}};
    struct radeon3d_device d = {.mesa_owner = &o, .engine = &engine};
    const struct render3d_backend backend = {.drm = &radeon_mesa_drm_driver, .qualified = qualified};
    struct render3d_service *s = calloc(1, sizeof(*s));
    assert(s);
    s->backend = &backend; s->device = &d; s->generation = 7; s->admission = true;
    s->heap_first = 0x200000; s->heap_end = 0x1000000;
    s->host = (struct render3d_host){.ctx = &gpu, .alloc = allocate, .free = deallocate};
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .width = PLANE_W, .height = PLANE_H, .format = 16, .levels = 16};
    struct ciuki_drm_info info;
    void *client = NULL;
    assert(radeon_mesa_drm_driver.present_window);
    assert(!radeon_mesa_drm_driver.open(s, &a, &info, &client) && client);
    assert(gpu.config.color_bits == 16 && gpu.config.color_pitch == PLANE_W * 2);
    struct fb_device screen = {.width = SCREEN_W, .height = SCREEN_H, .bpp = 16, .pitch = SCREEN_W * 2, .green_size = 6,
                               .generation = 7};

    /* A window at 100,50 whose lower right part is covered: two boxes of the front plane. */
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 420, 530}, {420, 50, 740, 290}}};
    fill();
    assert(!radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &w));
    assert(gpu.submits == 1 && gpu.blits == 2 && gpu.frames == 1 && gpu.waits3d == 1 && gpu.waits2d == 1 && !s->quarantined);
    screen_is(&w, 1);
    printf("radeon window present: two boxes of a window at 100,50 copied from the private front plane at their offsets "
           "(radeon_cp_dispatch_swap's blit per box after the 3D idle wait, then the frame age and 2D idle wait, one "
           "submission), every other screen pixel untouched PASS\n");

    /* The back plane, a window partly off the top left corner: its source starts inside the plane. */
    struct render3d_window off = {.x = -20, .y = -10, .count = 1, .flags = R3D_WINDOW_RELEASE, .box = {{0, 0, 300, 200}}};
    fill();
    assert(!radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_BACK, &off) && gpu.blits == 1);
    screen_is(&off, 5);
    fill(); w.flags = R3D_WINDOW_REPAINT;
    assert(!radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &w) && gpu.blits == 2);
    screen_is(&w, 1);
    printf("radeon window present: the back plane of a window partly off the screen from its visible offset; the "
           "repaint of the front plane PASS\n");

    /* Refusals before any submission, no quarantine. */
    fill();
    struct render3d_window bad = w;
    assert(radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_DEPTH, &w) == -22);
    bad.box[1].x2 = 741; assert(radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &bad) == -22);
    bad = w; bad.box[0].x1 = 99; assert(radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &bad) == -22);
    bad = w; bad.box[0].y2 = 50; assert(radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &bad) == -22);
    bad = w; bad.count = R3D_WINDOW_BOXES + 1;
    assert(radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &bad) == -22);
    bad = w; bad.x = 500; bad.count = 1; bad.box[0].x1 = 500; bad.box[0].x2 = 1025;
    assert(radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &bad) == -22);
    struct fb_device other = screen; other.bpp = 32; other.pitch = SCREEN_W * 4;
    assert(radeon_mesa_drm_driver.present_window(client, &other, CIUKI_DRM_FRONT, &w) == -13);
    other = screen; other.generation = 8;
    assert(radeon_mesa_drm_driver.present_window(client, &other, CIUKI_DRM_FRONT, &w) == -13);
    other = screen; other.pitch = SCREEN_W * 2 + 32;
    assert(radeon_mesa_drm_driver.present_window(client, &other, CIUKI_DRM_FRONT, &w) == -13);   /* 64-byte pitch units */
    assert(!gpu.submits && !gpu.idles && !s->quarantined);
    /* The verifier's own admission (never reached with an admitted box). */
    const struct radeon_mesa_host host = {.ctx = &gpu, .alloc = allocate, .free = deallocate, .submit = submit, .idle = idle,
                                          .gart_write = gart_write, .memory = memory};
    struct radeon_mesa *verifier = radeon_mesa_create(&host, &gpu.config);
    assert(verifier);
    uint32_t wide[1][6] = {{600, 0, 0, 0, 100, 10}}, edge[1][6] = {{0, 0, 1000, 0, 100, 10}}, rect[1][6] = {{0, 0, 0, 0, 10, 10}};
    assert(radeon_mesa_present_rects(verifier, 0, SCREEN_W * 2, gpu.config.front, wide, 1) == -22);
    assert(radeon_mesa_present_rects(verifier, 0, SCREEN_W * 2, gpu.config.front, edge, 1) == -22);
    assert(radeon_mesa_present_rects(verifier, 0, SCREEN_W * 2, gpu.config.depth, rect, 1) == -22);
    assert(radeon_mesa_present_rects(verifier, 512, SCREEN_W * 2, gpu.config.front, rect, 1) == -22);
    assert(radeon_mesa_present_rects(verifier, 0, SCREEN_W * 2 + 32, gpu.config.front, rect, 1) == -22);
    assert(!gpu.submits);
    radeon_mesa_destroy(verifier);
    /* No box: the idle proof alone. */
    bad = w; bad.count = 0;
    assert(!radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &bad) && !gpu.submits && gpu.idles == 1 &&
           !s->quarantined);
    printf("radeon window present: another plane, boxes past the window or the screen, empty or too many, another depth, "
           "mode or an unaddressable pitch refused before any submission without quarantine; unaddressable rectangles "
           "refused by the verifier; no box is the idle proof alone PASS\n");

    /* The full-screen present is the original swap, unchanged. */
    fill();
    assert(!radeon_mesa_drm_driver.present(client, &screen) && gpu.swaps == 1 && !gpu.blits && gpu.frames == 1);
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(pixel((y * SCREEN_W + x) * 2) == (x < PLANE_W && y < PLANE_H ? pattern(x, y, 1) : 0xaaaau));
    printf("radeon full-screen present: the original radeon_cp_dispatch_swap of the whole front plane (unchanged) PASS\n");


    /* fx-gpuhist round 26 (lead decision 2): a 5:5:5 desktop gets the converted frame from the family's own copy. */
    {
        struct fb_device x555 = screen;
        x555.red_size = x555.green_size = x555.blue_size = 5; x555.red_pos = 10; x555.green_pos = 5;
        x555.mapped = gpu.vram; x555.size = SCREEN_W * SCREEN_H * 2;
        for (unsigned bpp = 16; bpp >= 15; bpp--) {
            x555.bpp = bpp;
            for (unsigned plane = 1; plane <= 2; plane++) {
                fill(); busy_left = 3; busy_polls = dirty_while_busy = memory_reads = 0;
                assert(!radeon_mesa_drm_driver.present_window(client, &x555, plane == 1 ? CIUKI_DRM_FRONT : CIUKI_DRM_BACK, &w));
                assert(busy_polls == 3 && !dirty_while_busy && memory_reads >= 480 + 240);   /* waited before the first screen store */
                assert(gpu.idles == memory_reads + 1);   /* the section's own idle proof, then the accessor's wait before every read */
                assert(!gpu.submits && !gpu.blits && !gpu.swaps && !gpu.frames && !gpu.waits3d && !gpu.waits2d && !s->quarantined);
                screen_converted(&w, plane == 1 ? 1 : 5);
            }
            fill();
            assert(!radeon_mesa_drm_driver.present_window(client, &x555, CIUKI_DRM_BACK, &off) && !gpu.submits);
            screen_converted(&off, 5);
            fill(); w.flags = R3D_WINDOW_REPAINT;
            assert(!radeon_mesa_drm_driver.present_window(client, &x555, CIUKI_DRM_FRONT, &w) && !gpu.submits);
            screen_converted(&w, 1);
            struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE_W, PLANE_H}}};
            fill(); busy_left = 2; busy_polls = dirty_while_busy = memory_reads = 0;
            assert(!radeon_mesa_drm_driver.present(client, &x555) && busy_polls == 2 && !dirty_while_busy && !gpu.submits && !gpu.swaps);
            assert(gpu.idles == memory_reads + 1 && memory_reads >= 480);   /* the section's idle proof, then the accessor's wait before every read */
            screen_converted(&whole, 1);
            for (uint32_t y = 0; y < PLANE_H; y += 11)
                for (uint32_t x = 0; x < PLANE_W; x += 3)
                    assert(pixel(gpu.config.front + y * gpu.config.color_pitch + x * 2) == pattern(x, y, 1));   /* only read */
        }
        /* the blitter's 64-byte pitch rule does not bind the CPU copy */
        struct fb_device odd_pitch = x555; odd_pitch.pitch = SCREEN_W * 2 + 32; odd_pitch.size = odd_pitch.pitch * SCREEN_H; fill();
        assert(!radeon_mesa_drm_driver.present_window(client, &odd_pitch, CIUKI_DRM_FRONT, &off) && !gpu.submits);
        /* no box: the idle proof alone, nothing read */
        fill(); bad = w; bad.count = 0; memory_reads = 0;
        assert(!radeon_mesa_drm_driver.present_window(client, &x555, CIUKI_DRM_FRONT, &bad) && !gpu.submits && !memory_reads && gpu.idles == 1);
        /* a desktop without a linear mapping: refused before any access, no quarantine */
        struct fb_device unmapped = x555; unmapped.mapped = NULL; fill();
        assert(radeon_mesa_drm_driver.present_window(client, &unmapped, CIUKI_DRM_FRONT, &w) == -95 && !gpu.idles && !s->quarantined);
        /* an engine that never goes idle: the owner's fault (quarantine), the screen untouched */
        fill(); gpu.stuck = 1;
        assert(radeon_mesa_drm_driver.present_window(client, &x555, CIUKI_DRM_FRONT, &w) == -5 && s->quarantined && !gpu.submits);
        for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) assert(pixel(i * 2) == 0xaaaau);
        gpu.stuck = 0; o.ready = 1; s->quarantined = false; s->admission = true;
        /* the layouts equal: the blits as before */
        fill();
        assert(!radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &w) && gpu.submits == 1 && gpu.blits == 2);
        screen_is(&w, 1);
        printf("radeon window present on a 5:5:5 desktop (16 and 15 bpp): the owner waits for the CP and the engine (3 busy "
               "polls, screen still untouched), then reads the plane through its bounded heap accessor and converts it to "
               "the scanout (boxes of a window, off the left edge, the repaint, the whole present; 5:6:5 -> 5:5:5, every "
               "other pixel untouched, plane unchanged), no CP packet submitted; without a mapping refused untouched; an "
               "engine that never idles quarantines with the screen untouched; a 5:6:5 desktop keeps the swap PASS\n");
    }

    /* A transport failure during the copy, and an engine that never idles, are the owner's faults. */
    fill(); gpu.fail_submit = 1;
    assert(radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &w) == -5 && s->quarantined && !o.ready);
    gpu.fail_submit = 0; o.ready = 1; s->quarantined = false; s->admission = true;
    fill(); gpu.stuck = 1;
    assert(radeon_mesa_drm_driver.present_window(client, &screen, CIUKI_DRM_FRONT, &w) == -5 && s->quarantined && !gpu.submits);
    printf("radeon window present: a failed submission or an engine without its idle proof quarantines the service PASS\n");
    gpu.stuck = 0; o.ready = 1; s->quarantined = false; s->admission = true;
    assert(!radeon_mesa_drm_driver.close(client));
    free(s); free(gpu.vram); free(gpu.gart);
    return 0;
}
