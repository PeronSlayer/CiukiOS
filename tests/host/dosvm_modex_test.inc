/* fx-modex: Jazz Jackrabbit's Mode X smooth scrolling (calibration 5626a244,
 * Beta image 847d5a3b). No title code or asset is used: the register writes
 * below are the ones a static reading of the shareware JAZZ.EXE showed
 * (docs/validation/fx-modex.md), the pictures are independent arithmetic.
 *
 * - window: mode 13h through the BIOS, the title's 60 Hz unchained raster
 *   (SR04 06h, CR06/07/09/10-12/14-17), CR13 2Ah (a 336-pixel virtual
 *   width), the status panel as a line-compare split (CR18 4Dh, CR07 bit 4,
 *   CR09 bit 6 clear, AR10 61h: pan reset), planar stores, write-mode-1
 *   latch copies with GR05 59h, then start address and AR13 per frame. The
 *   production window presenter and the retained presenter must show the
 *   oracle's frame.
 * - qemu: the same in full screen on a model of QEMU's std VGA memory and
 *   scanout (hw/display/vga.c v11.1.2): QEMU keeps the planes compacted by
 *   display address and shifts CPU plane offsets with CRTC 14h bit 6. The
 *   full-screen transfers must leave the adapter showing what the guest drew:
 *   a mode 13h picture loaded at entry, a BIOS pixel, the guest's Mode X
 *   frames around palette services, and the return to the window.
 * - dpmi: a protected-mode INT 10h with a pointer (AX=1002h/1009h/1012h/1017h,
 *   AH=13h), as Jazz loads its palettes, reaches the BIOS translated
 *   (Microsoft, MS-DOS API Extensions for DPMI Hosts 0.04, section 9.1).
 * SPDX-License-Identifier: GPL-2.0-only */
/* Built against the pre-fx-modex transfer with -DFX_MODEX_BASELINE, the
 * mode 13h checks only report, so the run continues to the Mode X part. */
#ifdef FX_MODEX_BASELINE
#define MX_DW_CHECK(c) ((void)(c))
#else
#define MX_DW_CHECK(c) CHECK(c)
#endif
#define MX_PANEL_ROWS 33u               /* the status panel: plane offsets 0..AD3h */
#define MX_PITCH 84u                    /* CR13 2Ah: 336 pixels, 84 plane bytes per row */
#define MX_PLAY 0x0AD4u                 /* first playfield byte, as the title's start address */
#define MX_WORLD_ROWS 240u              /* rows 200..239 are latch copies of rows 0..39 */
#define MX_SPLIT_ROW 167u               /* line compare 14Dh: rows 0..166 above the split */
#define MX_ROWS 199u                    /* vertical display end 18Dh, two lines per row */
static unsigned mx_panel(unsigned x, unsigned r) { return 1 + (x * 3 + r * 5) % 61; }
static unsigned mx_world(unsigned x, unsigned wy)
{
    if (wy >= 200) wy -= 200;
    return 64 + (x * 7 + wy * 13 + (x >> 3) * 11) % 191;
}
static unsigned mx_title(unsigned n) { return (n * 5 + (n / 320) * 3) & 255; }
/* The frame the title shows for scroll (sx, sy): playfield above the split,
 * the panel from address 0 without pan below it. */
static unsigned mx_expected(unsigned sx, unsigned sy, unsigned x, unsigned y)
{ return y < MX_SPLIT_ROW ? mx_world(sx + x, sy + y) : mx_panel(x, y - MX_SPLIT_ROW); }
/* Injective six-bit DAC, as XRGB8888 after the presenter's expansion. */
static void mx_dac(unsigned i, uint8_t rgb[3])
{ rgb[0] = (uint8_t)(i & 63); rgb[1] = (uint8_t)((i >> 6) * 21); rgb[2] = (uint8_t)(63 - (i & 63)); }
static uint32_t mx_rgb(unsigned i)
{
    uint8_t c[3]; mx_dac(i, c);
    uint32_t out = 0;
    for (unsigned k = 0; k < 3; k++) out = out << 8 | (uint32_t)((c[k] << 2) | (c[k] >> 4));
    return out;
}
static const struct { uint8_t sx, sy; } mx_frames[] = {
    {0, 0}, {1, 0}, {2, 3}, {3, 7}, {5, 10}, {6, 61}, {15, 60}, {9, 73},
};

