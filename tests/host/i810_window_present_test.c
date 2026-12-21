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
/* fx-intelops round 4 item 3: mesa_drm.c opens a client of the live i810
 * DRM module first (i810/mesa_module.h). This fixture covers the native
 * owner path, with no X DRI1 master, so the module answers as it does
 * without one (-ENODEV) and never hands out a client; tests/host/
 * i810_drm_test.c runs the module transport itself. */
#include "src/kernel/drivers/video/i810/mesa_module.h"
int i810_mesa_module_query(struct i810_mesa_module_screen *s) {(void)s;return -ENODEV;}
int i810_mesa_module_open(struct i810_mesa_module **c,struct i810_mesa_module_screen *s) {(void)s;*c=NULL;return -ENODEV;}
int i810_mesa_module_close(struct i810_mesa_module *c) {(void)c;assert(!"no module client");return -EINVAL;}
void i810_mesa_module_discard(struct i810_mesa_module *c) {if(c)assert(!"no module client");}   /* round 11 */
int i810_mesa_module_control(struct i810_mesa_module *c,unsigned command,void *data,uint32_t bytes)
{(void)c;(void)command;(void)data;(void)bytes;assert(!"no module client");return -EINVAL;}
int i810_mesa_module_access(struct i810_mesa_module *c,uint32_t offset,void *data,uint32_t bytes,bool write)
{(void)c;(void)offset;(void)data;(void)bytes;(void)write;assert(!"no module client");return -EINVAL;}
int i810_mesa_module_present(struct i810_mesa_module *c,bool back,const struct i810_mesa_surface *fb,const uint32_t (*rect)[6],unsigned count)
{(void)c;(void)back;(void)fb;(void)rect;(void)count;assert(!"no module client");return -EINVAL;}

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

/* fx-gpuhist round 26: the conversion tests. The ring reads of the owner's idle wait go through a wrapper that keeps the
 * engine busy for a few polls and, at each, proves the screen is still untouched: the CPU read of the plane and the
 * write of the screen come after the wait. */
