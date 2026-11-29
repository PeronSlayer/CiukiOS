/* fx-egavideo: EGA 16-colour DOS games (Duke Nukem 1 and 2, Cosmo, Commander
 * Keen 4) in the DOS VM, window and full screen, against the independent
 * reference of ega_reference.h. No title code or asset: the sequences are
 * those the reconstructed sources describe (lethal-guitar Duke2Reconstructed
 * SRC/GFX.ASM and GAME2.C: two pages at A000:0000/A000:2000 flipped with
 * INT 10h AH=05h every frame, solid tiles in video memory at 4000h copied
 * with write-mode-1 latch copies after EGA_SETUP_LATCH_COPY, masked sprites
 * read-modify-written per plane with the map mask and read map, the white
 * flash in read mode 1 with the OR function; smitelli/cosmore lowlevel.asm:
 * the same, plus palette registers through AX=1000h; keendreams id_vw_ae.asm
 * VW_SetScreen: CRTC start, wait for vertical retrace, then the pel pan).
 *   window   the production window path (aperture faults, direct plane
 *            windows, ports, INT 10h, dosvm_vga_present) draws what the
 *            reference scans out;
 *   aspect, text40  mode 0Eh and 40-column text keep their aspect;
 *   bytepan  CR08 byte panning is shown.
 *   latch    a pel pan written in the retrace never shows with the old
 *            start, nor a new start with the old pan (Keen smooth scroll).
 *   service  full screen: page flips and palette services read no video
 *            memory and keep the guest's latches; the pages the guest drew
 *            stay recorded and are read once, without the alias pages.
 *   dac      a BIOS DAC store after the guest's own DAC load takes effect.
 *   clock    no transfer changes SR01's clock bits outside a synchronous
 *            reset.
 *   firmware (round 2) the full-screen entry keeps the card BIOS's mode set
 *            and loads only the registers the guest programmed.
 *   text9    (round 3) full-screen text keeps the card BIOS's nine-dot
 *            clock; the window draws nine-dot text as eight-dot cells.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "ega_reference.h"
static ega_ref evr;
static uint8_t evr_line[1024];

static void ev_sr(struct dosvm *v, unsigned i, unsigned value)
{ port_out(v, 0x3C4, 2, (value << 8) | i); evr.sr[i] = (uint8_t)value; }
static void ev_gr(struct dosvm *v, unsigned i, unsigned value)
{
    static const uint8_t mask[9] = {15, 15, 15, 31, 3, 0x7B, 15, 15, 255};
    port_out(v, 0x3CE, 2, (value << 8) | i); evr.gr[i] = (uint8_t)(value & mask[i]);
}
static void ev_cr(struct dosvm *v, unsigned i, unsigned value)
{ port_out(v, 0x3D4, 2, (value << 8) | i); evr.cr[i] = (uint8_t)value; }
static void ev_ar(struct dosvm *v, unsigned i, unsigned value)
{
    (void)port_in(v, 0x3DA, 1);
    port_out(v, 0x3C0, 1, i); port_out(v, 0x3C0, 1, value); port_out(v, 0x3C0, 1, 0x20);
    evr.ar[i] = (uint8_t)(i < 16 || i == 18 ? value & 63 : i >= 19 ? value & 15 : value);
}
static uint8_t ev_load(struct dosvm *v, unsigned at)
{
    uint8_t model = hvg_load(v, at), expected = ega_ref_read(&evr, at);
    CHECK(model == expected);
    return model;
}
static void ev_store(struct dosvm *v, unsigned at, uint8_t value) { hvg_store(v, at, value); ega_ref_write(&evr, at, value); }
static void ev_planes_same(struct dosvm *v)
{
    dosvm_vga_sync(v, false);
    for (unsigned p = 0; p < 4; p++) CHECK(!memcmp(v->vga.plane[p], evr.plane[p], CVGA_PLANE_SIZE));
}
/* The window frame the reference expects: physical raster rows of `lines`
 * scanlines, each source row scaled by xs x ys, centred in 640x480. */
static unsigned ev_frame_diff(const ega_ref_frame *f, unsigned xs, unsigned ys)
{
    unsigned width = ega_ref_width(&evr), lines = ega_ref_lines(&evr), repeat = (evr.cr[9] & 128) ? 2 : 1;
    unsigned rows = lines / repeat, left = (DOSVM_VIDEO_WIDTH - width * xs) / 2, top = (DOSVM_VIDEO_HEIGHT - rows * ys) / 2;
    unsigned diff = 0, shown = UINT32_MAX;
    for (unsigned y = 0; y < DOSVM_VIDEO_HEIGHT; y++) {
        const uint32_t *got = (const uint32_t *)(frame_buffer + y * DOSVM_VIDEO_WIDTH * 4);
        bool inside = y >= top && y < top + rows * ys;
        unsigned row = inside ? (y - top) / ys : 0;
        if (inside && row != shown) { ega_ref_scanline(&evr, f, row * repeat, evr_line); shown = row; }
        for (unsigned x = 0; x < DOSVM_VIDEO_WIDTH; x++) {
            uint32_t want = inside && x >= left && x < left + width * xs ? ega_ref_rgb(&evr, evr_line[(x - left) / xs]) : 0;
            diff += (got[x] & 0xFFFFFFu) != want;
        }
    }
    return diff;
}
static unsigned ev_present(struct dosvm *v, const ega_ref_frame *f, unsigned xs, unsigned ys)
{
    struct ciuki_rect d;
    memset(frame_buffer, 0xEE, sizeof(frame_buffer));
    v->video_presented = false;
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks, &d) == 1);
    return ev_frame_diff(f, xs, ys);
}
static void ev_random_planes(struct dosvm *v, uint32_t seed)
{
    ev_gr(v, 5, 0); ev_gr(v, 8, 0xFF); ev_gr(v, 1, 0); ev_gr(v, 3, 0);
    for (unsigned p = 0; p < 4; p++) {
        ev_sr(v, 2, 1u << p);
        for (unsigned a = 0; a < CVGA_PLANE_SIZE; a++) {
            seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
            ev_store(v, a, (uint8_t)(seed >> 9));
        }
    }
    ev_sr(v, 2, 15);
}

