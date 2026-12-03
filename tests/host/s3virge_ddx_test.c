/* Host gate of the S3 ViRGE DDX port (directive fx-s3virge).
 * SPDX-License-Identifier: MIT
 *
 * Runs the unmodified xf86-video-s3virge 1.10.4 driver and xorg-server 1.7.7
 * vgaHW through the CiukiOS port against the register model, for every chip
 * of the upstream PCI table:
 *   modes      every layout and default mode the driver validates; the mode
 *              the chip ends up displaying is decoded back from its registers
 *              (CRTC, pitch, PLL, pixel format) by independent arithmetic;
 *   VT switch  LeaveVT returns every register the driver saved; EnterVT and
 *              SwitchMode reach the same register image as ScreenInit;
 *   2D         fills, copies in all four overlap directions, pattern fills,
 *              colour expansion and image writes produce the pixels of an
 *              independent software reference;
 *   cursor, DPMS, palette, option handling, time bounds and fault latching.
 * `--digests` prints the per-scenario register-sequence digests kept in
 * s3virge_ddx_golden.txt. */
#include <execinfo.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include "s3virge_ddx_model.h"

static unsigned failures, checks;
static const char *scenario = "";
#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, scenario, #cond); } } while (0)
#define CHECK_EQ(a, b) do { checks++; long long a_ = (long long)(a), b_ = (long long)(b); if (a_ != b_) { failures++; \
    fprintf(stderr, "FAIL %s:%d [%s] %s = %lld (0x%llx), expected %s = %lld (0x%llx)\n", __FILE__, __LINE__, scenario, #a, a_, a_, #b, b_, b_); } } while (0)

struct chip_kind {
    uint16_t device;
    const char *name;
    uint32_t vram;   /* installed memory the strap encodes */
    uint8_t cr36;
    bool gx2, mx, vx, trio3d;
    bool scale16;    /* CRTC horizontal values doubled at 15/16 bpp */
};
/* CR36 memory straps: S3VPreInit's decode, i.e. data book CR36 bits 7-5. */
static const struct chip_kind kinds[] = {
    {0x5631, "ViRGE", 4u << 20, 0x00, false, false, false, false, true},
    {0x883d, "ViRGE/VX", 4u << 20, 0x20, false, false, true, false, false},
    {0x8a01, "ViRGE/DX-GX", 4u << 20, 0x00, false, false, false, false, true},
    {0x8a10, "ViRGE/GX2", 4u << 20, 0x40, true, false, false, false, false},
    {0x8c01, "ViRGE/MX", 4u << 20, 0x40, false, true, false, false, false},
    {0x8c03, "ViRGE/MX+", 2u << 20, 0xc0, false, true, false, false, false},
    {0x8904, "Trio3D", 4u << 20, 0x00, false, false, false, true, true},
    {0x8a13, "Trio3D/2X", 4u << 20, 0x40, true, false, false, false, false},
};
#define NKINDS (sizeof(kinds) / sizeof(*kinds))

static struct chip chip;
static struct xddx_services services;
static struct xddx *port;
static const struct chip_kind *kind;
static bool print_digests;

static void start(const struct xddx_option *options, unsigned count)
{
    chip_init(&chip, kind->device, kind->vram, kind->cr36);
    chip.tracing = true;
    services = chip_services_template;
    services.ctx = &chip;
    const struct xddx_pci pci = {.vendor=0x5333, .device=kind->device, .revision=1, .bar0=CHIP_BAR0, .primary=true};
    port = NULL;
    CHECK_EQ(s3v_port_open(&pci, &services, options, count, &port), 0);
    CHECK(port != NULL);
    CHECK_EQ(chip.events, 0); /* S3VProbe touches no hardware */
}
static void finish(void)
{
    if (port) s3v_port_destroy(port);
    port = NULL;
    CHECK_EQ(chip.live_allocs, 0);
    for (unsigned k = 0; k < 3; k++) CHECK_EQ(chip.maps[k] - (chip.refuse_vga_map && k == XDDX_MAP_VGA ? chip.maps[k] : 0), chip.unmaps[k]);
    CHECK(!chip.out_of_bounds); CHECK(!chip.bad_access); CHECK(!chip.bad_map);
    for (unsigned i = 0; i < CHIP_GUARD; i++) if (chip.vram[chip.vram_bytes + i] != 0xA5) { CHECK(!"guard page written"); break; }
    chip_free_all(&chip);
}

/* ---- the firmware state the driver must give back ---- */
struct snapshot {
    uint8_t misc, enable, sr[256], cr[256], gr[256], ar[32], dac[768], dac_mask;
    uint32_t streams[32], mmpr[4];
};
static void snap(struct snapshot *s)
{
    s->misc = chip.misc; s->enable = chip.enable; s->dac_mask = chip.dac_mask;
    memcpy(s->sr, chip.sr, 256); memcpy(s->cr, chip.cr, 256); memcpy(s->gr, chip.gr, 256);
    memcpy(s->ar, chip.ar, 32); memcpy(s->dac, chip.dac, 768);
    memcpy(s->streams, &chip.mmio[0x8180 / 4], sizeof(s->streams));
    memcpy(s->mmpr, &chip.mmio[0x8200 / 4], sizeof(s->mmpr));
}
/* Registers upstream changes and never restores, each with its reason; any
 * other difference fails. */
static bool cr_volatile(unsigned i)
{
    if (i == 0x45) return true;                 /* cursor enable: S3VHideCursor leaves bit 0 clear */
    if (i >= 0x46 && i <= 0x4f) return true;    /* cursor position, colours, storage address */
    if (i == 0x59 || i == 0x5a) return true;    /* S3VEnableMmio rewrites the linear address (same value) */
    if (i == 0x11) return true;                 /* vgaHWRestore: CRTC write-protect bit toggled, value restored below */
    return false;
}
static void check_restored(const struct snapshot *before, bool streams_ran)
{
    struct snapshot now;
    snap(&now);
    CHECK_EQ(now.misc, before->misc);
    CHECK_EQ(now.enable, before->enable | 1); /* S3VEnableMmio sets the VGA enable bit */
    for (unsigned i = 0; i < 256; i++) {
        if (i == 0x0d && !kind->trio3d) { /* SR0D sync bits: only DPMS writes them */ }
        if (now.sr[i] != before->sr[i]) {
            /* SR00 reset sequence ends at 3; SR15 PLL load pulse restores the saved value */
            fprintf(stderr, "  sr%02x %02x -> %02x\n", i, before->sr[i], now.sr[i]);
            CHECK(!"sequencer register not restored");
        }
        if (now.cr[i] != before->cr[i] && !cr_volatile(i)) {
            /* CR40 bit 0 on the Trio3D: S3VDisableMmio/EnableMmio set it */
            if (i == 0x40 && kind->trio3d && now.cr[i] == (before->cr[i] | 1)) continue;
            /* GX2/MX: S3VWriteMode ends with the primary stream threshold 1Fh */
            if (i == 0x85 && (kind->gx2 || kind->mx) && now.cr[i] == 0x1f) continue;
            fprintf(stderr, "  cr%02x %02x -> %02x\n", i, before->cr[i], now.cr[i]);
            CHECK(!"CRTC register not restored");
        }
        if (now.gr[i] != before->gr[i]) { fprintf(stderr, "  gr%02x %02x -> %02x\n", i, before->gr[i], now.gr[i]); CHECK(!"graphics register not restored"); }
    }
    CHECK_EQ(now.cr[0x11], before->cr[0x11]);
    for (unsigned i = 0; i < 21; i++) CHECK_EQ(now.ar[i], before->ar[i]);
    CHECK(!memcmp(now.dac, before->dac, 768));
    CHECK_EQ(chip.ar_index & 0x20, 0x20); /* display enabled again */
    CHECK_EQ(chip.sr[1] & 0x20, 0);
    if (!kind->gx2 && !kind->mx) for (unsigned i = 0; i < 4; i++) CHECK_EQ(now.mmpr[i], before->mmpr[i]);
    (void)streams_ran;
}

/* ---- decode the displayed mode back from the registers ---- */
struct decoded { unsigned hdisplay, htotal, vdisplay, vtotal, pitch, clock_khz; bool doublescan, streams; unsigned format; };
static void decode(struct decoded *d)
{
    unsigned ext_h = chip.cr[0x5d], ext_v = chip.cr[0x5e];
    d->hdisplay = ((chip.cr[0x01] | (ext_h & 2) << 7) + 1) * 8;
    d->htotal = ((chip.cr[0x00] | (ext_h & 1) << 8) + 5) * 8;
    d->vdisplay = (chip.cr[0x12] | (chip.cr[0x07] & 2) << 7 | (chip.cr[0x07] & 0x40) << 3 | (ext_v & 2) << 9) + 1;
    d->vtotal = (chip.cr[0x06] | (chip.cr[0x07] & 1) << 8 | (chip.cr[0x07] & 0x20) << 4 | (ext_v & 1) << 10) + 2;
    d->pitch = (chip.cr[0x13] | (chip.cr[0x51] & 0x30) << 4) * 8;
    d->doublescan = chip.cr[0x09] & 0x80;
    d->streams = (chip.cr[0x67] & 0x0c) == 0x0c || ((kind->gx2 || kind->mx) && (chip.cr[0x67] & 0x0c));
    d->format = chip.cr[0x67] >> 4;
    /* DCLK PLL (data book: f = 14.318 MHz * (M + 2) / ((N1 + 2) * 2^N2)). */
    unsigned m = chip.sr[0x13] & 0x7f, n1 = chip.sr[0x12] & 0x1f, n2;
    if (kind->gx2 || kind->mx) n2 = ((chip.sr[0x12] >> 6) & 3) | (chip.sr[0x29] & 1) << 2;
    else n2 = chip.sr[0x12] >> 5;
    d->clock_khz = (unsigned)(14318180ull * (m + 2) / ((n1 + 2) * (1u << n2)) / 1000);
}
struct modeline { unsigned w, h, refresh, clock, htotal, vtotal; bool doublescan; };
/* The VESA DMT entries the scenarios use (hw/xfree86/common/vesamodes). */
static const struct modeline modelines[] = {
    {640, 480, 60, 25175, 800, 525, false}, {640, 480, 75, 31500, 840, 500, false},
    {640, 480, 85, 36000, 832, 509, false}, {800, 600, 60, 40000, 1056, 628, false},
    {800, 600, 75, 49500, 1056, 625, false}, {800, 600, 85, 56300, 1048, 631, false},
    {1024, 768, 60, 65000, 1344, 806, false}, {1024, 768, 75, 78750, 1312, 800, false},
    {1024, 768, 85, 94500, 1376, 808, false}, {1280, 1024, 60, 108000, 1688, 1066, false},
    {1280, 1024, 75, 135000, 1688, 1066, false}, {640, 400, 85, 31500, 832, 445, false},
    {320, 240, 60, 12587, 400, 262, true}, {400, 300, 60, 20000, 528, 314, true},
    {512, 384, 60, 32500, 672, 403, true},
};
#define NMODELINES (sizeof(modelines) / sizeof(*modelines))
static unsigned hscale(unsigned bpp, unsigned clock)
{
    /* S3VModeInit HorizScaleFactor: the original DAC clocks 15/16-bit pixels
     * in two halves, so the CRTC counts twice per pixel. */
    if (!kind->scale16 || bpp != 16) return 1;
    return kind->trio3d && clock > 115000 ? 1 : 2;
}
static void check_mode(const struct xddx_layout *l, const struct modeline *m)
{
    struct decoded d;
    decode(&d);
    unsigned scale = hscale(l->bpp, m->clock);
    CHECK_EQ(d.hdisplay, m->w * scale);
    CHECK_EQ(d.htotal, m->htotal * scale);
    CHECK_EQ(d.vdisplay, m->doublescan ? m->h * 2 : m->h);
    CHECK_EQ(d.vtotal, m->doublescan ? m->vtotal * 2 : m->vtotal);
    CHECK_EQ(d.doublescan, m->doublescan);
    CHECK_EQ(d.pitch, l->pitch_pixels * ((l->bpp + 7) / 8));
    unsigned want = m->clock;
    /* MX: refclk_fact is 1.0 with the model's MCLK PLL (above 60 MHz). */
    long error = (long)d.clock_khz - (long)want;
    if (error < 0) error = -error;
    CHECK(error * 200 <= (long)want); /* within 0.5 % */
    switch (l->depth) {
    case 8: CHECK(d.format == 0 || d.format == 1); break;
    case 15: CHECK(d.format == 2 || d.format == 3); break;
    case 16: CHECK(d.format == 4 || d.format == 5); break;
    default: CHECK(d.format == 0xd || (d.format == 7 && l->bpp == 24)); break;
    }
    struct s3v_info info;
    s3v_port_info(port, &info);
    CHECK_EQ(d.streams, info.streams);
    CHECK_EQ(chip.misc & 0x0c, 0x0c);           /* clock select 3: the programmable PLL */
    CHECK_EQ(chip.cr[0x33], 0x20);
    if (!kind->trio3d) CHECK_EQ(chip.cr[0x53] & 0x08, 0x08); /* new MMIO stays enabled */
    CHECK_EQ(chip.sr[1] & 0x20, 0);             /* screen on */
    CHECK_EQ(chip.ar_index & 0x20, 0x20);
    CHECK_EQ(chip.cr[0x69] & 0x0f, 0);          /* viewport at the framebuffer origin */
    CHECK_EQ(chip.cr[0x0c], 0); CHECK_EQ(chip.cr[0x0d], 0);
    CHECK_EQ(info.width, m->w); CHECK_EQ(info.height, m->h); CHECK_EQ(info.refresh, m->refresh);
    CHECK_EQ(info.clock_khz, m->clock);
    CHECK_EQ(info.pitch_bytes, l->pitch_pixels * ((l->bpp + 7) / 8));
    CHECK_EQ(info.state, XDDX_ACTIVE);
}
static void mode_registers(uint8_t out[600])
{
    memcpy(out, chip.cr, 256); memcpy(out + 256, chip.sr, 256); memcpy(out + 512, chip.gr, 16);
    memcpy(out + 528, chip.ar, 21); out[549] = chip.misc;
    memset(out + 550, 0, 50);
    /* cursor registers are not part of a mode */
    for (unsigned i = 0x45; i <= 0x4f; i++) out[i] = 0;
}

static const struct xddx_layout layouts[] = {
    {8, 8, 640}, {8, 8, 800}, {8, 8, 1024}, {8, 8, 1280},
    {16, 16, 640}, {16, 16, 800}, {16, 16, 1024}, {16, 15, 640}, {16, 15, 1024},
    {24, 24, 640}, {24, 24, 800}, {32, 24, 640}, {32, 24, 800},
    {8, 8, 320}, {16, 16, 512},
};
#define NLAYOUTS (sizeof(layouts) / sizeof(*layouts))

static void digest_line(const char *what, const struct xddx_layout *l, const struct modeline *m, unsigned from)
{
    if (!print_digests) return;
    printf("%04x %s %ux%u-%u bpp%u depth%u pitch%u %016llx\n", kind->device, what, m->w, m->h, m->refresh,
           l->bpp, l->depth, l->pitch_pixels, (unsigned long long)chip_digest(&chip, from));
}

/* Every layout x mode the driver validates: ScreenInit, LeaveVT, EnterVT,
 * CloseScreen. */
static void test_modes(void)
{
    unsigned programmed = 0;
    for (unsigned li = 0; li < NLAYOUTS; li++) for (unsigned mi = 0; mi < NMODELINES; mi++) {
        const struct xddx_layout *l = &layouts[li];
        const struct modeline *m = &modelines[mi];
        const struct xddx_mode mode = {m->w, m->h, m->refresh};
        char label[96];
        snprintf(label, sizeof(label), "%s %ux%u@%u %ubpp depth %u pitch %u", kind->name, m->w, m->h, m->refresh, l->bpp, l->depth, l->pitch_pixels);
        scenario = label;
        bool valid = !s3v_port_mode_valid(kind->device, l, &mode, kind->vram / 1024);
        /* Only the mode whose width is the layout pitch: other sizes are the
         * SwitchMode scenario. */
        if (m->w != l->pitch_pixels) continue;
        start(NULL, 0);
        struct snapshot firmware;
        snap(&firmware);
        unsigned from = chip.events;
        uint64_t began = chip.now_us;
        int e = s3v_port_enter(port, l, &mode);
        if (!valid) {
            CHECK(e != 0);
            if (e == -22) { /* refused by the catalogue before any access */ }
            finish();
            continue;
        }
        CHECK_EQ(e, 0);
        if (e) { finish(); continue; }
        programmed++;
        CHECK(chip.now_us - began < 400000); /* PreInit + ScreenInit: no multi-second mode set */
        digest_line("screeninit", l, m, from);
        check_mode(l, m);
        uint8_t first[600], again[600];
        mode_registers(first);
        struct s3v_info info;
        s3v_port_info(port, &info);
        CHECK_EQ(info.video_ram_kb, kind->vram / 1024);
        CHECK_EQ(info.cursor_offset, kind->vram - 1024);
        CHECK_EQ(info.accel, l->bpp != 32);  /* upstream: "32 bit Accel currently broken" */
        CHECK_EQ(info.solid_fill, l->bpp != 32 && !kind->trio3d);
        CHECK_EQ(info.color_expand, l->bpp != 32 && !kind->gx2);
        CHECK(info.hw_cursor);
        CHECK_EQ(s3v_port_fault(port) == NULL, 1);
        /* VT switch away: the firmware state returns. */
        from = chip.events; began = chip.now_us;
        CHECK_EQ(s3v_port_leave(port), 0);
        CHECK(chip.now_us - began < 200000);
        digest_line("leavevt", l, m, from);
        check_restored(&firmware, info.streams);
        s3v_port_info(port, &info);
        CHECK_EQ(info.state, XDDX_AWAY);
        { /* away: no device access at all until the next enter */
            unsigned quiet = chip.events;
            CHECK_EQ(s3v_port_fill(port, 0, 0, 4, 4, 0), -22);
            CHECK_EQ(s3v_port_cursor_move(port, 1, 1), -22);
            CHECK_EQ(s3v_port_dpms(port, 0), -22);
            CHECK_EQ(s3v_port_sync(port), -22);
            CHECK_EQ(chip.events, quiet);
        }
        CHECK_EQ(s3v_port_leave(port), 0); /* idempotent, no access */
        /* VT switch back: same register image as the first mode set. */
        from = chip.events; began = chip.now_us;
        CHECK_EQ(s3v_port_enter(port, l, &mode), 0);
        CHECK(chip.now_us - began < 200000);
        digest_line("entervt", l, m, from);
        check_mode(l, m);
        mode_registers(again);
        CHECK(!memcmp(first, again, sizeof(first)));
        /* Server exit while active: CloseScreen restores too. */
        CHECK_EQ(s3v_port_close(port), 0);
        check_restored(&firmware, info.streams);
        s3v_port_info(port, &info);
        CHECK_EQ(info.state, XDDX_CLOSED);
        finish();
    }
    scenario = kind->name;
    CHECK(programmed >= 20);
}

/* SwitchMode inside one layout, and a layout change (other depth). */
static void test_switch(void)
{
    scenario = "switch";
    start(NULL, 0);
    struct snapshot firmware;
    snap(&firmware);
    const struct xddx_layout l = {16, 16, 1024}, small = {8, 8, 640};
    const struct modeline *big = &modelines[6], *mid = &modelines[3], *low = &modelines[0];
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){1024, 768, 60}), 0);
    check_mode(&l, big);
    uint8_t direct[600], switched[600];
    unsigned maps = chip.maps[0];
    unsigned from = chip.events;
    uint64_t began = chip.now_us;
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    CHECK(chip.now_us - began < 150000);
    digest_line("switchmode", &l, mid, from);
    check_mode(&l, mid);
    CHECK_EQ(chip.maps[0], maps); /* no remap, no PreInit: S3VSwitchMode only */
    mode_registers(switched);
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0); /* same mode: nothing */
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){640, 480, 0}), 0);  /* default refresh */
    check_mode(&l, low);
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    mode_registers(direct);
    CHECK(!memcmp(direct, switched, sizeof(direct)));
    /* Unknown size or refresh: refused without touching the chip. */
    from = chip.events;
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){801, 600, 60}), -22);
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 61}), -22);
    CHECK_EQ(s3v_port_enter(port, &(struct xddx_layout){16, 16, 2049}, &(struct xddx_mode){800, 600, 60}), -22);
    CHECK_EQ(s3v_port_enter(port, &(struct xddx_layout){16, 24, 800}, &(struct xddx_mode){800, 600, 60}), -22);
    CHECK_EQ(chip.events, from);
    /* Other depth: the first screen closes (firmware state), the second starts. */
    CHECK_EQ(s3v_port_enter(port, &small, &(struct xddx_mode){640, 480, 60}), 0);
    check_mode(&small, low);
    CHECK_EQ(s3v_port_leave(port), 0);
    check_restored(&firmware, false);
    /* And back to the first layout while away: CloseScreen without a mode
     * write, then ScreenInit. */
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){1024, 768, 60}), 0);
    check_mode(&l, big);
    CHECK_EQ(s3v_port_close(port), 0);
    check_restored(&firmware, false);
    /* More configurations than slots: the least recently used one that does
     * not own the hardware is discarded and built again on demand. */
    static const struct xddx_layout many[] = {{8, 8, 640}, {8, 8, 800}, {16, 16, 640}, {16, 16, 800}, {16, 15, 640},
                                             {24, 24, 640}, {8, 8, 1024}, {16, 16, 1024}, {8, 8, 640}, {16, 16, 800}};
    for (unsigned round = 0; round < 2; round++) for (unsigned i = 0; i < sizeof(many) / sizeof(*many); i++) {
        const struct xddx_mode mode = {many[i].pitch_pixels, many[i].pitch_pixels * 3 / 4, 60};
        CHECK_EQ(s3v_port_enter(port, &many[i], &mode), 0);
        struct s3v_info info;
        s3v_port_info(port, &info);
        CHECK_EQ(info.width, mode.width); CHECK_EQ(info.bpp, many[i].bpp); CHECK_EQ(info.depth, many[i].depth);
        if (i & 1) CHECK_EQ(s3v_port_leave(port), 0);
    }
    CHECK_EQ(s3v_port_close(port), 0);
    check_restored(&firmware, false);
    finish();
}

