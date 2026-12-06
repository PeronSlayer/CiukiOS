/* Register-level model of an ATI Rage Mobility / Rage Pro (Mach64 264VT-B and
 * later) for the Mach64 DDX port host tests. SPDX-License-Identifier: MIT
 *
 * Sources of the modelled behaviour:
 *  - register numbers and field positions: the driver's own atiregs.h
 *    (xf86-video-mach64 6.9.7), cross-checked against Linux v6.12
 *    include/video/mach64.h (CRTC_*, CLOCK_CNTL PLL_ADDR/PLL_DATA/PLL_WR_EN,
 *    LCD_INDEX/LCD_DATA, DAC_REGS, DP_*, DST_*, SC_*, CUR_*, GUI_STAT);
 *  - block I/O decoding (BAR1, 256 ports, dword i = MMIO block-0 dword i)
 *    and the two 1 KiB MMIO blocks of the BAR2 page (block 1 at +0, block 0
 *    at +400h): Linux aty/atyfb_base.c (aty_ld_le32 on the MMIO block) and
 *    the driver's ATIMach64Probe/ATIMapApertures;
 *  - the GUI engine (rectangles on DST_HEIGHT_WIDTH, mono sources, mixes,
 *    scissors, host data) and the 8x8 pattern registers: Linux
 *    aty/mach64_accel.c and the Mach64 register reference's DP_MIX/DP_SRC
 *    definitions as atiregs.h names them (MIX_* 0..15).
 * The model executes 2D commands on a private video memory so that the
 * tests compare pixels with an independent software reference. It is a test
 * double, never evidence about silicon. */
#ifndef MACH64_DDX_MODEL_H
#define MACH64_DDX_MODEL_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m64_port.h"
#include "atiregs.h"

#define CHIP_BAR0 0xE0000000u   /* linear aperture, 16 MiB */
#define CHIP_BAR1 0x0000D800u   /* block I/O */
#define CHIP_BAR2 0xE1000000u   /* MMIO page */
#define CHIP_GUARD 4096u
/* Block-0 dword of a register tag (MM_IO_SELECT); the sparse-I/O bits of an
 * IOPortTag overlap BLOCK_SELECT and are not an address here. */
#define CHIP_BAD(c, ...) do { if (!(c)->bad_access) snprintf((c)->bad_what, sizeof((c)->bad_what), __VA_ARGS__); (c)->bad_access = true; } while (0)
#define DW(tag) ((((unsigned)(tag)) & 0x03fcu) >> 2)
enum { T_PORT_W = 1, T_PORT_R, T_MMIO_W, T_MMIO_R, T_DELAY };
struct chip_event { uint8_t kind, width; uint32_t reg, value; };
struct chip {
    uint16_t device;
    uint32_t vram_bytes;
    uint32_t regs[512];          /* dwords: 0-255 block 0, 256-511 block 1 */
    uint8_t pll[64], pll_index;
    bool pll_write;
    uint32_t lcd[64];
    /* VGA */
    uint8_t genena[8], genvs; /* ATIFindVGA's VGA wake sequence (46E8h, 102h) */
    unsigned genena_writes;
    uint8_t misc, sr_index, sr[256], cr_index, cr[256], gr_index, gr[256], ar_index, ar[32];
    bool ar_data;
    uint8_t dac_mask, dac[768];
    unsigned dac_read, dac_write, dac_read_phase, dac_write_phase;
    uint8_t *vram, vga[0x10000], regwin[4096];
    /* host data stream of the current mono-host rectangle */
    struct chip_host { bool active; int x, y, w, h, row, col; } host;
    /* behaviour switches */
    bool hang_engine;
    bool no_bar2;                /* registers at the 8 MiB aperture tail (BAR0 + 7FF000h), no BAR2 */
    bool mirror_ok;              /* the kernel glue's +C00h view of the BAR2 page is expected */
    bool rom_present;            /* the rom service supplies `rom` (the C0000h image) */
    uint8_t rom[0x10000];
    /* picture evidence: every event that changes or interrupts the scanout */
    unsigned crtc_resets, blanks, pll_writes, dac_data_writes, panel_offs, crtc_timing_writes;
    /* observation */
    uint64_t now_us, delay_us;
    unsigned status_reads, delays, commands, host_dwords, pixels;
    unsigned maps[3], unmaps[3], live_allocs;
    bool bad_access, bad_map, out_of_bounds;
    char bad_what[80]; /* the first unexpected access */
    struct chip_event *trace;
    unsigned events, capacity;
    bool tracing;
    char last_log[200];
    unsigned logs;
};
static void chip_trace(struct chip *c, unsigned kind, unsigned width, uint32_t reg, uint32_t value)
{
    if (!c->tracing) return;
    if (c->events == c->capacity) {
        c->capacity = c->capacity ? c->capacity * 2 : 4096;
        c->trace = realloc(c->trace, c->capacity * sizeof(*c->trace));
        if (!c->trace) abort();
    }
    c->trace[c->events++] = (struct chip_event){(uint8_t)kind, (uint8_t)width, reg, value};
}
__attribute__((unused)) static uint64_t chip_digest(const struct chip *c, unsigned from)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned i = from; i < c->events; i++) {
        const struct chip_event *e = &c->trace[i];
        if (e->kind == T_PORT_R || e->kind == T_MMIO_R) continue;
        uint32_t words[3] = {(uint32_t)e->kind << 8 | e->width, e->reg, e->value};
        for (unsigned b = 0; b < 12; b++) { h ^= ((const uint8_t *)words)[b]; h *= 1099511628211ull; }
    }
    return h;
}
static uint32_t reg(struct chip *c, unsigned tag) { return c->regs[DW(tag)]; }