/* 1. A Duke Nukem II / Cosmo frame through the production window path. */
static void test_egavideo_window_frame(void)
{
    struct dosvm *v = create();
    int10(v, 0x000D, 0, 0, 0);
    ega_ref_mode0d(&evr);
    CHECK(!memcmp(v->vga.crtc, evr.cr, 25) && !memcmp(v->vga.dac, evr.dac, sizeof(evr.dac)));
    /* Tiles into video memory at 4000h, one plane at a time (UploadTileset). */
    for (unsigned p = 0; p < 4; p++) {
        ev_sr(v, 2, 1u << p);
        for (unsigned a = 0; a < 8 * 64; a++) ev_store(v, 0x4000 + a, (uint8_t)(a * 37u + p * 91u + (a >> 3)));
    }
    /* EGA_SETUP_LATCH_COPY, then 40 x 25 solid tiles into page 1 (A000:2000). */
    ev_sr(v, 2, 15); ev_gr(v, 5, 1);
    for (unsigned ty = 0; ty < 25; ty++) for (unsigned tx = 0; tx < 40; tx++)
        for (unsigned row = 0; row < 8; row++) {
            unsigned tile = (ty * 7 + tx * 3) & 63;
            (void)ev_load(v, 0x4000 + tile * 8 + row);
            ev_store(v, 0x2000 + (ty * 8 + row) * 40 + tx, 0);
        }
    /* Masked sprites: per plane, map mask and read map, AND mask / OR data. */
    ev_gr(v, 5, 0);
    for (unsigned p = 0; p < 4; p++) {
        ev_sr(v, 2, 1u << p); ev_gr(v, 4, p);
        for (unsigned y = 40; y < 72; y++) for (unsigned x = 10; x < 14; x++) {
            unsigned at = 0x2000 + y * 40 + x;
            uint8_t mask = (uint8_t)(0x81u >> ((x + y) & 3)), data = (uint8_t)((x * 11u + y * 5u + p) & ~mask);
            ev_store(v, at, (uint8_t)((ev_load(v, at) & mask) | data));
        }
    }
    /* The white flash: read mode 1 with Color Don't Care 0, OR function. */
    ev_sr(v, 2, 15); ev_gr(v, 7, 0); ev_gr(v, 5, 8); ev_gr(v, 3, 0x10);
    for (unsigned y = 80; y < 96; y++) for (unsigned x = 20; x < 23; x++) {
        unsigned at = 0x2000 + y * 40 + x;
        CHECK(ev_load(v, at) == 0xFF);
        ev_store(v, at, (uint8_t)(0xF0u >> (y & 3)));
    }
    ev_gr(v, 3, 0); ev_gr(v, 5, 0); ev_gr(v, 7, 15);
    /* Pixels in write mode 2 behind the bit mask (latch-loading read first). */
    ev_gr(v, 5, 2);
    for (unsigned i = 0; i < 160; i++) {
        unsigned x = (i * 13u) % 320, y = 100 + (i * 7u) % 60, at = 0x2000 + y * 40 + x / 8;
        ev_gr(v, 8, 0x80u >> (x & 7)); (void)ev_load(v, at); ev_store(v, at, (uint8_t)(i & 15));
    }
    /* Write mode 3 glyph rows over set/reset, then rotated AND/XOR stores. */
    ev_gr(v, 8, 0xFF); ev_gr(v, 5, 3); ev_gr(v, 0, 14);
    for (unsigned y = 170; y < 186; y++) for (unsigned x = 2; x < 30; x++) {
        unsigned at = 0x2000 + y * 40 + x;
        (void)ev_load(v, at); ev_store(v, at, (uint8_t)(0x3Cu << (y & 1)));
    }
    ev_gr(v, 5, 0); ev_gr(v, 1, 0x0F); ev_gr(v, 0, 9);
    for (unsigned x = 0; x < 40; x++) ev_store(v, 0x2000 + 190 * 40 + x, 0);
    ev_gr(v, 1, 0x05); ev_gr(v, 3, 0x0B);
    for (unsigned x = 0; x < 40; x++) { unsigned at = 0x2000 + 192 * 40 + x; (void)ev_load(v, at); ev_store(v, at, (uint8_t)(x * 29u)); }
    ev_gr(v, 1, 0); ev_gr(v, 3, 0x1A);
    for (unsigned x = 0; x < 40; x++) { unsigned at = 0x2000 + 194 * 40 + x; (void)ev_load(v, at); ev_store(v, at, (uint8_t)(x * 53u)); }
    ev_gr(v, 3, 0);
    /* Palette register by the BIOS (AX=1000h), one by the guest's ports, a
     * DAC entry by its ports; then the flip to page 1 (AH=05h). */
    int10(v, 0x1000, 0x3F03, 0, 0); evr.ar[3] = 0x3F;
    ev_ar(v, 5, 0x2A);
    port_out(v, 0x3C8, 1, 0x3F); port_out(v, 0x3C9, 1, 0x10); port_out(v, 0x3C9, 1, 0x20); port_out(v, 0x3C9, 1, 0x30);
    evr.dac[0x3F][0] = 0x10; evr.dac[0x3F][1] = 0x20; evr.dac[0x3F][2] = 0x30;
    int10(v, 0x0501, 0, 0, 0); evr.cr[12] = 0x20; evr.cr[13] = 0;
    ev_planes_same(v);
    ega_ref_frame f = ega_ref_live(&evr);
    unsigned diff = ev_present(v, &f, 2, 2);
    printf("fx-egavideo window frame: differing_pixels=%u\n", diff);
    CHECK(!diff);
    destroy(v, true); empty();
    puts("PASS fx-egavideo window: tiles uploaded per plane, write-mode-1 latch copies, masked sprites, read-mode-1 flash, write modes 2/3, set/reset, rotate/AND/XOR, palette and DAC, AH=05h flip; planes and the 640x480 window equal the reference");
}

