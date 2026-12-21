/* Register-level model of a 3dfx Banshee / Voodoo3 / VSA-100 (Voodoo4/5)
 * for the tdfx DDX port host tests. SPDX-License-Identifier: MIT
 *
 * Sources of the modelled behaviour:
 *  - register numbers and fields: the driver's own tdfxdefs.h and
 *    tdfx_priv.h (xf86-video-tdfx 1.5.0), cross-checked with Glide3x h5
 *    incsrc/h3defs.h and h3regs.h in third_party/glide3x (vidProcCfg desktop
 *    bits, configuration space, command FIFO registers);
 *  - the I/O register space (BAR2, 256 ports; VGA registers at B0h-DFh,
 *    which is why the driver sets vgaHW's PIOOffset = BAR2 - 300h) and the
 *    memory-mapped copy at BAR0 + 0;
 *  - the command FIFO packet formats (packet 0 NOP/JMP_LOCAL, packet 1
 *    register runs, packet 2 2D register mask, packet 4 masked runs) as
 *    tdfx_priv.h's SSTCP_* definitions encode them, consumed from video
 *    memory between the read pointer and the first unwritten header;
 *  - the 2D engine (screen-to-screen blit, rectangle fill with mono 8x8
 *    pattern, host-to-screen 1 bpp expansion through the launch area,
 *    ROP3, clip0/clip1, blit directions) as tdfx_accel.c programs it;
 *  - fx-tdfxall: the slave VSA-100 dies of a Voodoo5 board as functions 1-3
 *    of the master's device (Glide3x h5 minihwc.c:1779-1811 reads their
 *    configuration as pciGetConfigData(deviceNum | chip << 13); the DDX's
 *    TDFXFindChips counts the functions on the same bus/device), with the
 *    SLI/AA configuration registers of tdfxdefs.h:234-381. Configuration
 *    space only: a slave has no register or memory model, so any slave
 *    mapping or access is a test failure.
 * The model executes commands on a private video memory so that the tests
 * compare pixels with an independent software reference. It is a test
 * double, never evidence about silicon. */
#ifndef TDFX_DDX_MODEL_H
#define TDFX_DDX_MODEL_H
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "tdfx_port.h"