/* ---- the GUI engine ---- */
static unsigned chip_bpp(uint32_t dp_pix_width)
{
    switch (dp_pix_width & 0xf) { case 2: return 8; case 3: case 4: return 16; case 5: return 8; case 6: return 32; default: return 0; }
}
static uint32_t chip_mix(unsigned mix, uint32_t s, uint32_t d)
{
    switch (mix & 0x1f) {
    case MIX_NOT_DST: return ~d; case MIX_0: return 0; case MIX_1: return ~0u; case MIX_DST: return d;
    case MIX_NOT_SRC: return ~s; case MIX_XOR: return s ^ d; case MIX_XNOR: return ~(s ^ d); case MIX_SRC: return s;
    case MIX_NAND: return ~(s & d); case MIX_NOT_SRC_OR_DST: return ~s | d; case MIX_SRC_OR_NOT_DST: return s | ~d;
    case MIX_OR: return s | d; case MIX_AND: return s & d; case MIX_SRC_AND_NOT_DST: return s & ~d;
    case MIX_NOT_SRC_AND_DST: return ~s & d; case MIX_NOR: return ~(s | d);
    default: return d; /* arithmetic mixes are not used by the 2D paths */
    }
}
static uint32_t chip_px_read(struct chip *c, uint32_t at, unsigned bytes)
{
    if (at > c->vram_bytes - bytes) { c->out_of_bounds = true; return 0; }
    uint32_t v = 0; memcpy(&v, c->vram + at, bytes); return v;
}
static void chip_px_write(struct chip *c, uint32_t at, unsigned bytes, uint32_t v)
{
    if (at > c->vram_bytes - bytes) { c->out_of_bounds = true; return; }
    memcpy(c->vram + at, &v, bytes);
}
static bool chip_inside_scissor(struct chip *c, int x, int y)
{
    int left = (int)(reg(c, SC_LEFT) & 0x1fff), right = (int)(reg(c, SC_RIGHT) & 0x1fff);
    int top = (int)(reg(c, SC_TOP) & 0x7fff), bottom = (int)(reg(c, SC_BOTTOM) & 0x7fff);
    return x >= left && x <= right && y >= top && y <= bottom;
}
/* One destination pixel; mono selects the foreground (1) or background (0). */
static void chip_pixel(struct chip *c, int x, int y, int sx, int sy, bool mono)
{
    uint32_t dp_src = reg(c, DP_SRC), dp_mix = reg(c, DP_MIX), pw = reg(c, DP_PIX_WIDTH);
    unsigned bpp = chip_bpp(pw), bytes = bpp / 8;
    if (!bytes) { CHIP_BAD(c, "pixel width %u", pw & 0xf); return; }
    if (!chip_inside_scissor(c, x, y)) return;
    uint32_t dop = reg(c, DST_OFF_PITCH), sop = reg(c, SRC_OFF_PITCH);
    uint32_t dpitch = (dop >> 22) * 8 * bytes, spitch = (sop >> 22) * 8 * bytes;
    uint32_t at = (dop & 0xfffff) * 8 + (uint32_t)y * dpitch + (uint32_t)x * bytes;
    unsigned src = mono ? (dp_src >> 8) & 7 : dp_src & 7;
    uint32_t s;
    if (src == SRC_FRGD) s = reg(c, DP_FRGD_CLR);
    else if (src == SRC_BKGD) s = reg(c, DP_BKGD_CLR);
    else if (src == SRC_BLIT) s = chip_px_read(c, (sop & 0xfffff) * 8 + (uint32_t)sy * spitch + (uint32_t)sx * bytes, bytes);
    else { CHIP_BAD(c, "colour source %u", src); return; }
    /* fx-e500vid: packed 24 bpp draws with the engine at 8 bpp and x tripled
     * (atimach64.c dp_pix_width 8 bpp, DP_CHAIN_24BPP_888); a solid colour is
     * rotated across the bytes (DST_24_ROT_EN): destination byte x of a row
     * (pixel n starts at byte 3n) takes byte x % 3 of the colour. A solid
     * colour on a 24 bpp scanout without the rotation would be wrong. */
    if (src != SRC_BLIT && (reg(c, DST_CNTL) & DST_24_ROT_EN)) {
        if (bytes != 1) { CHIP_BAD(c, "DST_24_ROT_EN at %u bpp", bpp); return; }
        s = s >> (8 * ((unsigned)x % 3)) & 0xff;
    } else if (src != SRC_BLIT && GetBits(reg(c, CRTC_GEN_CNTL), CRTC_PIX_WIDTH) == 5) {
        CHIP_BAD(c, "24 bpp colour without DST_24_ROT_EN"); return;
    }
    uint32_t d = chip_px_read(c, at, bytes);
    uint32_t mask = reg(c, DP_WRITE_MASK) & (bytes == 4 ? ~0u : (1u << bpp) - 1);
    uint32_t v = chip_mix(mono ? dp_mix >> 16 : dp_mix, s, d);
    chip_px_write(c, at, bytes, (v & mask) | (d & ~mask));
    c->pixels++;
}
static bool chip_pattern_bit(struct chip *c, int x, int y)
{
    if (!(reg(c, PAT_CNTL) & PAT_MONO_EN)) return true;
    uint32_t row = (y & 7) < 4 ? reg(c, PAT_REG0) >> (8 * (y & 3)) : reg(c, PAT_REG1) >> (8 * (y & 3));
    return (row >> (x & 7)) & 1; /* leftmost pixel in bit 0 */
}
static void chip_rectangle(struct chip *c)
{
    uint32_t dst = reg(c, DST_Y_X), hw = reg(c, DST_HEIGHT_WIDTH), cntl = reg(c, DST_CNTL);
    int x0 = (int)(dst >> 16 & 0x1fff), y0 = (int)(dst & 0x7fff), w = (int)(hw >> 16 & 0x1fff), h = (int)(hw & 0x7fff);
    uint32_t src = reg(c, SRC_Y_X);
    int sx0 = (int)(src >> 16 & 0x1fff), sy0 = (int)(src & 0x7fff);
    int xdir = (cntl & DST_X_DIR) ? 1 : -1, ydir = (cntl & DST_Y_DIR) ? 1 : -1;
    unsigned mono = (reg(c, DP_SRC) >> 16) & 3;
    c->commands++;
    if (!w || !h) return;
    /* fx-e500vid: the rotation the DDX programs for a 24 bpp fill
     * (atimach64accel.c: SetBits((x / 4) % 6, DST_24_ROT), x tripled). */
    if ((cntl & DST_24_ROT_EN) && (reg(c, DP_SRC) >> 8 & 7) != SRC_BLIT && mono != 2 &&
        ((cntl >> 8 & 7) != (unsigned)(x0 / 4) % 6 || x0 % 3 || w % 3)) {
        CHIP_BAD(c, "24 bpp fill x=%d w=%d cntl 0x%x", x0, w, cntl); return;
    }
    if (mono == 2) { /* DP_MONO_SRC_HOST: pixels arrive with the host data */
        c->host = (struct chip_host){true, x0, y0, w, h, 0, 0};
        return;
    }
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int x = x0 + xdir * i, y = y0 + ydir * j;
        bool bit = mono == 1 ? chip_pattern_bit(c, x, y) : true;
        chip_pixel(c, x, y, sx0 + xdir * i, sy0 + ydir * j, bit);
    }
}
static void chip_host_data(struct chip *c, uint32_t v)
{
    c->host_dwords++;
    if (!c->host.active) { CHIP_BAD(c, "host data 0x%x without a host rectangle", v); return; }
    for (unsigned b = 0; b < 32 && c->host.active; b++) {
        chip_pixel(c, c->host.x + c->host.col, c->host.y + c->host.row, 0, 0, (v >> b) & 1);
        if (++c->host.col == c->host.w) { c->host.col = 0; if (++c->host.row == c->host.h) c->host.active = false; }
    }
}