/* 2. Keen's VW_SetScreen in the window: start during display, wait for the
 * vertical retrace (3DAh bit 3), pel pan inside it. The window shows what a
 * VGA latches: never the new start with the previous pel pan. A guest that
 * does not poll is drawn with the live registers. */
static void ev_wait(struct dosvm *v, unsigned bit, bool set)
{
    for (unsigned n = 0; n < 4000; n++) {
        if (((port_in(v, 0x3DA, 1) & bit) != 0) == set) return;
        if (n % 8 == 7) g_ticks++;
    }
    CHECK(!"Input Status 1 never changed");
}
static void test_egavideo_latch(void)
{
    struct dosvm *v = create();
    int10(v, 0x000D, 0, 0, 0);
    ega_ref_mode0d(&evr);
    ev_random_planes(v, 0x4B45454Eu);
    ev_cr(v, 0x13, 0x20);                     /* SCREENWIDTH 64 bytes: 512-dot rows */
    unsigned mismatched = 0, frames = 0;
    ega_ref_frame shown = ega_ref_live(&evr);
    for (unsigned k = 1; k <= 12; k++) {
        unsigned start = 0x0100 + k * 0x41, pel = (k * 3) & 7;
        ev_wait(v, 1, false);                 /* display enable */
        ev_cr(v, 0x0C, start >> 8); ev_cr(v, 0x0D, start & 255);
        if (k > 1) {                          /* the frame on screen is the latched one */
            unsigned diff = ev_present(v, &shown, 2, 2);
            mismatched += diff != 0; frames++;
            if (diff) printf("fx-egavideo latch: frame %u before the retrace differs (%u pixels)\n", k, diff);
        }
#ifndef EGAVIDEO_BASELINE
        uint32_t latches = v->video_latch_seq;
#endif
        ev_wait(v, 8, true);                  /* vertical retrace */
#ifndef EGAVIDEO_BASELINE
        CHECK(v->video_latch_seq != latches); /* the new start wakes the presenter */
#endif
        (void)port_in(v, 0x3DA, 1);           /* ATR_PELPAN or 20h, then the pel */
        port_out(v, 0x3C0, 1, 0x33); port_out(v, 0x3C0, 1, pel); evr.ar[19] = (uint8_t)pel;
        shown.start = start; shown.pel = pel; shown.byte_pan = 0;
        unsigned diff = ev_present(v, &shown, 2, 2);
        mismatched += diff != 0; frames++;
    }
    printf("fx-egavideo latch: frames=%u mismatched=%u\n", frames, mismatched);
    CHECK(!mismatched);
#ifndef EGAVIDEO_BASELINE
    /* A last flip after the final poll, then the guest goes idle: the frame
     * on screen stays the latched one while the latch is recent; once it
     * expires the presenter is woken (no further guest write would) and
     * draws the live start, as a VGA's next retrace shows it. */
    ev_cr(v, 0x0C, 0x07); ev_cr(v, 0x0D, 0x77);
    CHECK(!ev_present(v, &shown, 2, 2));
    CHECK(!dosvm_vga_latch_expired(v, g_ticks));
    g_ticks += 100;
    bool expired = dosvm_vga_latch_expired(v, g_ticks);
    printf("fx-egavideo latch: idle after the last flip, expired_wake=%u\n", expired);
    CHECK(expired);
    ega_ref_frame idle = ega_ref_live(&evr);
    CHECK(!ev_present(v, &idle, 2, 2));
    CHECK(!dosvm_vga_latch_expired(v, g_ticks));
#endif
    /* No polling for more than two refreshes: the live registers show. */
    g_ticks += 100;
    ev_cr(v, 0x0C, 0x12); ev_cr(v, 0x0D, 0x34); ev_ar(v, 0x13, 5);
    ega_ref_frame live = ega_ref_live(&evr);
    CHECK(!ev_present(v, &live, 2, 2));
    destroy(v, true); empty();
    puts("PASS fx-egavideo latch: Keen-style start/retrace/pel-pan frames show start and pan together as a VGA latches them; a last flip before the guest goes idle wakes the presenter when the latch expires; a guest that does not poll shows the live registers");
}

