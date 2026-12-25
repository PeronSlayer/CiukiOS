/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 24 (lead decision 4): the nouveau classic (NV04-NV2x)
 * owner's window present on the GPU model. The real nv2d/mesa_owner.c
 * present_window admits the boxes (drm.c drm_window_boxes_check), translates
 * them (drm_window_rects) and calls the Linux v3.3 nouveau port's
 * nv_mesa_present_window, which submits one NV04 IMAGE_BLIT per box on the
 * display server's channel through the original GEM_PUSHBUF (the X server's
 * DRI2 copy region: xf86-video-nouveau 1.0.1 nouveau_dri2_copy_region ->
 * EXA NV04EXACopy per clip box) and waits for the scanout's fence with the
 * original GEM_CPU_PREP. nouveau_gpu_model.h executes the blits in its VRAM;
 * every screen pixel is compared. Built against the port library of
 * tests/host/test_nouveau_port.py (host_build). */
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include "nouveau_gpu_model.h"
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/nv2d/mesa_owner.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "drm.h"   /* Linux v3.3 include/drm: struct drm_gem_open/close */
#include "sdk/mesa/drivers/nouveau/wire.h"
#include "src/kernel/drivers/video/nv2d/mesa/nv_mesa.h"

#define SCREEN_W 1024u
#define SCREEN_H 768u
#define PLANE_W 640u
#define PLANE_H 480u
#define HEAP_FIRST (4u << 20)
static struct nvgm gpu;
static void *cookie;
static unsigned cpp = 4, begins, ends, quarantines;
static int hung;
static void *t_alloc(void *c, size_t n) { (void)c; return malloc(n); }
static void t_free(void *c, void *p) { (void)c; free(p); }
static uint32_t t_read(void *c, uint32_t o) { (void)c; return nvgm_read(&gpu, o); }
/* A hung engine: the channels' DMA_PUT writes never reach the model (nothing
 * new executes, the copy's fence never signals). */
static void t_write(void *c, uint32_t o, uint32_t v)
{
    (void)c;
    if (hung && o >= 0x800000u && o < 0x800000u + NVGM_CHANNELS * 0x10000u && (o & 0xfffcu) == 0x40u) return;
    nvgm_write(&gpu, o, v);
}
static uint8_t t_read8(void *c, uint32_t o) { (void)c; return nvgm_read8(&gpu, o); }
static void t_write8(void *c, uint32_t o, uint8_t v) { (void)c; nvgm_write8(&gpu, o, v); }
static uint64_t t_now(void *c) { (void)c; return gpu.now_ns; }
static void t_delay(void *c, unsigned us) { (void)c; gpu.now_ns += (uint64_t)us * 1000u; }
static void *t_dma_alloc(void *c, uint32_t *bus) { (void)c; return nvgm_page_alloc(&gpu, bus); }
static void t_dma_free(void *c, void *p, uint32_t bus) { (void)c; nvgm_page_free(&gpu, p, bus); }
static void t_step(void *c) { (void)c; gpu.now_ns += hung ? 1000000u : 1000u; nvgm_pump(&gpu); }
static void *t_cpu_reserve(void *ctx, uint32_t bytes)
{ (void)ctx; return nvgm_cpu_reserve(&gpu, bytes); }
static int t_cpu_bind(void *ctx, void *view, const uint32_t *frames, uint32_t count, int iomem)
{ (void)ctx; return nvgm_cpu_bind(&gpu, view, frames, count, iomem); }
static void t_cpu_release(void *ctx, void *view, uint32_t bytes)
{ (void)ctx; nvgm_cpu_release(&gpu, view, bytes); }
static const struct nv_mesa_io io = {
    .cpu_reserve = t_cpu_reserve, .cpu_bind = t_cpu_bind, .cpu_release = t_cpu_release,.alloc = t_alloc, .free = t_free, .read = t_read, .write = t_write,
    .read8 = t_read8, .write8 = t_write8, .now_ns = t_now, .delay_us = t_delay, .dma_alloc = t_dma_alloc,
    .dma_free = t_dma_free, .step = t_step};
