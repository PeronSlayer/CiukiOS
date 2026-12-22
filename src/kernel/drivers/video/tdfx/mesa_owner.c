/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): shared DRM dispatcher registration of the tdfx Mesa port
 * (docs/validation/fx-mesatdfx.md). Each client gets the command-FIFO
 * verifier (mesa_drm.c) over a private layout in the owner's exclusive VRAM
 * heap; the owner's command FIFO replays only verified packets. The Linux
 * tdfx module (mesa_linux.c) decides which PCI devices are admitted. */
#include "mesa_owner.h"
#include "mesa_transport.h"
#include "../drm/drm.h"
#include "../render3d.h"
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include <ciuki/kernel.h>

struct client {
    struct render3d_service *service;
    struct tdfx_mesa_owner *owner;
    struct tdfx_mesa_config config;
    struct tdfx_mesa *verifier;
    bool started, aa_configured;
};
static void *allocate(void *ctx, size_t n) { struct client *c = ctx; return c->service->host.alloc(c->service->host.ctx, n); }
static void deallocate(void *ctx, void *p) { struct client *c = ctx; c->service->host.free(c->service->host.ctx, p); }
static void quarantine(struct client *c)
{
    c->owner->ready = 0;
    if (c->owner->lost) c->owner->lost(c->owner->ctx);
    c->service->admission = false;
    c->service->quarantined = true;
}
/* -13: the lease or generation is no longer the client's; -16: the
 * presenter refused the owner's 3D section (mode change, busy). Neither
 * touched the device, so neither ends the service (mesa_platform.c lend). */
static bool refusal(int e) { return e == -13 || e == -16; }
static int live(const struct client *c)
{
    return c->owner->ready && c->owner->generation == c->service->generation ? 0 : -13;
}
#include "mesa_sli.h"
static int submit(void *ctx, const uint32_t *w, uint32_t n)
{
    struct client *c = ctx;
    int e = live(c);
    c->started = true;
    if (!e) e = sli_active(c) ? sli_submit_client(c, w, n) : c->owner->submit(c->owner->ctx, &c->config, w, n);
    if (e && !refusal(e)) quarantine(c);
    return e;
}
static int idle(void *ctx) { return live(ctx); }

static uint32_t page_up(uint32_t n) { return (n + 4095u) & ~4095u; }
int tdfx_mesa_layout(uint16_t device, uint32_t width, uint32_t height, uint32_t color_bits, uint32_t depth_bits,
                     uint32_t heap_first, uint32_t heap_end, struct tdfx_mesa_config *out)
{
    bool napalm = tdfx_mesa_napalm(device);
    if (!width || !height || width > 2048u || height > 2048u || heap_first >= heap_end ||
        !((color_bits == 16 && depth_bits == 16) || (color_bits == 32 && depth_bits == 24 && napalm)))
        return -95;
    uint32_t cpp = color_bits / 8u;
    struct tdfx_mesa_config c = {.device = device, .width = width, .height = height, .color_bits = color_bits,
                                 .depth_bits = depth_bits};
    c.fifo = page_up(heap_first);
    c.front = c.fifo + CM_TDFX_FIFO_BYTES + 4096u;
    c.color_pitch = (width * cpp + 31u) & ~31u;
    uint32_t front_end = page_up(c.front + c.color_pitch * height) + 4096u;
    c.tile_stride = (width * cpp + 127u) >> 7;
    uint32_t tile_rows = (height + 31u) >> 5, lfb_stride = 1024u;
    while (lfb_stride < 16384u && lfb_stride < c.tile_stride * 128u) lfb_stride <<= 1;
    c.buffer_bytes = c.tile_stride * tile_rows * 4096u;
    uint64_t view = 2ull * tile_rows * 32u * lfb_stride, tail = view > 2ull * c.buffer_bytes ? view : 2ull * c.buffer_bytes;
    if (tail >= heap_end || (heap_end & ~4095u) - tail < (uint64_t)front_end + 4096u + 1024u * 1024u) return -12;
    c.back = (uint32_t)(((heap_end & ~4095u) - tail) & ~4095ull);
    c.depth = c.back + c.buffer_bytes;
    c.texture = front_end;
    c.texture_bytes = (c.back - 4096u - c.texture) & ~4095u;
    if (c.texture_bytes < 1024u * 1024u) return -12;
    *out = c;
    return 0;
}

