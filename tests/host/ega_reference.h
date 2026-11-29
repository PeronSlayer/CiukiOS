/* fx-egavideo: an independent reference for the EGA/VGA 16-colour planar
 * pipeline, written from the IBM VGA/XGA Technical Reference (May 1992,
 * https://bitsavers.trailing-edge.com/pdf/ibm/pc/cards/IBM_VGA_XGA_Technical_Reference_Manual_May92.pdf):
 * Sequencer Map Mask 2-53, Memory Mode 2-54, Graphics Controller Set/Reset,
 * Enable Set/Reset, Color Compare, Data Rotate/Function Select, Read Map
 * Select, Graphics Mode (write modes 0-3, read modes 0-1), Color Don't Care
 * and Bit Mask 2-79..2-88, CRTC Start Address, Offset, Preset Row Scan,
 * Maximum Scan Line and Line Compare 2-66..2-77, Attribute Controller
 * palette, Mode Control (P5/P4 select, pixel panning mode), Color Plane
 * Enable, Horizontal PEL Panning and Color Select 2-89..2-95, DAC 2-102.
 * Cross-checked with DOSBox Staging v0.82.2 src/hardware/vga_memory.cpp
 * (ModeOperation, RasterOp, VGA_UnchainedRead_Handler) and vga_draw.cpp
 * (VGA_DisplayStartLatch/VGA_PanningLatch, VGA_ProcessSplit, bytes_skip).
 * It shares no code with src/kernel/vm/virtual_vga.c: only planar
 * sequential addressing (SR04 06h, GR06 map 1), byte-mode CRTC (CR17 bit 6
 * set, CR14 bit 6 clear) and GR05 shift mode 0 are modelled.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_EGA_REFERENCE_H
#define CIUKI_EGA_REFERENCE_H
#include <stdint.h>
#include <string.h>

typedef struct ega_ref {
    uint8_t plane[4][65536];
    uint8_t latch[4];
    uint8_t sr[5], gr[9], cr[25], ar[21];
    uint8_t dac[256][3], dac_mask;
} ega_ref;

/* BIOS mode 0Dh (IBM parameter table) and the 200-line EGA-compatible DAC:
 * index bits 0-2 blue/green/red at 2/3 intensity, bit 4 adds 1/3 to all
 * three (bits 3 and 5 unused); colour 6 is brown (green 1/3). */
static inline void ega_ref_mode0d(ega_ref *r)
{
    static const uint8_t sr[5] = {0x03, 0x09, 0x0F, 0x00, 0x06};
    static const uint8_t gr[9] = {0, 0, 0, 0, 0, 0, 0x05, 0x0F, 0xFF};
    static const uint8_t cr[25] = {0x2D, 0x27, 0x28, 0x90, 0x2B, 0x80, 0xBF, 0x1F, 0x00, 0xC0, 0, 0, 0, 0, 0, 0,
                                   0x9C, 0x8E, 0x8F, 0x14, 0x00, 0x96, 0xB9, 0xE3, 0xFF};
    static const uint8_t ar[21] = {0, 1, 2, 3, 4, 5, 6, 7, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                                   0x01, 0x00, 0x0F, 0x00, 0x00};
    memset(r, 0, sizeof(*r));
    memcpy(r->sr, sr, sizeof(sr)); memcpy(r->gr, gr, sizeof(gr));
    memcpy(r->cr, cr, sizeof(cr)); memcpy(r->ar, ar, sizeof(ar));
    for (unsigned i = 0; i < 64; i++) {
        unsigned b = i & 1, g = (i >> 1) & 1, rd = (i >> 2) & 1, in = (i >> 4) & 1;
        r->dac[i][0] = (uint8_t)(rd * 42 + in * 21);
        r->dac[i][1] = (uint8_t)((g * 42 + in * 21) - ((i & 0x17) == 6 ? 21 : 0));
        r->dac[i][2] = (uint8_t)(b * 42 + in * 21);
    }
    r->dac_mask = 0xFF;
}

static inline uint8_t ega_ref_ror(uint8_t v, unsigned n)
{
    n &= 7;
    return n ? (uint8_t)((v >> n) | (v << (8 - n))) : v;
}

