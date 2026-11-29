/* fx-r300 continuation 18: RADEON.CKM's accel_ops on the activated ATI KMS
 * server (kms_ddx.h; docs/design/f7-family-radeon-r300.md 21.29).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "kms_ddx.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>

/* X's colour of a native pixel (the ARGB cursor's colour words). */
static uint32_t rgb_of(const struct fb_device *fb, uint32_t pixel)
{
    if (fb->bpp == 32) return pixel & 0xffffffu;
    unsigned r = (pixel >> fb->red_pos) & ((1u << fb->red_size) - 1u);
    unsigned g = (pixel >> fb->green_pos) & ((1u << fb->green_size) - 1u);
    unsigned b = (pixel >> fb->blue_pos) & ((1u << fb->blue_size) - 1u);
    r = fb->red_size ? r * 255u / ((1u << fb->red_size) - 1u) : 0;
    g = fb->green_size ? g * 255u / ((1u << fb->green_size) - 1u) : 0;
    b = fb->blue_size ? b * 255u / ((1u << fb->blue_size) - 1u) : 0;
    return r << 16 | g << 8 | b;
}

/* A server fault, a timeout or a lost module ends the owner's use of the
 * engine for this activation (the worker deactivates and falls back). */
static int finish(struct radeon2d_kms_ops *s, int e)
{
    if (e && e != -EOPNOTSUPP && e != -EINVAL) {
        s->cpu_safe = false;
        s->quarantined = true;
        s->active = false;
        s->reason = xddx_fault(s->server) ? xddx_fault(s->server) : "ddx_failed";
        return e;
    }
    return e;
}
static bool usable(const struct radeon2d_kms_ops *s)
{
    return s->active && !s->quarantined && !s->away && s->server && xddx_state(s->server) == XDDX_ACTIVE;
}
/* Upstream's CPU-access precondition: queued commands sent, front idle. */
static int idle(struct radeon2d_kms_ops *s)
{
    int e = ciuki_radeon_kms_idle(s->server);
    s->waits++;
    if (!e) s->cpu_safe = true;
    return finish(s, e);
}
static bool rect_ok(const struct radeon2d_kms_ops *s, const struct fb_rect *r)
{
    if (!r || r->x < 0 || r->y < 0 || r->width <= 0 || r->height <= 0) return false;
    uint32_t x = (uint32_t)r->x, y = (uint32_t)r->y, w = (uint32_t)r->width, h = (uint32_t)r->height;
    return x < s->fb.width && y < s->fb.height && w <= s->fb.width - x && h <= s->fb.height - y;
}

static int sync_op(void *ctx)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!usable(s)) return -ENODEV;
    return idle(s);
}
static int fill_op(void *ctx, const struct fb_rect *r, uint32_t pixel)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!usable(s)) return -ENODEV;
    if (!rect_ok(s, r)) return -EINVAL;
    s->cpu_safe = false;
    int e = xddx_fill(s->server, r->x, r->y, r->width, r->height, pixel);
    if (e == -EOPNOTSUPP || e == -EINVAL) { s->refusals++; s->cpu_safe = true; return e; }
    if (e) return finish(s, e);
    s->operations++;
    return idle(s);
}
static int copy_op(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!usable(s)) return -ENODEV;
    if (!rect_ok(s, r) || x < 0 || y < 0) return -EINVAL;
    struct fb_rect dst = {x, y, r->width, r->height};
    if (!rect_ok(s, &dst)) return -EINVAL;
    s->cpu_safe = false;
    int e = xddx_copy(s->server, r->x, r->y, x, y, r->width, r->height);
    if (e == -EOPNOTSUPP || e == -EINVAL) { s->refusals++; s->cpu_safe = true; return e; }
    if (e) return finish(s, e);
    s->operations++;
    return idle(s);
}
/* EXA has no mono 8x8 pattern hook (exa.h ExaDriverRec 1.7.7): the server
 * would draw it with fb on the CPU, which the presenter does itself. */