static int open_device(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i,
                       void **out)
{
    struct tdfx_mesa_owner *o = s->device ? tdfx3d_mesa_owner(s->device) : 0;
    if (!o || !o->ready || o->generation != s->generation || !o->submit || !o->memory ||
        !tdfx_linux_device(0x121a, o->device) || (s->heap_first & 4095u)) return -95;
    struct tdfx_mesa_config c;
    int e = tdfx_mesa_layout(o->device, a->width, a->height, a->format, a->levels, s->heap_first, s->heap_end, &c);
    if (e) return e;
    c.samples = c.samples_per_chip = 1;
    c.sli_count = o->chips > 1 ? o->chips : 1;
    *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = CM_TDFX_DRIVER, .chipset = o->device,
        .generation = s->generation, .width = c.width, .height = c.height, .color_bits = c.color_bits,
        .depth_bits = c.depth_bits, .heap_first = s->heap_first, .heap_bytes = s->heap_end - s->heap_first,
        .front = c.front, .back = c.back, .depth = c.depth, .color_pitch = c.color_pitch,
        .depth_pitch = c.tile_stride * 128u, .texture = c.texture, .texture_bytes = c.texture_bytes,
        .aperture_pitch = c.width * 4u};
    *out = 0;
    if (a->kind == CIUKI_DRM_QUERY) return 0;
    e = s->backend->reserve ? s->backend->reserve(s->device) : 0;
    if (e) return e;
    o = tdfx3d_mesa_owner(s->device);
    if (!o || !o->ready) {
        if (s->backend->unreserve) s->backend->unreserve(s->device);
        return -19;
    }
    struct client *k = s->host.alloc(s->host.ctx, sizeof(*k));
    if (!k) { if (s->backend->unreserve) s->backend->unreserve(s->device); return -12; }
    *k = (struct client){.service = s, .owner = o, .config = c};
    struct tdfx_mesa_host h = {.ctx = k, .alloc = allocate, .free = deallocate, .submit = submit, .idle = idle};
    k->verifier = tdfx_mesa_create(&h, &c);
    if (!k->verifier) {
        s->host.free(s->host.ctx, k);
        if (s->backend->unreserve) s->backend->unreserve(s->device);
        return -12;
    }
    *out = k;
    return 0;
}
static int close_device(void *ctx)
{
    struct client *c = ctx;
    if (!c) return 0;
    if (c->service->busy || c->service->queued) return -16;
    struct render3d_service *s = c->service;
    tdfx_mesa_destroy(c->verifier);
    s->host.free(s->host.ctx, c);
    if (s->backend->unreserve) s->backend->unreserve(s->device);
    return 0;
}
static int configure_aa(struct client *c, struct cm_tdfx_aa *a)
{
    if (a->version != 1 || a->force_old > 1 || a->legacy_offsets > 1) return -22;
    if (a->jitter.present >> CM_TDFX_JITTER_COUNT) return -22;
    for (unsigned i = 0; i < CM_TDFX_JITTER_COUNT; i++)
        if (a->jitter.value[i] > 127u || (!(a->jitter.present & (1u << i)) && a->jitter.value[i])) return -22;
    if (c->started || c->aa_configured) return -16;
    if (!tdfx_mesa_napalm(c->config.device) || !c->owner->aa_plan || !c->owner->resolve ||
        !c->owner->sli_enter || !c->owner->sli_leave || !c->owner->sli_submit || !c->owner->chip_memory) return -95;
    struct tdfx_napalm_aa_request request = {.chips = sli_chips(c), .samples = a->samples,
        .force_old = a->force_old, .legacy_offsets = a->legacy_offsets,
        .ctx = &a->jitter, .jitter = cm_tdfx_jitter_get};
    struct tdfx_napalm_aa_plan plan;
    int e = c->owner->aa_plan(&request, &plan);
    if (e) return e;
    /* Check actual masks before changing storage. No silent sample
     * reduction, including the corrected four-chip forceOldAA path. */
    for (unsigned y = 0; y < 256; y++) {
        unsigned samples = 0;
        for (unsigned chip = 0; chip < request.chips; chip++)
            if ((y & (plan.sli[chip]&255u)) == ((plan.sli[chip] >> 8)&255u)) samples += plan.samples_per_chip;
        if (samples != request.samples) return -95;
    }
    struct tdfx_mesa_config k = c->config;
    k.samples = request.samples; k.sli_count = plan.sli_count; k.samples_per_chip = plan.samples_per_chip;
    k.force_old = request.force_old; k.legacy_offsets = request.legacy_offsets;
    k.jitter = a->jitter;
    if (plan.secondary) {
        uint32_t front = page_up(k.color_pitch*k.height), tiled = k.buffer_bytes;
        uint64_t needed = (uint64_t)front + 2ull*tiled + 3u*4096u;
        if (needed + 1024u*1024u > k.texture_bytes) return -12;
        k.texture_bytes -= (uint32_t)needed;
        k.second_front = k.texture+k.texture_bytes+4096u;
        k.second_back = k.second_front+front+4096u;
        k.second_depth = k.second_back+tiled+4096u;
    }
    struct tdfx_mesa_host h = {.ctx = c, .alloc = allocate, .free = deallocate, .submit = submit, .idle = idle};
    struct tdfx_mesa *verifier = tdfx_mesa_create(&h, &k);
    if (!verifier) return -12;
    tdfx_mesa_destroy(c->verifier);
    c->verifier = verifier; c->config = k; c->aa_configured = true;
    *a = (struct cm_tdfx_aa){.version = 1, .samples = k.samples, .force_old = k.force_old,
        .legacy_offsets = k.legacy_offsets, .texture_bytes = k.texture_bytes,
        .front = k.second_front, .back = k.second_back, .depth = k.second_depth, .jitter = k.jitter};
    return 0;
}
static int control(void *ctx, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct client *c = ctx;
    if (a->format) return -22;
    int e = live(c);
    if (!e && a->resource == CM_TDFX_TOPOLOGY) {
        if (!data || bytes != sizeof(struct cm_tdfx_topology)) return -22;
        *(struct cm_tdfx_topology *)data = (struct cm_tdfx_topology){1, sli_chips(c), 1, c->config.samples};
        return 0;
    }
    if (!e && a->resource == CM_TDFX_CONFIGURE_AA) {
        if (!data || bytes != sizeof(struct cm_tdfx_aa)) return -22;
        return configure_aa(c, data);
    }
    return e ? e : tdfx_mesa_control(c->verifier, a->resource, data, bytes);
}
/* Packed rows of one attachment (device.c spans: width * bytes per pixel)
 * to and from VRAM: the front buffer is linear, back and aux are tiled. */
