/* Register-level model of the S3 ViRGE family for the DDX port host tests.
 * SPDX-License-Identifier: MIT
 *
 * Sources of the modelled behaviour:
 *  - register addresses and engine opcode bits: xf86-video-s3virge 1.10.4
 *    src/s3v_macros.h, src/regs3v.h, src/newmmio.h (the S3 86C325 data book
 *    numbering, https://vgamuseum.info/images/doc/s3/virge.pdf sections 15,
 *    19 and 22);
 *  - VGA sequencer/CRTC/attribute/DAC access rules: the same data book's VGA
 *    register chapter (index/data pairs, attribute flip-flop reset by input
 *    status 1, three-phase DAC data);
 *  - raster operations: the 8-bit ROP3 index (pattern, source, destination)
 *    that xorg-server's xaarop.h names (ROP_S 0xCC, ROP_P 0xF0, ROP_DSx 0x66).
 * The model executes 2D commands on a private video memory, so the tests can
 * compare pixels with an independent software reference. It is a test
 * double, never evidence about silicon. */
#ifndef S3VIRGE_DDX_MODEL_H
#define S3VIRGE_DDX_MODEL_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s3v_port.h"

#define CHIP_BAR0 0xE0000000u
#define CHIP_GUARD 4096u
enum { T_PORT_W = 1, T_PORT_R, T_MMIO_W, T_MMIO_R, T_DELAY, T_DATA };
struct chip_event { uint8_t kind, width; uint32_t reg, value; };
struct chip {
    uint16_t device;
    uint32_t vram_bytes;
    uint8_t misc, enable, feature;
    uint8_t sr_index, sr[256], cr_index, cr[256], gr_index, gr[256];
    uint8_t ar_index, ar[32];
    bool ar_data; /* attribute flip-flop: next write is data */
    uint8_t dac_mask, dac_read, dac_write, dac[768];
    unsigned dac_read_phase, dac_write_phase;
    uint8_t cursor_fg[4], cursor_bg[4];
    unsigned fg_at, bg_at, fg_writes, bg_writes;
    uint32_t mmio[0x10000 / 4];
    uint8_t *vram, *regwin, vga[0x10000], rom[1024];
    /* behaviour switches */
    bool hang_engine, no_retrace, rom_missing, refuse_vga_map;
    unsigned hang_after_data_dwords; /* fault after an already written native seed */
    /* observation */
    uint64_t now_us, delay_us;
    unsigned st01_reads, status_reads, delays, commands, data_dwords;
    unsigned maps[3], unmaps[3], live_allocs, logs;
    bool out_of_bounds, bad_access, bad_map;
    struct chip_event *trace;
    unsigned events, capacity;
    bool tracing;
    /* CPU-data operation in flight */
    struct { bool active; uint32_t cmd; int x, y, w, h, row; unsigned need, have; uint32_t words[1024]; } cpu;
    char last_log[200];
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
/* FNV-1a over the write/delay sequence: the order the chip is programmed in. */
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
static unsigned chip_bpp_bytes(uint32_t cmd) { return ((cmd >> 2) & 7) + 1; }
static uint32_t chip_pixel_read(struct chip *c, uint32_t at, unsigned bytes)
{
    if (at > c->vram_bytes - bytes) { c->out_of_bounds = true; return 0; }
    uint32_t v = 0;
    memcpy(&v, c->vram + at, bytes);
    return v;
}
static void chip_pixel_write(struct chip *c, uint32_t at, unsigned bytes, uint32_t v)
{
    if (at > c->vram_bytes - bytes) { c->out_of_bounds = true; return; }
    memcpy(c->vram + at, &v, bytes);
}
static uint32_t chip_rop3(unsigned rop, uint32_t p, uint32_t s, uint32_t d)
{
    uint32_t out = 0;
    for (unsigned i = 0; i < 8; i++) {
        if (!(rop & (1u << i))) continue;
        out |= ((i & 4) ? p : ~p) & ((i & 2) ? s : ~s) & ((i & 1) ? d : ~d);
    }
    return out;
}
/* One destination pixel of the current BitBLT. i/j count from the start
 * corner in the direction the opcode gives. */
static void chip_blit_pixel(struct chip *c, uint32_t cmd, int i, int j, bool have_source, uint32_t source, bool transparent)
{
    unsigned bytes = chip_bpp_bytes(cmd);
    int dx0 = (int)(c->mmio[0xA50C / 4] >> 16), dy0 = (int)(c->mmio[0xA50C / 4] & 0xffff);
    int sx0 = (int)(c->mmio[0xA508 / 4] >> 16), sy0 = (int)(c->mmio[0xA508 / 4] & 0xffff);
    int xdir = (cmd & 0x2000000) ? 1 : -1, ydir = (cmd & 0x4000000) ? 1 : -1;
    int x = dx0 + xdir * i, y = dy0 + ydir * j;
    uint32_t dstride = c->mmio[0xA4E4 / 4] >> 16, sstride = c->mmio[0xA4E4 / 4] & 0xffff;
    if (cmd & 2) { /* hardware clipping */
        int left = (int)(c->mmio[0xA4DC / 4] >> 16), right = (int)(c->mmio[0xA4DC / 4] & 0xffff);
        int top = (int)(c->mmio[0xA4E0 / 4] >> 16), bottom = (int)(c->mmio[0xA4E0 / 4] & 0xffff);
        if (x < left || x > right || y < top || y > bottom) return;
    }
    if (transparent) return;
    uint32_t dest_at = c->mmio[0xA4D8 / 4] + (uint32_t)y * dstride + (uint32_t)x * bytes;
    uint32_t d = chip_pixel_read(c, dest_at, bytes), s = source, p = 0;
    if (!have_source) {
        int sx = sx0 + xdir * i, sy = sy0 + ydir * j;
        s = chip_pixel_read(c, c->mmio[0xA4D4 / 4] + (uint32_t)sy * sstride + (uint32_t)sx * bytes, bytes);
    }
    if (cmd & 0x100) { /* mono pattern, screen origin, MSB leftmost */
        uint64_t pattern = (uint64_t)c->mmio[0xA4EC / 4] << 32 | c->mmio[0xA4E8 / 4];
        unsigned row = (unsigned)(pattern >> (8 * (y & 7))) & 255;
        p = (row & (0x80u >> (x & 7))) ? c->mmio[0xA4F4 / 4] : c->mmio[0xA4F0 / 4];
    }
    chip_pixel_write(c, dest_at, bytes, chip_rop3((cmd >> 17) & 255, p, s, d));
}
static void chip_cpu_row(struct chip *c)
{
    uint32_t cmd = c->cpu.cmd;
    unsigned bytes = chip_bpp_bytes(cmd);
    const uint8_t *row = (const uint8_t *)c->cpu.words;
    for (int i = 0; i < c->cpu.w; i++) {
        if (cmd & 0x40) { /* mono source, MSB first */
            bool bit = row[i / 8] & (0x80u >> (i & 7));
            chip_blit_pixel(c, cmd, i, c->cpu.row, true, bit ? c->mmio[0xA4FC / 4] : c->mmio[0xA4F8 / 4],
                            !bit && (cmd & 0x200));
        } else {
            uint32_t v = 0;
            memcpy(&v, row + (size_t)i * bytes, bytes);
            chip_blit_pixel(c, cmd, i, c->cpu.row, true, v, false);
        }
    }
    c->cpu.have = 0;
    if (++c->cpu.row == c->cpu.h) c->cpu.active = false;
}
static void chip_execute(struct chip *c)
{
    uint32_t cmd = c->mmio[0xA500 / 4];
    if ((cmd >> 27) != 0 || !(cmd & 0x20)) return; /* BitBLT with DRAW only */
    c->commands++;
    int w = (int)(c->mmio[0xA504 / 4] >> 16) + 1, h = (int)(c->mmio[0xA504 / 4] & 0x7ff);
    if (c->hang_engine) return;
    if (cmd & 0x80) { /* CPU data follows through the image transfer area */
        if (c->cpu.active) c->bad_access = true;
        c->cpu.active = true; c->cpu.cmd = cmd; c->cpu.w = w; c->cpu.h = h; c->cpu.row = 0; c->cpu.have = 0;
        c->cpu.need = (cmd & 0x40) ? (unsigned)(w + 31) / 32 : ((unsigned)w * chip_bpp_bytes(cmd) + 3) / 4;
        if (c->cpu.need > 1024 || !(cmd & 0x4000000) || !(cmd & 0x2000000) || (cmd & 0xc00) != 0x800) c->bad_access = true;
        return;
    }
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) chip_blit_pixel(c, cmd, i, j, false, 0, false);
}
static uint8_t chip_status1(struct chip *c)
{
    c->st01_reads++;
    c->ar_data = false;
    if (c->no_retrace) return 0;
    return (c->st01_reads / 3) & 1 ? 0x09 : 0x00;
}
static uint8_t chip_vga_read(struct chip *c, unsigned port)
{
    unsigned crtc = (c->misc & 1) ? 0x3D4 : 0x3B4;
    switch (port) {
    case 0x3C0: return c->ar_index;
    case 0x3C1: return c->ar[c->ar_index & 31];
    case 0x3C2: return 0x10;
    case 0x3C3: return c->enable;
    case 0x3C4: return c->sr_index;
    case 0x3C5: return c->sr[c->sr_index];
    case 0x3C6: return c->dac_mask;
    case 0x3C7: return 0;
    case 0x3C8: return c->dac_write;
    case 0x3C9: {
        uint8_t v = c->dac[c->dac_read * 3 + c->dac_read_phase];
        if (++c->dac_read_phase == 3) { c->dac_read_phase = 0; c->dac_read++; }
        return v;
    }
    case 0x3CA: return c->feature;
    case 0x3CC: return c->misc;
    case 0x3CE: return c->gr_index;
    case 0x3CF: return c->gr[c->gr_index];
    default:
        if (port == crtc) return c->cr_index;
        if (port == crtc + 1) {
            if (c->cr_index == 0x45) c->fg_at = c->bg_at = 0; /* cursor colour stack pointer */
            return c->cr[c->cr_index];
        }
        if (port == crtc + 6) return chip_status1(c);
        c->bad_access = true;
        return 0xff;
    }
}
static void chip_vga_write(struct chip *c, unsigned port, uint8_t v)
{
    unsigned crtc = (c->misc & 1) ? 0x3D4 : 0x3B4;
    switch (port) {
    case 0x3C0:
        if (!c->ar_data) c->ar_index = v; else c->ar[c->ar_index & 31] = v;
        c->ar_data = !c->ar_data;
        break;
    case 0x3C2: c->misc = v; break;
    case 0x3C3: c->enable = v; break;
    case 0x3C4: c->sr_index = v; break;
    case 0x3C5: c->sr[c->sr_index] = v; break;
    case 0x3C6: c->dac_mask = v; break;
    case 0x3C7: c->dac_read = v; c->dac_read_phase = 0; break;
    case 0x3C8: c->dac_write = v; c->dac_write_phase = 0; break;
    case 0x3C9:
        c->dac[c->dac_write * 3 + c->dac_write_phase] = v;
        if (++c->dac_write_phase == 3) { c->dac_write_phase = 0; c->dac_write++; }
        break;
    case 0x3CE: c->gr_index = v; break;
    case 0x3CF: c->gr[c->gr_index] = v; break;
    default:
        if (port == crtc) c->cr_index = v;
        else if (port == crtc + 1) {
            if (c->cr_index == 0x4A) { c->cursor_fg[c->fg_at++ & 3] = v; c->fg_writes++; }
            else if (c->cr_index == 0x4B) { c->cursor_bg[c->bg_at++ & 3] = v; c->bg_writes++; }
            else c->cr[c->cr_index] = v;
        } else if (port == crtc + 6) c->feature = v;
        else c->bad_access = true;
    }
}
static uint32_t chip_reg_read(void *ctx, uint32_t at, unsigned width)
{
    struct chip *c = ctx;
    uint32_t v;
    c->now_us++;
    if (at >= 0x83B0 && at < 0x83E0) {
        if (width == 32) { c->bad_access = true; return ~0u; }
        v = chip_vga_read(c, at - 0x8000);
        if (width == 16) v |= (uint32_t)chip_vga_read(c, at - 0x8000 + 1) << 8;
    } else if (width != 32 || (at & 3) || at < 0x8000) { c->bad_access = true; v = ~0u; }
    else if (at == 0x8504) { c->status_reads++; v = c->hang_engine ? 0 : 0x2000f000u; }
    else if (at == 0x850C) { c->status_reads++; v = c->hang_engine ? 0 : 16u << 6; }
    else v = c->mmio[at / 4];
    chip_trace(c, T_MMIO_R, width, at, v);
    return v;
}
static void chip_reg_write(void *ctx, uint32_t at, unsigned width, uint32_t v)
{
    struct chip *c = ctx;
    c->now_us++;
    if (at < 0x8000) { /* image transfer */
        if (width != 32 || (at & 3)) { c->bad_access = true; return; }
        chip_trace(c, T_DATA, width, at, v);
        c->data_dwords++;
        if (!c->cpu.active) { c->bad_access = true; return; }
        c->cpu.words[c->cpu.have++] = v;
        if (c->cpu.have == c->cpu.need) chip_cpu_row(c);
        if(c->hang_after_data_dwords && c->data_dwords>=c->hang_after_data_dwords)c->hang_engine=true;
        return;
    }
    chip_trace(c, T_MMIO_W, width, at, v);
    if (at >= 0x83B0 && at < 0x83E0) {
        if (width == 32) { c->bad_access = true; return; }
        chip_vga_write(c, at - 0x8000, (uint8_t)v);
        if (width == 16) chip_vga_write(c, at - 0x8000 + 1, (uint8_t)(v >> 8));
        return;
    }
    if (width != 32 || (at & 3)) { c->bad_access = true; return; }
    if (c->cpu.active) c->bad_access = true; /* an operation began before the last one's data ended */
    c->mmio[at / 4] = v;
    if (at == 0xA50C && (c->mmio[0xA500 / 4] & 1)) chip_execute(c);
}
static uint8_t chip_port_in(void *ctx, uint16_t port)
{
    struct chip *c = ctx;
    c->now_us++;
    uint8_t v = chip_vga_read(c, port);
    chip_trace(c, T_PORT_R, 8, port, v);
    return v;
}
static void chip_port_out(void *ctx, uint16_t port, uint8_t v)
{
    struct chip *c = ctx;
    c->now_us++;
    chip_trace(c, T_PORT_W, 8, port, v);
    chip_vga_write(c, port, v);
}
static int chip_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    struct chip *c = ctx;
    c->maps[kind]++;
    if (kind == XDDX_MAP_REGISTERS && physical == CHIP_BAR0 + 0x1000000u && bytes == 0x10000) *out = c->regwin;
    else if (kind == XDDX_MAP_FRAMEBUFFER && physical == CHIP_BAR0 && bytes == c->vram_bytes) *out = c->vram;
    else if (kind == XDDX_MAP_VGA && physical == 0xA0000 && bytes == 0x10000 && !c->refuse_vga_map) *out = c->vga;
    else { if (!(kind == XDDX_MAP_VGA && c->refuse_vga_map)) c->bad_map = true; return -22; }
    return 0;
}
static void chip_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{
    struct chip *c = ctx;
    c->unmaps[kind]++;
    void *expect = kind == XDDX_MAP_REGISTERS ? (void *)c->regwin : kind == XDDX_MAP_FRAMEBUFFER ? (void *)c->vram : (void *)c->vga;
    if (address != expect) c->bad_map = true;
    (void)bytes;
}
static void chip_delay(void *ctx, unsigned us)
{
    struct chip *c = ctx;
    c->delays++; c->delay_us += us; c->now_us += us;
    chip_trace(c, T_DELAY, 0, 0, us);
}
static uint64_t chip_now(void *ctx) { return ((struct chip *)ctx)->now_us; }
static void *chip_alloc(void *ctx, size_t bytes)
{
    struct chip *c = ctx;
    void *p = malloc(bytes);
    if (p) c->live_allocs++;
    return p;
}
static void chip_free(void *ctx, void *p, size_t bytes)
{
    (void)bytes;
    struct chip *c = ctx;
    if (p) c->live_allocs--;
    free(p);
}
static int chip_rom(void *ctx, uint8_t *out, unsigned bytes)
{
    struct chip *c = ctx;
    if (c->rom_missing || bytes != sizeof(c->rom)) return -5;
    memcpy(out, c->rom, bytes);
    return 0;
}
static void chip_log(void *ctx, const char *format, va_list args)
{
    struct chip *c = ctx;
    c->logs++;
    vsnprintf(c->last_log, sizeof(c->last_log), format, args);
}
static const struct xddx_services chip_services_template = {
    .map=chip_map, .unmap=chip_unmap, .reg_read=chip_reg_read, .reg_write=chip_reg_write,
    .port_in=chip_port_in, .port_out=chip_port_out, .delay_us=chip_delay, .now_us=chip_now,
    .alloc=chip_alloc, .free=chip_free, .rom=chip_rom, .log=chip_log
};

