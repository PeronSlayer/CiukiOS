/* Host gate of the Mach64 DDX port (fx-gap61 mach64ddx).
 * SPDX-License-Identifier: MIT
 *
 * Runs xf86-video-mach64 6.9.7 (every source of the i386 build, atipreinit.c
 * through its generated view) and xorg-server 1.7.7 vgaHW through the
 * CiukiOS port against the register model of mach64_ddx_model.h:
 *   panel      an E500-like Rage Mobility in a firmware 1024x768 panel mode:
 *              PreInit reads the panel size, timings and clock from the chip
 *              (no BIOS image: the vbe module is absent), ScreenInit keeps the
 *              panel on at its native size, LeaveVT returns every CRTC, PLL,
 *              LCD and DAC register the driver saved, EnterVT re-enters;
 *   modes      CRT desktop modes on a Rage Pro at 8/16/32 bpp;
 *   2D         fills, copies in all four overlap directions, 8x8 pattern
 *              fills and scanline colour expansion against an independent
 *              software reference;
 *   cursor     the 64x64 two-plane image at CursorOffset, position, colours;
 *   DPMS, DRI coexistence restore, time-bounded engine fault latching. */
#include <unistd.h>
#include "mach64_ddx_model.h"

static unsigned failures, checks;
static const char *scenario = "";
#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, scenario, #cond); } } while (0)
#define CHECK_EQ(a, b) do { checks++; long long a_ = (long long)(a), b_ = (long long)(b); if (a_ != b_) { failures++; \
    fprintf(stderr, "FAIL %s:%d [%s] %s = %lld (0x%llx), expected %s = %lld (0x%llx)\n", __FILE__, __LINE__, scenario, #a, a_, a_, #b, b_, b_); } } while (0)

static struct chip chip;
static struct xddx_services services;
static struct xddx *port;
static bool print_digests;
static unsigned digest_from;
/* Register-sequence digest of everything since the previous point. */
static void digest(const char *what)
{
    if (print_digests) printf("%s %s %016llx\n", scenario, what, (unsigned long long)chip_digest(&chip, digest_from));
    digest_from = chip.events;
}

/* Chip variants: registers at the aperture tail instead of BAR2, the
 * CONFIG_CHIP_ID revision byte, video memory, a video BIOS image. */
static bool variant_no_bar2, variant_rom;
static uint8_t variant_rev = 0x64;
static unsigned variant_mem_cntl = 11, variant_refclk = 0;
static void start(uint16_t device, bool panel, unsigned bpp, const struct xddx_option *options, unsigned count)
{
    chip_init(&chip, device, panel, bpp);
    chip.no_bar2 = variant_no_bar2;
    chip.regs[DW(CONFIG_CHIP_ID)] = (uint32_t)device | (uint32_t)variant_rev << 24;
    chip.regs[DW(MEM_CNTL)] = variant_mem_cntl;
    if (variant_rom) chip_rom(&chip, variant_refclk, 4 /* ATI_CLOCK_INTERNAL */);
    chip.tracing = true;
    services = chip_services_template;
    services.ctx = &chip;
    struct xddx_pci pci = {.vendor=0x1002, .device=device, .revision=variant_rev, .bar0=CHIP_BAR0, .primary=true};
    pci.bar[0] = CHIP_BAR0; pci.bar_bytes[0] = 0x1000000;
    pci.bar[1] = CHIP_BAR1; pci.bar_bytes[1] = 256;
    if (!variant_no_bar2) { pci.bar[2] = CHIP_BAR2; pci.bar_bytes[2] = 4096; }
    port = NULL;
    CHECK_EQ(m64_port_open(&pci, &services, options, count, &port), 0);
    CHECK(port != NULL);
    CHECK_EQ(chip.events, 0); /* PciProbe(PROBE_DETECT) touches no hardware */
    digest_from = 0;
}
static void finish(void)
{
    if (port) m64_port_destroy(port);
    port = NULL;
    CHECK_EQ(chip.live_allocs, 0);
    for (unsigned k = 0; k < 3; k++) CHECK_EQ(chip.maps[k], chip.unmaps[k]);
    CHECK(!chip.out_of_bounds); CHECK(!chip.bad_access); CHECK(!chip.bad_map);
    if (chip.bad_access) fprintf(stderr, "  unexpected access: %s\n", chip.bad_what);
    for (unsigned i = 0; i < CHIP_GUARD; i++) if (chip.vram[chip.vram_bytes + i] != 0xA5) { CHECK(!"guard page written"); break; }
}
static struct m64_info info(void) { struct m64_info i; m64_port_info(port, &i); return i; }

/* ---- software reference ---- */
static uint8_t ref[8u << 20];
static unsigned ref_bytes, ref_pitch;
static void ref_sync(void) { memcpy(ref, chip.vram, sizeof(ref)); }
static uint32_t ref_get(int x, int y) { uint32_t v = 0; memcpy(&v, ref + (size_t)y * ref_pitch + (size_t)x * ref_bytes, ref_bytes); return v; }
static void ref_put(int x, int y, uint32_t v) { memcpy(ref + (size_t)y * ref_pitch + (size_t)x * ref_bytes, &v, ref_bytes); }
static bool ref_same(unsigned rows)
{
    for (unsigned y = 0; y < rows; y++)
        if (memcmp(ref + (size_t)y * ref_pitch, chip.vram + (size_t)y * ref_pitch, ref_pitch)) {
            for (unsigned x = 0; x < ref_pitch / ref_bytes; x++) {
                uint32_t have = 0;
                memcpy(&have, chip.vram + (size_t)y * ref_pitch + x * ref_bytes, ref_bytes);
                if (have != ref_get((int)x, (int)y)) {
                    fprintf(stderr, "  first difference at %u,%u: 0x%x, reference 0x%x\n", x, y, have, ref_get((int)x, (int)y));
                    break;
                }
            }
            return false;
        }
    return true;
}
static uint32_t pseudo(unsigned i) { return (i * 2654435761u) ^ (i >> 3) ^ 0x5a5a5a5au; }

static void test_2d(unsigned bpp)
{
    unsigned bytes = bpp / 8, mask = bytes == 4 ? 0xffffffffu : (1u << bpp) - 1;
    ref_bytes = bytes; ref_pitch = info().pitch_bytes;
    CHECK_EQ(ref_pitch, 1024 * bytes);
    for (unsigned i = 0; i < 1024 * 200; i++) memcpy(chip.vram + i * bytes, &(uint32_t){pseudo(i) & mask}, bytes);
    ref_sync();
    /* solid fills */
    for (unsigned n = 0; n < 6; n++) {
        int x = (int)(pseudo(n) % 900), y = (int)(pseudo(n + 7) % 150), w = 1 + (int)(pseudo(n + 3) % 120), h = 1 + (int)(pseudo(n + 5) % 40);
        uint32_t c = pseudo(n + 11) & mask;
        CHECK_EQ(m64_port_fill(port, x, y, w, h, c), 0);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) ref_put(x + i, y + j, c);
    }
    CHECK(ref_same(200));
    /* copies, all four overlap directions */
    const int moves[4][2] = {{5, 3}, {-5, 3}, {5, -3}, {-5, -3}};
    for (unsigned n = 0; n < 4; n++) {
        int sx = 100, sy = 60, w = 77, h = 33, dx = sx + moves[n][0], dy = sy + moves[n][1];
        CHECK_EQ(m64_port_copy(port, sx, sy, dx, dy, w, h), 0);
        static uint32_t tmp[77 * 33];
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) tmp[j * w + i] = ref_get(sx + i, sy + j);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) ref_put(dx + i, dy + j, tmp[j * w + i]);
        CHECK(ref_same(200));
    }
    /* 8x8 pattern: rows MSB-leftmost as the port takes them */
    const uint8_t pat[8] = {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0xf0};
    uint32_t fg = 0x00a5c3e7u & mask, bg = 0x00123456u & mask;
    CHECK_EQ(m64_port_pattern(port, 13, 17, 50, 21, pat, fg, bg), 0);
    for (int j = 0; j < 21; j++) for (int i = 0; i < 50; i++) {
        int x = 13 + i, y = 17 + j;
        ref_put(x, y, (pat[y & 7] & (0x80 >> (x & 7))) ? fg : bg);
    }
    CHECK(ref_same(200));
    /* scanline colour expansion, MSB-first rows padded to 32 bits */
    uint8_t bits[19 * 8];
    for (unsigned i = 0; i < sizeof(bits); i++) bits[i] = (uint8_t)pseudo(i + 99);
    int e = m64_port_expand(port, 301, 101, 45, 19, bits, 8, fg, bg);
    if (bpp == 24) CHECK_EQ(e, -95);
    else {
        CHECK_EQ(e, 0);
        for (int j = 0; j < 19; j++) for (int i = 0; i < 45; i++) ref_put(301 + i, 101 + j, (bits[j * 8 + i / 8] & (0x80 >> (i & 7))) ? fg : bg);
        CHECK(ref_same(200));
        /* the next fill after the expansion's narrowed scissor still reaches everything */
        CHECK_EQ(m64_port_fill(port, 0, 0, 1024, 2, fg), 0);
        for (int j = 0; j < 2; j++) for (int i = 0; i < 1024; i++) ref_put(i, j, fg);
        CHECK(ref_same(200));
    }
    CHECK_EQ(m64_port_sync(port), 0);
}