static int transfer(void *ctx, uint32_t plane, uint32_t at, void *data, uint32_t bytes, bool write)
{
    struct client *c = ctx;
    const struct tdfx_mesa_config *k = &c->config;
    if (plane < CIUKI_DRM_FRONT || plane > CIUKI_DRM_DEPTH || !bytes) return -22;
    uint32_t bpp = plane == CIUKI_DRM_DEPTH ? (k->depth_bits == 16 ? 2u : 4u) : k->color_bits / 8u;
    uint32_t row = k->width * bpp;
    if (at % row || bytes % row || at / row > k->height || bytes / row > k->height - at / row) return -22;
    int e = live(c);
    if (e) return e;
    c->started = true;
    if (!write && plane != CIUKI_DRM_DEPTH && k->samples > 1) {
        size_t pixels = (size_t)k->width*(bytes/row);
        uint16_t *components = allocate(c, pixels*8u);
        if (!components) return -12;
        e = c->owner->resolve(c->owner->ctx, k, plane, 0, at/row, k->width, bytes/row,
            components, pixels*8u, data, row);
        deallocate(c, components);
        if (e && !refusal(e)) quarantine(c);
        return e;
    }
    unsigned char *p = data;
    for (uint32_t y = at / row, end = (at + bytes) / row; y < end; y++, p += row) {
        if (sli_active(c)) e = sli_row(c, plane != CIUKI_DRM_FRONT,
            plane == CIUKI_DRM_FRONT ? k->front : plane == CIUKI_DRM_BACK ? k->back : k->depth, 0, y, p, row, write);
        else if (plane == CIUKI_DRM_FRONT) e = c->owner->memory(c->owner->ctx, k->front + y * k->color_pitch, p, row, write);
        else {
            uint32_t base = plane == CIUKI_DRM_BACK ? k->back : k->depth;
            for (uint32_t x = 0; !e && x < row; x += 128u - (x & 127u)) {
                uint32_t n = 128u - (x & 127u);
                if (n > row - x) n = row - x;
                e = c->owner->memory(c->owner->ctx, tdfx_tile_address(base, k->tile_stride, x, y), p + x, n, write);
            }
        }
        if (e) { if (!refusal(e)) quarantine(c); return e; }
    }
    return 0;
}
/* fx-gpuhist round 24 (lead decision 4): the kernel's 2D screen-to-screen
 * blit of one client plane onto the leased desktop, one copy per rectangle
 * (rect[i] = {sx, sy in the plane, dx, dy on the desktop, width, height}).
 * The register form is Glide3x h5 gglide.c grDRIBufferSwap's per-cliprect
 * swap under DRI (srcBaseAddr/srcFormat once, then for each cliprect one
 * packet-4 2D group srcXY, dstSize, dstXY, command = ROP 0xCC |
 * SST_2D_SCRNTOSCRNBLIT | SST_2D_GO, 13-bit fields), the copy xf86-video-tdfx
 * 1.5.0 tdfx_accel.c TDFXSubsequentScreenToScreenCopy programs. Glide's
 * DRI back buffer is screen-sized, so its source equals the destination;
 * a CiukiOS client plane has the window's size, so the source is the
 * box's offset in the window (drm_window_rects). The destination context
 * (clip0, dstBaseAddr, dstFormat) is set first; the transport restores
 * every 2D register the DDX keeps (mesa_transport.c). The whole-surface
 * present is the single rectangle at 0,0 clipped to the client's size. */