/* The nv2d owner (mesa_platform.c begin on hardware): the leased scanout at 0 with the desktop's pitch, the heap above it. */
static int begin(void *ctx, struct nv_mesa_config *c)
{
    (void)ctx; begins++;
    c->bar0 = 0xd0000000u; c->bar1 = NVGM_BAR1; c->bar1_bytes = c->vram_bytes = 32u << 20; c->irq = 11;
    c->mmio_cookie = (uintptr_t)cookie; c->heap = gpu.vram + HEAP_FIRST; c->heap_first = HEAP_FIRST;
    c->heap_bytes = 27u << 20; c->ram_budget = 32u << 20; c->scanout_offset = 0; c->scanout_pitch = SCREEN_W * cpp;
    return 0;
}
/* fx-nvvieux (HEAD): a lost port is retained for the boot (device.c quarantined_nv), so its close ends lost;
 * only the final hung-engine case expects that. */
static int expect_lost;
static int end(void *ctx, int lost) { (void)ctx; ends++; assert(!lost || expect_lost); return 0; }
static struct nv_mesa_owner owner = {.io = &io, .pci_device = 0x0110, .ready = 1, .generation = 12, .begin = begin, .end = end};
static void backend_quarantine(void *device) { (void)device; quarantines++; }
static void *allocate(void *ctx, size_t n) { (void)ctx; return calloc(1, n); }
static void deallocate(void *ctx, void *p) { (void)ctx; free(p); }

/* One wire request through the real drm_driver control (as the client's CONTROL). */
static int wire(void *client, uint32_t command, void *payload, uint32_t bytes)
{
    static uint8_t record[sizeof(struct cm_nouveau_wire) + sizeof(struct cm_nouveau_bo_range) + CM_NOUVEAU_RANGE_BYTES];
    assert(bytes <= sizeof(record) - sizeof(struct cm_nouveau_wire));
    struct cm_nouveau_wire *w = (void *)record;
    *w = (struct cm_nouveau_wire){CM_NOUVEAU_WIRE_VERSION, command, bytes, 0};
    memcpy(w + 1, payload, bytes);
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL, .resource = command, .bytes = sizeof(*w) + bytes};
    int e = nv_mesa_drm_driver.control(client, &a, record, (uint32_t)(sizeof(*w) + bytes));
    memcpy(payload, w + 1, bytes);
    return e;
}
static uint32_t pattern(uint32_t x, uint32_t y, uint32_t salt)
{
    uint32_t v = x * 7u + y * 13u + salt;
    return cpp == 2 ? (v & 0xffffu) : (v * 0x01010101u) | 1u;
}
/* The DRI2 buffer named `name` (front 1, back 2) filled through the client's GEM_OPEN and BO_WRITE. */
static void plane_fill(void *client, uint32_t name, uint32_t salt)
{
    struct drm_gem_open op = {.name = name};
    assert(!wire(client, CM_NOUVEAU_GEM_OPEN, &op, sizeof(op)));
    uint32_t pitch = (PLANE_W * cpp + 63u) & ~63u, rows = CM_NOUVEAU_RANGE_BYTES / pitch;
    static struct { struct cm_nouveau_bo_range r; uint8_t data[CM_NOUVEAU_RANGE_BYTES]; } m;
    for (uint32_t y0 = 0; y0 < PLANE_H; y0 += rows) {
        uint32_t n = PLANE_H - y0 < rows ? PLANE_H - y0 : rows;
        memset(m.data, 0, sizeof(m.data));
        for (uint32_t y = 0; y < n; y++)
            for (uint32_t x = 0; x < PLANE_W; x++) {
                uint32_t v = pattern(x, y0 + y, salt);
                memcpy(m.data + y * pitch + x * cpp, &v, cpp);
            }
        m.r = (struct cm_nouveau_bo_range){op.handle, y0 * pitch, n * pitch, 0};
        assert(!wire(client, CM_NOUVEAU_BO_WRITE, &m, (uint32_t)(sizeof(m.r) + n * pitch)));
    }
    struct drm_gem_close cl = {.handle = op.handle};
    assert(!wire(client, CM_NOUVEAU_GEM_CLOSE, &cl, sizeof(cl)));
}
/* fx-nvvieux (HEAD): the full-screen present (present, present_plane) and, since fx-gpumerge round 2 (lead
 * decision 1), the window present wait for the client's provisional check, CM_NOUVEAU_ADMISSION 0, which the kernel
 * accepts only on its own evidence since the open: the two original channels alone, at least two submissions (here
 * two CM_NOUVEAU_SWAP server copies on the server's channel, back to front) and two buffer reads. The swaps copied the
 * back buffer into the front, so the front gets its own pattern again. */