/* ---- 2D against a software reference ---- */
static uint8_t *reference;
static unsigned ref_pitch, ref_bytes;
static void ref_put(int x, int y, uint32_t v) { memcpy(reference + (size_t)y * ref_pitch + (size_t)x * ref_bytes, &v, ref_bytes); }
static uint32_t ref_get(int x, int y) { uint32_t v = 0; memcpy(&v, reference + (size_t)y * ref_pitch + (size_t)x * ref_bytes, ref_bytes); return v; }
static void compare(unsigned rows)
{
    if (memcmp(reference, chip.vram, (size_t)rows * ref_pitch)) {
        for (size_t i = 0; i < (size_t)rows * ref_pitch; i++) if (reference[i] != chip.vram[i]) {
            fprintf(stderr, "  first difference at x=%zu y=%zu: %02x expected %02x\n", (i % ref_pitch) / ref_bytes, i / ref_pitch, chip.vram[i], reference[i]);
            break;
        }
        CHECK(!"pixels differ from the reference");
    } else checks++;
}
static void test_2d(unsigned bpp)
{
    char label[64];
    snprintf(label, sizeof(label), "2d %ubpp", bpp);
    scenario = label;
    start(NULL, 0);
    const struct xddx_layout l = {bpp, bpp == 32 ? 24 : bpp, 640};
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){640, 480, 60}), 0);
    struct s3v_info info;
    s3v_port_info(port, &info);
    unsigned rows = 480;
    ref_bytes = bpp / 8; ref_pitch = 640 * ref_bytes;
    reference = malloc((size_t)rows * ref_pitch);
    uint32_t seed = 0x1234567u * bpp;
    for (size_t i = 0; i < (size_t)rows * ref_pitch; i++) { seed = seed * 1103515245u + 12345u; chip.vram[i] = reference[i] = (uint8_t)(seed >> 16); }
    uint32_t mask = bpp == 8 ? 0xff : bpp == 16 ? 0xffff : 0xffffff;
    unsigned commands = chip.commands;
    if (bpp == 32) {
        /* No XAA record at 32 bpp: every primitive is refused untouched. */
        unsigned from = chip.events;
        CHECK_EQ(s3v_port_fill(port, 0, 0, 8, 8, 1), -95);
        CHECK_EQ(s3v_port_copy(port, 0, 0, 8, 8, 8, 8), -95);
        CHECK_EQ(s3v_port_pattern(port, 0, 0, 8, 8, (const uint8_t[8]){1, 2, 3, 4, 5, 6, 7, 8}, 1, 2), -95);
        CHECK_EQ(s3v_port_sync(port), 0);
        CHECK_EQ(chip.events, from);
        free(reference);
        finish();
        return;
    }
    /* Solid fills. */
    static const int fills[][4] = {{0, 0, 640, 480}, {5, 7, 1, 1}, {13, 400, 600, 80}, {639, 0, 1, 480}, {31, 31, 33, 65}, {100, 479, 540, 1}};
    for (unsigned i = 0; i < 6; i++) {
        uint32_t colour = (0x00a5c3e1u * (i + 3)) & mask;
        unsigned data_before=chip.data_dwords,commands_before=chip.commands;
        int e = s3v_port_fill(port, fills[i][0], fills[i][1], fills[i][2], fills[i][3], colour | ~mask);
        CHECK_EQ(e, 0);
        if(!info.solid_fill) {
            CHECK(kind->trio3d); /* donor hook stays absent */
            unsigned expected=2;
            for(int n=1;n<fills[i][2];n=n< fills[i][2]-n ? n+n : fills[i][2])expected++;
            for(int n=1;n<fills[i][3];n=n< fills[i][3]-n ? n+n : fills[i][3])expected++;
            CHECK_EQ(chip.data_dwords-data_before,2); /* area-independent native seed */
            CHECK_EQ(chip.commands-commands_before,expected);
        }
        for (int y = 0; y < fills[i][3]; y++) for (int x = 0; x < fills[i][2]; x++) ref_put(fills[i][0] + x, fills[i][1] + y, colour);
        compare(rows);
    }
    CHECK(chip.commands > commands); /* direct fill or the Trio3D seed/copy engine path */
    /* Copies: disjoint, and overlapping in each direction (the engine must
     * start at the far corner). Includes the widths of the BLT_BUG band. */
    static const int copies[][6] = {
        {0, 0, 320, 240, 200, 100}, {10, 10, 14, 14, 300, 200}, {14, 14, 10, 10, 300, 200},
        {10, 14, 14, 10, 300, 200}, {14, 10, 10, 14, 300, 200}, {50, 50, 51, 50, 500, 300},
        {51, 50, 50, 50, 500, 300}, {50, 50, 50, 51, 500, 300}, {50, 51, 50, 50, 500, 300},
        {7, 7, 400, 300, 26, 9}, {7, 7, 300, 300, 32, 9}, {7, 7, 200, 300, 51, 9}, {7, 7, 100, 300, 64, 9},
        {600, 440, 0, 0, 40, 40},
    };
    for (unsigned i = 0; i < sizeof(copies) / sizeof(*copies); i++) {
        const int *c = copies[i];
        CHECK_EQ(s3v_port_copy(port, c[0], c[1], c[2], c[3], c[4], c[5]), 0);
        uint8_t *block = malloc((size_t)c[4] * c[5] * ref_bytes);
        for (int y = 0; y < c[5]; y++) memcpy(block + (size_t)y * c[4] * ref_bytes, reference + (size_t)(c[1] + y) * ref_pitch + (size_t)c[0] * ref_bytes, (size_t)c[4] * ref_bytes);
        for (int y = 0; y < c[5]; y++) memcpy(reference + (size_t)(c[3] + y) * ref_pitch + (size_t)c[2] * ref_bytes, block + (size_t)y * c[4] * ref_bytes, (size_t)c[4] * ref_bytes);
        free(block);
        compare(rows);
    }
    /* 8x8 pattern fills: pattern[y & 7] & (0x80 >> (x & 7)), the kernel's
     * swdib_pattern rule, anchored at the screen origin. */
    static const uint8_t patterns[][8] = {{0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55}, {0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01},
                                          {0xff, 0x00, 0xf0, 0x0f, 0x81, 0x18, 0x3c, 0xc3}};
    static const int pats[][4] = {{0, 0, 640, 480}, {3, 5, 61, 43}, {17, 250, 9, 200}};
    for (unsigned i = 0; i < 3; i++) {
        uint32_t fg = (0x00f1e2d3u >> i) & mask, bg = (0x00112233u << i) & mask;
        CHECK_EQ(s3v_port_pattern(port, pats[i][0], pats[i][1], pats[i][2], pats[i][3], patterns[i], fg, bg), 0);
        for (int y = pats[i][1]; y < pats[i][1] + pats[i][3]; y++) for (int x = pats[i][0]; x < pats[i][0] + pats[i][2]; x++)
            ref_put(x, y, patterns[i][y & 7] & (0x80u >> (x & 7)) ? fg : bg);
        compare(rows);
    }
    /* Colour expansion of a 1-bpp bitmap (opaque). */
    {
        enum { W = 77, H = 19, STRIDE = 12 };
        uint8_t bits[STRIDE * H];
        for (unsigned i = 0; i < sizeof(bits); i++) { seed = seed * 1103515245u + 12345u; bits[i] = (uint8_t)(seed >> 20); }
        uint32_t fg = 0x00c0ffeeu & mask, bg = 0x00012345u & mask;
        int e = s3v_port_expand(port, 201, 33, W, H, bits, STRIDE, fg, bg);
        if (!info.color_expand) CHECK_EQ(e, -95);
        else {
            CHECK_EQ(e, 0);
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) ref_put(201 + x, 33 + y, bits[y * STRIDE + x / 8] & (0x80u >> (x & 7)) ? fg : bg);
            compare(rows);
        }
    }
    /* Image write with a raster operation (GXxor); GXcopy is declined. */
    {
        enum { W = 45, H = 11 };
        unsigned stride = (W * ref_bytes + 7) & ~3u;
        uint8_t *rowsbuf = malloc((size_t)stride * H);
        for (unsigned i = 0; i < stride * H; i++) { seed = seed * 1103515245u + 12345u; rowsbuf[i] = (uint8_t)(seed >> 18); }
        CHECK_EQ(s3v_port_image(port, 400, 300, W, H, rowsbuf, stride, 3 /* GXcopy */), -95);
        CHECK_EQ(s3v_port_image(port, 400, 300, W, H, rowsbuf, stride, 6 /* GXxor */), 0);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            uint32_t v = 0;
            memcpy(&v, rowsbuf + (size_t)y * stride + (size_t)x * ref_bytes, ref_bytes);
            ref_put(400 + x, 300 + y, ref_get(400 + x, 300 + y) ^ v);
        }
        compare(rows);
        free(rowsbuf);
    }
    /* Bounds are refused before any submission. */
    commands = chip.commands;
    CHECK_EQ(s3v_port_fill(port, -1, 0, 4, 4, 0), -22);
    CHECK_EQ(s3v_port_fill(port, 637, 0, 4, 4, 0), -22);
    CHECK_EQ(s3v_port_fill(port, 0, 0, 0, 4, 0), -22);
    CHECK_EQ(s3v_port_fill(port, 0, 100000, 4, 4, 0), -22);
    CHECK_EQ(s3v_port_copy(port, 0, 0, 638, 0, 4, 4), -22);
    CHECK_EQ(chip.commands, commands);
    CHECK(!chip.cpu.active);
    CHECK_EQ(s3v_port_sync(port), 0);
    /* Not active: no drawing. */
    CHECK_EQ(s3v_port_leave(port), 0);
    CHECK_EQ(s3v_port_fill(port, 0, 0, 4, 4, 0), -22);
    CHECK_EQ(chip.commands, commands);
    free(reference);
    finish();
}