/* ---- register file side effects ---- */
static uint32_t chip_lcd_index(struct chip *c) { return reg(c, LCD_INDEX) & 0x3f; }
static uint32_t chip_read32(struct chip *c, unsigned dw)
{
    uint32_t v = c->regs[dw];
    if (dw == DW(GUI_STAT)) {
        c->status_reads++;
        if (c->hang_engine) return 0x00000001u | (0u << 16);
        return 16u << 16; /* idle, 16 free FIFO entries */
    }
    if (dw == DW(FIFO_STAT)) { c->status_reads++; return c->hang_engine ? 0xffffu : 0; }
    if (dw == DW(LCD_DATA)) return c->lcd[chip_lcd_index(c)];
    if (dw == DW(CLOCK_CNTL)) return (v & 0xff00ffffu) | (uint32_t)c->pll[c->pll_index] << 16;
    if (dw == DW(DAC_REGS)) return v & 0xff00ffffu; /* data byte via chip_dac_data */
    if (dw == DW(SC_LEFT_RIGHT)) return (c->regs[DW(SC_RIGHT)] & 0x1fff) << 16 | (c->regs[DW(SC_LEFT)] & 0x1fff);
    if (dw == DW(SC_TOP_BOTTOM)) return (c->regs[DW(SC_BOTTOM)] & 0x7fff) << 16 | (c->regs[DW(SC_TOP)] & 0x7fff);
    return v;
}
static uint8_t chip_dac_data_read(struct chip *c)
{
    uint8_t v = c->dac[(c->dac_read & 255) * 3 + c->dac_read_phase];
    if (++c->dac_read_phase == 3) { c->dac_read_phase = 0; c->dac_read++; }
    return v;
}
static void chip_dac_data_write(struct chip *c, uint8_t v)
{
    c->dac_data_writes++;
    c->dac[(c->dac_write & 255) * 3 + c->dac_write_phase] = v;
    if (++c->dac_write_phase == 3) { c->dac_write_phase = 0; c->dac_write++; }
}
static void chip_write32(struct chip *c, unsigned dw, uint32_t v, uint32_t mask)
{
    uint32_t old = c->regs[dw];
    uint32_t nv = (old & ~mask) | (v & mask);
    if (dw == DW(CONFIG_CHIP_ID) || dw == DW(GUI_STAT) || dw == DW(FIFO_STAT)) return; /* read-only */
    if (dw == DW(CRTC_GEN_CNTL)) {
        if ((old & CRTC_EN) && !(nv & CRTC_EN)) c->crtc_resets++;
        if (!(old & CRTC_DISPLAY_DIS) && (nv & CRTC_DISPLAY_DIS)) c->blanks++;
    }
    if (dw == DW(CRTC_H_TOTAL_DISP) || dw == DW(CRTC_H_SYNC_STRT_WID) || dw == DW(CRTC_V_TOTAL_DISP) ||
        dw == DW(CRTC_V_SYNC_STRT_WID) || dw == DW(CRTC_OFF_PITCH) || dw == DW(DSP_CONFIG) || dw == DW(DSP_ON_OFF))
        c->crtc_timing_writes++;
    if (dw == DW(CLOCK_CNTL)) {
        if (mask & 0x0000ff00u) { c->pll_index = (uint8_t)((nv >> 10) & 0x3f); c->pll_write = nv & PLL_WR_EN; }
        if ((mask & 0x00ff0000u) && c->pll_write) { c->pll[c->pll_index] = (uint8_t)(nv >> 16); c->pll_writes++; }
        c->regs[dw] = nv & 0xff00ffffu;
        return;
    }
    if (dw == DW(LCD_DATA)) {
        uint32_t i = chip_lcd_index(c), was = c->lcd[i];
        c->lcd[i] = (was & ~mask) | (v & mask);
        if (i == LCD_GEN_CNTL && (was & LCD_ON) && !(c->lcd[i] & LCD_ON)) c->panel_offs++;
        return;
    }
    if (dw == DW(DAC_REGS)) {
        if (mask & 0x000000ffu) { c->dac_write = nv & 0xff; c->dac_write_phase = 0; }
        if (mask & 0x0000ff00u) chip_dac_data_write(c, (uint8_t)(nv >> 8));
        if (mask & 0x00ff0000u) c->dac_mask = (uint8_t)(nv >> 16);
        if (mask & 0xff000000u) { c->dac_read = nv >> 24; c->dac_read_phase = 0; }
        c->regs[dw] = nv;
        return;
    }
    c->regs[dw] = nv;
    /* composite registers (Linux mach64.h: DST_Y_X = DST_X/DST_Y, ...) */
    if (dw == DW(SC_LEFT_RIGHT)) { c->regs[DW(SC_LEFT)] = nv & 0x1fff; c->regs[DW(SC_RIGHT)] = nv >> 16 & 0x1fff; }
    if (dw == DW(SC_TOP_BOTTOM)) { c->regs[DW(SC_TOP)] = nv & 0x7fff; c->regs[DW(SC_BOTTOM)] = nv >> 16 & 0x7fff; }
    if (dw == DW(SRC_WIDTH1)) c->regs[DW(SRC_WIDTH1)] = nv;
    if (dw == DW(DST_HEIGHT_WIDTH)) chip_rectangle(c);
    if (dw >= DW(HOST_DATA_0) && dw <= DW(HOST_DATA_0) + 15) chip_host_data(c, nv);
}

