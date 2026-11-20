/* Host test of the CiukiOS event mapping onto the S3 ViRGE DDX port
 * (src/kernel/drivers/video/s3virge/ddx.c) on the register model: shell screen
 * start/stop, published and plain application leases, rectangle, cursor and
 * colour conversions, the arena. SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include "s3virge_ddx_model.h"
#include "../../src/kernel/drivers/video/s3virge/ddx.h"

static unsigned failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); if (a_ != b_) { failures++; \
    fprintf(stderr, "FAIL %s:%d %s = %lld, expected %lld\n", __FILE__, __LINE__, #a, a_, b_); } } while (0)

static struct chip chip;
static struct xddx_services services;
static struct virge_ddx ddx;
static struct virge_arena arena;
static void *arena_alloc(void *ctx, size_t n) { ((struct chip *)ctx)->live_allocs++; return virge_arena_alloc(&arena, n); }
static void arena_free(void *ctx, void *p, size_t bytes) { (void)bytes; if (p) ((struct chip *)ctx)->live_allocs--; virge_arena_free(&arena, p); }

static struct xddx_pci begin(uint16_t device, uint8_t cr36)
{
    chip_init(&chip, device, 4u << 20, cr36);
    memset(&ddx, 0, sizeof(ddx));
    memset(&arena, 0, sizeof(arena));
    services = chip_services_template;
    services.ctx = &chip;
    services.alloc = arena_alloc; services.free = arena_free;
    ddx.services = &services;
    return (struct xddx_pci){.vendor = 0x5333, .device = device, .revision = 1, .bar0 = CHIP_BAR0, .primary = true};
}
static void finish(void)
{
    virge_ddx_close(&ddx);
    CHECK_EQ(chip.live_allocs, 0);
    CHECK_EQ(arena.in_use, 0);
    CHECK(!chip.out_of_bounds && !chip.bad_access && !chip.bad_map);
    chip_free_all(&chip);
}
static struct fb_device frame(unsigned w, unsigned h, unsigned bpp, unsigned green)
{
    struct fb_device f = {.width = w, .height = h, .pitch = w * bpp / 8, .phys = CHIP_BAR0, .mapped = chip.vram,
        .bpp = (uint8_t)bpp, .present = true};
    f.size = f.pitch * h;
    if (bpp == 16) { f.blue_size = 5; f.green_size = (uint8_t)green; f.green_pos = 5; f.red_size = 5; f.red_pos = (uint8_t)(5 + green); }
    else { f.blue_size = f.green_size = f.red_size = 8; f.green_pos = 8; f.red_pos = 16; }
    return f;
}
static unsigned crtc_pitch(void) { return (chip.cr[0x13] | (chip.cr[0x51] & 0x30) << 4) * 8; }
static unsigned crtc_height(void)
{ return (chip.cr[0x12] | (chip.cr[0x07] & 2) << 7 | (chip.cr[0x07] & 0x40) << 3 | (chip.cr[0x5e] & 2) << 9) + 1; }

static void test_arena(void)
{
    struct virge_arena *a = calloc(1, sizeof(*a));
    void *p[64];
    for (unsigned i = 0; i < 64; i++) { p[i] = virge_arena_alloc(a, 100 + i * 37); CHECK(p[i] && !((uintptr_t)p[i] & 7)); memset(p[i], (int)i, 100 + i * 37); }
    for (unsigned i = 0; i < 64; i++) for (unsigned k = 0; k < 100; k++) if (((uint8_t *)p[i])[k] != i) { CHECK(!"arena blocks overlap"); break; }
    for (unsigned i = 0; i < 64; i += 2) virge_arena_free(a, p[i]);
    for (unsigned i = 1; i < 64; i += 2) virge_arena_free(a, p[i]);
    CHECK_EQ(a->in_use, 0);
    void *whole = virge_arena_alloc(a, VIRGE_ARENA_BYTES - 64); /* coalesced back into one block */
    CHECK(whole != NULL);
    CHECK(virge_arena_alloc(a, 4096) == NULL);
    CHECK_EQ(a->refused, 1);
    virge_arena_free(a, whole);
    virge_arena_free(a, whole); /* double free ignored */
    virge_arena_free(a, (void *)&failures); /* foreign pointer ignored */
    CHECK(virge_arena_alloc(a, 0) == NULL && virge_arena_alloc(a, VIRGE_ARENA_BYTES + 1) == NULL);
    CHECK_EQ(a->in_use, 0);
    /* lowmem2: the last free returned the page run; nothing stays resident. */
    CHECK(a->bytes == NULL && a->backings == 2 && a->releases == 2);
    free(a);
}
static void test_describe(void)
{
    struct xddx_pci pci = begin(0x8a01, 0x00);
    struct xddx_layout l;
    struct xddx_mode m;
    struct fb_device f = frame(800, 600, 16, 6);
    CHECK(virge_ddx_describe(pci.device, &f, 4u << 20, &l, &m));
    CHECK_EQ(l.bpp, 16); CHECK_EQ(l.depth, 16); CHECK_EQ(l.pitch_pixels, 800); CHECK_EQ(m.width, 800); CHECK_EQ(m.refresh, 0);
    f = frame(1024, 768, 16, 5);
    CHECK(virge_ddx_describe(pci.device, &f, 4u << 20, &l, &m)); CHECK_EQ(l.depth, 15);
    f = frame(640, 480, 24, 8);
    CHECK(virge_ddx_describe(pci.device, &f, 4u << 20, &l, &m)); CHECK_EQ(l.depth, 24); CHECK_EQ(l.pitch_pixels, 640);
    f = frame(800, 600, 16, 6); f.pitch = 1664; f.size = f.pitch * 600; /* firmware pitch wider than the mode */
    CHECK(virge_ddx_describe(pci.device, &f, 4u << 20, &l, &m)); CHECK_EQ(l.pitch_pixels, 832);
    f = frame(800, 600, 32, 8); CHECK(!virge_ddx_describe(pci.device, &f, 4u << 20, &l, &m)); /* no XAA at 32 bpp */
    f = frame(800, 600, 16, 6); f.red_pos = 0; f.blue_pos = 11; CHECK(!virge_ddx_describe(pci.device, &f, 4u << 20, &l, &m));
    f = frame(801, 600, 16, 6); CHECK(!virge_ddx_describe(pci.device, &f, 4u << 20, &l, &m)); /* not a default mode */
    f = frame(1280, 1024, 24, 8); CHECK(!virge_ddx_describe(pci.device, &f, 2u << 20, &l, &m)); /* memory */
    f = frame(800, 600, 16, 6); f.present = false; CHECK(!virge_ddx_describe(pci.device, &f, 4u << 20, &l, &m));
    CHECK(virge_ddx_device(0x5333, 0x8904) && virge_ddx_device(0x5333, 0x8a13) && !virge_ddx_device(0x5333, 0x8811) && !virge_ddx_device(0x1002, 0x5631));
    CHECK(virge_ddx_app_mode(pci.device, 640, 480, 8, 640, 4u << 20, &l, &m) && l.depth == 8);
    CHECK(virge_ddx_app_mode(pci.device, 800, 600, 16, 1600, 4u << 20, &l, &m) && l.pitch_pixels == 800);
    CHECK(!virge_ddx_app_mode(pci.device, 640, 480, 32, 2560, 4u << 20, &l, &m));
    CHECK_EQ(chip.events, 0); /* all of it read-only */
    finish();
}
static void test_desktop(uint16_t device, uint8_t cr36)
{
    struct xddx_pci pci = begin(device, cr36);
    chip.tracing = true;
    uint8_t firmware_cr[256], firmware_sr[256];
    memcpy(firmware_cr, chip.cr, 256); memcpy(firmware_sr, chip.sr, 256);
    struct fb_device f = frame(800, 600, 16, 6);
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &f, 4u << 20, true), 0);
    CHECK_EQ(crtc_pitch(), 1600); CHECK_EQ(crtc_height(), 600);
    bool trio3d = device == 0x8904, gx2 = device == 0x8a10;
    CHECK_EQ(virge_ddx_capabilities(&ddx), 3);
    /* Rectangles in CiukiOS form; outside the frame nothing is submitted. */
    memset(chip.vram, 0, f.size);
    struct fb_rect r = {10, 20, 30, 40};
    unsigned commands = chip.commands;
    int e = virge_ddx_fill(&ddx, &r, 0xabcd);
    if (trio3d) { CHECK_EQ(e, -EOPNOTSUPP); CHECK_EQ(chip.commands, commands); for (int y = 20; y < 60; y++) for (int x = 10; x < 40; x++) memcpy(chip.vram + y * 1600 + x * 2, "\xcd\xab", 2); }
    else CHECK_EQ(e, 0);
    CHECK(!memcmp(chip.vram + 20 * 1600 + 10 * 2, "\xcd\xab", 2) && !memcmp(chip.vram + 59 * 1600 + 39 * 2, "\xcd\xab", 2));
    CHECK(chip.vram[20 * 1600 + 40 * 2] == 0 && chip.vram[60 * 1600 + 10 * 2] == 0);
    CHECK_EQ(virge_ddx_copy(&ddx, &r, 15, 25), 0); /* overlapping, down-right */
    CHECK(!memcmp(chip.vram + 64 * 1600 + 44 * 2, "\xcd\xab", 2) && chip.vram[65 * 1600 + 44 * 2] == 0);
    const uint8_t bits[8] = {0x80, 0, 0, 0, 0, 0, 0, 0x01};
    struct fb_rect p = {96, 96, 16, 16};
    CHECK_EQ(virge_ddx_pattern(&ddx, &p, bits, 0x1111, 0x2222), 0);
    CHECK(!memcmp(chip.vram + 96 * 1600 + 96 * 2, "\x11\x11", 2) && !memcmp(chip.vram + 96 * 1600 + 97 * 2, "\x22\x22", 2));
    CHECK(!memcmp(chip.vram + 103 * 1600 + 103 * 2, "\x11\x11", 2) && !memcmp(chip.vram + 97 * 1600 + 96 * 2, "\x22\x22", 2));
    commands = chip.commands;
    struct fb_rect out = {790, 0, 20, 4}, below = {0, 598, 4, 4};
    CHECK_EQ(virge_ddx_fill(&ddx, &out, 1), -EOPNOTSUPP);
    CHECK_EQ(virge_ddx_copy(&ddx, &r, 790, 0), -EOPNOTSUPP);
    CHECK_EQ(virge_ddx_pattern(&ddx, &below, bits, 1, 2), -EOPNOTSUPP);
    CHECK_EQ(chip.commands, commands);
    CHECK_EQ(virge_ddx_sync(&ddx), 0);

    /* Cursor: 32x32, leftmost pixel in bit 31; mask 1 opaque, image 1 foreground. */
    struct accel_cursor c = {.foreground = 0xffff, .background = 0x0000};
    for (unsigned y = 0; y < 32; y++) { c.mask[y] = 0xff000000u >> (y % 8) | 1u << y; c.image[y] = 0xaaaaaaaau ^ (y & 1 ? ~0u : 0); }
    CHECK_EQ(virge_ddx_cursor_move(&ddx, 5, 5), -EINVAL); /* no shape yet */
    CHECK_EQ(virge_ddx_cursor_show(&ddx, true), -EINVAL);
    CHECK_EQ(virge_ddx_cursor_set(&ddx, &c), 0);
    const uint8_t *stored = chip.vram + (4u << 20) - 1024;
    bool same = true;
    for (unsigned y = 0; y < 64; y++) for (unsigned pair = 0; pair < 4; pair++) for (unsigned b = 0; b < 2; b++) {
        unsigned byte = pair * 2 + b; /* MSB-first byte of the row */
        uint8_t m = y < 32 && byte < 4 ? (uint8_t)(c.mask[y] >> (24 - 8 * byte)) : 0;
        uint8_t s = y < 32 && byte < 4 ? (uint8_t)((c.image[y] & c.mask[y]) >> (24 - 8 * byte)) : 0;
        if (gx2) m = (uint8_t)~m; /* HARDWARE_CURSOR_INVERT_MASK */
        if (stored[y * 16 + pair * 4 + b] != m || stored[y * 16 + pair * 4 + 2 + b] != s) same = false;
    }
    CHECK(same);
    CHECK_EQ(chip.cursor_fg[0] | chip.cursor_fg[1] << 8, 0xffff); /* 5-6-5 white survives the 8-8-8 round trip */
    CHECK_EQ(chip.cursor_bg[0] | chip.cursor_bg[1] << 8, 0x0000);
    c.foreground = 0x07e0; c.background = 0xf81f;
    CHECK_EQ(virge_ddx_cursor_set(&ddx, &c), 0);
    if (gx2) { /* true-colour stack: 8-8-8, low byte first */
        CHECK_EQ(chip.cursor_fg[0], 0x00); CHECK_EQ(chip.cursor_fg[1], 0xff); CHECK_EQ(chip.cursor_fg[2], 0x00);
        CHECK_EQ(chip.cursor_bg[0], 0xff); CHECK_EQ(chip.cursor_bg[1], 0x00); CHECK_EQ(chip.cursor_bg[2], 0xff);
    } else {
        CHECK_EQ(chip.cursor_fg[0] | chip.cursor_fg[1] << 8, 0x07e0);
        CHECK_EQ(chip.cursor_bg[0] | chip.cursor_bg[1] << 8, 0xf81f);
    }
    CHECK_EQ(virge_ddx_cursor_move(&ddx, 700, 500), 0);
    CHECK_EQ(chip.cr[0x46] << 8 | chip.cr[0x47], 700); CHECK_EQ(chip.cr[0x48] << 8 | chip.cr[0x49], 500);
    CHECK_EQ(virge_ddx_cursor_move(&ddx, -3, -1), 0);
    CHECK_EQ(chip.cr[0x4e], 2); CHECK_EQ(chip.cr[0x4f], 0);
    CHECK_EQ(virge_ddx_cursor_move(&ddx, 4000, 0), -EOPNOTSUPP);
    CHECK_EQ(virge_ddx_cursor_show(&ddx, true), 0); CHECK_EQ(chip.cr[0x45] & 1, 1);
    CHECK_EQ(virge_ddx_dpms(&ddx, 3), 0); CHECK_EQ(chip.sr[0x0d] & 0x50, 0x50);
    CHECK_EQ(virge_ddx_dpms(&ddx, 0), 0); CHECK_EQ(chip.sr[0x0d] & 0x50, 0);

    /* Stop: LeaveVT, the firmware's registers are back, the cursor is off. */
    unsigned maps = chip.maps[0];
    CHECK_EQ(virge_ddx_stop(&ddx), 0);
    CHECK_EQ(chip.cr[0x45] & 1, 0);
    for (unsigned i = 0; i < 256; i++) {
        /* cursor registers, the rewritten linear address, upstream's final
         * GX2 stream threshold and Trio3D CR40 bit (see s3virge_ddx_test.c) */
        if ((i >= 0x45 && i <= 0x4f) || i == 0x59 || i == 0x5a || (i == 0x40 && trio3d) || (i == 0x85 && gx2)) continue;
        if (chip.cr[i] != firmware_cr[i]) { CHECK(!"CRTC not restored by stop"); fprintf(stderr, "  cr%02x\n", i); }
        /* SR0D: S3VDisplayPowerManagementSet keeps bits 1-0 only; no mode save covers it */
        if (i != 0x0d && chip.sr[i] != firmware_sr[i]) { CHECK(!"sequencer not restored by stop"); fprintf(stderr, "  sr%02x\n", i); }
    }
    CHECK_EQ(virge_ddx_capabilities(&ddx), 0);
    CHECK(virge_ddx_quiet(&ddx));
    commands = chip.commands;
    CHECK_EQ(virge_ddx_fill(&ddx, &r, 1), -EIO); CHECK_EQ(virge_ddx_cursor_show(&ddx, true), -EIO);
    CHECK_EQ(virge_ddx_cursor_show(&ddx, false), 0); CHECK_EQ(chip.commands, commands);
    CHECK_EQ(virge_ddx_stop(&ddx), 0); /* idempotent */
    /* Start again: EnterVT on the kept configuration, no new mapping. */
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &f, 4u << 20, true), 0);
    CHECK_EQ(chip.maps[0], maps);
    CHECK_EQ(crtc_pitch(), 1600);
    CHECK_EQ(virge_ddx_cursor_show(&ddx, true), -EINVAL); /* the shape is set again after a start */
    /* Another shell screen mode and depth: a new X configuration. */
    CHECK_EQ(virge_ddx_stop(&ddx), 0);
    struct fb_device g = frame(1024, 768, 16, 5);
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &g, 4u << 20, true), 0);
    CHECK_EQ(crtc_pitch(), 2048); CHECK_EQ(crtc_height(), 768); CHECK_EQ(chip.cr[0x67] >> 4, 3);
    CHECK_EQ(virge_ddx_stop(&ddx), 0);
    /* A frame the DDX has no mode for: refused before any register access. */
    unsigned events = chip.events;
    struct fb_device odd = frame(801, 600, 16, 6);
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &odd, 4u << 20, true), -EOPNOTSUPP);
    CHECK_EQ(chip.events, events);
    finish();
}
static void test_leases(void)
{
    struct xddx_pci pci = begin(0x8a01, 0x00);
    uint8_t firmware_cr[256];
    memcpy(firmware_cr, chip.cr, 256);
    struct fb_device f = frame(1024, 768, 16, 6);
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &f, 4u << 20, true), 0);
    /* The shell screen's engine must be stopped first. */
    CHECK_EQ(virge_ddx_lease_begin(&ddx, &pci, 640, 480, 8, 640, 4u << 20, true), -EBUSY);
    CHECK_EQ(virge_ddx_stop(&ddx), 0);
    /* DOS VBE 101h, then 103h and 111h in the same lease. */
    CHECK_EQ(virge_ddx_lease_begin(&ddx, &pci, 640, 480, 8, 640, 4u << 20, true), 0);
    CHECK_EQ(crtc_pitch(), 640); CHECK_EQ(crtc_height(), 480); CHECK_EQ(chip.cr[0x67] >> 4, 0);
    CHECK_EQ(virge_ddx_lease_begin(&ddx, &pci, 800, 600, 8, 800, 4u << 20, true), 0);
    CHECK_EQ(crtc_pitch(), 800); CHECK_EQ(crtc_height(), 600);
    CHECK_EQ(virge_ddx_lease_begin(&ddx, &pci, 640, 480, 16, 1280, 4u << 20, true), 0);
    CHECK_EQ(crtc_pitch(), 1280); CHECK_EQ(chip.cr[0x67] >> 4, 5);
    CHECK_EQ(virge_ddx_lease_begin(&ddx, &pci, 640, 480, 32, 2560, 4u << 20, true), -EOPNOTSUPP);
    /* Published (Win32 present): the engine attaches to the provider's mode. */
    struct fb_device app = frame(640, 480, 16, 6);
    unsigned events = chip.events;
    chip.tracing = true;
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &app, 4u << 20, true), 0);
    CHECK_EQ(chip.events, events); /* no mode write: attach only */
    CHECK_EQ(virge_ddx_capabilities(&ddx), 3);
    struct fb_rect r = {0, 0, 8, 8};
    CHECK_EQ(virge_ddx_fill(&ddx, &r, 0x5555), 0);
    struct fb_device wrong = frame(800, 600, 16, 6);
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &wrong, 4u << 20, true), -EBUSY); /* not the provider's mode */
    CHECK_EQ(virge_ddx_stop(&ddx), 0);
    CHECK_EQ(crtc_pitch(), 1280); /* the engine's stop leaves the provider's mode alone */
    CHECK_EQ(virge_ddx_lease_end(&ddx), 0);
    for (unsigned i = 0; i < 256; i++) {
        if ((i >= 0x45 && i <= 0x4f) || i == 0x59 || i == 0x5a) continue;
        if (chip.cr[i] != firmware_cr[i]) { CHECK(!"CRTC not restored by lease end"); fprintf(stderr, "  cr%02x\n", i); }
    }
    CHECK_EQ(virge_ddx_lease_end(&ddx), 0);
    /* The shell screen returns on its own configuration. */
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &f, 4u << 20, true), 0);
    CHECK_EQ(crtc_pitch(), 2048); CHECK_EQ(crtc_height(), 768);
    finish();
}
static void test_degraded(void)
{
    /* No free last page: Option "SWCursor", rectangles only. */
    struct xddx_pci pci = begin(0x8a01, 0x00);
    struct fb_device f = frame(800, 600, 16, 6);
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &f, 4u << 20, false), 0);
    CHECK_EQ(virge_ddx_capabilities(&ddx), 1);
    struct accel_cursor c = {{0}, {0}, 0, 0};
    CHECK_EQ(virge_ddx_cursor_set(&ddx, &c), -EOPNOTSUPP);
    CHECK_EQ(virge_ddx_cursor_show(&ddx, false), 0);
    memset(chip.vram + (4u << 20) - 1024, 0x77, 1024);
    CHECK_EQ(virge_ddx_stop(&ddx), 0);
    for (unsigned i = 0; i < 1024; i++) if (chip.vram[(4u << 20) - 1024 + i] != 0x77) { CHECK(!"cursor page written without a cursor"); break; }
    /* The page becomes available: the port is reopened with the cursor. */
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &f, 4u << 20, true), 0);
    CHECK_EQ(virge_ddx_capabilities(&ddx), 3);
    /* Engine stops answering: the fault is latched, rectangles are withdrawn,
     * the cursor stays, stop still returns the firmware mode. */
    chip.hang_engine = true;
    struct fb_rect r = {0, 0, 8, 8};
    CHECK_EQ(virge_ddx_fill(&ddx, &r, 1), -ETIMEDOUT);
    CHECK_EQ(virge_ddx_capabilities(&ddx), 2);
    CHECK(!virge_ddx_quiet(&ddx));
    CHECK_EQ(virge_ddx_copy(&ddx, &r, 8, 8), -ETIMEDOUT);
    int e = virge_ddx_stop(&ddx);
    CHECK(e == 0 || e == -ETIMEDOUT);
    chip.hang_engine = false;
    CHECK_EQ(chip.cr[0x67], 0x50);
    finish();
    /* A foreign adapter is refused before any allocation. */
    pci = begin(0x8811, 0x00);
    CHECK_EQ(virge_ddx_start(&ddx, &pci, &f, 4u << 20, true), -ENODEV);
    CHECK_EQ(chip.events, 0);
    finish();
}
int main(void)
{
    test_arena();
    test_describe();
    test_desktop(0x8a01, 0x00);
    test_desktop(0x8904, 0x00); /* Trio3D: no solid fill */
    test_desktop(0x8a10, 0x40); /* GX2 */
    test_leases();
    test_degraded();
    fprintf(stderr, failures ? "S3 ViRGE glue: %u FAILURES\n" : "S3 ViRGE glue: PASS\n", failures);
    return failures != 0;
}
