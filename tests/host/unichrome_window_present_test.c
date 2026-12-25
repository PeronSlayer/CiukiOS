/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 24 (lead decision 4): the Unichrome owner's window
 * present at register level. The real dispatcher (drm.c drm_present_window,
 * the shared admission drm_window_boxes_check and translation
 * drm_window_rects), the real mesa_owner.c present_window and
 * unichrome3d_backend.c uc3d_mesa_present_rects program one 2D copy per
 * visible box (Mesa 7.11.2 via_ioctl.c viaDoSwapBuffers per cliprect, in
 * xf86-video-openchrome 0.6.0 via_exa_h2.c viaExaCopy_H2's SRCPOS / DSTPOS
 * form) from the client's private plane to the scanout, on the qualified
 * owner of the shared silicon model (unichrome3d_fake.h). The model's copy
 * ignores the position registers, so this test decodes the copy itself
 * (positions included) and compares every screen pixel. The whole-surface
 * present is the one-rectangle case. */
#include <ciuki/kernel.h>
#include "unichrome3d_fake.h"
#include "src/kernel/drivers/video/unichrome/mesa_drm.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/unichrome/via_drm/uc_via_drm.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
/* fx-viadrm (installed line): mesa_owner.c also drives the complete Linux VIA DRM module once the engine has a DRM
 * master (engine->drm_start). This harness's engine has none, so the client stays on the PIO port (m->file NULL)
 * and the module's entry points are never reached; the reply size is the PIO port's (mesa_drm.c). */
struct uc_via_file *uc_via_open(struct uc_via_device *d, struct uc_mesa_drm *pio) { (void)d; (void)pio; abort(); }
int uc_via_close(struct uc_via_file *f) { (void)f; abort(); }
void *uc_via_sarea(struct uc_via_device *d) { (void)d; abort(); }
int uc_via_wait_vblank(struct uc_via_file *f, uint32_t wire[4]) { (void)f; (void)wire; abort(); }
int uc_via_wire(struct uc_via_file *f, unsigned command, void *record, uint32_t bytes, uint32_t data_address,
                uint32_t data_bytes, const struct uc_mesa_user *user)
{ (void)f; (void)command; (void)record; (void)bytes; (void)data_address; (void)data_bytes; (void)user; abort(); }
/* fx-chromerec Part 7: mesa_owner.c's holder UNLOCK (drm_driver.unlock) needs a module file, which a PIO client lacks. */
int uc_via_native_unlock(struct uc_via_file *f, uint32_t context) { (void)f; (void)context; abort(); }
uint32_t uc_via_reply_bytes(unsigned command, uint32_t bytes) { return uc_mesa_reply_bytes(command, NULL, bytes); }
void uc_via_poll(struct uc_via_device *d) { (void)d; abort(); }
void uc_via_stats_get(const struct uc_via_device *d, struct uc_via_stats *s)
{ (void)d; (void)s; abort(); } /* No complete-module device exists in this PIO fixture. */

#define SCREEN_W 256u
#define SCREEN_H 192u
#define PLANE_W 128u
#define PLANE_H 96u
static const struct render3d_host host = {&uc_fake, uc_alloc, uc_free, uc_clock, 0};
static unsigned copies, hang_after, copy_bytes = 4;
/* The 2D copy with positions: SRCPOS / DSTPOS y << 16 | x on SRCBASE / DSTBASE (8-byte units), PITCH source pitch / 8
 * in bits 14:0 and destination pitch / 8 in bits 30:16, DIMENSION (h - 1) << 16 | (w - 1). */
