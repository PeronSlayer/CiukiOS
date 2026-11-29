/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 24 (lead decision 4): the SiS 300 owner's window present
 * at register level. The real dispatcher (drm.c drm_present_window, the
 * shared admission drm_window_boxes_check and translation drm_window_rects),
 * the real mesa_owner.c present_window and sis3d.c sis3d_mesa_present_rects
 * program one 2D blit per visible box (Mesa 7.11.2 sis_screen.c
 * sisCopyBuffer's per-cliprect REG_SRC_X_Y / REG_DST_X_Y / REG_WIDTH_HEIGHT
 * form) from the client's private plane to the scanout; this MMIO observer
 * executes each fired blit on a VRAM array and every screen pixel is
 * compared. The whole-surface present is the one-rectangle case. */
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/sis/sis3d.h"
#include "src/kernel/drivers/video/sis/mesa_drm.h"
#include "src/kernel/drivers/video/drm/drm.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define SCREEN_W 1024u
#define SCREEN_H 768u
#define PLANE_W 640u
#define PLANE_H 480u
static struct {
    uint8_t *vram, module;
    uint32_t regs[0x10000 / 4];
    unsigned locks, enters, allocations, writes, blits, credits, hang_after, pending_reads, views;
    uint64_t clock;
    bool busy;
} hw;
static uint32_t reg(unsigned r) { return hw.regs[r / 4]; }
static void *allocate(void *p, size_t n) { (void)p; assert(!hw.locks); void *a = calloc(1, n); if (a) hw.allocations++; return a; }
static void release(void *p, void *a) { (void)p; assert(!hw.locks); if (a) { assert(hw.allocations); hw.allocations--; free(a); } }
static uint64_t now(void *p) { (void)p; return ++hw.clock; }
/* The 2D engine: SRC_ADDR 0x8200, SRC_PITCH 0x8204 (depth in bits 31:30), SRC_X_Y 0x8208 and DST_X_Y 0x820c
 * (x << 16 | y), DST_ADDR 0x8210, DST_PITCH_HEIGHT 0x8214, WIDTH_HEIGHT 0x8218 (h << 16 | w), BLIT_CMD 0x823c,
 * fired by the write of REG_CommandQueue 0x8240. */
static void blit(void)
{
    assert(reg(0x823c) == 0x3cc00u);
    unsigned bytes = (reg(0x8204) >> 30) == 3 ? 4 : 2, sp = reg(0x8204) & 65535u, dp = reg(0x8214) & 65535u;
    unsigned sx = reg(0x8208) >> 16, sy = reg(0x8208) & 65535u, dx = reg(0x820c) >> 16, dy = reg(0x820c) & 65535u;
    unsigned w = reg(0x8218) & 65535u, h = reg(0x8218) >> 16;
    assert(reg(0x8204) & 0x80000000u);
    for (unsigned y = 0; y < h; y++) {
        uint64_t from = (uint64_t)reg(0x8200) + (sy + y) * sp + sx * bytes, to = (uint64_t)reg(0x8210) + (dy + y) * dp + dx * bytes;
        assert(from + w * bytes <= 0x1000000u && to + w * bytes <= 0x1000000u);
        memmove(hw.vram + to, hw.vram + from, w * bytes);
    }
    hw.blits++;
    if (hw.hang_after && hw.blits >= hw.hang_after) hw.busy = true;
}
static uint32_t read_io(void *p, unsigned r, unsigned bits)
{
    (void)p;
    /* a frame still being rendered (round 26): the command queue reads busy for pending_reads reads */
    if (r == 0x8240 && hw.pending_reads) { hw.pending_reads--; return 0x100; }
    if (r == 0x8240) { hw.credits = 256; return hw.busy ? 256 : 0xe0000100; }
    uint32_t value = hw.regs[(r & ~3u) / 4] >> ((r & 3u) * 8); return bits == 16 ? value & 65535 : value;
}
static void write_io(void *p, unsigned r, unsigned bits, uint32_t v)
{
    (void)p; assert(hw.locks && hw.credits > 20); hw.credits--; hw.writes++;
    if (r == 0x8240) { assert(v == UINT32_MAX); blit(); return; }
    assert(bits == 16 || (bits == 32 && !(r & 3)));
    if (bits == 16) { unsigned shift = (r & 2) * 8; hw.regs[r / 4] = (hw.regs[r / 4] & ~(65535u << shift)) | (v << shift); }
    else hw.regs[r / 4] = v;
}
static uint8_t index_read(void *p, bool cr, uint8_t r) { (void)p; assert(!cr && r == 0x1e); return hw.module; }
static void index_write(void *p, bool cr, uint8_t r, uint8_t v) { (void)p; assert(hw.locks && !cr && r == 0x1e); hw.module = v; }
static void drain(void *p) { (void)p; }
static int enter(void *p, uint32_t generation) { (void)p; assert(generation == 42 && !hw.locks); hw.locks++; hw.enters++; return 0; }
static void leave(void *p) { (void)p; assert(hw.locks == 1); hw.locks--; }
static uint32_t memory_read(void *p, uint32_t at, unsigned n) { (void)p; assert(hw.locks && at >= 0x400000 && at + n <= 0x1000000); uint32_t v = 0; memcpy(&v, hw.vram + at, n); return v; }
static void memory_write(void *p, uint32_t at, uint32_t v, unsigned n) { (void)p; assert(hw.locks && at >= 0x400000 && at + n <= 0x1000000); memcpy(hw.vram + at, &v, n); }
/* fx-gpuhist round 26: the owner's CPU window of the claimed VRAM; the engine must be idle when the CPU looks at it. */
static const volatile void *memory_view(void *p, uint32_t at, uint32_t n)
{
    (void)p; assert(hw.locks && !hw.pending_reads && at >= 0x400000 && (uint64_t)at + n <= 0x1000000);
    hw.views++; return hw.vram + at;
}

