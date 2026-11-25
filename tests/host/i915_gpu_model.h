/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: the host model of the Intel gen2/gen3 hardware behind the
 * display owner's lease, shared by tests/host/i915_port_test.c (the port
 * alone) and tests/host/mesa_i915_kernel_test.c (Mesa 7.11.2 i915 through
 * libdrm_intel 2.4.33 into the port). MMIO registers, the GTT, the
 * physically addressed status page (HWS_PGA), the chipset write-buffer
 * flush (I830_HIC), the ring (START/HEAD/TAIL/CTL), the MI commands the
 * port and Mesa emit, the 2D blits, and (i915_gen2_3d.h) the gen2 3D
 * pipeline subset a classic-Mesa frame uses. Command encodings: Linux
 * v6.1.100 gt/intel_gpu_commands.h; ring registers: gt/intel_engine_regs.h;
 * GTT and HIC: drivers/char/agp/intel-agp.h. The model is the evidence
 * boundary: it proves command sequences, ordering, publication and
 * hand-back, not silicon behaviour. */
#ifndef CIUKI_I915_GPU_MODEL_H
#define CIUKI_I915_GPU_MODEL_H
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/intel2d/i915/i915_port.h"
#include "../../src/kernel/drivers/video/intel2d/intel2d.h"   /* the owner that hands over */

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define MMIO_BYTES 0x80000u
#define APERTURE (128u << 20)
#define ENTRIES (APERTURE / 4096u)
#define WINDOW_FIRST 0x6000u          /* GTT entry of the leased window (96 MiB) */
#define WINDOW_PAGES 512u             /* 2 MiB: ring, HWS, 256 KiB scratch, GGTT scratch, objects */
#define WINDOW_BUS 0x07a00000u
#define OWNER_PAGES INTEL_DMA_PAGES       /* the 2D owner's ring, HWS and scratch follow the window */
#define SCAN_BUS 0x00100000u              /* the firmware scanout behind GTT entries 0..0x1ff */
#define SCAN_BYTES (0x200u * 4096u)
#define MMIO_BUS 0xfeb80000u
#define GMADR_BUS 0xd8000000u
#define GTT_BUS 0xfeb00000u           /* gen3 GTTADR */
#define RING_BASE 0x2000u
#define R_TAIL (RING_BASE + 0x30)
#define R_HEAD (RING_BASE + 0x34)
#define R_START (RING_BASE + 0x38)
#define R_CTL (RING_BASE + 0x3c)
#define R_HWS_PGA 0x2080u
#define R_HWSTAM (RING_BASE + 0x98)
#define R_MI_MODE (RING_BASE + 0x9c)
#define R_HIC 0x70u
#define R_PGETBL 0x2020u
#define OWNER_HWS 0x07fff000u         /* the owner's own HWS_PGA value */
#define OWNER_HWSTAM 0xfffeu

struct blit { uint32_t op, dst, src, width, height, dpitch, spitch, color, cpp, mask; };
/* gen2 3D state the model keeps (i915_gen2_3d below). */
struct gen2_3d { uint32_t color_base, color_pitch, depth_base, depth_pitch, dst_vars, vft0, vft1;
                 int32_t dr_xmin, dr_ymin, dr_xmax, dr_ymax, dr_ox, dr_oy; unsigned prims, tris, rects, pixels, states, unknown; };
struct model {
    uint16_t device, bridge;
    bool gen3;
    uint32_t regs[MMIO_BYTES / 4];
    uint32_t gtt[ENTRIES];
    uint8_t *window;                  /* the leased pages, then the 2D owner's 25 (4 KiB aligned) */
    uint8_t *scan;                    /* the scanout */
    uint64_t clock;
    bool hic_stuck, hang, lost;
    int hic_reads_left;
    unsigned wbinvd, clflush, hic_flushes;
    unsigned flushes_at_tail_check, wbinvd_at_tail_check;
    unsigned tail_writes, unpublished_tails, pte_writes, gtt_outside;
    unsigned batches, mi_flush, user_irq, stores;
    uint32_t batch_start[16];
    struct gen2_3d g3d;
    struct blit blits[32];
    unsigned nblits;
    unsigned mirrored;      /* XY_SRC_COPY_BLTs with exactly one negative pitch */
    unsigned allocs, frees;
    /* Decision 2 (round 3): the port's page runs come from the first
     * WINDOW_PAGES pages of `window`; the lease window the port may write. */
    unsigned char run_used[WINDOW_PAGES];
    unsigned runs_live, run_pages, run_refusals;
    bool run_fail;
    uint32_t win_first, win_pages;
    unsigned long relaxes;
    char lastlog[256];
    unsigned logs, leftover_logs, warns;
    const char *error;
};
static struct model M;