/* ---- VGA ports ---- */
static uint8_t chip_vga_in(struct chip *c, uint16_t port)
{
    switch (port) {
    case 0x3cc: return c->misc;
    case 0x3c4: return c->sr_index;
    case 0x3c5: return c->sr[c->sr_index];
    case 0x3d4: case 0x3b4: return c->cr_index;
    case 0x3d5: case 0x3b5: return c->cr[c->cr_index];
    case 0x3ce: return c->gr_index;
    case 0x3cf: return c->gr[c->gr_index];
    case 0x3c0: return c->ar_index;
    case 0x3c1: return c->ar[c->ar_index & 31];
    case 0x3da: case 0x3ba: { c->ar_data = false; static uint8_t t; t ^= 0x09; return t; }
    case 0x3c6: return c->dac_mask;
    case 0x3c7: return 0;
    case 0x3c8: return (uint8_t)c->dac_write;
    case 0x3c9: return chip_dac_data_read(c);
    case 0x3c2: return 0x10;
    default: return 0xff;
    }
}
static void chip_vga_out(struct chip *c, uint16_t port, uint8_t v)
{
    switch (port) {
    case 0x3c2: c->misc = v; break;
    case 0x3c4: c->sr_index = v; break;
    case 0x3c5: c->sr[c->sr_index] = v; break;
    case 0x3d4: case 0x3b4: c->cr_index = v; break;
    case 0x3d5: case 0x3b5: c->cr[c->cr_index] = v; break;
    case 0x3ce: c->gr_index = v; break;
    case 0x3cf: c->gr[c->gr_index] = v; break;
    case 0x3c0: if (c->ar_data) c->ar[c->ar_index & 31] = v; else c->ar_index = v; c->ar_data = !c->ar_data; break;
    case 0x3c6: c->dac_mask = v; break;
    case 0x3c7: c->dac_read = v; c->dac_read_phase = 0; break;
    case 0x3c8: c->dac_write = v; c->dac_write_phase = 0; break;
    case 0x3c9: chip_dac_data_write(c, v); break;
    case 0x46e8: if (c->genena_writes < 8) c->genena[c->genena_writes] = v; c->genena_writes++; break;
    case 0x102: c->genvs = v; break;
    default: break;
    }
}