static void test_panel(void)
{
    scenario = "E500 panel 1024x768x16";
    start(0x4c4d, true, 16, NULL, 0);
    struct chip entry = chip; /* registers as the firmware left them */
    entry.trace = NULL; entry.vram = NULL;
    struct xddx_layout l = {16, 16, 1024};
    struct xddx_mode m = {1024, 768, 0};
    int e = m64_port_enter(port, &l, &m);
    CHECK_EQ(e, 0);
    if (e) fprintf(stderr, "  enter: %d fault=%s log=%s\n", e, m64_port_fault(port) ? m64_port_fault(port) : "-", chip.last_log);
    struct m64_info i = info();
    CHECK_EQ(i.state, XDDX_ACTIVE);
    CHECK_EQ(i.panel_id, 4);
    CHECK_EQ(i.panel_width, 1024); CHECK_EQ(i.panel_height, 768);
    CHECK(i.panel_display);
    CHECK_EQ(i.width, 1024); CHECK_EQ(i.height, 768);
    CHECK_EQ(i.video_ram_kb, 8192);
    CHECK(i.accel); CHECK(i.solid_fill); CHECK(i.copy); CHECK(i.pattern_fill); CHECK(i.color_expand);
    CHECK(i.hw_cursor);
    CHECK_EQ(i.cpio_base, CHIP_BAR1);
    /* ATIFindVGA: VGA setup mode, wake, leave setup mode */
    CHECK_EQ(chip.genena_writes, 2); CHECK_EQ(chip.genena[0], 0x16); CHECK_EQ(chip.genena[1], 0x0e); CHECK_EQ(chip.genvs, 1);
    CHECK_EQ(i.linear_base, CHIP_BAR0);
    fprintf(stderr, "  panel %dx%d id %d clock %u kHz, mode clock %u kHz, cursor 0x%x, mmio_cache %d\n",
            i.panel_width, i.panel_height, i.panel_id, i.panel_clock_khz, i.clock_khz, i.cursor_offset, i.mmio_cache);
    /* the panel stays on, the CRTC scans the 16-bpp frame at pitch 1024 */
    CHECK(chip.lcd[LCD_GEN_CNTL] & LCD_ON);
    CHECK_EQ(GetBits(reg(&chip, CRTC_GEN_CNTL), CRTC_PIX_WIDTH), 4);
    CHECK(reg(&chip, CRTC_GEN_CNTL) & CRTC_EXT_DISP_EN);
    CHECK_EQ(reg(&chip, CRTC_OFF_PITCH) >> 22, 128);
    CHECK_EQ(GetBits(chip.lcd[LCD_HORZ_STRETCHING], HORZ_PANEL_SIZE), 127);
    CHECK(!(chip.lcd[LCD_HORZ_STRETCHING] & HORZ_STRETCH_EN));
    digest("ScreenInit");
    test_2d(16);
    digest("2D");
    /* hardware cursor: two-plane image at CursorOffset, enable bit, position */
    uint8_t src[512], msk[512];
    for (unsigned k = 0; k < 512; k++) { src[k] = (uint8_t)pseudo(k); msk[k] = (uint8_t)pseudo(k + 512); }
    CHECK_EQ(m64_port_cursor_image(port, src, msk), 0);
    CHECK_EQ(m64_port_cursor_colors(port, 0x000000, 0xffffff), 0);
    CHECK_EQ(m64_port_cursor_move(port, 200, 300), 0);
    CHECK_EQ(m64_port_cursor_show(port, true), 0);
    CHECK(reg(&chip, GEN_TEST_CNTL) & GEN_CUR_EN);
    CHECK_EQ(reg(&chip, CUR_OFFSET) * 8u, i.cursor_offset);
    CHECK_EQ(reg(&chip, CUR_HORZ_VERT_POSN), (300u << 16) | 200u);
    /* RealizeCursorInterleave1 of (source & mask, ~mask): pixel 0 of row 0 */
    {
        uint8_t s0 = src[0] & msk[0], m0 = (uint8_t)~msk[0];
        uint8_t want = (uint8_t)((s0 & 1) | (m0 & 1) << 1 | (s0 >> 1 & 1) << 2 | (m0 >> 1 & 1) << 3 |
                                 (s0 >> 2 & 1) << 4 | (m0 >> 2 & 1) << 5 | (s0 >> 3 & 1) << 6 | (m0 >> 3 & 1) << 7);
        CHECK_EQ(chip.vram[i.cursor_offset], want);
    }
    CHECK_EQ(m64_port_cursor_show(port, false), 0);
    CHECK(!(reg(&chip, GEN_TEST_CNTL) & GEN_CUR_EN));
    digest("cursor");
    /* DPMS off and on: the panel follows */
    CHECK_EQ(m64_port_dpms(port, 3), 0);
    fprintf(stderr, "  dpms off: crtc_gen_cntl 0x%08x lcd_gen_cntl 0x%08x\n", reg(&chip, CRTC_GEN_CNTL), chip.lcd[LCD_GEN_CNTL]);
    CHECK_EQ(m64_port_dpms(port, 0), 0);
    CHECK(chip.lcd[LCD_GEN_CNTL] & LCD_ON);
    digest("DPMS");
    /* SwitchMode to 800x600 on the 1024x768 panel: the panel stays at its
     * native timing and the CRTC output is stretched (ATIMach64Calculate). */
    struct xddx_mode small = {800, 600, 0};
    CHECK_EQ(m64_port_enter(port, &l, &small), 0);
    CHECK_EQ(info().width, 800);
    CHECK(chip.lcd[LCD_HORZ_STRETCHING] & HORZ_STRETCH_EN);
    CHECK(chip.lcd[LCD_VERT_STRETCHING] & VERT_STRETCH_EN);
    CHECK_EQ(GetBits(chip.lcd[LCD_HORZ_STRETCHING], HORZ_PANEL_SIZE), 127);
    CHECK_EQ(m64_port_enter(port, &l, &m), 0);
    CHECK(!(chip.lcd[LCD_HORZ_STRETCHING] & HORZ_STRETCH_EN));
    digest("SwitchMode");
    /* DRI coexistence: a 3D client scribbled over the 2D context */
    uint32_t pitch = reg(&chip, DST_OFF_PITCH), pw = reg(&chip, DP_PIX_WIDTH);
    chip.regs[DW(DST_OFF_PITCH)] = 0x12345678; chip.regs[DW(DP_PIX_WIDTH)] = 0; chip.regs[DW(SC_RIGHT)] = 7;
    CHECK_EQ(m64_port_dri_sync(port), 0);
    CHECK_EQ(reg(&chip, DST_OFF_PITCH), pitch);
    CHECK_EQ(reg(&chip, DP_PIX_WIDTH), pw);
    CHECK_EQ(reg(&chip, SC_RIGHT), 1023);
    digest("dri_sync");
    test_2d(16);
    /* VT switch: LeaveVT gives the firmware's registers back */
    CHECK_EQ(m64_port_leave(port), 0);
    const unsigned saved[] = {CRTC_H_TOTAL_DISP, CRTC_H_SYNC_STRT_WID, CRTC_V_TOTAL_DISP, CRTC_V_SYNC_STRT_WID,
                              CRTC_OFF_PITCH, CRTC_GEN_CNTL, DSP_CONFIG, DSP_ON_OFF, MEM_CNTL, DAC_CNTL, BUS_CNTL};
    for (unsigned k = 0; k < sizeof(saved) / sizeof(*saved); k++) {
        if (reg(&chip, saved[k]) != entry.regs[DW(saved[k])])
            fprintf(stderr, "  register %03x: 0x%08x after LeaveVT, 0x%08x on entry\n", DW(saved[k]), reg(&chip, saved[k]), entry.regs[DW(saved[k])]);
        CHECK_EQ(reg(&chip, saved[k]), entry.regs[DW(saved[k])]);
    }
    for (unsigned k = 0; k < 8; k++) CHECK_EQ(chip.lcd[k], entry.lcd[k]);
    CHECK_EQ(chip.pll[PLL_VCLK0_FB_DIV], entry.pll[PLL_VCLK0_FB_DIV]);
    CHECK_EQ(chip.pll[PLL_VCLK_POST_DIV], entry.pll[PLL_VCLK_POST_DIV]);
    CHECK_EQ(memcmp(chip.dac, entry.dac, sizeof(chip.dac)), 0);
    CHECK_EQ(info().state, XDDX_AWAY);
    digest("LeaveVT");
    CHECK_EQ(m64_port_enter(port, &l, &m), 0);
    digest("EnterVT");
    CHECK_EQ(info().state, XDDX_ACTIVE);
    test_2d(16);
    /* engine hang: bounded, latched, reported */
    chip.hang_engine = true;
    uint64_t before = chip.now_us;
    e = m64_port_fill(port, 0, 0, 8, 8, 1);
    CHECK_EQ(e, -110);
    CHECK(chip.now_us - before < 2000000u);
    CHECK(m64_port_fault(port) != NULL);
    chip.hang_engine = false;
    m64_port_fault_clear(port);
    CHECK_EQ(m64_port_leave(port), 0);
    finish();
}

