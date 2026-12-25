/* SPDX-License-Identifier: MIT
 * The kernel side of the Riva 128 3D session's render3d exchange, as a host model (shared by
 * riva_module_test.c and riva_wgl_test.c): the QUERY/OPEN answers of
 * src/kernel/drivers/video/riva128/nv3_3d_drm.c, CONTROL SUBMIT (the D5 verifier, the executor and the
 * chip model of riva_chip_model.h) and IDLE, UPLOAD/READ of the four regions, CLOSE. The production
 * driver has its own adapter test (riva128_adapter_test.c, 64 bit). Include after ciuki_mesa.h,
 * device.h and riva_chip_model.h. */
#ifndef RIVA_KERNEL_MODEL_H
#define RIVA_KERNEL_MODEL_H
#include "riva_wire.h"

static struct { int open; unsigned token, generation, opens, closes, uploads, reads, queries, family, revokes; int force_submit_error;
    /* round 20: the windowed session. window_token: the drawable handle of the window the desktop gave the caller (any
     * other token is a lease); win: the desktop's record of the drawable (position, size, stamp, visible boxes, as
     * core/display_drawable.c place() hands them to the family). The windowed requests go through the REAL owner, verifier
     * and executor (nv3_3d_owner.c) over the model chip. */
    unsigned window_token; int windowed;
    struct { int32_t x, y; unsigned width, height, stamp, count; int32_t box[8][4]; } win;
    unsigned present_windows, handbacks, window_refusals, owner_generation, window_quarantines, front_transfer_refusals; } kernel;
/* ---- the windowed session's owner over the model chip ------------------------------------------------ */
static struct nv3_3d_owner win_owner;
static struct nv3_3d_pair win_pending[NV3_3D_MAX_PAIRS];
static unsigned win_pending_count;
static uint16_t wio_read16(void *ctx, uint32_t offset) { (void)ctx; (void)offset; return 0x7ffc; }
static void wio_write32(void *ctx, uint32_t offset, uint32_t value)
{
    (void)ctx;
    assert(win_pending_count < NV3_3D_MAX_PAIRS && offset >= NV3_3D_FIFO_BASE);
    win_pending[win_pending_count++] = (struct nv3_3d_pair){offset - NV3_3D_FIFO_BASE, value};
}
static uint64_t wio_now(void *ctx) { static uint64_t t; (void)ctx; return t += 1; }
/* the idle proof: everything the executor wrote reaches the chip model now */
static int wio_idle(void *ctx)
{
    (void)ctx;
    model_execute(win_pending, win_pending_count);
    win_pending_count = 0;
    ++idle_calls;
    return 0;
}
static int wio_copy_from(void *ctx, void *to, const void *from, unsigned bytes) { (void)ctx; memcpy(to, from, bytes); return 0; }
/* riva_port_reset_graphics: the 2D re-arm; the desktop's objects are on the front plane again */
static int wio_reset_graphics(void *ctx) { (void)ctx; chip.dst2d = chip.src2d = layout.front; ++kernel.handbacks; return 0; }
static void wio_quarantine(void *ctx, const char *why) { (void)ctx; (void)why; ++kernel.window_quarantines; }
static const struct nv3_3d_owner_ops win_ops = {.io = {0, wio_read16, wio_write32, wio_now, wio_idle},
    .copy_from = wio_copy_from, .reset_graphics = wio_reset_graphics, .quarantine = wio_quarantine};
