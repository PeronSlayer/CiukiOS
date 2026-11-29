/* fx-fstext: acc-t23 acc-dos-games war2 (runs 07899f25 and f99b6aab). A
 * DOS program's text mode in a VGA full screen on QEMU's std VGA showed
 * every character in every other cell ("E.R.R.O.R.:."): the full-screen
 * transfers stored text planes 0/1 in the model's IBM layout (cell n at
 * plane offset 2n) with sequential addressing, which QEMU never shifts,
 * while QEMU keeps cell n at plane offset n (its word-mode CPU accesses
 * shift the offset right by one) and its text scanout reads one cell per
 * character. The tests run the production entry, transfer and return paths
 * on QEMU's memory model (qv_*, hw/display/vga.c v11.1.2) and on an IBM VGA
 * (the cvga model as the card), and compare what each adapter's scanout and
 * the guest's own accesses see with the model. docs/validation/fx-fstext.md.
 * SPDX-License-Identifier: GPL-2.0-only */

static bool fst_qemu;
/* The entry's "vga-load" step: the adapter the desktop left, then the
 * production load (dosvm_fullscreen_enter) runs on that bus. */
static void fst_route(const char *step)
{
    if (strcmp(step, "vga-load")) return;
    cvga_init(&fs_card);
    if (fst_qemu) { hardware = qv_bus; memset(qv_vram, 0x5A, sizeof(qv_vram)); }
    else { hardware = card_bus; memset(fs_card.plane, 0x5A, sizeof(fs_card.plane)); }
    /* fx-egavideo round 2: the card BIOS's mode set precedes this step
     * (display_fullscreen_begin); the entry keeps its registers. */
    fs_firmware_mode_set(fs_current_mode);
}
/* A guest store or load on the adapter it owns: odd/even addressing as its
 * registers (fs_card) program it; the store sets the PTE D bit. */
static void fst_store(struct dosvm *v, unsigned at, uint8_t byte)
{
    if (fst_qemu) qv_mem_write(at, byte); else cvga_write_vram(&fs_card, 0xA0000 + at, byte);
    *window_pte(v, 0xA0000 + (at & ~0xFFFu)) |= DOSVM_PTE_DIRTY;
}
static uint8_t fst_load(unsigned at)
{ return fst_qemu ? qv_mem_read(at) : cvga_peek_vram(&fs_card, 0xA0000 + at); }
static unsigned fst_display(const cvga_state *c, unsigned row, unsigned col)
{ return ((unsigned)c->crtc[0x0C] << 8 | c->crtc[0x0D]) + row * c->crtc[0x13] * 2u + col; }
/* IBM VGA word-mode scanout: display address d at plane offset d<<1 with
 * MA13 or MA15 (CR17 bit 5) in MA0; character plane 0, attribute plane 1. */
static uint16_t fst_ibm_cell(const cvga_state *c, unsigned row, unsigned col)
{
    unsigned d = fst_display(c, row, col) & 0xFFFF;
    unsigned k = ((d << 1) & 0xFFFE) | ((d >> ((c->crtc[0x17] & 0x20) ? 15 : 13)) & 1);
    return (uint16_t)(c->plane[0][k] | c->plane[1][k] << 8);
}
/* The adapter's scanout: QEMU's vga_draw_text reads the VRAM word at
 * (start + n) * 4, character then attribute, CR13 * 2 cells per row. */