/* ---- guest cycles (the title's own OUT and MOV sequences) ---- */
typedef void (*mx_out_fn)(struct dosvm *, uint16_t, unsigned, uint32_t);
typedef uint32_t (*mx_in_fn)(struct dosvm *, uint16_t, unsigned);
typedef void (*mx_store_fn)(struct dosvm *, unsigned, uint8_t);
typedef uint8_t (*mx_load_fn)(struct dosvm *, unsigned);
struct mx_guest { mx_out_fn out; mx_in_fn in; mx_store_fn store; mx_load_fn load; };
static void mx_modify(struct dosvm *v, const struct mx_guest *g, uint16_t port, unsigned index, unsigned clear, unsigned set)
{
    g->out(v, port, 1, index);
    unsigned byte = g->in(v, (uint16_t)(port + 1), 1);
    g->out(v, (uint16_t)(port + 1), 1, (byte & ~clear) | set);
}
static void mx_black(struct dosvm *v, const struct mx_guest *g)
{
    g->out(v, 0x3C8, 1, 0);
    for (unsigned i = 0; i < 768; i++) g->out(v, 0x3C9, 1, 0);
}
/* After the BIOS mode set: black DAC, CR09=41h, then the title's 60 Hz
 * unchained raster (VT 20Dh, VDE 18Dh: 398 lines, 199 rows), SR02=0Fh and a
 * cleared 64 KiB in every plane. */
static void mx_unchain(struct dosvm *v, const struct mx_guest *g)
{
    static const uint16_t crtc[] = {0x0D06, 0x3E07, 0x4109, 0xCA10, 0xAC11, 0x8D12, 0x0014, 0xC715, 0x0616, 0xE317};
    mx_black(v, g);
    g->out(v, 0x3D4, 2, 0x4109);
    g->out(v, 0x3C4, 2, 0x0604);
    g->out(v, 0x3C4, 2, 0x0100);
    g->out(v, 0x3C4, 2, 0x0300);
    mx_modify(v, g, 0x3D4, 0x11, 0x80, 0);
    for (unsigned i = 0; i < ARRAY_SIZE(crtc); i++) g->out(v, 0x3D4, 2, crtc[i]);
    g->out(v, 0x3C4, 2, 0x0F02);
    for (unsigned a = 0; a < CVGA_PLANE_SIZE; a++) g->store(v, a, 0);
}
static void mx_attr(struct dosvm *v, const struct mx_guest *g, unsigned index, unsigned byte)
{
    (void)g->in(v, 0x3DA, 1);
    g->out(v, 0x3C0, 1, index | 0x20);
    g->out(v, 0x3C0, 1, byte);
}
static void mx_palette(struct dosvm *v, const struct mx_guest *g)
{
    g->out(v, 0x3C8, 1, 0);
    for (unsigned i = 0; i < 256; i++) {
        uint8_t c[3]; mx_dac(i, c);
        for (unsigned k = 0; k < 3; k++) g->out(v, 0x3C9, 1, c[k]);
    }
}
/* The level: start AD4h, AR13 0, CR13 2Ah, split at line 14Dh with AR10
 * 61h; panel and playfield by map mask, rows 200..239 by latch copy. */