static uint8_t *bus_ptr(uint32_t bus, uint32_t bytes)
{
    if (bus >= SCAN_BUS && bus + (uint64_t)bytes <= SCAN_BUS + (uint64_t)SCAN_BYTES) return M.scan + (bus - SCAN_BUS);
    if (bus < WINDOW_BUS || bus + (uint64_t)bytes > WINDOW_BUS + (uint64_t)(WINDOW_PAGES + OWNER_PAGES) * 4096u) return NULL;
    return M.window + (bus - WINDOW_BUS);
}
static uint8_t *gpu_ptr(uint32_t gpu, uint32_t bytes)
{
    uint32_t e = gpu >> 12;
    if (e >= ENTRIES || !(M.gtt[e] & 1u)) return NULL;
    if (((gpu & 4095u) + bytes) > 4096u) {           /* contiguous pages only (identity window) */
        uint32_t last = (gpu + bytes - 1) >> 12;
        for (uint32_t i = e; i <= last; i++)
            if (!(M.gtt[i] & 1u) || (M.gtt[i] & ~4095u) != (M.gtt[e] & ~4095u) + (i - e) * 4096u) return NULL;
    }
    return bus_ptr((M.gtt[e] & ~4095u) + (gpu & 4095u), bytes);
}
static uint32_t rd32(uint32_t gpu) { uint8_t *p = gpu_ptr(gpu, 4); if (!p) { M.error = "gpu read fault"; return 0; } uint32_t v; memcpy(&v, p, 4); return v; }
static void hws_store(uint32_t offset, uint32_t v)
{
    uint8_t *p = bus_ptr((M.regs[R_HWS_PGA / 4] & ~4095u) + offset, 4);
    if (!p) { M.error = "HWS outside the window"; return; }
    memcpy(p, &v, 4);
    M.stores++;
}
static void blit_exec(const struct blit *b)
{
    if (M.nblits < 32) M.blits[M.nblits++] = *b;
    for (uint32_t y = 0; y < b->height; y++) {
        uint8_t *d = gpu_ptr(b->dst + y * b->dpitch, b->width);
        if (!d) { M.error = "blit destination fault"; return; }
        uint32_t cpp = b->cpp ? b->cpp : 4, mask = b->cpp ? b->mask : ~0u;
        if (b->op == 0x40) for (uint32_t x = 0; x + cpp <= b->width; x += cpp) {
            uint32_t v = 0; memcpy(&v, d + x, cpp);
            v = (v & ~mask) | (b->color & mask);
            memcpy(d + x, &v, cpp);
        }
        else { uint8_t *s = gpu_ptr(b->src + y * b->spitch, b->width); if (!s) { M.error = "blit source fault"; return; } memmove(d, s, b->width); }
    }
}
/* ---- gen2 3D (i830 class): the subset a classic Mesa 7.11.2 frame uses.
 * Lengths follow libdrm 2.4.33 intel_decode.c decode_3d_i830, decode_3d_1d,
 * decode_3d_1c and decode_3d_primitive; encodings Mesa 7.11.2 intel_reg.h
 * and i830_reg.h. State the model does not interpret is counted. */
