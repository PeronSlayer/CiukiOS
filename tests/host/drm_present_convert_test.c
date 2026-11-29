/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 25 (lead decision 5): the kernel's 16-bit present conversion (drm.c drm_present_convert) on a
 * desktop whose colour layout is not the family's client layout (r5g6b5 vs x1r5g5b5), replacing round 24's refusal.
 *
 * Reference: pixman 0.42.2 pixman/pixman-access.c convert_pixel/convert_channel with pixman-private.h
 * unorm_to_unorm, which pixman_image_composite(PIXMAN_OP_SRC) applies between two formats (X server: xorg-server
 * fb/fbpict.c fbComposite). The functions below are that code transcribed (not drm.c's formulas); every one of the
 * 65536 source values is compared in both directions (build/codex/r25/A/pix/pixverify.c compared the same values
 * with the real pixman_image_composite32 of pixman 0.46.4: 0 mismatches). Round 26 (lead decision 2): the conversion
 * is the family's copy (drm.c drm_convert_copy from the frame's plane to the screen); tested on a scanout model with a
 * separate source plane: full screen, rectangles at every source and destination parity, widths 1..5, untouched
 * pixels and row padding, refusals before any write; and through drm_dispatch/drm_present_window with fake family
 * drivers: drm.c no longer touches the screen after a family's copy (a raw-copying family stays raw), a family that
 * converts in its copy shows only converted pixels. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"

/* pixman-private.h unorm_to_unorm (0.42.2 line 1004). */
static uint32_t unorm_to_unorm(uint32_t val, int from_bits, int to_bits)
{
    uint32_t result;
    if (from_bits == 0) return 0;
    val &= ((1u << from_bits) - 1);
    if (from_bits >= to_bits) return val >> (from_bits - to_bits);
    result = val << (to_bits - from_bits);
    while (from_bits < to_bits) { result |= result >> from_bits; from_bits *= 2; }
    return result;
}
/* convert_pixel for r5g6b5 <-> x1r5g5b5: channel by channel, alpha unused, x written 0. */
static uint16_t ref_0565_to_1555(uint16_t p)
{
    uint32_t r = unorm_to_unorm(p >> 11, 5, 5), g = unorm_to_unorm(p >> 5, 6, 5), b = unorm_to_unorm(p, 5, 5);
    return (uint16_t)((r << 10) | (g << 5) | b);
}
static uint16_t ref_1555_to_0565(uint16_t p)
{
    uint32_t r = unorm_to_unorm(p >> 10, 5, 5), g = unorm_to_unorm(p >> 5, 5, 6), b = unorm_to_unorm(p, 5, 5);
    return (uint16_t)((r << 11) | (g << 5) | b);
}

#define W 37u
#define H 9u
#define PITCH 96u                    /* bytes: 48 pixels, 11 of padding per row */
static uint16_t shadow[H * (PITCH / 2) + 8];
static struct fb_device fb = {.width = W, .height = H, .pitch = PITCH, .size = H * PITCH, .bpp = 16, .green_size = 5, .present = true, .generation = 7};
static uint16_t pat(unsigned x, unsigned y) { return (uint16_t)((x * 0x9e37u + y * 0x79b9u + 0x1234u) ^ (x << 9)); }
static void fill_screen(uint16_t (*f)(unsigned, unsigned))
{
    for (unsigned i = 0; i < sizeof(shadow) / 2; i++) shadow[i] = 0xa5a5u;
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) shadow[y * (PITCH / 2) + x] = f(x, y);
}
static uint16_t at(unsigned x, unsigned y) { return shadow[y * (PITCH / 2) + x]; }

/* The family's frame plane (its own pitch, not the screen's), read by drm_convert_copy, never written by it. */
#define PP 112u                      /* plane pitch in bytes: 56 pixels */
static uint16_t plane[(H + 1) * (PP / 2)];
static bool client_x555;
static uint16_t client_pix(unsigned x, unsigned y) { return client_x555 ? (uint16_t)(pat(x, y) & 0x7fffu) : pat(x, y); }
static void fill_plane(void) { for (unsigned y = 0; y <= H; y++) for (unsigned x = 0; x < PP / 2; x++) plane[y * (PP / 2) + x] = client_pix(x, y); }
/* A fake classic family: its present copies the plane to the screen with its engine (raw) or, as every family does
 * since round 26 when the layouts differ, converts inside its copy (drm_convert_copy). */