#define CHIP_BAR0 0xE0000000u   /* registers, 32 MiB */
#define CHIP_REGWIN_BYTES 0x2000000u   /* BAR0 register window (fx-integfix11: reserved whole) */
#define CHIP_REGWIN_SHADOW 4096u       /* its accessible first page */
#define CHIP_BAR1 0xE8000000u   /* linear frame buffer */
#define CHIP_IO 0xD000u         /* I/O registers, 256 ports */
#define R_STATUS 0x00u
#define R_LFBMEMORYCONFIG 0x0cu
#define R_MISCINIT0 0x10u
#define R_MISCINIT1 0x14u
#define R_DRAMINIT0 0x18u
#define R_DRAMINIT1 0x1cu
#define R_VGAINIT0 0x28u
#define R_PLLCTRL0 0x40u
#define R_DACMODE 0x4cu
#define R_DACADDR 0x50u
#define R_DACDATA 0x54u
#define R_VIDPROCCFG 0x5cu
#define R_HWCURPATADDR 0x60u
#define R_HWCURLOC 0x64u
#define R_HWCURC0 0x68u
#define R_HWCURC1 0x6cu
#define R_VIDSCREENSIZE 0x98u
#define R_VIDDESKTOPSTARTADDR 0xe4u
#define R_VIDDESKTOPOVERLAYSTRIDE 0xe8u
#define F_BASEADDR0 0x20u
#define F_BASESIZE0 0x24u
#define F_RDPTRL0 0x2cu
#define F_DEPTH0 0x44u
#define CURSOR_EN (1u << 27)
#define CHIP_BAD(c, ...) do { if (!(c)->bad_access) snprintf((c)->bad_what, sizeof((c)->bad_what), __VA_ARGS__); (c)->bad_access = true; } while (0)
enum { T_PORT_W = 1, T_PORT_R, T_MMIO_W, T_MMIO_R, T_DELAY, T_FIFO };
struct chip_event { uint8_t kind, width; uint32_t reg, value; };
struct chip {
    uint16_t device, subdevice;
    uint32_t vram_bytes;
    uint32_t io[64];             /* I/O registers 00h-FFh as dwords (B0h-DFh: VGA) */
    uint32_t fifo[64];           /* command FIFO / AGP registers at 80000h */
    uint32_t r2d[128];           /* 2D registers at 100000h (launch area 80h, pattern 100h) */
    /* fx-tdfxfin Part 11: VSA-100 3D registers at 200000h that the original
     * SLI/AA state transaction reads back (sliCtrl, aaCtrl, chipMask) */
    uint32_t r3d[256];
    uint32_t dac[512];
    uint32_t config[64];
    /* fx-tdfxall: slave dies (die_config[1..3]; function 0 is config[]),
     * die_mask bit n = function n answers; alias_functions: a single-function
     * device that answers every function number with function 0. */
    uint32_t die_config[4][64];
    unsigned die_mask, die_reads;
    bool alias_functions;
    /* VGA */
    uint8_t misc, sr_index, sr[256], cr_index, cr[256], gr_index, gr[256], ar_index, ar[32];
    bool ar_data;
    uint8_t pel_mask, pal[768];
    unsigned pal_read, pal_write, pal_read_phase, pal_write_phase;
    /* fx-integfix11: BAR0 is a 32 MiB register window. It is reserved as one
     * (chip_regwin) so no other object can lie inside it: the shared server
     * treats a staging buffer inside the register window as device memory
     * (xddx/server.c device_buffer, fx-ddxmga), and with a 4 KiB stand-in the
     * 32-bit build's heap followed it, so XAA's malloc'd scanline buffers
     * took MMIO writes. The first 4 KiB stay accessible as before; the rest
     * faults on any direct access. */
    uint8_t *vram, vga[0x10000], *regwin;
    /* command FIFO consumption */
    uint32_t rdptr;
    /* host data of the current host-to-screen command */
    struct chip_host { bool active; int x, y, w, h, row, skip; unsigned words, word; } host;
    /* behaviour switches */
    bool hang_engine, rom_present, config_absent, recover_on_reset, dead_misc;
    uint8_t rom[0x10000];
    /* picture evidence: writes that change or interrupt the scanout */
    unsigned pll_writes, dacmode_changes, vidcfg_changes, geometry_changes, vgainit_changes, palette_writes,
        vga_crtc_changes, vga_seq_changes, vga_misc_writes, lfbcfg_writes, dram_writes;
    /* observation */
    uint64_t now_us, delay_us;
    unsigned status_reads, delays, commands, packets, jumps, host_words, pixels, flushes;
    unsigned maps[3], unmaps[3], live_allocs, config_reads;
    bool bad_access, bad_map, out_of_bounds;
    char bad_what[96];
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

/* ---- the 2D engine ---- */
static unsigned chip_format_bytes(uint32_t format)
{
    switch ((format >> 16) & 7) { case 1: return 1; case 3: return 2; case 4: return 3; case 5: return 4; default: return 0; }
}
static uint32_t chip_rop3(unsigned rop, uint32_t p, uint32_t s, uint32_t d)
{
    uint32_t out = 0;
    for (unsigned b = 0; b < 32; b++) {
        unsigned i = (p >> b & 1u) << 2 | (s >> b & 1u) << 1 | (d >> b & 1u);
        out |= (uint32_t)(rop >> i & 1u) << b;
    }
    return out;
}
static bool chip_clip(const struct chip *c, uint32_t cmd, int x, int y)
{
    uint32_t lo = c->r2d[cmd & (1u << 23) ? 0x13 : 0x02], hi = c->r2d[cmd & (1u << 23) ? 0x14 : 0x03];
    int minx = (int)(lo & 0x1fff), miny = (int)(lo >> 16 & 0x1fff), maxx = (int)(hi & 0x1fff), maxy = (int)(hi >> 16 & 0x1fff);
    return x >= minx && x < maxx && y >= miny && y < maxy;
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
/* One destination pixel with source s and pattern p. */
static void chip_pixel(struct chip *c, uint32_t cmd, int x, int y, uint32_t p, uint32_t s)
{
    uint32_t fmt = c->r2d[0x05];
    unsigned bytes = chip_format_bytes(fmt);
    if (!bytes) { CHIP_BAD(c, "dst format 0x%x", fmt); return; }
    if (!chip_clip(c, cmd, x, y)) return;
    if (x < 0 || y < 0) return;
    uint32_t at = (c->r2d[0x04] & 0xffffffu) + (uint32_t)y * (fmt & 0x3fffu) + (uint32_t)x * bytes;
    uint32_t d = chip_px_read(c, at, bytes);
    uint32_t mask = bytes == 4 ? ~0u : (1u << (8 * bytes)) - 1;
    chip_px_write(c, at, bytes, chip_rop3(cmd >> 24, p, s, d) & mask);
    c->pixels++;
}
static bool chip_pattern_bit(const struct chip *c, uint32_t cmd, int x, int y)
{
    unsigned row = (unsigned)(y + (int)(cmd >> 20 & 7)) & 7, col = (unsigned)(x + (int)(cmd >> 17 & 7)) & 7;
    uint32_t bits = row < 4 ? c->r2d[0x11] >> (8 * row) : c->r2d[0x12] >> (8 * (row - 4));
    return bits >> (7 - col) & 1u; /* leftmost pixel in the most significant bit */
}
static void chip_command(struct chip *c)
{
    uint32_t cmd = c->r2d[0x1c];
    unsigned op = cmd & 0xf;
    int w = (int)(c->r2d[0x1a] & 0x1fff), h = (int)(c->r2d[0x1a] >> 16 & 0x1fff);
    int dx = (int)(c->r2d[0x1b] & 0x1fff), dy = (int)(c->r2d[0x1b] >> 16 & 0x1fff);
    int sx = (int)(c->r2d[0x17] & 0x1fff), sy = (int)(c->r2d[0x17] >> 16 & 0x1fff);
    uint32_t fore = c->r2d[0x19], back = c->r2d[0x18];
    c->commands++;
    if (op == 0) return; /* NOP */
    if (op == 5) {        /* rectangle fill, optionally through the mono pattern */
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            uint32_t p = fore;
            if (cmd & (1u << 13)) {
                bool bit = chip_pattern_bit(c, cmd, dx + i, dy + j);
                if (!bit && (cmd & (1u << 16))) continue;
                p = bit ? fore : back;
            }
            chip_pixel(c, cmd, dx + i, dy + j, p, fore);
        }
        return;
    }
    if (op == 1) {        /* screen to screen, in the programmed directions */
        int xs = cmd & (1u << 14) ? -1 : 1, ys = cmd & (1u << 15) ? -1 : 1;
        uint32_t sf = c->r2d[0x15];
        unsigned sb = chip_format_bytes(sf);
        if (sb != chip_format_bytes(c->r2d[0x05])) { CHIP_BAD(c, "blit format 0x%x/0x%x", sf, c->r2d[0x05]); return; }
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            int x = sx + xs * i, y = sy + ys * j;
            uint32_t s = chip_px_read(c, (c->r2d[0x0d] & 0xffffffu) + (uint32_t)y * (sf & 0x3fffu) + (uint32_t)x * sb, sb);
            chip_pixel(c, cmd, dx + xs * i, dy + ys * j, fore, s);
        }
        return;
    }
    if (op == 3) {        /* host to screen: 1 bpp rows arrive through the launch area */
        uint32_t sf = c->r2d[0x15];
        if ((sf >> 16) & 7) { CHIP_BAD(c, "host source format 0x%x", sf); return; }
        c->host = (struct chip_host){true, dx, dy, w, h, 0, sx & 31, (sf & 0x3fffu) / 4, 0};
        if (!c->host.words || !w || !h) c->host.active = false;
        return;
    }
    CHIP_BAD(c, "2D command 0x%x", cmd);
}
static void chip_launch(struct chip *c, uint32_t v)
{
    uint32_t cmd = c->r2d[0x1c];
    if ((cmd & 0xf) != 3 || !c->host.active) {
        /* writes to the launch area of other commands give dstXY and go */
        c->r2d[0x1b] = v;
        chip_command(c);
        return;
    }
    c->host_words++;
    struct chip_host *s = &c->host;
    for (unsigned b = 0; b < 32; b++) {
        int bit = (int)(s->word * 32 + b) - s->skip;
        if (bit >= 0 && bit < s->w) {
            unsigned byte = b >> 3, inbit = 7 - (b & 7);
            bool on = (v >> (8 * byte + inbit)) & 1u;
            if (on || !(cmd & (1u << 16)))
                chip_pixel(c, cmd, s->x + bit, s->y + s->row, c->r2d[0x19], on ? c->r2d[0x19] : c->r2d[0x18]);
        }
    }
    if (++s->word == s->words) { s->word = 0; if (++s->row == s->h) s->active = false; }
}
static void chip_2d_write(struct chip *c, unsigned index, uint32_t v)
{
    if (index >= 0x20 && index < 0x40) { chip_launch(c, v); return; }
    if (index >= 128) { CHIP_BAD(c, "2D register %u", index); return; }
    c->r2d[index] = v;
    if (index == 0x1c && (v & (1u << 8))) chip_command(c);
}

