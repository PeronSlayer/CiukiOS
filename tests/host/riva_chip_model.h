/* SPDX-License-Identifier: MIT
 * Shared host model of the Riva 128 (NV03) 3D session for the Utah-GLX harnesses
 * (gpuhist_utah_test.c, riva_module_test.c): the VRAM partition the display owner plans
 * (nv3_3d_plan), the kernel verifier and executor (nv3_3d_verify/nv3_3d_exec) and an independent
 * chip model that renders the verified streams up to triangles. The chip model is CiukiOS-written
 * from the object layouts of riva_hw.h and the command usage of riva_prim.c; it is not NVIDIA
 * documentation. Include after <math.h>, <stdio.h>, <stdlib.h> and <string.h>. */
#ifndef RIVA_CHIP_MODEL_H
#define RIVA_CHIP_MODEL_H
#include "../../src/kernel/drivers/video/riva128/nv3_3d_verify.h"
#include "../../src/kernel/drivers/video/riva128/nv3_3d_exec.h"
#include "../../src/kernel/drivers/video/riva128/nv3_3d_owner.h"
#include "riva_glue.h"

#ifndef WIDTH /* fx-gpuhist round 26: the WineD3D harness boundary models the harness mode (320x240) */
#define WIDTH 640u
#define HEIGHT 480u
#endif
#define VRAM (4u << 20)
/* The partition is the display owner's (nv3_3d_plan), not a test choice: the unmodified
 * Utah texture heap, buffer and swap code run on exactly the layout the kernel binds. */
static struct nv3_3d_layout layout;
#define FRONT (layout.front)
#define BACK (layout.back)
#define DEPTH (layout.depth)
#define TEXTURE (layout.texture)
#define CACHE (layout.cache)
#define USABLE (layout.usable_bytes)

static unsigned char *vram;
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

/* ---- the Riva 128 side ------------------------------------------------ */
static struct nv3_3d_binding binding;
static struct nv3_3d_state vstate;
static unsigned accepted_streams, accepted_pairs, rejected_streams, idle_calls;
static unsigned model_draws, blits;
/* clip_on (round 20, the windowed tests): the clip object's rectangle limits what the model draws and copies, as
 * the silicon's does; off, the model keeps its earlier behaviour (the earlier tests never depended on it). */
static struct { int objects_ok; unsigned colour, depth; int have3d; unsigned dst2d, src2d;
                int clip_on; unsigned cx1, cy1, cx2, cy2; } chip;
static struct { uint32_t x_bits[16], y_bits[16], z_bits[16], argb[16]; } slot;
static uint32_t control_word;

static unsigned short *pix16(unsigned base, unsigned x, unsigned y)
{ return (unsigned short *)(vram + base + y * (WIDTH * 2u) + x * 2u); }

static float fbits(uint32_t u) { union { float f; uint32_t u; } b; b.u = u; return b.f; }