static bool family_converts;
static unsigned presents, windows;
static int present_error, window_error;
static int d_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i, void **p)
{ (void)s; (void)a; memset(i, 0, sizeof(*i)); i->version = 1; i->width = a->width; i->height = a->height; *p = shadow; return 0; }
static int d_close(void *p) { (void)p; return 0; }
static int d_control(void *p, struct ciuki_w32_render3d_args *a, void *d, uint32_t b) { (void)p; (void)a; (void)d; (void)b; return 0; }
static int d_transfer(void *p, uint32_t f, uint32_t r, void *d, uint32_t b, bool w) { (void)p; (void)f; (void)r; (void)d; (void)b; (void)w; return 0; }
static int copy_rect(const struct fb_device *f, unsigned x1, unsigned y1, unsigned x2, unsigned y2)
{
    unsigned mode = drm_frame_conversion(f, client_x555);
    if (family_converts && mode) {
        const uint32_t r[1][6] = {{x1, y1, x1, y1, x2 - x1, y2 - y1}};
        return drm_convert_copy(f, plane, PP, sizeof(plane), r, 1, mode);
    }
    /* the engine writes the scanout, not the CPU mapping (which a test may withhold) */
    for (unsigned y = y1; y < y2; y++) for (unsigned x = x1; x < x2; x++) shadow[y * (PITCH / 2) + x] = plane[y * (PP / 2) + x];
    return 0;
}
static int d_present(void *p, const struct fb_device *f) { (void)p; presents++; if (present_error) return present_error; return copy_rect(f, 0, 0, f->width, f->height); }
static int d_plane(void *p, const struct fb_device *f, uint32_t pl) { (void)pl; return d_present(p, f); }
static int d_window(void *p, const struct fb_device *f, uint32_t pl, const struct render3d_window *w)
{
    (void)p; (void)pl; windows++;
    if (window_error) return window_error;
    for (unsigned i = 0; i < w->count; i++) {
        int e = copy_rect(f, w->box[i].x1, w->box[i].y1, w->box[i].x2, w->box[i].y2);
        if (e) return e;
    }
    return w->flags & R3D_WINDOW_ASYNC ? 1 : 0;
}
static const struct drm_driver driver = {.id = 4, .open = d_open, .close = d_close, .control = d_control, .transfer = d_transfer,
    .present = d_present, .present_plane = d_plane, .present_window = d_window};
static bool qualified(void *d, uint32_t g) { (void)d; return g == 7; }
static void *h_alloc(void *c, size_t n) { (void)c; return malloc(n); }
static void h_free(void *c, void *p) { (void)c; free(p); }
static struct render3d_backend backend = {.drm = &driver, .qualified = qualified};
static struct render3d_service service;
static struct ciuki_w32_render3d_args open_client(uint32_t token)
{
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = token, .generation = 7,
        .width = W, .height = H, .bytes = sizeof(struct ciuki_drm_info)};
    struct ciuki_drm_info info;
    assert(!drm_dispatch(&service, 5, &a, &info, sizeof(info), &fb, true));
    return a;
}
static void close_client(struct ciuki_w32_render3d_args a)
{
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    assert(!drm_dispatch(&service, 5, &a, NULL, 0, &fb, true));
}
static int request(struct ciuki_w32_render3d_args a, uint32_t kind)
{
    a.kind = kind; a.bytes = 0; a.resource = CIUKI_DRM_FRONT;
    return drm_dispatch(&service, 5, &a, NULL, 0, &fb, true);
}
/* the screen inside [x1,x2)x[y1,y2) holds conv(source pixel at (x + ox, y + oy)) and keeps before() elsewhere */
static void expect_converted_from(uint16_t (*conv)(uint16_t), unsigned x1, unsigned y1, unsigned x2, unsigned y2,
                                  int ox, int oy, uint16_t (*before)(unsigned, unsigned))
{
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) {
        bool in = x >= x1 && x < x2 && y >= y1 && y < y2;
        assert(at(x, y) == (in ? conv(client_pix((unsigned)((int)x + ox), (unsigned)((int)y + oy))) : before(x, y)));
    }
    for (unsigned y = 0; y < H; y++) for (unsigned x = W; x < PITCH / 2; x++) assert(at(x, y) == 0xa5a5u);   /* padding */
}
static void expect_screen_converted(uint16_t (*conv)(uint16_t), unsigned x1, unsigned y1, unsigned x2, unsigned y2,
                                    uint16_t (*before)(unsigned, unsigned))
{
    expect_converted_from(conv, x1, y1, x2, y2, 0, 0, before);
}
static uint16_t same(uint16_t v) { return v; }
static uint16_t desktop_pix(unsigned x, unsigned y) { return fb.green_size == 5 ? (uint16_t)(0x7000u ^ (x * 5 + y)) : (uint16_t)(0x8000u | (x * 11 + y)); }
static bool plane_intact(void)
{
    for (unsigned y = 0; y <= H; y++) for (unsigned x = 0; x < PP / 2; x++) if (plane[y * (PP / 2) + x] != client_pix(x, y)) return false;
    return true;
}