/* the window's boxes as the drawable lock's holder hands them over (nv3_3d_drm.c window_boxes) */
static int win_clip(void)
{
    return nv3_3d_owner_set_window(&win_owner, kernel.win.count ? (const int32_t (*)[4])kernel.win.box : 0, kernel.win.count);
}
static unsigned plane_base(unsigned region, unsigned *bytes)
{
    switch (region) {
    case CIUKI_DRM_TEXTURE: *bytes = layout.texture_bytes; return layout.texture;
    case CIUKI_DRM_FRONT: *bytes = layout.pitch * HEIGHT; return layout.front;
    case CIUKI_DRM_BACK: *bytes = layout.pitch * HEIGHT; return layout.back;
    case CIUKI_DRM_DEPTH: *bytes = layout.pitch * HEIGHT; return layout.depth;
    }
    *bytes = 0;
    return 0;
}
static void fill_info(struct ciuki_drm_info *info, unsigned generation)
{
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = kernel.family ? kernel.family : CIUKI_RIVA_DRIVER_ID,
        .chipset = CIUKI_RIVA_CHIPSET, .generation = generation, .width = WIDTH, .height = HEIGHT,
        .color_bits = 16, .depth_bits = 16, .heap_first = layout.back, .heap_bytes = layout.usable_bytes - layout.back,
        .front = layout.front, .back = layout.back, .depth = layout.depth, .color_pitch = layout.pitch,
        .depth_pitch = layout.pitch, .texture = layout.texture, .texture_bytes = layout.texture_bytes};
}
static void reset_model(void)
{
    memset(&vstate, 0, sizeof(vstate));
    memset(&chip, 0, sizeof(chip));
    control_word = 0;
}
/* The display owner ended the 3D session (a revoke, a mode change): nothing of it is kept. Every request
 * of the old session is refused with -EACCES; the video memory it used holds garbage for the next one. */