static uint32_t gen2_3d_len(uint32_t dw0)
{
    uint32_t op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff;
    if (op == 0x1f) return (dw0 & (1u << 23)) ? 2u : (dw0 & 0x3ffffu) + 2u;   /* 3DPRIMITIVE: indirect sequential / inline */
    if (op == 0x1c) return 1;
    if (op != 0x1d) return 1;
    switch (sub) {
    case 0x07: return (dw0 & 0xff) + 1;                                         /* LOAD_INDIRECT */
    case 0x04: case 0x03: case 0x85: case 0x8e: case 0x80: case 0x81: case 0x9c: return (dw0 & 0xf) + 2;
    case 0x00: case 0x01: return (dw0 & 0x3f) + 2;                              /* MAP_STATE, SAMPLER / COLOR_FACTOR */
    case 0x05: case 0x06: return (dw0 & 0xff) + 2;
    default: return (dw0 & 0xffff) + 2;
    }
}
struct gen2_vertex { float x, y; uint32_t color; };
static void gen2_pixel(int32_t x, int32_t y, uint32_t color)
{
    struct gen2_3d *g = &M.g3d;
    if (x < g->dr_xmin || x > g->dr_xmax || y < g->dr_ymin || y > g->dr_ymax) return;
    uint32_t fmt = (g->dst_vars >> 8) & 0xf, cpp = fmt == 3 ? 4 : 2;
    uint8_t *p = gpu_ptr(g->color_base + (uint32_t)(y + g->dr_oy) * g->color_pitch + (uint32_t)(x + g->dr_ox) * cpp, cpp);
    if (!p) { M.error = "3D color write fault"; return; }
    if (cpp == 4) memcpy(p, &color, 4);
    else { uint16_t v = (uint16_t)(((color >> 8) & 0xf800) | ((color >> 5) & 0x07e0) | ((color >> 3) & 0x1f)); memcpy(p, &v, 2); }
    g->pixels++;
}
static float edge(const struct gen2_vertex *a, const struct gen2_vertex *b, float x, float y)
{ return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x); }
/* Flat triangle fill at pixel centres (the colour of the last vertex, the
 * provoking vertex of i830 flat shading); smooth shading is not modelled. */