static void mx_level(struct dosvm *v, const struct mx_guest *g)
{
    g->out(v, 0x3D4, 2, 0x0A0C);
    g->out(v, 0x3D4, 2, 0xD40D);
    mx_attr(v, g, 0x13, 0);
    g->out(v, 0x3D4, 2, 0x2A13);
    mx_modify(v, g, 0x3D4, 0x07, 0, 0x10);
    mx_modify(v, g, 0x3D4, 0x09, 0xC0, 0);
    g->out(v, 0x3D4, 2, 0x4D18);
    mx_attr(v, g, 0x10, 0x61);
    mx_palette(v, g);
    for (unsigned p = 0; p < 4; p++) {
        g->out(v, 0x3C4, 2, (1u << (p + 8)) | 2);
        for (unsigned r = 0; r < MX_PANEL_ROWS; r++)
            for (unsigned c = 0; c < MX_PITCH; c++) g->store(v, r * MX_PITCH + c, (uint8_t)mx_panel(c * 4 + p, r));
        for (unsigned wy = 0; wy < 200; wy++)
            for (unsigned c = 0; c < MX_PITCH; c++) g->store(v, MX_PLAY + wy * MX_PITCH + c, (uint8_t)mx_world(c * 4 + p, wy));
    }
    /* Jazz's latch copy (seg 6, 25C7h/25CFh): GR05 59h, all planes. */
    g->out(v, 0x3C4, 2, 0x0F02);
    g->out(v, 0x3CE, 2, 0x5905);
    for (unsigned a = 0; a < 40 * MX_PITCH; a++) {
        (void)g->load(v, MX_PLAY + a);
        g->store(v, MX_PLAY + 200 * MX_PITCH + a, 0);
    }
    g->out(v, 0x3CE, 2, 0x4005);
}
/* One frame: start address outside the retrace, AR13 inside it. */
static void mx_scroll(struct dosvm *v, const struct mx_guest *g, unsigned sx, unsigned sy)
{
    unsigned start = MX_PLAY + sy * MX_PITCH + sx / 4;
    g->out(v, 0x3D4, 2, (start & 0xFF00) | 0x0C);
    g->out(v, 0x3D4, 2, (start & 0xFF) << 8 | 0x0D);
    mx_attr(v, g, 0x13, (sx & 3) * 2);
}

/* The window: ports trap to the model, stores use the production window. */
static uint32_t mx_port_in(struct dosvm *v, uint16_t p, unsigned w) { return port_in(v, p, w); }
static const struct mx_guest mx_window_guest = {port_out, mx_port_in, hvg_store, hvg_load};

/* The production window presenter (and the retained one) against the oracle. */
static unsigned mx_window_check(struct dosvm *v, unsigned sx, unsigned sy, uint64_t tick)
{
    compare_with_reference(v, tick);
    cvga_geometry g;
    CHECK(cvga_get_geometry(&v->vga, &g) && g.width == 320 && g.height == MX_ROWS);
    unsigned top = (DOSVM_VIDEO_HEIGHT - 2 * MX_ROWS) / 2, bad = 0;
    for (unsigned y = 0; y < MX_ROWS; y++) for (unsigned x = 0; x < 320; x++) {
        uint32_t want = mx_rgb(mx_expected(sx, sy, x, y)), got;
        for (unsigned d = 0; d < 4; d++) {
            memcpy(&got, frame_buffer + ((top + y * 2 + d / 2) * DOSVM_VIDEO_WIDTH + x * 2 + d % 2) * 4, 4);
            bad += (got & 0xFFFFFF) != want;
        }
    }
    return bad;
}
static void test_modex_window(void)
{
    struct dosvm *v = create();
    int10(v, 0x13, 0, 0, 0);
    mx_unchain(v, &mx_window_guest);
    mx_level(v, &mx_window_guest);
    dosvm_vga_sync(v, false);
    for (unsigned f = 0; f < ARRAY_SIZE(mx_frames); f++) {
        mx_scroll(v, &mx_window_guest, mx_frames[f].sx, mx_frames[f].sy);
        unsigned bad = mx_window_check(v, mx_frames[f].sx, mx_frames[f].sy, 1000 + f * 40);
        printf("fx-modex window frame sx=%u sy=%u start=%04x pan=%u wrong=%u\n", mx_frames[f].sx, mx_frames[f].sy,
               (unsigned)v->vga.crtc[12] << 8 | v->vga.crtc[13], v->vga.attr[19], bad);
        CHECK(!bad);
    }
    destroy(v, true); empty();
    puts("PASS fx-modex window: 60 Hz unchained raster, CR13 virtual width, start/AR13 per frame, split with pan reset, GR05 59h latch copies, both presenters");
}

/* ---- QEMU std VGA (hw/display/vga.c, v11.1.2) ----
 * Ports: the cvga register file, with QEMU's 00h for 3C3h and for 3C0h in
 * the data state (egablank). Memory: QEMU's vga_mem_readb/vga_mem_writeb
 * over its compacted VRAM (cell n = bytes 4n..4n+3, one per plane), whose
 * CPU offsets move with CR14 bit 6 (>>2) and odd/even word mode (>>1).
 * Scanout: vga_draw_graphic for the 256-colour shift mode (8D2), with
 * horizontal pel panning at its panning-buffer value (one pixel per two
 * AR13 steps, IBM VGA); the fast path's 4x step is recorded in the
 * validation document and is not modelled. */