static void test_crt(uint16_t device, unsigned bpp)
{
    static char name[64];
    snprintf(name, sizeof(name), "CRT %04x %u bpp", device, bpp);
    scenario = name;
    start(device, false, bpp, NULL, 0);
    struct xddx_layout l = {bpp, bpp == 32 ? 24 : bpp, 1024};
    struct xddx_mode m = {1024, 768, 0};
    int e = m64_port_enter(port, &l, &m);
    CHECK_EQ(e, 0);
    if (e) fprintf(stderr, "  enter: %d log=%s\n", e, chip.last_log);
    struct m64_info i = info();
    CHECK_EQ(i.panel_id, -1);
    CHECK(!i.panel_display);
    digest("ScreenInit");
    if (!e) test_2d(bpp);
    digest("2D");
    struct xddx_mode m2 = {800, 600, 0};
    CHECK_EQ(m64_port_enter(port, &l, &m2), 0);
    CHECK_EQ(info().width, 800);
    digest("SwitchMode");
    CHECK_EQ(m64_port_leave(port), 0);
    digest("LeaveVT");
    CHECK_EQ(m64_port_close(port), 0);
    finish();
}

/* ---- fx-gap61 mach64ddx2: the firmware's scanout kept ---- */
static void reset_picture_counters(void)
{ chip.crtc_resets = chip.blanks = chip.pll_writes = chip.dac_data_writes = chip.panel_offs = chip.crtc_timing_writes = 0; }
static bool same_picture(const struct chip_display *entry, const char *when)
{
    struct chip_display now;
    chip_display(&chip, &now);
    if (!memcmp(&now, entry, sizeof(now))) return true;
    for (unsigned i = 0; i < 6; i++) if (now.crtc[i] != entry->crtc[i]) fprintf(stderr, "  %s: crtc[%u] 0x%08x, firmware 0x%08x\n", when, i, now.crtc[i], entry->crtc[i]);
    for (unsigned i = 0; i < 2; i++) if (now.dsp[i] != entry->dsp[i]) fprintf(stderr, "  %s: dsp[%u] 0x%08x, firmware 0x%08x\n", when, i, now.dsp[i], entry->dsp[i]);
    for (unsigned i = 0; i < 8; i++) if (now.lcd[i] != entry->lcd[i]) fprintf(stderr, "  %s: lcd[%u] 0x%08x, firmware 0x%08x\n", when, i, now.lcd[i], entry->lcd[i]);
    for (unsigned i = 0; i < 64; i++) if (now.pll[i] != entry->pll[i]) fprintf(stderr, "  %s: pll[%02x] 0x%02x, firmware 0x%02x\n", when, i, now.pll[i], entry->pll[i]);
    if (now.mem_cntl != entry->mem_cntl || now.dac_8bit != entry->dac_8bit) fprintf(stderr, "  %s: mem/dac width differ\n", when);
    if (memcmp(now.dac, entry->dac, sizeof(now.dac))) fprintf(stderr, "  %s: palette differs\n", when);
    return false;
}
static void no_scanout_event(const char *when)
{
    if (chip.crtc_resets || chip.blanks || chip.pll_writes || chip.dac_data_writes || chip.panel_offs || chip.crtc_timing_writes)
        fprintf(stderr, "  %s: resets %u blanks %u pll %u dac %u panel_off %u crtc/dsp %u\n", when, chip.crtc_resets,
                chip.blanks, chip.pll_writes, chip.dac_data_writes, chip.panel_offs, chip.crtc_timing_writes);
    CHECK_EQ(chip.crtc_resets, 0); CHECK_EQ(chip.blanks, 0); CHECK_EQ(chip.pll_writes, 0);
    CHECK_EQ(chip.dac_data_writes, 0); CHECK_EQ(chip.panel_offs, 0); CHECK_EQ(chip.crtc_timing_writes, 0);
}
static void test_attach(const char *name, uint16_t device, bool panel, unsigned bpp, int expect_chip)
{
    scenario = name;
    start(device, panel, bpp, NULL, 0);
    struct chip_display entry;
    chip_display(&chip, &entry);
    struct xddx_layout l = {bpp, bpp == 32 ? 24 : bpp, 1024};
    struct xddx_mode m = {1024, 768, 0};
    /* attach: PreInit + ScreenInit, the firmware's picture never changes */
    int e = m64_port_attach(port, &l, &m);
    CHECK_EQ(e, 0);
    if (e) fprintf(stderr, "  attach: %d fault=%s log=%s\n", e, m64_port_fault(port) ? m64_port_fault(port) : "-", chip.last_log);
    struct m64_info i = info();
    CHECK_EQ(i.state, XDDX_ACTIVE);
    CHECK(i.scanout_kept);
    CHECK(i.kept_loads >= 1);
    CHECK_EQ(i.chip, expect_chip);
    CHECK_EQ(m64_port_chip(device, reg(&chip, CONFIG_CHIP_ID)), expect_chip);
    CHECK_EQ(i.width, 1024); CHECK_EQ(i.height, 768); CHECK_EQ(i.pitch_bytes, 1024 * bpp / 8);
    CHECK_EQ(i.panel_id, panel ? 4 : -1);
    CHECK(i.accel && i.solid_fill && i.copy);
    /* fx-e500cursor: the kernel driver's m64_port_cursor_offset is the
     * CursorOffset this PreInit chose, from the same MEM_CNTL and
     * CONFIG_CNTL; the image is that offset in the mapped aperture (or the
     * register page when the registers are at the aperture tail). With the
     * auxiliary aperture on a 264VT-B or later the kept ModeSet disables
     * the register alias at the aperture tail (BUS_APER_REG_DIS, ATIMach64Set
     * "Load draw engine" with ATIMach64PreInit's bus_cntl) before any image
     * is stored there. */
    CHECK(i.hw_cursor);
    CHECK_EQ(m64_port_cursor_offset(i.chip, reg(&chip, MEM_CNTL), reg(&chip, CONFIG_CNTL), variant_no_bar2), i.cursor_offset);
    if ((i.cursor_offset & ~0xfffu) != 0x7ff000u || !variant_no_bar2)
        CHECK(i.cursor_image == (const volatile void *)(chip.vram + i.cursor_offset));
    else CHECK(i.cursor_image != NULL); /* inside the register page (ATIMapApertures) */
    if (!variant_no_bar2 && i.chip >= 11 /* ATI_CHIP_264VTB */) CHECK(reg(&chip, BUS_CNTL) & BUS_APER_REG_DIS);
    CHECK(same_picture(&entry, "attach"));
    no_scanout_event("attach");
    /* the engine context the driver loaded matches the firmware frame */
    CHECK_EQ(reg(&chip, DST_OFF_PITCH) >> 22, 128);
    digest("attach");
    test_2d(bpp);
    CHECK(same_picture(&entry, "2D"));
    digest("2D");
    uint8_t src[512], msk[512];
    for (unsigned k = 0; k < 512; k++) { src[k] = (uint8_t)pseudo(k * 3); msk[k] = (uint8_t)pseudo(k + 77); }
    if (i.hw_cursor) {
        CHECK_EQ(m64_port_cursor_image(port, src, msk), 0);
        CHECK_EQ(m64_port_cursor_colors(port, 0x000000, 0xffffff), 0);
        CHECK_EQ(m64_port_cursor_move(port, 100, 50), 0);
        CHECK_EQ(m64_port_cursor_show(port, true), 0);
        CHECK(reg(&chip, GEN_TEST_CNTL) & GEN_CUR_EN);
        CHECK_EQ(reg(&chip, CUR_OFFSET) * 8u, i.cursor_offset);
        CHECK_EQ(m64_port_cursor_show(port, false), 0);
    }
    CHECK(same_picture(&entry, "cursor"));
    no_scanout_event("2D and cursor");
    digest("cursor");
    /* DRI hand-back on the kept screen */
    CHECK_EQ(m64_port_dri_sync(port), 0);
    CHECK(same_picture(&entry, "dri_sync"));
    /* LeaveVT: engine and cursor back; the mode was never changed */
    CHECK_EQ(m64_port_leave(port), 0);
    CHECK(same_picture(&entry, "LeaveVT"));
    no_scanout_event("LeaveVT");
    CHECK(!(reg(&chip, GEN_TEST_CNTL) & GEN_CUR_EN));
    CHECK_EQ(info().state, XDDX_AWAY);
    digest("LeaveVT");
    /* the next driver start: a fresh ScreenInit, still kept */
    CHECK_EQ(m64_port_attach(port, &l, &m), 0);
    CHECK(info().scanout_kept);
    CHECK(same_picture(&entry, "re-attach"));
    no_scanout_event("re-attach");
    test_2d(bpp);
    digest("re-attach");
    /* an explicit mode (an application's 640x480x8): programmed by the
     * driver; on the panel it is stretched to the native size */
    struct xddx_layout l8 = {8, 8, 640};
    struct xddx_mode m8 = {640, 480, 0};
    e = m64_port_enter(port, &l8, &m8);
    CHECK_EQ(e, 0);
    i = info();
    CHECK(!i.scanout_kept);
    CHECK_EQ(i.width, 640); CHECK_EQ(i.bpp, 8); CHECK_EQ(i.pitch_bytes, 640);
    CHECK_EQ(GetBits(reg(&chip, CRTC_GEN_CNTL), CRTC_PIX_WIDTH), 2);
    CHECK_EQ(reg(&chip, CRTC_OFF_PITCH) >> 22, 80);
    CHECK(chip.crtc_timing_writes > 0);
    if (panel) {
        CHECK(chip.lcd[LCD_HORZ_STRETCHING] & HORZ_STRETCH_EN);
        CHECK(chip.lcd[LCD_VERT_STRETCHING] & VERT_STRETCH_EN);
        CHECK(chip.lcd[LCD_GEN_CNTL] & LCD_ON);
    }
    digest("application mode");
    /* provider end: LeaveVT restores the firmware's mode completely */
    CHECK_EQ(m64_port_leave(port), 0);
    CHECK(same_picture(&entry, "application LeaveVT"));
    digest("application LeaveVT");
    /* and the shell's driver start keeps it again */
    reset_picture_counters();
    CHECK_EQ(m64_port_attach(port, &l, &m), 0);
    CHECK(info().scanout_kept);
    CHECK(same_picture(&entry, "attach after application"));
    no_scanout_event("attach after application");
    test_2d(bpp);
    CHECK_EQ(m64_port_leave(port), 0);
    CHECK(same_picture(&entry, "final LeaveVT"));
    digest("final LeaveVT");
    finish();
}