/* ---- hardware cursor ---- */
static uint8_t reverse8(uint8_t v) { uint8_t r = 0; for (unsigned i = 0; i < 8; i++) if (v & (1u << i)) r |= 0x80u >> i; return r; }
static void test_cursor(void)
{
    scenario = "cursor";
    start(NULL, 0);
    const struct xddx_layout l = {16, 16, 800};
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    uint8_t source[512], mask[512];
    uint32_t seed = 99;
    for (unsigned i = 0; i < 512; i++) { seed = seed * 1103515245u + 12345u; source[i] = (uint8_t)(seed >> 16); mask[i] = (uint8_t)(seed >> 24); }
    CHECK_EQ(s3v_port_cursor_image(port, source, mask), 0);
    /* S3 cursor storage: per row, 16 bits of the first plane then 16 bits of
     * the second, leftmost pixel in the most significant bit. The driver's
     * flags make the first plane the mask (inverted on GX2/MX) and the second
     * source AND mask. */
    const uint8_t *stored = chip.vram + kind->vram - 1024;
    bool same = true;
    for (unsigned row = 0; row < 64 && same; row++) for (unsigned pair = 0; pair < 4; pair++) for (unsigned b = 0; b < 2; b++) {
        uint8_t m = mask[row * 8 + pair * 2 + b], s = source[row * 8 + pair * 2 + b];
        uint8_t first = reverse8(m), second = reverse8(s & m);
        if (kind->gx2 || kind->mx) first = (uint8_t)~first;
        if (stored[row * 16 + pair * 4 + b] != first || stored[row * 16 + pair * 4 + 2 + b] != second) same = false;
    }
    CHECK(same);
    CHECK_EQ(chip.cr[0x4d], ((kind->vram - 1024) / 1024) & 0xff);
    CHECK_EQ(chip.cr[0x4c], ((kind->vram - 1024) / 1024) >> 8);
    CHECK_EQ(chip.cr[0x45] & 1, 0); /* loaded hidden */
    CHECK_EQ(chip.cr[0x55] & 0x10, 0x10); /* X11 cursor mode from S3VModeInit */
    chip.fg_writes = chip.bg_writes = 0;
    CHECK_EQ(s3v_port_cursor_colors(port, 0x000000, 0xffffff), 0);
    if (kind->gx2 || kind->mx) { /* 24-bit colour stack */
        CHECK_EQ(chip.cursor_fg[0], 0xff); CHECK_EQ(chip.cursor_fg[1], 0xff); CHECK_EQ(chip.cursor_fg[2], 0xff);
        CHECK_EQ(chip.cursor_bg[0], 0); CHECK_EQ(chip.fg_writes, 3); CHECK_EQ(chip.bg_writes, 3);
    } else { /* RGB565, written twice for double-clocked pixels */
        CHECK_EQ(chip.cursor_fg[0], 0xff); CHECK_EQ(chip.cursor_fg[1], 0xff); CHECK_EQ(chip.cursor_fg[2], 0xff); CHECK_EQ(chip.cursor_fg[3], 0xff);
        CHECK_EQ(chip.fg_writes, 4); CHECK_EQ(chip.bg_writes, 4);
    }
    CHECK_EQ(s3v_port_cursor_colors(port, 0x102030, 0x80c0e0), 0);
    if (!(kind->gx2 || kind->mx)) { CHECK_EQ(chip.cursor_fg[0] | chip.cursor_fg[1] << 8, 0x861c); CHECK_EQ(chip.cursor_bg[0] | chip.cursor_bg[1] << 8, 0x1106); }
    CHECK_EQ(s3v_port_cursor_move(port, 300, 200), 0);
    CHECK_EQ(chip.cr[0x46] << 8 | chip.cr[0x47], 300); CHECK_EQ(chip.cr[0x48] << 8 | chip.cr[0x49], 200);
    CHECK_EQ(chip.cr[0x4e], 0); CHECK_EQ(chip.cr[0x4f], 0);
    CHECK_EQ(s3v_port_cursor_move(port, -5, -9), 0); /* partly off the top-left edge */
    CHECK_EQ(chip.cr[0x46] << 8 | chip.cr[0x47], 0); CHECK_EQ(chip.cr[0x48] << 8 | chip.cr[0x49], 0);
    CHECK_EQ(chip.cr[0x4e], 4); CHECK_EQ(chip.cr[0x4f], 8);
    CHECK_EQ(s3v_port_cursor_show(port, true), 0);
    CHECK_EQ(chip.cr[0x45] & 1, 1);
    CHECK_EQ(s3v_port_cursor_image(port, source, mask), 0); /* reload keeps it shown */
    CHECK_EQ(chip.cr[0x45] & 1, 1);
    /* A mode switch and a VT switch hide it first (xf86Cursor wrappers). */
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){640, 480, 60}), 0);
    CHECK_EQ(chip.cr[0x45] & 1, 0);
    CHECK_EQ(s3v_port_cursor_show(port, true), 0);
    CHECK_EQ(s3v_port_leave(port), 0);
    CHECK_EQ(chip.cr[0x45] & 1, 0);
    CHECK_EQ(s3v_port_cursor_show(port, true), -22); /* away */
    finish();
    /* Option "SWCursor": no cursor record, CR55 X11 mode not requested. */
    static const struct xddx_option sw[] = {{"SWCursor", "on"}};
    start(sw, 1);
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    struct s3v_info info;
    s3v_port_info(port, &info);
    CHECK(!info.hw_cursor);
    CHECK_EQ(s3v_port_cursor_show(port, true), -95);
    CHECK_EQ(s3v_port_cursor_image(port, source, mask), -95);
    finish();
}