static void gen2_triangle(const struct gen2_vertex *v0, const struct gen2_vertex *v1, const struct gen2_vertex *v2)
{
    float area = edge(v0, v1, v2->x, v2->y);
    if (area == 0) return;
    float minx = v0->x, maxx = v0->x, miny = v0->y, maxy = v0->y;
    const struct gen2_vertex *vs[2] = { v1, v2 };
    for (int i = 0; i < 2; i++) { if (vs[i]->x < minx) minx = vs[i]->x; if (vs[i]->x > maxx) maxx = vs[i]->x; if (vs[i]->y < miny) miny = vs[i]->y; if (vs[i]->y > maxy) maxy = vs[i]->y; }
    for (int32_t y = (int32_t)miny; y <= (int32_t)maxy; y++)
        for (int32_t x = (int32_t)minx; x <= (int32_t)maxx; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float w0 = edge(v1, v2, px, py), w1 = edge(v2, v0, px, py), w2 = edge(v0, v1, px, py);
            if ((area > 0 && w0 >= 0 && w1 >= 0 && w2 >= 0) || (area < 0 && w0 <= 0 && w1 <= 0 && w2 <= 0)) gen2_pixel(x, y, v2->color);
        }
    M.g3d.tris++;
}
static int gen2_primitive(uint32_t at, uint32_t dw0, uint32_t len)
{
    struct gen2_3d *g = &M.g3d;
    if (dw0 & (1u << 23)) { M.error = "3DPRIMITIVE indirect not modelled"; return -1; }
    uint32_t pos = (g->vft0 >> 1) & 7, posw = pos == 1 || pos == 4 || pos == 3 ? (pos == 3 ? 2 : 3) : pos == 2 ? 4 : 0;
    if (!posw) { M.error = "3DPRIMITIVE without a position format"; return -1; }
    uint32_t size = posw + !!(g->vft0 & (1u << 12)), diffuse = size;
    if (g->vft0 & (1u << 6)) size++;
    if (g->vft0 & (1u << 7)) size++;
    uint32_t ntex = (g->vft0 >> 8) & 7;
    for (uint32_t t = 0; t < ntex; t++) { uint32_t f = (g->vft1 >> (2 * t)) & 3; size += f == 0 ? 2 : f == 1 ? 3 : f == 2 ? 4 : 1; }
    uint32_t words = len - 1, count = words / size, prim = (dw0 >> 18) & 0x1f;
    if (words % size) { M.error = "3DPRIMITIVE length is not whole vertices"; return -1; }
    struct gen2_vertex v[64];
    if (count > 64) { M.error = "3DPRIMITIVE with more vertices than modelled"; return -1; }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t base = at + 4 + i * size * 4, x = rd32(base), y = rd32(base + 4);
        memcpy(&v[i].x, &x, 4); memcpy(&v[i].y, &y, 4);
        v[i].color = (g->vft0 & (1u << 6)) ? rd32(base + diffuse * 4) : 0xffffffffu;
    }
    g->prims++;
    switch (prim) {
    case 0x0: for (uint32_t i = 0; i + 2 < count; i += 3) gen2_triangle(&v[i], &v[i + 1], &v[i + 2]); break;        /* TRILIST */
    case 0x1: for (uint32_t i = 0; i + 2 < count; i++) gen2_triangle(&v[i], &v[i + 1], &v[i + 2]); break;          /* TRISTRIP */
    case 0x3: case 0x4: for (uint32_t i = 1; i + 1 < count; i++) gen2_triangle(&v[0], &v[i], &v[i + 1]); break;     /* TRIFAN, POLY */
    case 0x7:                                                                                                       /* RECTLIST: v0 = max corner, v2 = min */
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            struct gen2_vertex a = v[i], c = v[i + 2], b = { a.x, c.y, a.color }, d = { c.x, a.y, a.color };
            a.color = c.color = v[i].color;
            gen2_triangle(&c, &b, &a); gen2_triangle(&c, &a, &d);
            g->rects++;
        }
        break;
    default: M.error = "3DPRIMITIVE type not modelled"; return -1;
    }
    return (int)len;
}
static int gen2_3d_command(uint32_t at)
{
    struct gen2_3d *g = &M.g3d;
    uint32_t dw0 = rd32(at), op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff, len = gen2_3d_len(dw0);
    if (op == 0x1f) return gen2_primitive(at, dw0, len);
    if (op == 0x05) g->vft0 = dw0;                                       /* 3DSTATE_VFT0 (the command is the state) */
    else if (op == 0x0a) g->vft1 = dw0;                                  /* 3DSTATE_VFT1 */
    else if (op == 0x1d && sub == 0x8e) {                                /* 3DSTATE_BUF_INFO */
        uint32_t dw1 = rd32(at + 4), addr = rd32(at + 8), id = (dw1 >> 24) & 0xf;
        if (dw1 & (1u << 22)) { M.error = "tiled 3D buffer (the port refuses tiling)"; return -1; }
        if (id == 3) { g->color_base = addr; g->color_pitch = dw1 & 0x3ffc; }
        else if (id == 7) { g->depth_base = addr; g->depth_pitch = dw1 & 0x3ffc; }
    } else if (op == 0x1d && sub == 0x85) g->dst_vars = rd32(at + 4); /* 3DSTATE_DST_BUF_VARS */
    else if (op == 0x1d && sub == 0x80) {                                /* 3DSTATE_DRAW_RECT */
        uint32_t a = rd32(at + 8), b = rd32(at + 12), o = rd32(at + 16);
        g->dr_xmin = a & 0xffff; g->dr_ymin = a >> 16; g->dr_xmax = b & 0xffff; g->dr_ymax = b >> 16;
        g->dr_ox = (int16_t)(o & 0xffff); g->dr_oy = (int16_t)(o >> 16);
    } else g->states++;
    return (int)len;
}

/* Executes one command at *at (a GGTT address); returns its length in
 * dwords, 0 at MI_BATCH_BUFFER_END, -1 on an unknown command. */