/* The video BIOS image reaches ATIPreInit (xddx_video_bios): the reference
 * clock comes from its clock table; without it, the option default. */
static void test_rom(void)
{
    struct xddx_layout l = {16, 16, 1024};
    struct xddx_mode m = {1024, 768, 0};
    scenario = "ROM refclk 29.5 MHz";
    variant_rom = true; variant_refclk = 2950;
    start(0x4c4d, true, 16, NULL, 0);
    CHECK_EQ(m64_port_attach(port, &l, &m), 0);
    CHECK_EQ(info().bios_bytes, 32768);
    CHECK_EQ(info().ref_clock_khz, 29500);
    CHECK_EQ(m64_port_leave(port), 0);
    digest("attach");
    finish();
    scenario = "ROM refclk 14.32 MHz";
    variant_refclk = 1432;
    start(0x4c4d, true, 16, NULL, 0);
    CHECK_EQ(m64_port_attach(port, &l, &m), 0);
    CHECK_EQ(info().bios_bytes, 32768);
    CHECK_EQ(info().ref_clock_khz, 14320);
    CHECK_EQ(m64_port_leave(port), 0);
    finish();
    scenario = "ROM bad signature";
    variant_refclk = 2950;
    start(0x4c4d, true, 16, NULL, 0);
    chip.rom[1] = 0x00;
    CHECK_EQ(m64_port_attach(port, &l, &m), 0);
    CHECK_EQ(info().bios_bytes, 0);
    CHECK_EQ(info().ref_clock_khz, 14318); /* ReferenceClock option default */
    CHECK_EQ(m64_port_leave(port), 0);
    finish();
    scenario = "no ROM";
    variant_rom = false;
    start(0x4c4d, true, 16, NULL, 0);
    CHECK_EQ(m64_port_attach(port, &l, &m), 0);
    CHECK_EQ(info().bios_bytes, 0);
    CHECK_EQ(info().ref_clock_khz, 14318);
    CHECK_EQ(m64_port_leave(port), 0);
    finish();
}

