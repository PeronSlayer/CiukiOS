/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 24 (lead decision 4): the tdfx (Voodoo3/4/5, Banshee)
 * owner's window present on the chip model. The real mesa_owner.c
 * present_window builds the kernel's 2D screen-to-screen blit, one packet-4
 * group (srcXY, dstSize, dstXY, command) per visible box as Glide3x h5
 * gglide.c grDRIBufferSwap writes per cliprect, and the real
 * mesa_transport.c replays it through command FIFO 0 of
 * tests/host/mesa_tdfx_mock.h, which executes the blits on its VRAM array
 * (linear and tiled sources). Every screen pixel is compared. The shared
 * admission (drm.c drm_window_boxes_check) and translation
 * (drm_window_rects) are the real ones; the whole-surface present is the
 * one-rectangle case. */
#include "mesa_tdfx_mock.h"
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"

#define SCREEN_W 1024u
#define SCREEN_H 768u
#define PLANE_W 640u
#define PLANE_H 480u
#define HEAP_FIRST 0x400000u
static struct tdfx_mesa_owner owner;
/* The model owns a fixed heap; its backend needs no reserve callbacks. */
static const struct render3d_backend backend;
static struct chip *chip;
static unsigned submits, losses;
static struct tdfx_fifo_stats stats;
static unsigned cpp = 2;
/* fx-gpuhist round 26: a conversion must read the planes only after an idle proof (a FIFO submission) of its own. */
static int expect_proof, proof_seen;
static unsigned reads;
static int expect_converted;
/* The Linux tdfx id table decides admission on the target (mesa_linux.c); the
 * model admits the 3dfx ids the test uses. */
bool tdfx_linux_device(uint16_t vendor, uint16_t device) { return vendor == 0x121a && (device == 5 || device == 9); }
struct tdfx_mesa_owner *tdfx3d_mesa_owner(void *device) { return device == &owner ? &owner : NULL; }
static int owner_submit(void *ctx, const struct tdfx_mesa_config *c, const uint32_t *w, uint32_t n)
{
    (void)ctx;
    submits++;
    proof_seen = 1;
    return tdfx_fifo_submit(&chip_io, c, w, n, &stats);
}
static int owner_memory(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    (void)ctx;
    assert(write || !expect_proof || proof_seen);
    if (!write) reads++;
    if (write) memcpy(chip->vram + at, data, bytes);
    else memcpy(data, chip->vram + at, bytes);
    return 0;
}
static void owner_lost(void *ctx) { (void)ctx; losses++; }