static int blit_rects(struct client *c, uint32_t clip_w, uint32_t clip_h, uint32_t src, uint32_t src_format,
                      const uint32_t (*rect)[6], unsigned count)
{
    uint32_t words[9u + 5u * R3D_WINDOW_BOXES], n = 0;
    uint32_t format = c->config.color_bits == 32 ? 5u : 3u;
    if (count > R3D_WINDOW_BOXES) return -22;
    /* packet 1, 2D, increment: clip0min, clip0max, dstBaseAddr, dstFormat */
    words[n++] = 1u | (0x02u << 3) | (1u << 14) | (1u << 15) | (4u << 16);
    words[n++] = 0; words[n++] = clip_w | (clip_h << 16);
    words[n++] = c->owner->scanout; words[n++] = c->owner->scanout_pitch | (format << 16);
    words[n++] = 1u | (0x0du << 3) | (1u << 14) | (1u << 16); words[n++] = src;          /* srcBaseAddr */
    words[n++] = 1u | (0x15u << 3) | (1u << 14) | (1u << 16); words[n++] = src_format;   /* srcFormat */
    for (unsigned i = 0; i < count; i++) {
        const uint32_t *r = rect[i];
        /* packet 4, 2D, base srcXY (0x17), mask srcXY | dstSize | dstXY | command */
        words[n++] = 4u | (0x17u << 3) | (1u << 14) | (0x39u << 15);
        words[n++] = (r[0] & 0x1fffu) | ((r[1] & 0x1fffu) << 16);
        words[n++] = (r[4] & 0x1fffu) | ((r[5] & 0x1fffu) << 16);
        words[n++] = (r[2] & 0x1fffu) | ((r[3] & 0x1fffu) << 16);
        words[n++] = (0xccu << 24) | (1u << 8) | 1u;
    }
    /* No rectangle: the destination context alone, drained through the
     * FIFO with the transport's NOPs (TDFXSyncFifo), is the idle proof. */
    int e = c->owner->submit(c->owner->ctx, &c->config, words, n);
    if (e && !refusal(e)) quarantine(c);
    return e;
}
/* fx-gpuhist round 26 (lead decision 2): the 2D engine's screen-to-screen blit cannot convert 16-bit layouts, so a
 * frame of the other layout than the desktop's is read by the CPU and converted onto the desktop (drm.h
 * drm_convert_copy) instead of blitted. The owner's CPU view of its VRAM is its linear copy accessor (memory(), the
 * one transfer() reads planes with, which takes the presenter section and refuses a busy FIFO); a frame is copied
 * out in as few calls as the layout allows: the linear front buffer in spans of its pitch-spaced rows, Glide's
 * tiled back buffer (tdfx_tile_address: 128 bytes x 32 rows per 4096-byte tile, a tile row contiguous) one tile row
 * at a time and untiled in RAM, then drm_convert_copy reads that copy once and writes the desktop once; the desktop
 * is never read. The wait for the engine is the existing idle proof: the destination context drained through the
 * FIFO's NOPs (blit_rects with no box, as the no-box window present; xf86-video-tdfx 1.5.0 tdfx_accel.c
 * TDFXSync, line 335: a 2D NOP, then the idle wait) before the first byte is read, the tdfx counterpart of the X
 * server's sync before CPU access (xorg-server 1.7.7 exa/exa.c ExaDoPrepareAccess -> exaWaitSync). A stalled engine quarantines as
 * the engine copy's would (blit_rects); a refusal of the lease, an allocation failure or a refused rectangle touches
 * nothing and fails that request alone. */