static uint16_t fst_cell(unsigned row, unsigned col)
{
    if (!fst_qemu) return fst_ibm_cell(&fs_card, row, col);
    unsigned d = fst_display(&fs_card, row, col) * 4u;
    return (uint16_t)(qv_vram[d % sizeof(qv_vram)] | qv_vram[(d + 1) % sizeof(qv_vram)] << 8);
}
/* Screen cells (80 x 25) the adapter shows differently from the model. */
static unsigned fst_wrong(const struct dosvm *v)
{
    unsigned bad = 0;
    for (unsigned r = 0; r < 25; r++) for (unsigned c = 0; c < 80; c++)
        if (fst_cell(r, c) != fst_ibm_cell(&v->vga, r, c)) {
            if (getenv("CIUKI_VM_FSTEXT_CELLS")) printf("  cell %u,%u adapter %04x model %04x\n", r, c, fst_cell(r, c), fst_ibm_cell(&v->vga, r, c));
            bad++;
        }
    return bad;
}
static void fst_row(char out[13], unsigned row, const struct dosvm *v)
{
    for (unsigned n = 0; n < 12; n++) {
        uint8_t c = (uint8_t)(v ? fst_ibm_cell(&v->vga, row, n) : fst_cell(row, n));
        out[n] = c > 32 && c < 127 ? (char)c : '.';
    }
    out[12] = 0;
}
static bool fst_shows(unsigned row, unsigned col, const char *s, uint8_t attr)
{
    for (unsigned i = 0; s[i]; i++) if (fst_cell(row, col + i) != (uint16_t)((uint8_t)s[i] | attr << 8)) return false;
    return true;
}
static bool fst_model_shows(const struct dosvm *v, unsigned row, unsigned col, const char *s, uint8_t attr)
{
    for (unsigned i = 0; s[i]; i++)
        if (fst_ibm_cell(&v->vga, row, col + i) != (uint16_t)((uint8_t)s[i] | attr << 8)) return false;
    return true;
}
/* Text a program writes in the window (the model's trapped odd/even path). */
static void fst_text(struct dosvm *v, unsigned offset, const char *s, uint8_t attr)
{
    for (unsigned i = 0; s[i]; i++) {
        CHECK(!video_write(v, 0xB8000 + offset + 2 * i, (uint8_t)s[i]));
        CHECK(!video_write(v, 0xB8000 + offset + 2 * i + 1, attr));
    }
}
/* The same text written natively on the adapter in full screen. */
static void fst_native(struct dosvm *v, unsigned offset, const char *s, uint8_t attr)
{
    for (unsigned i = 0; s[i]; i++) {
        fst_store(v, 0x18000 + offset + 2 * i, (uint8_t)s[i]);
        fst_store(v, 0x18000 + offset + 2 * i + 1, attr);
    }
}
static void fst_enter(struct dosvm *v)
{
    fs_checkpoint_hook = fst_route;
    w2r_enter(v);
    fs_checkpoint_hook = 0;
    CHECK(hardware.read == (fst_qemu ? qv_bus.read : card_bus.read));
    fullscreen_dirty = 0;
    for (unsigned i = 0xA0; i < 0xC0; i++) *window_pte(v, i << 12) &= ~DOSVM_PTE_DIRTY;
}
static const char *fst_name(void) { return fst_qemu ? "QEMU std VGA" : "IBM VGA"; }