static int exec_batch(uint32_t start);
static int command(uint32_t at, bool in_batch)
{
    uint32_t dw0 = rd32(at), type = dw0 >> 29;
    if (type == 0) {
        switch ((dw0 >> 23) & 0x3f) {
        case 0x00: return 1;                                           /* MI_NOOP */
        case 0x02: M.user_irq++; return 1;                             /* MI_USER_INTERRUPT */
        case 0x04: M.mi_flush++; return 1;                             /* MI_FLUSH */
        case 0x0a: return in_batch ? 0 : -1;                           /* MI_BATCH_BUFFER_END */
        case 0x21: hws_store(rd32(at + 4), rd32(at + 8)); return 3;    /* MI_STORE_DWORD_INDEX */
        case 0x31: {                                                   /* MI_BATCH_BUFFER_START */
            if (in_batch || !(dw0 & (2u << 6))) return -1;
            uint32_t a = rd32(at + 4);
            if (!(a & 1u)) { M.error = "secure batch"; return -1; }    /* non-secure expected */
            M.batch_start[M.batches % 16] = a & ~3u;      /* the last 16 */
            M.batches++;
            return exec_batch(a & ~3u) ? -1 : 2;
        }
        }
        return -1;
    }
    if (type == 2) {
        uint32_t op = (dw0 >> 22) & 0x7f;
        struct blit b = { .op = op };
        /* Pitches are signed 16-bit (sign-extended: the u32 row arithmetic
         * of blit_exec is then start + y * pitch modulo 2^32; address-register
         * blits start at the address the command names, i815 PRM 12.3.14). */
        if (op == 0x40) { b.dpitch = (uint32_t)(int32_t)(int16_t)(rd32(at + 4) & 0xffff); uint32_t hw = rd32(at + 8); b.height = hw >> 16; b.width = hw & 0xffff; b.dst = rd32(at + 12); b.color = rd32(at + 16); blit_exec(&b); return 5; }
        if (op == 0x43) { b.dpitch = (uint32_t)(int32_t)(int16_t)(rd32(at + 4) & 0xffff); uint32_t hw = rd32(at + 8); b.height = hw >> 16; b.width = hw & 0xffff; b.dst = rd32(at + 12); b.spitch = (uint32_t)(int32_t)(int16_t)(rd32(at + 16) & 0xffff); b.src = rd32(at + 20); blit_exec(&b); return 6; }
        /* The 2D owner's XY_COLOR_BLT (0x50) and XY_SRC_COPY_BLT (0x53),
         * 32 bpp: intel2d/engine.c fill/copy_packet. */
        if (op == 0x50 || op == 0x53) {
            /* BR13 bits 25:24: 8, 565, 1555, 8888 bpp; dw0 bits 21/20: write
             * alpha / RGB (Linux intel_gpu_commands.h BLT_WRITE_A/RGB). */
            uint32_t br13 = rd32(at + 4), pitch = (uint32_t)(int32_t)(int16_t)(br13 & 0xffff), tl = rd32(at + 8), br = rd32(at + 12), base = rd32(at + 16);
            uint32_t depth = (br13 >> 24) & 3, cpp = depth == 3 ? 4 : depth ? 2 : 1;
            uint32_t mask = cpp == 4 ? ((dw0 & (1u << 21)) ? 0xff000000u : 0) | ((dw0 & (1u << 20)) ? 0x00ffffffu : 0) : cpp == 2 ? 0xffffu : 0xffu;
            uint32_t x1 = tl & 0xffff, y1 = tl >> 16, x2 = br & 0xffff, y2 = br >> 16;
            /* XY operands (verifier.c header, lead decision 9): the
             * rectangle's rows at |pitch|; a negative pitch walks them from
             * the last row up (mirroring when only one operand is negative,
             * a backward copy when both are), so the scan starts at row
             * y1 + h - 1 and steps by the signed pitch. */
            uint32_t h = y2 - y1, apitch = (int32_t)pitch < 0 ? 0u - pitch : pitch;
            b.op = op; b.dst = base + (y1 + ((int32_t)pitch < 0 ? h - 1 : 0)) * apitch + x1 * cpp; b.dpitch = pitch;
            b.width = (x2 - x1) * cpp; b.height = h;
            b.cpp = cpp; b.mask = mask;
            if (op == 0x50) { b.op = 0x40; b.color = rd32(at + 20); blit_exec(&b); return 6; }
            uint32_t stl = rd32(at + 20); b.spitch = (uint32_t)(int32_t)(int16_t)(rd32(at + 24) & 0xffff);
            uint32_t aspitch = (int32_t)b.spitch < 0 ? 0u - b.spitch : b.spitch;
            b.src = rd32(at + 28) + ((stl >> 16) + ((int32_t)b.spitch < 0 ? h - 1 : 0)) * aspitch + (stl & 0xffff) * cpp; b.op = 0x43;
            if (((int32_t)b.spitch < 0) != ((int32_t)pitch < 0)) M.mirrored++;
            blit_exec(&b); return 8;
        }
    }
    if (type == 3) return gen2_3d_command(at);
    return -1;
}
static int exec_batch(uint32_t start)
{
    for (uint32_t at = start, n = 0; n < 4096; n++) {
        int len = command(at, true);
        if (len == 0) return 0;
        if (len < 0) { M.error = "unknown batch command"; return -1; }
        at += (uint32_t)len * 4u;
    }
    M.error = "runaway batch"; return -1;
}
/* One step of the command streamer: everything between HEAD and TAIL. */
static void cs_step(void)
{
    uint32_t ctl = M.regs[R_CTL / 4];
    if (M.hang || !(ctl & 1u)) return;
    uint32_t size = (ctl & 0x1ff000u) + 4096u, start = M.regs[R_START / 4];
    uint32_t head = M.regs[R_HEAD / 4] & 0x1ffffcu, tail = M.regs[R_TAIL / 4] & 0x1ffff8u;
    while (head != tail && !M.error) {
        int len = command(start + head, false);
        if (len < 0) { if (!M.error) M.error = "unknown ring command"; break; }
        head = (head + (uint32_t)len * 4u) % size;
    }
    M.regs[R_HEAD / 4] = head;
}