static uint32_t pattern(uint32_t x, uint32_t y, uint32_t plane) { return (x * 7u + y * 13u + 1u) ^ (plane << 24); }
static uint32_t *pixel(uint32_t at) { return (uint32_t *)(hw.vram + at); }
static void fill(const struct ciuki_drm_info *info)
{
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) *pixel(i * 4) = 0xaaaaaaaau;
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < PLANE_W; x++) {
            *pixel(info->front + y * info->color_pitch + x * 4) = pattern(x, y, 1);
            *pixel(info->back + y * info->color_pitch + x * 4) = pattern(x, y, 2);
        }
    hw.blits = 0;
}
static int inside(const struct render3d_window *w, uint32_t x, uint32_t y)
{
    for (unsigned i = 0; i < w->count; i++)
        if ((int32_t)x >= w->box[i].x1 && (int32_t)x < w->box[i].x2 && (int32_t)y >= w->box[i].y1 && (int32_t)y < w->box[i].y2)
            return 1;
    return 0;
}
static void screen_is(const struct render3d_window *w, uint32_t plane)
{
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(*pixel((y * SCREEN_W + x) * 4) == (inside(w, x, y) ? pattern(x - w->x, y - w->y, plane) : 0xaaaaaaaau));
}
/* fx-gpuhist round 25 (lead decision 3): the same window present on an R5G6B5 16 bpp desktop. The client renders RGB565
 * (Mesa 7.11.2 sisFillInModes at 16 bpp) in planes of pitch ALIGNMENT(w * 2, 4) (sis_alloc.c); every box is one
 * BLIT_DEPTH_16 blit (sisCopyBuffer, bytesPerPixel 2) to the 2048-byte scanout, executed here on 16-bit pixels. */