/* 3. The window keeps the physical raster's aspect and shows byte panning. */
static void test_egavideo_aspect(void)
{
    static const uint8_t cr0e[25] = {0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0x00, 0xC0, 0, 0, 0, 0, 0, 0,
                                     0x9C, 0x8E, 0x8F, 0x28, 0x00, 0x96, 0xB9, 0xE3, 0xFF};
    struct dosvm *v = create();
    /* Mode 0Eh, 640x200 double-scanned: 640x400 in the window. */
    int10(v, 0x000E, 0, 0, 0);
    ega_ref_mode0d(&evr); evr.sr[1] = 0x01; memcpy(evr.cr, cr0e, sizeof(cr0e));
    CHECK(!memcmp(v->vga.crtc, evr.cr, 25) && v->vga.seq[1] == evr.sr[1]);
    ev_random_planes(v, 0x0E0E0E0Eu);
    ega_ref_frame f = ega_ref_live(&evr);
    unsigned diff = ev_present(v, &f, 1, 2);
    printf("fx-egavideo aspect: mode 0Eh differing_pixels=%u\n", diff);
    CHECK(!diff);
    destroy(v, true); empty();
    puts("PASS fx-egavideo aspect: mode 0Eh 640x200 drawn 640x400, equal to the reference");
}
static void test_egavideo_bytepan(void)
{
    struct dosvm *v = create();
    /* Mode 0Dh with CR08 byte panning 2: the start moves by two bytes. */
    int10(v, 0x000D, 0, 0, 0);
    ega_ref_mode0d(&evr);
    ev_random_planes(v, 0x0D0D0D0Du);
    ev_cr(v, 0x08, 0x40); ev_ar(v, 0x13, 3);
    ega_ref_frame f = ega_ref_live(&evr);
    CHECK(f.byte_pan == 2);
    unsigned diff = ev_present(v, &f, 2, 2);
    printf("fx-egavideo bytepan: differing_pixels=%u\n", diff);
    CHECK(!diff);
    destroy(v, true); empty();
    puts("PASS fx-egavideo bytepan: CR08 byte panning shown (start + 2 bytes, pel 3), equal to the reference");
}
static void test_egavideo_text40(void)
{
    struct dosvm *v = create();
    /* 40-column text (mode 1, SR01 bit 3): 640x400, a blue screen with the
     * cursor off fills x 0..639, y 40..439. */
    int10(v, 0x0001, 0, 0, 0);
    int10(v, 0x0100, 0, 0x2000, 0);
    int10(v, 0x0600, 0x1F00, 0x0000, 0x1827);
    struct ciuki_rect d;
    memset(frame_buffer, 0xEE, sizeof(frame_buffer));
    v->video_presented = false;
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks, &d) == 1);
    unsigned wrong = 0;
    for (unsigned y = 0; y < DOSVM_VIDEO_HEIGHT; y++) for (unsigned x = 0; x < DOSVM_VIDEO_WIDTH; x++) {
        uint32_t got = ((const uint32_t *)(frame_buffer + y * DOSVM_VIDEO_WIDTH * 4))[x] & 0xFFFFFFu;
        wrong += got != (y >= 40 && y < 440 ? 0x0000AAu : 0);
    }
    printf("fx-egavideo text40: wrong_pixels=%u\n", wrong);
    CHECK(!wrong);
    destroy(v, true); empty();
    puts("PASS fx-egavideo text40: 40-column text drawn 640x400");
}

/* 4-5. Full screen: the services of a page flip and a palette register. */
static void ev_fullscreen(struct dosvm **out, struct dosvm_key *key, const char *name)
{
    window_fixtures();
    memset(fs_bitmap, 0xFF, sizeof(fs_bitmap));
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0, name, &w));
    *key = (struct dosvm_key){w.id, w.generation};
    struct dosvm *v = dosvm_lookup(*key);
    CHECK(v && dosvm_input_focus(*key, true));
    int10(v, 0x000D, 0, 0, 0); dosvm_vga_sync(v, true);
    v->fullscreen_parked = true;
    CHECK(!dosvm_fullscreen_enter(*key) && v->fullscreen && fullscreen_direct);
#ifndef EGAVIDEO_BASELINE
    /* The diagnostics record of the firmware's mode set, before the load. */
    CHECK(strstr(last_firmware_log, "fullscreen_firmware ") && strstr(last_firmware_log, " mode=13 "));