/* ---- platform services ---- */
static bool chip_vga_port(uint16_t port) { return (port >= 0x3c0 && port < 0x3e0) || port == 0x3b4 || port == 0x3b5 || port == 0x3ba || port == 0x46e8 || port == 0x102; }
static uint8_t sv_port_in(void *ctx, uint16_t port)
{
    struct chip *c = ctx;
    uint8_t v;
    if (port >= CHIP_BAR1 && port < CHIP_BAR1 + 256) {
        unsigned dw = (port - CHIP_BAR1) >> 2, b = port & 3;
        if (dw == DW(DAC_REGS) && b == 1) v = chip_dac_data_read(c);
        else v = (uint8_t)(chip_read32(c, dw) >> (8 * b));
    } else if (chip_vga_port(port)) v = chip_vga_in(c, port);
    else { CHIP_BAD(c, "inb 0x%x", port); v = 0xff; }
    chip_trace(c, T_PORT_R, 8, port, v);
    return v;
}
static void sv_port_out(void *ctx, uint16_t port, uint8_t v)
{
    struct chip *c = ctx;
    chip_trace(c, T_PORT_W, 8, port, v);
    if (port >= CHIP_BAR1 && port < CHIP_BAR1 + 256) {
        unsigned dw = (port - CHIP_BAR1) >> 2, b = port & 3;
        chip_write32(c, dw, (uint32_t)v << (8 * b), 0xffu << (8 * b));
    } else if (chip_vga_port(port)) chip_vga_out(c, port, v);
    else CHIP_BAD(c, "outb 0x%x", port);
}
static uint32_t sv_port_in32(void *ctx, uint16_t port)
{
    struct chip *c = ctx;
    uint32_t v = 0xffffffffu;
    if (port >= CHIP_BAR1 && port < CHIP_BAR1 + 256 && !(port & 3)) v = chip_read32(c, (port - CHIP_BAR1) >> 2);
    else CHIP_BAD(c, "inl 0x%x", port);
    chip_trace(c, T_PORT_R, 32, port, v);
    return v;
}
static void sv_port_out32(void *ctx, uint16_t port, uint32_t v)
{
    struct chip *c = ctx;
    chip_trace(c, T_PORT_W, 32, port, v);
    if (port >= CHIP_BAR1 && port < CHIP_BAR1 + 256 && !(port & 3)) chip_write32(c, (port - CHIP_BAR1) >> 2, v, ~0u);
    else CHIP_BAD(c, "outl 0x%x", port);
}
/* MMIO page: block 1 at 0..3FFh (dwords 256..511 here), block 0 at 400h.
 * The BAR2 page decodes the 2 KiB file twice (+800h mirror, which the
 * kernel's registers.h view uses); the DDX itself must stay below 800h there.
 * Without BAR2 the page is the aperture tail: VRAM below 800h, block 1 at
 * 800h, block 0 at C00h. */