static uint8_t qv_vram[4 * CVGA_PLANE_SIZE];
static uint32_t qv_latch;
static uint32_t qv_mask16(unsigned m)
{ return (m & 1 ? 0xFFu : 0) | (m & 2 ? 0xFF00u : 0) | (m & 4 ? 0xFF0000u : 0) | (m & 8 ? 0xFF000000u : 0); }
static bool qv_window(unsigned *addr)
{
    switch ((fs_card.gc[6] >> 2) & 3) {
    case 0: return *addr < 0x20000;
    case 1: return *addr < 0x10000;
    case 2: *addr -= 0x10000; return *addr < 0x8000;
    default: *addr -= 0x18000; return *addr < 0x8000;
    }
}
static uint8_t qv_mem_read(unsigned addr)
{
    const cvga_state *c = &fs_card;
    unsigned plane;
    if (!qv_window(&addr)) return 0xFF;
    if (c->seq[4] & 8) { plane = addr & 3; addr &= ~3u; }
    else if (c->gc[5] & 0x10) plane = (c->gc[4] & 2) | (addr & 1);
    else plane = c->gc[4] & 3;
    if (c->gc[6] & 2) addr &= ~1u;
    if (c->crtc[0x14] & 0x40) addr >>= 2;
    else if ((c->gc[5] & 0x10) && !(c->crtc[0x17] & 0x40)) addr >>= 1;
    if (addr * 4 >= sizeof(qv_vram)) return 0xFF;
    if (c->seq[4] & 8) return qv_vram[addr << 2 | plane];
    memcpy(&qv_latch, qv_vram + addr * 4, 4);
    if (!(c->gc[5] & 8)) return (uint8_t)(qv_latch >> (plane * 8));
    uint32_t r = (qv_latch ^ qv_mask16(c->gc[2] & 15)) & qv_mask16(c->gc[7] & 15);
    r |= r >> 16; r |= r >> 8;
    return (uint8_t)~r;
}
static void qv_mem_write(unsigned addr, uint8_t byte)
{
    const cvga_state *c = &fs_card;
    unsigned mask = c->seq[2] & 15, plane = 0, b;
    if (!qv_window(&addr)) return;
    if (c->seq[4] & 8) { plane = addr & 3; mask &= 1u << plane; addr &= ~3u; }
    else {
        if (!(c->seq[4] & 4)) mask &= addr & 1 ? 0x0A : 0x05;
        if (c->gc[6] & 2) addr &= ~1u;
    }
    if (c->crtc[0x14] & 0x40) addr >>= 2;
    else if (!(c->seq[4] & 4) && !(c->crtc[0x17] & 0x40)) addr >>= 1;
    if (addr * 4 >= sizeof(qv_vram)) return;
    if (c->seq[4] & 8) { if (mask) qv_vram[addr << 2 | plane] = byte; return; }
    uint32_t val = byte, bit_mask = 0, cell;
    switch (c->gc[5] & 3) {
    default:
        b = c->gc[3] & 7;
        val = ((val >> b) | (val << (8 - b))) & 0xFF; val |= val << 8; val |= val << 16;
        val = (val & ~qv_mask16(c->gc[1] & 15)) | (qv_mask16(c->gc[0] & 15) & qv_mask16(c->gc[1] & 15));
        bit_mask = c->gc[8];
        break;
    case 1: val = qv_latch; goto write;
    case 2: val = qv_mask16(val & 15); bit_mask = c->gc[8]; break;
    case 3:
        b = c->gc[3] & 7;
        val = (val >> b) | (val << (8 - b));
        bit_mask = c->gc[8] & val; val = qv_mask16(c->gc[0] & 15);
        break;
    }
    switch ((c->gc[3] >> 3) & 3) {
    case 1: val &= qv_latch; break;
    case 2: val |= qv_latch; break;
    case 3: val ^= qv_latch; break;
    default: break;
    }
    bit_mask |= bit_mask << 8; bit_mask |= bit_mask << 16;
    val = (val & bit_mask) | (qv_latch & ~bit_mask);
write:
    memcpy(&cell, qv_vram + addr * 4, 4);
    cell = (cell & ~qv_mask16(mask)) | (val & qv_mask16(mask));
    memcpy(qv_vram + addr * 4, &cell, 4);
}
static uint8_t qv_in(void *a, uint16_t p)
{
    if (!fs_access()) return 0xFF;
    cvga_state *c = a;
    return p == 0x3C3 || (p == 0x3C0 && c->attr_data_phase) ? 0 : cvga_read_port(c, p, 0);
}
static void qv_out(void *a, uint16_t p, uint8_t b) { if (fs_access() && p != 0x3C3) cvga_write_port(a, p, b); }
static uint8_t qv_read(void *a, unsigned o) { (void)a; return fs_access() ? qv_mem_read(o) : 0xFF; }
static void qv_write(void *a, unsigned o, uint8_t b) { (void)a; if (fs_access()) qv_mem_write(o, b); }
static struct vga_hardware_bus qv_bus = {&fs_card, qv_in, qv_out, qv_read, qv_write, false};
/* QEMU's raster (scanlines x VGA pixels) of the 256-colour shift mode. */
static unsigned qv_scan(uint8_t out[400][320])
{
    const cvga_state *c = &fs_card;
    CHECK(((c->gc[5] >> 5) & 3) == 2 && (c->crtc[0x17] & 3) == 3 && c->crtc[1] == 0x4F);
    unsigned height = (c->crtc[0x12] | ((c->crtc[7] & 2) << 7) | ((c->crtc[7] & 0x40) << 3)) + 1;
    unsigned multi = (((c->crtc[9] & 0x1F) + 1) << (c->crtc[9] >> 7)) - 1, run = multi;
    unsigned offset = c->crtc[0x13] << 3, line = (unsigned)c->crtc[0x0C] << 8 | c->crtc[0x0D];
    unsigned compare = c->crtc[0x18] | ((c->crtc[7] & 0x10) << 4) | ((c->crtc[9] & 0x40) << 3);
    unsigned pan = ((c->attr[0x13] & 7) >> 1) & 3, addr = line * 4;
    CHECK(height <= 400);
    for (unsigned y = 0; y < height; y++) {
        for (unsigned x = 0; x < 320; x++) out[y][x] = qv_vram[(addr + pan + x) & (sizeof(qv_vram) - 1)];
        if (!run) { addr += offset; run = multi; } else run--;
        if (y == compare) { if (c->attr[0x10] & 0x20) pan = 0; addr = 0; }
    }
    return height;
}
static uint8_t qv_raster[400][320];
/* Rows that differ from the oracle (two scanlines per row). */
static unsigned qv_modex_wrong(unsigned sx, unsigned sy)
{
    CHECK(qv_scan(qv_raster) == 2 * MX_ROWS);
    unsigned bad = 0;
    for (unsigned y = 0; y < 2 * MX_ROWS; y++) for (unsigned x = 0; x < 320; x++)
        bad += qv_raster[y][x] != mx_expected(sx, sy, x, y / 2);
    return bad;
}
/* The guest owns the adapter: ports go through the trapped full-screen
 * path (the same bytes the I/O bitmap passes), stores are native cycles
 * on the aperture and set the PTE D bit as the CPU does. */