#endif
    egb_qemu = false; hardware = egb_bus;
    cvga_init(&fs_card);
    vga_hardware_load(&v->vga, &hardware);
    fullscreen_dirty = 0;
    for (unsigned i = 0xA0; i < 0xC0; i++) *window_pte(v, i << 12) &= ~DOSVM_PTE_DIRTY;
    egb_mode_bits();
    *out = v;
}
static void ev_fullscreen_end(struct dosvm_key key)
{
    struct ciuki_dosvm_command close = command_for(key.id, key.generation);
    CHECK(!finish_test_vm(&close, sizeof(close))); empty();
    g_current = &caller;
}
static void test_egavideo_service(void)
{
    struct dosvm *v; struct dosvm_key key;
    ev_fullscreen(&v, &key, "EGA services");
    static const uint8_t guest_latch[4] = {0x11, 0x22, 0x33, 0x44};
    unsigned flip_reads = 0, palette_reads = 0, latch_lost = 0;
    for (unsigned frame = 0; frame < 4; frame++) {
        unsigned page = (frame + 1) & 1;
        egb_guest_draw(v, page * 0x2000, 0x2000, (uint8_t)(frame + 1));
        memcpy(fs_card.latch, guest_latch, 4);          /* the guest's last read */
        egb_int10(v, "egavideo-flip", 0x0500 | page, 0, 0, 0);
        flip_reads += egb_reads;
        latch_lost += memcmp(fs_card.latch, guest_latch, 4) != 0;
        CHECK(fs_card.crtc[12] == (page ? 0x20 : 0) && fs_card.crtc[13] == 0);
        egb_kept(); egb_same_registers(v);
        memcpy(fs_card.latch, guest_latch, 4);
        egb_int10(v, "egavideo-palette", 0x1000, (unsigned)(frame + 1) << 8 | 3, 0, 0);
        palette_reads += egb_reads;
        latch_lost += memcmp(fs_card.latch, guest_latch, 4) != 0;
        CHECK(fs_card.attr[3] == frame + 1);
        egb_same_registers(v);
    }
    printf("fx-egavideo service: flips=4 flip_vram_reads=%u palette_vram_reads=%u guest_latches_lost=%u\n",
           flip_reads, palette_reads, latch_lost);
    CHECK(!flip_reads && !palette_reads && !latch_lost);
    /* The pages drawn stay recorded; a pixel (a memory service) reads them
     * once: guest pages 0-3 are plane pages 0-3, no B8000h alias pages. */
    uint32_t flags = irq_save(); uint32_t pages = collect_dirty(v, false); irq_restore(flags);
    CHECK((pages & 0xF) == 0xF);
    CHECK(dirty_planes(0x0000000Fu) == 0x000F && dirty_planes(0x01000000u) == 0x0101 && dirty_planes(0x00010000u) == 0x0001);
    egb_int10(v, "egavideo-pixel", 0x0C0E, 0, 17, 3);
    printf("fx-egavideo service: pixel vram_reads=%u\n", egb_reads);
    CHECK(egb_reads == 4u * 4u * 4096u + 1u);
    egb_same(v);
    /* Drawn after the pixel, flipped, then the return reads it back. */
    egb_guest_draw(v, 0x0000, 0x1000, 9);
    egb_int10(v, "egavideo-flip-0", 0x0500, 0, 0, 0);
    CHECK(!egb_reads);
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    CHECK(!memcmp(v->vga.plane, fs_card.plane, sizeof(fs_card.plane)));
    ev_fullscreen_end(key);
    puts("PASS fx-egavideo service: full-screen AH=05h and AX=1000h read no video memory and keep the guest's latches; drawn pages stay recorded, a memory service reads them once without aliases, the return captures the rest");
}
static void test_egavideo_dac(void)
{
    struct dosvm *v; struct dosvm_key key;
    ev_fullscreen(&v, &key, "EGA DAC");
    uint8_t blue[3]; memcpy(blue, v->vga.dac[9], 3);
    /* The guest fades entry 9 to white through its own ports (direct). */
    port_out(v, 0x3C8, 1, 9);
    for (unsigned k = 0; k < 3; k++) port_out(v, 0x3C9, 1, 0x3F);
    CHECK(fs_card.dac[9][0] == 0x3F && v->vga.dac[9][0] == blue[0]);
    /* ...then restores it with the BIOS (AX=1010h DH red, CH green, CL blue). */
    egb_int10(v, "egavideo-dac", 0x1010, 9, (unsigned)blue[1] << 8 | blue[2], (unsigned)blue[0] << 8);
    printf("fx-egavideo dac: entry9=%02x%02x%02x wanted=%02x%02x%02x vram_reads=%u\n",
           fs_card.dac[9][0], fs_card.dac[9][1], fs_card.dac[9][2], blue[0], blue[1], blue[2], egb_reads);
    CHECK(!memcmp(fs_card.dac[9], blue, 3) && !egb_reads);
    /* A block (AX=1012h, CX=3 from BX=20) after the guest's own loads. */
    uint8_t table[9];
    memcpy(table, v->vga.dac[20], 9);
    port_out(v, 0x3C8, 1, 20);
    for (unsigned k = 0; k < 9; k++) port_out(v, 0x3C9, 1, 0x3F - k);
    CHECK(!dosvm_write(v, 0x20000 + 0x300, table, sizeof(table)));
    egb_int10(v, "egavideo-dac-block", 0x1012, 20, 3, 0x300);
    CHECK(!memcmp(fs_card.dac[20], table, 9));
    egb_same_registers(v);
    CHECK(!dosvm_fullscreen_leave(key, false));
    ev_fullscreen_end(key);
    puts("PASS fx-egavideo dac: AX=1010h/1012h after the guest's own DAC loads reach the adapter (only the entries they set are read back)");
}

/* 6. SR01 bits 0 and 3 change only while SR00 holds the sequencer in reset. */
static unsigned ckb_violations;
static uint8_t ckb_in(void *a, uint16_t p) { return cvga_read_port(a, p, 0); }
static void ckb_out(void *a, uint16_t p, uint8_t b)
{
    cvga_state *c = a;
    if (p == 0x3C5 && c->seq_index == 1 && (c->seq[0] & 3) == 3 && ((b ^ c->seq[1]) & 0x09)) ckb_violations++;
    cvga_write_port(c, p, b);
}
static uint8_t ckb_read(void *a, unsigned o) { return cvga_read_vram(a, 0xA0000 + o); }
static void ckb_write(void *a, unsigned o, uint8_t b) { cvga_write_vram(a, 0xA0000 + o, b); }
static void test_egavideo_clock(void)
{
    static cvga_state model;
    struct vga_hardware_bus bus = {&fs_card, ckb_in, ckb_out, ckb_read, ckb_write, false};
    cvga_init(&fs_card); CHECK(cvga_set_bios_mode(&fs_card, 0x0D, 0));
    cvga_init(&model); CHECK(cvga_set_bios_mode(&model, 0x0D, 0));
    ckb_violations = 0;
    vga_hardware_load(&model, &bus);
    unsigned load = ckb_violations;
    vga_hardware_load_blanked(&model, &bus); vga_hardware_unblank(&model, &bus);
    unsigned blanked = ckb_violations - load;
    vga_hardware_read_registers(&model, &bus, false); vga_hardware_capture_planes(&model, &bus);
    unsigned planes = ckb_violations - load - blanked;
    printf("fx-egavideo clock: mode 0Dh load=%u load_blanked=%u capture_planes=%u\n", load, blanked, planes);
    CHECK(!ckb_violations && (fs_card.seq[1] & 0x09) == 0x09);
    puts("PASS fx-egavideo clock: transfers of a mode 0Dh state keep SR01 clock bits outside a synchronous reset");
}