/* ---- command FIFO 0 ---- */
static bool chip_fifo_on(const struct chip *c) { return c->fifo[F_BASESIZE0 / 4] & (1u << 8); }
static uint32_t chip_fifo_word(struct chip *c, uint32_t at)
{
    if (at > c->vram_bytes - 4 || (at & 3)) { c->out_of_bounds = true; return 0; }
    uint32_t v; memcpy(&v, c->vram + at, 4);
    return v;
}
static void chip_fifo_eat(struct chip *c, uint32_t at) { uint32_t z = 0; if (at <= c->vram_bytes - 4) memcpy(c->vram + at, &z, 4); }
static void chip_3d_write(struct chip *c, unsigned index, uint32_t v)
{
    if (index != 0x48) CHIP_BAD(c, "3D register 0x%x <- 0x%x", index, v); /* nopCMD only */
}
/* Consume complete packets from the read pointer; a zero header has not
 * been written yet. Consumed words are cleared (as a later lap rewrites them). */
static void chip_fifo_run(struct chip *c)
{
    if (!chip_fifo_on(c) || c->hang_engine) return;
    uint32_t base = c->fifo[F_BASEADDR0 / 4] << 12, size = ((c->fifo[F_BASESIZE0 / 4] & 0xff) + 1) << 12;
    for (unsigned guard = 0; guard < (1u << 20); guard++) {
        uint32_t p = c->rdptr;
        if (p < base || p >= base + size) { CHIP_BAD(c, "FIFO read pointer 0x%x outside 0x%x+0x%x", p, base, size); return; }
        uint32_t h = chip_fifo_word(c, p);
        if (!h) return;
        unsigned type = h & 7, n = 1;
        chip_trace(c, T_FIFO, 32, p, h);
        c->packets++;
        if (type == 0) {
            unsigned func = h >> 3 & 7;
            chip_fifo_eat(c, p);
            if (func == 3) { c->rdptr = ((h >> 6) & 0x7fffffu) << 2; c->jumps++; continue; }
            if (func != 0) { CHIP_BAD(c, "packet 0 function %u", func); return; }
        } else if (type == 1) {
            unsigned reg = h >> 3 & 0x3ff, words = h >> 16;
            bool inc = h & (1u << 15), twod = h & (1u << 14);
            for (unsigned i = 0; i < words; i++) {
                uint32_t v = chip_fifo_word(c, p + 4 * (1 + i));
                if (twod) chip_2d_write(c, reg + (inc ? i : 0), v); else chip_3d_write(c, reg + (inc ? i : 0), v);
                chip_fifo_eat(c, p + 4 * (1 + i));
            }
            n += words;
        } else if (type == 2) {
            uint32_t mask = h >> 3;
            for (unsigned b = 0; b < 29; b++) if (mask >> b & 1u) {
                uint32_t v = chip_fifo_word(c, p + 4 * n);
                chip_fifo_eat(c, p + 4 * n);
                chip_2d_write(c, 2 + b, v);
                n++;
            }
        } else if (type == 4) {
            unsigned reg = h >> 3 & 0x3ff, mask = h >> 15 & 0x3fff;
            bool twod = h & (1u << 14);
            for (unsigned b = 0; b < 14; b++) if (mask >> b & 1u) {
                uint32_t v = chip_fifo_word(c, p + 4 * n);
                chip_fifo_eat(c, p + 4 * n);
                if (twod) chip_2d_write(c, reg + b, v); else chip_3d_write(c, reg + b, v);
                n++;
            }
        } else { CHIP_BAD(c, "packet type %u", type); return; }
        chip_fifo_eat(c, p);
        c->rdptr = p + 4 * n;
    }
}

