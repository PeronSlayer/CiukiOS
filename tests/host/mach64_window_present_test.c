/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 24 (lead decision 4): the Mach64 owner's window present at
 * register level. engine.c m64_present_rects programs one 2D blit per
 * visible box (Linux v6.1 mach64_state.c mach64_dma_dispatch_swap's
 * per-cliprect SRC_Y_X / DST_Y_X form) from the client's private plane to the
 * scanout; this model executes the blits on a VRAM array and compares every
 * screen pixel. The shared admission (drm.c drm_window_boxes_check) and the
 * box -> rectangle translation (drm_window_rects) are the real ones; the
 * whole-surface present (m64_present_offscreen) is the one-rectangle case. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/mach64/engine.h"
#include "src/kernel/drivers/video/mach64/registers.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
/* fx-gpuhist round 26: the platform glue's present and present_window (mesa_platform.c) are exercised directly, over the
 * same chip model; its module, interrupt, DMA and registry neighbours are not reached and are stubs here. */
#include <ciuki/kernel.h>
#define CIUKI_CPU_H
_Alignas(65536) static unsigned char physical_ram[1024u * 1024u];
#define V2P(p) ((uint32_t)((unsigned char *)(p) - physical_ram) + 0x100000u)
#define P2V(p) ((void *)(physical_ram + ((p) - 0x100000u)))
void klog(const char *fmt, ...) { (void)fmt; }
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t flags) { (void)flags; }
static void outl(uint16_t port, uint32_t value) { (void)port; (void)value; }
static uint16_t cpu_inw(uint16_t port) { (void)port; return 0; }
static void cpu_outw(uint16_t port, uint16_t value) { (void)port; (void)value; }
#include "src/kernel/drivers/video/mach64/mesa_platform.c"

#define VRAM_BYTES (4u << 20)
#define SCREEN_W 1024u
#define SCREEN_H 768u
#define PLANE 0x200000u
#define PLANE_W 640u
#define PLANE_H 480u
static uint16_t vram[VRAM_BYTES / 2];
static struct {
    uint32_t src_off_pitch, src_y_x, src_hw, dst_y_x, writes, blits, syncs, busy_polls;
    int fifo_error;
} chip;
static uint64_t clock_us;
static uint32_t rd(void *ctx, unsigned reg)
{
    (void)ctx;
    if (reg == FIFO_STAT) return chip.fifo_error ? 0x80000000u : 0;
    if (reg == GUI_STAT) return 0;
    return 0;
}
static void wr(void *ctx, unsigned reg, uint32_t v)
{
    (void)ctx;
    chip.writes++;
    if (reg == SRC_OFF_PITCH) chip.src_off_pitch = v;
    else if (reg == SRC_Y_X) chip.src_y_x = v;
    else if (reg == SRC_HEIGHT1_WIDTH1) chip.src_hw = v;
    else if (reg == DST_Y_X) chip.dst_y_x = v;
    else if (reg == DST_HEIGHT_WIDTH) {
        /* The scanout's destination context is the DDX's: offset 0, pitch SCREEN_W, 16 bpp. */
        uint32_t offset = (chip.src_off_pitch & 0x3fffffu) * 8u, pitch = (chip.src_off_pitch >> 22) * 8u;
        uint32_t sx = chip.src_y_x >> 16, sy = chip.src_y_x & 0xffffu, dx = chip.dst_y_x >> 16, dy = chip.dst_y_x & 0xffffu;
        uint32_t w = v >> 16, h = v & 0xffffu;
        assert(chip.src_hw == v);
        for (uint32_t j = 0; j < h; j++)
            for (uint32_t i = 0; i < w; i++) {
                uint32_t from = offset / 2 + (sy + j) * pitch + sx + i, to = (dy + j) * SCREEN_W + dx + i;
                assert(from < VRAM_BYTES / 2 && to < SCREEN_W * SCREEN_H);
                vram[to] = vram[from];
            }
        chip.blits++;
    }
}
static uint64_t now(void *ctx) { (void)ctx; return clock_us++; }
static void drain(void *ctx) { (void)ctx; }
static int dri_sync(struct m64_engine *s) { (void)s; chip.syncs++; return 0; }
static uint16_t pattern(uint32_t x, uint32_t y) { return (uint16_t)(x * 7u + y * 13u + 1u); }
static void fill(void)
{
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) vram[i] = 0xaaaau;
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < PLANE_W; x++) vram[PLANE / 2 + y * PLANE_W + x] = pattern(x, y);
    memset(&chip, 0, sizeof(chip));
}
static void engine(struct m64_engine *s)
{
    struct fb_device fb = {.present = true, .width = SCREEN_W, .height = SCREEN_H, .bpp = 16,
                           .pitch = SCREEN_W * 2, .size = SCREEN_W * SCREEN_H * 2};
    struct m64_io io = {.read = rd, .write = wr, .now = now, .drain = drain};
    m64_attach(s, &fb, &io, NULL, 0);
    s->active = s->touched = true; s->dri_sync = dri_sync;
}
static int inside(const struct render3d_window *w, uint32_t x, uint32_t y)
{
    for (unsigned i = 0; i < w->count; i++)
        if ((int32_t)x >= w->box[i].x1 && (int32_t)x < w->box[i].x2 && (int32_t)y >= w->box[i].y1 && (int32_t)y < w->box[i].y2)
            return 1;
    return 0;
}

