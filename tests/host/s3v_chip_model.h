/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 22 (lead decision 1): a register-level, DMA-executing model of the S3 ViRGE (5631) engine, written from
 * the S3 ViRGE databook DB019-B (Aug 1996, SHA-256 d9caf3430ced5db7b7985b5ef3bc4a283c457c75f78026887e06e47d151cd602;
 * 15.4.3 3D line, 15.4.4 2D (BitBLT 15.4.4.1, Rectangle Fill 15.4.4.2), 15.4.5.2 Gouraud triangle, 15.6 command DMA,
 * 19.4 register map) and from what the ORIGINAL s3v_dma.c (third_party/historical-dri1-drm/s3v) does to the chip.
 * It is independent of the kernel's verifier (it reads no verifier table): a verifier hole shows here as a write outside the
 * plane a stream was pinned to, an undecodable packet or a protocol violation.
 *
 * What it models (every register the original module touches, through the owner's MMIO door only):
 *   0x8504 SUBSYSTEM STATUS (bits 12-8 free FIFO slots, bit 13 engine idle), 0x8588 video DMA, 0x850C advanced function
 *   control (bit 1 resets the engine; bit 9 reads 1 when the command FIFO is empty), 0x8590 command DMA base (bus address of
 *   the buffer | size code 2 = 64 KiB), 0x8594 write pointer (bits 15-2 dword offset, bit 16 UPDATE starts the transfer),
 *   0x8598 read pointer, 0x859C enable; VGA CR66 bit 1 (the reset pulse of s3v_do_reset).
 * Command DMA (15.6; the emitter is Mesa 6.5.3 DMAOUT_CHECK): a header dword (register dword index in bits 29-16, bits 31-30
 * zero, register count in bits 15-0) and that many data dwords written to successive registers. A DMA transfer is fetched
 * from system memory (the pool's bus addresses) when the engine gets to it, NOT when the write pointer is written: a buffer
 * the kernel recycled or rewrote before then shows as wrong pixels. The engine is busy for `latency` polls after a start.
 * Execution (autoexecute AE, bit 0 of CMD_SET, on the last register of a packet): 2D Rectangle Fill and BitBLT at 0xa50c
 * (RDEST_XY), the Gouraud colour triangle (3D COMMAND 0000, Z buffering off) at 0xb57c (3YCNT) and the colour 3D line
 * (3D COMMAND 1000) at 0xb17c; Z-buffered, textured and every other command only counts in `unmodelled` (a scenario that
 * draws with them says so; a textured triangle packet ends at the same 0xb57c, and its CMD_SET refuses it here). Pixels are 16 bits (DEST FORMAT 001), 5:5:5; edges follow the integer interior sample rule
 * documented in gpuhist_s3v_model.h (left inclusive, right exclusive), which is not a claim about exact chip subpixels.
 * Every write must land inside VRAM; the first violation is kept in `error` (never a silent clamp). */
#ifndef CIUKI_S3V_CHIP_MODEL_H
#define CIUKI_S3V_CHIP_MODEL_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define CHIP_VRAM 0x400000u
#define CHIP_REGS 0x10000u
#define CHIP_RUNS 64u

struct chip_run { uint32_t bus; const uint8_t *ptr; uint32_t bytes; };
struct chip {
    uint8_t vram[CHIP_VRAM];
    uint32_t reg[CHIP_REGS / 4];            /* the 2D/3D register file the packets write (0xa4d4..0xb57c) */
    uint32_t base, wp, rp, enable, fifo;    /* command DMA, as the module programs it */
    uint32_t pending_bus, pending_from, pending_to;
    bool pending;                            /* a transfer started, not yet fetched */
    unsigned busy;                           /* polls left before the engine is idle */
    unsigned latency;                        /* polls a started transfer keeps the engine busy (0: none) */
    bool stuck;                              /* fault injection: the engine never completes */
    uint8_t cr_index, cr66;
    struct chip_run run[CHIP_RUNS];
    /* evidence */
    unsigned starts, dwords, packets, resets, fills, blits, triangles, lines, unmodelled, polls, state_words;
    uint64_t pixels;                         /* pixels written by the drawing commands */
    const char *error;                       /* the first protocol violation, kept */
};

static void chip_fail(struct chip *c, const char *why) { if (!c->error) c->error = why; }

static void chip_run_add(struct chip *c, uint32_t bus, const void *ptr, uint32_t bytes)
{
    for (unsigned i = 0; i < CHIP_RUNS; ++i) if (!c->run[i].ptr) { c->run[i] = (struct chip_run){bus, ptr, bytes}; return; }
    chip_fail(c, "run table full");
}
static void chip_run_remove(struct chip *c, const void *ptr)
{
    for (unsigned i = 0; i < CHIP_RUNS; ++i) if (c->run[i].ptr == ptr) { c->run[i] = (struct chip_run){0}; return; }
}
/* the host address of `bytes` of system memory at bus address `bus`, NULL when no DMA run holds them all */
static const uint8_t *chip_bus(struct chip *c, uint32_t bus, uint32_t bytes)
{
    for (unsigned i = 0; i < CHIP_RUNS; ++i)
        if (c->run[i].ptr && bus >= c->run[i].bus && (uint64_t)bus - c->run[i].bus + bytes <= c->run[i].bytes)
            return c->run[i].ptr + (bus - c->run[i].bus);
    return NULL;
}

/* ---- drawing -------------------------------------------------------------------------------------------------- */
static uint16_t *chip_pixel(struct chip *c, uint32_t base, uint32_t stride, int x, int y)
{
    int64_t a = (int64_t)base + (int64_t)y * stride + (int64_t)x * 2;
    if (x < 0 || y < 0 || a < 0 || a + 2 > (int64_t)CHIP_VRAM) { chip_fail(c, "pixel write outside VRAM"); return NULL; }
    ++c->pixels;
    return (uint16_t *)(c->vram + a);
}
static uint32_t chip_r(const struct chip *c, uint32_t reg) { return c->reg[reg >> 2]; }

/* 2D, DB019-B 15.4.4: registers 0xa4d4 SRC_BASE, 0xa4d8 DEST_BASE, 0xa4dc CLIP_L_R, 0xa4e0 CLIP_T_B, 0xa4e4 DEST_SRC_STR,
 * 0xa4f4 PAT_FG_CLR, 0xa500 CMD_SET, 0xa504 RWIDTH_HEIGHT (W-1 in 26-16, H in 10-0), 0xa508 RSRC_XY, 0xa50c RDEST_XY */
static void chip_2d(struct chip *c)
{
    uint32_t cmd = chip_r(c, 0xa500), wh = chip_r(c, 0xa504), sxy = chip_r(c, 0xa508), dxy = chip_r(c, 0xa50c);
    uint32_t dbase = chip_r(c, 0xa4d8), sbase = chip_r(c, 0xa4d4), str = chip_r(c, 0xa4e4);
    unsigned op = (cmd >> 27) & 15u, w = ((wh >> 16) & 0x7ffu) + 1u, h = wh & 0x7ffu;
    int dx = (int)((dxy >> 16) & 0x7ffu), dy = (int)(dxy & 0x7ffu), sx = (int)((sxy >> 16) & 0x7ffu), sy = (int)(sxy & 0x7ffu);
    unsigned dstride = str & 0xffffu, sstride = str >> 16;
    int l = 0, r = 0x7ff, t = 0, b = 0x7ff;
    if ((cmd & 3u) != 3u || ((cmd >> 2) & 7u) != 1u) { ++c->unmodelled; return; }    /* AE and HC, 16 bpp only */
    l = (int)(chip_r(c, 0xa4dc) >> 16); r = (int)(chip_r(c, 0xa4dc) & 0xffffu);
    t = (int)(chip_r(c, 0xa4e0) >> 16); b = (int)(chip_r(c, 0xa4e0) & 0xffffu);
    if (op == 2) {                                          /* Rectangle Fill: ROP 0xF0 paints the pattern colour */
        if (((cmd >> 17) & 0xffu) != 0xf0u) { ++c->unmodelled; return; }
        uint16_t colour = (uint16_t)(chip_r(c, 0xa4f4) & 0xffffu);
        ++c->fills;
        for (int y = dy; y < dy + (int)h; ++y)
            for (int x = dx; x < dx + (int)w; ++x) {
                if (x < l || x > r || y < t || y > b) continue;       /* the hardware clip, inclusive */
                uint16_t *p = chip_pixel(c, dbase, dstride, x, y);
                if (p) *p = colour;
            }
    } else if (op == 0) {                                   /* BitBLT, ROP 0xCC: the source copied */
        if (((cmd >> 17) & 0xffu) != 0xccu) { ++c->unmodelled; return; }
        bool xp = (cmd >> 25) & 1u, yp = (cmd >> 26) & 1u;    /* XP/YP: increasing directions */
        ++c->blits;
        for (unsigned j = 0; j < h; ++j)
            for (unsigned i = 0; i < w; ++i) {
                int ox = xp ? (int)i : (int)(w - 1 - i), oy = yp ? (int)j : (int)(h - 1 - j);
                int x = dx + ox, y = dy + oy;
                if (x < l || x > r || y < t || y > b) continue;
                uint16_t *s = chip_pixel(c, sbase, sstride, sx + ox, sy + oy), *d = chip_pixel(c, dbase, dstride, x, y);
                if (s && d) *d = *s;
            }
    } else ++c->unmodelled;
}

static unsigned chip_chan(uint32_t v, unsigned high) { return (v >> (high ? 23 : 7)) & 255u; }
static int chip_delta(uint32_t v, unsigned high) { return (int16_t)(v >> (high ? 16 : 0)); }
static unsigned chip_clamp(int v) { v /= 128; return v < 0 ? 0 : v > 255 ? 255 : (unsigned)v; }
static uint16_t chip_555(unsigned r, unsigned g, unsigned b) { return (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)); }

/* 3D triangle, DB019-B 15.4.5.2, registers 0xb53c..0xb57c; the state block 0xb4d4..0xb500 (Z_BASE, DEST_BASE 0xb4d8, CLIP_L_R
 * 0xb4dc, CLIP_T_B 0xb4e0, DEST_SRC_STR 0xb4e4, ..., CMD_SET 0xb500) says where the pixels go. Scanlines run bottom to top
 * from Y START, X in S11.20 along the three edge registers. */
static bool chip_3d_supported(struct chip *c, unsigned want_op)
{
    uint32_t cmd = chip_r(c, 0xb500);
    if (!(cmd & 0x80000000u) || (cmd & 3u) != 3u || ((cmd >> 2) & 7u) != 1u || ((cmd >> 27) & 15u) != want_op ||
        ((cmd >> 24) & 3u) != 3u /* Z off */ || ((cmd >> 17) & 1u) /* no fog */) { ++c->unmodelled; return false; }
    return true;
}
static void chip_triangle(struct chip *c)
{
    if (!chip_3d_supported(c, 0)) return;
    const uint32_t *r = &c->reg[0xb53c >> 2];
    uint32_t dbase = chip_r(c, 0xb4d8), str = chip_r(c, 0xb4e4) >> 16;
    int l = (int)(chip_r(c, 0xb4dc) >> 16), rt = (int)(chip_r(c, 0xb4dc) & 0xffffu);
    int t = (int)(chip_r(c, 0xb4e0) >> 16), bt = (int)(chip_r(c, 0xb4e0) & 0xffffu);
    unsigned n01 = (r[16] >> 16) & 2047u, n12 = r[16] & 2047u;
    int64_t major = (int32_t)r[14], minor = (int32_t)r[12];
    ++c->triangles;
    for (unsigned row = 0; row < n01 + n12; ++row) {
        if (row == n01) minor = (int32_t)r[10];
        int a = (int)(major / 1048576), b = (int)(minor / 1048576);
        int left = a < b ? a : b, right = a < b ? b : a;
        for (int x = left; x < right; ++x) {
            int y = (int)r[15] - (int)row;
            if (x < l || x > rt || y < t || y > bt) continue;
            int distance = x - a;
            int blue = (int)chip_chan(r[4], 0) * 128 + chip_delta(r[2], 0) * (int)row + chip_delta(r[0], 0) * distance;
            int green = (int)chip_chan(r[4], 1) * 128 + chip_delta(r[2], 1) * (int)row + chip_delta(r[0], 1) * distance;
            int red = (int)chip_chan(r[5], 0) * 128 + chip_delta(r[3], 0) * (int)row + chip_delta(r[1], 0) * distance;
            uint16_t *p = chip_pixel(c, dbase, str, x, y);
            if (p) *p = chip_555(chip_clamp(red), chip_clamp(green), chip_clamp(blue));
        }
        major += (int32_t)r[13];
        minor += (int32_t)r[row < n01 ? 11 : 9];
    }
}
/* 3D line, DB019-B 15.4.3, registers 0xb144..0xb17c: a line is the scanlines from Y START down (Y COUNT of them), each from
 * X START plus X DELTA per scanline to the end pixels in 3XEND0_END1 (first scanline, last scanline); a point is one scanline. */
static void chip_line(struct chip *c)
{
    if (!chip_3d_supported(c, 8)) return;
    const uint32_t *r = &c->reg[0xb144 >> 2];
    uint32_t dbase = chip_r(c, 0xb4d8), str = chip_r(c, 0xb4e4) >> 16;
    int l = (int)(chip_r(c, 0xb4dc) >> 16), rt = (int)(chip_r(c, 0xb4dc) & 0xffffu);
    int t = (int)(chip_r(c, 0xb4e0) >> 16), bt = (int)(chip_r(c, 0xb4e0) & 0xffffu);
    unsigned count = r[14] & 0x7ffu;
    int end0 = (int)((r[10] >> 16) & 0x7ffu), end1 = (int)(r[10] & 0x7ffu);
    int64_t x = (int32_t)r[12];
    ++c->lines;
    for (unsigned row = 0; row < count; ++row) {
        int px = (int)(x / 1048576), y = (int)r[13] - (int)row;
        int last = row == 0 ? end0 : row == count - 1 ? end1 : px;   /* the end pixel of the first and the last scanline */
        int lo = px < last ? px : last, hi = px < last ? last : px;
        for (int i = lo; i <= hi; ++i) {
            if (i < l || i > rt || y < t || y > bt) continue;
            /* 3GS_BS (0xb14c) blue 14-7 green 30-23, 3AS_RS (0xb150) red 14-7: the start colour, no deltas modelled */
            int blue = (int)chip_chan(r[2], 0) * 128, green = (int)chip_chan(r[2], 1) * 128, red = (int)chip_chan(r[3], 0) * 128;
            uint16_t *p = chip_pixel(c, dbase, str, i, y);
            if (p) *p = chip_555(chip_clamp(red), chip_clamp(green), chip_clamp(blue));
        }
        x += (int32_t)r[11];
    }
}

/* ---- command DMA ------------------------------------------------------------------------------------------- */
static void chip_register_written(struct chip *c, uint32_t at)
{
    if (at == 0xa50c) { if (chip_r(c, 0xa500) & 1u) chip_2d(c); else ++c->unmodelled; }
    else if (at == 0xb57c) chip_triangle(c);
    else if (at == 0xb17c) chip_line(c);
    else if (at == 0xb500 || at == 0xb4d4) ++c->state_words;
}
static void chip_fetch(struct chip *c)
{
    uint32_t bytes = c->pending_to - c->pending_from;
    const uint8_t *src = chip_bus(c, c->pending_bus, c->pending_to);
    c->pending = false;
    if (!src) { chip_fail(c, "DMA fetch outside the buffers the kernel allocated"); c->rp = c->pending_to; return; }
    uint32_t words = bytes / 4u;
    const uint32_t *w = (const uint32_t *)(src + c->pending_from);
    for (uint32_t i = 0; i < words;) {
        uint32_t header = w[i++], index = (header >> 16) & 0x3fffu, count = header & 0xffffu;
        if ((header >> 30) || !count || i + count > words) { chip_fail(c, "undecodable command DMA header"); break; }
        ++c->packets;
        for (uint32_t k = 0; k < count; ++k) {
            uint32_t reg = (index + k) * 4u;
            if (reg < 0xa4d4u || reg > 0xb7fcu) { chip_fail(c, "command DMA names a register outside the drawing engine"); break; }
            c->reg[reg >> 2] = w[i + k];
            chip_register_written(c, reg);
            ++c->dwords;
        }
        i += count;
    }
    c->rp = c->pending_to;
}
/* one poll of the engine: time passes, a started transfer is fetched and executed when the busy time is over */
static void chip_tick(struct chip *c)
{
    ++c->polls;
    if (c->stuck) return;
    if (c->busy) --c->busy;
    if (!c->busy && c->pending) chip_fetch(c);
}
static bool chip_idle(const struct chip *c) { return !c->pending && !c->busy && !c->stuck; }

/* ---- MMIO and VGA ports ------------------------------------------------------------------------------------ */
static int chip_read(struct chip *c, unsigned off, uint32_t *v)
{
    chip_tick(c);
    switch (off) {
    case 0x8504: *v = chip_idle(c) ? 0x3000u : 0x1000u; return 0;               /* 16 free slots, engine idle or not */
    case 0x8588: *v = 0; return 0;
    case 0x850c: *v = chip_idle(c) ? 0x200u : 0u; return 0;
    case 0x8590: *v = c->base; return 0;
    case 0x8594: *v = c->wp & 0xfffcu; return 0;
    case 0x8598: *v = (c->pending ? c->pending_from : c->rp) & 0xfffcu; return 0;
    case 0x859c: *v = c->enable; return 0;
    }
    chip_fail(c, "read of a register the module never reads");
    return -22;
}
static int chip_write(struct chip *c, unsigned off, uint32_t v)
{
    switch (off) {
    case 0x850c:
        if (v & 2u) { c->pending = false; c->busy = 0; c->wp = c->rp = 0; ++c->resets; }   /* the reset pulse */
        return 0;
    case 0x8590: c->base = v; return 0;
    case 0x8594:
        if (v & ~0x1fffcu) { chip_fail(c, "write pointer with reserved bits"); return -22; }
        if (!(v & 0x10000u)) { c->wp = v & 0xfffcu; return 0; }                          /* UPDATE: the transfer starts */
        if (c->pending) { chip_fail(c, "a transfer started while another is pending"); return -22; }
        if (!(c->base & 2u)) { chip_fail(c, "DMA started without the 64 KiB buffer size code"); return -22; }
        c->pending_bus = c->base & ~3u; c->pending_from = c->rp & 0xfffcu; c->pending_to = v & 0xfffcu;
        c->wp = v & 0xfffcu;
        if (c->pending_to <= c->pending_from) return 0;
        c->pending = true; ++c->starts; c->busy = c->latency;
        return 0;
    case 0x8598: c->rp = v & 0xfffcu; return 0;
    case 0x859c: c->enable = v; return 0;
    }
    chip_fail(c, "write of a register the module never writes");
    return -22;
}
static int chip_port_write(struct chip *c, uint16_t port, uint8_t v)
{
    if (port == 0x3d4) { if (v != 0x66) { chip_fail(c, "CRTC index other than CR66"); return -22; } c->cr_index = v; return 0; }
    if (port == 0x3d5 && c->cr_index == 0x66) { c->cr66 = v; return 0; }
    chip_fail(c, "VGA write outside the CR66 reset pulse");
    return -22;
}
static int chip_port_read(struct chip *c, uint16_t port, uint8_t *v)
{
    if (port == 0x3d5 && c->cr_index == 0x66) { *v = c->cr66; return 0; }
    chip_fail(c, "VGA read outside CR66");
    return -22;
}
#endif