#define STAGE_SPAN 65536u
static int stage_rows(struct client *c, uint32_t plane, uint32_t y0, uint32_t y1, uint8_t *out, uint32_t pitch)
{
    const struct tdfx_mesa_config *k = &c->config;
    int e = 0;
    if (plane == CIUKI_DRM_FRONT) {
        /* the rows y0..y1 are pitch apart: one span, read in chunks */
        uint32_t total = (y1 - y0 - 1u) * k->color_pitch + k->width * 2u;
        for (uint32_t at = 0; !e && at < total;) {
            uint32_t n = total - at < STAGE_SPAN ? total - at : STAGE_SPAN;
            e = c->owner->memory(c->owner->ctx, k->front + y0 * k->color_pitch + at, out + at, n, 0);
            at += n;
        }
        return e;
    }
    uint8_t *tile_row = allocate(c, (size_t)k->tile_stride * 4096u);
    if (!tile_row) return -12;
    for (uint32_t ty = y0 >> 5; !e && ty <= (y1 - 1u) >> 5; ty++) {
        uint32_t bytes = k->tile_stride * 4096u, base = tdfx_tile_address(k->back, k->tile_stride, 0, ty << 5);
        for (uint32_t at = 0; !e && at < bytes;) {
            uint32_t n = bytes - at < STAGE_SPAN ? bytes - at : STAGE_SPAN;
            e = c->owner->memory(c->owner->ctx, base + at, tile_row + at, n, 0);
            at += n;
        }
        for (uint32_t y = ty << 5; !e && y < (ty + 1u) << 5; y++) {
            if (y < y0 || y >= y1) continue;
            for (uint32_t x = 0; x < k->width * 2u; x += 128u - (x & 127u)) {
                uint32_t n = 128u - (x & 127u);
                if (n > k->width * 2u - x) n = k->width * 2u - x;
                memcpy(out + (y - y0) * pitch + x, tile_row + (x >> 7) * 4096u + (y & 31u) * 128u + (x & 127u), n);
            }
        }
    }
    deallocate(c, tile_row);
    return e;
}
static int convert_rects(struct client *c, const struct fb_device *fb, unsigned mode, uint32_t plane,
                         uint32_t src_format, const uint32_t (*rect)[6], unsigned count)
{
    const struct tdfx_mesa_config *k = &c->config;
    uint32_t y0 = UINT32_MAX, y1 = 0, pitch = plane == CIUKI_DRM_FRONT ? k->color_pitch : k->width * 2u;
    uint32_t moved[R3D_WINDOW_BOXES][6];
    if (!count || count > R3D_WINDOW_BOXES) return -22;
    for (unsigned i = 0; i < count; i++) {
        if (rect[i][1] < y0) y0 = rect[i][1];
        if (rect[i][1] + rect[i][5] > y1) y1 = rect[i][1] + rect[i][5];
    }
    if (y1 > k->height) return -22;
    /* the engine is idle before the CPU reads (an engine that does not drain quarantines inside blit_rects) */
    int e = blit_rects(c, fb->width, fb->height, plane == CIUKI_DRM_BACK ? k->back | (1u << 31) : k->front, src_format,
                       rect, 0);
    if (e) return e;
    size_t bytes = (size_t)(y1 - y0 - 1u) * pitch + k->width * 2u;
    uint8_t *stage = allocate(c, bytes);
    if (!stage) return -12;
    e = stage_rows(c, plane, y0, y1, stage, pitch);
    if (e) { if (!refusal(e) && e != -22) quarantine(c); }
    else {
        for (unsigned i = 0; i < count; i++) {
            memcpy(moved[i], rect[i], sizeof(moved[i]));
            moved[i][1] -= y0;
        }
        e = drm_convert_copy(fb, stage, pitch, bytes, moved, count, mode);
    }
    deallocate(c, stage);
    return e;
}
static int sli_present_rects(struct client *c, const struct fb_device *fb, uint32_t plane,
                             const uint32_t (*rect)[6], unsigned count)
{
    if (!fb->mapped || fb->windowed || !c->owner->resolve) return -95;
    unsigned cpp = c->config.color_bits/8u;
    if (fb->pitch < (uint64_t)fb->width*cpp || (uint64_t)fb->pitch*fb->height > fb->size) return -22;
    for (unsigned i = 0; i < count; i++) {
        const uint32_t *r = rect[i];
        if (!r[4] || !r[5] || r[0] > c->config.width || r[4] > c->config.width-r[0] ||
            r[1] > c->config.height || r[5] > c->config.height-r[1] ||
            r[2] > fb->width || r[4] > fb->width-r[2] || r[3] > fb->height || r[5] > fb->height-r[3]) return -22;
    }
    if (!count) {
        uint8_t byte;
        return c->owner->chip_memory(c->owner->ctx, 0, c->config.front, &byte, 1, 0);
    }
    unsigned conversion = cpp == 2 ? drm_frame_conversion(fb, false) : 0;
    for (unsigned i = 0; i < count; i++) {
        const uint32_t *r = rect[i];
        size_t pixels = (size_t)r[4]*r[5];
        uint16_t *components = allocate(c, pixels*8u);
        uint8_t *stage = allocate(c, pixels*cpp);
        if (!components || !stage) {
            if (components) deallocate(c, components);
            if (stage) deallocate(c, stage);
            return -12;
        }
        int e = c->owner->resolve(c->owner->ctx, &c->config, plane, r[0], r[1], r[4], r[5],
                                  components, pixels*8u, stage, r[4]*cpp);
        if (!e && conversion) {
            const uint32_t moved[1][6] = {{0, 0, r[2], r[3], r[4], r[5]}};
            e = drm_convert_copy(fb, stage, r[4]*cpp, pixels*cpp, moved, 1, conversion);
        } else if (!e) for (uint32_t y = 0; y < r[5]; y++)
            memcpy(fb->mapped+(r[3]+y)*fb->pitch+r[2]*cpp, stage+(size_t)y*r[4]*cpp, r[4]*cpp);
        deallocate(c, stage); deallocate(c, components);
        if (e) { if (!refusal(e)) quarantine(c); return e; }
    }
    return 0;
}
/* The swap already copied the back buffer to the client's front buffer
 * (grDRIBufferSwap); PRESENT copies that front buffer to the leased desktop
 * with the same 2D screen-to-screen blit, generated by the kernel. */