static uint32_t pattern(uint32_t x, uint32_t y, uint32_t salt)
{
    uint32_t v = x * 7u + y * 13u + salt;
    return cpp == 2 ? (v & 0xffffu) : (v * 0x01010101u) | 1u;
}
static uint32_t pixel(uint32_t at)
{
    uint32_t v = 0;
    memcpy(&v, chip->vram + at, cpp);
    return v;
}
static void put(uint32_t at, uint32_t v) { memcpy(chip->vram + at, &v, cpp); }
static const uint32_t BACKGROUND = 0xaaaaaaaau;
static void screen_fill(void)
{
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H * cpp; i++) chip->vram[i] = 0xaa;
}
/* The client's front buffer is linear, the back buffer Glide's tiles. */
static void planes_fill(const struct tdfx_mesa_config *k)
{
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < PLANE_W; x++) {
            put(k->front + y * k->color_pitch + x * cpp, pattern(x, y, 1));
            put(tdfx_tile_address(k->back, k->tile_stride, x * cpp, y), pattern(x, y, 5));
        }
}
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
        for (uint32_t x = 0; x < SCREEN_W; x++)
        {
            uint32_t source = pattern(x - (uint32_t)w->x, y - (uint32_t)w->y, salt);
            if (expect_converted) source = drm_pixel_0565_to_1555((uint16_t)source);
            assert(pixel((y * SCREEN_W + x) * cpp) == (inside(w, x, y) ? source : (BACKGROUND & mask)));
        }
}
struct session {
    struct render3d_service service;
    void *client;
    struct ciuki_drm_info info;
    struct tdfx_mesa_config config;
};
static void session_open(struct session *s, uint16_t device, unsigned bits)
{
    if (chip) chip_free(chip);
    chip = chip_new();
    cpp = bits / 8u;
    submits = losses = 0;
    owner = (struct tdfx_mesa_owner){.ready = 1, .generation = 12, .device = device, .scanout = 0,
        .scanout_pitch = SCREEN_W * cpp, .ctx = &owner, .submit = owner_submit, .memory = owner_memory, .lost = owner_lost};
    memset(s, 0, sizeof(*s));
    s->service = (struct render3d_service){.host = {.alloc = allocate, .free = deallocate}, .device = &owner, .backend = &backend,
        .generation = 12, .heap_first = HEAP_FIRST, .heap_end = VRAM_BYTES, .admission = true};
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .width = PLANE_W, .height = PLANE_H, .format = bits,
                                        .levels = bits == 32 ? 24 : 16};
    assert(!tdfx_mesa_drm_driver.open(&s->service, &a, &s->info, &s->client) && s->client);
    assert(!tdfx_mesa_layout(device, PLANE_W, PLANE_H, bits, bits == 32 ? 24 : 16, HEAP_FIRST, VRAM_BYTES, &s->config));
    assert(s->info.front == s->config.front && s->info.back == s->config.back);
    planes_fill(&s->config);
    screen_fill();
}
static void session_close(struct session *s) { assert(!tdfx_mesa_drm_driver.close(s->client)); }

