/* fx-egavideo: the software VGA model (src/kernel/vm/virtual_vga.c) against
 * the independent EGA/VGA reference (ega_reference.h) for the 16-colour
 * planar class of BIOS mode 0Dh: every write mode with set/reset, enable
 * set/reset, data rotate, function select and bit mask under random map
 * masks; both read modes with colour compare and colour don't care; the
 * exactness of the direct-plane fast paths; and the scanout with CRTC start
 * address, offset, pel and byte panning, line compare (split screen) with
 * and without pixel panning mode, colour plane enable, palette, P5/P4
 * select, colour select and DAC mask, live and through a CRTC latch.
 * Deterministic (xorshift seed), bounded (fixed iteration counts), no
 * output beyond one line per section and the first mismatch.
 * Built with -DEGA_BASELINE against the sources before fx-egavideo, the
 * latch section (new API) is left out.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "virtual_vga.h"
#include "ega_reference.h"
#include <stdio.h>
#include <stdlib.h>

static cvga_state model;
static ega_ref ref;
static unsigned checks;
static uint32_t seed = 0x2026112Fu;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static void fail(const char *what, unsigned line, unsigned a, unsigned b)
{
    fprintf(stderr, "FAIL line %u: %s (model %u, reference %u)\n", line, what, a, b);
    exit(1);
}
#define SAME(a, b, what) do { ++checks; if ((unsigned)(a) != (unsigned)(b)) fail(what, __LINE__, (unsigned)(a), (unsigned)(b)); } while (0)

static void out(unsigned port, unsigned value) { cvga_write_port(&model, (uint16_t)port, (uint8_t)value); }
static void sr(unsigned i, unsigned value) { out(0x3C4, i); out(0x3C5, value); ref.sr[i] = (uint8_t)value; }
static void gr(unsigned i, unsigned value)
{
    static const uint8_t mask[9] = {15, 15, 15, 31, 3, 0x7B, 15, 15, 255};
    out(0x3CE, i); out(0x3CF, value); ref.gr[i] = (uint8_t)(value & mask[i]);
}
static void cr(unsigned i, unsigned value) { out(0x3D4, i); out(0x3D5, value); ref.cr[i] = (uint8_t)value; }
static void ar(unsigned i, unsigned value)
{
    (void)cvga_read_port(&model, 0x3DA, 0);
    out(0x3C0, i); out(0x3C0, value); out(0x3C0, 0x20);
    if (i < 16) value &= 63;
    else if (i == 16) value &= 0xEF;
    else if (i == 18) value &= 63;
    else if (i >= 19) value &= 15;
    ref.ar[i] = (uint8_t)value;
}
static void start_mode0d(void)
{
    cvga_init(&model);
    if (!cvga_set_bios_mode(&model, 0x0D, 0)) fail("mode 0Dh", __LINE__, 0, 1);
    ega_ref_mode0d(&ref);
    /* The synthetic BIOS loads the DAC; the model's device starts zero. */
    for (unsigned i = 0; i < 256; i++) {
        out(0x3C8, i);
        for (unsigned k = 0; k < 3; k++) out(0x3C9, ref.dac[i][k]);
    }
    SAME(memcmp(model.seq, ref.sr, 5), 0, "mode 0Dh sequencer");
    SAME(memcmp(model.gc, ref.gr, 9), 0, "mode 0Dh graphics controller");
    SAME(memcmp(model.crtc, ref.cr, 25), 0, "mode 0Dh CRTC");
    SAME(memcmp(model.attr, ref.ar, 21), 0, "mode 0Dh attribute controller");
}
static void same_memory(const char *what)
{
    for (unsigned p = 0; p < 4; p++) {
        for (unsigned a = 0; a < 65536; a++)
            if (model.plane[p][a] != ref.plane[p][a]) {
                fprintf(stderr, "FAIL %s: plane %u offset %04x model %02x reference %02x\n",
                        what, p, a, model.plane[p][a], ref.plane[p][a]);
                exit(1);
            }
        SAME(model.latch[p], ref.latch[p], what);
    }
}