/* 7. Round 2 (lead decision 2026-11-29, driver rule 1): the full-screen
 * entry keeps what the card's own BIOS mode set programmed and loads over
 * it only the registers the guest programmed. The card here is a panel
 * BIOS whose mode 0Dh differs from the IBM table in its horizontal and
 * vertical timing and clock select (values chosen to differ in every such
 * register; the trial's fullscreen_firmware record gives the Savage's), as
 * an S3 BIOS with flat-panel expansion may program it (S3 Savage/IX BIOS
 * mode set; X.Org savage_driver.c SavageModeInit only saves SR54h-5Bh).
 * The guest: Commander Keen's and Duke's register use (CR13 virtual width,
 * start address, line compare with CR07 bit 4 through a read-modify-write
 * under the CR11 protect bit, pel pan, an AX=1000h palette register, one
 * DAC entry, write mode, bit mask and map mask). */
static const uint8_t evf_panel_cr[][2] = {
    {0x00, 0x31}, {0x02, 0x29}, {0x03, 0x93}, {0x04, 0x2A}, {0x05, 0x8A}, {0x06, 0xC4},
    {0x07, 0x1E}, {0x10, 0x9A}, {0x11, 0x8C}, {0x15, 0x98}, {0x16, 0xBE},
};
static void evf_panel(uint16_t mode)
{
    if (mode != 0x0D) return;
    fs_card.misc = 0x6F;                       /* clock select 3: the chip's programmable clock */
    for (unsigned i = 0; i < ARRAY_SIZE(evf_panel_cr); i++) fs_card.crtc[evf_panel_cr[i][0]] = evf_panel_cr[i][1];
}
static uint8_t evf_crtc(unsigned i)
{
    for (unsigned k = 0; k < ARRAY_SIZE(evf_panel_cr); k++) if (evf_panel_cr[k][0] == i) return evf_panel_cr[k][1];
    return cvga_find_mode(0x0D)->crtc[i];
}
/* The adapter after an entry: panel timing kept, the guest's registers on
 * top. Returns the registers that differ from that expectation. */
static unsigned evf_adapter_wrong(bool guest)
{
    static uint8_t palette[768];
    const cvga_mode_params *m = cvga_find_mode(0x0D);
    unsigned count = cvbios_default_palette(m->palette, palette), wrong = 0;
    uint8_t cr[25];
    for (unsigned i = 0; i < 25; i++) cr[i] = evf_crtc(i);
    if (guest) {
        cr[7] = (uint8_t)((cr[7] & ~0x10u) | ((m->crtc[7] ^ 0x10u) & 0x10u));
        cr[0x0C] = 0x01; cr[0x0D] = 0x23; cr[0x13] = 0x2A; cr[0x18] = 0x90;
    }
    for (unsigned i = 0; i < 25; i++) wrong += fs_card.crtc[i] != cr[i];
    wrong += fs_card.misc != 0x6F;
    for (unsigned i = 0; i < 16; i++) wrong += fs_card.attr[i] != (guest && i == 3 ? 0x3A : m->attr[i]);
    wrong += fs_card.attr[0x13] != (guest ? 3 : m->attr[0x13]);
    wrong += fs_card.gc[8] != (guest ? 0x0F : m->gc[8]) || fs_card.gc[5] != (guest ? 0x01 : m->gc[5]);
    wrong += fs_card.seq[2] != (guest ? 0x0F : m->seq[1]);
    for (unsigned i = 0; i < 256; i++) {
        uint8_t want[3] = {0, 0, 0};
        if (guest && i == 5) { want[0] = 1; want[1] = 2; want[2] = 3; }
        else if (i < count) memcpy(want, &palette[i * 3], 3);
        wrong += memcmp(fs_card.dac[i], want, 3) != 0;
    }
    return wrong;
}
static void test_egavideo_firmware(void)
{
    window_fixtures();
    memset(fs_bitmap, 0xFF, sizeof(fs_bitmap));
    const cvga_mode_params *m = cvga_find_mode(0x0D);
    for (unsigned i = 0; i < ARRAY_SIZE(evf_panel_cr); i++) CHECK(m->crtc[evf_panel_cr[i][0]] != evf_panel_cr[i][1]);
    CHECK(m->misc != 0x6F && (m->crtc[0x11] & 0x80) && (evf_crtc(0x11) & 0x80));
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0, "EGA firmware", &w));
    struct dosvm_key key = {w.id, w.generation};
    struct dosvm *v = dosvm_lookup(key);
    CHECK(v && dosvm_input_focus(key, true));
    int10(v, 0x000D, 0, 0, 0); dosvm_vga_sync(v, true);
    ev_cr(v, 0x13, 0x2A); ev_cr(v, 0x0C, 0x01); ev_cr(v, 0x0D, 0x23); ev_cr(v, 0x18, 0x90);
    port_out(v, 0x3D4, 1, 7);
    uint8_t c7 = (uint8_t)port_in(v, 0x3D5, 1);
    port_out(v, 0x3D5, 1, c7 ^ 0x10);          /* protected: only bit 4 is stored */
    CHECK(v->vga.crtc[7] == (m->crtc[7] ^ 0x10));
    ev_ar(v, 0x13, 3);
    int10(v, 0x1000, 0x3A03, 0, 0);            /* palette register 3 = 3Ah */
    port_out(v, 0x3C8, 1, 5); port_out(v, 0x3C9, 1, 1); port_out(v, 0x3C9, 1, 2); port_out(v, 0x3C9, 1, 3);
    ev_gr(v, 8, 0x0F); ev_gr(v, 5, 0x01); ev_sr(v, 2, 0x0F);
    dosvm_vga_sync(v, true);
    fs_firmware_panel = evf_panel;
    v->fullscreen_parked = true;
    unsigned sets = fs_firmware_sets;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && fullscreen_direct && fs_firmware_sets == sets + 1);
    unsigned wrong = evf_adapter_wrong(true), timing = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(evf_panel_cr); i++)
        timing += fs_card.crtc[evf_panel_cr[i][0]] == evf_panel_cr[i][1] || evf_panel_cr[i][0] == 7;
    printf("fx-egavideo firmware: entry panel_timing_kept=%u/%u misc=%02x wrong_registers=%u\n",
           timing, (unsigned)ARRAY_SIZE(evf_panel_cr), fs_card.misc, wrong);
    CHECK(!wrong && timing == ARRAY_SIZE(evf_panel_cr));
    CHECK(!vga_hardware_verify(&v->vga, &hardware));   /* the model is the adapter's state */