static unsigned chip_mmio_dw(uint32_t offset) { offset &= 0x7ff; return offset >= 0x400 ? (offset - 0x400) >> 2 : 256 + (offset >> 2); }
static bool chip_mmio_ok(const struct chip *c, uint32_t offset)
{ return offset < 0x1000 && (c->no_bar2 ? offset >= 0x800 : (offset < 0x800 || c->mirror_ok)); }
static uint32_t sv_reg_read(void *ctx, uint32_t offset, unsigned width)
{
    struct chip *c = ctx;
    if (!chip_mmio_ok(c, offset) || (offset & 3) || width != 32) { CHIP_BAD(c, "mmio read 0x%x/%u", offset, width); return 0xffffffffu; }
    uint32_t v = chip_read32(c, chip_mmio_dw(offset));
    chip_trace(c, T_MMIO_R, 32, offset, v);
    return v;
}
static void sv_reg_write(void *ctx, uint32_t offset, unsigned width, uint32_t v)
{
    struct chip *c = ctx;
    chip_trace(c, T_MMIO_W, (uint8_t)width, offset, v);
    if (!chip_mmio_ok(c, offset) || (offset & 3) || width != 32) { CHIP_BAD(c, "mmio write 0x%x/%u", offset, width); return; }
    chip_write32(c, chip_mmio_dw(offset), v, ~0u);
}
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    struct chip *c = ctx;
    if (kind == XDDX_MAP_REGISTERS && physical == (c->no_bar2 ? CHIP_BAR0 + 0x7ff000u : CHIP_BAR2) && bytes == 4096) {
        c->maps[kind]++; *out = c->regwin; return 0;
    }
    if (kind == XDDX_MAP_FRAMEBUFFER && physical == CHIP_BAR0 && bytes <= 0x1000000u) { c->maps[kind]++; *out = c->vram; return 0; }
    if (kind == XDDX_MAP_VGA && physical == 0xA0000 && bytes == 0x10000) { c->maps[kind]++; *out = c->vga; return 0; }
    c->bad_map = true;
    return -22;
}
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{ struct chip *c = ctx; c->unmaps[kind]++; (void)address; (void)bytes; }
static void sv_delay(void *ctx, unsigned us) { struct chip *c = ctx; c->delays++; c->delay_us += us; c->now_us += us; chip_trace(c, T_DELAY, 0, 0, us); }
static uint64_t sv_now(void *ctx) { struct chip *c = ctx; return c->now_us += 3; }
static void *sv_alloc(void *ctx, size_t bytes) { struct chip *c = ctx; void *p = malloc(bytes); if (p) c->live_allocs++; return p; }
static void sv_free(void *ctx, void *p, size_t bytes) { struct chip *c = ctx; (void)bytes; if (p) { c->live_allocs--; free(p); } }
static int sv_rom(void *ctx, uint8_t *out, unsigned bytes)
{
    struct chip *c = ctx;
    if (!c->rom_present) return -19;
    for (unsigned i = 0; i < bytes; i++) out[i] = i < sizeof(c->rom) ? c->rom[i] : 0;
    return 0;
}
static void sv_log(void *ctx, const char *format, va_list args)
{ struct chip *c = ctx; c->logs++; vsnprintf(c->last_log, sizeof(c->last_log), format, args); if (getenv("MACH64_VERBOSE")) fprintf(stderr, "  log: %s\n", c->last_log); }
static const struct xddx_services chip_services_template = {
    .map = sv_map, .unmap = sv_unmap, .reg_read = sv_reg_read, .reg_write = sv_reg_write,
    .port_in = sv_port_in, .port_out = sv_port_out, .port_in32 = sv_port_in32, .port_out32 = sv_port_out32,
    .delay_us = sv_delay, .now_us = sv_now, .alloc = sv_alloc, .free = sv_free, .rom = sv_rom, .log = sv_log,
};