static int pattern_op(void *ctx, const struct fb_rect *r, const uint8_t p[8], uint32_t fg, uint32_t bg)
{
    (void)r; (void)p; (void)fg; (void)bg;
    struct radeon2d_kms_ops *s = ctx;
    return usable(s) ? -EOPNOTSUPP : -ENODEV;
}
/* The 32x32 accel cursor as X's CurrentCursor: an ARGB image (opaque
 * foreground/background where the mask is set) for UseHWCursorARGB, plus
 * the mono bitmaps in xf86SetCursor's format (64 rows of 8 bytes, the
 * leftmost pixel in each byte's least significant bit) for a driver
 * without LoadCursorARGB. bg/fg are X colours. */
static uint32_t cursor_argb[32 * 32];
static uint8_t cursor_source[64 * 8], cursor_mask[64 * 8];
static uint8_t lsb_first(uint8_t v)
{
    v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
    v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
    return (uint8_t)(v << 4 | v >> 4);
}
static int cursor_set_op(void *ctx, const struct accel_cursor *c)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!usable(s)) return -ENODEV;
    if (!c) return -EINVAL;
    uint32_t fg = c->exact_rgb ? c->foreground_rgb & 0xffffffu : rgb_of(&s->fb, c->foreground);
    uint32_t bg = c->exact_rgb ? c->background_rgb & 0xffffffu : rgb_of(&s->fb, c->background);
    memset(cursor_source, 0, sizeof(cursor_source));
    memset(cursor_mask, 0, sizeof(cursor_mask));
    for (unsigned y = 0; y < 32; y++) {
        for (unsigned x = 0; x < 32; x++) {
            uint32_t bit = 1u << (31 - x);
            cursor_argb[y * 32 + x] = c->mask[y] & bit ? 0xff000000u | (c->image[y] & bit ? fg : bg) : 0;
        }
        for (unsigned b = 0; b < 4; b++) {
            cursor_source[y * 8 + b] = lsb_first((uint8_t)(c->image[y] >> (24 - 8 * b)));
            cursor_mask[y * 8 + b] = lsb_first((uint8_t)(c->mask[y] >> (24 - 8 * b)));
        }
    }
    const struct xddx_cursor_def def = {.width = 32, .height = 32, .source = cursor_source, .mask = cursor_mask,
                                        .argb = cursor_argb, .bg = bg, .fg = fg};
    int e = xddx_cursor_set(s->server, &def, s->cursor_x, s->cursor_y);
    if (e == -EOPNOTSUPP) return e;   /* the server keeps a software cursor: the presenter draws it */
    if (e) return finish(s, e);
    /* xf86SetCursor shows the image; the accel contract keeps visibility. */
    if (s->cursor_hidden) {
        e = xddx_cursor_show(s->server, false);
        if (e) return finish(s, e);
    }
    return 0;
}
static int cursor_move_op(void *ctx, int32_t x, int32_t y)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!usable(s)) return -ENODEV;
    s->cursor_x = x; s->cursor_y = y;
    int e = xddx_cursor_move(s->server, x, y);
    return e == -EOPNOTSUPP ? e : finish(s, e);
}
static int cursor_show_op(void *ctx, bool show)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!usable(s)) return -ENODEV;
    int e = xddx_cursor_show(s->server, show);
    if (!e) s->cursor_hidden = !show;
    return e == -EOPNOTSUPP ? e : finish(s, e);
}
static int dpms_op(void *ctx, int mode)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!usable(s)) return -ENODEV;
    int e = xddx_dpms(s->server, mode);
    return e == -EOPNOTSUPP || e == -EINVAL ? e : finish(s, e);
}
/* Idle, cursor hidden; the VT and the server stay (the worker's
 * deactivation ends them). */