/* 1. The write and read pipeline under random register states. */
static void test_pipeline(void)
{
    start_mode0d();
    for (unsigned round = 0; round < 4000; round++) {
        unsigned which = rnd() % 10;
        if (which == 0) sr(2, rnd() & 15);
        else if (which == 1) gr(0, rnd() & 15);
        else if (which == 2) gr(1, rnd() & 15);
        else if (which == 3) gr(2, rnd() & 15);
        else if (which == 4) gr(3, rnd() & 31);
        else if (which == 5) gr(4, rnd() & 3);
        else if (which == 6) gr(5, (rnd() & 3) | ((rnd() & 1) << 3));
        else if (which == 7) gr(7, rnd() & 15);
        else gr(8, rnd() & 255);
        for (unsigned n = 0; n < 24; n++) {
            unsigned at = rnd() & 0xFFFF;
            if (rnd() & 1) {
                uint8_t value = (uint8_t)rnd();
                cvga_write_vram(&model, 0xA0000 + at, value);
                ega_ref_write(&ref, at, value);
            } else {
                SAME(cvga_read_vram(&model, 0xA0000 + at), ega_ref_read(&ref, at), "read result");
            }
        }
        if (!(round % 500)) same_memory("pipeline");
    }
    same_memory("pipeline end");
    printf("PASS ega-reference pipeline: write modes 0-3, set/reset, rotate, function, bit mask, map mask, read modes 0-1 (checks=%u)\n", checks);
}

/* 2. A direct-plane window is a plain store into that plane, a direct read
 * window returns read map select's plane: whatever the latches hold. */
static void test_direct_paths(void)
{
    unsigned direct = 0, reads = 0;
    start_mode0d();
    for (unsigned round = 0; round < 20000; round++) {
        sr(2, rnd() % 3 ? 1u << (rnd() & 3) : rnd() & 15);
        gr(0, rnd() % 3 ? 0 : rnd() & 15); gr(1, rnd() % 3 ? 0 : rnd() & 15);
        gr(3, rnd() % 3 ? 0 : rnd() & 31); gr(4, rnd() & 3);
        gr(5, rnd() % 2 ? 0 : (rnd() & 3) | ((rnd() & 1) << 3));
        gr(8, rnd() % 3 ? 0xFF : rnd() & 255);
        for (unsigned p = 0; p < 4; p++) ref.latch[p] = (uint8_t)rnd();
        unsigned at = rnd() & 0xFFFF;
        int plane = cvga_direct_plane(&model);
        if (plane >= 0) {
            uint8_t before[4], value = (uint8_t)rnd();
            for (unsigned p = 0; p < 4; p++) before[p] = ref.plane[p][at];
            ega_ref_write(&ref, at, value);
            for (unsigned p = 0; p < 4; p++)
                SAME(ref.plane[p][at], (int)p == plane ? value : before[p], "direct-plane store");
            direct++;
        }
        plane = cvga_direct_read_plane(&model);
        if (plane >= 0) {
            SAME(ega_ref_read(&ref, at), ref.plane[plane][at], "direct read plane");
            /* The next store must not depend on the latches it skipped. */
            uint8_t value = (uint8_t)rnd(), stored[4];
            for (unsigned p = 0; p < 4; p++) ref.latch[p] = 0;
            ega_ref_write(&ref, at, value);
            for (unsigned p = 0; p < 4; p++) stored[p] = ref.plane[p][at];
            for (unsigned p = 0; p < 4; p++) ref.latch[p] = 0xFF;
            ega_ref_write(&ref, at, value);
            for (unsigned p = 0; p < 4; p++) SAME(ref.plane[p][at], stored[p], "latch-independent store");
            reads++;
        }
    }
    if (!direct || !reads) fail("fast paths exercised", __LINE__, direct, reads);
    printf("PASS ega-reference fast paths: %u direct-plane stores and %u direct reads exact (checks=%u)\n", direct, reads, checks);
}