/* 1. Text mode 03h in the window, full screen, transfers, return, re-entry. */
static void test_fstext_text(void)
{
    struct dosvm_key key;
    struct dosvm *v = w2r_vm(false, &key);
    int10(v, 0x0003, 0, 0, 0);
    fst_text(v, 0, "CIUKI DOS", 0x1E);
    fst_text(v, 24 * 160, "C:\\>", 0x07);
    fst_text(v, 0x1000, "PAGE1", 0x4F);              /* video page 1 (B900h) */
    /* Bytes of planes 0/1 that no odd/even access reaches (a preserved
     * graphics picture): IBM VGA keeps them. */
    for (unsigned k = 1; k < 0x10000; k += 2) { v->vga.plane[0][k] = (uint8_t)(k * 7); v->vga.plane[1][k] = (uint8_t)(k * 13); }
    for (unsigned k = 0x8000; k < 0x10000; k += 2) { v->vga.plane[0][k] = (uint8_t)(k * 5); v->vga.plane[1][k] = (uint8_t)(k * 3); }
    dosvm_vga_sync(v, true);
    cvga_state saved;
    memcpy(&saved, &v->vga, sizeof(saved));
    fst_enter(v);
    char row[13];
    fst_row(row, 0, 0);
    unsigned bad = fst_wrong(v);
    printf("fx-fstext %s entry: text cells 0-11 \"%s\" (model \"CIUKI.DOS...\"), wrong cells %u/2000\n", fst_name(), row, bad);
    CHECK(!bad && fst_shows(0, 0, "CIUKI DOS", 0x1E) && fst_shows(24, 0, "C:\\>", 0x07));
    /* The font: glyphs at consecutive plane 2 offsets on both adapters. */
    for (unsigned k = 0; k < 0x2000; k++)
        CHECK((fst_qemu ? qv_vram[k * 4 + 2] : fs_card.plane[2][k]) == v->vga.plane[2][k]);
    /* The guest's own odd/even reads see its cells. */
    for (unsigned n = 0; n < 0x4000; n++) {
        CHECK(fst_load(0x18000 + 2 * n) == v->vga.plane[0][2 * n]);
        CHECK(fst_load(0x18000 + 2 * n + 1) == v->vga.plane[1][2 * n]);
    }
    /* IBM VGA: every byte of every plane, the unreachable ones included. */
    if (!fst_qemu) CHECK(!memcmp(fs_card.plane, saved.plane, sizeof(saved.plane)));
    /* INT 10h AH=05h: page 1 in full screen (a CRTC start transfer). */
    mx_full_int10(v, 0x0501, 0, 0, 0, 0);
    CHECK(fst_shows(0, 0, "PAGE1", 0x4F) && !fst_wrong(v));
    mx_full_int10(v, 0x0500, 0, 0, 0, 0);
    CHECK(fst_shows(0, 0, "CIUKI DOS", 0x1E));
    /* A program's own stores, then BIOS teletype through transfers: the
     * transfer reads the guest's page back and stores the service's cells. */
    fst_native(v, 160, "DIR", 0x0A);
    CHECK(fst_shows(1, 0, "DIR", 0x0A));
    mx_full_int10(v, 0x0200, 0, 0, 0x0200, 0);       /* cursor row 2, column 0 */
    mx_full_int10(v, 0x0E4F, 0, 0, 0, 0);
    mx_full_int10(v, 0x0E4B, 0, 0, 0, 0);
    fst_row(row, 1, 0);
    bad = fst_wrong(v);
    printf("fx-fstext %s transfers: row 1 \"%s\", row 2 teletype, wrong cells %u/2000\n", fst_name(), row, bad);
    CHECK(fst_model_shows(v, 1, 0, "DIR", 0x0A));
    CHECK(!bad && fst_shows(1, 0, "DIR", 0x0A) && fst_shows(2, 0, "OK", 0x07) && fst_shows(0, 0, "CIUKI DOS", 0x1E));
    /* Print Screen's kernel copy (dosvm_clipboard_checkpoint) reads the
     * screen between the same transfer brackets. */
    fst_native(v, 5 * 160, "CLIP", 0x0B);
    struct task *prior = g_current; g_current = v->task;
    v->fullscreen_transfer_ax = 0; dosvm_fullscreen_model_begin(v);
    uint8_t raw[8];
    CHECK(!dosvm_read(v, 0xB8000 + 5 * 160, raw, sizeof(raw)));
    dosvm_fullscreen_model_end(v); g_current = prior;
    printf("fx-fstext %s Print Screen copy: row 5 \"%c%c%c%c\"\n", fst_name(), raw[0], raw[2], raw[4], raw[6]);
    CHECK(!memcmp(raw, "C\x0BL\x0BI\x0BP\x0B", 8) && !fst_wrong(v));
    /* The return captures what the program wrote since. */
    fst_native(v, 3 * 160, "RET", 0x2F);
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    CHECK(strstr(last_return_log, "capture=complete"));
    fst_row(row, 3, v);
    printf("fx-fstext %s return: window row 3 \"%s\"\n", fst_name(), row);
    CHECK(fst_model_shows(v, 0, 0, "CIUKI DOS", 0x1E) && fst_model_shows(v, 1, 0, "DIR", 0x0A) &&
          fst_model_shows(v, 2, 0, "OK", 0x07) && fst_model_shows(v, 3, 0, "RET", 0x2F) &&
          fst_model_shows(v, 24, 0, "C:\\>", 0x07));
    if (!fst_qemu) for (unsigned k = 1; k < 0x10000; k += 2) CHECK(v->vga.plane[0][k] == saved.plane[0][k]);
    struct ciuki_rect d;
    memset(frame_buffer, 0, sizeof(frame_buffer));
    v->video_presented = false;
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks, &d) == 1);
    unsigned lit = 0;
    for (unsigned i = 0; i < sizeof(frame_buffer); i += 4) lit += (frame_buffer[i] | frame_buffer[i + 1] | frame_buffer[i + 2]) != 0;
    CHECK(lit > 1000);
    /* Window to full screen again: the same screen. */
    fst_enter(v);
    bad = fst_wrong(v);
    printf("fx-fstext %s re-entry: wrong cells %u/2000\n", fst_name(), bad);
    CHECK(!bad && fst_shows(3, 0, "RET", 0x2F));
    w2r_close(v);
    printf("PASS fx-fstext text (%s): mode 03h entry, font, guest odd/even view, page flip, native stores with teletype transfers, return capture and re-entry show the model's cells\n", fst_name());
}

