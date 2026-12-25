/* Host gate of the 3dfx DDX port (fx-gap61 tdfxddx).
 * SPDX-License-Identifier: MIT
 *
 * Runs xf86-video-tdfx 1.5.0 (every source of the i386 build without DRI,
 * tdfx_driver.c through its generated view) and xorg-server 1.7.7 vgaHW
 * through the CiukiOS port against the register model of tdfx_ddx_model.h:
 *   kept       a Voodoo3 in a firmware VBE mode (16 and 32 bpp, 8 bpp CLUT):
 *              PreInit counts the memory and reads its BARs from the
 *              configuration space (writes refused), ScreenInit installs the
 *              command FIFO and cursor at the top of video memory and keeps
 *              every display register, VGA register and palette entry;
 *              LeaveVT keeps them too; EnterVT re-enters;
 *   2D         fills, copies in all four overlap directions, 8x8 pattern
 *              fills and scanline colour expansion through the command FIFO
 *              (including its wrap) against an independent software reference;
 *   cursor     the 64x64 two-plane image (64-bit interleave) at the cursor
 *              offset, position, colours, enable bit;
 *   DPMS, the command FIFO hand-over, an explicit application mode and its
 *   complete LeaveVT restore, a refused firmware frame, Banshee, VSA-100 and
 *   the Voodoo3 3000 clock, the time-bounded engine fault latching. */
#include "tdfx_ddx_model.h"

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
static void digest(const char *what)
{
    if (print_digests) printf("%s %s %016llx\n", scenario, what, (unsigned long long)chip_digest(&chip, digest_from));
    digest_from = chip.events;
}
static void start(uint16_t device, uint16_t subdevice, uint32_t vram, unsigned width, unsigned height, unsigned bpp)
{
    chip_init(&chip, device, subdevice, vram);
    chip_firmware_mode(&chip, width, height, bpp, width * (bpp / 8));
    chip.tracing = true;
    services = chip_services_template;
    services.ctx = &chip;
    struct xddx_pci pci = {.vendor=0x121a, .device=device, .revision=1, .bar0=CHIP_BAR0, .primary=true};
    pci.bar[0] = CHIP_BAR0; pci.bar_bytes[0] = 0x2000000;
    pci.bar[1] = CHIP_BAR1; pci.bar_bytes[1] = 2 * vram;
    pci.bar[2] = CHIP_IO; pci.bar_bytes[2] = 256;
    port = NULL;
    CHECK_EQ(tdfx_port_open(&pci, 0x121a, subdevice, &services, NULL, 0, &port), 0);
    CHECK(port != NULL);
    CHECK_EQ(chip.events, 0); /* PciProbe(PROBE_DETECT) touches no hardware */
    digest_from = 0;
}
static void finish(void)
{
    if (port) tdfx_port_destroy(port);
    port = NULL;
    CHECK_EQ(chip.live_allocs, 0);
    for (unsigned k = 0; k < 3; k++) CHECK_EQ(chip.maps[k], chip.unmaps[k]);
    CHECK(!chip.out_of_bounds); CHECK(!chip.bad_access); CHECK(!chip.bad_map);
    if (chip.bad_access) fprintf(stderr, "  unexpected access: %s\n", chip.bad_what);
}
static struct tdfx_info info(void) { struct tdfx_info i; tdfx_port_info(port, &i); return i; }
static bool same_display(const struct chip_display *before, const char *what)
{
    struct chip_display now;
    chip_display(&chip, &now);
    if (!memcmp(before, &now, sizeof(now))) return true;
    fprintf(stderr, "  display changed at %s: vidcfg %x->%x pll %x->%x dacmode %x->%x size %x->%x start %x->%x stride %x->%x vgainit0 %x->%x\n",
            what, before->vidcfg, now.vidcfg, before->pll, now.pll, before->dacmode, now.dacmode, before->size, now.size,
            before->start, now.start, before->stride, now.stride, before->vgainit0, now.vgainit0);
    return false;
}
static void reset_counters(void)
{
    chip.pll_writes = chip.dacmode_changes = chip.vidcfg_changes = chip.geometry_changes = chip.vgainit_changes = 0;
    chip.palette_writes = chip.vga_crtc_changes = chip.vga_seq_changes = chip.vga_misc_writes = 0;
}
static void no_picture_writes(const char *what)
{
    if (chip.pll_writes || chip.dacmode_changes || chip.vidcfg_changes || chip.geometry_changes || chip.vgainit_changes ||
        chip.palette_writes || chip.vga_crtc_changes || chip.vga_seq_changes || chip.vga_misc_writes)
        fprintf(stderr, "  picture writes at %s: pll %u dacmode %u vidcfg %u geometry %u vgainit %u palette %u crtc %u seq %u misc %u\n",
                what, chip.pll_writes, chip.dacmode_changes, chip.vidcfg_changes, chip.geometry_changes, chip.vgainit_changes,
                chip.palette_writes, chip.vga_crtc_changes, chip.vga_seq_changes, chip.vga_misc_writes);
    CHECK_EQ(chip.pll_writes, 0); CHECK_EQ(chip.dacmode_changes, 0); CHECK_EQ(chip.vidcfg_changes, 0);
    CHECK_EQ(chip.geometry_changes, 0); CHECK_EQ(chip.vgainit_changes, 0); CHECK_EQ(chip.palette_writes, 0);
    CHECK_EQ(chip.vga_crtc_changes, 0); CHECK_EQ(chip.vga_seq_changes, 0); CHECK_EQ(chip.vga_misc_writes, 0);
}

