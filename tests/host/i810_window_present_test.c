/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuhist round 24 (lead decision 4): the i810/i815 owner's window present
 * at register level. The real dispatcher (drm.c drm_present_window, the
 * shared admission drm_window_boxes_check and translation drm_window_rects),
 * the real mesa_drm.c present_window and i8103d_owner.c
 * i8103d_mesa_present_rects write one GFX_OP_BLT per visible box into the
 * owner's low ring (Linux i810_dma.c i810_dma_dispatch_swap's per-cliprect
 * six dwords), on the frozen owner fixture (i8103d_owner_test.c: MMIO,
 * GTT-backed aperture, a ring that completes at once). The fixture executes
 * no blits, so this test decodes the ring's blits and executes them on the
 * aperture and the visible framebuffer, then compares every screen pixel.
 * The whole-surface present is the one-rectangle case.
 * The fixture's stand-ins for symbols the real i8103d.c and render3d.c
 * define are weak here, so those real definitions are linked (as
 * test_mesa_i810.py does by removing them from its copy). */
#pragma weak i8103d_precision_gate
#pragma weak render3d_device_lost
#pragma weak i8103d_image_layout
#define main frozen_owner_main
#include "i8103d_owner_test.c"
#undef main
#include "src/kernel/drivers/video/drm/drm.h"

#define SCREEN_W 640u
#define SCREEN_H 480u
#define PLANE_W 320u
#define PLANE_H 240u
static unsigned faults;
void kpreempt_point(void) { assert(!depth); }
void i8103d_fault(struct i8103d_device *d, bool charge) { (void)charge; d->lost = true; faults++; }
static bool qualified(void *owner, uint32_t generation)
{
    const struct i8103d_device *d = owner;
    return d == device && d->qualified && !d->lost && generation == 9;
}
static void *window_alloc(void *ctx, size_t n) { (void)ctx; assert(!depth); return calloc(1, n); }
static void window_free(void *ctx, void *p) { (void)ctx; assert(!depth); free(p); }
static uint16_t *screen(void) { return (uint16_t *)framebuffer.mapped; }
static uint8_t *at(uint32_t offset) { assert(offset >= reservation_first && offset < reservation_first + reservation_bytes); return (uint8_t *)aperture + offset - reservation_first; }
/* The blits the last submission wrote at the start of the low ring (before the owner's baseline restore): BR00
 * 0x50c00004, BR13 pitch | 0xcc << 16, BR14 h << 16 | width in bytes, BR09 destination, BR11 source pitch, BR12
 * source; the destination is the visible framebuffer (offset 0), the source the GTT-backed private heap. */
