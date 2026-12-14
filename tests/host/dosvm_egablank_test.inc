/* fx-egablank: full-screen BIOS services keep the guest's display. Cosmo's
 * Cosmic Adventure runs full screen in mode 0Dh and calls the BIOS for
 * every page flip (SelectActivePage: INT 10h AH=05h) and every palette
 * register of its fades (SetPaletteRegister: AX=1000h; the reconstructed
 * 1.20 source, cosmore src/lowlevel.asm). No title code or asset is used.
 * The production transfer (dosvm_vga_bios, dosvm_fullscreen_model_begin/
 * end, vga_hardware.c) runs on the cvga card of dosvm_fullscreen_seams.inc
 * through an observer bus that checks after every adapter cycle whether a
 * display is shown: QEMU's test (hw/display/vga.c vga_update_display,
 * Attribute Address bit 5, Palette Address Source) and a real VGA's (SR01
 * bit 5 screen on, SR00 out of reset, the shift-register mode GR05 bits
 * 5-6 and the graphics select GR06 bit 0 the guest programmed). With
 * egb_qemu, 3C0h reads 00h while the flip-flop selects data and 3C3h
 * reads 00h, as QEMU's std VGA does (vga_ioport_read).
 * SPDX-License-Identifier: GPL-2.0-only */
/* Built against the pre-fx-egablank sources with -DFX_EGABLANK_BASELINE,
 * only the state after each service is checked (EGB_CYCLES checks the
 * cycles of the transfer itself); the report gives both runs. */
#ifdef FX_EGABLANK_BASELINE
#define EGB_CYCLES(c) ((void)(c))
#else
#define EGB_CYCLES(c) CHECK(c)
#endif
static bool egb_qemu;
static uint8_t egb_shift, egb_graphics;
static unsigned egb_cycles, egb_blank, egb_run, egb_max_run, egb_blank_other;
static unsigned egb_points, egb_blank_points, egb_reads, egb_writes;
static bool egb_shown(void)
{
    const cvga_state *c = &fs_card;
    return (c->attr_index & 0x20) && !(c->seq[1] & 0x20) && (c->seq[0] & 3) == 3 &&
           ((c->gc[5] >> 5) & 3) == egb_shift && (c->gc[6] & 1) == egb_graphics;
}
/* attribute: an Attribute Controller cycle (3C0h/3C1h or the Input Status
 * read that resets its flip-flop), the only place a VGA BIOS clears the
 * Palette Address Source, to load or read the internal palette. */
static void egb_cycle(bool attribute)
{
    egb_cycles++;
    if (egb_shown()) { egb_run = 0; return; }
    egb_blank++;
    if (++egb_run > egb_max_run) egb_max_run = egb_run;
    if (!attribute) egb_blank_other++;
}
static uint8_t egb_in(void *a, uint16_t p)
{
    if (!fs_access()) return 0xFF;
    cvga_state *c = a;
    uint8_t r = egb_qemu && (p == 0x3C3 || (p == 0x3C0 && c->attr_data_phase)) ? 0 : cvga_read_port(c, p, 0);
    egb_cycle(p == 0x3C0 || p == 0x3C1 || p == 0x3BA || p == 0x3DA);
    return r;
}
static void egb_out(void *a, uint16_t p, uint8_t b)
{
    if (!fs_access()) return;
    if (!(egb_qemu && p == 0x3C3)) cvga_write_port(a, p, b);
    egb_cycle(p == 0x3C0);
}
static uint8_t egb_read(void *a, unsigned o)
{
    if (!fs_access()) return 0xFF;
    egb_reads++; uint8_t r = cvga_read_vram(a, 0xA0000 + o); egb_cycle(false); return r;
}
static void egb_write(void *a, unsigned o, uint8_t b)
{
    if (!fs_access()) return;
    egb_writes++; cvga_write_vram(a, 0xA0000 + o, b); egb_cycle(false);
}
static struct vga_hardware_bus egb_bus = {&fs_card, egb_in, egb_out, egb_read, egb_write, false};
/* A safe point while no display is shown can hold it for a time slice. */
static void egb_point(void) { egb_points++; if (!egb_shown()) egb_blank_points++; }
static void egb_reset(void)
{
    egb_cycles = egb_blank = egb_run = egb_max_run = egb_blank_other = 0;
    egb_points = egb_blank_points = egb_reads = egb_writes = 0;
}
static void egb_mode_bits(void)
{
    egb_shift = (uint8_t)((fs_card.gc[5] >> 5) & 3); egb_graphics = fs_card.gc[6] & 1;
}
/* The adapter and the model agree after every transfer: registers, DAC and
 * indexes always. fx-egavideo: a service that touches no video memory
 * (dosvm_fullscreen.c service_memory_free) reads no plane page, so the
 * planes the guest drew stay on the adapter alone (still recorded) until a
 * memory service or the return reads them; egb_same also compares planes
 * and latches. */