/* 2. Warcraft II's sequence: mode 13h full screen, INT 10h 0003h and the
 *    fatal-error text by teletype, Alt+Enter. */
static void test_fstext_war2(void)
{
    struct dosvm_key key;
    struct dosvm *v = w2r_vm(false, &key);
    fst_enter(v);
    mx_full_int10(v, 0x0003, 0, 0, 0, 0);
    static const char text[] = "ERROR:";
    for (unsigned i = 0; text[i]; i++) mx_full_int10(v, 0x0E00 | (uint8_t)text[i], 0x0007, 0, 0, 0);
    char row[13];
    fst_row(row, 0, 0);
    unsigned bad = fst_wrong(v);
    printf("fx-fstext %s war2: text cells 0-11 in full screen \"%s\", wrong cells %u/2000\n", fst_name(), row, bad);
    CHECK(!bad && fst_shows(0, 0, "ERROR:", 0x07));
    war2_alt_enter(); dosvm_fullscreen_poll();
    CHECK(!v->fullscreen && v->fullscreen_cause == DOSVM_FS_HOTKEY);
    CHECK(fst_model_shows(v, 0, 0, "ERROR:", 0x07));
    w2r_close(v);
    printf("PASS fx-fstext war2 (%s): text mode set and teletype in a mode 13h full screen show \"ERROR:\" in consecutive cells\n", fst_name());
}

/* 3. The class: a BIOS mode set in full screen that changes the CRTC's
 *    doubleword/byte addressing with the same clocks (13h to 0Eh with the
 *    memory kept, AX=008Eh) must leave each adapter in the new layout. */
static void test_fstext_addressing(void)
{
    struct dosvm_key key;
    struct dosvm *v = w2r_vm(false, &key);
    for (unsigned n = 0; n < 64000; n++) CHECK(!video_write(v, 0xA0000 + n, (uint8_t)(n * 7 + (n >> 8) * 3)));
    dosvm_vga_sync(v, true);
    fst_enter(v);
    mx_full_int10(v, 0x008E, 0, 0, 0, 0);
    CHECK(!(v->vga.crtc[0x14] & 0x40) && (v->vga.crtc[0x17] & 0x40));
    unsigned bad = 0;
    for (unsigned p = 0; p < 4; p++) for (unsigned n = 0; n < 16000; n++)
        bad += (fst_qemu ? qv_vram[n * 4 + p] : fs_card.plane[p][n]) != v->vga.plane[p][n];
    printf("fx-fstext %s 13h->0Eh preserved: wrong plane bytes %u/64000\n", fst_name(), bad);
    CHECK(!bad);
    w2r_close(v);
    printf("PASS fx-fstext addressing (%s): a full-screen mode set from doubleword to byte addressing reloads the planes in the new layout\n", fst_name());
}

/* 4. Not the class: a word-mode tweak of unchained 256-colour memory
 *    (SR04 06h, CR14 bit 6 clear, CR17 A3h) stores sequentially, and QEMU
 *    keeps such stores at their plane offsets; the return reads them so. */
static void test_fstext_unchained(void)
{
    struct dosvm_key key;
    struct dosvm *v = w2r_vm(false, &key);
    fst_enter(v);
    vga_out(v, 0x3C4, 4); vga_out(v, 0x3C5, 0x06);
    vga_out(v, 0x3D4, 0x14); vga_out(v, 0x3D5, 0x00);
    vga_out(v, 0x3C4, 2); vga_out(v, 0x3C5, 0x01);
    CHECK(fs_card.seq[4] == 0x06 && !(fs_card.crtc[0x14] & 0x40) && !(fs_card.crtc[0x17] & 0x40));
    fst_store(v, 0x0200, 0xC3); fst_store(v, 0x0201, 0x3C);
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    printf("fx-fstext %s unchained word mode: plane 0 bytes 200h/201h after the return %02x %02x (stored c3 3c)\n",
           fst_name(), v->vga.plane[0][0x200], v->vga.plane[0][0x201]);
    CHECK(v->vga.plane[0][0x200] == 0xC3 && v->vga.plane[0][0x201] == 0x3C);
    w2r_close(v);
    printf("PASS fx-fstext unchained (%s): sequential stores under a word-mode CRTC are captured at their plane offsets\n", fst_name());
}