int main(void)
{
    setbuf(stdout, NULL);
    assert(tdfx_mesa_drm_driver.present_window);
    struct fb_device screen = {.present = true, .width = SCREEN_W, .height = SCREEN_H, .bpp = 16,
                               .pitch = SCREEN_W * 2, .size = SCREEN_W * SCREEN_H * 2, .generation = 12};
    /* A window at 100,50 whose lower right part is covered: two boxes. */
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 420, 530}, {420, 50, 740, 290}}};
    struct session s;

    /* FRONT: the linear front buffer the client's swap filled. */
    session_open(&s, 5 /* Voodoo3 */, 16);
    assert(!tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w));
    assert(chip->blits == 2 && submits == 1 && chip->chunks == 1 && chip->wax_writes[0x17] == 2 &&
           chip->wax_writes[0x1b] == 2 && !losses && owner.ready && !s.service.quarantined);
    chip_assert_restored(chip);
    assert(chip->wax[0x04] == 0 && chip->wax[0x05] == (SCREEN_W * 2u | (3u << 16)) &&
           chip->wax[0x03] == (SCREEN_W | (SCREEN_H << 16)) && chip->wax[0x0d] == s.config.front);
    screen_check(&w, 1);
    printf("tdfx window present: Voodoo3 16 bpp, two boxes of a window at 100,50 blitted from the linear front "
           "buffer at their offsets (grDRIBufferSwap's per-cliprect packet-4 group), every other screen pixel "
           "untouched, 2D registers restored PASS\n");

    /* BACK: Glide's tiled back buffer, the source grDRIBufferSwap names. */
    screen_fill();
    assert(!tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_BACK, &w));
    assert(chip->blits == 4 && submits == 2 && chip->wax[0x0d] == (s.config.back | (1u << 31)) &&
           chip->wax[0x15] == (s.config.tile_stride | (3u << 16)) && !losses);
    screen_check(&w, 5);
    /* A window partly off the left edge: the visible part's source starts inside the plane. */
    struct render3d_window left = {.x = -20, .y = 50, .count = 1, .box = {{0, 50, 300, 100}}};
    screen_fill();
    assert(!tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &left));
    assert(chip->blits == 5);
    screen_check(&left, 1);
    printf("tdfx window present: the tiled back buffer (BIT(31) source, stride in tiles) and a window off the "
           "left edge copied at their plane offsets PASS\n");

    /* Refusals before the FIFO is lent: no submission, no chip access, no loss. */
    unsigned chunks = chip->chunks, blits = (unsigned)chip->blits;
    struct render3d_window bad = w;
    bad.box[1].x2 = 741;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &bad) == -22);  /* past the window */
    bad = w; bad.box[0].y1 = 49;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &bad) == -22);  /* above it */
    bad = w; bad.count = R3D_WINDOW_BOXES + 1;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &bad) == -22);  /* too many */
    assert(tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_DEPTH, &w) == -22);    /* not a colour plane */
    struct fb_device other = screen;
    other.bpp = 32;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &other, CIUKI_DRM_FRONT, &w) == -13);     /* depth != desktop */
    other = screen; other.generation = 13;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &other, CIUKI_DRM_FRONT, &w) == -13);     /* old generation */
    assert(tdfx_mesa_drm_driver.present_window(s.client, NULL, CIUKI_DRM_FRONT, &w) == -22);
    assert(submits == 3 && chip->chunks == chunks && chip->blits == blits && !losses && owner.ready &&
           !s.service.quarantined);
    /* No box: the destination context drained through the FIFO's NOPs is the idle proof alone. */
    bad = w; bad.count = 0;
    uint64_t nops = chip->nops;
    assert(!tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &bad));
    assert(submits == 4 && chip->chunks == chunks + 1 && chip->blits == blits && chip->nops == nops + 1 && !losses);
    chip_assert_restored(chip);
    /* An engine that never drains is the owner's fault: quarantine. */
    chip->stall = 1;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w) == -110);
    assert(losses == 1 && !owner.ready && s.service.quarantined && !s.service.admission && chip->blits == blits);
    session_close(&s);
    printf("tdfx window present: boxes past the window, too many, a depth plane, another depth or generation "
           "refused before any FIFO access; no box is the idle proof alone; a stalled engine quarantines PASS\n");

    /* VSA-100 at 32 bpp: format 5 on both sides. */
    session_open(&s, 9, 32);
    screen.bpp = 32; screen.pitch = SCREEN_W * 4; screen.size = SCREEN_W * SCREEN_H * 4;
    assert(!tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w));
    assert(chip->blits == 2 && chip->wax[0x05] == (SCREEN_W * 4u | (5u << 16)) && !losses);
    screen_check(&w, 1);
    printf("tdfx window present: VSA-100 32 bpp window copied through the same boxes PASS\n");

    /* The full-screen present is the single rectangle at 0,0, clipped to the client. */
    screen_fill();
    struct fb_device desktop = {.width = PLANE_W, .height = PLANE_H, .bpp = 32, .pitch = SCREEN_W * 4, .generation = 12};
    assert(!tdfx_mesa_drm_driver.present(s.client, &desktop));
    assert(chip->blits == 3 && chip->wax[0x03] == (PLANE_W | (PLANE_H << 16)) && !losses);
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(pixel((y * SCREEN_W + x) * 4u) == (x < PLANE_W && y < PLANE_H ? pattern(x, y, 1) : BACKGROUND));
    session_close(&s);
    printf("tdfx full-screen present: one blit of the whole front buffer to the top left (unchanged) PASS\n");

    /* fx-gpuhist round 26 (lead decision 2): Voodoo3 16 bpp client (RGB565) on an X1R5G5B5 desktop. The 2D blit cannot
     * convert: no blit; the engine is drained first (one idle-proof submission, the model asserts it precedes every
     * read), the linear front buffer or Glide's tiled back buffer is read by the CPU and the desktop holds
     * drm_pixel_0565_to_1555 of the source inside the boxes, the old pixels outside, the desktop never read. */
    session_open(&s, 5, 16);
    unsigned subs;
    screen.bpp = 16; screen.pitch = SCREEN_W * 2; screen.size = SCREEN_W * SCREEN_H * 2;   /* earlier cases left it at 32 */
    struct fb_device d555 = screen;
    d555.red_size = 5; d555.red_pos = 10; d555.green_size = 5; d555.green_pos = 5; d555.blue_size = 5; d555.blue_pos = 0;
    d555.mapped = chip->vram;
    expect_converted = 1; expect_proof = 1;
    struct { const struct render3d_window *w; uint32_t plane, salt; } cases[] = {
        {&w, CIUKI_DRM_FRONT, 1}, {&w, CIUKI_DRM_BACK, 5}, {&left, CIUKI_DRM_FRONT, 1}, {&left, CIUKI_DRM_BACK, 5}};
    struct render3d_window odd = {.x = 101, .y = 51, .count = 3, .box = {{101, 51, 220, 300}, {221, 100, 641, 101}, {330, 301, 739, 530}}};
    for (unsigned i = 0; i < 5; i++) {
        const struct render3d_window *cw = i < 4 ? cases[i].w : &odd;
        uint32_t plane = i < 4 ? cases[i].plane : CIUKI_DRM_BACK, salt = i < 4 ? cases[i].salt : 5;
        screen_fill(); proof_seen = 0; reads = 0;
        blits = (unsigned)chip->blits; subs = (unsigned)submits;
        assert(!tdfx_mesa_drm_driver.present_window(s.client, &d555, plane, cw));
        assert(chip->blits == blits && submits == subs + 1 && reads > 0 && !losses && owner.ready);
        screen_check(cw, salt);
    }
    /* the full-screen present: the whole front buffer converted to the top left */
    screen_fill(); proof_seen = 0;
    struct fb_device d555_desktop = d555; d555_desktop.width = PLANE_W; d555_desktop.height = PLANE_H;
    blits = (unsigned)chip->blits; subs = (unsigned)submits;
    assert(!tdfx_mesa_drm_driver.present(s.client, &d555_desktop) && chip->blits == blits && submits == subs + 1);
    struct render3d_window whole555 = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE_W, PLANE_H}}};
    screen_check(&whole555, 1);
    /* refusals touch nothing: a box past the window (before the FIFO), no linear scanout mapping (after the read) */
    screen_fill(); proof_seen = 0; subs = (unsigned)submits;
    struct render3d_window bad555 = w; bad555.box[1].x2 = 741;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &d555, CIUKI_DRM_FRONT, &bad555) == -22 && submits == subs);
    struct fb_device unmapped = d555; unmapped.mapped = NULL;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &unmapped, CIUKI_DRM_FRONT, &w) == -95 && !losses && owner.ready);
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H * 2; i++) assert(chip->vram[i] == 0xaa);
    /* no box: the idle proof alone, nothing read */
    reads = 0; bad555 = w; bad555.count = 0;
    assert(!tdfx_mesa_drm_driver.present_window(s.client, &d555, CIUKI_DRM_FRONT, &bad555) && reads == 0);
    /* an R5G6B5 desktop is still the engine's blit */
    expect_converted = 0; expect_proof = 0; blits = (unsigned)chip->blits;
    assert(!tdfx_mesa_drm_driver.present_window(s.client, &screen, CIUKI_DRM_FRONT, &w) && chip->blits == blits + 2);
    screen_check(&w, 1);
    /* a stalled engine: the idle proof fails, the owner's fault, nothing is read or written */
    expect_converted = 1; expect_proof = 1; reads = 0; screen_fill(); chip->stall = 1;
    assert(tdfx_mesa_drm_driver.present_window(s.client, &d555, CIUKI_DRM_FRONT, &w) == -110 && reads == 0);
    assert(losses == 1 && !owner.ready && s.service.quarantined);
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H * 2; i++) assert(chip->vram[i] == 0xaa);
    expect_proof = 0; expect_converted = 0;
    session_close(&s);
    chip_free(chip);
    chip = NULL;
    printf("tdfx window present: X1R5G5B5 desktop: front and tiled back buffers, boxes at odd offsets, a window off the edge "
           "and the full-screen present are drained then read by the CPU and hold drm_pixel_0565_to_1555 of the source "
           "(no blit, one idle-proof submission each, the desktop never read); refusals and a stalled engine write nothing PASS\n");
    return 0;
}