static uint32_t (*real_read)(void *, unsigned, uint32_t);
static unsigned busy_left, busy_polls, dirty_while_busy;
static uint32_t wrapped_read(void *ctx, unsigned width, uint32_t reg)
{
    uint32_t v = real_read(ctx, width, reg);
    if (reg == LRING + 4 && busy_left) {
        busy_left--; busy_polls++;
        for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) if (screen()[i] != 0xaaaau) dirty_while_busy++;
        return v ^ 0x10u;
    }
    return v;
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
static void screen_converted(const struct render3d_window *w, uint32_t plane, unsigned mode)
{
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++) {
            uint16_t src = pattern(x - w->x, y - w->y, plane);
            uint16_t want = !inside(w, x, y) ? 0xaaaau : mode == DRM_CONVERT_0565_TO_1555 ? drm_pixel_0565_to_1555(src) : src;
            assert(screen()[y * SCREEN_W + x] == want);
        }
}
static void run_conversion(struct render3d_service *s, struct ciuki_w32_render3d_args *a, struct ciuki_w32_render3d_args *p,
                           const struct ciuki_drm_info *info)
{
    struct fb_device x555 = framebuffer, saved = framebuffer;
    x555.green_size = 5; x555.red_pos = 10; x555.green_pos = 5;
    assert(drm_frame_conversion(&x555, false) == DRM_CONVERT_0565_TO_1555);
    real_read = test_engine.native.io.read; test_engine.native.io.read = wrapped_read;
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 260, 290}, {260, 50, 420, 170}}};
    for (unsigned bpp = 16; bpp >= 15; bpp--) {
        x555.bpp = bpp;
        /* PRESENT_WINDOW, FRONT then BACK, then a window off the left edge and the repaint */
        for (unsigned plane = 1; plane <= 2; plane++) {
            fill(); p->resource = plane == 1 ? CIUKI_DRM_FRONT : CIUKI_DRM_BACK;
            unsigned writes = register_writes, published = publications; busy_left = 3; busy_polls = dirty_while_busy = 0;
            assert(!drm_present_window(s, 10, p, &x555, &w));
            assert(busy_polls == 3 && !dirty_while_busy);                       /* the wait came before any screen store */
            assert(register_writes == writes && publications == published);     /* no blit, no ring write, no restore */
            assert(!borrowed && !depth && !faults && !execute_ring());
            screen_converted(&w, plane, DRM_CONVERT_0565_TO_1555);
        }
        p->resource = CIUKI_DRM_FRONT;
        fill(); struct render3d_window left = {.x = -20, .y = 10, .count = 1, .box = {{0, 10, 200, 100}}};
        assert(!drm_present_window(s, 10, p, &x555, &left) && !execute_ring());
        screen_converted(&left, 1, DRM_CONVERT_0565_TO_1555);
        fill(); left.flags = R3D_WINDOW_REPAINT;
        assert(!drm_present_window(s, 10, p, &x555, &left) && !execute_ring());
        screen_converted(&left, 1, DRM_CONVERT_0565_TO_1555);
        /* PRESENT and PRESENT_PLANE: the whole plane at 0,0 */
        struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE_W, PLANE_H}}};
        fill(); a->kind = CIUKI_DRM_PRESENT; a->bytes = 0;
        unsigned writes = register_writes; busy_left = 2; busy_polls = dirty_while_busy = 0;
        assert(!drm_dispatch(s, 10, a, NULL, 0, &x555, true) && busy_polls == 2 && !dirty_while_busy);
        assert(register_writes == writes && !execute_ring() && !faults);
        screen_converted(&whole, 1, DRM_CONVERT_0565_TO_1555);
        for (unsigned plane = 1; plane <= 2; plane++) {
            fill(); a->kind = CIUKI_DRM_PRESENT_PLANE; a->resource = plane == 1 ? CIUKI_DRM_FRONT : CIUKI_DRM_BACK;
            assert(!drm_dispatch(s, 10, a, NULL, 0, &x555, true) && register_writes == writes && !execute_ring() && !faults);
            screen_converted(&whole, plane, DRM_CONVERT_0565_TO_1555);
        }
        /* the plane's pixels are untouched by the conversion (the CPU only read them) */
        for (uint32_t y = 0; y < PLANE_H; y += 7) for (uint32_t x = 0; x < PLANE_W; x += 5) {
            uint16_t f; memcpy(&f, at(info->front + y * info->color_pitch + x * 2), 2);
            assert(f == pattern(x, y, 1));
        }
    }
    /* no box: the guard proof alone, still nothing converted or submitted */
    fill(); struct render3d_window none = w; none.count = 0; unsigned writes = register_writes;
    assert(!drm_present_window(s, 10, p, &x555, &none) && register_writes == writes && !faults);
    screen_converted(&none, 1, DRM_CONVERT_0565_TO_1555);
    /* the layouts equal: the blitter's path as before (two blits, converted nothing) */
    fill(); busy_left = 0;
    assert(!drm_present_window(s, 10, p, &saved, &w) && execute_ring() == 2);
    screen_is(&w, 1);
    printf("i810 window present on a 5:5:5 desktop (16 and 15 bpp): the owner waits for the ring (3 busy polls, screen still "
           "untouched), then drm_convert_copy converts the front or back plane's boxes, the whole present and present_plane "
           "(5:6:5 -> 5:5:5, every other pixel untouched, plane unchanged), no blit, no register write, a 5:6:5 desktop keeps "
           "the blitter PASS\n");
    test_engine.native.io.read = real_read;
}
static void convert_hang(const struct ciuki_drm_info *info)
{
    struct fb_device x555;
    /* an engine that never goes idle: the wait times out as the blit's would, the owner's fault, the screen unread/unwritten */
    prepare(); x555 = framebuffer; x555.green_size = 5; x555.red_pos = 10; real_read = test_engine.native.io.read; test_engine.native.io.read = wrapped_read;
    struct i810_mesa_config config = {.chipset = info->chipset, .width = PLANE_W, .height = PLANE_H, .heap_first = info->heap_first,
        .heap_bytes = info->heap_bytes};
    assert(!i810_mesa_plan(&config));
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) screen()[i] = 0xaaaau;
    static const uint32_t one[1][6] = {{0, 0, 0, 0, 64, 64}};
    busy_left = ~0u; faults = 0;
    int e = i8103d_mesa_present_rects(device, &config, &x555, info->front, one, 1);
    assert(e == -ETIMEDOUT && faults == 1 && device->lost && !depth);
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) assert(screen()[i] == 0xaaaau);
    printf("i810 window present on a 5:5:5 desktop: an engine that never goes idle times out in the owner's wait: its fault "
           "(3D lost), nothing read from the plane or written to the screen PASS\n");
    test_engine.native.io.read = real_read;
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


    /* fx-gpuhist round 26 (lead decision 2): a 5:5:5 desktop gets the converted frame from the family's own copy. */
    run_conversion(s, &a, &p, &info);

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
    other = framebuffer; other.green_size = 5; other.red_pos = 9;
    assert(drm_present_window(s, 10, &p, &other, &w) == -EACCES);   /* neither RGB565 nor X1R5G5B5 */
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
    printf("i810 window present: boxes past the window or the screen, empty, too many, a depth plane, a 32-bit or odd-layout "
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
    convert_hang(&info);
    return 0;
}