/* Upstream ATIMach64ChipID through m64_port_chip: every id of
 * Mach64PciChipsets, the old chip-ID encoding, the early 3D Rage answering as
 * 264VT, a foreign register value. */
static void test_chip_ids(void)
{
    scenario = "chip ids";
    static const uint16_t ids[] = {0x4758, 0x4358, 0x4354, 0x4554, 0x5654, 0x4754, 0x5655, 0x4755, 0x4c47, 0x5656,
        0x4756, 0x4757, 0x4759, 0x475a, 0x4742, 0x4744, 0x4749, 0x4750, 0x4751, 0x4c42, 0x4c44, 0x4c49, 0x4c50,
        0x4c51, 0x474c, 0x474d, 0x474e, 0x474f, 0x4752, 0x4753, 0x4c4d, 0x4c4e, 0x4c52, 0x4c53};
    for (unsigned k = 0; k < sizeof(ids) / sizeof(*ids); k++) {
        int c = m64_port_chip(ids[k], ids[k] | 0x40000000u);
        CHECK(c > 0);
        unsigned old = (unsigned)(((ids[k] & 0xff) - 'A') | (((ids[k] >> 8) - 'A') << 5));
        CHECK_EQ(m64_port_chip(ids[k], old | 0x40000000u), c);
        CHECK_EQ(m64_port_chip(ids[k], 0x5245), -1);
        struct xddx_layout l16 = {16, 16, 1024}, l8 = {8, 8, 1024};
        struct xddx_mode m = {1024, 768, 0};
        CHECK_EQ(m64_port_mode_valid(ids[k], &l16, &m, 8192) == 0, c >= 7 /* ATI_CHIP_264CT */);
        CHECK_EQ(m64_port_mode_valid(ids[k], &l8, &m, 8192), 0);
    }
    CHECK_EQ(m64_port_chip(0x4754, 0x5654), 10); /* ATI_CHIP_264GT */
    CHECK_EQ(m64_port_chip(0x5654, 0x5654), 9);  /* 264VT, version 0 */
    CHECK_EQ(m64_port_chip(0x5654, 0x01005654), 11); /* 264VT-B */
    CHECK_EQ(m64_port_chip(0x4754, 0x01004754), 12); /* 3D Rage II */
    CHECK_EQ(m64_port_chip(0x4758, 0x03004758), 4); /* 88800GX-F */
    CHECK_EQ(m64_port_chip(0x1234, 0x1234), -1);
    CHECK(m64_port_chip_dri(m64_port_chip(0x4c4d, 0x4c4d)) && m64_port_chip_dri(m64_port_chip(0x4742, 0x4742)) &&
          !m64_port_chip_dri(m64_port_chip(0x4756, 0x4756)));
    CHECK_EQ(m64_port_video_ram_kb(m64_port_chip(0x4354, 0x4354), 3), 4096);
    CHECK_EQ(m64_port_video_ram_kb(m64_port_chip(0x4c4d, 0x4c4d), 11), 8192);
    /* fx-e500cursor: ATIPreInit's CursorOffset (atipreinit.c 1783-1852). */
    {
        int mobility = m64_port_chip(0x4c4d, 0x4c4d), ct = m64_port_chip(0x4354, 0x4354);
        uint32_t ap8 = SetBits(CHIP_BAR0 >> 22, CFG_MEM_AP_LOC) | 2, ap4 = SetBits(CHIP_BAR0 >> 22, CFG_MEM_AP_LOC) | 1;
        /* Armada E500: 8 MiB (MEM_CNTL size 11), 8 MiB aperture, BAR2 */
        CHECK_EQ(m64_port_cursor_offset(mobility, 11, ap8, false), 0x7ffc00);
        /* the same chip with its registers at the aperture tail */
        CHECK_EQ(m64_port_cursor_offset(mobility, 11, ap8, true), 0x7ff400);
        /* 4 MiB on an 8 MiB aperture: the top of the memory */
        CHECK_EQ(m64_port_cursor_offset(mobility, 7, ap8, false), 0x3ffc00);
        /* a 4 MiB aperture caps it, MMIO tail or not */
        CHECK_EQ(m64_port_cursor_offset(mobility, 11, ap4, false), 0x3ffc00);
        CHECK_EQ(m64_port_cursor_offset(mobility, 11, ap4, true), 0x3ff400);
        /* chips before the 264VT-B keep the MMIO area even with BAR2 */
        CHECK_EQ(m64_port_cursor_offset(ct, 5, ap8, false), 0x7ff400);
        CHECK_EQ(m64_port_cursor_offset(ct, 3, ap8, false), 0x3ffc00);
        /* aperture disabled but assigned by the BIOS: 8 MiB (1800-1807) */
        CHECK_EQ(m64_port_cursor_offset(mobility, 11, ap8 & ~3u, false), 0x7ffc00);
        /* no aperture: PreInit fails, no cursor */
        CHECK_EQ(m64_port_cursor_offset(mobility, 11, ap8 | 3, false), 0);
        CHECK_EQ(m64_port_cursor_offset(mobility, 11, 2, false), 0);
        CHECK_EQ(m64_port_cursor_offset(-1, 11, ap8, false), 0);
    }
    CHECK_EQ(m64_port_chip_dac_bits(m64_port_chip(0x4758, 0x4758)), 6);
    CHECK_EQ(m64_port_chip_dac_bits(m64_port_chip(0x4354, 0x4354)), 8);
}