/* A CPU write to plane offset `at` (2-79..2-88). */
static inline void ega_ref_write(ega_ref *r, unsigned at, uint8_t cpu)
{
    unsigned mode = r->gr[5] & 3, function = (r->gr[3] >> 3) & 3, rotate = r->gr[3] & 7;
    at &= 0xFFFF;
    for (unsigned p = 0; p < 4; p++) {
        if (!(r->sr[2] & (1u << p))) continue;
        uint8_t data, mask = r->gr[8], bit = (uint8_t)(1u << p);
        if (mode == 1) { r->plane[p][at] = r->latch[p]; continue; }
        if (mode == 0) data = (r->gr[1] & bit) ? ((r->gr[0] & bit) ? 0xFF : 0) : ega_ref_ror(cpu, rotate);
        else if (mode == 2) data = (cpu & bit) ? 0xFF : 0;
        else { data = (r->gr[0] & bit) ? 0xFF : 0; mask &= ega_ref_ror(cpu, rotate); }
        if (function == 1) data &= r->latch[p];
        else if (function == 2) data |= r->latch[p];
        else if (function == 3) data ^= r->latch[p];
        r->plane[p][at] = (uint8_t)((data & mask) | (r->latch[p] & (uint8_t)~mask));
    }
}

/* A CPU read: every read loads the four latches; read mode 0 returns the
 * selected map, read mode 1 the colour compare (a map whose Color Don't
 * Care bit is 0 takes no part). */
static inline uint8_t ega_ref_read(ega_ref *r, unsigned at)
{
    at &= 0xFFFF;
    for (unsigned p = 0; p < 4; p++) r->latch[p] = r->plane[p][at];
    if (!(r->gr[5] & 8)) return r->latch[r->gr[4] & 3];
    uint8_t differ = 0;
    for (unsigned p = 0; p < 4; p++)
        if (r->gr[7] & (1u << p)) differ |= (uint8_t)(r->latch[p] ^ ((r->gr[2] & (1u << p)) ? 0xFF : 0));
    return (uint8_t)~differ;
}

/* The scanout values one frame uses (a CRTC latch). */
typedef struct ega_ref_frame { unsigned start, pel, byte_pan; } ega_ref_frame;
static inline ega_ref_frame ega_ref_live(const ega_ref *r)
{
    ega_ref_frame f = {((unsigned)r->cr[12] << 8) | r->cr[13], r->ar[19] & 15u, (r->cr[8] >> 5) & 3u};
    return f;
}
static inline unsigned ega_ref_width(const ega_ref *r) { return ((unsigned)r->cr[1] + 1) * 8; }
static inline unsigned ega_ref_lines(const ega_ref *r)
{
    return (r->cr[18] | ((unsigned)(r->cr[7] & 2) << 7) | ((unsigned)(r->cr[7] & 64) << 3)) + 1;
}
/* The DAC index of each dot of physical scanline `line`, walking the CRTC
 * counters from the top of the frame: every scanline repeated when double
 * scanning (CR09 bit 7), the row address advancing by 2 x Offset after
 * each character row of Maximum Scan Line + 1 lines, the Preset Row Scan
 * starting the first row, the Line Compare restarting at address 0 after
 * scanline `compare` (pel and byte pan dropped with Pixel Panning Mode). */
static inline void ega_ref_scanline(const ega_ref *r, const ega_ref_frame *f, unsigned line, uint8_t *out)
{
    unsigned compare = r->cr[24] | ((unsigned)(r->cr[7] & 16) << 4) | ((unsigned)(r->cr[9] & 64) << 3);
    unsigned height = (r->cr[9] & 31u) + 1, repeat = (r->cr[9] & 128) ? 2 : 1;
    unsigned address = f->start + f->byte_pan, scan = r->cr[8] & 31u, pan = f->pel & 7, sub = 0;
    for (unsigned y = 0; y < line; y++) {
        if (y == compare) {
            address = (r->ar[16] & 32) ? 0 : f->byte_pan;
            if (r->ar[16] & 32) pan = 0;
            scan = 0; sub = 0;
            continue;
        }
        if (++sub < repeat) continue;
        sub = 0;
        if (scan == height - 1) { scan = 0; address += 2u * r->cr[19]; }
        else scan++;
    }
    for (unsigned x = 0, width = ega_ref_width(r); x < width; x++) {
        unsigned at = (address + (x + pan) / 8) & 0xFFFF, bit = 7 - ((x + pan) & 7), colour = 0;
        for (unsigned p = 0; p < 4; p++) colour |= ((r->plane[p][at] >> bit) & 1u) << p;
        unsigned index = r->ar[colour & r->ar[18] & 15];
        if (r->ar[16] & 0x80) index = (index & 0x0F) | ((r->ar[20] & 3u) << 4);
        index |= (r->ar[20] & 0x0Cu) << 4;
        out[x] = (uint8_t)(index & r->dac_mask);
    }
}
static inline uint32_t ega_ref_rgb(const ega_ref *r, uint8_t index)
{
    const uint8_t *c = r->dac[index];
    return ((uint32_t)((c[0] << 2) | (c[0] >> 4)) << 16) | ((uint32_t)((c[1] << 2) | (c[1] >> 4)) << 8) |
           (uint32_t)((c[2] << 2) | (c[2] >> 4));
}
#endif