static void test_dpms_palette_options(void)
{
    scenario = "dpms";
    start(NULL, 0);
    const struct xddx_layout l8 = {8, 8, 640};
    CHECK_EQ(s3v_port_enter(port, &l8, &(struct xddx_mode){640, 480, 60}), 0);
    uint8_t keep = chip.sr[0x0d] & 0x03;
    static const uint8_t sync[] = {0x00, 0x10, 0x40, 0x50}; /* on, standby, suspend, off */
    for (int mode = 3; mode >= 0; mode--) {
        CHECK_EQ(s3v_port_dpms(port, mode), 0);
        CHECK_EQ(chip.sr[0x0d], keep | sync[mode]);
    }
    CHECK_EQ(s3v_port_dpms(port, 4), -22);
    CHECK_EQ(s3v_port_blank(port, true), 0);
    CHECK_EQ(chip.sr[1] & 0x20, 0x20);
    CHECK_EQ(s3v_port_blank(port, false), 0);
    CHECK_EQ(chip.sr[1] & 0x20, 0);
    /* Palette: 8-bit guns reduced to the 6-bit DAC the driver declared. */
    uint8_t rgb[768];
    for (unsigned i = 0; i < 768; i++) rgb[i] = (uint8_t)(i * 7 + 3);
    CHECK_EQ(s3v_port_palette(port, 0, 256, rgb), 0);
    bool same = true;
    for (unsigned i = 0; i < 768; i++) if (chip.dac[i] != rgb[i] >> 2) same = false;
    CHECK(same);
    CHECK_EQ(s3v_port_palette(port, 10, 2, (const uint8_t[6]){0xff, 0x80, 0x00, 0x04, 0x08, 0xfc}), 0);
    CHECK_EQ(chip.dac[30], 0x3f); CHECK_EQ(chip.dac[31], 0x20); CHECK_EQ(chip.dac[32], 0); CHECK_EQ(chip.dac[35], 0x3f);
    CHECK_EQ(chip.dac[27], rgb[27] >> 2); CHECK_EQ(chip.dac[36], rgb[36] >> 2);
    CHECK_EQ(s3v_port_palette(port, 255, 2, rgb), -22);
    /* The client palette survives a mode switch (CMAP_RELOAD_ON_MODE_SWITCH)
     * and a VT switch. */
    memset(chip.dac, 0x15, sizeof(chip.dac));
    CHECK_EQ(s3v_port_leave(port), 0);
    CHECK_EQ(s3v_port_enter(port, &l8, &(struct xddx_mode){640, 480, 60}), 0);
    CHECK_EQ(chip.dac[30], 0x3f); CHECK_EQ(chip.dac[0], rgb[0] >> 2);
    finish();

    scenario = "options";
    /* NoAccel: no acceleration record; the mode is unchanged. */
    static const struct xddx_option noaccel[] = {{"NoAccel", "true"}};
    start(noaccel, 1);
    const struct xddx_layout l = {16, 16, 800};
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    struct s3v_info info;
    s3v_port_info(port, &info);
    CHECK(!info.accel);
    CHECK_EQ(s3v_port_fill(port, 0, 0, 4, 4, 0), -95);
    check_mode(&l, &modelines[3]);
    finish();
    /* set_mclk (kHz): the MCLK PLL is programmed (SR10/SR11) instead of kept. */
    static const struct xddx_option mclk[] = {{"set_mclk", "60000"}};
    start(mclk, 1);
    uint8_t sr10 = chip.sr[0x10], sr11 = chip.sr[0x11];
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    {
        unsigned m = chip.sr[0x11] & 0x7f, n1 = chip.sr[0x10] & 0x1f, n2 = (chip.sr[0x10] >> 5) & 3;
        unsigned khz = (unsigned)(14318180ull * (m + 2) / ((n1 + 2) * (1u << n2)) / 1000);
        CHECK(khz > 59400 && khz < 60600);
        CHECK(chip.sr[0x10] != sr10 || chip.sr[0x11] != sr11);
    }
    CHECK_EQ(s3v_port_leave(port), 0);
    CHECK_EQ(chip.sr[0x10], sr10); CHECK_EQ(chip.sr[0x11], sr11);
    finish();
    /* Without the option the firmware's MCLK is never written. */
    start(NULL, 0);
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    CHECK_EQ(chip.sr[0x10], sr10); CHECK_EQ(chip.sr[0x11], sr11);
    for (unsigned i = 0; i < chip.events; i++) {
        const struct chip_event *e = &chip.trace[i];
        /* The driver never writes the S3 lock registers CR38/CR39. */
        if (e->kind == T_MMIO_W && e->reg == 0x83d4 && e->width == 8) CHECK(e->value != 0x38 && e->value != 0x39);
    }
    finish();
}