int main(void)
{
    /* 1. Every value against pixman's generic conversion, both ways. */
    unsigned bad = 0;
    for (unsigned v = 0; v < 65536; v++) {
        bad += drm_pixel_0565_to_1555((uint16_t)v) != ref_0565_to_1555((uint16_t)v);
        bad += drm_pixel_1555_to_0565((uint16_t)v) != ref_1555_to_0565((uint16_t)v);
    }
    assert(!bad);
    assert(drm_pixel_0565_to_1555(0xffff) == 0x7fff && drm_pixel_1555_to_0565(0x7fff) == 0xffff && drm_pixel_1555_to_0565(0xffff) == 0xffff);
    assert(drm_pixel_0565_to_1555(0xf800) == 0x7c00 && drm_pixel_1555_to_0565(0x7c00) == 0xf800);
    printf("16-bit conversion: all 65536 values of r5g6b5 -> x1r5g5b5 and x1r5g5b5 -> r5g6b5 equal pixman's convert_pixel (unorm_to_unorm), bit 15 written 0 PASS\n");

    /* 2. The convert-copy on a scanout model (round 26). */
    fb.mapped = (uint8_t *)shadow;
    service = (struct render3d_service){.host = {.alloc = h_alloc, .free = h_free}, .backend = &backend, .generation = 7, .admission = true};
    assert(drm_frame_conversion(&fb, false) == DRM_CONVERT_0565_TO_1555 && drm_frame_conversion(&fb, true) == DRM_CONVERT_NONE);
    fb.green_size = 6;
    assert(drm_frame_conversion(&fb, true) == DRM_CONVERT_1555_TO_0565 && drm_frame_conversion(&fb, false) == DRM_CONVERT_NONE);
    struct fb_device d32 = fb; d32.bpp = 32; d32.green_size = 8; assert(drm_frame_conversion(&d32, false) == DRM_CONVERT_NONE);
    struct fb_device unknown = fb; unknown.green_size = 0; assert(drm_frame_conversion(&unknown, true) == DRM_CONVERT_NONE);
    assert(drm_frame_conversion(NULL, false) == DRM_CONVERT_NONE);
    fb.green_size = 5;

    /* full screen, a 5:5:5 desktop and an R5G6B5 frame */
    client_x555 = false; fill_plane(); fill_screen(desktop_pix);
    const uint32_t whole[1][6] = {{0, 0, 0, 0, W, H}};
    assert(!drm_convert_copy(&fb, plane, PP, sizeof(plane), whole, 1, DRM_CONVERT_0565_TO_1555));
    expect_screen_converted(ref_0565_to_1555, 0, 0, W, H, desktop_pix);
    assert(plane_intact());
    /* rectangles at every source and destination parity, widths 1..5 (a source offset into the plane, as a window's) */
    for (unsigned sx = 0; sx < 2; sx++) for (unsigned x1 = 0; x1 < 4; x1++) for (unsigned bw = 1; bw <= 5; bw++) {
        fill_screen(desktop_pix);
        const uint32_t r[1][6] = {{sx + 7, 3, x1, 2, bw, 4}};
        assert(!drm_convert_copy(&fb, plane, PP, sizeof(plane), r, 1, DRM_CONVERT_0565_TO_1555));
        expect_converted_from(ref_0565_to_1555, x1, 2, x1 + bw, 6, (int)(sx + 7) - (int)x1, 1, desktop_pix);
    }
    /* the layout the other way: an X1R5G5B5 frame on a 5:6:5 desktop, two rectangles */
    fb.green_size = 6; client_x555 = true; fill_plane(); fill_screen(desktop_pix);
    const uint32_t two[2][6] = {{W - 6, 1, W - 6, 1, 6, 3}, {W - 6, 4, W - 6, 4, 6, 4}};
    assert(!drm_convert_copy(&fb, plane, PP, sizeof(plane), two, 2, DRM_CONVERT_1555_TO_0565));
    expect_screen_converted(ref_1555_to_0565, W - 6, 1, W, 8, desktop_pix);
    assert(plane_intact());
    /* refusals write nothing */
    fb.green_size = 5; client_x555 = false; fill_plane(); fill_screen(desktop_pix);
    const uint32_t bad1[1][6] = {{0, 0, W - 3, 0, 4, 4}};                 /* past the screen's right edge */
    const uint32_t bad2[1][6] = {{0, 0, 0, H - 2, 4, 3}};                 /* past the screen's bottom */
    const uint32_t bad3[1][6] = {{0, 0, 0, 0, 0, 3}};                     /* empty */
    const uint32_t bad4[1][6] = {{PP / 2 - 3, 0, 0, 0, 4, 1}};            /* past the plane's row */
    const uint32_t bad5[1][6] = {{0, H, 0, 0, 4, 2}};                     /* past the plane's last byte */
    const uint32_t bad6[2][6] = {{0, 0, 0, 0, 4, 4}, {0, 0, W, 0, 1, 1}}; /* the second refuses the first too */
    assert(drm_convert_copy(&fb, plane, PP, sizeof(plane), bad1, 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, plane, PP, sizeof(plane), bad2, 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, plane, PP, sizeof(plane), bad3, 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, plane, PP, sizeof(plane), bad4, 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, plane, PP, sizeof(plane), bad5, 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, plane, PP, sizeof(plane), bad6, 2, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, plane, PP, sizeof(plane), whole, R3D_WINDOW_BOXES + 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, plane, PP, sizeof(plane), whole, 1, DRM_CONVERT_NONE) == -22);
    assert(drm_convert_copy(&fb, plane, PP + 1, sizeof(plane), whole, 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, NULL, PP, sizeof(plane), whole, 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(drm_convert_copy(&fb, plane, PP, (H - 1) * PP + W * 2 - 1, whole, 1, DRM_CONVERT_0565_TO_1555) == -22);
    assert(!drm_convert_copy(&fb, plane, PP, (H - 1) * PP + W * 2, whole, 0, DRM_CONVERT_0565_TO_1555));   /* nothing to copy */
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) assert(at(x, y) == desktop_pix(x, y));
    struct fb_device nomap = fb; nomap.mapped = NULL; assert(drm_convert_copy(&nomap, plane, PP, sizeof(plane), whole, 1, 1) == -95);
    struct fb_device shadowed = fb; shadowed.windowed = true; assert(drm_convert_copy(&shadowed, plane, PP, sizeof(plane), whole, 1, 1) == -95);
    struct fb_device shortpitch = fb; shortpitch.pitch = W * 2 - 2; assert(drm_convert_copy(&shortpitch, plane, PP, sizeof(plane), whole, 1, 1) == -95);
    struct fb_device smaller = fb; smaller.size = H * PITCH - 1; assert(drm_convert_copy(&smaller, plane, PP, sizeof(plane), whole, 1, 1) == -95);
    d32 = fb; d32.bpp = 32; assert(drm_convert_copy(&d32, plane, PP, sizeof(plane), whole, 1, 1) == -95);
    assert(!drm_convert_copy(&fb, plane, PP, (H - 1) * PP + W * 2, whole, 1, DRM_CONVERT_0565_TO_1555));   /* the exact plane end */
    expect_screen_converted(ref_0565_to_1555, 0, 0, W, H, desktop_pix);
    printf("convert-copy on a scanout model: the plane read, the screen written once, full screen and rectangles at every parity, both directions, bad rectangles and unusable scanouts refused before any write PASS\n");

    /* 3. Through the shared dispatch with fake families. */
    fb.green_size = 5; backend.drm_window_x1r5g5b5 = false; client_x555 = false; fill_plane();
    /* drm.c does nothing after a family's copy: a family that copies raw leaves its raw pixels (round 25's in-place pass is gone) */
    family_converts = false;
    struct ciuki_w32_render3d_args c = open_client(76);
    fill_screen(desktop_pix); presents = 0;
    assert(!request(c, CIUKI_DRM_PRESENT) && presents == 1);
    expect_screen_converted(same, 0, 0, W, H, desktop_pix);
    struct render3d_window win = {.x = 3, .y = 1, .count = 2, .flags = R3D_WINDOW_RELEASE};
    win.box[0] = (typeof(win.box[0])){5, 2, 20, 6}; win.box[1] = (typeof(win.box[1])){21, 2, 30, 4};
    struct ciuki_w32_render3d_args pa = c; pa.kind = CIUKI_DRM_PRESENT_WINDOW; pa.resource = CIUKI_DRM_FRONT; pa.bytes = 0;
    fill_screen(desktop_pix); assert(!drm_present_window(&service, 5, &pa, &fb, &win));
    assert(at(6, 3) == client_pix(6, 3) && at(22, 3) == client_pix(22, 3) && at(4, 3) == desktop_pix(4, 3));
    close_client(c);
    family_converts = true;
    c = open_client(77);
    fill_screen(desktop_pix); presents = 0;
    assert(!request(c, CIUKI_DRM_PRESENT) && presents == 1);
    expect_screen_converted(ref_0565_to_1555, 0, 0, W, H, desktop_pix);
    fill_screen(desktop_pix);
    assert(!request(c, CIUKI_DRM_PRESENT_PLANE) && presents == 2);
    expect_screen_converted(ref_0565_to_1555, 0, 0, W, H, desktop_pix);
    /* a failed copy converts nothing */
    fill_screen(desktop_pix); present_error = -5;
    assert(request(c, CIUKI_DRM_PRESENT) == -5);
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) assert(at(x, y) == desktop_pix(x, y));
    present_error = 0;
    /* the window present converts its boxes; a repaint too; an ASYNC copy too (the family converts it) */
    fill_screen(desktop_pix); windows = 0; pa = c; pa.kind = CIUKI_DRM_PRESENT_WINDOW; pa.resource = CIUKI_DRM_FRONT; pa.bytes = 0;
    assert(!drm_present_window(&service, 5, &pa, &fb, &win) && windows == 1);
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) {
        bool in = (x >= 5 && x < 20 && y >= 2 && y < 6) || (x >= 21 && x < 30 && y >= 2 && y < 4);
        assert(at(x, y) == (in ? ref_0565_to_1555(client_pix(x, y)) : desktop_pix(x, y)));
    }
    fill_screen(desktop_pix); win.flags |= R3D_WINDOW_REPAINT;
    assert(!drm_present_window(&service, 5, &pa, &fb, &win) && windows == 2 && at(6, 3) == ref_0565_to_1555(client_pix(6, 3)));
    fill_screen(desktop_pix); win.flags = R3D_WINDOW_ASYNC;
    assert(drm_present_window(&service, 5, &pa, &fb, &win) == 1 && at(6, 3) == ref_0565_to_1555(client_pix(6, 3)));
    /* nothing visible (the finish): nothing written; a failed window copy: nothing written */
    fill_screen(desktop_pix); win.count = 0; win.flags = R3D_WINDOW_RELEASE; assert(!drm_present_window(&service, 5, &pa, &fb, &win));
    win.count = 1; window_error = -5; assert(drm_present_window(&service, 5, &pa, &fb, &win) == -5);
    window_error = 0;
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) assert(at(x, y) == desktop_pix(x, y));
    close_client(c);
    /* the desktop's own client renders the screen's layout: drm.c describes the screen to its family in the family's own
     * layout, so even a converting family copies its frames raw (round 25's rule, kept) */
    c = open_client(CIUKI_DRM_DESKTOP_TOKEN);
    fill_screen(desktop_pix); assert(!request(c, CIUKI_DRM_PRESENT));
    expect_screen_converted(same, 0, 0, W, H, desktop_pix);
    fill_screen(desktop_pix); win.count = 1; win.flags = R3D_WINDOW_RELEASE; pa = c; pa.kind = CIUKI_DRM_PRESENT_WINDOW; pa.resource = CIUKI_DRM_FRONT; pa.bytes = 0;
    assert(!drm_present_window(&service, 5, &pa, &fb, &win) && at(6, 3) == client_pix(6, 3));
    assert(fb.green_size == 5);   /* the caller's screen record is not changed */
    close_client(c);
    /* the other family layout on the other desktop */
    fb.green_size = 6; backend.drm_window_x1r5g5b5 = true; client_x555 = true; fill_plane();
    c = open_client(78);
    fill_screen(desktop_pix); assert(!request(c, CIUKI_DRM_PRESENT));
    expect_screen_converted(ref_1555_to_0565, 0, 0, W, H, desktop_pix);
    close_client(c);
    /* an unusable scanout fails the converting family's present visibly */
    fb.green_size = 5; backend.drm_window_x1r5g5b5 = false; client_x555 = false; fill_plane(); fb.mapped = NULL;
    c = open_client(79); assert(request(c, CIUKI_DRM_PRESENT) == -95); close_client(c);
    printf("shared present path: drm.c leaves the screen to the family's copy; a converting family's PRESENT, PRESENT_PLANE, PRESENT_WINDOW, repaints and ASYNC copies show converted pixels only; a failed copy and a nothing-visible finish write nothing; the desktop's own client is never converted PASS\n");
    return 0;
}
