/* Production activation probe: storage sizes, restoration and idle failure.
 * Upstream raster recipes are exercised separately by trident_ddx_test.c.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/swdib.h>
#include "../../src/kernel/drivers/video/native.h"
#include "../../src/kernel/drivers/video/pixel_diagnostic.h"

volatile uint64_t g_ticks;
static unsigned drains, draws, mismatches, faults, syncs, fail_sync;
static bool unsupported;
static int draw_error;

int video_sync(void *ctx)
{
    struct video_native *s = ctx;
    if (++syncs == fail_sync) { s->cpu_safe = false; return -ETIMEDOUT; }
    return 0;
}
int video_fault(struct video_native *s, const char *why, int e)
{
    s->reason = why;
    faults++;
    return e;
}
int video_cursor_test(const struct accel_ops *ops, uint64_t deadline,
                      bool (*cancel)(void *), void *ctx)
{
    (void)ops; (void)deadline; (void)cancel; (void)ctx;
    assert(!"cursor is covered by the upstream model, not this probe fixture");
    return -EIO;
}
void display_pixel_mismatch(void) { mismatches++; }
static void drain(void *ctx) { (void)ctx; drains++; }
static int draw(void)
{
    draws++;
    return unsupported ? -EOPNOTSUPP : draw_error;
}
static int fill(void *ctx, const struct fb_rect *r, uint32_t c)
{
    int e = draw();
    if (!e) swdib_fill(&((struct video_native *)ctx)->fb, r, c);
    return e;
}
static int copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    int e = draw();
    if (!e) swdib_copy(&((struct video_native *)ctx)->fb, r, x, y);
    return e;
}
static int pattern(void *ctx, const struct fb_rect *r, const uint8_t bits[8], uint32_t fg, uint32_t bg)
{
    int e = draw();
    if (!e) swdib_pattern(&((struct video_native *)ctx)->fb, r, bits, fg, bg);
    return e;
}

#include "trident_probe.inc"

int main(void)
{
    const unsigned formats[][2] = {{8,8}, {15,16}, {16,16}, {24,24}, {24,32}};
    for (unsigned n = 0; n < sizeof(formats) / sizeof(*formats); n++) {
        unsigned depth = formats[n][0], bpp = formats[n][1];
        uint8_t pixels[20 * (20 * 4 + 16)], saved[sizeof(pixels)];
        for (unsigned i = 0; i < sizeof(pixels); i++) pixels[i] = (uint8_t)(i * 17 + n);
        memcpy(saved, pixels, sizeof(saved));
        struct video_native s = {.cpu_safe = true, .operations = 42,
            .io = {.drain = drain},
            .fb = {.present = true, .width = 20, .height = 20,
                .pitch = 20 * (bpp / 8) + 16, .bpp = bpp, .mapped = pixels,
                .red_size = depth >= 24 ? 8 : depth == 8 ? 3 : 5,
                .green_size = depth >= 24 ? 8 : depth == 16 ? 6 : depth == 8 ? 3 : 5,
                .blue_size = depth >= 24 ? 8 : depth == 8 ? 2 : 5,
                .red_pos = depth >= 24 ? 16 : depth == 16 ? 11 : depth == 8 ? 5 : 10,
                .green_pos = depth >= 24 ? 8 : depth == 8 ? 2 : 5}};
        s.fb.size = s.fb.pitch * s.fb.height;
        s.ops = (struct accel_ops){.ctx = &s, .fill_rect = fill, .copy_rect = copy, .pattern_rect = pattern};
        drains = draws = mismatches = faults = syncs = fail_sync = 0;
        unsupported = false; draw_error = 0;
        assert(!probe_pixels(&s));
        assert(draws == 5 && drains == 1 && !mismatches && !faults);
        assert(s.pending_record && !s.operations && !strcmp(s.reason, "active"));
        /* The tile, surrounding pixels and padded scanlines all survive. */
        assert(!memcmp(saved, pixels, sizeof(saved)));

        unsupported = true; draws = drains = faults = 0;
        assert(probe_pixels(&s) == -EOPNOTSUPP);
        assert(draws == 5 && drains == 1 && faults == 1);
        assert(!memcmp(saved, pixels, sizeof(saved)));

        unsupported = false; syncs = draws = drains = faults = 0; fail_sync = 1;
        assert(probe_pixels(&s) == -ETIMEDOUT);
        assert(!draws && !drains && !faults && !s.cpu_safe);
        assert(!memcmp(saved, pixels, sizeof(saved)));

        s.cpu_safe = true; syncs = draws = drains = faults = 0; fail_sync = 7;
        assert(probe_pixels(&s) == -ETIMEDOUT);
        assert(draws == 5 && !drains && faults == 1 && !s.cpu_safe);
        /* No restoration writes are allowed after failed final idle proof. */
        assert(memcmp(saved, pixels, sizeof(saved)));
    }
    puts("Trident activation: five depth/storage pairs, image restoration, idle refusal PASS");
    return 0;
}