/* ---- software reference ---- */
static uint8_t *ref;
static unsigned ref_bytes, ref_pitch, ref_height;
static void ref_sync(void) { memcpy(ref, chip.vram, ref_pitch * ref_height); }
static void ref_put(int x, int y, uint32_t v) { memcpy(ref + (size_t)y * ref_pitch + (size_t)x * ref_bytes, &v, ref_bytes); }
static uint32_t ref_get(int x, int y) { uint32_t v = 0; memcpy(&v, ref + (size_t)y * ref_pitch + (size_t)x * ref_bytes, ref_bytes); return v; }
static bool frame_matches(const char *what)
{
    for (unsigned y = 0; y < ref_height; y++)
        if (memcmp(ref + (size_t)y * ref_pitch, chip.vram + (size_t)y * ref_pitch, ref_pitch)) {
            for (unsigned x = 0; x < ref_pitch; x++)
                if (ref[(size_t)y * ref_pitch + x] != chip.vram[(size_t)y * ref_pitch + x]) {
                    fprintf(stderr, "  %s: first difference at row %u byte %u: %02x, expected %02x\n", what, y, x,
                            chip.vram[(size_t)y * ref_pitch + x], ref[(size_t)y * ref_pitch + x]);
                    break;
                }
            return false;
        }
    return true;
}
static uint32_t pixel_mask(void) { return ref_bytes == 4 ? ~0u : (1u << (8 * ref_bytes)) - 1; }
static void ref_fill(int x, int y, int w, int h, uint32_t v)
{ for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) ref_put(x + i, y + j, v & pixel_mask()); }
static void ref_copy(int sx, int sy, int dx, int dy, int w, int h)
{
    uint8_t *tmp = malloc((size_t)w * h * 4);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { uint32_t v = ref_get(sx + i, sy + j); memcpy(tmp + ((size_t)j * w + i) * 4, &v, 4); }
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { uint32_t v; memcpy(&v, tmp + ((size_t)j * w + i) * 4, 4); ref_put(dx + i, dy + j, v); }
    free(tmp);
}
static void ref_pattern(int x, int y, int w, int h, const uint8_t pat[8], uint32_t fg, uint32_t bg)
{
    /* the pattern is anchored at the screen origin; leftmost pixel = bit 7 */
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++)
        ref_put(x + i, y + j, ((pat[(y + j) & 7] >> (7 - ((x + i) & 7))) & 1 ? fg : bg) & pixel_mask());
}
static void ref_expand(int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg)
{
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++)
        ref_put(x + i, y + j, ((bits[(size_t)j * stride + i / 8] >> (7 - (i & 7))) & 1 ? fg : bg) & pixel_mask());
}