/* Power-on plus a firmware VBE graphics mode: every register the driver
 * saves holds a distinct, recognisable value, so a restore that misses one
 * shows up. cr36 is the strap value that encodes the installed memory. */
static void chip_init(struct chip *c, uint16_t device, uint32_t vram_bytes, uint8_t cr36)
{
    memset(c, 0, sizeof(*c));
    c->device = device; c->vram_bytes = vram_bytes;
    c->vram = calloc(1, vram_bytes + CHIP_GUARD);
    c->regwin = calloc(1, 0x10000);
    if (!c->vram || !c->regwin) abort();
    memset(c->vram + vram_bytes, 0xA5, CHIP_GUARD);
    c->misc = 0xEF; c->enable = 0x01; c->dac_mask = 0xff;
    for (unsigned i = 0; i < 256; i++) { c->sr[i] = (uint8_t)(0x40 + i * 3); c->cr[i] = (uint8_t)(0x11 + i * 5); c->gr[i] = (uint8_t)(i * 7 + 1); }
    for (unsigned i = 0; i < 32; i++) c->ar[i] = (uint8_t)(i | 0x40);
    for (unsigned i = 0; i < 768; i++) c->dac[i] = (uint8_t)(i * 13 & 63);
    for (unsigned i = 0x8180 / 4; i <= 0x820C / 4; i++) c->mmio[i] = 0x01010101u * (i & 255);
    c->sr[0x00] = 0x03; c->sr[0x01] = 0x01; c->sr[0x08] = 0x06;
    c->sr[0x10] = 0x41; c->sr[0x11] = 0x33;      /* MCLK PLL: about 55 MHz */
    c->sr[0x12] = 0x4a; c->sr[0x13] = 0x60; c->sr[0x29] = 0x00;
    c->sr[0x31] = 0x00;                         /* MX: flat panel off */
    c->ar[0x10] = 0x41;                         /* graphics mode */
    c->ar_index = 0x20;                         /* palette address source: display on */
    c->cr[0x11] = 0x8c; c->cr[0x17] = 0xe3;      /* CRTC protected, sync enabled */
    c->cr[0x36] = cr36; c->cr[0x37] = 0x09;
    c->cr[0x38] = 0x48; c->cr[0x39] = 0xa5;      /* extended registers unlocked by the BIOS */
    c->cr[0x45] = 0x00; c->cr[0x53] = 0x00;
    c->cr[0x63] = 0x00; c->cr[0x66] = 0x01; c->cr[0x67] = 0x50;
    c->cr[0x59] = (uint8_t)(CHIP_BAR0 >> 24); c->cr[0x5a] = (uint8_t)(CHIP_BAR0 >> 16);
    c->rom[0] = 0x55; c->rom[1] = 0xaa;
    memcpy(c->rom + 0x40, "S3 86C325 Video BIOS", 20);
}
static void chip_free_all(struct chip *c)
{
    free(c->vram); free(c->regwin); free(c->trace);
    c->vram = c->regwin = NULL; c->trace = NULL;
}
#endif