static void model_triangle(unsigned a, unsigned b2, unsigned c)
{
    unsigned idx[3] = {a, b2, c};
    float x[3], y[3], z[3];
    for (int i = 0; i < 3; ++i) {
        x[i] = fbits(slot.x_bits[idx[i]]); y[i] = fbits(slot.y_bits[idx[i]]); z[i] = fbits(slot.z_bits[idx[i]]);
    }
    float area = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
    if (area == 0.0f) return;
    int xmin = (int)floorf(fminf(x[0], fminf(x[1], x[2])));
    int xmax = (int)ceilf(fmaxf(x[0], fmaxf(x[1], x[2])));
    int ymin = (int)floorf(fminf(y[0], fminf(y[1], y[2])));
    int ymax = (int)ceilf(fmaxf(y[0], fmaxf(y[1], y[2])));
    if (xmin < 0) xmin = 0;
    if (ymin < 0) ymin = 0;
    if (xmax > (int)WIDTH) xmax = (int)WIDTH;
    if (ymax > (int)HEIGHT) ymax = (int)HEIGHT;
    if (chip.clip_on) {
        if (xmin < (int)chip.cx1) xmin = (int)chip.cx1;
        if (ymin < (int)chip.cy1) ymin = (int)chip.cy1;
        if (xmax > (int)chip.cx2) xmax = (int)chip.cx2;
        if (ymax > (int)chip.cy2) ymax = (int)chip.cy2;
    }
    unsigned zfunc = (control_word >> 16) & 0xf;
    for (int py = ymin; py < ymax; ++py)
        for (int px = xmin; px < xmax; ++px) {
            float cx = px + 0.5f, cy = py + 0.5f;
            float w0 = ((x[1] - cx) * (y[2] - cy) - (y[1] - cy) * (x[2] - cx)) / area;
            float w1 = ((x[2] - cx) * (y[0] - cy) - (y[2] - cy) * (x[0] - cx)) / area;
            float w2 = 1.0f - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float zz = w0 * z[0] + w1 * z[1] + w2 * z[2];
            unsigned zi = (unsigned)(zz * 65535.0f + 0.5f);
            unsigned short *zp = pix16(chip.depth, px, py);
            int pass = zfunc == 8 || zfunc == 0;
            if (zfunc == 2) pass = zi < *zp;
            if (zfunc == 4) pass = zi <= *zp;
            if (zfunc == 5) pass = zi > *zp;
            if (zfunc == 7) pass = zi >= *zp;
            if (!pass) continue;
            unsigned r = 0, g = 0, bl = 0;
            float comp[3] = {w0, w1, w2};
            for (int i = 0; i < 3; ++i) {
                uint32_t col = slot.argb[idx[i]];
                r += (unsigned)(comp[i] * ((col >> 16) & 255) + 0.5f);
                g += (unsigned)(comp[i] * ((col >> 8) & 255) + 0.5f);
                bl += (unsigned)(comp[i] * (col & 255) + 0.5f);
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (bl > 255) bl = 255;
            *pix16(chip.colour, px, py) = (unsigned short)(((r >> 3) << 10) | ((g >> 3) << 5) | (bl >> 3));
            if (!(control_word & 0x04000000u)) *zp = (unsigned short)zi;
            ++model_draws;
        }
}

/* Chip model: decodes the verified pairs exactly as the FIFO would. */
static void model_execute(const struct nv3_3d_pair *p, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        uint32_t off = p[i].offset, v = p[i].value;
        if (off == NV3_3D_SURFACE_OFFSET) {
            /* the object bound by the preceding SetObject picks the register */
            static uint32_t bound;
            (void)bound;
        }
        if (off == NV3_3D_CLIP_TOPLEFT) { chip.cx1 = v & 0xffffu; chip.cy1 = v >> 16; }
        if (off == NV3_3D_CLIP_WIDTHHEIGHT) { chip.cx2 = chip.cx1 + (v & 0xffffu); chip.cy2 = chip.cy1 + (v >> 16); }
        if (off == NV3_3D_SET_OBJECT && v == NV3_3D_OBJ_SURF3D_COLOUR) { chip.colour = p[i + 1].value; chip.have3d = 1; }
        if (off == NV3_3D_SET_OBJECT && v == NV3_3D_OBJ_SURF3D_DEPTH) chip.depth = p[i + 1].value;
        if (off == NV3_3D_SET_OBJECT && v == NV3_3D_OBJ_SURF2D_DST) chip.dst2d = p[i + 1].value;
        if (off == NV3_3D_SET_OBJECT && v == NV3_3D_OBJ_SURF2D_SRC) chip.src2d = p[i + 1].value;
        if (off == NV3_3D_BLT_SIZE) {
            unsigned sx = p[i - 2].value & 0xffff, sy = p[i - 2].value >> 16;
            unsigned dx = p[i - 1].value & 0xffff, dy = p[i - 1].value >> 16;
            unsigned w = v & 0xffff, h = v >> 16;
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x) {
                    if (chip.clip_on && (dx + x < chip.cx1 || dx + x >= chip.cx2 || dy + y < chip.cy1 || dy + y >= chip.cy2))
                        continue;
                    *pix16(chip.dst2d, dx + x, dy + y) = *pix16(chip.src2d, sx + x, sy + y);
                }
            ++blits;
        }
        if (off == NV3_3D_STATE + 16) control_word = v;
        if (off >= NV3_3D_VERTEX && off < NV3_3D_VERTEX + 32 && off == NV3_3D_VERTEX) {
            unsigned sl = v & 0xf;
            slot.argb[sl] = p[i + 1].value;
            slot.x_bits[sl] = p[i + 2].value; slot.y_bits[sl] = p[i + 3].value;
            slot.z_bits[sl] = p[i + 4].value;
            if (v & 0xff0) model_triangle(v & 0xf, (v >> 4) & 0xf, (v >> 8) & 0xf);
        }
    }
}

static uint16_t io_read16(void *ctx, uint32_t o) { (void)ctx; (void)o; return 0x7ffc; }
static void io_write32(void *ctx, uint32_t o, uint32_t v) { (void)ctx; (void)o; (void)v; }
static uint64_t io_now(void *ctx) { static uint64_t t; (void)ctx; return t += 1; }
static int io_idle(void *ctx) { (void)ctx; ++idle_calls; return 0; }

static int submit(void *ctx, const struct ciuki_riva_pair *pairs, unsigned count)
{
    struct nv3_3d_pair copy[CIUKI_RIVA_CAPTURE_PAIRS];
    struct nv3_3d_io io = {0, io_read16, io_write32, io_now, io_idle};
    (void)ctx;
    if (getenv("UTAH_DUMP")) for (unsigned i = 0; i < count; ++i) printf("  %04x %08x\n", pairs[i].offset, pairs[i].value);
    for (unsigned i = 0; i < count; ++i) { copy[i].offset = pairs[i].offset; copy[i].value = pairs[i].value; }
    if (nv3_3d_verify(&binding, &vstate, copy, count)) { ++rejected_streams; return -22; }
    if (nv3_3d_execute(&io, copy, count, 1000)) return -16;
    model_execute(copy, count);
    ++accepted_streams;
    accepted_pairs += count;
    return 0;
}
static int idle(void *ctx) { (void)ctx; return 0; }

#endif