static int stop_op(void *ctx)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!s->active) return 0;
    if (s->away) { s->active = false; return 0; }
    int e = idle(s);
    if (e) return e;
    e = xddx_cursor_show(s->server, false);
    if (e && e != -EOPNOTSUPP) return finish(s, e);
    s->cursor_hidden = true;
    s->active = false;
    return 0;
}
static unsigned caps_op(void *ctx)
{
    struct radeon2d_kms_ops *s = ctx;
    return usable(s) ? 1u | (xddx_cursor_software(s->server) ? 0u : 2u) : 0u;
}
static bool cpu_ready_op(void *ctx) { return ((struct radeon2d_kms_ops *)ctx)->cpu_safe; }
static int cursor_off_op(void *ctx)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!s->server || s->away || xddx_state(s->server) != XDDX_ACTIVE) return 0;
    int e = xddx_cursor_show(s->server, false);
    if (!e) s->cursor_hidden = true;
    return e == -EOPNOTSUPP ? 0 : e;
}
/* X.Org 1.7.7 xf86PM.c without a driver PMEvent (ATI 6.14.6 registers
 * none for KMS): suspend is LeaveVT (RADEONLeaveVT_KMS drops DRM master),
 * resume EnterVT (RADEONEnterVT_KMS takes it back and sets the desired
 * modes on the same front; drmmode_copy_fb clears it, X repaints). */
static int power_op(void *ctx, bool resume)
{
    struct radeon2d_kms_ops *s = ctx;
    if (!s->active || s->quarantined || !s->server) return -ENODEV;
    if (!resume) {
        if (s->away) return 0;
        int e = idle(s);
        if (e) return e;
        e = xddx_cursor_show(s->server, false);
        if (e && e != -EOPNOTSUPP) return finish(s, e);
        s->cursor_hidden = true;
        e = xddx_leave(s->server);
        if (e) return finish(s, e);
        s->away = true;
        s->cpu_safe = false;   /* the front is no longer this owner's to scan out */
        return 0;
    }
    if (!s->away) return 0;
    int e = xddx_enter(s->server, &s->layout, &s->mode);
    if (e) return finish(s, e);
    s->away = false;
    s->cursor_hidden = true;   /* the presenter sets it again */
    return idle(s);
}

int radeon2d_kms_ops_start(struct radeon2d_kms_ops *s, struct xddx *server, const struct fb_device *fb)
{
    if (!s || !server || !fb || !fb->width || !fb->height || !fb->pitch ||
        (fb->bpp != 16 && fb->bpp != 32) || fb->windowed) return -EINVAL;
    struct ciuki_radeon_kms_scanout out;
    int e = ciuki_radeon_kms_scanout(server, &out);
    if (e) return e;
    /* fx-r300 c23 (design 21.38): the frame may be the CRTC's top-left
     * window of the screen (a smaller mode set through the server, same
     * front and pitch); the operations stay inside the frame. */
    if (out.width < fb->width || out.height < fb->height || out.pitch != fb->pitch || out.bpp != fb->bpp)
        return -EINVAL;
    memset(s, 0, sizeof(*s));
    s->server = server;
    s->fb = *fb;
    s->fb.mapped = NULL;
    s->layout = (struct xddx_layout){out.bpp, out.depth, out.pitch / (out.bpp / 8u)};
    s->mode = (struct xddx_mode){out.width, out.height, 0};
    s->ops = (struct accel_ops){.ctx = s, .sync = sync_op, .copy_rect = copy_op, .fill_rect = fill_op,
        .pattern_rect = pattern_op, .cursor_set = cursor_set_op, .cursor_move = cursor_move_op,
        .cursor_show = cursor_show_op, .stop = stop_op, .capabilities = caps_op, .cpu_ready = cpu_ready_op,
        .cursor_off = cursor_off_op, .dpms = dpms_op, .power = power_op};
    s->active = true;
    s->cursor_hidden = true;
    s->reason = "active";
    e = idle(s);
    if (e) { s->active = false; s->server = NULL; }
    return e;
}

void radeon2d_kms_ops_end(struct radeon2d_kms_ops *s)
{
    if (!s) return;
    s->server = NULL;
    s->active = false;
    s->cpu_safe = false;
    s->reason = "ended";
}
