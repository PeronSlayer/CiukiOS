/* Kernel-side event mapping of the Mach64 DDX port (drivers/video/mach64/
 * ddx.c) on the register model: framebuffer description, start at the
 * firmware's geometry with its scanout kept (lead decision 2026-11-20), the
 * CiukiOS 2D/cursor/DPMS calls, the DRI hand-back, stop (LeaveVT), the
 * application-mode lease (an explicit mode change, restored by LeaveVT) and
 * a published application mode. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include "mach64_ddx_model.h"
#include "../../src/kernel/drivers/video/mach64/ddx.h"

static struct chip chip;
static struct xddx_services services;
static struct m64ddx ddx;
static unsigned failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static struct fb_device frame(unsigned w, unsigned h, unsigned bpp, unsigned pitch)
{
    struct fb_device f = {0};
    f.present = true; f.width = w; f.height = h; f.bpp = (uint8_t)bpp; f.pitch = pitch; f.size = pitch * h;
    f.phys = CHIP_BAR0; f.mapped = chip.vram;
    if (bpp == 16) { f.red_size = 5; f.red_pos = 11; f.green_size = 6; f.green_pos = 5; f.blue_size = 5; }
    else { f.red_size = f.green_size = f.blue_size = 8; f.red_pos = 16; f.green_pos = 8; }
    return f;
}
int main(void)
{
    struct xddx_layout l;
    struct xddx_mode m;
    chip_init(&chip, 0x4c4d, true, 16);
    services = chip_services_template; services.ctx = &chip;
    struct xddx_pci pci = {.vendor=0x1002, .device=0x4c4d, .revision=0x64, .bar0=CHIP_BAR0, .primary=true};
    pci.bar[0] = CHIP_BAR0; pci.bar_bytes[0] = 0x1000000;
    pci.bar[1] = CHIP_BAR1; pci.bar_bytes[1] = 256;
    pci.bar[2] = CHIP_BAR2; pci.bar_bytes[2] = 4096;
    /* description: the presenter's 5-6-5 and x8-8-8-8 frames, the CRTC pitch
     * rules of ATIPreInit (64-byte multiples), the default mode list */
    struct fb_device f16 = frame(1024, 768, 16, 2048), f32 = frame(1024, 768, 32, 4096);
    CHECK(m64ddx_describe(0x4c4d, &f16, 8u << 20, &l, &m) && l.bpp == 16 && l.depth == 16 && l.pitch_pixels == 1024);
    CHECK(m64ddx_describe(0x4c4d, &f32, 8u << 20, &l, &m) && l.bpp == 32 && l.depth == 24);
    struct fb_device odd = frame(1000, 750, 16, 2000);
    CHECK(!m64ddx_describe(0x4c4d, &odd, 8u << 20, &l, &m));
    struct fb_device big = frame(1024, 768, 32, 4096);
    CHECK(!m64ddx_describe(0x4c4d, &big, 2u << 20, &l, &m));
    struct fb_device bgr = f16; bgr.blue_pos = 11; bgr.red_pos = 0;
    CHECK(!m64ddx_describe(0x4c4d, &bgr, 8u << 20, &l, &m));
    /* every id of upstream Mach64PciChipsets, nothing else */
    CHECK(m64ddx_device(0x1002, 0x4c4d) && m64ddx_device(0x1002, 0x4750) && m64ddx_device(0x1002, 0x4758) &&
          m64ddx_device(0x1002, 0x4c42) && m64ddx_device(0x1002, 0x4752) && m64ddx_device(0x1002, 0x5654) &&
          !m64ddx_device(0x1002, 0x5245) && !m64ddx_device(0x1002, 0x4c57) && !m64ddx_device(0x5333, 0x4c4d));
    /* the 88800GX supports depth 8 only: no 16-bpp desktop */
    CHECK(!m64ddx_describe(0x4758, &f16, 8u << 20, &l, &m));
    struct chip_display entry;
    chip_display(&chip, &entry);
    /* start on the panel at the firmware geometry */
    ddx.services = &services;
    CHECK(m64ddx_start(&ddx, &pci, &f16, 8u << 20, true) == 0);
    CHECK(ddx.screen && m64ddx_capabilities(&ddx) == 3u);
    CHECK(chip.lcd[LCD_GEN_CNTL] & LCD_ON);
    /* f2-114 rule: the firmware's mode, panel and DAC are untouched */
    {
        struct chip_display now; chip_display(&chip, &now);
        CHECK(!memcmp(&now, &entry, sizeof(now)));
        CHECK(!chip.crtc_resets && !chip.blanks && !chip.pll_writes && !chip.dac_data_writes && !chip.panel_offs &&
              !chip.crtc_timing_writes);
        struct m64_info i; m64_port_info(ddx.port, &i); CHECK(i.scanout_kept);
    }
    struct fb_rect r = {10, 20, 30, 40};
    CHECK(m64ddx_fill(&ddx, &r, 0xf81f) == 0);
    uint16_t px; memcpy(&px, chip.vram + 20 * 2048 + 10 * 2, 2); CHECK(px == 0xf81f);
    memcpy(&px, chip.vram + 59 * 2048 + 39 * 2, 2); CHECK(px == 0xf81f);
    CHECK(m64ddx_copy(&ddx, &r, 500, 300) == 0);
    memcpy(&px, chip.vram + 300 * 2048 + 500 * 2, 2); CHECK(px == 0xf81f);
    struct fb_rect outside = {1020, 0, 10, 10};
    CHECK(m64ddx_fill(&ddx, &outside, 1) == -EOPNOTSUPP);
    const uint8_t pat[8] = {0xff, 0, 0xff, 0, 0xff, 0, 0xff, 0};
    struct fb_rect pr = {0, 100, 16, 4};
    CHECK(m64ddx_pattern(&ddx, &pr, pat, 0x1234, 0x4321) == 0);
    memcpy(&px, chip.vram + 100 * 2048, 2); CHECK(px == 0x1234);
    memcpy(&px, chip.vram + 101 * 2048, 2); CHECK(px == 0x4321);
    /* Resident rows extend the real XAA context (including its cached
     * scissor); the register model, not a software helper, writes VRAM. */
    CHECK(!m64ddx_resident_rows(&ddx,1024,2048));
    struct fb_rect back={7,1025,11,5},gap={0,800,2,2};
    CHECK(!m64ddx_fill(&ddx,&back,0x1f7e));
    memcpy(&px,chip.vram+1025*2048+7*2,2);CHECK(px==0x1f7e);
    CHECK(!m64ddx_copy(&ddx,&back,7,30));
    memcpy(&px,chip.vram+30*2048+7*2,2);CHECK(px==0x1f7e);
    CHECK(m64ddx_fill(&ddx,&gap,0)==-EOPNOTSUPP);
    CHECK(!m64ddx_adjust_frame(&ddx,1024));
    CHECK((reg(&chip,CRTC_OFF_PITCH)&0x3fffffu)==1024u*2048u/8u);
    CHECK(!m64ddx_adjust_frame(&ddx,0));
    CHECK(!(reg(&chip,CRTC_OFF_PITCH)&0x3fffffu));
    CHECK(!m64ddx_resident_rows(&ddx,0,0));
    CHECK(m64ddx_fill(&ddx,&back,0)==-EOPNOTSUPP);
    /* cursor: 32x32 CiukiOS shape -> X source/mask bitmaps; white on black */
    struct accel_cursor cur = {0};
    for (unsigned y = 0; y < 32; y++) { cur.mask[y] = 0xffff0000u; cur.image[y] = 0xff000000u; }
    cur.foreground = 0xffff; cur.background = 0;
    CHECK(m64ddx_cursor_move(&ddx, 5, 5) == -EINVAL); /* no shape yet */
    CHECK(m64ddx_cursor_set(&ddx, &cur) == 0);
    CHECK(reg(&chip, CUR_CLR0) != reg(&chip, CUR_CLR1)); /* xf86RecolorCursor: black and white differ */
    CHECK(m64ddx_cursor_move(&ddx, 7, 9) == 0);
    CHECK(m64ddx_cursor_show(&ddx, true) == 0 && (reg(&chip, GEN_TEST_CNTL) & GEN_CUR_EN));
    CHECK(m64ddx_cursor_show(&ddx, false) == 0 && !(reg(&chip, GEN_TEST_CNTL) & GEN_CUR_EN));
    /* DPMS and the DRI hand-back */
    CHECK(m64ddx_dpms(&ddx, 3) == 0 && !(chip.lcd[LCD_GEN_CNTL] & LCD_ON));
    CHECK(m64ddx_dpms(&ddx, 0) == 0 && (chip.lcd[LCD_GEN_CNTL] & LCD_ON));
    chip.regs[DW(DP_PIX_WIDTH)] = 0;
    CHECK(m64ddx_dri_sync(&ddx) == 0 && reg(&chip, DP_PIX_WIDTH) != 0);
    CHECK(m64ddx_sync(&ddx) == 0);
    /* stop: LeaveVT, nothing may run until the next start */
    CHECK(m64ddx_stop(&ddx) == 0 && !ddx.screen && m64ddx_quiet(&ddx));
    {
        /* DPMS above was an explicit power action; on its own LeaveVT gives
         * back the firmware's registers (ATILock restores CRTC_GEN_CNTL). */
        struct chip_display now; chip_display(&chip, &now);
        CHECK(!memcmp(&now, &entry, sizeof(now)));
    }
    CHECK(m64ddx_fill(&ddx, &r, 1) == -EIO && m64ddx_capabilities(&ddx) == 0);
    CHECK(m64ddx_cursor_show(&ddx, false) == 0); /* hiding a stopped cursor is harmless */
    /* restart (EnterVT) and a second X configuration (32 bpp: a new server) */
    CHECK(m64ddx_start(&ddx, &pci, &f16, 8u << 20, true) == 0);
    CHECK(m64ddx_stop(&ddx) == 0);
    CHECK(m64ddx_start(&ddx, &pci, &f16, 8u << 20, false) == 0); /* SWCursor: new configuration */
    CHECK((m64ddx_capabilities(&ddx) & 2u) == 0);
    CHECK(m64ddx_stop(&ddx) == 0);
    /* application modes: the legacy VBE tuples the DDX can set */
    CHECK(m64ddx_app_mode(0x4c4d, 640, 480, 8, 640, 8u << 20, &l, &m) && l.pitch_pixels == 640);
    CHECK(m64ddx_app_mode(0x4c4d, 640, 480, 16, 1280, 8u << 20, &l, &m));
    CHECK(m64ddx_app_mode(0x4c4d, 800, 600, 16, 1600, 8u << 20, &l, &m));
    CHECK(!m64ddx_app_mode(0x4c4d, 800, 600, 8, 800, 8u << 20, &l, &m));  /* 800 bytes: not a 64-byte pitch */
    CHECK(!m64ddx_app_mode(0x4c4d, 640, 480, 32, 2560, 8u << 20, &l, &m)); /* not a legacy depth */
    /* an application's 640x480x16: programmed, stretched on the panel */
    CHECK(m64ddx_lease_begin(&ddx, &pci, 640, 480, 16, 1280, 8u << 20, true) == 0);
    CHECK(ddx.lease && !ddx.screen);
    CHECK(chip.lcd[LCD_HORZ_STRETCHING] & HORZ_STRETCH_EN);
    CHECK(reg(&chip, CRTC_OFF_PITCH) >> 22 == 80);
    /* published: the engine starts on the application mode the provider set */
    struct fb_device app = frame(640, 480, 16, 1280);
    CHECK(m64ddx_start(&ddx, &pci, &app, 8u << 20, true) == 0 && ddx.screen && ddx.lease);
    struct fb_rect ar = {0, 0, 8, 8};
    CHECK(m64ddx_fill(&ddx, &ar, 0x07e0) == 0);
    memcpy(&px, chip.vram, 2); CHECK(px == 0x07e0);
    CHECK(m64ddx_start(&ddx, &pci, &f16, 8u << 20, true) == -EBUSY); /* not the published frame */
    CHECK(m64ddx_stop(&ddx) == 0 && ddx.lease); /* only the engine stops */
    CHECK(reg(&chip, CRTC_OFF_PITCH) >> 22 == 80);
    /* provider end: LeaveVT restores the firmware's mode, panel and DAC */
    CHECK(m64ddx_lease_end(&ddx) == 0 && !ddx.lease);
    {
        struct chip_display now; chip_display(&chip, &now);
        CHECK(!memcmp(&now, &entry, sizeof(now)));
    }
    /* and the shell's next start keeps it */
    chip.crtc_resets = chip.blanks = chip.pll_writes = chip.dac_data_writes = chip.panel_offs = chip.crtc_timing_writes = 0;
    CHECK(m64ddx_start(&ddx, &pci, &f16, 8u << 20, true) == 0);
    CHECK(!chip.crtc_resets && !chip.pll_writes && !chip.crtc_timing_writes && !chip.dac_data_writes);
    CHECK(m64ddx_stop(&ddx) == 0);
    CHECK(m64ddx_lease_begin(&ddx, &pci, 800, 600, 8, 800, 8u << 20, true) == -EOPNOTSUPP);
    m64ddx_close(&ddx);
    CHECK(chip.live_allocs == 0 && !chip.bad_access && !chip.out_of_bounds && !chip.bad_map);
    if (chip.bad_access) fprintf(stderr, "  unexpected access: %s\n", chip.bad_what);
    /* the arena: exact reuse, refusal beyond its size */
    static struct m64ddx_arena arena;
    void *a = m64ddx_arena_alloc(&arena, 1000), *b = m64ddx_arena_alloc(&arena, 3000);
    CHECK(a && b && !m64ddx_arena_alloc(&arena, M64DDX_ARENA_BYTES));
    m64ddx_arena_free(&arena, a); m64ddx_arena_free(&arena, b);
    CHECK(arena.in_use == 0 && arena.refused == 1);
    /* lowmem2: the backing is taken with the first block and returned with
     * the last one (never image storage); a later block takes a new run. */
    CHECK(!arena.bytes && arena.backings == 1 && arena.releases == 1);
    CHECK(m64ddx_arena_reserve(&arena) == 0 && arena.bytes && arena.backings == 2);
    m64ddx_arena_trim(&arena);
    CHECK(!arena.bytes && arena.releases == 2);
    chip_free_all(&chip);
    fprintf(stderr, "Mach64 DDX glue: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