/* ---- the lease ------------------------------------------------------------ */
static uint32_t mmio_read(void *ctx, uint32_t off, unsigned bytes)
{
    if (off >= MMIO_BYTES) { M.error = "mmio read beyond the BAR"; return 0; }
    if (off == R_HIC && (M.regs[R_HIC / 4] & (1u << 31)) && !M.hic_stuck && M.hic_reads_left-- <= 0) {
        M.regs[R_HIC / 4] &= ~(1u << 31);               /* the chipset completes the flush */
        M.hic_flushes++;
    }
    if (off == R_MI_MODE) {                              /* gen3: idle once stopped and empty */
        uint32_t v = M.regs[off / 4] & 0xffff;
        if ((v & (1u << 8)) && (M.regs[R_HEAD / 4] & 0x1ffffcu) == (M.regs[R_TAIL / 4] & 0x1ffff8u)) v |= 1u << 9;
        return v;
    }
    uint32_t v = M.regs[(off & ~3u) / 4] >> ((off & 3u) * 8);
    return bytes == 4 ? v : bytes == 2 ? (v & 0xffff) : (v & 0xff);
}
static void mmio_write(void *ctx, uint32_t off, uint32_t value, unsigned bytes)
{
    if (off >= MMIO_BYTES) { M.error = "mmio write beyond the BAR"; return; }
    if (off == R_TAIL && (value & 0x1ffff8u) != (M.regs[R_HEAD / 4] & 0x1ffffcu)) {
        M.tail_writes++;
        /* Publication rule: a completed chipset flush and a cache write-back
         * since the previous TAIL that started work (gen2 HIC). */
        if (!M.gen3 && (M.hic_flushes == M.flushes_at_tail_check || M.wbinvd == M.wbinvd_at_tail_check)) M.unpublished_tails++;
        M.flushes_at_tail_check = M.hic_flushes; M.wbinvd_at_tail_check = M.wbinvd;
    }
    if (off == R_HIC && (value & (1u << 31))) M.hic_reads_left = 2;
    if (off == R_MI_MODE) {                              /* masked register */
        uint32_t mask = value >> 16, v = M.regs[off / 4];
        M.regs[off / 4] = (v & ~mask) | (value & mask & 0xffff);
        return;
    }
    if (bytes == 2) M.regs[(off & ~3u) / 4] = (M.regs[(off & ~3u) / 4] & ~(0xffffu << ((off & 2u) * 8))) | ((value & 0xffff) << ((off & 2u) * 8));
    else M.regs[off / 4] = value;
}
static int pci_read(void *ctx, unsigned function, unsigned where, uint32_t *value, unsigned bytes)
{
    uint32_t v = 0;
    if (function == 1 && where == 0x52) v = 0x0030;      /* GMCH_CTRL: 128 MiB aperture (bit 0 clear) */
    if (function == 0 && where == 0x00) v = 0x8086u | ((uint32_t)M.device << 16);
    if (function == 1 && where == 0x00) v = 0x8086u | ((uint32_t)M.bridge << 16);
    *value = bytes == 4 ? v : bytes == 2 ? (v & 0xffff) : (v & 0xff);
    return 0;
}
static uint32_t pte_read(void *ctx, unsigned index) { return index < ENTRIES ? M.gtt[index] : 0; }
static void pte_write(void *ctx, unsigned index, uint32_t pte)
{
    if (index >= ENTRIES) { M.error = "pte beyond the table"; return; }
    if (index < M.win_first || index >= M.win_first + M.win_pages) M.gtt_outside++;
    M.gtt[index] = pte; M.pte_writes++;
}
static void wbinvd(void *ctx) { M.wbinvd++; }
static void clflush(void *ctx, void *address, unsigned long bytes) { M.clflush++; }
/* Every clock read costs 100 ns of model time (a clock polled without a
 * wait step still advances, as real time does). */