static void mx_full_store(struct dosvm *v, unsigned at, uint8_t byte)
{ qv_mem_write(at, byte); *window_pte(v, 0xA0000 + (at & ~0xFFFu)) |= DOSVM_PTE_DIRTY; }
static uint8_t mx_full_load(struct dosvm *v, unsigned at)
{ *window_pte(v, 0xA0000 + (at & ~0xFFFu)) |= 0x20; return qv_mem_read(at); }
static const struct mx_guest mx_full_guest = {port_out, mx_port_in, mx_full_store, mx_full_load};
/* A guest INT 10h while it owns the adapter (dosvm_vga_bios transfers). */
static void mx_full_int10(struct dosvm *v, unsigned ax, unsigned bx, unsigned cx, unsigned dx, unsigned es)
{
    struct task *prior = g_current; g_current = v->task;
    struct v86_frame f = vf(ax, bx, cx, dx); f.es = es;
    CHECK(!dosvm_bios(v, &f, 0x10));
    g_current = prior;
}
static void test_modex_qemu(bool dw_only)
{
    window_fixtures();
    memset(fs_bitmap, 0xFF, sizeof(fs_bitmap));
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0, "Mode X probe", &w));
    struct dosvm_key key = {w.id, w.generation};
    struct dosvm *v = dosvm_lookup(key);
    CHECK(v && dosvm_input_focus(key, true));
    /* A mode 13h picture drawn in the window (Jazz's menus are mode 13h,
     * MENU.000 through seg 2 16A3h), then full screen. */
    int10(v, 0x13, 0, 0, 0);
    mx_palette(v, &mx_window_guest);
    for (unsigned n = 0; n < 64000; n++) CHECK(!video_write(v, 0xA0000 + n, (uint8_t)mx_title(n)));
    dosvm_vga_sync(v, true);
    v->fullscreen_parked = true;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen);
    hardware = qv_bus;
    cvga_init(&fs_card);
    memset(qv_vram, 0x5A, sizeof(qv_vram));     /* what the desktop left */
    vga_hardware_load(&v->vga, &hardware);       /* as the entry's transfer did */
    fullscreen_dirty = 0;
    for (unsigned i = 0xA0; i < 0xC0; i++) *window_pte(v, i << 12) &= ~DOSVM_PTE_DIRTY;
    CHECK(qv_scan(qv_raster) == 400);
    unsigned bad = 0;
    for (unsigned y = 0; y < 400; y++) for (unsigned x = 0; x < 320; x++) bad += qv_raster[y][x] != mx_title(y / 2 * 320 + x);
    printf("fx-modex qemu entry mode 13h: cr14=%02x wrong=%u/128000 first=%02x expected=%02x\n",
           fs_card.crtc[0x14], bad, qv_raster[0][1], mx_title(1));
    MX_DW_CHECK(!bad);
    /* A BIOS pixel (AH=0Ch) in full screen: the transfer stores its granule. */
    mx_full_int10(v, 0x0C07, 0, 101, 50, 0);
    CHECK(qv_scan(qv_raster) == 400);
    printf("fx-modex qemu pixel mode 13h: got=%02x expected=07 neighbour=%02x expected=%02x\n",
           qv_raster[100][101], qv_raster[100][100], mx_title(50 * 320 + 100));
    MX_DW_CHECK(qv_raster[100][101] == 7 && qv_raster[101][101] == 7 && qv_raster[100][100] == mx_title(50 * 320 + 100));
    puts("PASS fx-modex qemu mode 13h: entry load and BIOS pixel transfer keep the picture QEMU scans out (CR14 doubleword)");
    if (dw_only) goto out;
    /* Jazz's level: BIOS mode 13h (a full-screen transfer), the 60 Hz
     * unchained raster, the level, then frames and palette services. */
    mx_full_int10(v, 0x0013, 0, 0, 0, 0);
    mx_unchain(v, &mx_full_guest);
    mx_level(v, &mx_full_guest);
    static const uint8_t frames[][2] = {{0, 0}, {3, 7}, {6, 61}};
    for (unsigned f = 0; f < ARRAY_SIZE(frames); f++) {
        mx_scroll(v, &mx_full_guest, frames[f][0], frames[f][1]);
        bad = qv_modex_wrong(frames[f][0], frames[f][1]);
        printf("fx-modex qemu frame sx=%u sy=%u wrong=%u\n", frames[f][0], frames[f][1], bad);
        CHECK(!bad);
    }
    /* Palette services the title makes between frames (AX=1012h set, AX=1017h
     * read back), from a real-mode buffer here (dpmi covers the PM form). */
    uint8_t dac[768], back[768];
    for (unsigned i = 0; i < 768; i++) { uint8_t c[3]; mx_dac(i / 3, c); dac[i] = c[i % 3]; }
    for (unsigned i = 0; i < 768; i++) back[i] = (uint8_t)(dac[i] ^ 0x15);   /* a fade step */
    CHECK(!dosvm_write(v, 0x20100, back, sizeof(back)) && !dosvm_write(v, 0x20900, dac, sizeof(dac)));
    mx_full_int10(v, 0x1012, 0, 256, 0x0100, 0x2000);
    CHECK(!memcmp(fs_card.dac, back, sizeof(back)) && !memcmp(v->vga.dac, back, sizeof(back)));
    mx_full_int10(v, 0x1017, 0, 256, 0x0400, 0x2000);
    uint8_t read[768];
    CHECK(!dosvm_read(v, 0x20400, read, sizeof(read)) && !memcmp(read, back, sizeof(back)));
    mx_full_int10(v, 0x1012, 0, 256, 0x0900, 0x2000);
    CHECK(!memcmp(fs_card.dac, dac, sizeof(dac)));
    for (unsigned f = 0; f < ARRAY_SIZE(mx_frames); f++) {
        mx_scroll(v, &mx_full_guest, mx_frames[f].sx, mx_frames[f].sy);
        bad = qv_modex_wrong(mx_frames[f].sx, mx_frames[f].sy);
        printf("fx-modex qemu frame sx=%u sy=%u wrong=%u\n", mx_frames[f].sx, mx_frames[f].sy, bad);
        CHECK(!bad);
    }
    /* The return to the window captures the planes the guest drew. */
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    bad = mx_window_check(v, 9, 73, 4000);
    printf("fx-modex qemu return to window: wrong=%u\n", bad);
    CHECK(!bad);
    puts("PASS fx-modex qemu Mode X: guest frames, palette transfers and the return capture keep start, CR13, AR13, split and planes");