#ifndef EGAVIDEO_BASELINE
    printf("fx-egavideo firmware: %s\n", strstr(last_firmware_guest_log, "fullscreen_firmware_guest"));
    CHECK(strstr(last_firmware_guest_log, " mode=13 g_misc=00 g_sr=04 g_gr=120 g_cr=1083080 g_ar=080008 g_dac=1 loaded_cr=1083080 adopt=1 provider=firmware"));
#endif
    /* Alt+Enter to the window and back: the window draws the captured
     * panel state; the next entry gives the same adapter. */
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    cvga_geometry g; CHECK(cvga_get_geometry(&v->vga, &g) && g.width == 320 && g.height == 200);
    CHECK(v->vga.crtc[0] == 0x31 && v->vga.crtc[0x13] == 0x2A);
    v->fullscreen_parked = true;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen);
    wrong = evf_adapter_wrong(true);
    printf("fx-egavideo firmware: re-entry wrong_registers=%u\n", wrong);
    CHECK(!wrong);
    /* A mode set in full screen: the guest's programming starts over, the
     * adapter is the BIOS's mode 0Dh alone. */
    egb_int10(v, "egavideo-firmware-mode", 0x000D, 0, 0, 0);
    CHECK(v->fullscreen);
    wrong = evf_adapter_wrong(false);
    printf("fx-egavideo firmware: mode set in full screen wrong_registers=%u\n", wrong);
    CHECK(!wrong);
#ifndef EGAVIDEO_BASELINE
    CHECK(strstr(last_firmware_guest_log, " g_misc=00 g_sr=00 g_gr=000 g_cr=0000000 g_ar=000000 g_dac=0 loaded_cr=0000000 adopt=1 provider=firmware"));
#endif
    CHECK(!dosvm_fullscreen_leave(key, false));
    fs_firmware_panel = 0;
    ev_fullscreen_end(key);
    puts("PASS fx-egavideo firmware: full-screen entry keeps the card BIOS's mode 0Dh timing and clock (panel model) and loads only the guest's registers over it (CR07 bit 4 alone under the protect bit), again after Alt+Enter; a mode set starts over");
}

/* 8. Round 3 (lead decision 2026-11-29): text in full screen keeps the
 * card BIOS's nine-dot clock (IBM VGA mode 03h/01h parameter table: SR01h
 * 00h/08h, 720 dots for 80 columns), as the hardware and Windows 98 show
 * DOS text; the VM BIOS's eight-dot choice is a window presenter choice,
 * not the guest's programming. The window draws nine-dot text, which an
 * Alt+Enter return brings back, with eight dots per cell: the same cells
 * and pixels as eight-dot text, not a blank frame. This case is the
 * window; the full-screen entry, return and re-entry on the adapter models
 * are dosvm_fstext_test.inc test_fstext_nine (CIUKI_VM_FSTEXT=nine). */
static uint8_t evt_frame8[DOSVM_VIDEO_WIDTH * DOSVM_VIDEO_HEIGHT * 4];
static void evt_fill(struct dosvm *v, unsigned columns)
{
    for (unsigned n = 0; n < columns * 25; n++) {
        /* Every code, blink off (background 0-7), line graphics C0h-DFh
         * (whose ninth dot repeats the eighth with AR10h bit 2) on row 3. */
        uint8_t ch = (uint8_t)(n * 7 + n / columns), attr = (uint8_t)(((n / 3) & 7) << 4 | (1 + n % 15));
        if (n / columns == 3 && n % columns < 32) { ch = (uint8_t)(0xC0 + n % columns); attr = 0x1F; }
        hvg_store(v, 0x18000 + 2 * n, ch); hvg_store(v, 0x18000 + 2 * n + 1, attr);
    }
    dosvm_vga_sync(v, true);
}
/* The production window frame; returns its non-black pixels. */
static unsigned evt_present(struct dosvm *v)
{
    struct ciuki_rect d;
    memset(frame_buffer, 0xEE, sizeof(frame_buffer));
    v->video_presented = false;
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks, &d) == 1);
    unsigned lit = 0;
    for (unsigned i = 0; i < sizeof(frame_buffer); i += 4) lit += (frame_buffer[i] | frame_buffer[i + 1] | frame_buffer[i + 2]) != 0;
    return lit;
}
static unsigned evt_differs(void)
{
    unsigned diff = 0;
    for (unsigned i = 0; i < sizeof(frame_buffer); i += 4)
        diff += memcmp(frame_buffer + i, evt_frame8 + i, 3) != 0;
    return diff;
}
static void evt_dots(struct dosvm *v, bool nine)
{
    port_out(v, 0x3C4, 2, 0x0100);                               /* synchronous reset */
    port_out(v, 0x3C4, 2, (unsigned)((v->vga.seq[1] & ~1u) | (nine ? 0u : 1u)) << 8 | 1);
    port_out(v, 0x3C4, 2, 0x0300);
}
static unsigned evt_g_sr(void)
{
    const char *at = strstr(last_firmware_guest_log, " g_sr=");
    CHECK(at);
    return (unsigned)strtoul(at + 6, 0, 16);
}
/* The model's eight-dot rows against its own nine-dot rows with the ninth
 * dot of each cell (at (x + shift) % 9 == 8) taken out, for every pel pan. */