/* fx-gpuhist round 26: the engine's idle wait (ops.sync, called by the platform's idle()) stays busy for busy_left calls; at
 * each one the screen must still be untouched: the plane read and the screen stores come after the wait. */
static unsigned busy_left, busy_polls, dirty_while_busy;
static int hung;
static int model_sync(void *ctx)
{
    (void)ctx;
    while (busy_left) {   /* the engine's own bounded poll loop: busy for busy_left reads */
        busy_left--; busy_polls++;
        for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) if (vram[i] != 0xaaaau) dirty_while_busy++;
    }
    return hung ? -110 : 0;
}
static void screen_converted(const struct render3d_window *w, unsigned mode, uint32_t plane_off)
{
    (void)plane_off;
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++) {
            uint16_t src = pattern(x - (uint32_t)w->x, y - (uint32_t)w->y);
            uint16_t want = !inside(w, x, y) ? 0xaaaau : mode == DRM_CONVERT_0565_TO_1555 ? drm_pixel_0565_to_1555(src) : src;
            assert(vram[y * SCREEN_W + x] == want);
        }
}
int main(void)
{
    struct m64_engine s;
    struct fb_device screen = {.width = SCREEN_W, .height = SCREEN_H, .bpp = 16, .pitch = SCREEN_W * 2};
    /* A window at 100,50 whose lower right part is covered: two boxes. */
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .box = {{100, 50, 420, 530}, {420, 50, 740, 290}}};
    uint32_t rect[R3D_WINDOW_BOXES][6];
    assert(!drm_window_boxes_check(&w, &screen, PLANE_W, PLANE_H));
    assert(drm_window_rects(&w, rect) == 2);
    assert(rect[0][0] == 0 && rect[0][1] == 0 && rect[0][2] == 100 && rect[0][3] == 50 && rect[0][4] == 320 && rect[0][5] == 480);
    assert(rect[1][0] == 320 && rect[1][1] == 0 && rect[1][2] == 420 && rect[1][3] == 50 && rect[1][4] == 320 && rect[1][5] == 240);
    fill(); engine(&s);
    assert(!m64_present_rects(&s, PLANE, PLANE_W, rect, 2));
    assert(chip.blits == 2 && chip.syncs == 1 && s.cpu_safe && s.commands == 2 && !s.quarantined);
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(vram[y * SCREEN_W + x] == (inside(&w, x, y) ? pattern(x - 100, y - 50) : 0xaaaau));
    printf("mach64 window present: two boxes of a window at 100,50 blitted from the private plane at their "
           "offsets, every other screen pixel untouched, one DDX restore PASS\n");

    /* The shared admission: each refusal before any register write. */
    struct render3d_window bad = w;
    bad.box[1].x2 = 741; assert(drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H) == -22);       /* past the window */
    bad = w; bad.box[0].x1 = 99; assert(drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H) == -22); /* left of it */
    bad = w; bad.box[0].y1 = 49; assert(drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H) == -22); /* above it */
    bad = w; bad.box[0].y2 = 50; assert(drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H) == -22); /* empty */
    bad = w; bad.x = 500; bad.box[0] = (typeof(bad.box[0])){500, 50, 1025, 100}; bad.count = 1;
    assert(drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H) == -22);                             /* past the screen */
    bad = w; bad.x = -10; bad.box[0] = (typeof(bad.box[0])){-10, 50, 10, 60}; bad.count = 1;
    assert(drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H) == -22);                             /* left of the screen */
    bad = w; bad.count = R3D_WINDOW_BOXES + 1; assert(drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H) == -22);
    bad = w; bad.count = 0; assert(!drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H));
    /* A window partly off the left edge: only the visible part is boxed, its source starts inside the plane. */
    bad = w; bad.x = -20; bad.count = 1; bad.box[0] = (typeof(bad.box[0])){0, 50, 300, 100};
    assert(!drm_window_boxes_check(&bad, &screen, PLANE_W, PLANE_H) && drm_window_rects(&bad, rect) == 1 && rect[0][0] == 20);
    /* The engine refuses a rectangle it cannot address, before touching a register. */
    fill(); engine(&s);
    uint32_t wide[1][6] = {{0, 0, 1000, 0, 100, 10}};
    assert(m64_present_rects(&s, PLANE, PLANE_W, wide, 1) == -95 && !chip.writes);
    uint32_t outside[1][6] = {{600, 0, 0, 0, 100, 10}};
    assert(m64_present_rects(&s, PLANE, PLANE_W, outside, 1) == -95 && !chip.writes);
    assert(m64_present_rects(&s, PLANE + 4, PLANE_W, rect, 1) == -95 && !chip.writes);   /* unaligned plane */
    /* No box: the engine proven idle and the 2D context restored, nothing drawn. */
    assert(!m64_present_rects(&s, PLANE, PLANE_W, rect, 0) && !chip.blits && chip.syncs == 1);
    /* A FIFO error during the copy is the owner's fault (quarantine). */
    fill(); engine(&s); chip.fifo_error = 1;
    assert(m64_present_rects(&s, PLANE, PLANE_W, rect, 1) == -5 && s.quarantined && !chip.blits);
    printf("mach64 window present: boxes past the window or the screen, empty or too many refused by the shared "
           "admission; unaddressable rectangles refused before any register write; no box is the idle proof alone; "
           "a FIFO error quarantines PASS\n");

    /* drm_present_conversion (round 25, replacing round 24's refusal): which way a 16-bit client's pixels convert on a
     * 16 bpp desktop of the other green width; the conversion itself is tests/host/drm_present_convert_test.c. */
    {
        struct drm_driver table = {0};
        struct render3d_backend backend = {.drm = &table};
        struct render3d_service svc = {.backend = &backend};
        struct fb_device d565 = {.bpp = 16, .green_size = 6}, d555 = {.bpp = 16, .green_size = 5}, unknown = {.bpp = 16},
                         d32 = {.bpp = 32, .green_size = 8};
        assert(drm_present_conversion(&svc, &d565) == DRM_CONVERT_NONE && drm_present_conversion(&svc, &d555) == DRM_CONVERT_0565_TO_1555);
        assert(drm_present_conversion(&svc, &unknown) == DRM_CONVERT_NONE && drm_present_conversion(&svc, &d32) == DRM_CONVERT_NONE);
        backend.drm_window_x1r5g5b5 = true;
        assert(drm_present_conversion(&svc, &d565) == DRM_CONVERT_1555_TO_0565 && drm_present_conversion(&svc, &d555) == DRM_CONVERT_NONE);
        backend.drm = NULL; assert(drm_present_conversion(&svc, &d555) == DRM_CONVERT_NONE);
        printf("present conversion rule: an R5G6B5 family converts to a 5:5:5 desktop, an X1R5G5B5 family to a 5:6:5 one, "
               "same layouts, unreported layouts and 32-bit desktops convert nothing PASS\n");
    }

    /* fx-gpuhist round 26 (lead decision 2): mesa_platform.c's present and present_window on a 5:5:5 desktop convert inside the
     * copy: the idle wait, then the plane read through the heap mapping, the screen written once, no blit. */
    {
        const uint32_t heap_first = 0x1f0000u, back = PLANE + 0xa0000u;
        struct mach64_mesa_config c = {.width = PLANE_W, .height = PLANE_H, .color_bits = 16, .pitch = PLANE_W, .front = PLANE,
                                       .back = back};
        struct fb_device x555 = {.present = true, .width = SCREEN_W, .height = SCREEN_H, .bpp = 16, .pitch = SCREEN_W * 2,
                                 .size = SCREEN_W * SCREEN_H * 2, .red_size = 5, .green_size = 5, .blue_size = 5, .red_pos = 10,
                                 .green_pos = 5, .mapped = (uint8_t *)vram};
        struct fb_device d565 = x555;
        d565.green_size = 6; d565.red_pos = 11;
        struct render3d_window win = {.x = 100, .y = 50, .count = 2, .box = {{100, 50, 420, 530}, {420, 50, 740, 290}}};
        for (unsigned bpp = 16; bpp >= 15; bpp--) {
            x555.bpp = bpp;
            for (unsigned plane = 0; plane < 2; plane++) {
                fill(); engine(&s); s.ops.sync = model_sync;
                platform.engine = &s; platform.lost = false; platform.heap_first = heap_first; platform.heap_bytes = 0x300000u;
                platform.linear = (volatile uint8_t *)vram + heap_first;
                for (uint32_t y = 0; y < PLANE_H; y++)
                    for (uint32_t x = 0; x < PLANE_W; x++) vram[back / 2 + y * PLANE_W + x] = pattern(x, y);
                busy_left = 3; busy_polls = dirty_while_busy = 0;
                assert(!present_window(NULL, &c, &x555, plane ? back : PLANE, &win));
                assert(busy_polls == 3 && !dirty_while_busy);                          /* wait before any screen store */
                assert(!chip.writes && !chip.blits && !s.commands && !s.quarantined);   /* no engine program at all */
                screen_converted(&win, DRM_CONVERT_0565_TO_1555, 0);
            }
            /* the whole present and a window with a repaint-like single box off the left edge */
            fill(); engine(&s); s.ops.sync = model_sync; busy_left = 2; busy_polls = dirty_while_busy = 0;
            struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE_W, PLANE_H}}};
            assert(!present(NULL, &c, &x555) && busy_polls == 2 && !dirty_while_busy && !chip.writes && !chip.blits);
            screen_converted(&whole, DRM_CONVERT_0565_TO_1555, 0);
            fill(); engine(&s); s.ops.sync = model_sync;
            struct render3d_window left = {.x = -20, .y = 10, .count = 1, .box = {{0, 10, 200, 100}}};
            assert(!present_window(NULL, &c, &x555, PLANE, &left) && !chip.writes && !chip.blits);
            screen_converted(&left, DRM_CONVERT_0565_TO_1555, 0);
            for (uint32_t y = 0; y < PLANE_H; y += 11)
                for (uint32_t x = 0; x < PLANE_W; x += 3) assert(vram[PLANE / 2 + y * PLANE_W + x] == pattern(x, y));
        }
        /* no box: the engine proven idle and the 2D context restored (the blit path's count 0), nothing converted */
        fill(); engine(&s); s.ops.sync = model_sync;
        struct render3d_window none = win; none.count = 0;
        assert(!present_window(NULL, &c, &x555, PLANE, &none) && !chip.blits && chip.syncs == 1);
        /* a 32-bit desktop is not a conversion (and not the plane's depth): refused before any access */
        struct fb_device odd = x555; odd.bpp = 32; chip.writes = 0;
        assert(present_window(NULL, &c, &odd, PLANE, &win) == -13 && !chip.writes);
        /* an engine that never goes idle: the owner's fault path (an error the platform's callers quarantine on), the screen unread */
        fill(); engine(&s); s.ops.sync = model_sync; hung = 1;
        assert(present_window(NULL, &c, &x555, PLANE, &win) == -110 && !chip.writes && !chip.blits);
        for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) assert(vram[i] == 0xaaaau);
        hung = 0;
        /* the layouts equal: the engine's blits as before */
        fill(); engine(&s); s.ops.sync = model_sync;
        assert(!present_window(NULL, &c, &d565, PLANE, &win) && chip.blits == 2 && s.commands == 2);
        for (uint32_t y = 0; y < SCREEN_H; y++)
            for (uint32_t x = 0; x < SCREEN_W; x++)
                assert(vram[y * SCREEN_W + x] == (inside(&win, x, y) ? pattern(x - 100, y - 50) : 0xaaaau));
        printf("mach64 window present on a 5:5:5 desktop (16 and 15 bpp): the platform waits for the engine (3 busy polls, "
               "screen still untouched), then reads the plane through the heap mapping and converts it to the scanout "
               "(boxes of a window, off the left edge, the whole present; 5:6:5 -> 5:5:5, every other pixel untouched, plane "
               "unchanged), no register write, no blit; an engine that never idles fails the request with the screen "
               "untouched; a 5:6:5 desktop keeps the blits PASS\n");
    }
    /* The full-screen present is the single rectangle at 0,0. */
    fill(); engine(&s);
    assert(!m64_present_offscreen(&s, PLANE, PLANE_W, PLANE_W, PLANE_H) && chip.blits == 1 && chip.syncs == 1);
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(vram[y * SCREEN_W + x] == (x < PLANE_W ? pattern(x, y) : 0xaaaau));
    printf("mach64 full-screen present: one blit of the whole plane to the top left (unchanged) PASS\n");
    return 0;
}