/* ---- time bounds and fault latching ---- */
static void test_faults(void)
{
    scenario = "no retrace";
    /* A CRTC that never reports vertical retrace: upstream spins a million
     * reads per wait and continues; the port's wait budget ends each wait and
     * the mode set completes in bounded time, without a fault. */
    start(NULL, 0);
    chip.no_retrace = true;
    const struct xddx_layout l = {16, 16, 800};
    uint64_t began = chip.now_us;
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    struct s3v_info info;
    s3v_port_info(port, &info);
    CHECK(info.retrace_timeouts > 0);
    CHECK_EQ(info.engine_timeouts, 0);
    CHECK(chip.now_us - began < 2000000);
    CHECK(chip.st01_reads < 2000000);
    check_mode(&l, &modelines[3]);
    finish();

    scenario = "engine hang";
    start(NULL, 0);
    struct snapshot firmware;
    snap(&firmware);
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    chip.hang_engine = true;
    began = chip.now_us;
    unsigned commands = chip.commands;
    unsigned data = chip.data_dwords;
    CHECK_EQ(s3v_port_fill(port, 0, 0, 16, 16, 0x1234), -110);
    CHECK_EQ(chip.data_dwords, data); /* setup timeout never submits orphan host data */
    CHECK(chip.now_us - began < 3000000); /* bounded: upstream alone would spin forever */
    CHECK(s3v_port_fault(port) != NULL && !strcmp(s3v_port_fault(port), "engine_timeout"));
    s3v_port_info(port, &info);
    CHECK(info.engine_timeouts > 0);
    /* Latched: later drawing is refused before any submission. */
    commands = chip.commands;
    CHECK_EQ(s3v_port_fill(port, 0, 0, 16, 16, 0x1234), -110);
    CHECK_EQ(s3v_port_copy(port, 0, 0, 20, 20, 4, 4), -110);
    CHECK_EQ(s3v_port_sync(port), -110);
    CHECK_EQ(chip.commands, commands);
    /* The cursor is not an engine writer and keeps working. */
    CHECK_EQ(s3v_port_cursor_show(port, false), 0);
    /* Leaving still restores the firmware mode: upstream's own S3VGEReset
     * runs inside S3VWriteMode, each of its waits bounded. */
    began = chip.now_us;
    int e = s3v_port_leave(port);
    CHECK(e == 0 || e == -110);
    CHECK(chip.now_us - began < 30000000);
    chip.hang_engine = false;
    check_restored(&firmware, false);
    finish();

    scenario = "service failures";
    /* The VGA window cannot be mapped: ScreenInit fails and nothing stays mapped. */
    start(NULL, 0);
    chip.refuse_vga_map = true;
    CHECK(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}) != 0);
    s3v_port_info(port, &info);
    CHECK_EQ(info.state, XDDX_CLOSED);
    CHECK_EQ(chip.maps[XDDX_MAP_REGISTERS], chip.unmaps[XDDX_MAP_REGISTERS]);
    finish();
    /* No BIOS image: the BIOS-string heuristics are skipped, the mode still sets. */
    start(NULL, 0);
    chip.rom_missing = true;
    CHECK_EQ(s3v_port_enter(port, &l, &(struct xddx_mode){800, 600, 60}), 0);
    check_mode(&l, &modelines[3]);
    finish();
}