/* ---- the 2D paths through the command FIFO ---- */
static void exercise_2d(unsigned width, unsigned height)
{
    uint32_t mask = pixel_mask();
    ref_sync();
    CHECK_EQ(tdfx_port_fill(port, 10, 12, 100, 50, 0x12345678u & mask), 0);
    ref_fill(10, 12, 100, 50, 0x12345678u);
    CHECK_EQ(tdfx_port_fill(port, (int)width - 7, (int)height - 3, 7, 3, 0x00abcdefu & mask), 0);
    ref_fill((int)width - 7, (int)height - 3, 7, 3, 0x00abcdefu);
    CHECK(frame_matches("fill"));
    /* overlapping copies in all four directions */
    static const int moves[4][2] = {{5, 3}, {-5, -3}, {7, -2}, {-6, 4}};
    for (unsigned k = 0; k < 4; k++) {
        int sx = 40, sy = 30, w = 120, h = 60;
        CHECK_EQ(tdfx_port_copy(port, sx, sy, sx + moves[k][0], sy + moves[k][1], w, h), 0);
        ref_copy(sx, sy, sx + moves[k][0], sy + moves[k][1], w, h);
        CHECK(frame_matches("overlapping copy"));
    }
    CHECK_EQ(tdfx_port_copy(port, 0, 0, 300, 200, 64, 64), 0);
    ref_copy(0, 0, 300, 200, 64, 64);
    CHECK(frame_matches("copy"));
    const uint8_t pat[8] = {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0xf1};
    CHECK_EQ(tdfx_port_pattern(port, 3, 5, 37, 21, pat, 0x00ff00ffu & mask, 0x0000ff00u & mask), 0);
    ref_pattern(3, 5, 37, 21, pat, 0x00ff00ffu, 0x0000ff00u);
    CHECK(frame_matches("pattern"));
    uint8_t bits[40 * 8];
    for (unsigned i = 0; i < sizeof(bits); i++) bits[i] = (uint8_t)(i * 37 + 11);
    CHECK_EQ(tdfx_port_expand(port, 17, 101, 61, 40, bits, 8, 0x00c0ffeeu & mask, 0x00102030u & mask), 0);
    ref_expand(17, 101, 61, 40, bits, 8, 0x00c0ffeeu, 0x00102030u);
    CHECK(frame_matches("colour expansion"));
    /* enough commands to wrap the 256 KiB command FIFO several times */
    unsigned jumps = chip.jumps;
    for (unsigned n = 0; n < 9000; n++) {
        int x = (int)(n * 13 % (width - 16)), y = (int)(n * 7 % (height - 16));
        CHECK_EQ(tdfx_port_fill(port, x, y, 9, 5, (n * 0x01010101u) & mask), 0);
        ref_fill(x, y, 9, 5, n * 0x01010101u);
    }
    CHECK(chip.jumps > jumps);
    CHECK(frame_matches("FIFO wrap"));
    CHECK_EQ(tdfx_port_sync(port), 0);
    CHECK(!tdfx_port_fault(port));
}
static void exercise_cursor(uint32_t vram)
{
    uint8_t source[512], mask[512];
    for (unsigned i = 0; i < 512; i++) { source[i] = (uint8_t)(i * 5 + 1); mask[i] = (uint8_t)(i * 3 + 7); }
    CHECK_EQ(tdfx_port_cursor_image(port, source, mask), 0);
    /* RealizeCursorInterleave0 + HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK and
     * BIT_ORDER_MSBFIRST (bits reversed in each byte), then
     * RealizeCursorInterleave64: per row, 8 bytes of the first plane (the
     * mask, swapped) and 8 bytes of the second (the source). */
    struct tdfx_layout lay;
    tdfx_port_layout(vram, &lay);
    CHECK_EQ(info().cursor_offset, lay.cursor);
    const uint8_t *image = chip.vram + lay.cursor;
    bool same = true;
    for (unsigned row = 0; row < 64 && same; row++) for (unsigned b = 0; b < 8; b++) {
        uint8_t m = mask[row * 8 + b], s = source[row * 8 + b], rm = 0, rs = 0;
        for (unsigned k = 0; k < 8; k++) { rm |= (uint8_t)((m >> k & 1) << (7 - k)); rs |= (uint8_t)((s >> k & 1) << (7 - k)); }
        if (image[row * 16 + b] != rm || image[row * 16 + 8 + b] != rs) { same = false; break; }
    }
    CHECK(same);
    CHECK_EQ(chip.io[R_HWCURPATADDR / 4], lay.cursor);
    CHECK_EQ(tdfx_port_cursor_colors(port, 0x00102030u, 0x00f0e0d0u), 0);
    CHECK_EQ(chip.io[R_HWCURC0 / 4], 0x00102030u);
    CHECK_EQ(chip.io[R_HWCURC1 / 4], 0x00f0e0d0u);
    CHECK_EQ(tdfx_port_cursor_move(port, 100, 50), 0);
    CHECK_EQ(chip.io[R_HWCURLOC / 4], (uint32_t)(50 + 64) << 16 | (100 + 64));
    CHECK_EQ(tdfx_port_cursor_show(port, true), 0);
    CHECK(chip.io[R_VIDPROCCFG / 4] & CURSOR_EN);
    CHECK_EQ(tdfx_port_cursor_show(port, false), 0);
    CHECK(!(chip.io[R_VIDPROCCFG / 4] & CURSOR_EN));
}