out:
    if (v->fullscreen) CHECK(!dosvm_fullscreen_leave(key, false));
    struct ciuki_dosvm_command close = command_for(key.id, key.generation);
    CHECK(!finish_test_vm(&close, sizeof(close))); empty();
    g_current = &caller;
}

/* ---- protected-mode INT 10h with a pointer ---- */
static void mx_pm_video(struct dosvm *v)
{
    unsigned refused = dpmi_refused_logs;
    pm_int(v, 0x10);
    if (dpmi_refused_logs != refused) printf("fx-modex dpmi refused: %s\n", dpmi_refused_log);
    CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == 0x10 * 16);
    step(v, 13, 0); step(v, 13, 0);          /* ROM stub: INT FEh service, IRET */
    CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN);
    step(v, 13, 0);                          /* the host's return stub */
    CHECK(in_pm() && !v->dpmi.depth);
}
static void test_modex_dpmi(unsigned bits)
{
    uint16_t psp;
    struct dosvm *v = t21_start(bits, &psp);
    uint32_t lin;
    uint16_t sel = t21_block(v, 0x12000, &lin);
    uint32_t off = bits ? 0x10100u : 0x2000u;   /* a 32-bit client's offset above 64 KiB */
    uint8_t dac[768], got[768], low[0x1000];
    for (unsigned i = 0; i < 768; i++) dac[i] = (uint8_t)((i * 7 + 3) & 63);
    memset(low, 0x3F, sizeof(low));
    CHECK(!dosvm_write(v, lin + off, dac, sizeof(dac)) && !dosvm_write(v, 0x2000, low, sizeof(low)));
    /* AX=1012h: the palette Jazz loads (seg 6 2B0Fh: LES DX, INT 10h). */
    cur.tf.es = sel; cur.tf.eax = 0x1012; cur.tf.ebx = 0; cur.tf.ecx = 256; cur.tf.edx = off;
    mx_pm_video(v);
    unsigned same = 0;
    for (unsigned i = 0; i < 768; i++) same += v->vga.dac[i / 3][i % 3] == dac[i];
    printf("fx-modex dpmi %u-bit AX=1012h: dac matching the client's buffer=%u/768 dac[1]=%02x %02x %02x\n",
           bits ? 32 : 16, same, v->vga.dac[1][0], v->vga.dac[1][1], v->vga.dac[1][2]);
    CHECK(same == 768 && r16(cur.tf.es) == sel && cur.tf.edx == off && r16(cur.tf.eax) == 0x1012);
    /* AX=1017h reads the DAC into the client's buffer, not 0000:DX. */
    cur.tf.es = sel; cur.tf.eax = 0x1017; cur.tf.ebx = 0; cur.tf.ecx = 256; cur.tf.edx = off + 0x400;
    mx_pm_video(v);
    CHECK(!dosvm_read(v, lin + off + 0x400, got, sizeof(got)));
    uint8_t now[sizeof(low)];
    CHECK(!dosvm_read(v, 0x2000, now, sizeof(now)));
    printf("fx-modex dpmi %u-bit AX=1017h: buffer %s, low memory 2000h-2FFFh %s\n", bits ? 32 : 16,
           memcmp(got, dac, sizeof(dac)) ? "wrong" : "exact", memcmp(now, low, sizeof(low)) ? "overwritten" : "untouched");
    CHECK(!memcmp(got, dac, sizeof(dac)) && !memcmp(now, low, sizeof(low)) && cur.tf.edx == off + 0x400);
    /* AX=1002h/1009h: sixteen palette registers and the border. */
    uint8_t regs[17], read[17];
    for (unsigned i = 0; i < 17; i++) regs[i] = (uint8_t)(i * 3 + 1);
    CHECK(!dosvm_write(v, lin + off + 0x800, regs, sizeof(regs)));
    cur.tf.es = sel; cur.tf.eax = 0x1002; cur.tf.edx = off + 0x800;
    mx_pm_video(v);
    CHECK(!memcmp(v->vga.attr, regs, 16) && v->vga.attr[17] == regs[16]);
    cur.tf.es = sel; cur.tf.eax = 0x1009; cur.tf.edx = off + 0x900;
    mx_pm_video(v);
    CHECK(!dosvm_read(v, lin + off + 0x900, read, sizeof(read)) && !memcmp(read, regs, sizeof(regs)));
    /* AH=13h: write string from ES:BP (section 9.1.3, up to 2 KiB). */
    static const char text[] = "MODEX";
    CHECK(!dosvm_write(v, lin + off + 0xA00, text, 5));
    cur.tf.es = sel; cur.tf.eax = 0x1300; cur.tf.ebx = 0x001E; cur.tf.ecx = 5; cur.tf.edx = 0x0203; cur.tf.ebp = off + 0xA00;
    mx_pm_video(v);
    for (unsigned i = 0; i < 5; i++) {
        uint8_t ch = cvga_peek_vram(&v->vga, 0xB8000 + (2 * 80 + 3 + i) * 2);
        CHECK(ch == (uint8_t)text[i]);
    }
    CHECK(cur.tf.ebp == off + 0xA00);
    /* A register-only subfunction keeps the plain reflection (AX=1010h). */
    cur.tf.eax = 0x1010; cur.tf.ebx = 5; cur.tf.ecx = 0x2A15; cur.tf.edx = 0x3F00;
    mx_pm_video(v);
    CHECK(v->vga.dac[5][0] == 0x3F && v->vga.dac[5][1] == 0x2A && v->vga.dac[5][2] == 0x15);
    /* Refused before the BIOS, registers unchanged: a buffer past the
     * segment limit, and more than the 2 KiB a video call may move. */
    uint8_t before[256][3];
    memcpy(before, v->vga.dac, sizeof(before));
    unsigned refused = dpmi_refused_logs;
    uint32_t small_lin;
    uint16_t small = t21_block(v, 0x100, &small_lin);     /* limit FFh */
    cur.tf.es = small; cur.tf.eax = 0x1012; cur.tf.ebx = 0; cur.tf.ecx = 256; cur.tf.edx = 0x80;
    pm_int(v, 0x10);
    CHECK(in_pm() && !v->dpmi.depth && dpmi_refused_logs == refused + 1 && strstr(dpmi_refused_log, "why=video_pointer"));
    CHECK(r16(cur.tf.eax) == 0x1012 && r16(cur.tf.ecx) == 256 && !memcmp(before, v->vga.dac, sizeof(before)));
    cur.tf.es = sel; cur.tf.eax = 0x1012; cur.tf.ebx = 0; cur.tf.ecx = 700; cur.tf.edx = off;
    pm_int(v, 0x10);
    CHECK(in_pm() && !v->dpmi.depth && dpmi_refused_logs == refused + 2 && strstr(dpmi_refused_log, "why=video_length"));
    CHECK(!memcmp(before, v->vga.dac, sizeof(before)));
    t21_end(v);
    printf("PASS fx-modex dpmi %u-bit: INT 10h AX=1002h/1009h/1012h/1017h and AH=13h translated through the TLB, AX=1010h plain, unaddressable and oversized buffers refused\n", bits ? 32 : 16);
}
static void test_modex(const char *only)
{
    bool all = !only || !*only || !strcmp(only, "1");
    if (all || !strcmp(only, "window")) test_modex_window();
    if (all || !strcmp(only, "qemu")) test_modex_qemu(false);
    if (!strcmp(only ? only : "", "dw")) test_modex_qemu(true);
    if (all || !strcmp(only, "dpmi")) { test_modex_dpmi(0); test_modex_dpmi(1); }
    fflush(stdout);
}