static void test_identity(void)
{
    scenario = "identity";
    chip_init(&chip, 0x8811, 2u << 20, 0);
    services = chip_services_template;
    services.ctx = &chip;
    struct xddx *p = NULL;
    /* Trio64 and a foreign vendor are not in S3VPciChipsets. */
    CHECK_EQ(s3v_port_open(&(struct xddx_pci){.vendor=0x5333, .device=0x8811, .revision=0, .bar0=CHIP_BAR0, .primary=true}, &services, NULL, 0, &p), -19);
    CHECK_EQ(s3v_port_open(&(struct xddx_pci){.vendor=0x1002, .device=kind->device, .revision=0, .bar0=CHIP_BAR0, .primary=true}, &services, NULL, 0, &p), -19);
    CHECK_EQ(s3v_port_open(NULL, &services, NULL, 0, &p), -22);
    CHECK(!p);
    CHECK_EQ(chip.live_allocs, 0);
    CHECK_EQ(chip.events, 0);
    /* One adapter at a time. */
    struct xddx *q = NULL;
    CHECK_EQ(s3v_port_open(&(struct xddx_pci){.vendor=0x5333, .device=kind->device, .revision=0, .bar0=CHIP_BAR0, .primary=true}, &services, NULL, 0, &p), 0);
    CHECK_EQ(s3v_port_open(&(struct xddx_pci){.vendor=0x5333, .device=kind->device, .revision=0, .bar0=CHIP_BAR0, .primary=true}, &services, NULL, 0, &q), -16);
    s3v_port_destroy(p);
    CHECK_EQ(chip.live_allocs, 0);
    chip_free_all(&chip);
    /* Read-only catalogue checks. */
    CHECK_EQ(s3v_port_mode_valid(kind->device, &(struct xddx_layout){16, 16, 800}, &(struct xddx_mode){800, 600, 60}, 4096), 0);
    CHECK_EQ(s3v_port_mode_valid(kind->device, &(struct xddx_layout){16, 16, 800}, &(struct xddx_mode){800, 600, 61}, 4096), -22);
    CHECK_EQ(s3v_port_mode_valid(kind->device, &(struct xddx_layout){32, 24, 1024}, &(struct xddx_mode){1024, 768, 60}, 4096), -22); /* 4096 > 4095 bytes */
    /* Upstream's clamped 1023-pixel virtual width at 32 bpp is not a whole
     * number of the CRTC's 8-byte offset units: the port refuses it. */
    CHECK_EQ(s3v_port_mode_valid(kind->device, &(struct xddx_layout){32, 24, 1023}, &(struct xddx_mode){800, 600, 60}, 4096), -22);
    CHECK_EQ(s3v_port_mode_valid(kind->device, &(struct xddx_layout){16, 16, 1280}, &(struct xddx_mode){1280, 1024, 60}, 2048), -22); /* memory */
    CHECK_EQ(s3v_port_mode_valid(kind->device, &(struct xddx_layout){16, 16, 1280}, &(struct xddx_mode){1280, 1024, 60}, 4096), 0);
}