/* ---- VGA ---- */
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
    case 0x3c6: return c->pel_mask;
    case 0x3c7: return 0;
    case 0x3c8: return (uint8_t)c->pal_write;
    case 0x3c9: { uint8_t v = c->pal[(c->pal_read & 255) * 3 + c->pal_read_phase]; if (++c->pal_read_phase == 3) { c->pal_read_phase = 0; c->pal_read++; } return v; }
    case 0x3c2: return 0x10;
    case 0x3c3: return 1;
    default: return 0xff;
    }
}
static void chip_vga_out(struct chip *c, uint16_t port, uint8_t v)
{
    switch (port) {
    case 0x3c2: c->misc = v; c->vga_misc_writes++; break;
    case 0x3c3: break; /* wake-up */
    case 0x3c4: c->sr_index = v; break;
    case 0x3c5: if (c->sr[c->sr_index] != v) c->vga_seq_changes++; c->sr[c->sr_index] = v; break;
    case 0x3d4: case 0x3b4: c->cr_index = v; break;
    case 0x3d5: case 0x3b5: if (c->cr[c->cr_index] != v) c->vga_crtc_changes++; c->cr[c->cr_index] = v; break;
    case 0x3ce: c->gr_index = v; break;
    case 0x3cf: c->gr[c->gr_index] = v; break;
    case 0x3c0: if (c->ar_data) c->ar[c->ar_index & 31] = v; else c->ar_index = v; c->ar_data = !c->ar_data; break;
    case 0x3c6: c->pel_mask = v; break;
    case 0x3c7: c->pal_read = v; c->pal_read_phase = 0; break;
    case 0x3c8: c->pal_write = v; c->pal_write_phase = 0; break;
    case 0x3c9: c->palette_writes++; c->pal[(c->pal_write & 255) * 3 + c->pal_write_phase] = v;
        if (++c->pal_write_phase == 3) { c->pal_write_phase = 0; c->pal_write++; } break;
    default: break;
    }
}