/* 3. Scanout: every geometry row equals the reference's physical line. */
static void compare_frame(const char *what, const ega_ref_frame *frame, const void *latch)
{
    cvga_geometry g;
    uint8_t row[1024], expected[1024];
    if (!cvga_get_geometry(&model, &g)) fail(what, __LINE__, 0, 1);
    SAME(g.width, ega_ref_width(&ref), what);
    SAME(g.height * g.scan_repeat, ega_ref_lines(&ref), what);
    for (unsigned y = 0; y < g.height; y++) {
        unsigned n;
#ifdef EGA_BASELINE
        (void)latch;
        n = cvga_render_row8(&model, y, row, sizeof(row), 0);
#else
        n = cvga_render_row8_at(&model, latch, y, row, sizeof(row), 0);
#endif
        SAME(n, g.width, what);
        ega_ref_scanline(&ref, frame, y * g.scan_repeat, expected);
        for (unsigned x = 0; x < g.width; x++)
            if (row[x] != expected[x]) {
                fprintf(stderr, "FAIL %s: row %u dot %u model %02x reference %02x\n", what, y, x, row[x], expected[x]);
                exit(1);
            }
        checks++;
    }
}
static void fill_planes(void)
{
    sr(2, 15); gr(1, 0); gr(3, 0); gr(5, 0); gr(8, 0xFF);
    for (unsigned p = 0; p < 4; p++) {
        sr(2, 1u << p);
        for (unsigned a = 0; a < 65536; a++) {
            uint8_t value = (uint8_t)(rnd() >> 7);
            cvga_write_vram(&model, 0xA0000 + a, value);
            ega_ref_write(&ref, a, value);
        }
    }
    sr(2, 15);
}
static void test_scanout(void)
{
    start_mode0d();
    fill_planes();
    ega_ref_frame f = ega_ref_live(&ref);
    compare_frame("mode 0Dh scanout", &f, 0);
    for (unsigned round = 0; round < 200; round++) {
        unsigned start = rnd() & 0xFFFF, compare = rnd() % 3 ? 0x3FF : rnd() % 400;
        cr(12, start >> 8); cr(13, start & 255);
        cr(19, round % 4 ? 0x14 : (rnd() & 63) | 16);  /* Keen-style wide rows too */
        cr(8, round % 5 ? 0 : (rnd() & 3) << 5);         /* byte panning */
        cr(24, compare & 255);
        cr(7, (ref.cr[7] & ~0x10u) | ((compare >> 4) & 0x10));
        cr(9, (ref.cr[9] & ~0x40u) | ((compare >> 3) & 0x40));
        ar(19, rnd() & 7);
        ar(16, (round & 1 ? 0x01 : 0x21) | (round % 7 ? 0 : 0x80));
        ar(18, round % 3 ? 15 : rnd() & 15);
        ar(20, rnd() & 15);
        if (!(round % 6)) for (unsigned i = 0; i < 16; i++) ar(i, rnd() & 63);
        out(0x3C6, round % 9 ? 0xFF : rnd() & 255); ref.dac_mask = model.dac_mask;
        f = ega_ref_live(&ref);
        compare_frame("scanout round", &f, 0);
    }
    printf("PASS ega-reference scanout: start, offset, pel and byte pan, split with and without pixel panning mode, plane enable, palette, P5/P4, colour select, DAC mask (checks=%u)\n", checks);
}

#ifndef EGA_BASELINE
/* 4. Rendering through a CRTC latch shows the latched start and pans, not
 * the live registers (Keen's start written before the retrace, pan inside). */
static void test_latch(void)
{
    start_mode0d();
    fill_planes();
    cr(19, 0x20);                                         /* 512-dot rows */
    for (unsigned round = 0; round < 64; round++) {
        cvga_latch latch = {(uint16_t)(rnd() & 0x3FFF), (uint8_t)(rnd() & 7), (uint8_t)(rnd() & 3)};
        cr(12, rnd() & 255); cr(13, rnd() & 255); ar(19, rnd() & 7); cr(8, (rnd() & 3) << 5);
        ega_ref_frame f = {latch.start, latch.pel_pan, latch.byte_pan};
        compare_frame("latched scanout", &f, &latch);
        cvga_latch live;
        cvga_scan_latch(&model, &live);
        f = ega_ref_live(&ref);
        SAME(live.start, f.start, "live latch start");
        SAME(live.pel_pan, f.pel, "live latch pel");
        SAME(live.byte_pan, f.byte_pan, "live latch byte pan");
        compare_frame("live scanout", &f, &live);
    }
    printf("PASS ega-reference latch: scanout and damage rows use the latched start, byte pan and pel pan (checks=%u)\n", checks);
}
#endif

int main(void)
{
    test_pipeline();
    test_direct_paths();
    test_scanout();
#ifndef EGA_BASELINE
    test_latch();
#endif
    printf("ega-reference checks=%u PASS\n", checks);
    return 0;
}