static void egb_same_registers(const struct dosvm *v)
{
    const cvga_state *m = &v->vga, *c = &fs_card;
    CHECK(c->misc == m->misc && !memcmp(c->seq, m->seq, sizeof(c->seq)) && !memcmp(c->gc, m->gc, sizeof(c->gc)));
    CHECK(!memcmp(c->crtc, m->crtc, sizeof(c->crtc)) && !memcmp(c->attr, m->attr, sizeof(c->attr)));
    CHECK(!memcmp(c->dac, m->dac, sizeof(c->dac)) && c->dac_mask == m->dac_mask);
    CHECK(c->attr_index == m->attr_index && c->seq_index == m->seq_index &&
          c->gc_index == m->gc_index && c->crtc_index == m->crtc_index);
}
static void egb_same(const struct dosvm *v)
{
    const cvga_state *m = &v->vga, *c = &fs_card;
    egb_same_registers(v);
    CHECK(!memcmp(c->plane, m->plane, sizeof(c->plane)) && !memcmp(c->latch, m->latch, sizeof(c->latch)));
}
/* One INT 10h of the guest while it owns the adapter, measured. */
static void egb_int10(struct dosvm *v, const char *what, unsigned ax, unsigned bx, unsigned cx, unsigned dx)
{
    egb_reset();
    struct task *prior = g_current; g_current = v->task;
    preempt_hook = egb_point;
    struct v86_frame f = vf(ax, bx, cx, dx); f.es = 0x2000;
    CHECK(!dosvm_bios(v, &f, 0x10));
    preempt_hook = 0; g_current = prior;
    if (!(ax >> 8)) egb_mode_bits();                 /* a mode set: the new mode's scanout */
    printf("fx-egablank %s: ax=%04x cycles=%u blank=%u max_run=%u blank_other=%u points=%u blank_points=%u vram_reads=%u vram_writes=%u shown=%u\n",
           what, ax, egb_cycles, egb_blank, egb_max_run, egb_blank_other, egb_points, egb_blank_points,
           egb_reads, egb_writes, (unsigned)egb_shown());
}
/* What a real VGA BIOS does for a service that loads no internal palette
 * register: the display is shown at every adapter cycle and safe point. */
static void egb_kept(void)
{
    CHECK(egb_shown()); EGB_CYCLES(!egb_blank && !egb_blank_points);
}
/* An internal palette load or read-back: only Attribute Controller cycles,
 * at most three per register (flip-flop reset, index, data; SeaBIOS
 * stdvga_attr_write/read clear the source for the index and data), never
 * a memory cycle or a safe point while the display is disabled. */