/* ---- I/O registers (BAR2 ports and BAR0 + 0..FFh) ---- */
static uint32_t chip_io_read(struct chip *c, uint32_t off)
{
    if (c->dead_misc && off == R_MISCINIT0) return UINT32_MAX;
    unsigned dw = off >> 2;
    if (off == R_STATUS) {
        chip_fifo_run(c);
        c->status_reads++;
        return c->hang_engine ? (1u << 9) | (1u << 10) : 0x1fu;
    }
    if (off == R_DACDATA) return c->dac[c->io[R_DACADDR / 4] & 511];
    return c->io[dw];
}
static void chip_io_write(struct chip *c, uint32_t off, uint32_t v)
{
    unsigned dw = off >> 2;
    uint32_t old = c->io[dw];
    switch (off) {
    case R_STATUS: return; /* read-only */
    case R_MISCINIT0:
        if (c->recover_on_reset && (v & 0x23u) == 0x23u) {
            c->hang_engine = false;
            memset(c->r2d, 0, sizeof(c->r2d));
        }
        break;
    case R_PLLCTRL0: c->pll_writes++; break;
    case R_DACMODE: if (old != v) c->dacmode_changes++; break;
    case R_VIDPROCCFG: if ((old ^ v) & ~CURSOR_EN) c->vidcfg_changes++; break;
    case R_VIDSCREENSIZE: case R_VIDDESKTOPSTARTADDR: case R_VIDDESKTOPOVERLAYSTRIDE: if (old != v) c->geometry_changes++; break;
    case R_VGAINIT0: if (old != v) c->vgainit_changes++; break;
    case R_LFBMEMORYCONFIG: c->lfbcfg_writes++; break;
    case R_DRAMINIT0: case R_DRAMINIT1: case R_MISCINIT1: c->dram_writes++; break;
    case R_DACADDR: v &= 511; break;
    case R_DACDATA: c->palette_writes++; c->dac[c->io[R_DACADDR / 4] & 511] = v & 0xffffff; return;
    default: break;
    }
    c->io[dw] = v;
}
static bool chip_io_vga(uint32_t off) { return off >= 0xb0 && off < 0xe0; }