/* What the picture depends on: CRTC timings, pitch/offset and display bits of
 * CRTC_GEN_CNTL, DSP, memory, aperture, every PLL register, the LCD panel
 * registers (minus the register-access select bits), DAC width and palette. */
struct chip_display {
    uint32_t crtc[6], dsp[2], mem_cntl, dac_8bit, lcd[8];
    uint8_t pll[64], dac[768];
};
#define CHIP_CRTC_DISPLAY_BITS 0x030f0fffu
__attribute__((unused)) static void chip_display(const struct chip *c, struct chip_display *d)
{
    memset(d, 0, sizeof(*d));
    static const unsigned crtc[6] = {CRTC_H_TOTAL_DISP, CRTC_H_SYNC_STRT_WID, CRTC_V_TOTAL_DISP, CRTC_V_SYNC_STRT_WID,
                                     CRTC_OFF_PITCH, CRTC_GEN_CNTL};
    for (unsigned i = 0; i < 6; i++) d->crtc[i] = c->regs[DW(crtc[i])];
    d->crtc[5] &= CHIP_CRTC_DISPLAY_BITS;
    d->dsp[0] = c->regs[DW(DSP_CONFIG)]; d->dsp[1] = c->regs[DW(DSP_ON_OFF)];
    d->mem_cntl = c->regs[DW(MEM_CNTL)];
    d->dac_8bit = c->regs[DW(DAC_CNTL)] & DAC_8BIT_EN;
    for (unsigned i = 0; i < 8; i++) d->lcd[i] = c->lcd[i];
    d->lcd[LCD_GEN_CNTL] &= ~(CRTC_RW_SELECT | SHADOW_RW_EN);
    memcpy(d->pll, c->pll, sizeof(d->pll));
    memcpy(d->dac, c->dac, sizeof(d->dac));
}
/* A PCI option ROM image as the C0000h shadow holds it: signature, size,
 * the ATI ROM table at 48h with a clock table (atipreinit.c ati_bios_clock:
 * ProgrammableClock, ClockNumberToProgramme, refclk in 10 kHz, reference
 * divider) and a PCI data structure. */
__attribute__((unused)) static void chip_rom(struct chip *c, unsigned refclk_10khz, uint8_t clock_kind)
{
    memset(c->rom, 0, sizeof(c->rom));
    c->rom[0] = 0x55; c->rom[1] = 0xaa; c->rom[2] = 64;            /* 32 KiB */
    c->rom[0x18] = 0x00; c->rom[0x19] = 0x01;                       /* PCIR at 100h */
    memcpy(c->rom + 0x100, "PCIR", 4);
    c->rom[0x104] = 0x02; c->rom[0x105] = 0x10;                     /* vendor 1002h */
    c->rom[0x106] = (uint8_t)c->device; c->rom[0x107] = (uint8_t)(c->device >> 8);
    c->rom[0x10f] = 0x03;                                           /* display controller */
    c->rom[0x48] = 0x00; c->rom[0x49] = 0x02;                       /* ROMTable at 200h */
    c->rom[0x200 - 2] = 0x20;                                       /* table length */
    c->rom[0x210] = 0x00; c->rom[0x211] = 0x03;                     /* ClockTable at 300h */
    c->rom[0x300] = clock_kind; c->rom[0x306] = 3;
    c->rom[0x308] = (uint8_t)refclk_10khz; c->rom[0x309] = (uint8_t)(refclk_10khz >> 8);
    c->rom_present = true;
}

/* ---- firmware state on entry: an E500-like Rage Mobility driving its
 * 1024x768 panel in a 16-bpp VBE mode (or, panel false, a CRT desktop). ---- */