static void egb_palette_load(unsigned registers)
{
    CHECK(egb_shown()); EGB_CYCLES(!egb_blank_other && !egb_blank_points);
    EGB_CYCLES(egb_blank <= 3 * registers && egb_max_run <= 3 * registers);
}
/* The guest's own cycles go to the adapter it owns (no transfer). */
static void egb_guest_draw(struct dosvm *v, unsigned offset, unsigned bytes, uint8_t seed)
{
    for (unsigned p = 0; p < 4; p++)
        for (unsigned a = offset; a < offset + bytes; a++)
            cvga_store_plane(&fs_card, p, a, (uint8_t)(a * 13u + p * 71u + seed));
    for (unsigned a = offset; a < offset + bytes; a += PAGE_SIZE) *window_pte(v, 0xA0000 + a) |= DOSVM_PTE_DIRTY;
}
static void test_egablank(void)
{
    window_fixtures();
    memset(fs_bitmap, 0xFF, sizeof(fs_bitmap));
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0, "EGA page flips", &w));
    struct dosvm_key key = {w.id, w.generation};
    struct dosvm *v = dosvm_lookup(key);
    CHECK(v && dosvm_input_focus(key, true));
    int10(v, 0x000D, 0, 0, 0); dosvm_vga_sync(v, true);
    v->fullscreen_parked = true;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen);
    egb_qemu = true; hardware = egb_bus;
    cvga_init(&fs_card);
    vga_hardware_load(&v->vga, &hardware);           /* as the entry's transfer did */
    fullscreen_dirty = 0;
    for (unsigned i = 0xA0; i < 0xC0; i++) *window_pte(v, i << 12) &= ~DOSVM_PTE_DIRTY;
    egb_mode_bits(); CHECK(egb_shown() && !egb_shift && egb_graphics);
    uint8_t palette[16]; memcpy(palette, v->vga.attr, sizeof(palette));

    /* Page flips: draw the hidden page (8000 bytes at 2000h), wait for the
     * retrace (3DAh), INT 10h AH=05h. A VGA BIOS writes CRTC 0Ch/0Dh. */
    for (unsigned frame = 0; frame < 4; frame++) {
        unsigned page = (frame + 1) & 1;
        egb_guest_draw(v, page * 0x2000, 0x2000, (uint8_t)frame);
        (void)port_in(v, 0x3DA, 1);
        egb_int10(v, "flip", 0x0500 | page, 0, 0, 0);
        egb_kept();
        EGB_CYCLES(!egb_writes);                       /* no reload of planes */
        CHECK(fs_card.crtc[12] == (page ? 0x20 : 0) && fs_card.crtc[13] == 0);
        uint8_t active = 0xFF; CHECK(!dosvm_read(v, 0x462, &active, 1) && active == page);
        egb_same_registers(v);
    }
    puts("PASS fx-egablank flip: AH=05h page flips in full-screen mode 0Dh keep the display at every adapter cycle, write no plane byte, adapter equals model");

    /* Fades: each palette register to black and back (AX=1000h), border
     * (AX=1001h). Each loads its register with the source clear only. */
    for (unsigned i = 0; i < 16; i++) {
        egb_int10(v, "fade-out", 0x1000, i, 0, 0);
        egb_palette_load(1); EGB_CYCLES(!egb_writes); CHECK(fs_card.attr[i] == 0);
        egb_same_registers(v);
    }
    for (unsigned i = 0; i < 16; i++) {
        egb_int10(v, "fade-in", 0x1000, (unsigned)palette[i] << 8 | i, 0, 0);
        egb_palette_load(1); CHECK(fs_card.attr[i] == palette[i]);
    }
    egb_int10(v, "border", 0x1001, 0x0100, 0, 0);
    egb_kept(); CHECK(fs_card.attr[17] == 1); egb_same_registers(v);
    puts("PASS fx-egablank fade: AX=1000h/1001h load one register each, display disabled only inside that load, adapter equals model");

    /* The guest loads palette register 1 itself, as a VGA BIOS does: the
     * flip-flop stays in its data state after the closing index 20h. On
     * QEMU 3C0h then reads 00h; the transfer must neither disable the
     * display nor replace the guest's register with the model's value. */
    (void)port_in(v, 0x3DA, 1);
    port_out(v, 0x3C0, 1, 0x01); port_out(v, 0x3C0, 1, 0x3F);
    port_out(v, 0x3C0, 1, 0x20);
    CHECK(fs_card.attr_data_phase && fs_card.attr[1] == 0x3F);
    egb_int10(v, "flip-after-guest-palette", 0x0501, 0, 0, 0);
    egb_kept();
    CHECK(fs_card.attr_index == 0x20 && fs_card.attr_data_phase && fs_card.attr[1] == 0x3F);
    /* The guest's next index write is still data: the flip-flop it left. */
    port_out(v, 0x3C0, 1, 0x20); CHECK(!fs_card.attr_data_phase);
    /* The service's store of the value the model already held still loads. */
    egb_int10(v, "same-value", 0x1000, (unsigned)palette[1] << 8 | 1, 0, 0);
    egb_palette_load(1); CHECK(fs_card.attr[1] == palette[1]);
    /* AX=1009h returns the guest's own loads (the palette is read back). */
    (void)port_in(v, 0x3DA, 1);
    port_out(v, 0x3C0, 1, 0x02); port_out(v, 0x3C0, 1, 0x3E);
    port_out(v, 0x3C0, 1, 0x20);
    egb_int10(v, "read-palette", 0x1009, 0, 0, 0x0100);
    uint8_t table[17]; CHECK(!dosvm_read(v, 0x20100, table, sizeof(table)));
    CHECK(table[2] == 0x3E && table[1] == palette[1] && table[16] == 1);
    egb_palette_load(16); EGB_CYCLES(!egb_writes); egb_same_registers(v);
    puts("PASS fx-egablank flip-flop: a guest palette load leaves 3C0h's flip-flop in data (QEMU reads 00h); flips keep display, guest registers and flip-flop; same-value and read-back services exact");

    /* A pixel (AH=0Ch): only the stored granules reach the adapter. */
    egb_int10(v, "pixel", 0x0C0E, 0, 17, 3);
    egb_kept(); EGB_CYCLES(egb_writes && egb_writes <= 4 * CVGA_DIRTY_GRANULE + 12); egb_same(v);

    /* Mode 13h: a clock change, so a full load (allowed to blank, as a
     * BIOS mode set), then DAC loads and pixels keep 256-colour scanout. */
    egb_int10(v, "mode-13h", 0x0013, 0, 0, 0);
    egb_mode_bits(); CHECK(egb_shown() && egb_shift == 2 && egb_graphics); egb_same(v);
    egb_int10(v, "dac", 0x1010, 0x0007, 0x2A15, 0x3F00);
    egb_kept(); EGB_CYCLES(!egb_writes); CHECK(fs_card.dac[7][0] == 0x3F && fs_card.dac[7][1] == 0x2A && fs_card.dac[7][2] == 0x15);
    egb_same(v);
    egb_int10(v, "pixel-13h", 0x0C07, 0, 100, 50);
    egb_kept(); EGB_CYCLES(egb_writes && egb_writes <= 4 * CVGA_DIRTY_GRANULE + 12); egb_same(v);
    egb_int10(v, "read-pixel-13h", 0x0D00, 0, 100, 50);
    egb_kept(); egb_same(v);

    /* Text mode 3: cursor and teletype keep the alphanumeric scanout. */
    egb_int10(v, "mode-3", 0x0003, 0, 0, 0);
    egb_mode_bits(); CHECK(egb_shown() && !egb_graphics); egb_same(v);
    egb_int10(v, "cursor", 0x0200, 0, 0, 0x0105);
    egb_kept(); EGB_CYCLES(!egb_writes); egb_same(v);
    egb_int10(v, "teletype", 0x0E41, 0x0007, 0, 0);
    egb_kept(); EGB_CYCLES(egb_writes && egb_writes <= 4 * CVGA_DIRTY_GRANULE + 12); egb_same(v);
    puts("PASS fx-egablank memory and modes: pixel/teletype write only their granules, mode 13h DAC/pixel and text cursor keep scanout, mode sets end shown, adapter equals model");

    /* The return to the window captures what the guest shows. */
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    egb_qemu = false;
    struct ciuki_dosvm_command close = command_for(key.id, key.generation);
    CHECK(!finish_test_vm(&close, sizeof(close))); empty();
    g_current = &caller;
}