static int present(void *ctx, const struct fb_device *fb)
{
    struct client *c = ctx;
    const struct tdfx_mesa_config *k = &c->config;
    int e = live(c);
    if (e) return e;
    if (!fb || fb->generation != c->owner->generation || fb->bpp != k->color_bits || fb->width < k->width ||
        fb->height < k->height || !c->owner->scanout_pitch) return -13;
    const uint32_t rect[1][6] = {{0, 0, 0, 0, k->width, k->height}};
    if (sli_active(c)) return sli_present_rects(c, fb, CIUKI_DRM_FRONT, rect, 1);
    unsigned mode = k->color_bits == 16 ? drm_frame_conversion(fb, false) : DRM_CONVERT_NONE;
    if (mode) return convert_rects(c, fb, mode, CIUKI_DRM_FRONT, k->color_pitch | (3u << 16), rect, 1);
    return blit_rects(c, k->width, k->height, k->front, k->color_pitch | ((k->color_bits == 32 ? 5u : 3u) << 16), rect, 1);
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window, boxes placed and clipped by
 * core/display_drawable.c): the named private plane copied into the
 * window's visible boxes on the desktop, clip0 the screen. FRONT is the
 * linear front buffer the client's swap filled; BACK is Glide's tiled back
 * buffer, the source grDRIBufferSwap names (srcBaseAddr | BIT(31) tiled,
 * srcFormat = stride in tiles | (cpp + 1) << 16). The colour depth must be
 * the desktop's. A refusal (-EINVAL, -EACCES) happens before the FIFO is
 * lent and touches nothing; a failed submission quarantines as present. */