static void admit(void *client)
{
    struct cm_nouveau_bo_range swap = {CM_NOUVEAU_NAME_BACK, 0, 0, 0};
    for (unsigned i = 0; i < 2; i++) assert(!wire(client, CM_NOUVEAU_SWAP, &swap, sizeof(swap)));
    struct drm_gem_open op = {.name = CM_NOUVEAU_NAME_FRONT};
    assert(!wire(client, CM_NOUVEAU_GEM_OPEN, &op, sizeof(op)));
    static struct { struct cm_nouveau_bo_range r; uint8_t data[256]; } m;
    for (unsigned i = 0; i < 2; i++) {
        m.r = (struct cm_nouveau_bo_range){op.handle, i * 256u, 256u, 0};
        assert(!wire(client, CM_NOUVEAU_BO_READ, &m, sizeof(m)));
    }
    struct drm_gem_close cl = {.handle = op.handle};
    assert(!wire(client, CM_NOUVEAU_GEM_CLOSE, &cl, sizeof(cl)));
    int32_t result = 0;
    assert(!wire(client, CM_NOUVEAU_ADMISSION, &result, sizeof(result)));
    plane_fill(client, CM_NOUVEAU_NAME_FRONT, 1);
}
static const uint32_t BACKGROUND = 0xaaaaaaaau;
/* fx-gpuhist round 26: 1 = the 5:5:5 desktop, the inside holds the converted source (drm_pixel_0565_to_1555). */
static int expect_converted;
static void screen_fill(void) { memset(gpu.vram, 0xaa, SCREEN_W * SCREEN_H * cpp); }
static int inside(const struct render3d_window *w, uint32_t x, uint32_t y)
{
    for (unsigned i = 0; i < w->count; i++)
        if ((int32_t)x >= w->box[i].x1 && (int32_t)x < w->box[i].x2 && (int32_t)y >= w->box[i].y1 && (int32_t)y < w->box[i].y2)
            return 1;
    return 0;
}
static void screen_check(const struct render3d_window *w, uint32_t salt)
{
    uint32_t mask = cpp == 2 ? 0xffffu : 0xffffffffu;
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++) {
            uint32_t v = 0;
            memcpy(&v, gpu.vram + y * SCREEN_W * cpp + x * cpp, cpp);
            uint32_t source = pattern(x - (uint32_t)w->x, y - (uint32_t)w->y, salt);
            if (expect_converted) source = drm_pixel_0565_to_1555((uint16_t)source);
            assert(v == (inside(w, x, y) ? source : (BACKGROUND & mask)));
        }
}
struct session { struct render3d_service service; struct render3d_backend backend; void *client; };
static void session_open(struct session *s, unsigned bits)
{
    cpp = bits / 8u;
    nvgm_init(&gpu, 0x11, 0x0110, 32u << 20);
    memset(s, 0, sizeof(*s));
    s->backend = (struct render3d_backend){.drm = &nv_mesa_drm_driver, .quarantine = backend_quarantine};
    s->service = (struct render3d_service){.host = {.alloc = allocate, .free = deallocate}, .backend = &s->backend,
        .device = &owner, .generation = 12, .heap_first = HEAP_FIRST, .heap_end = 31u << 20, .admission = true};
    owner.ready = 1;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .width = PLANE_W, .height = PLANE_H, .format = bits,
                                        .levels = bits == 32 ? 24 : 16};
    struct ciuki_drm_info info;
    assert(!nv_mesa_drm_driver.open(&s->service, &a, &info, &s->client) && s->client);
    plane_fill(s->client, CM_NOUVEAU_NAME_FRONT, 1);
    plane_fill(s->client, CM_NOUVEAU_NAME_BACK, 5);
    screen_fill();
}
static void session_close(struct session *s)
{
    unsigned before = ends;
    assert(!nv_mesa_drm_driver.close(s->client) && ends == before + 1 && begins == ends);
    nvgm_free(&gpu);
}

