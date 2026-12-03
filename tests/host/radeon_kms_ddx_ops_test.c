/* fx-r300 continuation 18 (f7-family-radeon-r300.md 21.29): RADEON.CKM's
 * display-owner accel_ops (radeon2d/kms_ddx.c, a kernel file compiled with
 * the kernel headers) on the server ciuki_radeon_kms_activate returned, on
 * the real Linux v6.1.100 radeon module model. Linked into the activation
 * composition, so every xddx_* and ciuki_radeon_kms_* call is the real
 * shared server and ATI 6.14.6 KMS driver; pixels are read back from the
 * model's VRAM at the CRTC base and pitch the module programmed.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../src/kernel/drivers/video/radeon2d/kms_ddx.h"
#include <ciuki/abi.h>
#include <stdio.h>
#include <string.h>

typedef int (*rk_activation_scanout_fn)(void *ctx, unsigned x, unsigned y, uint32_t *pixel);
int rk_ddx_accel_ops(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx);

#define OPS_CHECK(c) do { if (!(c)) { fprintf(stderr, "accel ops check (%04x): %s\n", device, #c); \
    return __LINE__; } } while (0)

static int pixel_is(rk_activation_scanout_fn scanout, void *ctx, unsigned x, unsigned y, uint32_t want)
{
    uint32_t shown = 0;
    return !scanout(ctx, x, y, &shown) && (shown & 0xffffffu) == (want & 0xffffffu);
}

int rk_ddx_accel_ops(struct xddx *p, unsigned device, rk_activation_scanout_fn scanout, void *ctx)
{
    static struct radeon2d_kms_ops s;
    const struct fb_device fb = {.width = 640, .height = 480, .pitch = 640 * 4, .bpp = 32, .present = true,
        .red_pos = 16, .red_size = 8, .green_pos = 8, .green_size = 8, .blue_pos = 0, .blue_size = 8,
        .rsvd_pos = 24, .rsvd_size = 8};
    /* A publication that is not the server's front is refused. */
    struct fb_device other = fb;
    other.pitch = 1024 * 4;
    OPS_CHECK(radeon2d_kms_ops_start(&s, p, &other) == -EINVAL);
    other = fb; other.bpp = 24;
    OPS_CHECK(radeon2d_kms_ops_start(&s, p, &other) == -EINVAL);
    OPS_CHECK(radeon2d_kms_ops_start(&s, NULL, &fb) == -EINVAL);
    OPS_CHECK(!radeon2d_kms_ops_start(&s, p, &fb));
    const struct accel_ops *ops = &s.ops;
    OPS_CHECK(ops->ctx == &s && ops->cpu_ready(ops->ctx) && (ops->capabilities(ops->ctx) & 1u));
    /* RADEONPrepareSolid/Solid through the module's CS checker and the CP. */
    const struct fb_rect a = {10, 10, 20, 20};
    OPS_CHECK(!ops->fill_rect(ops->ctx, &a, 0x00abcdefu) && ops->cpu_ready(ops->ctx));
    OPS_CHECK(pixel_is(scanout, ctx, 10, 10, 0xabcdef) && pixel_is(scanout, ctx, 29, 29, 0xabcdef));
    OPS_CHECK(!pixel_is(scanout, ctx, 30, 30, 0xabcdef) && !pixel_is(scanout, ctx, 9, 9, 0xabcdef));
    /* RADEONPrepareCopy/Copy, then an overlapping copy (EXA's direction). */
    OPS_CHECK(!ops->copy_rect(ops->ctx, &a, 100, 200) && ops->cpu_ready(ops->ctx));
    OPS_CHECK(pixel_is(scanout, ctx, 100, 200, 0xabcdef) && pixel_is(scanout, ctx, 119, 219, 0xabcdef));
    OPS_CHECK(!pixel_is(scanout, ctx, 120, 220, 0xabcdef));
    OPS_CHECK(!ops->copy_rect(ops->ctx, &a, 15, 15));
    OPS_CHECK(pixel_is(scanout, ctx, 34, 34, 0xabcdef) && pixel_is(scanout, ctx, 12, 12, 0xabcdef));
    OPS_CHECK(!pixel_is(scanout, ctx, 35, 35, 0xabcdef));
    /* Refusals touch nothing. */
    const uint8_t pattern[8] = {0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55};
    OPS_CHECK(ops->pattern_rect(ops->ctx, &a, pattern, 0xffffff, 0) == -EOPNOTSUPP);
    const struct fb_rect outside = {630, 470, 20, 20}, empty = {0, 0, 0, 4};
    OPS_CHECK(ops->fill_rect(ops->ctx, &outside, 0) == -EINVAL && ops->fill_rect(ops->ctx, &empty, 0) == -EINVAL);
    OPS_CHECK(ops->copy_rect(ops->ctx, &a, 630, 0) == -EINVAL && ops->copy_rect(ops->ctx, &a, -1, 0) == -EINVAL);
    OPS_CHECK(pixel_is(scanout, ctx, 630, 470, 0x123456) && ops->cpu_ready(ops->ctx) && !s.quarantined);
    /* The CRTC cursor of drmmode (xf86_cursors_init), visibility kept by
     * the accel contract: set leaves it hidden until cursor_show. */
    struct accel_cursor cursor = {.foreground = 0xffffff, .background = 0, .foreground_rgb = 0xffffff,
                                  .background_rgb = 0, .exact_rgb = true};
    for (unsigned y = 0; y < 16; y++) { cursor.mask[y] = 0xffff0000u; cursor.image[y] = 0xff000000u; }
    int e = ops->cursor_set(ops->ctx, &cursor);
    OPS_CHECK(!e || e == -EOPNOTSUPP);
    if (!e) {
        OPS_CHECK(ops->capabilities(ops->ctx) & 2u);
        OPS_CHECK(!ops->cursor_move(ops->ctx, 320, 240) && !ops->cursor_show(ops->ctx, true) && !s.cursor_hidden);
        OPS_CHECK(!ops->cursor_show(ops->ctx, false) && s.cursor_hidden);
    }
    /* drmmode_output_dpms through the server's DPMSSet. */
    OPS_CHECK(!ops->dpms(ops->ctx, 3) && !ops->dpms(ops->ctx, 0));
    /* The power pair: LeaveVT (DRM master dropped, drawing refused), then
     * EnterVT on the same front (drmmode_copy_fb clears it, no fbcon). */
    OPS_CHECK(!ops->power(ops->ctx, false) && s.away && !ops->capabilities(ops->ctx) && !ops->cpu_ready(ops->ctx));
    OPS_CHECK(ops->fill_rect(ops->ctx, &a, 0x123456) == -ENODEV && ops->sync(ops->ctx) == -ENODEV);
    OPS_CHECK(!ops->power(ops->ctx, true) && !s.away && ops->cpu_ready(ops->ctx));
    OPS_CHECK(pixel_is(scanout, ctx, 10, 10, 0) && pixel_is(scanout, ctx, 100, 200, 0));
    const struct fb_rect b = {600, 440, 40, 40};
    OPS_CHECK(!ops->fill_rect(ops->ctx, &b, 0x00123456u) && pixel_is(scanout, ctx, 639, 479, 0x123456));
    /* stop: idle, cursor hidden, the VT and the server kept for the
     * worker's deactivation. */
    OPS_CHECK(!ops->sync(ops->ctx) && !ops->stop(ops->ctx) && !s.active && s.cursor_hidden);
    OPS_CHECK(xddx_state(p) == XDDX_ACTIVE && !ops->capabilities(ops->ctx));
    OPS_CHECK(ops->fill_rect(ops->ctx, &a, 0) == -ENODEV && !s.quarantined);
    printf("accel ops %04x: EXA solid/copy (overlap), refusals, %s cursor, DPMS, LeaveVT/EnterVT power pair, stop "
           "(%llu operations, %llu waits) PASS\n", device, e ? "software" : "CRTC",
           (unsigned long long)s.operations, (unsigned long long)s.waits);
    radeon2d_kms_ops_end(&s);
    return 0;
}