int main(int argc, char **argv)
{
    print_digests = argc > 1 && !strcmp(argv[1], "--digests");
    test_panel();
    test_crt(0x4750, 16); /* Rage Pro */
    test_crt(0x4750, 32);
    test_crt(0x4750, 8);
    test_attach("E500 attach 1024x768x16", 0x4c4d, true, 16, 21 /* ATI_CHIP_MOBILITY */);
    test_attach("Mobility attach 1024x768x32", 0x4c52, true, 32, 21);
    test_attach("LT Pro attach 1024x768x16", 0x4c42, true, 16, 19 /* ATI_CHIP_264LTPRO */);
    test_attach("Rage XL attach 1024x768x32", 0x4752, false, 32, 20 /* ATI_CHIP_264XL */);
    test_attach("Rage Pro attach 1024x768x16", 0x4750, false, 16, 18 /* ATI_CHIP_264GTPRO */);
    variant_rev = 0x00; variant_mem_cntl = 3;
    test_attach("Rage IIc attach 1024x768x16", 0x4756, false, 16, 17 /* ATI_CHIP_264GT2C */);
    variant_no_bar2 = true; variant_rev = 0x01;
    test_attach("264VT-B tail MMIO attach 1024x768x16", 0x5654, false, 16, 11 /* 264VT-B (version 1) */);
    variant_no_bar2 = false; variant_rev = 0x64; variant_mem_cntl = 11;
    test_rom();
    test_chip_ids();
    chip_free_all(&chip);
    fprintf(stderr, "Mach64 DDX port: %s (%u checks, %u failures)\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