static unsigned execute_ring(void)
{
    const uint32_t *ring = (const uint32_t *)(aperture + 4096);
    unsigned blits = 0;
    for (unsigned i = 0; ring[i] == 0x50c00004u; i += 6, blits++) {
        uint32_t dp = ring[i + 1] & 0xffffu, bytes = ring[i + 2] & 0xffffu, h = ring[i + 2] >> 16;
        uint32_t dst = ring[i + 3], sp = ring[i + 4], src = ring[i + 5];
        assert((ring[i + 1] >> 16) == 0xcc && dp == framebuffer.pitch && !(bytes & 1));
        for (uint32_t y = 0; y < h; y++) {
            assert(dst + y * dp + bytes <= framebuffer.size);
            memcpy((uint8_t *)framebuffer.mapped + dst + y * dp, at(src + y * sp), bytes);
        }
    }
    memset((void *)(aperture + 4096), 0, 65536);
    return blits;
}
static uint16_t pattern(uint32_t x, uint32_t y, uint32_t plane) { return (uint16_t)((x * 7u + y * 13u + 1u) ^ (plane << 14)); }
static const struct ciuki_drm_info *client;
static void fill(void)
{
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) screen()[i] = 0xaaaau;
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < PLANE_W; x++) {
            uint16_t f = pattern(x, y, 1), b = pattern(x, y, 2);
            memcpy(at(client->front + y * client->color_pitch + x * 2), &f, 2);
            memcpy(at(client->back + y * client->color_pitch + x * 2), &b, 2);
        }
    memset((void *)(aperture + 4096), 0, 65536);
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
            assert(screen()[y * SCREEN_W + x] == (inside(w, x, y) ? pattern(x - w->x, y - w->y, plane) : 0xaaaau));
}
static void prepare(void)
{
    setup(); stop_clock = 1; device->qualified = true; device->width = SCREEN_W; device->height = SCREEN_H;
    framebuffer.width = SCREEN_W; framebuffer.height = SCREEN_H; framebuffer.pitch = SCREEN_W * 2; framebuffer.size = SCREEN_W * SCREEN_H * 2;
    framebuffer.bpp = 16; framebuffer.red_size = 5; framebuffer.red_pos = 11; framebuffer.green_size = 6; framebuffer.green_pos = 5;
    framebuffer.blue_size = 5; framebuffer.mapped = calloc(1, framebuffer.size); assert(framebuffer.mapped);
    test_engine.native.fb = framebuffer;
}
int main(void)
{
    setbuf(stdout, NULL); prepare();
    static const struct render3d_backend backend = {.drm = &i810_mesa_drm_driver, .qualified = qualified};
    struct render3d_service *s = calloc(1, sizeof(*s)); assert(s);
    s->backend = &backend; s->device = device; s->generation = 9; s->admission = true;
    s->heap_first = device->heap.range.first; s->heap_end = device->heap.range.first + device->heap.range.bytes;
    s->host = (struct render3d_host){.alloc = window_alloc, .free = window_free};
    assert(!drm_window_open_refused(s));
    /* The window drawable's client: a 320x240 RGB565 plane pair on the 640x480 RGB565 desktop. */
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .token = 4, .generation = 9, .width = PLANE_W, .height = PLANE_H,
        .format = 16, .levels = 16, .bytes = sizeof(info)};
    assert(!drm_dispatch(s, 10, &a, &info, sizeof(info), &framebuffer, true) && info.driver == 4 && !borrowed && !depth && !faults);
    client = &info;
    fill();
    /* A window at 100,50 whose lower right part is covered: two boxes. */
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 260, 290}, {260, 50, 420, 170}}};
    struct ciuki_w32_render3d_args p = a; p.kind = CIUKI_DRM_PRESENT_WINDOW; p.bytes = 0; p.resource = CIUKI_DRM_FRONT;
    unsigned publications_before = publications;
    assert(!drm_present_window(s, 10, &p, &framebuffer, &w));
    assert(!borrowed && !depth && !faults && publications > publications_before && execute_ring() == 2);
    assert(registers[(IRING + 12) / 4] == 0xf001 && registers[HWS_PGA / 4] == 0x12345000);
    screen_is(&w, 1);
    /* BACK names the back plane. */
    fill(); p.resource = CIUKI_DRM_BACK;
    assert(!drm_present_window(s, 10, &p, &framebuffer, &w) && execute_ring() == 2);
    screen_is(&w, 2);
    p.resource = CIUKI_DRM_FRONT;
    /* A window partly off the left edge: only the visible part is boxed, its source starts inside the plane. */
    fill();
    struct render3d_window left = {.x = -20, .y = 10, .count = 1, .box = {{0, 10, 200, 100}}};
    assert(!drm_present_window(s, 10, &p, &framebuffer, &left) && execute_ring() == 1);
    screen_is(&left, 1);
    /* R3D_WINDOW_REPAINT names FRONT, which the synchronous copy left intact: the same picture again. */
    fill(); left.flags = R3D_WINDOW_REPAINT;
    assert(!drm_present_window(s, 10, &p, &framebuffer, &left) && execute_ring() == 1);
    screen_is(&left, 1);
    printf("i810 window present: two boxes of a window at 100,50 blitted from the client's front or back plane at their "
           "offsets (i810_dma_dispatch_swap per cliprect, GFX_OP_BLT), a window off the left edge from inside its plane, "
           "the repaint of FRONT; every other screen pixel untouched, the owner's rings, fences and status page restored PASS\n");

    /* Refusals before any register write or owner section. */
    unsigned writes = register_writes, published = publications; fill();
    struct render3d_window bad = w;
    bad.box[1].x2 = 421; assert(drm_present_window(s, 10, &p, &framebuffer, &bad) == -EINVAL);       /* past the window */
    bad = w; bad.box[0].x1 = 99; assert(drm_present_window(s, 10, &p, &framebuffer, &bad) == -EINVAL); /* left of it */
    bad = w; bad.box[0].y2 = 50; assert(drm_present_window(s, 10, &p, &framebuffer, &bad) == -EINVAL); /* empty */
    bad = w; bad.x = 500; bad.count = 1; bad.box[0] = (typeof(bad.box[0])){500, 50, 641, 100};
    assert(drm_present_window(s, 10, &p, &framebuffer, &bad) == -EINVAL);                            /* past the screen */
    bad = w; bad.count = R3D_WINDOW_BOXES + 1; assert(drm_present_window(s, 10, &p, &framebuffer, &bad) == -EINVAL);
    p.resource = CIUKI_DRM_DEPTH; assert(drm_present_window(s, 10, &p, &framebuffer, &w) == -EINVAL); p.resource = CIUKI_DRM_FRONT;
    struct fb_device other = framebuffer; other.bpp = 32; other.pitch = SCREEN_W * 4; other.red_size = other.green_size = other.blue_size = 8;
    other.red_pos = 16; other.green_pos = 8;
    assert(drm_present_window(s, 10, &p, &other, &w) == -EACCES);   /* a 32-bit desktop: no CPU conversion for windows */
    other = framebuffer; other.green_size = 5; other.red_pos = 10;
    assert(drm_present_window(s, 10, &p, &other, &w) == -EACCES);   /* X1R5G5B5 */
    other = framebuffer; other.generation = 10;
    assert(drm_present_window(s, 10, &p, &other, &w) == -EACCES);   /* another generation */
    assert(drm_present_window(s, 11, &p, &framebuffer, &w) == -EACCES);   /* another process */
    assert(register_writes == writes && publications == published && !depth && !faults && !execute_ring());
    /* The engine refuses a rectangle outside the plane or the screen before touching the hardware. */
    struct i810_mesa_config config = {.chipset = info.chipset, .width = PLANE_W, .height = PLANE_H, .heap_first = info.heap_first,
        .heap_bytes = info.heap_bytes};
    assert(!i810_mesa_plan(&config) && config.front == info.front);
    const uint32_t outside[1][6] = {{300, 0, 0, 0, 40, 10}}, offscreen[1][6] = {{0, 0, 620, 0, 40, 10}};
    assert(i8103d_mesa_present_rects(device, &config, &framebuffer, info.front, outside, 1) == -EOPNOTSUPP);
    assert(i8103d_mesa_present_rects(device, &config, &framebuffer, info.front, offscreen, 1) == -EOPNOTSUPP);
    assert(i8103d_mesa_present_rects(device, &config, &framebuffer, info.depth, outside, 0) == -EINVAL);
    assert(register_writes == writes && publications == published && !depth);
    /* No box (nothing visible, the desktop's finish): the guard proof alone, nothing submitted. */
    bad = w; bad.count = 0;
    assert(!drm_present_window(s, 10, &p, &framebuffer, &bad) && publications == published && !execute_ring() && !depth && !faults);
    printf("i810 window present: boxes past the window or the screen, empty, too many, a depth plane, a 32-bit or 5:5:5 "
           "desktop, another generation or process refused before any access; rectangles outside the plane or screen "
           "refused by the engine; no box is the guard proof alone PASS\n");

    /* The full-screen present is the single rectangle at 0,0 (unchanged: the same six dwords). */
    fill(); a.kind = CIUKI_DRM_PRESENT; a.bytes = 0;
    assert(!drm_dispatch(s, 10, &a, NULL, 0, &framebuffer, true));
    const uint32_t *ring = (const uint32_t *)(aperture + 4096);
    assert(ring[0] == 0x50c00004u && ring[1] == (framebuffer.pitch | 0x00cc0000u) && ring[2] == ((PLANE_H << 16) | PLANE_W * 2u) &&
           ring[3] == 0 && ring[4] == info.color_pitch && ring[5] == info.front && ring[6] != 0x50c00004u);
    assert(execute_ring() == 1);
    struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE_W, PLANE_H}}};
    screen_is(&whole, 1);
    printf("i810 full-screen present: one blit of the whole front plane to the top left (unchanged dwords) PASS\n");

    /* The ring never completes the copy: the owner's fault (i8103d_fault), the 3D is lost, the ring kept. */
    fill(); hang_ring = 1;
    int e = drm_present_window(s, 10, &p, &framebuffer, &w);
    assert(e == -EIO && faults == 1 && device->lost && borrowed && !depth);
    assert(drm_present_window(s, 10, &p, &framebuffer, &w) == -EACCES);
    printf("i810 window present: a ring that never completes the copy is the owner's fault: 3D lost, the ring retained, "
           "the next request refused PASS\n");
    return 0;
}