/* ---- platform services ---- */
static bool chip_legacy_vga(uint16_t port) { return port >= 0x3b0 && port < 0x3e0; }
static uint8_t sv_port_in(void *ctx, uint16_t port)
{
    struct chip *c = ctx;
    uint8_t v;
    if (port >= CHIP_IO && port < CHIP_IO + 256) {
        uint32_t off = port - CHIP_IO;
        v = chip_io_vga(off) ? chip_vga_in(c, (uint16_t)(0x300 + off)) : (uint8_t)(chip_io_read(c, off & ~3u) >> (8 * (off & 3)));
    } else if (chip_legacy_vga(port)) v = chip_vga_in(c, port);
    else if (port == 0x80) { c->flushes++; v = 0xff; }
    else { CHIP_BAD(c, "inb 0x%x", port); v = 0xff; }
    chip_trace(c, T_PORT_R, 8, port, v);
    return v;
}
static void sv_port_out(void *ctx, uint16_t port, uint8_t v)
{
    struct chip *c = ctx;
    chip_trace(c, T_PORT_W, 8, port, v);
    if (port >= CHIP_IO && port < CHIP_IO + 256) {
        uint32_t off = port - CHIP_IO;
        if (chip_io_vga(off)) chip_vga_out(c, (uint16_t)(0x300 + off), v);
        else {
            uint32_t old = c->io[off >> 2], sh = 8 * (off & 3);
            chip_io_write(c, off & ~3u, (old & ~(0xffu << sh)) | (uint32_t)v << sh);
        }
    } else if (chip_legacy_vga(port)) chip_vga_out(c, port, v);
    else CHIP_BAD(c, "outb 0x%x", port);
}
static uint32_t sv_port_in32(void *ctx, uint16_t port)
{
    struct chip *c = ctx;
    uint32_t v = 0xffffffffu;
    if (port >= CHIP_IO && port < CHIP_IO + 256 && !(port & 3) && !chip_io_vga(port - CHIP_IO)) v = chip_io_read(c, port - CHIP_IO);
    else CHIP_BAD(c, "inl 0x%x", port);
    chip_trace(c, T_PORT_R, 32, port, v);
    return v;
}
static void sv_port_out32(void *ctx, uint16_t port, uint32_t v)
{
    struct chip *c = ctx;
    chip_trace(c, T_PORT_W, 32, port, v);
    if (port >= CHIP_IO && port < CHIP_IO + 256 && !(port & 3) && !chip_io_vga(port - CHIP_IO)) chip_io_write(c, port - CHIP_IO, v);
    else CHIP_BAD(c, "outl 0x%x", port);
}
static uint32_t sv_reg_read(void *ctx, uint32_t offset, unsigned width)
{
    struct chip *c = ctx;
    uint32_t v = 0xffffffffu;
    if (offset < 0x100 && chip_io_vga(offset) && width == 8) v = chip_vga_in(c, (uint16_t)(0x300 + offset));
    else if (width != 32 || (offset & 3)) CHIP_BAD(c, "mmio read 0x%x/%u", offset, width);
    else if (offset < 0x100) v = chip_io_read(c, offset);
    else if (offset >= 0x80000 && offset < 0x80100) {
        chip_fifo_run(c);
        v = (offset - 0x80000) == F_RDPTRL0 ? c->rdptr : (offset - 0x80000) == F_DEPTH0 ? 0 : c->fifo[(offset - 0x80000) >> 2];
    } else if (offset >= 0x100000 && offset < 0x100200) v = c->r2d[(offset - 0x100000) >> 2];
    else if (offset >= 0x200000 && offset < 0x200400) v = c->r3d[(offset - 0x200000) >> 2];
    else CHIP_BAD(c, "mmio read 0x%x", offset);
    chip_trace(c, T_MMIO_R, (uint8_t)width, offset, v);
    return v;
}
static void sv_reg_write(void *ctx, uint32_t offset, unsigned width, uint32_t v)
{
    struct chip *c = ctx;
    chip_trace(c, T_MMIO_W, (uint8_t)width, offset, v);
    if (offset < 0x100 && chip_io_vga(offset) && width == 8) { chip_vga_out(c, (uint16_t)(0x300 + offset), (uint8_t)v); return; }
    if (width != 32 || (offset & 3)) { CHIP_BAD(c, "mmio write 0x%x/%u", offset, width); return; }
    if (offset < 0x100) chip_io_write(c, offset, v);
    else if (offset >= 0x80000 && offset < 0x80100) {
        uint32_t r = offset - 0x80000;
        bool was = chip_fifo_on(c);
        c->fifo[r >> 2] = v;
        if (r == F_RDPTRL0) c->rdptr = v;
        if (r == F_BASESIZE0 && !was && chip_fifo_on(c)) {
            /* The chip executes only words the CPU wrote after the FIFO was
             * enabled (hole counting); the model marks the ring unwritten. */
            uint32_t base = c->fifo[F_BASEADDR0 / 4] << 12, size = ((v & 0xff) + 1) << 12;
            if (base <= c->vram_bytes && size <= c->vram_bytes - base) memset(c->vram + base, 0, size);
            else c->out_of_bounds = true;
        }
    } else if (offset >= 0x100000 && offset < 0x100200) chip_2d_write(c, (offset - 0x100000) >> 2, v);
    else if (offset >= 0x200000 && offset < 0x200400) c->r3d[(offset - 0x200000) >> 2] = v;
    else CHIP_BAD(c, "mmio write 0x%x", offset);
}
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    struct chip *c = ctx;
    if (kind == XDDX_MAP_REGISTERS && physical == CHIP_BAR0 && bytes == CHIP_REGWIN_BYTES) { c->maps[kind]++; *out = c->regwin; return 0; }
    if (kind == XDDX_MAP_FRAMEBUFFER && physical == CHIP_BAR1 && bytes == 2 * c->vram_bytes) { c->maps[kind]++; *out = c->vram; return 0; }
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
static int sv_config(void *ctx, unsigned offset, uint32_t *value)
{
    struct chip *c = ctx;
    if (c->config_absent || offset > 252 || (offset & 3)) return -19;
    c->config_reads++;
    *value = c->config[offset / 4];
    return 0;
}
static void sv_log(void *ctx, const char *format, va_list args)
{ struct chip *c = ctx; c->logs++; vsnprintf(c->last_log, sizeof(c->last_log), format, args); if (getenv("TDFX_VERBOSE")) fprintf(stderr, "  log: %s\n", c->last_log); }
static const struct xddx_services chip_services_template = {
    .map = sv_map, .unmap = sv_unmap, .reg_read = sv_reg_read, .reg_write = sv_reg_write,
    .port_in = sv_port_in, .port_out = sv_port_out, .port_in32 = sv_port_in32, .port_out32 = sv_port_out32,
    .delay_us = sv_delay, .now_us = sv_now, .alloc = sv_alloc, .free = sv_free, .rom = sv_rom,
    .config_read = sv_config, .log = sv_log,
};