int main(void)
{
    setbuf(stdout, NULL);
    cookie = malloc(16u << 20); assert(cookie);   /* an exclusive, never dereferenced range */
    assert(nv_mesa_drm_driver.present_window);
    struct fb_device screen = {.present = true, .width = SCREEN_W, .height = SCREEN_H, .bpp = 32,
                               .pitch = SCREEN_W * 4, .size = SCREEN_W * SCREEN_H * 4, .generation = 12};
    /* A window at 100,50 whose lower right part is covered: two boxes. */
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 420, 530}, {420, 50, 740, 290}}};
    struct session s;

    session_open(&s, 32);
    unsigned blits = gpu.blits, methods = gpu.methods;
    /* Before the provisional check the window present is refused, touching nothing (fx-gpumerge round 2, lead
     * decision 1: as the full-screen present since fx-nvvieux). */
    assert(nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w) == -EACCES);
    assert(nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_BACK, &w) == -EACCES);
    assert(gpu.blits == blits && gpu.methods == methods && !quarantines && !s.service.quarantined);
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H * cpp; i++) assert(gpu.vram[i] == 0xaa);
    admit(s.client);
    screen_fill();
    blits = gpu.blits;
    assert(!nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w));
    assert(gpu.blits == blits + 2 && !gpu.pusher_errors && !gpu.dma_faults && !quarantines && !s.service.quarantined);
    screen_check(&w, 1);
    printf("nouveau window present: NV11 32 bpp, two boxes of a window at 100,50 blitted from the DRI2 front buffer "
           "at their offsets (NV04EXACopy per clip box on the server's channel), fence waited, every other screen "
           "pixel untouched PASS\n");

    screen_fill();
    assert(!nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_BACK, &w));
    assert(gpu.blits == blits + 4);
    screen_check(&w, 5);
    /* Sixteen strips (more boxes than one server submission carries): two submissions. */
    struct render3d_window strips = {.x = 100, .y = 50, .count = 16};
    for (unsigned i = 0; i < 16; i++)
        strips.box[i] = (typeof(strips.box[0])){100 + (int32_t)i, 50 + 30 * (int32_t)i, 740 - (int32_t)i, 80 + 30 * (int32_t)i};
    screen_fill();
    assert(!nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &strips));
    assert(gpu.blits == blits + 20);
    screen_check(&strips, 1);
    /* A window partly off the left edge. */
    struct render3d_window left = {.x = -20, .y = 50, .count = 1, .box = {{0, 50, 300, 100}}};
    screen_fill();
    assert(!nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &left));
    screen_check(&left, 1);
    printf("nouveau window present: the DRI2 back buffer, sixteen boxes over two server submissions and a window off "
           "the left edge copied at their buffer offsets PASS\n");

    /* Refusals before the channel: no method reaches the GPU, no quarantine. */
    methods = gpu.methods;
    blits = gpu.blits;
    struct render3d_window bad = w;
    bad.box[1].x2 = 741;
    assert(nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &bad) == -EINVAL);
    bad = w; bad.box[0].y1 = 49;
    assert(nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &bad) == -EINVAL);
    bad = w; bad.count = R3D_WINDOW_BOXES + 1;
    assert(nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &bad) == -EINVAL);
    assert(nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_DEPTH, &w) == -EINVAL);
    struct fb_device other = screen;
    other.bpp = 16;
    assert(nv_mesa_drm_driver.present_window(s.client, &other, CIUKI_DRM_FRONT, &w) == -EACCES);  /* depth != desktop */
    other = screen; other.generation = 13;
    assert(nv_mesa_drm_driver.present_window(s.client, &other, CIUKI_DRM_FRONT, &w) == -EACCES);
    other = screen; other.pitch = SCREEN_W * 4 + 64;
    assert(nv_mesa_drm_driver.present_window(s.client, &other, CIUKI_DRM_FRONT, &w) == -EACCES);  /* not the lease */
    assert(nv_mesa_drm_driver.present_window(s.client, NULL, CIUKI_DRM_FRONT, &w) == -EINVAL);
    assert(gpu.methods == methods && gpu.blits == blits && !quarantines && !s.service.quarantined);
    /* No box: the scanout's fence alone (the idle proof). */
    bad = w; bad.count = 0;
    assert(!nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &bad));
    assert(gpu.blits == blits && !quarantines);
    printf("nouveau window present: boxes past the window, too many, a depth plane, another depth, generation or "
           "pitch refused before the channel; no box is the fence wait alone PASS\n");
    session_close(&s);

    /* RGB565 (the 16 bpp desktop the nv2d owner sets, nouveau_get_configs' RGB565 visual). */
    session_open(&s, 16);
    screen.bpp = 16; screen.pitch = SCREEN_W * 2; screen.size = SCREEN_W * SCREEN_H * 2;
    struct fb_device desktop = {.width = PLANE_W, .height = PLANE_H, .bpp = 16, .pitch = SCREEN_W * 2, .generation = 12};
    /* Before the provisional check the full-screen and the window present are refused, touching nothing. */
    blits = gpu.blits;
    assert(nv_mesa_drm_driver.present(s.client, &desktop) == -EACCES && gpu.blits == blits);
    assert(nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w) == -EACCES && gpu.blits == blits);
    admit(s.client);
    screen_fill();
    blits = gpu.blits;
    /* An X1R5G5B5 desktop (the 2D owner admits it) cannot take the client's R5G6B5 buffer: refused. */
    /* (round 26: it is converted now, tested below; a layout that is neither 5:6:5 nor 5:5:5 is still refused) */
    screen.red_size = 5; screen.red_pos = 10; screen.green_size = 4; screen.green_pos = 5; screen.blue_size = 5;
    assert(nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w) == -EACCES && gpu.blits == blits);
    screen.red_pos = 11; screen.green_size = 6;
    assert(!nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w));
    assert(gpu.blits == blits + 2);
    screen_check(&w, 1);
    /* The whole-surface present is the single rectangle at 0,0. */
    screen_fill();
    assert(!nv_mesa_drm_driver.present(s.client, &desktop) && gpu.blits == blits + 3);
    struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE_W, PLANE_H}}};
    screen_check(&whole, 1);
    printf("nouveau window present: RGB565 window copied through the same boxes, an odd 16 bpp layout refused; the full-screen present is one blit "
           "of the whole front buffer to the top left (unchanged) PASS\n");

    /* fx-gpuhist round 26 (lead decision 2): the same client on an X1R5G5B5 desktop. The 2D engine's blit does not
     * convert: no blit and no push buffer is issued; the DRI2 buffer is waited for (one server ioctl, GEM_CPU_PREP,
     * observable in the port's ioctl count) and read by the CPU, and the screen holds drm_pixel_0565_to_1555 of the
     * source inside the boxes and the old pixels outside. */
    struct { void *service, *owner; struct nv_mesa *nv; } *peek = s.client;
    struct nv_mesa_stats st0, st1;
    struct fb_device d555 = screen;
    d555.red_size = 5; d555.red_pos = 10; d555.green_size = 5; d555.green_pos = 5; d555.blue_size = 5; d555.blue_pos = 0;
    d555.mapped = gpu.vram;
    expect_converted = 1;
    unsigned hung_quarantines = quarantines;   /* the quarantines so far (the hung-engine case runs last) */
    screen_fill();
    nv_mesa_get_stats(peek->nv, &st0); blits = gpu.blits;
    assert(!nv_mesa_drm_driver.present_window(s.client, &d555, CIUKI_DRM_FRONT, &w));
    nv_mesa_get_stats(peek->nv, &st1);
    assert(gpu.blits == blits && st1.pushbufs == st0.pushbufs && st1.ioctls == st0.ioctls + 1 && quarantines == hung_quarantines);
    screen_check(&w, 1);
    screen_fill();
    assert(!nv_mesa_drm_driver.present_window(s.client, &d555, CIUKI_DRM_BACK, &w));
    assert(gpu.blits == blits);
    screen_check(&w, 5);
    /* sixteen boxes of odd x and odd widths (the two-pixel stores' edges), a window off the left edge */
    screen_fill();
    assert(!nv_mesa_drm_driver.present_window(s.client, &d555, CIUKI_DRM_FRONT, &strips));
    assert(gpu.blits == blits);
    screen_check(&strips, 1);
    screen_fill();
    assert(!nv_mesa_drm_driver.present_window(s.client, &d555, CIUKI_DRM_FRONT, &left));
    screen_check(&left, 1);
    /* the full-screen present: the whole front buffer converted to the top left */
    screen_fill();
    nv_mesa_get_stats(peek->nv, &st0);
    assert(!nv_mesa_drm_driver.present(s.client, &(struct fb_device){.width = PLANE_W, .height = PLANE_H, .bpp = 16,
        .pitch = SCREEN_W * 2, .generation = 12, .red_size = 5, .red_pos = 10, .green_size = 5, .green_pos = 5,
        .blue_size = 5, .mapped = gpu.vram, .size = SCREEN_W * SCREEN_H * 2}));
    nv_mesa_get_stats(peek->nv, &st1);
    assert(gpu.blits == blits && st1.pushbufs == st0.pushbufs && st1.ioctls == st0.ioctls + 1);
    screen_check(&whole, 1);
    assert(!nv_mesa_drm_driver.present_plane(s.client, &(struct fb_device){.width = PLANE_W, .height = PLANE_H, .bpp = 16,
        .pitch = SCREEN_W * 2, .generation = 12, .red_size = 5, .red_pos = 10, .green_size = 5, .green_pos = 5,
        .blue_size = 5, .mapped = gpu.vram, .size = SCREEN_W * SCREEN_H * 2}, CIUKI_DRM_FRONT));
    screen_check(&whole, 1);
    /* a box past the window is refused before any wait or read; no linear scanout mapping is refused, nothing written */
    screen_fill();
    nv_mesa_get_stats(peek->nv, &st0);
    bad = w; bad.box[1].x2 = 741;
    assert(nv_mesa_drm_driver.present_window(s.client, &d555, CIUKI_DRM_FRONT, &bad) == -EINVAL);
    struct fb_device unmapped = d555; unmapped.mapped = NULL;
    assert(nv_mesa_drm_driver.present_window(s.client, &unmapped, CIUKI_DRM_FRONT, &w) == -EOPNOTSUPP);
    nv_mesa_get_stats(peek->nv, &st1);
    assert(st1.ioctls == st0.ioctls + 1 && quarantines == hung_quarantines);   /* only the refused-mapping request waited */
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H * 2; i++) assert(gpu.vram[i] == 0xaa);
    /* the engine's blit is still the copy of an equal layout: an R5G6B5 desktop again */
    expect_converted = 0;
    screen_fill(); blits = gpu.blits;
    assert(!nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w) && gpu.blits == blits + 2);
    screen_check(&w, 1);
    session_close(&s);
    printf("nouveau window present: X1R5G5B5 desktop: window, back buffer, sixteen boxes, a window off the edge, the full-screen "
           "present and present_plane hold drm_pixel_0565_to_1555 of the source inside the boxes (no engine blit, no push "
           "buffer, one GEM_CPU_PREP wait, the screen never read), refusals touch nothing, R5G6B5 still blits PASS\n");

    /* Last: a hung engine. The copy's fence times out (nouveau_fence_wait -EBUSY) and the device is quarantined;
     * since fx-nvvieux the lost port is retained for the boot (device.c nv_mesa_destroy -EIO, quarantined_nv), so
     * the close ends lost, keeps the client and no later instance loads (as mesa_nouveau_kernel_test.c's AGP hang). */
    session_open(&s, 32);
    screen.bpp = 32; screen.pitch = SCREEN_W * 4; screen.size = SCREEN_W * SCREEN_H * 4;
    admit(s.client);
    unsigned before_quarantines = quarantines;
    hung = 1;
    int e = nv_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w);
    hung = 0;
    assert(e && e != -EINVAL && e != -EACCES && e != -EOPNOTSUPP);
    assert(quarantines == before_quarantines + 1 && s.service.quarantined && !s.service.admission && !owner.ready);
    unsigned ends_before = ends;
    expect_lost = 1;
    assert(nv_mesa_drm_driver.close(s.client) == -EIO && ends == ends_before + 1);
    assert(nv_mesa_unload_ready() == -EBUSY);
    printf("nouveau window present: a hung engine (error %d) quarantines; the lost port and its client are retained "
           "for the boot (close -EIO, unload refused) PASS\n", e);
    return 0; /* intentional boot quarantine: the model and the retained instance stay */
}