static int present_window(void *ctx, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    struct client *c = ctx;
    const struct tdfx_mesa_config *k = &c->config;
    if (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK) return -22;
    if (!fb || drm_window_boxes_check(w, fb, k->width, k->height)) return -22;
    int e = live(c);
    if (e) return e;
    if (fb->generation != c->owner->generation || fb->bpp != k->color_bits || !c->owner->scanout_pitch ||
        fb->width > 0xfffu || fb->height > 0xfffu) return -13;
    uint32_t format = k->color_bits == 32 ? 5u : 3u;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    unsigned count = drm_window_rects(w, rect);
    if (sli_active(c)) return sli_present_rects(c, fb, plane, rect, count);
    unsigned mode = k->color_bits == 16 ? drm_frame_conversion(fb, false) : DRM_CONVERT_NONE;
    if (mode && count)   /* fx-gpuhist round 26: the conversion is the copy (no box: the idle proof below) */
        return convert_rects(c, fb, mode, plane, plane == CIUKI_DRM_BACK ? k->tile_stride | (format << 16) :
                                                  k->color_pitch | (format << 16), rect, count);
    if (plane == CIUKI_DRM_BACK)
        return blit_rects(c, fb->width, fb->height, k->back | (1u << 31), k->tile_stride | (format << 16), rect, count);
    return blit_rects(c, fb->width, fb->height, k->front, k->color_pitch | (format << 16), rect, count);
}
const struct drm_driver tdfx_mesa_drm_driver = {.id = CM_TDFX_DRIVER, .open = open_device, .close = close_device,
    .control = control, .transfer = transfer, .present = present, .present_window = present_window};