/* tdfx_driver.c CalcPLL (not Banshee), recomputed with the host's double:
 * the reference for the PLL value the port's soft-float build programs. */
static uint32_t calc_pll(int freq)
{
    const double ref = 14318.18;
    int best_error = freq, best_n = 0, best_m = 0, best_k = 0;
    for (int n = 1; n < 256; n++) {
        int f = (int)(ref * (n + 2));
        if (f < freq) {
            f = f / 3;
            if (freq - f < best_error) { best_error = freq - f; best_n = n; best_m = 1; best_k = 0; continue; }
        }
        for (int m = 1; m < 57; m++) for (int k = 0; k < 4; k++) {
            f = (int)(ref * (n + 2) / (m + 2) / (1 << k));
            if (abs(f - freq) < best_error) { best_error = abs(f - freq); best_n = n; best_m = m; best_k = k; }
        }
    }
    return (uint32_t)(best_n << 8 | best_m << 2 | best_k);
}
static void test_kept(uint16_t device, uint16_t subdevice, uint32_t vram, unsigned width, unsigned height, unsigned bpp)
{
    char name[64];
    snprintf(name, sizeof(name), "kept %04x %ux%ux%u", device, width, height, bpp);
    scenario = name;
    start(device, subdevice, vram, width, height, bpp);
    struct chip_display firmware;
    chip_display(&chip, &firmware);
    unsigned depth = bpp == 32 ? 24 : bpp;
    struct xddx_layout l = {bpp, depth, width};
    struct xddx_mode m = {width, height, 0};
    CHECK_EQ(tdfx_port_mode_valid(device, &l, &m, vram / 1024), 0);
    reset_counters();
    CHECK_EQ(tdfx_port_attach(port, &l, &m), 0);
    struct tdfx_info i = info();
    CHECK_EQ(i.state, XDDX_ACTIVE);
    CHECK(i.scanout_kept);
    CHECK(i.accel);
    CHECK(i.hw_cursor);
    CHECK(i.fifo_installed);
    CHECK_EQ(i.video_ram_kb, vram / 1024);
    CHECK_EQ(i.fb_offset, 0);
    CHECK_EQ(i.width, width); CHECK_EQ(i.height, height); CHECK_EQ(i.bpp, bpp);
    CHECK_EQ(i.pitch_bytes, width * (bpp / 8));
    CHECK_EQ(i.max_clock_khz, device == 3 ? 270000 : device == 5 && subdevice == 0x3a ? 350000 : device == 5 ? 300000 : 350000);
    struct tdfx_layout lay;
    tdfx_port_layout(vram, &lay);
    CHECK_EQ(i.fifo_offset, lay.fifo);
    CHECK_EQ(chip.fifo[F_BASEADDR0 / 4], lay.fifo >> 12);
    CHECK_EQ(chip.fifo[F_BASESIZE0 / 4], (TDFX_PORT_FIFO_BYTES >> 12) - 1 + 0x100u);
    CHECK(i.config_writes >= 4);          /* TDFXInitChips, refused */
    CHECK(chip.config_reads >= 4);
    CHECK(chip.dram_writes >= 1);         /* TDFXCountRam: miscInit1 (and dramInit1 off Banshee) */
    CHECK_EQ(chip.lfbcfg_writes > 0, 1);  /* TDFXSetLFBConfig: no tiled LFB region */
    CHECK_EQ(chip.io[R_LFBMEMORYCONFIG / 4] & 0x1fffu, (vram >> 12) & 0x1fffu);
    CHECK(i.kept_loads >= 1);
    no_picture_writes("attach");
    CHECK(same_display(&firmware, "attach"));
    digest("attach");
    ref_bytes = bpp / 8; ref_pitch = width * ref_bytes; ref_height = height;
    ref = malloc((size_t)ref_pitch * height);
    exercise_2d(width, height);
    no_picture_writes("2D");
    digest("2D");
    if (bpp > 8) {
        exercise_cursor(vram);
        digest("cursor");
    }
    CHECK(same_display(&firmware, "cursor"));
    /* DPMS, from DACMODE bits 1 (hsync off) and 3 (vsync off) */
    static const uint32_t dpms[4] = {0, 1u << 3, 1u << 1, (1u << 1) | (1u << 3)};
    for (int k = 3; k >= 0; k--) {
        CHECK_EQ(tdfx_port_dpms(port, k), 0);
        CHECK_EQ(chip.io[R_DACMODE / 4] & 0xau, dpms[k]);
    }
    CHECK(same_display(&firmware, "DPMS on"));
    digest("DPMS");
    /* the 3D owner takes the command FIFO and gives it back */
    CHECK_EQ(tdfx_port_fifo_release(port), 0);
    CHECK(!(chip.fifo[F_BASESIZE0 / 4] & 0x100u));
    CHECK(!info().fifo_installed);
    CHECK_EQ(tdfx_port_fifo_release(port), 0);
    CHECK_EQ(tdfx_port_fifo_reclaim(port), 0);
    CHECK(chip.fifo[F_BASESIZE0 / 4] & 0x100u);
    CHECK(info().fifo_installed);
    CHECK_EQ(tdfx_port_fill(port, 1, 1, 3, 3, 0x55u), 0);
    ref_fill(1, 1, 3, 3, 0x55u);
    CHECK(frame_matches("after FIFO hand-over"));
    digest("FIFO hand-over");
    /* VT switch: LeaveVT keeps the firmware's picture */
    reset_counters();
    CHECK_EQ(tdfx_port_leave(port), 0);
    CHECK_EQ(info().state, XDDX_AWAY);
    CHECK(!(chip.fifo[F_BASESIZE0 / 4] & 0x100u));
    no_picture_writes("LeaveVT");
    CHECK(same_display(&firmware, "LeaveVT"));
    digest("LeaveVT");
    CHECK_EQ(tdfx_port_attach(port, &l, &m), 0);
    CHECK(info().scanout_kept);
    CHECK_EQ(tdfx_port_fill(port, 2, 2, 4, 4, 0x33u), 0);
    ref_fill(2, 2, 4, 4, 0x33u);
    CHECK(frame_matches("re-attach"));
    no_picture_writes("re-attach");
    digest("re-attach");
    /* an explicit mode change (an application's 640x480x16): programmed */
    if (bpp == 16 && width != 640) {
        struct xddx_layout la = {16, 16, 640};
        struct xddx_mode ma = {640, 480, 0};
        reset_counters();
        CHECK_EQ(tdfx_port_enter(port, &la, &ma), 0);
        i = info();
        CHECK(!i.scanout_kept);
        CHECK_EQ(i.width, 640); CHECK_EQ(i.pitch_bytes, 1280);
        CHECK(chip.pll_writes > 0);
        CHECK_EQ(i.clock_khz, 25175);
        CHECK_EQ(chip.io[R_PLLCTRL0 / 4], calc_pll(25175));
        CHECK_EQ(chip.io[R_VIDSCREENSIZE / 4], 640u | 480u << 12);
        CHECK_EQ(chip.io[R_VIDDESKTOPOVERLAYSTRIDE / 4] & 0x3fffu, 1280u);
        CHECK_EQ(chip.io[R_VIDDESKTOPSTARTADDR / 4], 0);
        CHECK_EQ(chip.io[R_VIDPROCCFG / 4] >> 18 & 7u, 1u);
        CHECK(chip.io[R_VIDPROCCFG / 4] & 0x81u);
        ref_pitch = 1280; ref_height = 480;
        ref_sync();
        CHECK_EQ(tdfx_port_fill(port, 600, 400, 40, 80, 0x7777u), 0);
        ref_fill(600, 400, 40, 80, 0x7777u);
        CHECK(frame_matches("application mode"));
        digest("application mode");
        CHECK_EQ(tdfx_port_leave(port), 0);
        CHECK(same_display(&firmware, "application LeaveVT"));
        digest("application LeaveVT");
        reset_counters();
        CHECK_EQ(tdfx_port_attach(port, &l, &m), 0);
        CHECK(info().scanout_kept);
        no_picture_writes("shell after application");
        CHECK_EQ(tdfx_port_leave(port), 0);
        CHECK(same_display(&firmware, "final LeaveVT"));
        digest("final LeaveVT");
    }
    free(ref);
    finish();
}
/* A firmware frame that is not the validated screen: ScreenInit fails
 * before any display register is written; the firmware keeps its picture. */