static uint16_t pattern16(uint32_t x, uint32_t y, uint32_t plane) { return (uint16_t)((x * 7u + y * 13u + 1u) ^ (plane << 13)); }
static uint16_t *pixel16(uint32_t at) { return (uint16_t *)(hw.vram + at); }
#define PLANE16_W 637u
static void fill16(const struct ciuki_drm_info *info)
{
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) *pixel16(i * 2) = 0xaaaau;
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < PLANE16_W; x++) {
            *pixel16(info->front + y * info->color_pitch + x * 2) = pattern16(x, y, 1);
            *pixel16(info->back + y * info->color_pitch + x * 2) = pattern16(x, y, 2);
        }
    hw.blits = 0;
}
static void screen16_is(const struct render3d_window *w, uint32_t plane)
{
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(*pixel16((y * SCREEN_W + x) * 2) == (inside(w, x, y) ? pattern16(x - w->x, y - w->y, plane) : 0xaaaau));
}
static void desktop16(void)
{
    struct sis_engine engine = {.generation = SIS_300, .active = true, .cpu_safe = true,
        .io = {NULL, read_io, write_io, index_read, index_write, now, drain, NULL},
        .fb = {.present = true, .mapped = hw.vram, .red_size = 5, .red_pos = 11, .green_size = 6, .green_pos = 5, .blue_size = 5,
               .generation = 42, .width = SCREEN_W, .height = SCREEN_H, .bpp = 16, .pitch = SCREEN_W * 2, .size = SCREEN_W * SCREEN_H * 2}};
    struct sis3d_device device = {.engine = &engine, .heap = {0x400000, 0xc00000}, .generation = 42,
        .mode_width = SCREEN_W, .mode_height = SCREEN_H, .qualified = true, .minimum_passed = true, .fullsize_qualified = true,
        .perspective_qualified = true, .memory = {NULL, memory_read, memory_write, enter, leave}};
    struct render3d_service *s = calloc(1, sizeof(*s)); assert(s);
    s->backend = sis3d_backend(); s->device = &device; s->generation = 42; s->admission = true;
    s->heap_first = device.heap.first; s->heap_end = device.heap.first + device.heap.bytes;
    s->host = (struct render3d_host){.alloc = allocate, .free = release};
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .token = 4, .generation = 42, .width = PLANE16_W, .height = PLANE_H,
        .format = 16, .levels = 16, .bytes = sizeof(info)};
    assert(!drm_dispatch(s, 10, &a, &info, sizeof(info), &engine.fb, true) && info.color_bits == 16 && info.color_pitch == 1276);
    fill16(&info);
    uint32_t saved[0x10000 / 4]; memcpy(saved, hw.regs, sizeof(saved));
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 420, 530}, {420, 50, 737, 290}}};
    struct ciuki_w32_render3d_args p = a; p.kind = CIUKI_DRM_PRESENT_WINDOW; p.bytes = 0; p.resource = CIUKI_DRM_FRONT;
    assert(!drm_present_window(s, 10, &p, &engine.fb, &w));
    assert(hw.blits == 2 && !hw.locks && hw.module == 0x40 && !memcmp(saved, hw.regs, sizeof(saved)));
    screen16_is(&w, 1);
    fill16(&info); p.resource = CIUKI_DRM_BACK;
    assert(!drm_present_window(s, 10, &p, &engine.fb, &w) && hw.blits == 2);
    screen16_is(&w, 2);
    /* The full-screen present of the 16-bit plane. */
    fill16(&info); a.kind = CIUKI_DRM_PRESENT; a.bytes = 0;
    assert(!drm_dispatch(s, 10, &a, NULL, 0, &engine.fb, true) && hw.blits == 1);
    struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE16_W, PLANE_H}}};
    screen16_is(&whole, 1);
    /* A 32 bpp screen for the 16-bit client: refused before any access. */
    unsigned writes = hw.writes; p.resource = CIUKI_DRM_FRONT;
    struct fb_device other = engine.fb; other.bpp = 32; other.pitch = SCREEN_W * 4;
    assert(drm_present_window(s, 10, &p, &other, &w) == -EACCES && hw.writes == writes);
    a.kind = CIUKI_DRM_CLOSE; assert(!drm_dispatch(s, 10, &a, NULL, 0, &engine.fb, true) && !s->drm);
    free(s);
    printf("SiS 300 window present on an R5G6B5 16 bpp desktop: two boxes of a 637-pixel-wide RGB565 window (plane pitch "
           "1276) blitted as BLIT_DEPTH_16 from the front or back plane, the full-screen present, every other screen pixel "
           "untouched, a 32 bpp screen refused PASS\n");
}
/* fx-gpuhist round 26 (lead decision 2): the 16-bit RGB565 client on an X1R5G5B5 desktop. The 2D engine cannot convert:
 * no blit and no register write; the engine is waited for idle (a frame still rendering keeps the queue busy for 40
 * reads, the model's view asserts it is idle) and the CPU converts the plane onto the screen with drm_convert_copy. This
 * layout never reaches the SiS owner in production (sis_mode_supported refuses 5:5:5; Mesa 7.11.2 sis builds no 5:5:5
 * visual): the path closes the class for a caller that presents on such a screen. */