static void chip_set(struct chip *c, unsigned tag, uint32_t v) { c->regs[DW(tag)] = v; }
static void chip_init(struct chip *c, uint16_t device, bool panel, unsigned bpp)
{
    uint8_t *vram = c->vram;
    struct chip_event *trace = c->trace;
    unsigned capacity = c->capacity;
    memset(c, 0, sizeof(*c));
    c->trace = trace; c->capacity = capacity;
    c->device = device;
    c->vram_bytes = 8u << 20;
    c->vram = vram ? vram : malloc(c->vram_bytes + CHIP_GUARD);
    if (!c->vram) abort();
    memset(c->vram, 0, c->vram_bytes);
    memset(c->vram + c->vram_bytes, 0xA5, CHIP_GUARD);
    unsigned pix = bpp == 8 ? 2 : bpp == 16 ? 4 : bpp == 24 ? 5 : 6, pitch = 1024 / 8; /* fx-e500vid: BIOS mode 118h */
    chip_set(c, CONFIG_CHIP_ID, (uint32_t)device | 0x64u << 24);   /* CFG_CHIP_REV */
    chip_set(c, CONFIG_STATUS64_0, SetBits(5, CFG_MEM_TYPE_T) | (panel ? SetBits(4, CFG_PANEL_ID) : 0));
    chip_set(c, MEM_CNTL, 11);                    /* 8 MiB (CTL_MEM_SIZEB 11) */
    chip_set(c, CONFIG_CNTL, SetBits(CHIP_BAR0 >> 22, CFG_MEM_AP_LOC) | 2); /* 8 MiB aperture */
    chip_set(c, BUS_CNTL, 0x7b33a040u);
    chip_set(c, GEN_TEST_CNTL, 0x00000100u);      /* GUI engine enabled */
    chip_set(c, DAC_CNTL, 0x00002000u);           /* DAC_TYPE 0: internal */
    chip_set(c, MEM_BUF_CNTL, 0x00382848u);
    chip_set(c, DSP_CONFIG, 0x00230a15u);
    chip_set(c, DSP_ON_OFF, 0x02a50276u);
    /* 1024x768 at 65 MHz: htotal 1344, hsync 1048..1184, vtotal 806, vsync 771..777 */
    chip_set(c, CRTC_H_TOTAL_DISP, (127u << 16) | 167u);
    chip_set(c, CRTC_H_SYNC_STRT_WID, (17u << 16) | 131u);
    chip_set(c, CRTC_V_TOTAL_DISP, (767u << 16) | 805u);
    chip_set(c, CRTC_V_SYNC_STRT_WID, (6u << 16) | 770u);
    chip_set(c, CRTC_OFF_PITCH, pitch << 22);
    chip_set(c, CRTC_GEN_CNTL, CRTC_EN | CRTC_EXT_DISP_EN | SetBits(pix, CRTC_PIX_WIDTH));
    chip_set(c, DP_PIX_WIDTH, pix | pix << 8 | pix << 16);
    chip_set(c, SC_RIGHT, 1023); chip_set(c, SC_BOTTOM, 767);
    c->regs[DW(SC_LEFT_RIGHT)] = 1023u << 16; c->regs[DW(SC_TOP_BOTTOM)] = 767u << 16;
    /* internal PLL, reference divider 0x36 (14.318 MHz / 54), VCLK0 post 1 */
    c->pll[PLL_REF_DIV] = 0x36; c->pll[PLL_GEN_CNTL] = 0x04; c->pll[PLL_MCLK_FB_DIV] = 0xa4;
    c->pll[PLL_VCLK_CNTL] = 0x03; c->pll[PLL_VCLK_POST_DIV] = 0x00; c->pll[PLL_VCLK0_FB_DIV] = 0x7b;
    c->pll[PLL_XCLK_CNTL] = 0x00; c->pll[0x0a] = 0x10; /* PLL_EXT_CNTL: MCLK = XCLK */
    if (panel) {
        c->lcd[LCD_CONFIG_PANEL] = 0x00000c01u;
        c->lcd[LCD_GEN_CNTL] = LCD_ON | CRT_ON;
        c->lcd[LCD_HORZ_STRETCHING] = SetBits(1024 / 8 - 1, HORZ_PANEL_SIZE);
        c->lcd[LCD_VERT_STRETCHING] = 0;
        c->lcd[LCD_EXT_VERT_STRETCH] = SetBits(768 - 1, VERT_PANEL_SIZE);
    }
    /* VGA in the extended (accelerator CRTC) mode the VBE BIOS left */
    c->misc = 0xef; c->sr[4] = 0x0e; c->gr[6] = 0x05; c->ar[0x10] = 0x41;
    for (unsigned i = 0; i < 256; i++) c->dac[i * 3] = c->dac[i * 3 + 1] = c->dac[i * 3 + 2] = (uint8_t)(i >> 2);
    c->dac_mask = 0xff;
}
static void chip_free_all(struct chip *c) { free(c->vram); free(c->trace); c->vram = NULL; c->trace = NULL; c->capacity = c->events = 0; }
#endif