static void kernel_revoke(void)
{
    if (kernel.windowed) {
        /* the reap closes the owner's session (revoke, the 2D hand-back, close); the desktop's screen plane keeps its pixels,
         * only the client's own memory is lost */
        CHECK(nv3_3d_owner_revoke(&win_owner) == 0 && nv3_3d_owner_restore2d(&win_owner) == 0 &&
              nv3_3d_owner_close(&win_owner) == 0);
        kernel.windowed = 0;
        kernel.open = 0;
        ++kernel.revokes;
        memset(vram + layout.back, 0xa5, layout.usable_bytes - layout.back);
        return;
    }
    kernel.open = 0;
    ++kernel.revokes;
    memset(vram + layout.front, 0xa5, layout.usable_bytes - layout.front);
}
static int kernel_call(void *unused, struct ciuki_w32_render3d_args *a, void *data)
{
    unsigned base, bytes;
    (void)unused;
    assert(a->action == CIUKI_R3D_DRM);
    switch (a->kind) {
    case CIUKI_DRM_QUERY:
        ++kernel.queries;
        /* nv3_3d_drm.c drm_open (round 21): a QUERY naming the windowed session plans a window's size, a plain one is the screen's */
        if (a->resource == CIUKI_RIVA_OPEN_WINDOWED ? (!a->width || !a->height || a->width > WIDTH || a->height > HEIGHT) :
            (a->width != WIDTH || a->height != HEIGHT)) return -95;
        fill_info(data, 0);
        return 0;
    case CIUKI_DRM_OPEN:
        /* nv3_3d_drm.c drm_open: a window drawable's token needs the explicit request and may be smaller than the screen;
         * a lease's token needs the screen-sized context and ignores the request */
        if (kernel.window_token && a->token == kernel.window_token) {
            if (a->resource != CIUKI_RIVA_OPEN_WINDOWED || !a->width || !a->height || a->width > WIDTH || a->height > HEIGHT) {
                ++kernel.window_refusals;
                return -95;
            }
        } else if (a->width != WIDTH || a->height != HEIGHT) return -95;
        if (kernel.open) return -16;
        assert(a->token && a->bytes >= sizeof(struct ciuki_drm_info));
        fill_info(data, a->generation);
        a->context = 1;
        a->result = 1;
        kernel.windowed = kernel.window_token && a->token == kernel.window_token;
        if (kernel.windowed) {
            unsigned g = 0;
            memset(&win_owner, 0, sizeof(win_owner));
            win_pending_count = 0;
            CHECK(nv3_3d_owner_open(&win_owner, &layout, &win_ops, a->token, &g) == 0);
            kernel.owner_generation = g;
            reset_model();
            chip.clip_on = 1; chip.cx1 = chip.cy1 = 0; chip.cx2 = chip.cy2 = 0x7fffu;
            CHECK(nv3_3d_owner_set_window(&win_owner, 0, 0) == 0);   /* nothing of the window is visible until its boxes arrive */
        }
        kernel.open = 1;
        kernel.token = a->token;
        kernel.generation = a->generation;
        ++kernel.opens;
        if (!kernel.windowed) reset_model();
        return 0;
    case CIUKI_DRM_CLOSE:
        if (!kernel.open || a->context != 1) return -22;
        if (kernel.windowed) {
            CHECK(nv3_3d_owner_revoke(&win_owner) == 0 && nv3_3d_owner_restore2d(&win_owner) == 0 &&
                  nv3_3d_owner_close(&win_owner) == 0);
            kernel.windowed = 0;
        }
        kernel.open = 0;
        ++kernel.closes;
        return 0;
    case CIUKI_DRM_CONTROL:
        if (!kernel.open || a->token != kernel.token || a->generation != kernel.generation || a->context != 1)
            return -13;
        if (kernel.force_submit_error) return kernel.force_submit_error;
        if (a->resource == CIUKI_RIVA_CMD_IDLE) { assert(!a->bytes); ++idle_calls; return 0; }
        assert(a->resource == CIUKI_RIVA_CMD_SUBMIT && a->bytes && !(a->bytes % 8u) && a->bytes / 8u <= CIUKI_RIVA_MAX_PAIRS);
        if (kernel.windowed) {
            /* display_drawable_drm_control: the boxes of this moment, then the request; nv3_3d_drm.c drm_control: every
             * windowed request that wrote (or may have) ends by handing the 2D objects back */
            int e = win_clip();
            if (e) return e;
            e = nv3_3d_owner_submit(&win_owner, kernel.token, kernel.owner_generation, data, a->bytes / 8u);
            if (e == 0) { ++accepted_streams; accepted_pairs += a->bytes / 8u; }
            else if (e == -EINVAL) ++rejected_streams;
            if (e && getenv("UTAH_DUMP")) {
                const struct nv3_3d_pair *q = data;
                fprintf(stderr, "windowed stream of %u pairs refused with %d\n", a->bytes / 8u, e);
                for (unsigned i = 0; i < a->bytes / 8u && i < 40; ++i) fprintf(stderr, "  %04x %08x\n", q[i].offset, q[i].value);
            }
            if (e != -EINVAL && e != -EFAULT) {
                int h = nv3_3d_owner_handback2d(&win_owner, kernel.token, kernel.owner_generation);
                if (!e) e = h;
            }
            return e;
        }
        return submit(0, data, a->bytes / 8u);
    case CIUKI_DRM_PRESENT_WINDOW:
        /* display_drawable_drm_control -> nv3_3d_drm.c riva_present_window: the boxes, the kernel-composed copy of the
         * back plane (source = box - the window's origin), the 2D objects back */
        if (!kernel.open || !kernel.windowed || a->token != kernel.token || a->generation != kernel.generation ||
            a->context != 1)
            return -13;
        if ((a->resource != CIUKI_DRM_FRONT && a->resource != CIUKI_DRM_BACK) || a->bytes) return -EINVAL;
        {
            int e = win_clip(), h;
            if (!e) e = nv3_3d_owner_present_window(&win_owner, kernel.token, kernel.owner_generation,
                                                    (const int32_t (*)[4])kernel.win.box, kernel.win.count,
                                                    kernel.win.x, kernel.win.y);
            h = nv3_3d_owner_handback2d(&win_owner, kernel.token, kernel.owner_generation);
            if (!e) e = h;
            if (e) return e;
            ++kernel.present_windows;
            a->levels = kernel.win.count;
            a->ordinal_lo = kernel.win.stamp;
            a->width = kernel.win.width;
            a->height = kernel.win.height;
            return 0;
        }
    case CIUKI_DRM_UPLOAD:
    case CIUKI_DRM_READ:
        if (!kernel.open || a->context != 1) return -13;
        /* a windowed session never transfers the screen plane (the desktop's pixels) */
        if (kernel.windowed && a->format == CIUKI_DRM_FRONT) { ++kernel.front_transfer_refusals; return -EPERM; }
        base = plane_base(a->format, &bytes);
        if (!bytes || a->resource > bytes || a->bytes > bytes - a->resource || a->bytes > CIUKI_RIVA_TRANSFER_BYTES) return -22;
        if (a->kind == CIUKI_DRM_UPLOAD) { memcpy(vram + base + a->resource, data, a->bytes); ++kernel.uploads; }
        else { memcpy(data, vram + base + a->resource, a->bytes); ++kernel.reads; }
        return 0;
    }
    return -25;
}

#endif