static uint64_t now_ns(void *ctx) { M.clock += 100; return M.clock; }
/* One wait step: 10 us of model time and the command streamer runs. A
 * wait that never ends is a test failure with a stack (ASan/UBSan report
 * the trap), never a hang. */
static void relax(void *ctx)
{
    M.clock += 10000; cs_step();
    if (++M.relaxes > 20000000u) { fprintf(stderr, "model: runaway wait\n"); __builtin_trap(); }
}
static void *xalloc(void *ctx, size_t bytes) { M.allocs++; return calloc(1, bytes); }
static void xfree(void *ctx, void *p) { M.frees++; free(p); }
static void xlog(void *ctx, const char *line)
{
    snprintf(M.lastlog, sizeof(M.lastlog), "%s", line); M.logs++;
    if (strstr(line, "allocations left")) M.leftover_logs++;
    if (strstr(line, "WARN")) M.warns++;                 /* an upstream WARN_ON/drm_WARN_ON fired */
    if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "%s%s", line, line[0] && line[strlen(line) - 1] == '\n' ? "" : "\n");
}
static bool valid(void *ctx) { return !M.lost; }
/* The owner's page runs (i915_port.h run_alloc): first fit over the model's
 * RAM, zeroed, physically contiguous. */
static void *run_alloc(void *ctx, uint32_t pages, uint32_t *bus)
{
    if (M.run_fail) { M.run_refusals++; return NULL; }
    for (uint32_t first = 0; pages && first + pages <= WINDOW_PAGES; first++) {
        uint32_t n = 0;
        while (n < pages && !M.run_used[first + n]) n++;
        if (n == pages) {
            memset(M.run_used + first, 1, pages);
            memset(M.window + (size_t)first * 4096u, 0, (size_t)pages * 4096u);
            *bus = WINDOW_BUS + first * 4096u;
            M.runs_live++; M.run_pages += pages;
            return M.window + (size_t)first * 4096u;
        }
        first += n;
    }
    M.run_refusals++;
    return NULL;
}
static void run_free(void *ctx, void *cpu, uint32_t bus, uint32_t pages)
{
    uint32_t first = (bus - WINDOW_BUS) / 4096u;
    if (bus < WINDOW_BUS || (bus & 4095u) || first + pages > WINDOW_PAGES || cpu != M.window + (size_t)first * 4096u) {
        M.error = "run_free of a foreign run"; return;
    }
    for (uint32_t i = 0; i < pages; i++) {
        if (!M.run_used[first + i]) { M.error = "run_free of a free page"; return; }
        M.run_used[first + i] = 0;
    }
    memset(M.window + (size_t)first * 4096u, 0xa5, (size_t)pages * 4096u);   /* freed memory is garbage */
    M.runs_live--; M.run_pages -= pages;
}
static const struct i915_port_io IO = {
    .mmio_read = mmio_read, .mmio_write = mmio_write, .pci_read = pci_read, .pte_read = pte_read, .pte_write = pte_write,
    .wbinvd = wbinvd, .clflush = clflush, .now_ns = now_ns, .relax = relax, .alloc = xalloc, .free = xfree, .log = xlog,
    .valid = valid, .run_alloc = run_alloc, .run_free = run_free,
};