static unsigned evt_rows(struct dosvm *v)
{
    static uint8_t nine[1024], eight[1024], want[1024];
    unsigned bad = 0;
    cvga_geometry g;
    CHECK(cvga_get_geometry(&v->vga, &g) && g.text && g.char_width == 9);
    for (unsigned pel = 0; pel < 9; pel++) {
        v->vga.attr[0x13] = (uint8_t)pel;
        unsigned shift = pel == 8 ? 0 : pel + 1;
        for (unsigned y = 0; y < g.height; y += 7) {
            CHECK(cvga_render_row8(&v->vga, y, nine, sizeof(nine), 0) == g.width);
            CHECK(cvga_render_row8(&v->vga, y, eight, g.width / 9 * 8, CVGA_TEXT_8DOT) == g.width / 9 * 8);
            CHECK(!cvga_render_row8(&v->vga, y, eight, g.width / 9 * 8 - 1, CVGA_TEXT_8DOT));
            unsigned n = 0;
            for (unsigned x = 0; x < g.width; x++) if ((x + shift) % 9 != 8 && n < g.width / 9 * 8) want[n++] = nine[x];
            CHECK(n == g.width / 9 * 8);
            bad += memcmp(eight, want, n) != 0;
        }
    }
    v->vga.attr[0x13] = 8;
    return bad;
}
static void test_egavideo_text9(void)
{
    window_fixtures();
    memset(fs_bitmap, 0xFF, sizeof(fs_bitmap));
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0, "EGA text clock", &w));
    struct dosvm_key key = {w.id, w.generation};
    struct dosvm *v = dosvm_lookup(key);
    CHECK(v && dosvm_input_focus(key, true));
    /* The window: mode 03h with the VM BIOS's eight-dot clock. */
    int10(v, 0x0003, 0, 0, 0);
    int10(v, 0x0100, 0, 0x2000, 0);                               /* cursor off */
    evt_fill(v, 80);
    CHECK((v->vga.seq[1] & 1) && v->vga.attr[0x10] == 0x0C && v->vga.attr[0x13] == 8);
    unsigned lit = evt_present(v);
    memcpy(evt_frame8, frame_buffer, sizeof(evt_frame8));
    CHECK(lit > 100000);
    /* Nine dots, as a full-screen return brings them back (dosvm_fstext
     * nine) or a program selects them itself: the same picture. */
    evt_dots(v, true);
    cvga_geometry g;
    CHECK(cvga_get_geometry(&v->vga, &g) && g.text && g.width == 720 && g.height == 400);
    lit = evt_present(v);
    unsigned diff = evt_differs();
    printf("fx-egavideo text9: window 80 columns nine-dot lit=%u differing_pixels=%u\n", lit, diff);
    CHECK(lit > 100000 && !diff);
    unsigned rows = evt_rows(v);
    printf("fx-egavideo text9: nine-dot rows drawn with eight dots, pel pan 0-8: wrong_rows=%u\n", rows);
    CHECK(!rows);
    /* 40 columns (mode 01h, SR01h bit 3): 360 dots, 640x400 as eight-dot. */
    int10(v, 0x0001, 0, 0, 0);
    int10(v, 0x0100, 0, 0x2000, 0);
    evt_fill(v, 40);
    CHECK((v->vga.seq[1] & 9) == 9);
    lit = evt_present(v);
    memcpy(evt_frame8, frame_buffer, sizeof(evt_frame8));
    evt_dots(v, true);
    CHECK(cvga_get_geometry(&v->vga, &g) && g.width == 360);
    unsigned lit9 = evt_present(v); diff = evt_differs();
    printf("fx-egavideo text9: window 40 columns lit=%u nine-dot lit=%u differing_pixels=%u\n", lit, lit9, diff);
    CHECK(lit > 100000 && !diff);
    ev_fullscreen_end(key);
    puts("PASS fx-egavideo text9: the window draws nine-dot 80- and 40-column text as the eight-dot cells (720 and 360 dots, 640x400), every pel pan; full-screen round trips in fx-fstext nine");
}

static void test_egavideo(const char *only)
{
    bool all = !only || !strcmp(only, "1") || !strcmp(only, "all");
    if (all || !strcmp(only, "window")) test_egavideo_window_frame();
    if (all || !strcmp(only, "aspect")) test_egavideo_aspect();
    if (all || !strcmp(only, "bytepan")) test_egavideo_bytepan();
    if (all || !strcmp(only, "text40")) test_egavideo_text40();
    if (all || !strcmp(only, "latch")) test_egavideo_latch();
    if (all || !strcmp(only, "service")) test_egavideo_service();
    if (all || !strcmp(only, "dac")) test_egavideo_dac();
    if (all || !strcmp(only, "clock")) test_egavideo_clock();
    if (all || !strcmp(only, "firmware")) test_egavideo_firmware();
    if (all || !strcmp(only, "text9")) test_egavideo_text9();
}