static void write_reg(void *ctx, unsigned reg, uint32_t value)
{
    struct uc_fake *f = ctx;
    if (reg != UC_CMD || value != UC_COPY) { uc_write(ctx, reg, value); return; }
    f->writes++; f->regs[reg / 4] = value; f->copies++; copies++;
    unsigned bytes = (f->regs[UC_MODE / 4] & 0x300) == 0x100 ? 2 : 4;
    unsigned w = (f->regs[UC_DIM / 4] & 65535) + 1, h = (f->regs[UC_DIM / 4] >> 16) + 1;
    unsigned dp = ((f->regs[UC_PITCH / 4] >> 16) & 0x7fff) * 8, sp = (f->regs[UC_PITCH / 4] & 0x7fff) * 8;
    unsigned sx = f->regs[UC_SRC / 4] & 65535, sy = f->regs[UC_SRC / 4] >> 16, dx = f->regs[UC_DST / 4] & 65535, dy = f->regs[UC_DST / 4] >> 16;
    uint32_t dst = f->regs[UC_DSTBASE / 4] << 3, src = f->regs[UC_SRCBASE / 4] << 3;
    assert(bytes == copy_bytes && (f->regs[UC_PITCH / 4] & 0x80000000u));
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++)
            uc_memwrite(f, dst + (dy + y) * dp + (dx + x) * bytes, uc_memread(f, src + (sy + y) * sp + (sx + x) * bytes, bytes), bytes);
    if (hang_after && copies >= hang_after) f->busy = true;
}
/* The 2D bank as the owner saves and restores it (UC_CMD is a trigger, not state). */
static int bank_is(const uint32_t *saved) { return !memcmp(saved + 1, uc_fake.regs + 1, sizeof(uc_fake.regs) - 4); }
static uint32_t pattern(uint32_t x, uint32_t y, uint32_t plane) { return (x * 7u + y * 13u + 1u) ^ (plane << 24); }
static const struct ciuki_drm_info *client;
static void fill(void)
{
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) uc_memwrite(&uc_fake, i * 4, 0xaaaaaaaau, 4);
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < PLANE_W; x++) {
            uc_memwrite(&uc_fake, client->front + y * client->color_pitch + x * 4, pattern(x, y, 1), 4);
            uc_memwrite(&uc_fake, client->back + y * client->color_pitch + x * 4, pattern(x, y, 2), 4);
        }
    copies = 0;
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
            assert(uc_memread(&uc_fake, (y * SCREEN_W + x) * 4, 4) == (inside(w, x, y) ? pattern(x - w->x, y - w->y, plane) : 0xaaaaaaaau));
}
/* fx-gpuhist round 25 (lead decision 3): the owner on an R5G6B5 16 bpp desktop. The client renders RGB565 (Mesa 7.11.2
 * via_screen.c viaFillInModes at 16 bits) in planes of pitch buffer_align(w) << 1 (via_context.c, 32-byte multiples);
 * every box is one copy in the 16-bit engine mode (via_ioctl.c viaBlit case 16: VIA_GEM_16bpp), PITCH bytes / 8.
 * Decision 7: a desktop pitch that is not a multiple of 8 (the CRTC offset unit; openchrome via_exa_h2.c
 * viaExaPrepareCopy_H2 refuses such a destination) is not a format the owner qualifies on. */