static int never_copy(void *ctx, const volatile void *plane, uint32_t pitch, uint64_t bytes)
{ (void)ctx; (void)plane; (void)pitch; (void)bytes; assert(!"a refused rectangle reaches no copy"); return 0; }
static void convert16(void)
{
    struct sis_engine engine = {.generation = SIS_300, .active = true, .cpu_safe = true,
        .io = {NULL, read_io, write_io, index_read, index_write, now, drain, NULL},
        .fb = {.present = true, .mapped = hw.vram, .red_size = 5, .red_pos = 11, .green_size = 6, .green_pos = 5, .blue_size = 5,
               .generation = 42, .width = SCREEN_W, .height = SCREEN_H, .bpp = 16, .pitch = SCREEN_W * 2, .size = SCREEN_W * SCREEN_H * 2}};
    struct sis3d_device device = {.engine = &engine, .heap = {0x400000, 0xc00000}, .generation = 42,
        .mode_width = SCREEN_W, .mode_height = SCREEN_H, .qualified = true, .minimum_passed = true, .fullsize_qualified = true,
        .perspective_qualified = true, .memory = {NULL, memory_read, memory_write, enter, leave}, .view = memory_view};
    struct render3d_service *s = calloc(1, sizeof(*s)); assert(s);
    s->backend = sis3d_backend(); s->device = &device; s->generation = 42; s->admission = true;
    s->heap_first = device.heap.first; s->heap_end = device.heap.first + device.heap.bytes;
    s->host = (struct render3d_host){.alloc = allocate, .free = release};
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .token = 4, .generation = 42, .width = PLANE16_W, .height = PLANE_H,
        .format = 16, .levels = 16, .bytes = sizeof(info)};
    assert(!drm_dispatch(s, 10, &a, &info, sizeof(info), &engine.fb, true));
    struct fb_device d555 = engine.fb;
    d555.red_pos = 10; d555.green_size = 5;
    struct render3d_window w = {.x = 101, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{101, 50, 421, 530}, {421, 50, 737, 290}}};
    struct ciuki_w32_render3d_args p = a; p.kind = CIUKI_DRM_PRESENT_WINDOW; p.bytes = 0; p.resource = CIUKI_DRM_FRONT;
    fill16(&info);
    uint32_t saved[0x10000 / 4]; memcpy(saved, hw.regs, sizeof(saved));
    unsigned writes = hw.writes, views = hw.views;
    hw.pending_reads = 40;
    assert(!drm_present_window(s, 10, &p, &d555, &w));
    assert(!hw.blits && hw.writes == writes && hw.views == views + 1 && !hw.pending_reads && !hw.locks &&
           !memcmp(saved, hw.regs, sizeof(saved)) && !device.lost);
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(*pixel16((y * SCREEN_W + x) * 2) == (inside(&w, x, y) ?
                   drm_pixel_0565_to_1555(pattern16(x - w.x, y - w.y, 1)) : 0xaaaau));
    fill16(&info); p.resource = CIUKI_DRM_BACK; hw.pending_reads = 7;
    assert(!drm_present_window(s, 10, &p, &d555, &w) && !hw.blits && !hw.pending_reads);
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(*pixel16((y * SCREEN_W + x) * 2) == (inside(&w, x, y) ?
                   drm_pixel_0565_to_1555(pattern16(x - w.x, y - w.y, 2)) : 0xaaaau));
    /* the full-screen present: the whole front plane converted to the top left */
    fill16(&info); a.kind = CIUKI_DRM_PRESENT; a.bytes = 0; hw.pending_reads = 3;
    assert(!drm_dispatch(s, 10, &a, NULL, 0, &d555, true) && !hw.blits && !hw.pending_reads);
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(*pixel16((y * SCREEN_W + x) * 2) == (x < PLANE16_W && y < PLANE_H ?
                   drm_pixel_0565_to_1555(pattern16(x, y, 1)) : 0xaaaau));
    /* no box: the idle and guard proof alone (unchanged); a box past the plane: refused, nothing waited or written */
    p.resource = CIUKI_DRM_FRONT; struct render3d_window none = w; none.count = 0;
    views = hw.views; assert(!drm_present_window(s, 10, &p, &d555, &none) && hw.views == views);
    const struct sis_mesa_config config = {.width = PLANE16_W, .height = PLANE_H, .color_bits = 16, .depth_bits = 16,
        .heap_first = info.heap_first, .heap_bytes = info.heap_bytes, .front = info.front, .back = info.back, .depth = info.depth,
        .color_pitch = info.color_pitch, .depth_pitch = info.depth_pitch, .texture = info.texture, .texture_bytes = info.texture_bytes};
    const uint32_t outside[1][6] = {{600, 0, 0, 0, 100, 10}};
    fill16(&info); writes = hw.writes;
    assert(sis3d_mesa_present_cpu(&device, &config, &d555, info.front, outside, 1, never_copy, NULL) == -EOPNOTSUPP &&
           hw.views == views && hw.writes == writes);
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) assert(*pixel16(i * 2) == 0xaaaau);
    /* no CPU view of the plane: refused, nothing written */
    device.view = NULL;
    assert(drm_present_window(s, 10, &p, &d555, &w) == -EOPNOTSUPP && !hw.blits);
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) assert(*pixel16(i * 2) == 0xaaaau);
    device.view = memory_view;
    /* the same plane on an R5G6B5 desktop is still the engine's blit */
    assert(!drm_present_window(s, 10, &p, &engine.fb, &w) && hw.blits == 2);
    /* a hung engine: the wait fails, nothing is read, the owner's fault: 3D lost */
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) *pixel16(i * 2) = 0xaaaau;
    hw.busy = true; views = hw.views;
    int e = drm_present_window(s, 10, &p, &d555, &w);
    assert(e == -ETIMEDOUT && hw.views == views && (device.lost || device.refused) && !hw.locks);
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) assert(*pixel16(i * 2) == 0xaaaau);
    hw.busy = false;
    free(s);
    printf("SiS 300 window present on an X1R5G5B5 desktop: the RGB565 plane (pitch 1276) is waited for (queue busy for 40 "
           "reads) and converted by the CPU, boxes at odd x, front and back plane and the full-screen present hold "
           "drm_pixel_0565_to_1555 of the source, no blit and no register write, every other pixel untouched; a box past "
           "the plane, no CPU view and a hung engine write nothing PASS\n");
}
int main(void)
{
    setbuf(stdout, NULL);
    hw.vram = malloc(0x1000000); assert(hw.vram); memset(hw.vram, 0x7d, 0x1000000); hw.module = 0x40;
    struct sis_engine engine = {.generation = SIS_300, .active = true, .cpu_safe = true,
        .io = {NULL, read_io, write_io, index_read, index_write, now, drain, NULL},
        .fb = {.present = true, .mapped = hw.vram, .red_size = 8, .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8,
               .generation = 42, .width = SCREEN_W, .height = SCREEN_H, .bpp = 32, .pitch = SCREEN_W * 4, .size = SCREEN_W * SCREEN_H * 4}};
    struct sis3d_device device = {.engine = &engine, .heap = {0x400000, 0xc00000}, .generation = 42,
        .mode_width = SCREEN_W, .mode_height = SCREEN_H, .qualified = true, .minimum_passed = true, .fullsize_qualified = true,
        .perspective_qualified = true, .memory = {NULL, memory_read, memory_write, enter, leave}};
    struct render3d_service *s = calloc(1, sizeof(*s)); assert(s);
    s->backend = sis3d_backend(); s->device = &device; s->generation = 42; s->admission = true;
    s->heap_first = device.heap.first; s->heap_end = device.heap.first + device.heap.bytes;
    s->host = (struct render3d_host){.alloc = allocate, .free = release};
    assert(!drm_window_open_refused(s));
    /* The window drawable's client: a 640x480 XRGB8888 plane pair on the 1024x768 desktop of the same format. */
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .token = 4, .generation = 42, .width = PLANE_W, .height = PLANE_H,
        .format = 32, .levels = 24, .bytes = sizeof(info)};
    assert(!drm_dispatch(s, 10, &a, &info, sizeof(info), &engine.fb, true) && info.driver == 3 && info.color_pitch == PLANE_W * 4);
    fill(&info);
    uint32_t saved[0x10000 / 4]; memcpy(saved, hw.regs, sizeof(saved));
    /* A window at 100,50 whose lower right part is covered: two boxes. */
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 420, 530}, {420, 50, 740, 290}}};
    struct ciuki_w32_render3d_args p = a; p.kind = CIUKI_DRM_PRESENT_WINDOW; p.bytes = 0; p.resource = CIUKI_DRM_FRONT;
    unsigned enters = hw.enters;
    assert(!drm_present_window(s, 10, &p, &engine.fb, &w));
    assert(hw.blits == 2 && !hw.locks && hw.enters == enters + 2 && hw.module == 0x40 && !memcmp(saved, hw.regs, sizeof(saved)));
    screen_is(&w, 1);
    /* The back plane is named by BACK (the client's own swap is FRONT; a module may name its back plane). */
    fill(&info); p.resource = CIUKI_DRM_BACK;
    assert(!drm_present_window(s, 10, &p, &engine.fb, &w) && hw.blits == 2);
    screen_is(&w, 2);
    p.resource = CIUKI_DRM_FRONT;
    /* A window partly off the left edge: only the visible part is boxed, its source starts inside the plane. */
    fill(&info);
    struct render3d_window left = {.x = -20, .y = 10, .count = 1, .box = {{0, 10, 300, 100}}};
    assert(!drm_present_window(s, 10, &p, &engine.fb, &left) && hw.blits == 1);
    screen_is(&left, 1);
    /* R3D_WINDOW_REPAINT names FRONT, which the synchronous copy left intact: the same picture again. */
    fill(&info); left.flags = R3D_WINDOW_REPAINT;
    assert(!drm_present_window(s, 10, &p, &engine.fb, &left) && hw.blits == 1);
    screen_is(&left, 1);
    printf("SiS 300 window present: two boxes of a window at 100,50 blitted from the client's front or back plane at their "
           "offsets (sisCopyBuffer per cliprect), a window off the left edge from inside its plane, the repaint of FRONT; "
           "every other screen pixel untouched, the 2D/3D register image and SR1E restored PASS\n");

    /* Refusals before any register write or owner section. */
    unsigned writes = hw.writes; enters = hw.enters; fill(&info);
    struct render3d_window bad = w;
    bad.box[1].x2 = 741; assert(drm_present_window(s, 10, &p, &engine.fb, &bad) == -EINVAL);       /* past the window */
    bad = w; bad.box[0].x1 = 99; assert(drm_present_window(s, 10, &p, &engine.fb, &bad) == -EINVAL); /* left of it */
    bad = w; bad.box[0].y2 = 50; assert(drm_present_window(s, 10, &p, &engine.fb, &bad) == -EINVAL); /* empty */
    bad = w; bad.x = 500; bad.count = 1; bad.box[0] = (typeof(bad.box[0])){500, 50, 1025, 100};
    assert(drm_present_window(s, 10, &p, &engine.fb, &bad) == -EINVAL);                             /* past the screen */
    bad = w; bad.count = R3D_WINDOW_BOXES + 1; assert(drm_present_window(s, 10, &p, &engine.fb, &bad) == -EINVAL);
    p.resource = CIUKI_DRM_DEPTH; assert(drm_present_window(s, 10, &p, &engine.fb, &w) == -EINVAL); p.resource = CIUKI_DRM_FRONT;
    struct fb_device other = engine.fb; other.bpp = 16; other.pitch = SCREEN_W * 2;
    assert(drm_present_window(s, 10, &p, &other, &w) == -EACCES);                                   /* another format */
    other = engine.fb; other.generation = 43;
    assert(drm_present_window(s, 10, &p, &other, &w) == -EACCES);                                   /* another generation */
    assert(drm_present_window(s, 11, &p, &engine.fb, &w) == -EACCES);                               /* another process */
    assert(hw.writes == writes && hw.enters == enters && !hw.blits && !device.lost && !device.refused);
    /* The engine refuses a rectangle outside the plane or the screen before touching the hardware. */
    struct sis_mesa_config config = {.width = PLANE_W, .height = PLANE_H, .color_bits = 32, .depth_bits = 24,
        .heap_first = info.heap_first, .heap_bytes = info.heap_bytes, .front = info.front, .back = info.back, .depth = info.depth,
        .color_pitch = info.color_pitch, .depth_pitch = info.depth_pitch, .texture = info.texture, .texture_bytes = info.texture_bytes};
    const uint32_t outside[1][6] = {{600, 0, 0, 0, 100, 10}}, offscreen[1][6] = {{0, 0, 1000, 0, 100, 10}};
    assert(sis3d_mesa_present_rects(&device, &config, &engine.fb, info.front, outside, 1) == -EOPNOTSUPP);
    assert(sis3d_mesa_present_rects(&device, &config, &engine.fb, info.front, offscreen, 1) == -EOPNOTSUPP);
    assert(sis3d_mesa_present_rects(&device, &config, &engine.fb, info.depth, outside, 0) == -EINVAL);
    assert(hw.writes == writes && hw.enters == enters && !hw.blits);
    /* No box (nothing visible, the desktop's finish): the idle and guard proof alone, nothing written. */
    bad = w; bad.count = 0;
    assert(!drm_present_window(s, 10, &p, &engine.fb, &bad) && hw.enters == enters + 1 && hw.writes == writes && !hw.blits);
    printf("SiS 300 window present: boxes past the window or the screen, empty, too many, a depth plane, another format, "
           "generation or process refused before any access; rectangles outside the plane or screen refused by the engine; "
           "no box is the idle and guard proof alone PASS\n");

    /* The full-screen present is the single rectangle at 0,0 (unchanged). */
    fill(&info); a.kind = CIUKI_DRM_PRESENT; a.bytes = 0;
    assert(!drm_dispatch(s, 10, &a, NULL, 0, &engine.fb, true) && hw.blits == 1 && !memcmp(saved, hw.regs, sizeof(saved)));
    struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE_W, PLANE_H}}};
    screen_is(&whole, 1);
    printf("SiS 300 full-screen present: one blit of the whole front plane to the top left (unchanged) PASS\n");

    /* The engine stays busy after the first box's blit: the owner's idle proof fails, the 3D is lost (quarantine). */
    fill(&info); hw.hang_after = 1;
    int e = drm_present_window(s, 10, &p, &engine.fb, &w);
    assert(e == -ETIMEDOUT && hw.blits == 2 && (device.lost || device.refused) && !device.qualified && !hw.locks);
    assert(drm_present_window(s, 10, &p, &engine.fb, &w) == -EACCES);
    printf("SiS 300 window present: an engine that never goes idle after the copy is the owner's fault: 3D lost, "
           "the next request refused PASS\n");
    free(s);
    /* A fresh owner and heap on the 16 bpp desktop (the lost 300 above stays lost). */
    hw.busy = false; hw.hang_after = 0; memset(hw.regs, 0, sizeof(hw.regs)); hw.module = 0x40;
    memset(hw.vram, 0x7d, 0x1000000);
    desktop16();
    hw.busy = false; memset(hw.regs, 0, sizeof(hw.regs)); hw.module = 0x40; memset(hw.vram, 0x7d, 0x1000000);
    convert16();
    free(hw.vram);
    return 0;
}