static void test_resident_frames(void)
{
    scenario="resident frames";
    start(NULL,0);struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,60};
    CHECK_EQ(s3v_port_enter(port,&l,&m),0);
    CHECK_EQ(s3v_port_resident_rows(port,1536),0);
    struct s3v_info info;s3v_port_info(port,&info);
    unsigned before=chip.commands,data_before=chip.data_dwords;
    CHECK_EQ(s3v_port_fill(port,0,512,8,4,0x55aa),0);
    if(!info.solid_fill) {
        CHECK(kind->trio3d && info.image_write);
        CHECK_EQ(chip.commands-before,7);CHECK_EQ(chip.data_dwords-data_before,2);
        CHECK_EQ((chip.mmio[0xa500/4]>>17)&255,0xcc); /* engine GXcopy */
        CHECK_EQ(chip.mmio[0xa500/4]&0x80,0); /* final growth has no CPU payload */
        CHECK_EQ(chip.mmio[0xa504/4],(7u<<16)|2u);
    }
    for(unsigned y=512;y<516;y++)for(unsigned x=0;x<8;x++)
        CHECK_EQ(chip_pixel_read(&chip,y*1280+x*2,2),0x55aa);
    if(kind->trio3d) {
        /* CREATE-equivalent clear of the whole admitted offscreen band.
         * CPU input remains two native pixels, not one row or frame. */
        memset(chip.vram+512*1280,0xa5,1024*1280);
        before=chip.commands;data_before=chip.data_dwords;
        CHECK_EQ(s3v_port_fill(port,0,512,640,1024,0),0);
        CHECK_EQ(chip.commands-before,22);CHECK_EQ(chip.data_dwords-data_before,2);
        for(unsigned y=512;y<1536;y++)for(unsigned x=0;x<640;x++)
            CHECK_EQ(chip_pixel_read(&chip,y*1280+x*2,2),0);
        CHECK_EQ(s3v_port_fill(port,0,512,8,4,0x55aa),0);
    }
    CHECK_EQ(chip_pixel_read(&chip,514*1280+6,2),0x55aa);
    CHECK_EQ(s3v_port_copy(port,0,512,0,0,8,4),0);
    CHECK_EQ(chip_pixel_read(&chip,2*1280+6,2),0x55aa);
    unsigned commands=chip.commands;data_before=chip.data_dwords;
    CHECK_EQ(s3v_port_fill(port,0,1535,8,2,0),-22);
    CHECK_EQ(chip.commands,commands);CHECK_EQ(chip.data_dwords,data_before);
    CHECK_EQ(s3v_port_adjust_frame(port,512),0);
    unsigned base=512u*1280u/4u;
    /* S3VAdjustFrame uses primary STREAMS FBADDR on the older chips when
     * that mode enables it; GX2/MX still use the VGA dword origin. */
    if(info.streams && !kind->gx2 && !kind->mx)CHECK_EQ(chip.mmio[0x81c0/4],512u*1280u);
    else {CHECK_EQ(chip.cr[0x0c],(base>>8)&255);CHECK_EQ(chip.cr[0x0d],base&255);CHECK_EQ(chip.cr[0x69],base>>16);}
    s3v_port_home(port);CHECK_EQ(chip.cr[0x0c],0);CHECK_EQ(chip.cr[0x0d],0);CHECK_EQ(chip.cr[0x69],0);
    if(info.streams && !kind->gx2 && !kind->mx)CHECK_EQ(chip.mmio[0x81c0/4],0);
    CHECK_EQ(s3v_port_wait_vblank(port),0);chip.no_retrace=true;
    CHECK_EQ(s3v_port_wait_vblank(port),-110);chip.no_retrace=false;
    CHECK_EQ(s3v_port_resident_rows(port,0),0);CHECK_EQ(s3v_port_adjust_frame(port,512),-22);
    finish();
}
static void test_seeded_fill_fault(void)
{
    if(!kind->trio3d)return;
    scenario="Trio3D seeded fill fault";
    start(NULL,0);struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,60};
    CHECK_EQ(s3v_port_enter(port,&l,&m),0);
    memset(chip.vram,0xa5,480*1280);
    unsigned commands=chip.commands,data=chip.data_dwords;
    chip.hang_after_data_dwords=data+2; /* seed changed; its completion proof fails */
    CHECK_EQ(s3v_port_fill(port,3,7,65,17,0x1234),-110);
    CHECK_EQ(chip.commands-commands,2);CHECK_EQ(chip.data_dwords-data,2);
    CHECK_EQ(chip_pixel_read(&chip,7*1280+3*2,2),0x1234);
    CHECK_EQ(chip_pixel_read(&chip,7*1280+4*2,2),0xa5a5);
    CHECK(s3v_port_fault(port)!=NULL);
    CHECK_EQ(s3v_port_fill(port,3,7,65,17,0x1234),-110);
    CHECK_EQ(chip.commands-commands,2);CHECK_EQ(chip.data_dwords-data,2);
    chip.hang_engine=false;chip.hang_after_data_dwords=0;
    finish();
}
static int run_kind(void)
{
    test_identity();
    test_modes();
    test_switch();
    test_2d(8); test_2d(16); test_2d(24); test_2d(32);
    test_cursor();
    test_dpms_palette_options();
    test_faults();
    test_resident_frames();
    test_seeded_fill_fault();
    if (!print_digests) fprintf(stderr, "%-12s %04x: %u checks, %u failures\n", kind->name, kind->device, checks, failures);
    fflush(stdout);
    return failures ? 1 : 0;
}