static void model_reset(uint16_t device, uint16_t bridge, bool gen3)
{
    uint8_t *w = M.window, *scan = M.scan;
    uint64_t clock = M.clock;                            /* time never runs backwards */
    memset(&M, 0, sizeof(M));
    M.window = w; M.scan = scan; M.clock = clock; memset(M.window, 0xa5, (WINDOW_PAGES + OWNER_PAGES) * 4096u);
    M.regs[0x2090 / 4] = 0x01ffffc0u;                    /* INSTDONE: idle */
    M.device = device; M.bridge = bridge; M.gen3 = gen3;
    M.win_first = WINDOW_FIRST; M.win_pages = WINDOW_PAGES;
    M.regs[R_PGETBL / 4] = 0x1ff00001u;                  /* firmware-enabled GTT */
    M.regs[R_HWS_PGA / 4] = OWNER_HWS;
    M.regs[R_HWSTAM / 4] = OWNER_HWSTAM;
    for (unsigned i = 0; i < 0x200; i++) M.gtt[i] = SCAN_BUS + i * 4096u + 1u;   /* the firmware's scanout */
}
static struct i915_port_config config(uint16_t device, uint16_t bridge, bool gen3)
{
    return (struct i915_port_config){
        .pci_device = device, .bridge_device = bridge, .revision = 2,
        .mmio_bus = MMIO_BUS, .aperture_bus = GMADR_BUS, .aperture_bytes = APERTURE, .gtt_bus = gen3 ? GTT_BUS : 0,
        .gtt_first = WINDOW_FIRST, .gtt_count = WINDOW_PAGES, .ram_pages = WINDOW_PAGES,
        .hws_pga = OWNER_HWS, .hwstam = OWNER_HWSTAM,
    };
}
/* gen3 GTT reads/writes go through the GTTADR map; the model keeps one
 * table for both generations. */

/* The 2D owner's services (intel2d/engine.c intel_io) on the same model. */
static struct intel_io owner_io;
static uint32_t o_read(void *c, uint32_t reg) { return mmio_read(c, reg, 4); }
static void o_write(void *c, uint32_t reg, uint32_t v) { mmio_write(c, reg, v, 4); }
static uint32_t o_pte(void *c, unsigned i) { return pte_read(c, i); }
static void o_set_pte(void *c, unsigned i, uint32_t v) { pte_write(c, i, v); }
static uint64_t o_now(void *c) { return M.clock / 1000u; }        /* microseconds */
static int o_publish(void *c, const void *p, unsigned bytes, struct intel_wait *w)
{ M.wbinvd++; return intel_hic_flush(&owner_io, w, NULL, NULL); }
static uint32_t o_status(void *c, volatile uint32_t *p) { return *p; }
static void o_relax(void *c) { relax(c); }
static bool o_valid(void *c) { return !M.lost; }

static void check_handback(void)
{
    for (unsigned i = 0; i < WINDOW_PAGES; i++) CHECK(M.gtt[WINDOW_FIRST + i] == 0);
    for (unsigned i = 0; i < 0x200; i++) CHECK(M.gtt[i] == SCAN_BUS + i * 4096u + 1u);
    CHECK(!(M.regs[R_CTL / 4] & 1u));
    CHECK(!(M.regs[R_HEAD / 4] & 0x1ffffcu) && !M.regs[R_TAIL / 4]);
    CHECK(M.regs[R_HWS_PGA / 4] == OWNER_HWS);
    CHECK((M.regs[R_HWSTAM / 4] & 0xffff) == OWNER_HWSTAM);
    CHECK(!M.gtt_outside);
    CHECK(!M.runs_live && !M.run_pages);                /* every run given back */
    CHECK(M.allocs == M.frees && !M.leftover_logs);
    if (M.warns) { fprintf(stderr, "upstream WARN during the run: %s\n", M.lastlog); exit(1); }
}

#endif