#define PLANE16_W 117u
static uint16_t pattern16(uint32_t x, uint32_t y, uint32_t plane) { return (uint16_t)((x * 7u + y * 13u + 1u) ^ (plane << 13)); }
static void fill16(void)
{
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) uc_memwrite(&uc_fake, i * 2, 0xaaaau, 2);
    for (uint32_t y = 0; y < PLANE_H; y++)
        for (uint32_t x = 0; x < PLANE16_W; x++) {
            uc_memwrite(&uc_fake, client->front + y * client->color_pitch + x * 2, pattern16(x, y, 1), 2);
            uc_memwrite(&uc_fake, client->back + y * client->color_pitch + x * 2, pattern16(x, y, 2), 2);
        }
    copies = 0;
}
static void screen16_is(const struct render3d_window *w, uint32_t plane)
{
    for (uint32_t y = 0; y < SCREEN_H; y++)
        for (uint32_t x = 0; x < SCREEN_W; x++)
            assert(uc_memread(&uc_fake, (y * SCREEN_W + x) * 2, 2) == (inside(w, x, y) ? pattern16(x - w->x, y - w->y, plane) : 0xaaaau));
}
static void desktop16(void)
{
    uc_prepare(SCREEN_W, SCREEN_H);
    uc_framebuffer.bpp = 16; uc_framebuffer.pitch = SCREEN_W * 2; uc_framebuffer.size = SCREEN_W * SCREEN_H * 2;
    uc_framebuffer.red_size = 5; uc_framebuffer.red_pos = 11; uc_framebuffer.green_size = 6; uc_framebuffer.green_pos = 5;
    uc_framebuffer.blue_size = 5;
    assert(uc3d_framebuffer_format(&uc_framebuffer));
    struct fb_device probe = uc_framebuffer;
    probe.green_size = 5; probe.red_pos = 10; assert(!uc3d_framebuffer_format(&probe));             /* 5:5:5: no upstream visual */
    probe = uc_framebuffer; probe.pitch += 2; probe.size += SCREEN_H * 2; assert(!uc3d_framebuffer_format(&probe)); /* pitch & 7 */
    probe = uc_framebuffer; probe.pitch -= 2; assert(!uc3d_framebuffer_format(&probe));             /* shorter than a row */
    assert(!uc3d_probe(&uc_device, &host)); uc_device.mesa_chipset = 0x3122;
    uc_engine.io.write = write_reg; copy_bytes = 2;
    uc_fake.scanout_bytes = uc_framebuffer.size; uc_fake.scanout = calloc(1, uc_fake.scanout_bytes); assert(uc_fake.scanout);
    struct render3d_service *s = calloc(1, sizeof(*s)); assert(s);
    render3d_init(s, &host, 42, uc3d_backend(), &uc_device, uc_device.heap);
    assert(uc3d_backend()->qualified(&uc_device, 42));
    struct ciuki_drm_info info;
    /* A 32-bit client on the 16 bpp desktop is refused (no conversion); the 16-bit QUERY and OPEN are served. */
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_QUERY, .token = 9, .generation = 42, .width = PLANE16_W, .height = PLANE_H,
        .format = 32, .levels = 24, .bytes = sizeof(info)};
    assert(drm_dispatch(s, 7, &a, &info, sizeof(info), &uc_framebuffer, true) == -EOPNOTSUPP && !uc_allocations);
    a.format = 16; a.levels = 16;
    assert(!drm_dispatch(s, 7, &a, &info, sizeof(info), &uc_framebuffer, true) && info.color_bits == 16 && info.depth_bits == 16);
    assert(info.color_pitch == 256 && info.depth_pitch == 256);   /* buffer_align(117) << 1 = 128 << 1 */
    a.kind = CIUKI_DRM_OPEN;
    assert(!drm_dispatch(s, 7, &a, &info, sizeof(info), &uc_framebuffer, true) && info.driver == 5 && a.context == 1);
    client = &info;
    fill16();
    uint32_t saved[0x500 / 4]; memcpy(saved, uc_fake.regs, sizeof(saved));
    struct render3d_window w = {.x = 40, .y = 30, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{40, 30, 104, 126}, {104, 30, 157, 78}}};
    struct ciuki_w32_render3d_args p = a; p.kind = CIUKI_DRM_PRESENT_WINDOW; p.bytes = 0; p.resource = CIUKI_DRM_FRONT;
    assert(!drm_present_window(s, 7, &p, &uc_framebuffer, &w));
    assert(copies == 2 && bank_is(saved) && !uc_device.lost && !uc_device.dirty && uc_engine.cpu_safe);
    screen16_is(&w, 1);
    fill16(); p.resource = CIUKI_DRM_BACK;
    assert(!drm_present_window(s, 7, &p, &uc_framebuffer, &w) && copies == 2);
    screen16_is(&w, 2);
    /* The full-screen present (PRESENT_PLANE FRONT) of the 16-bit plane. */
    fill16(); a.kind = CIUKI_DRM_PRESENT; a.bytes = 0;
    assert(!drm_dispatch(s, 7, &a, NULL, 0, &uc_framebuffer, true) && copies == 1 && bank_is(saved));
    struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE16_W, PLANE_H}}};
    screen16_is(&whole, 1);
    /* A 32 bpp screen for the 16-bit client, and the desktop pitch rule: refused before any access. */
    unsigned writes = uc_fake.writes, locks = uc_fake.locks; p.resource = CIUKI_DRM_FRONT;
    struct fb_device other = uc_framebuffer; other.bpp = 32; other.pitch = SCREEN_W * 4;
    assert(drm_present_window(s, 7, &p, &other, &w) == -EACCES);
    /* Decision 7 at the engine: a screen whose pitch the PITCH register cannot hold (pitch & 7, refused by openchrome
     * viaExaPrepareCopy_H2) is refused before the owner section even when the owner's own desktop qualifies. */
    struct uc_mesa_config config = {.chipset = 0x3122, .width = PLANE16_W, .height = PLANE_H, .color_bits = 16, .depth_bits = 16,
        .heap_first = info.heap_first, .heap_bytes = info.heap_bytes, .front = info.front, .back = info.back, .depth = info.depth,
        .color_pitch = info.color_pitch, .depth_pitch = info.depth_pitch, .texture = info.texture, .texture_bytes = info.texture_bytes};
    const uint32_t one[1][6] = {{0, 0, 0, 0, 16, 16}};
    other = uc_framebuffer; other.pitch = SCREEN_W * 2 + 4; other.size = other.pitch * SCREEN_H;
    assert(uc3d_mesa_present_rects(&uc_device, &config, &other, info.front, one, 1) == -EOPNOTSUPP);
    other.pitch = SCREEN_W * 2 + 8; other.size = other.pitch * SCREEN_H;   /* an 8-byte multiple is held */
    assert(!uc3d_mesa_present_rects(&uc_device, &config, &other, info.front, one, 0));
    writes = uc_fake.writes; locks = uc_fake.locks; copies = 0;
    uc_framebuffer.pitch = SCREEN_W * 2 + 2; uc_framebuffer.size = uc_framebuffer.pitch * SCREEN_H;
    assert(!uc3d_backend()->qualified(&uc_device, 42));
    assert(drm_present_window(s, 7, &p, &uc_framebuffer, &w) == -EACCES);
    assert(uc_fake.writes == writes && uc_fake.locks == locks && !copies);
    uc_framebuffer.pitch = SCREEN_W * 2; uc_framebuffer.size = uc_framebuffer.pitch * SCREEN_H;
    /* fx-gpuhist round 26 (lead decision 2): no conversion path is reachable. A 5:5:5 desktop is never qualified (the
     * engine's own screen), and a 5:5:5 screen handed to a qualified owner is refused before any access: the 2D copy
     * cannot convert, so no unconverted frame can reach the screen (unichrome3d_backend.c layout_held). */
    struct fb_device d555 = uc_framebuffer;
    d555.red_pos = 10; d555.green_size = 5;
    fill16(); writes = uc_fake.writes; locks = uc_fake.locks; copies = 0;
    assert(drm_present_window(s, 7, &p, &d555, &w) == -EACCES);
    assert(uc3d_mesa_present_rects(&uc_device, &config, &d555, info.front, one, 1) == -EACCES);
    a.kind = CIUKI_DRM_PRESENT; a.bytes = 0;
    assert(drm_dispatch(s, 7, &a, NULL, 0, &d555, true) == -EACCES);
    assert(uc_fake.writes == writes && uc_fake.locks == locks && !copies);
    for (uint32_t i = 0; i < SCREEN_W * SCREEN_H; i++) assert(uc_memread(&uc_fake, i * 2, 2) == 0xaaaau);
    uc_framebuffer.red_pos = 10; uc_framebuffer.green_size = 5;   /* the desktop itself 5:5:5 */
    assert(!uc3d_backend()->qualified(&uc_device, 42));
    assert(drm_present_window(s, 7, &p, &d555, &w) == -EACCES && uc_fake.writes == writes && !copies);
    uc_framebuffer.red_pos = 11; uc_framebuffer.green_size = 6;
    assert(uc3d_backend()->qualified(&uc_device, 42));
    assert(!drm_close_service(s) && !s->drm && !uc_allocations);
    free(uc_fake.scanout); uc_fake.scanout = NULL; free(s); copy_bytes = 4; client = NULL;
    uc_finish();
    printf("Unichrome on an R5G6B5 16 bpp desktop: owner qualified, 32-bit client refused, 16-bit QUERY/OPEN with the "
           "buffer_align pitch of an odd width (256), two window boxes and the full-screen present copied in the 16-bit "
           "engine mode from the front or back plane, other pixels untouched, bank restored; a 32 bpp screen, a 5:5:5 desktop "
           "and a desktop pitch that is not a multiple of 8 refused PASS\n");
}
int main(void)
{
    setbuf(stdout, NULL);
    desktop16();
    uc_prepare(SCREEN_W, SCREEN_H);
    assert(!uc3d_probe(&uc_device, &host)); uc_device.mesa_chipset = 0x3122;
    uc_engine.io.write = write_reg;
    uc_fake.scanout_bytes = uc_framebuffer.size; uc_fake.scanout = calloc(1, uc_fake.scanout_bytes); assert(uc_fake.scanout);
    struct render3d_service *s = calloc(1, sizeof(*s)); assert(s);
    render3d_init(s, &host, 42, uc3d_backend(), &uc_device, uc_device.heap);
    assert(!drm_window_open_refused(s));
    /* The window drawable's client: a 128x96 XRGB8888 plane pair on the 256x192 desktop of the same format. */
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .token = 9, .generation = 42, .width = PLANE_W, .height = PLANE_H,
        .format = 32, .levels = 24, .bytes = sizeof(info)};
    assert(!drm_dispatch(s, 7, &a, &info, sizeof(info), &uc_framebuffer, true) && info.driver == 5 && a.context == 1);
    client = &info;
    fill();
    uint32_t saved[0x500 / 4]; memcpy(saved, uc_fake.regs, sizeof(saved));
    /* A window at 40,30 whose lower right part is covered: two boxes. */
    struct render3d_window w = {.x = 40, .y = 30, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{40, 30, 104, 126}, {104, 30, 168, 78}}};
    struct ciuki_w32_render3d_args p = a; p.kind = CIUKI_DRM_PRESENT_WINDOW; p.bytes = 0; p.resource = CIUKI_DRM_FRONT;
    unsigned locks = uc_fake.locks;
    assert(!drm_present_window(s, 7, &p, &uc_framebuffer, &w));
    assert(copies == 2 && uc_fake.locks == locks + 1 && uc_fake.unlocks == uc_fake.locks && uc_engine.cpu_safe);
    assert(bank_is(saved) && !uc_device.lost && !uc_device.dirty);
    screen_is(&w, 1);
    /* BACK names the back plane. */
    fill(); p.resource = CIUKI_DRM_BACK;
    assert(!drm_present_window(s, 7, &p, &uc_framebuffer, &w) && copies == 2);
    screen_is(&w, 2);
    p.resource = CIUKI_DRM_FRONT;
    /* A window partly off the left edge: only the visible part is boxed, its source starts inside the plane. */
    fill();
    struct render3d_window left = {.x = -20, .y = 10, .count = 1, .box = {{0, 10, 100, 60}}};
    assert(!drm_present_window(s, 7, &p, &uc_framebuffer, &left) && copies == 1);
    screen_is(&left, 1);
    /* R3D_WINDOW_REPAINT names FRONT, which the synchronous copy left intact: the same picture again. */
    fill(); left.flags = R3D_WINDOW_REPAINT;
    assert(!drm_present_window(s, 7, &p, &uc_framebuffer, &left) && copies == 1);
    screen_is(&left, 1);
    printf("Unichrome window present: two boxes of a window at 40,30 copied from the client's front or back plane at their "
           "offsets (viaDoSwapBuffers per cliprect, SRCPOS/DSTPOS), a window off the left edge from inside its plane, the "
           "repaint of FRONT; every other screen pixel untouched, the 2D bank restored and read back PASS\n");

    /* Refusals before any register write or owner section. */
    unsigned writes = uc_fake.writes; locks = uc_fake.locks; fill();
    struct render3d_window bad = w;
    bad.box[1].x2 = 169; assert(drm_present_window(s, 7, &p, &uc_framebuffer, &bad) == -EINVAL);       /* past the window */
    bad = w; bad.box[0].x1 = 39; assert(drm_present_window(s, 7, &p, &uc_framebuffer, &bad) == -EINVAL); /* left of it */
    bad = w; bad.box[0].y2 = 30; assert(drm_present_window(s, 7, &p, &uc_framebuffer, &bad) == -EINVAL); /* empty */
    bad = w; bad.x = 200; bad.count = 1; bad.box[0] = (typeof(bad.box[0])){200, 30, 257, 40};
    assert(drm_present_window(s, 7, &p, &uc_framebuffer, &bad) == -EINVAL);                             /* past the screen */
    bad = w; bad.count = R3D_WINDOW_BOXES + 1; assert(drm_present_window(s, 7, &p, &uc_framebuffer, &bad) == -EINVAL);
    p.resource = CIUKI_DRM_DEPTH; assert(drm_present_window(s, 7, &p, &uc_framebuffer, &w) == -EINVAL); p.resource = CIUKI_DRM_FRONT;
    struct fb_device other = uc_framebuffer; other.bpp = 16; other.pitch = SCREEN_W * 2;
    assert(drm_present_window(s, 7, &p, &other, &w) == -EACCES);                                   /* another format */
    other = uc_framebuffer; other.generation = 43;
    assert(drm_present_window(s, 7, &p, &other, &w) == -EACCES);                                   /* another generation */
    assert(drm_present_window(s, 8, &p, &uc_framebuffer, &w) == -EACCES);                          /* another process */
    assert(uc_fake.writes == writes && uc_fake.locks == locks && !copies && !uc_device.lost);
    /* The engine refuses a rectangle outside the plane or the screen before touching the hardware. */
    struct uc_mesa_config config = {.chipset = 0x3122, .width = PLANE_W, .height = PLANE_H, .color_bits = 32, .depth_bits = 24,
        .heap_first = info.heap_first, .heap_bytes = info.heap_bytes, .front = info.front, .back = info.back, .depth = info.depth,
        .color_pitch = info.color_pitch, .depth_pitch = info.depth_pitch, .texture = info.texture, .texture_bytes = info.texture_bytes};
    const uint32_t outside[1][6] = {{100, 0, 0, 0, 40, 10}}, offscreen[1][6] = {{0, 0, 230, 0, 40, 10}};
    assert(uc3d_mesa_present_rects(&uc_device, &config, &uc_framebuffer, info.front, outside, 1) == -EOPNOTSUPP);
    assert(uc3d_mesa_present_rects(&uc_device, &config, &uc_framebuffer, info.front, offscreen, 1) == -EOPNOTSUPP);
    assert(uc3d_mesa_present_rects(&uc_device, &config, &uc_framebuffer, info.depth, outside, 0) == -EINVAL);
    assert(uc_fake.writes == writes && uc_fake.locks == locks && !copies);
    /* No box (nothing visible, the desktop's finish): the guard proof and idle drain alone, nothing written. */
    bad = w; bad.count = 0;
    assert(!drm_present_window(s, 7, &p, &uc_framebuffer, &bad) && uc_fake.locks == locks + 1 && uc_fake.writes == writes && !copies);
    printf("Unichrome window present: boxes past the window or the screen, empty, too many, a depth plane, another format, "
           "generation or process refused before any access; rectangles outside the plane or screen refused by the engine; "
           "no box is the guard proof and idle drain alone PASS\n");

    /* The full-screen present is the single rectangle at 0,0 (unchanged). */
    fill(); a.kind = CIUKI_DRM_PRESENT; a.bytes = 0;
    assert(!drm_dispatch(s, 7, &a, NULL, 0, &uc_framebuffer, true) && copies == 1 && bank_is(saved));
    struct render3d_window whole = {.x = 0, .y = 0, .count = 1, .box = {{0, 0, PLANE_W, PLANE_H}}};
    screen_is(&whole, 1);
    printf("Unichrome full-screen present: one copy of the whole front plane to the top left (unchanged) PASS\n");

    /* The engine stays busy after the first box's copy: no idle proof even after the restoration allowance, the 3D is lost. */
    fill(); hang_after = 1;
    int e = drm_present_window(s, 7, &p, &uc_framebuffer, &w);
    assert(e == -ETIMEDOUT && copies == 1 && (uc_device.lost || uc_device.refused) && !uc_device.qualified);
    assert(uc_fake.unlocks == uc_fake.locks);
    assert(drm_present_window(s, 7, &p, &uc_framebuffer, &w) == -EACCES);
    printf("Unichrome window present: an engine that never goes idle after a copy is the owner's fault: 3D lost, "
           "the next request refused PASS\n");
    return 0;
}
