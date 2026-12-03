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

struct client {
    struct render3d_service *service;
    struct tdfx_mesa_owner *owner;
    struct tdfx_mesa_config config;
    struct tdfx_mesa *verifier;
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
static int submit(void *ctx, const uint32_t *w, uint32_t n)
{
    struct client *c = ctx;
    int e = live(c);
    if (!e) e = c->owner->submit(c->owner->ctx, &c->config, w, n);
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
static int control(void *ctx, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct client *c = ctx;
    if (a->format) return -22;
    int e = live(c);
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
    unsigned char *p = data;
    for (uint32_t y = at / row, end = (at + bytes) / row; y < end; y++, p += row) {
        if (plane == CIUKI_DRM_FRONT) e = c->owner->memory(c->owner->ctx, k->front + y * k->color_pitch, p, row, write);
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
    uint32_t format = k->color_bits == 32 ? 5u : 3u;
    const uint32_t blit[] = {
        /* packet 1, 2D, increment: clip0min, clip0max, dstBaseAddr, dstFormat */
        1u | (0x02u << 3) | (1u << 14) | (1u << 15) | (4u << 16), 0, k->width | (k->height << 16),
        c->owner->scanout, c->owner->scanout_pitch | (format << 16),
        1u | (0x0du << 3) | (1u << 14) | (1u << 16), k->front,                         /* srcBaseAddr */
        1u | (0x15u << 3) | (1u << 14) | (1u << 16), k->color_pitch | (format << 16),  /* srcFormat */
        1u | (0x17u << 3) | (1u << 14) | (1u << 16), 0,                                /* srcXY */
        1u | (0x1au << 3) | (1u << 14) | (1u << 15) | (3u << 16),                      /* dstSize, dstXY, command */
        k->width | (k->height << 16), 0, (0xccu << 24) | (1u << 8) | 1u,
    };
    e = c->owner->submit(c->owner->ctx, k, blit, sizeof(blit) / sizeof(*blit));
    if (e && !refusal(e)) quarantine(c);
    return e;
}
const struct drm_driver tdfx_mesa_drm_driver = {CM_TDFX_DRIVER, open_device, close_device, control, transfer,
                                                present, 0, 0,NULL /* fx-glwindow present_window */,NULL /* fx-q3cpu control_ref */,NULL /* fx-q3cpu round 5 control_out */,NULL /* fx-legacydrm wait_vblank */, NULL /* fx-legacydrm round 5 ages */};