/* What the picture depends on: the video processor's desktop, the PLL, the
 * DAC mode and CLUT, the VGA core's timing registers and palette. */
struct chip_display {
    uint32_t vidcfg, pll, dacmode, size, start, stride, vgainit0, dac[512];
    uint8_t misc, sr[5], cr[0x1c], ar[21], gr[9], pal[768];
};
__attribute__((unused)) static void chip_display(const struct chip *c, struct chip_display *d)
{
    memset(d, 0, sizeof(*d));
    d->vidcfg = c->io[R_VIDPROCCFG / 4] & ~CURSOR_EN;
    d->pll = c->io[R_PLLCTRL0 / 4]; d->dacmode = c->io[R_DACMODE / 4];
    d->size = c->io[R_VIDSCREENSIZE / 4]; d->start = c->io[R_VIDDESKTOPSTARTADDR / 4];
    d->stride = c->io[R_VIDDESKTOPOVERLAYSTRIDE / 4]; d->vgainit0 = c->io[R_VGAINIT0 / 4];
    memcpy(d->dac, c->dac, sizeof(d->dac));
    d->misc = c->misc;
    memcpy(d->sr, c->sr, sizeof(d->sr)); memcpy(d->cr, c->cr, sizeof(d->cr));
    memcpy(d->ar, c->ar, sizeof(d->ar)); memcpy(d->gr, c->gr, sizeof(d->gr));
    memcpy(d->pal, c->pal, sizeof(d->pal));
}