/* 5. fx-egavideo round 3 (lead decision 2026-11-29): text in full screen
 *    keeps the card BIOS's nine-dot clock, as the hardware and Windows 98
 *    show DOS text (IBM mode 03h table: SR01h 00h); a program's own
 *    eight-dot programming is loaded over it; Alt+Enter back to the window
 *    draws the nine-dot capture as the eight-dot picture, not a black one
 *    (dosvm_vga.c video_drawn_width). */
static void test_fstext_nine(void)
{
    struct dosvm_key key;
    struct dosvm *v = w2r_vm(false, &key);
    int10(v, 0x0003, 0, 0, 0);
    int10(v, 0x0100, 0, 0x2000, 0);                   /* cursor off */
    evt_fill(v, 80);
    CHECK((v->vga.seq[1] & 1) && v->vga.attr[0x10] == 0x0C);
    unsigned lit = evt_present(v);
    memcpy(evt_frame8, frame_buffer, sizeof(evt_frame8));
    CHECK(lit > 100000);
    fst_enter(v);
    unsigned g_sr = evt_g_sr(), bad = fst_wrong(v);
    uint8_t card = fs_card.seq[1];               /* both adapters keep their registers in fs_card */
    printf("fx-fstext %s nine: entry adapter_sr01=%02x model_sr01=%02x g_sr=%02x wrong cells %u/2000\n",
           fst_name(), card, v->vga.seq[1], g_sr, bad);
    CHECK(!(card & 1) && !(v->vga.seq[1] & 1) && !(g_sr & 2) && !bad);
    /* Alt+Enter: the window draws the nine-dot capture. */
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    cvga_geometry g;
    CHECK(cvga_get_geometry(&v->vga, &g) && g.text && g.width == 720 && g.height == 400);
    lit = evt_present(v);
    unsigned diff = evt_differs();
    printf("fx-fstext %s nine: return width=%u lit=%u differing_pixels=%u\n", fst_name(), g.width, lit, diff);
    CHECK(lit > 100000 && !diff);
    /* Re-entry, then a mode set in full screen: still the BIOS's nine dots. */
    fst_enter(v);
    card = fs_card.seq[1];
    CHECK(!(card & 1) && !(evt_g_sr() & 2) && !fst_wrong(v));
    mx_full_int10(v, 0x0003, 0, 0, 0, 0);
    card = fs_card.seq[1];
    CHECK(v->fullscreen && !(card & 1) && !(evt_g_sr() & 2));
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    /* A program's own eight-dot clock (its programming) is loaded. */
    evt_dots(v, false);
    fst_enter(v);
    card = fs_card.seq[1];
    printf("fx-fstext %s nine: program's eight-dot adapter_sr01=%02x g_sr=%02x\n", fst_name(), card, evt_g_sr());
    CHECK((card & 1) && (evt_g_sr() & 2));
    w2r_close(v);
    printf("PASS fx-fstext nine (%s): full-screen text keeps the card BIOS's nine-dot clock at entry, re-entry and a mode set, a program's own eight-dot clock is loaded; the window after Alt+Enter draws the nine-dot capture as the eight-dot picture\n", fst_name());
}

/* CIUKI_VM_FSTEXT=1 (all), text, war2, addressing, unchained, nine, or qemu/ibm (every
 * sequence on one adapter); CIUKI_VM_FSTEXT_CELLS=1 lists wrong cells. */
static void test_fstext(const char *only)
{
    bool qemu = only && !strcmp(only, "qemu"), ibm = only && !strcmp(only, "ibm");
    bool all = !only || !*only || !strcmp(only, "1") || qemu || ibm;
    bool available = fs_vbe_available, direct = fs_direct_available;
    struct vga_hardware_bus bus = hardware;
    for (unsigned q = 0; q < 2; q++) {
        fst_qemu = q == 0;
        if ((qemu && !fst_qemu) || (ibm && fst_qemu)) continue;
        if (all || !strcmp(only, "text")) test_fstext_text();
        if (all || !strcmp(only, "war2")) test_fstext_war2();
        if (all || !strcmp(only, "addressing")) test_fstext_addressing();
        if (all || !strcmp(only, "unchained")) test_fstext_unchained();
        if (all || !strcmp(only, "nine")) test_fstext_nine();
    }
    fs_vbe_available = available; fs_direct_available = direct; hardware = bus;
    fs_expected_owner = 0; fs_checkpoint_hook = 0;
    fflush(stdout);
}