static void test_refusals(void)
{
    scenario = "refused frame";
    start(5, 0x36, 16u << 20, 1024, 768, 16);
    chip.io[R_VIDDESKTOPSTARTADDR / 4] = 0x1000;
    struct chip_display firmware;
    chip_display(&chip, &firmware);
    struct xddx_layout l = {16, 16, 1024};
    struct xddx_mode m = {1024, 768, 0};
    reset_counters();
    CHECK(tdfx_port_attach(port, &l, &m) != 0);
    CHECK(info().keep_refusal && !strcmp(info().keep_refusal, "start_address"));
    CHECK(info().state != XDDX_ACTIVE);
    no_picture_writes("refused");
    CHECK(same_display(&firmware, "refused"));
    CHECK(!(chip.fifo[F_BASESIZE0 / 4] & 0x100u));
    digest("refused");
    finish();
    scenario = "refused stride";
    start(5, 0x36, 16u << 20, 800, 600, 16);
    chip.io[R_VIDDESKTOPOVERLAYSTRIDE / 4] = 2048;
    chip_display(&chip, &firmware);
    struct xddx_layout l8 = {16, 16, 800};
    struct xddx_mode m8 = {800, 600, 0};
    CHECK(tdfx_port_attach(port, &l8, &m8) != 0);
    CHECK(info().keep_refusal && !strcmp(info().keep_refusal, "stride"));
    CHECK(same_display(&firmware, "refused stride"));
    finish();
    scenario = "no configuration space";
    start(5, 0x36, 16u << 20, 1024, 768, 16);
    chip.config_absent = true;
    chip_display(&chip, &firmware);
    CHECK(tdfx_port_attach(port, &l, &m) != 0); /* MMIOAddr 0: the mapping is refused */
    CHECK(same_display(&firmware, "no configuration"));
    chip.bad_map = false;
    finish();
    scenario = "mode limits";
    struct xddx_layout big = {32, 24, 2048};
    struct xddx_mode huge = {2048, 1536, 0};
    CHECK(tdfx_port_mode_valid(5, &big, &huge, 8192) != 0);       /* 12 MiB frame in 8 MiB */
    struct xddx_layout odd = {16, 16, 1000};
    struct xddx_mode m1000 = {1000, 700, 0};
    CHECK(tdfx_port_mode_valid(5, &odd, &m1000, 16384) != 0);     /* pitch not a multiple of 16 pixels */
    struct xddx_layout fifteen = {16, 15, 1024};
    CHECK(tdfx_port_mode_valid(5, &fifteen, &m, 16384) != 0);     /* depth 15: not a tdfx depth */
    CHECK(tdfx_port_mode_valid(0x0001, &l, &m, 16384) != 0);      /* Voodoo Graphics: not this driver */
    CHECK_EQ(tdfx_port_mode_valid(9, &big, &huge, 32768), 0);
}
/* An engine that never finishes: every wait is bounded and latches. */
static void test_hang(void)
{
    scenario = "engine hang";
    start(5, 0x36, 16u << 20, 1024, 768, 16);
    struct xddx_layout l = {16, 16, 1024};
    struct xddx_mode m = {1024, 768, 0};
    CHECK_EQ(tdfx_port_attach(port, &l, &m), 0);
    chip.hang_engine = true;
    uint64_t before = chip.now_us;
    int e = tdfx_port_fill(port, 0, 0, 10, 10, 1);
    CHECK_EQ(e, -110);
    CHECK(tdfx_port_fault(port) != NULL);
    CHECK(chip.now_us - before < 3000000u);   /* bounded: no 3 s FIFO reset loop */
    CHECK(info().engine_timeouts >= 1);
    CHECK_EQ(tdfx_port_fill(port, 0, 0, 10, 10, 1), -110); /* latched */
    CHECK(tdfx_port_fifo_release(port) != 0);
    before = chip.now_us;
    (void)tdfx_port_leave(port);
    CHECK(chip.now_us - before < 3000000u);
    digest("hang");
    finish();
}
static uint64_t stopped_clock(void *ctx) { (void)ctx; return 100; }
static void test_reset(void)
{
    scenario = "upstream ResetFifo";
    start(9, 0, 32u << 20, 1024, 768, 32);
    struct xddx_layout l = {32, 24, 1024};
    struct xddx_mode m = {1024, 768, 0};
    CHECK_EQ(tdfx_port_attach(port, &l, &m), 0);
    CHECK_EQ(tdfx_port_fill(port, 0, 0, 10, 10, 0x123456), 0);
    struct chip_display before; chip_display(&chip, &before);
    uint32_t saved[28]; memcpy(saved, chip.r2d, sizeof(saved));
    chip.hang_engine = true; chip.recover_on_reset = true;
    uint64_t elapsed = chip.now_us;
    CHECK_EQ(tdfx_port_reset_fifo(port), 0);
    CHECK(chip.now_us - elapsed >= 4000000u && chip.now_us - elapsed < 4100000u);
    CHECK(!chip.hang_engine && !tdfx_port_fault(port));
    CHECK(same_display(&before, "reset kept scanout"));
    for (unsigned i = 2; i < 28; i++) CHECK_EQ(chip.r2d[i], saved[i]);
    CHECK_EQ(tdfx_port_fill(port, 0, 0, 10, 10, 0x654321), 0);
    CHECK_EQ(tdfx_port_sync(port), 0);
    CHECK_EQ(*(uint32_t *)chip.vram, 0x654321);
    /* A reset does not turn a persistent hang into an idle proof. */
    chip.hang_engine = true; chip.recover_on_reset = false;
    CHECK(tdfx_port_reset_fifo(port) != 0);
    CHECK(tdfx_port_fault(port) != NULL);
    chip.hang_engine = false;
    tdfx_port_fault_clear(port);
    services.now_us = stopped_clock;
    unsigned delays = chip.delays;
    CHECK_EQ(tdfx_port_reset_fifo(port), -110);
    CHECK_EQ(chip.delays - delays, 4000);
    services.now_us = sv_now;
    tdfx_port_fault_clear(port);
    chip.dead_misc = true;
    unsigned events = chip.events;
    CHECK_EQ(tdfx_port_reset_fifo(port), -5);
    bool seen_fault = false;
    for (unsigned i = events; i < chip.events; i++) {
        const struct chip_event *event = chip.trace + i;
        if (event->kind == T_MMIO_R && event->reg == R_MISCINIT0 && event->value == UINT32_MAX) seen_fault = true;
        if (seen_fault) CHECK(event->kind != T_MMIO_W);
    }
    CHECK(seen_fault);
    chip.dead_misc = false;
    tdfx_port_fault_clear(port);
    finish();
}
int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--reset")) {
        test_reset(); free(chip.vram); free(chip.trace);
        fprintf(stderr, "tdfx original reset: %u checks, %u failures\n", checks, failures);
        return failures ? 1 : 0;
    }
    print_digests = argc > 1 && !strcmp(argv[1], "--digests");
    test_kept(5, 0x36, 16u << 20, 1024, 768, 16);   /* Voodoo3 2000 */
    test_kept(5, 0x3a, 16u << 20, 1024, 768, 32);   /* Voodoo3 3000 */
    test_kept(5, 0x36, 16u << 20, 800, 600, 8);     /* CLUT: the palette is the firmware's */
    test_kept(3, 0x00, 16u << 20, 800, 600, 16);    /* Banshee */
    test_kept(9, 0x00, 32u << 20, 1280, 1024, 16);  /* VSA-100 */
    test_refusals();
    test_hang();
    free(chip.vram);
    free(chip.trace);
    if (chip.regwin) munmap(chip.regwin, CHIP_REGWIN_BYTES);
    if (!print_digests) fprintf(stderr, "%u checks, %u failures\n", checks, failures);
    if (failures) return 1;
    if (!print_digests) fprintf(stderr, "tdfx DDX port: PASS\n");
    return 0;
}