/* A booted adapter in a VBE linear mode set by the firmware. */
__attribute__((unused)) static void chip_init(struct chip *c, uint16_t device, uint16_t subdevice, uint32_t vram_bytes)
{
    uint8_t *vram = c->vram, *regwin = c->regwin;
    struct chip_event *trace = c->trace;
    unsigned capacity = c->capacity;
    memset(c, 0, sizeof(*c));
    c->trace = trace; c->capacity = capacity;
    if (!regwin) {
        void *window = mmap(NULL, CHIP_REGWIN_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (window == MAP_FAILED || mprotect(window, CHIP_REGWIN_SHADOW, PROT_READ | PROT_WRITE)) abort();
        regwin = window;
    }
    memset(regwin, 0, CHIP_REGWIN_SHADOW);
    c->regwin = regwin;
    c->device = device; c->subdevice = subdevice; c->vram_bytes = vram_bytes;
    c->vram = vram ? realloc(vram, vram_bytes) : malloc(vram_bytes);
    if (!c->vram) abort();
    for (uint32_t i = 0; i < vram_bytes; i++) c->vram[i] = (uint8_t)(i * 7 + 3);
    c->config[0] = 0x121au | (uint32_t)device << 16;
    c->config[1] = 0x02100007u;
    c->config[2] = 0x03000001u;
    c->config[4] = CHIP_BAR0;
    c->config[5] = CHIP_BAR1 | 8u;
    c->config[6] = CHIP_IO | 1u;
    c->config[11] = 0x121au | (uint32_t)subdevice << 16;
    c->config[16] = 0x00000c00u; /* initEnable as a BIOS leaves it */
    c->config[18] = 0x000000a5u;
    /* memory straps: Banshee/Voodoo3 16 MiB SGRAM (8 x 16 Mbit), VSA-100
     * 32 MiB (8 chips, 1 Mbit-unit parts, 4 banks): TDFXCountRam */
    c->io[R_DRAMINIT0 / 4] = device <= 5 ? (1u << 26) | (1u << 27) : (1u << 26) | (1u << 30);
    c->io[R_DRAMINIT1 / 4] = 0x00101031u;
    c->io[R_MISCINIT1 / 4] = 0x01000000u;
    c->io[R_LFBMEMORYCONFIG / 4] = 0x000a2200u;
    c->ar[0x10] = 0x01; /* graphics mode */
    c->misc = 0xe3; c->pel_mask = 0xff;
    for (unsigned i = 0; i < 0x19; i++) c->cr[i] = (uint8_t)(0x40 + i);
    c->cr[0x11] = 0x8e;
    c->sr[0] = 3; c->sr[1] = 0x01; c->sr[2] = 0x0f; c->sr[4] = 0x0e;
    for (unsigned i = 0; i < 512; i++) c->dac[i] = (uint32_t)(i * 0x010203u) & 0xffffff;
    for (unsigned i = 0; i < 768; i++) c->pal[i] = (uint8_t)(i & 63);
}
/* fx-tdfxall: configuration dword of function fn of the board. */
__attribute__((unused)) static uint32_t chip_function_config(struct chip *c, unsigned fn, unsigned offset)
{
    if (offset > 252 || (offset & 3)) { CHIP_BAD(c, "config offset %x", offset); return UINT32_MAX; }
    if (!fn || c->alias_functions) return c->config[offset / 4];
    if (fn > 7 || !(c->die_mask & (1u << fn))) return UINT32_MAX; /* master abort */
    c->die_reads++;
    return c->die_config[fn][offset / 4];
}
/* A slave die as a powered-up Voodoo5 board presents it: same identity as
 * the master, its own BAR window, no snooping, SLI or AA enabled. */
__attribute__((unused)) static void chip_add_die(struct chip *c, unsigned fn)
{
    memcpy(c->die_config[fn], c->config, sizeof(c->config));
    c->die_config[fn][4] = CHIP_BAR0 + 0x2000000u * fn;
    c->die_config[fn][5] = (CHIP_BAR1 + 0x4000000u * fn) | 8u;
    c->die_config[fn][16] = 0;
    c->die_config[fn][32] = c->die_config[fn][35] = c->die_config[fn][37] = 0;
    c->die_mask |= 1u << fn;
}
__attribute__((unused)) static void chip_firmware_mode(struct chip *c, unsigned width, unsigned height, unsigned bpp, unsigned pitch)
{
    unsigned format = bpp == 8 ? 0 : bpp == 16 ? 1 : bpp == 24 ? 2 : 3;
    c->io[R_VIDPROCCFG / 4] = 1u | (1u << 7) | (format << 18) | (bpp > 8 ? 1u << 10 : 0);
    c->io[R_VIDDESKTOPOVERLAYSTRIDE / 4] = pitch;
    c->io[R_VIDDESKTOPSTARTADDR / 4] = 0;
    c->io[R_VIDSCREENSIZE / 4] = width | height << 12;
    c->io[R_PLLCTRL0 / 4] = 0x00003c25u;
    c->io[R_DACMODE / 4] = 0;
    c->io[R_VGAINIT0 / 4] = 0x00001140u;
    c->io[R_HWCURPATADDR / 4] = 0x00ff0000u;
}
#endif