static void crashed(int number)
{
    void *frames[32];
    fprintf(stderr, "CRASH signal %d in [%s]\n", number, scenario);
    backtrace_symbols_fd(frames, backtrace(frames, 32), 2);
    _exit(3);
}
int main(int argc, char **argv)
{
    signal(SIGSEGV, crashed);
    signal(SIGBUS, crashed);
    signal(SIGFPE, crashed);
    print_digests = argc > 1 && !strcmp(argv[1], "--digests");
    int bad = 0;
    if (argc > 2 && !strcmp(argv[1], "--kind")) { /* one adapter, in this process (debugging) */
        unsigned i = (unsigned)atoi(argv[2]);
        if (i >= NKINDS) return 2;
        kind = &kinds[i];
        return run_kind();
    }
    /* The driver keeps the BIOS prefix and its depth-24 choice in function
     * statics, as one X server process does: one process per adapter. */
    for (unsigned i = 0; i < NKINDS; i++) {
        fflush(stdout);
        pid_t child = fork();
        if (child < 0) return 2;
        if (!child) { kind = &kinds[i]; _exit(run_kind()); }
        int status = 0;
        if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status)) bad = 1;
    }
    if (!print_digests) fprintf(stderr, bad ? "S3 ViRGE DDX port: FAIL\n" : "S3 ViRGE DDX port: PASS\n");
    return bad;
}
