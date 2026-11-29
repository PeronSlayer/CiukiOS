/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 25 (lead decision 5): the kernel's 16-bit present conversion (drm.c drm_present_convert) on a
 * desktop whose colour layout is not the family's client layout (r5g6b5 vs x1r5g5b5), replacing round 24's refusal.
 *
 * Reference: pixman 0.42.2 pixman/pixman-access.c convert_pixel/convert_channel with pixman-private.h
 * unorm_to_unorm, which pixman_image_composite(PIXMAN_OP_SRC) applies between two formats (X server: xorg-server
 * fb/fbpict.c fbComposite). The functions below are that code transcribed (not drm.c's formulas); every one of the
 * 65536 source values is compared in both directions (build/codex/r25/A/pix/pixverify.c compared the same values
 * with the real pixman_image_composite32 of pixman 0.46.4: 0 mismatches). The kernel path is then tested on a
 * scanout model: full screen, boxes at odd and even x, widths 1..., untouched pixels and row padding, refusals,
 * and through drm_dispatch/drm_present_window with a fake family driver. */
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

/* A fake classic family: its present copies a client plane of 565 values (x1r5g5b5 for a backend flagged so) to the screen. */
static bool client_x555;
static uint16_t client_pix(unsigned x, unsigned y) { return client_x555 ? (uint16_t)(pat(x, y) & 0x7fffu) : pat(x, y); }
static unsigned presents, windows;
static int present_error, window_error;
static int d_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i, void **p)
{ (void)s; (void)a; memset(i, 0, sizeof(*i)); i->version = 1; i->width = a->width; i->height = a->height; *p = shadow; return 0; }
static int d_close(void *p) { (void)p; return 0; }
static int d_control(void *p, struct ciuki_w32_render3d_args *a, void *d, uint32_t b) { (void)p; (void)a; (void)d; (void)b; return 0; }
static int d_transfer(void *p, uint32_t f, uint32_t r, void *d, uint32_t b, bool w) { (void)p; (void)f; (void)r; (void)d; (void)b; (void)w; return 0; }
static void copy_rect(const struct fb_device *f, unsigned x1, unsigned y1, unsigned x2, unsigned y2)
{
    (void)f;   /* the engine writes the scanout, not the CPU mapping (which a test may withhold) */
    for (unsigned y = y1; y < y2; y++) for (unsigned x = x1; x < x2; x++)
        shadow[y * (PITCH / 2) + x] = client_pix(x, y);
}
static int d_present(void *p, const struct fb_device *f) { (void)p; presents++; if (present_error) return present_error; copy_rect(f, 0, 0, f->width, f->height); return 0; }
static int d_plane(void *p, const struct fb_device *f, uint32_t pl) { (void)pl; return d_present(p, f); }
static int d_window(void *p, const struct fb_device *f, uint32_t pl, const struct render3d_window *w)
{
    (void)p; (void)pl; windows++;
    if (window_error) return window_error;
    for (unsigned i = 0; i < w->count; i++) copy_rect(f, w->box[i].x1, w->box[i].y1, w->box[i].x2, w->box[i].y2);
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
static void expect_screen_converted(uint16_t (*conv)(uint16_t), unsigned x1, unsigned y1, unsigned x2, unsigned y2,
                                    uint16_t (*before)(unsigned, unsigned))
{
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) {
        bool in = x >= x1 && x < x2 && y >= y1 && y < y2;
        assert(at(x, y) == (in ? conv(client_pix(x, y)) : before(x, y)));
    }
    for (unsigned y = 0; y < H; y++) for (unsigned x = W; x < PITCH / 2; x++) assert(at(x, y) == 0xa5a5u);   /* padding */
}
static uint16_t desktop_pix(unsigned x, unsigned y) { return fb.green_size == 5 ? (uint16_t)(0x7000u ^ (x * 5 + y)) : (uint16_t)(0x8000u | (x * 11 + y)); }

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

    /* 2. The scanout model. */
    fb.mapped = (uint8_t *)shadow;
    service = (struct render3d_service){.host = {.alloc = h_alloc, .free = h_free}, .backend = &backend, .generation = 7, .admission = true};

    /* full screen, a 5:5:5 desktop and an R5G6B5 client */
    fill_screen(desktop_pix); for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) shadow[y * (PITCH / 2) + x] = pat(x, y);
    assert(!drm_present_convert(&service, &fb, NULL));
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) assert(at(x, y) == ref_0565_to_1555(pat(x, y)));
    for (unsigned y = 0; y < H; y++) for (unsigned x = W; x < PITCH / 2; x++) assert(at(x, y) == 0xa5a5u);
    /* boxes: every start parity and width 1..5, two boxes, a full row */
    struct render3d_window w = {0};
    for (unsigned x1 = 0; x1 < 4; x1++) for (unsigned bw = 1; bw <= 5; bw++) {
        fill_screen(desktop_pix); client_x555 = false;
        for (unsigned y = 2; y < 6; y++) for (unsigned x = x1; x < x1 + bw; x++) shadow[y * (PITCH / 2) + x] = pat(x, y);
        w.count = 1; w.box[0] = (typeof(w.box[0])){(int)x1, 2, (int)(x1 + bw), 6};
        assert(!drm_present_convert(&service, &fb, &w));
        expect_screen_converted(ref_0565_to_1555, x1, 2, x1 + bw, 6, desktop_pix);
    }
    /* the layout the other way: an X1R5G5B5 family on a 5:6:5 desktop */
    fb.green_size = 6; backend.drm_window_x1r5g5b5 = true; client_x555 = true;
    fill_screen(desktop_pix);
    for (unsigned y = 1; y < 8; y++) for (unsigned x = W - 6; x < W; x++) shadow[y * (PITCH / 2) + x] = client_pix(x, y);
    w.count = 2; w.box[0] = (typeof(w.box[0])){(int)(W - 6), 1, (int)W, 4}; w.box[1] = (typeof(w.box[1])){(int)(W - 6), 4, (int)W, 8};
    assert(!drm_present_convert(&service, &fb, &w));
    expect_screen_converted(ref_1555_to_0565, W - 6, 1, W, 8, desktop_pix);
    /* a layout the family already has: nothing is touched */
    fb.green_size = 5; fill_screen(desktop_pix);
    assert(!drm_present_convert(&service, &fb, NULL));
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) assert(at(x, y) == desktop_pix(x, y));
    fb.green_size = 6; backend.drm_window_x1r5g5b5 = false;
    fill_screen(desktop_pix); assert(!drm_present_convert(&service, &fb, NULL));
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) assert(at(x, y) == desktop_pix(x, y));
    /* refusals leave the screen as it was */
    fb.green_size = 5; fill_screen(desktop_pix);
    struct render3d_window badw = {.count = 1, .box = {{-1, 0, 4, 4}}};
    assert(drm_present_convert(&service, &fb, &badw) == -22);
    badw.box[0] = (typeof(badw.box[0])){0, 0, (int)W + 1, 4}; assert(drm_present_convert(&service, &fb, &badw) == -22);
    badw.box[0] = (typeof(badw.box[0])){3, 3, 3, 4}; assert(drm_present_convert(&service, &fb, &badw) == -22);
    badw.box[0] = (typeof(badw.box[0])){0, 0, 4, (int)H + 1}; assert(drm_present_convert(&service, &fb, &badw) == -22);
    badw.count = R3D_WINDOW_BOXES + 1; assert(drm_present_convert(&service, &fb, &badw) == -22);
    badw.count = 2; badw.box[0] = (typeof(badw.box[0])){0, 0, 4, 4}; badw.box[1] = (typeof(badw.box[1])){-5, 0, 4, 4};
    assert(drm_present_convert(&service, &fb, &badw) == -22);   /* the first box is not converted before the second is refused */
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) assert(at(x, y) == desktop_pix(x, y));
    struct fb_device nomap = fb; nomap.mapped = NULL; assert(drm_present_convert(&service, &nomap, NULL) == -95);
    struct fb_device shadowed = fb; shadowed.windowed = true; assert(drm_present_convert(&service, &shadowed, NULL) == -95);
    struct fb_device shortpitch = fb; shortpitch.pitch = W * 2 - 2; assert(drm_present_convert(&service, &shortpitch, NULL) == -95);
    struct fb_device smaller = fb; smaller.size = H * PITCH - 1; assert(drm_present_convert(&service, &smaller, NULL) == -95);
    struct fb_device d32 = fb; d32.bpp = 32; d32.green_size = 8; d32.mapped = NULL; assert(!drm_present_convert(&service, &d32, NULL));   /* 32 bpp: not this path's, nothing to map */
    printf("present conversion on a scanout model: full screen, boxes at every parity, both directions, same layout untouched, bad boxes and unusable scanouts refused untouched PASS\n");

    /* 3. Through the shared dispatch with a fake family. */
    fb.green_size = 5; backend.drm_window_x1r5g5b5 = false; client_x555 = false;
    struct ciuki_w32_render3d_args c = open_client(77);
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
    /* the window present converts its boxes; a repaint too */
    fill_screen(desktop_pix); windows = 0;
    struct render3d_window win = {.x = 3, .y = 1, .count = 2, .flags = R3D_WINDOW_RELEASE};
    win.box[0] = (typeof(win.box[0])){5, 2, 20, 6}; win.box[1] = (typeof(win.box[1])){21, 2, 30, 4};
    struct ciuki_w32_render3d_args pa = c; pa.kind = CIUKI_DRM_PRESENT_WINDOW; pa.resource = CIUKI_DRM_FRONT; pa.bytes = 0;
    assert(!drm_present_window(&service, 5, &pa, &fb, &win) && windows == 1);
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) {
        bool in = (x >= 5 && x < 20 && y >= 2 && y < 6) || (x >= 21 && x < 30 && y >= 2 && y < 4);
        assert(at(x, y) == (in ? ref_0565_to_1555(client_pix(x, y)) : desktop_pix(x, y)));
    }
    fill_screen(desktop_pix); win.flags |= R3D_WINDOW_REPAINT;
    assert(!drm_present_window(&service, 5, &pa, &fb, &win) && windows == 2 && at(6, 3) == ref_0565_to_1555(client_pix(6, 3)));
    /* nothing visible (the finish): nothing converted; a failed window copy: nothing converted */
    fill_screen(desktop_pix); win.count = 0; assert(!drm_present_window(&service, 5, &pa, &fb, &win));
    win.count = 1; window_error = -5; assert(drm_present_window(&service, 5, &pa, &fb, &win) == -5);
    window_error = 0;
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) assert(at(x, y) == desktop_pix(x, y));
    /* a queued copy (the desktop's asynchronous one) is not converted under the copy */
    win.count = 1; win.flags = R3D_WINDOW_ASYNC; assert(drm_present_window(&service, 5, &pa, &fb, &win) == 1);
    assert(at(6, 3) == client_pix(6, 3));
    close_client(c);
    /* the desktop's own client renders the screen's layout: never converted */
    c = open_client(CIUKI_DRM_DESKTOP_TOKEN);
    fill_screen(desktop_pix); assert(!request(c, CIUKI_DRM_PRESENT));
    assert(at(0, 0) == client_pix(0, 0) && at(W - 1, H - 1) == client_pix(W - 1, H - 1));
    fill_screen(desktop_pix); win.flags = R3D_WINDOW_RELEASE; pa = c; pa.kind = CIUKI_DRM_PRESENT_WINDOW; pa.resource = CIUKI_DRM_FRONT; pa.bytes = 0;
    assert(!drm_present_window(&service, 5, &pa, &fb, &win) && at(6, 3) == client_pix(6, 3));
    close_client(c);
    /* the other family layout on the other desktop */
    fb.green_size = 6; backend.drm_window_x1r5g5b5 = true; client_x555 = true;
    c = open_client(78);
    fill_screen(desktop_pix); assert(!request(c, CIUKI_DRM_PRESENT));
    expect_screen_converted(ref_1555_to_0565, 0, 0, W, H, desktop_pix);
    close_client(c);
    /* an unusable scanout fails the present visibly */
    fb.green_size = 5; backend.drm_window_x1r5g5b5 = false; client_x555 = false; fb.mapped = NULL;
    c = open_client(79); assert(request(c, CIUKI_DRM_PRESENT) == -95); close_client(c);
    printf("shared present path: PRESENT, PRESENT_PLANE, PRESENT_WINDOW and repaints convert; a failed copy, a nothing-visible finish, a queued copy and the desktop's own client are not converted PASS\n");
    return 0;
}
