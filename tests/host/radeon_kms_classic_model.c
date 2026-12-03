/* SPDX-License-Identifier: GPL-2.0-only
 * Host-only functional R100/R200 pipeline for the connected DRM/DDX test.
 * Packet/layout source: Linux 6.1.100 r100.c r100_packet3_check and
 * r100_get_vtx_size; register fields: Mesa 7.11.2 server/radeon_reg.h and
 * r200_reg.h. Ordinary barycentric triangle coverage is independent of
 * Mesa's producer. Unlit colour, nearest copy textures and the integer
 * fragment tests and register-selected fixed-grid coverage are modeled. Blend rounding is a deterministic GL oracle,
 * not a prediction of undocumented ASIC intermediate precision.
 * Unsupported draws fail explicitly. Raw BO colour/texture addresses use
 * complete pinned Mesa span helpers, with independent golden offsets in
 * the unit fixture. No production raster code uses this model. Floating
 * interpolation remains a functional test, not a silicon precision oracle.
 */
#include "radeon_kms_classic_model.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct r1d {
    uint32_t reg[0x4000 / 4], vectors[1024][4];
    unsigned vector, component, stride, r200, pixels, errors, pending, states, broken_stencil;
    struct { unsigned size, stride, address; } arrays[16];
    unsigned count;
};
struct vertex { double x, y, z, w, s, t; int64_t rx, ry; uint32_t color; };
#define R(m, a) ((m)->reg[(a) / 4])
struct r1d *r1d_create(void) { return calloc(1, sizeof(struct r1d)); }
void r1d_destroy(struct r1d *m) { free(m); }
void r1d_reset(struct r1d *m, int r200) { memset(m, 0, sizeof(*m)); m->r200 = !!r200; }
void r1d_broken_stencil(struct r1d *m, int enabled) { m->broken_stencil = !!enabled; }
void r1d_stats(const struct r1d *m, unsigned *pixels, unsigned *errors) { *pixels = m->pixels; *errors = m->errors; }
unsigned r1d_states(const struct r1d *m) { return m->states; }
static int fail(struct r1d *m, const char *why)
{ if (!m->errors++) fprintf(stderr, "classic model: %s\n", why); return -1; }
static double fp(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
void r1d_write(struct r1d *m, unsigned reg, uint32_t value)
{
    if (reg >= 0x4000 || reg % 4) return;
    R(m, reg) = value;
    if (reg == 0x2200) { m->vector = value & 0xffff; m->stride = (value >> 16) & 0xff; m->component = 0; }
    if (reg == 0x2204) {
        if (m->vector < 1024) m->vectors[m->vector][m->component] = value;
        if (++m->component == 4) { m->component = 0; m->vector += m->stride; }
    }
}
static void *memory(struct r1d *m, const struct r3d_mem *mem, uint64_t address, size_t bytes)
{
    void *p = mem->gpu_ptr(mem->ctx, address, bytes);
    if (!p) fail(m, "unmapped vertex/colour/texture address");
    return p;
}
/* Explicit nearest-even integer conversion, independent of host fenv.
 * This is the GL reference rule used by this model, not an undocumented
 * silicon tie-breaking claim. All callers supply finite bounded values. */
static int64_t nearest_even(double x)
{
    double low = floor(x), fraction = x - low;
    int64_t i = (int64_t)low;
    return i + (fraction > .5 || (fraction == .5 && (i & 1)));
}
static int64_t raster_coordinate(double x, unsigned control)
{
    unsigned step = 1u << (control >> 30); /* 1/16, 1/8, 1/4, 1/2 */
    double v = x * (16u / step);
    int64_t result;
    switch ((control >> 28) & 3) {
    case 0: result = (int64_t)v; break;
    case 1: result = (int64_t)round(v); break;
    case 2: result = nearest_even(v); break;
    default: { /* nearest odd at an exact half */
        double low = floor(v), fraction = v - low;
        int64_t i = (int64_t)low;
        result = i + (fraction > .5 || (fraction == .5 && !(i & 1)));
        break;
    }
    }
    return result * step;
}
static uint32_t rgba(const uint32_t *p, unsigned components)
{
    unsigned c[4] = {0, 0, 0, 255};
    for (unsigned i = 0; i < components; i++) c[i] = (unsigned)nearest_even(fmin(1, fmax(0, fp(p[i]))) * 255);
    return c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2];
}
static unsigned size_of(struct r1d *m, unsigned fmt, unsigned tex)
{
    if (m->r200) return 2 + !!(fmt & 1) + !!(fmt & 2) +
        (((fmt >> 11) & 3) == 1 ? 1 : ((fmt >> 11) & 3) == 2 ? 3 : ((fmt >> 11) & 3) == 3 ? 4 : 0) + (tex & 7);
    return 2 + !!(fmt >> 31) + !!(fmt & 1) + ((fmt & 2) ? 3 : 0) + !!(fmt & 4) + !!(fmt & 8) + ((fmt & 0x80) ? 2 : 0);
}
static int vertex(struct r1d *m, const uint32_t *p, unsigned size, unsigned fmt, unsigned tex,
                  unsigned ctl, struct vertex *v)
{
    unsigned k = 2;
    if ((m->r200 && ((fmt & ~0x3803u) || (tex & ~7u))) ||
        (!m->r200 && (fmt & ~0x8000008fu))) return fail(m, "vertex format fields");
    if (size < size_of(m, fmt, tex)) return fail(m, "short vertex");
    *v = (struct vertex){.x = fp(p[0]), .y = fp(p[1]), .w = 1, .color = 0xffffffff};
    if (fmt & (m->r200 ? 1u : 0x80000000u)) v->z = fp(p[k++]);
    if (fmt & (m->r200 ? 2u : 1u)) v->w = fp(p[k++]);
    unsigned color = m->r200 ? (fmt >> 11) & 3 : (fmt & 8) ? 1 : (fmt & 2) ? (fmt & 4) ? 3 : 2 : 0;
    if (color == 1) {
        v->color = p[k++];
        if (ctl & 0x40) v->color = (v->color & 0xff00ff00u) |
            ((v->color & 0xffu) << 16) | ((v->color >> 16) & 0xffu);
    }
    else if (color) { unsigned n = color == 2 ? 3 : 4; v->color = rgba(p + k, n); k += n; }
    unsigned nt = m->r200 ? tex & 7 : (fmt & 0x80) ? 2 : 0;
    if (nt) { v->s = fp(p[k++]); if (nt > 1) v->t = fp(p[k++]); }
    if (k != size || nt > 2 || !isfinite(v->x) || !isfinite(v->y)) return fail(m, "unsupported vertex fields");
    if (ctl & 0x200) {
        unsigned base = m->r200 ? 0x80 + (R(m, 0x2238) & 0xff) * 4 : (R(m, 0x2260) & 15) * 4;
        if (base > 1020) return fail(m, "matrix address");
        double in[4] = {v->x, v->y, v->z, v->w}, out[4] = {0};
        for (unsigned row = 0; row < 4; row++) for (unsigned col = 0; col < 4; col++)
            out[row] += fp(m->vectors[base + row][col]) * in[col];
        if (!isfinite(out[3]) || out[3] <= 0) return fail(m, "clip W");
        v->x = out[0] / out[3] * fp(R(m, 0x1d98)) + fp(R(m, 0x1d9c));
        v->y = out[1] / out[3] * fp(R(m, 0x1da0)) + fp(R(m, 0x1da4));
        v->z = out[2] / out[3] * fp(R(m, 0x1da8)) + fp(R(m, 0x1dac));
    } else if (!m->r200 && (R(m, 0x1c4c) & (1u << 24))) {
        /* RV100's software TNL supplies NDC, not screen coordinates
         * (radeon_swtcl.c radeonSetVertexFormat). The SE still applies
         * the viewport when VPORT_XY_XFORM_ENABLE is set. */
        v->x = v->x * fp(R(m, 0x1d98)) + fp(R(m, 0x1d9c));
        v->y = v->y * fp(R(m, 0x1da0)) + fp(R(m, 0x1da4));
        if (R(m, 0x1c4c) & (1u << 25))
            v->z = v->z * fp(R(m, 0x1da8)) + fp(R(m, 0x1dac));
    }
    if (!isfinite(v->x) || !isfinite(v->y) || fabs(v->x) > 1e6 || fabs(v->y) > 1e6 ||
        !isfinite(v->z) || fabs(v->z) > 1e10 ||
        !isfinite(v->s) || !isfinite(v->t) || fabs(v->s) > 2048 || fabs(v->t) > 2048)
        return fail(m, "vertex coordinate range");
    v->rx = raster_coordinate(v->x, R(m, 0x1c4c));
    v->ry = raster_coordinate(v->y, R(m, 0x1c4c));
    return 0;
}
/* Coordinates are in sixteenths. The validated input range bounds every
 * signed product below 2^54, including off-screen and negative vertices. */
static int64_t edge(const struct vertex *a, const struct vertex *b, int64_t x, int64_t y)
{ return (b->rx - a->rx) * (y - a->ry) - (b->ry - a->ry) * (x - a->rx); }
static int inclusive(const struct vertex *a, const struct vertex *b)
{ return b->ry < a->ry || (b->ry == a->ry && b->rx > a->rx); }
/* Register compare order is shared by alpha, stencil and depth (not GL's
 * enum order). Inputs are quantized integers before comparison. */
static int compare(unsigned function, unsigned a, unsigned b)
{
    switch (function) {
    case 0: return 0;
    case 1: return a < b;
    case 2: return a <= b;
    case 3: return a == b;
    case 4: return a >= b;
    case 5: return a > b;
    case 6: return a != b;
    default: return 1;
    }
}
static unsigned stencil_op(unsigned op, unsigned old, unsigned ref)
{
    switch (op) {
    case 0: return old;
    case 1: return 0;
    case 2: return ref;
    case 3: return old == 255 ? 255 : old + 1;
    case 4: return old ? old - 1 : 0;
    case 5: return old ^ 255;
    case 6: return (old + 1) & 255;
    default: return (old - 1) & 255;
    }
}
static unsigned expand(unsigned x, unsigned bits)
{ return (x * 255u + ((1u << bits) - 1u) / 2u) / ((1u << bits) - 1u); }
static uint32_t unpack(unsigned format, uint32_t x)
{
    if (format == 4) return 0xff000000u | expand(x >> 11, 5) << 16 |
        expand((x >> 5) & 63, 6) << 8 | expand(x & 31, 5);
    if (format == 3) return (x & 0x8000 ? 0xff000000u : 0) | expand((x >> 10) & 31, 5) << 16 |
        expand((x >> 5) & 31, 5) << 8 | expand(x & 31, 5);
    if (format == 15) return expand(x >> 12, 4) << 24 | expand((x >> 8) & 15, 4) << 16 |
        expand((x >> 4) & 15, 4) << 8 | expand(x & 15, 4);
    return x;
}
static uint32_t pack(unsigned format, uint32_t x)
{
    if (format == 4) return ((x >> 8) & 0xf800) | ((x >> 5) & 0x7e0) | ((x >> 3) & 31);
    if (format == 3) return ((x >> 16) & 0x8000) | ((x >> 9) & 0x7c00) | ((x >> 6) & 0x3e0) | ((x >> 3) & 31);
    if (format == 15) return ((x >> 16) & 0xf000) | ((x >> 12) & 0xf00) | ((x >> 8) & 0xf0) | ((x >> 4) & 15);
    return x;
}
static unsigned factor(unsigned f, uint32_t s, uint32_t d, uint32_t constant, unsigned shift)
{
    unsigned sc = (s >> shift) & 255, dc = (d >> shift) & 255, sa = s >> 24, da = d >> 24;
    switch (f) {
    case 32: return 0;
    case 33: return 255;
    case 34: return sc;
    case 35: return 255 - sc;
    case 36: return dc;
    case 37: return 255 - dc;
    case 38: return sa;
    case 39: return 255 - sa;
    case 40: return da;
    case 41: return 255 - da;
    case 42: return shift == 24 ? 255 : sa < 255 - da ? sa : 255 - da;
    case 43: return (constant >> shift) & 255;
    case 44: return 255 - ((constant >> shift) & 255);
    case 45: return constant >> 24;
    default: return 255 - (constant >> 24);
    }
}
static int blend_valid(struct r1d *m, unsigned control)
{
    unsigned sf = (control >> 16) & 63, df = (control >> 24) & 63;
    return sf >= 32 && sf <= (m->r200 ? 46u : 42u) && df >= 32 && df <= (m->r200 ? 46u : 41u) && df != 42;
}
static uint32_t blend(struct r1d *m, uint32_t s, uint32_t d)
{
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        unsigned ctl = R(m, m->r200 && (R(m, 0x1c3c) & (1u << 16)) ?
            (shift == 24 ? 0x321c : 0x3220) : 0x1c20);
        unsigned op = (ctl >> 12) & (m->r200 ? 7 : 3);
        int sc = (s >> shift) & 255, dc = (d >> shift) & 255, value;
        if (op == 4 || op == 5) value = op == 4 ? (sc < dc ? sc : dc) : (sc > dc ? sc : dc);
        else {
            int a = sc * (int)factor((ctl >> 16) & 63, s, d, R(m, 0x3218), shift);
            int b = dc * (int)factor((ctl >> 24) & 63, s, d, R(m, 0x3218), shift);
            int sum = op >= 6 ? b - a : op >= 2 ? a - b : a + b;
            value = (sum + 127) / 255;
        }
        if (value < 0) value = 0;
        if (value > 255) value = 255;
        result |= (unsigned)value << shift;
    }
    return result;
}
static uint32_t logic(unsigned op, uint32_t s, uint32_t d)
{
    /* Truth-table encoding from RB3D_ROPCNTL: bits select ~s~d, ~sd,
     * s~d, sd respectively. COPY is 12, XOR is 6. */
    return ((op & 1) ? ~s & ~d : 0) | ((op & 2) ? ~s & d : 0) |
           ((op & 4) ? s & ~d : 0) | ((op & 8) ? s & d : 0);
}
static int fragment(struct r1d *m, const struct r3d_mem *mem, unsigned x, unsigned y,
                    unsigned format, uint32_t color, double z)
{
    unsigned control = R(m, 0x1c3c), zs = R(m, 0x1c2c), cpp = format == 6 ? 4 : 2;
    if (format == 4) m->states |= R1D_RGB565;
    if (control & 0x100) m->states |= (zs & 15) == 0 ? R1D_Z16 : R1D_Z24;
    if (control & 0x80) m->states |= R1D_STENCIL;
    if (control & 1) m->states |= R1D_BLEND;
    if (R(m, 0x1c38) & (1u << 23)) m->states |= R1D_ALPHA;
    if ((R(m, 0x1c38) & (1u << 23)) &&
        !compare((R(m, 0x1c14) >> 8) & 7, color >> 24, R(m, 0x1c14) & 255)) return 0;
    if (control & 0x180) {
        unsigned zcpp = (zs & 15) == 0 ? 2 : 4, max = zcpp == 2 ? 65535 : 0xffffff;
        unsigned pitch = R(m, 0x1c28);
        int64_t at = r1d_surface_offset(zcpp, (pitch & 0x1ff8) * zcpp, (pitch >> 16) & 3, 1, m->r200, x, y);
        if (at < 0) return fail(m, "depth pitch/tiling");
        void *dst = memory(m, mem, (uint64_t)R(m, 0x1c24) + (uint64_t)at, zcpp);
        if (!dst) return -1;
        uint32_t old = 0; memcpy(&old, dst, zcpp);
        unsigned value = (unsigned)nearest_even(fmin(1, fmax(0, z)) * max);
        unsigned refmask = R(m, 0x1d7c), ref = refmask & 255, stencil = old >> 24;
        int spass = !(control & 0x80) || compare((zs >> 12) & 7, ref & (refmask >> 16), stencil & (refmask >> 16));
        int zpass = !(control & 0x100) || compare((zs >> 4) & 7, value, old & max);
        uint32_t next = old;
        if ((control & 0x100) && spass && zpass && (zs & (1u << 30))) next = (next & ~max) | value;
        if (control & 0x80) {
            unsigned op = (zs >> (!spass ? 16 : !zpass ? 24 : 20)) & 7;
            /* R100 (not RV100/RV200) opcode erratum, documented in the
             * original radeon_state.c radeonStencilOpSeparate. */
            if (m->broken_stencil) {
                if (op == 4 || op == 6) op = 7;
                else if (op == 7) op = 5;
            }
            unsigned out = stencil_op(op, stencil, ref);
            unsigned mask = refmask >> 24;
            next = (next & 0xffffff) | ((out & mask) | (stencil & ~mask)) << 24;
        }
        memcpy(dst, &next, zcpp);
        if (!spass || !zpass) return 0;
    }
    unsigned pitch = R(m, 0x1c48);
    int64_t at = r1d_surface_offset(cpp, (pitch & 0x3ffe) * cpp, (pitch >> 16) & 3, 0, m->r200, x, y);
    if (at < 0) return fail(m, "colour pitch/tiling");
    void *dst = memory(m, mem, (uint64_t)R(m, 0x1c40) + (uint64_t)at, cpp);
    if (!dst) return -1;
    uint32_t old = 0; memcpy(&old, dst, cpp);
    if (control & 1) color = blend(m, color, unpack(format, old));
    color = pack(format, color);
    if (control & 0x40) color = logic((R(m, 0x1d80) >> 8) & 15, color, old);
    color = (color & R(m, 0x1d84)) | (old & ~R(m, 0x1d84));
    memcpy(dst, &color, cpp); m->pixels++;
    return 0;
}
static int triangle(struct r1d *m, const struct vertex *a, const struct vertex *b, const struct vertex *c,
                    const struct r3d_mem *mem)
{
    int64_t area = edge(a, b, c->rx, c->ry);
    if (!area) return 0;
    unsigned setup = R(m, 0x1c4c);
    int front = (area < 0) == !!(setup & 1); /* register coordinates grow down */
    unsigned face = (setup >> (front ? 3 : 1)) & 3;
    m->states |= R1D_RASTER;
    if (!face) return 0;
    if (face != 3) return fail(m, "unmodeled point/line polygon mode");
    const struct vertex *provoking = ((setup >> 6) & 3) == 0 ? a : ((setup >> 6) & 3) == 1 ? b : c;
    if (area < 0) { const struct vertex *t = b; b = c; c = t; area = -area; }
    unsigned texture = !!(R(m, 0x1c38) & 0x10);
    unsigned control = R(m, 0x1c3c), format = (control >> 10) & 15, zs = R(m, 0x1c2c);
    if (format != 3 && format != 4 && format != 6 && format != 15) return fail(m, "colour format");
    if ((control & 0x180) && ((zs & 15) != 0 && (zs & 15) != 2)) return fail(m, "depth format");
    if ((control & 0x80) && (zs & 15) != 2) return fail(m, "stencil without Z24S8");
    if (control & 1) {
        if (m->r200 && (control & (1u << 16))) {
            if (!blend_valid(m, R(m, 0x321c)) || !blend_valid(m, R(m, 0x3220))) return fail(m, "blend factors");
        } else if (!blend_valid(m, R(m, 0x1c20))) return fail(m, "blend factors");
    }
    unsigned scissor = R(m, m->r200 ? 0x1c50 : 0x1c38) & 2;
    unsigned width = scissor ? (R(m, 0x1c44) & 0xffff) + 1 : R(m, 0x1c48) & 0x3ffe;
    unsigned height = scissor ? (R(m, 0x1c44) >> 16) + 1 : 2048;
    if (!width || width > 8192 || height > 2049) return fail(m, "render extent");
    int x0 = (int)fmax(0, floor(fmin(a->rx, fmin(b->rx, c->rx)) / 16));
    int y0 = (int)fmax(0, floor(fmin(a->ry, fmin(b->ry, c->ry)) / 16));
    int x1 = (int)fmin(width, floor(fmax(a->rx, fmax(b->rx, c->rx)) / 16) + 1);
    int y1 = (int)fmin(height, floor(fmax(a->ry, fmax(b->ry, c->ry)) / 16) + 1);
    if (scissor) {
        unsigned tl = R(m, 0x26c0);
        if (x0 < (int)(tl & 0x1fff)) x0 = tl & 0x1fff;
        if (y0 < (int)((tl >> 16) & 0x1fff)) y0 = (tl >> 16) & 0x1fff;
        m->states |= R1D_SCISSOR;
    }
    int center = (setup & (1u << 27)) ? 8 : 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        int64_t eu = edge(b, c, x * 16 + center, y * 16 + center);
        int64_t ev = edge(c, a, x * 16 + center, y * 16 + center);
        int64_t ew = edge(a, b, x * 16 + center, y * 16 + center);
        if (eu < 0 || (!eu && !inclusive(b, c)) || ev < 0 || (!ev && !inclusive(c, a)) ||
            ew < 0 || (!ew && !inclusive(a, b))) continue;
        double u = (double)eu / area, v = (double)ev / area, w = (double)ew / area;
        uint32_t color = 0;
        for (unsigned channel = 0; channel < 4; channel++) {
            unsigned shift = channel * 8;
            unsigned shade = (setup >> (shift == 24 ? 10 : 8)) & 3;
            if (shade == 3) return fail(m, "reserved colour interpolation");
            double value = shade == 1 ? ((provoking->color >> shift) & 255) :
                u * ((a->color >> shift) & 255) + v * ((b->color >> shift) & 255) + w * ((c->color >> shift) & 255);
            color |= (unsigned)nearest_even(fmin(255, fmax(0, value))) << shift;
        }
        if (texture) {
            unsigned fmt = R(m, m->r200 ? 0x2c04 : 0x1c58);
            unsigned sz = R(m, m->r200 ? 0x2c0c : 0x1d04);
            unsigned pitch = R(m, m->r200 ? 0x2c10 : 0x1d08) + 32;
            unsigned offset = R(m, m->r200 ? 0x2d00 : 0x1c5c);
            unsigned address = offset & ~31u;
            unsigned tf = fmt & 15, tcpp = tf == 6 ? 4 : 2;
            if ((tf != 3 && tf != 4 && tf != 5 && tf != 6) || !(fmt & 0x80)) return fail(m, "texture format");
            int sx = (int)floor((u * a->s + v * b->s + w * c->s) * ((sz & 0x7ff) + 1));
            int sy = (int)floor((u * a->t + v * b->t + w * c->t) * (((sz >> 16) & 0x7ff) + 1));
            if (sx < 0 || sy < 0) return fail(m, "texture coordinates");
            int64_t at = r1d_surface_offset(tcpp, pitch, (offset >> 2) & 3, 0, m->r200, (unsigned)sx, (unsigned)sy);
            if (at < 0) return fail(m, "texture pitch/tiling");
            void *src = memory(m, mem, (uint64_t)address + (uint64_t)at, tcpp);
            if (!src) return -1;
            uint32_t texel = 0; memcpy(&texel, src, tcpp); color = unpack(tf == 5 ? 15 : tf, texel);
        }
        if (fragment(m, mem, (unsigned)x, (unsigned)y, format, color, u * a->z + v * b->z + w * c->z)) return -1;
    }
    return 0;
}
static int draw(struct r1d *m, unsigned ctl, unsigned fmt, unsigned tex, const uint32_t *inline_data,
                unsigned available, const uint16_t *indices, const struct r3d_mem *mem)
{
    unsigned n = ctl >> 16, kind = ctl & 15, size = size_of(m, fmt, tex);
    struct vertex vertices[64];
    if (n > 64 || n < 3 || (kind != 4 && kind != 5 && kind != 6 && kind != 8)) return fail(m, "primitive/count");
    for (unsigned i = 0; i < n; i++) {
        uint32_t data[32]; unsigned at = 0, index = indices ? indices[i] : i;
        if (size > 32) return fail(m, "vertex size");
        if (inline_data) {
            if ((uint64_t)(i + 1) * size > available) return fail(m, "inline vertex bounds");
            memcpy(data, inline_data + i * size, size * 4);
        } else for (unsigned a = 0; a < m->count; a++) {
            if (at + m->arrays[a].size > 32) return fail(m, "array size");
            void *p = memory(m, mem, (uint64_t)m->arrays[a].address + (uint64_t)index * m->arrays[a].stride * 4u, m->arrays[a].size * 4u);
            if (!p) return -1;
            memcpy(data + at, p, m->arrays[a].size * 4u); at += m->arrays[a].size;
        }
        if (!inline_data && at != size) return fail(m, "array vertex format");
        if (vertex(m, data, size, fmt, tex, ctl, &vertices[i])) return -1;
    }
    if (kind == 8) {
        if (n != 3) return fail(m, "rectangle count");
        struct vertex fourth = vertices[0]; fourth.x = vertices[0].x + vertices[2].x - vertices[1].x;
        fourth.y = vertices[0].y + vertices[2].y - vertices[1].y;
        fourth.s = vertices[0].s + vertices[2].s - vertices[1].s;
        fourth.t = vertices[0].t + vertices[2].t - vertices[1].t;
        fourth.rx = vertices[0].rx + vertices[2].rx - vertices[1].rx;
        fourth.ry = vertices[0].ry + vertices[2].ry - vertices[1].ry;
        return triangle(m, &vertices[0], &vertices[1], &vertices[2], mem) || triangle(m, &vertices[0], &vertices[2], &fourth, mem) ? -1 : 0;
    }
    for (unsigned i = 2; i < n; i++) {
        if (kind == 4 && i % 3 != 2) continue;
        unsigned a = kind == 5 ? 0 : i - 2;
        if (triangle(m, &vertices[a], &vertices[i - 1], &vertices[i], mem)) return -1;
    }
    return 0;
}
int r1d_packet(struct r1d *m, unsigned op, const uint32_t *p, unsigned n, const struct r3d_mem *mem)
{
    unsigned fmt = R(m, m->r200 ? 0x2088 : 0x2080), tex = m->r200 ? R(m, 0x208c) : 0;
    if (op == 0x10) return 0;
    if (op == 0x2f) {
        if (!n || !p[0] || p[0] > 16) return fail(m, "array count");
        m->count = p[0]; unsigned k = 1;
        for (unsigned a = 0; a < m->count; a += 2) {
            if (k >= n) return fail(m, "array descriptor bounds");
            unsigned pair = p[k++];
            for (unsigned j = a; j < m->count && j < a + 2; j++) {
                if (k >= n) return fail(m, "array packet bounds");
                m->arrays[j].size = pair & 255; m->arrays[j].stride = (pair >> 8) & 255;
                m->arrays[j].address = p[k++]; pair >>= 16;
            }
        }
        return k == n ? 0 : fail(m, "array packet length");
    }
    if (op == 0x23 && n >= 4) {
        m->count = 1; m->arrays[0].address = p[0];
        m->arrays[0].size = m->arrays[0].stride = size_of(m, p[2], 0);
        unsigned count = p[3] >> 16;
        const uint16_t *idx = ((p[3] >> 4) & 3) == 1 ? (const uint16_t *)(p + 4) : NULL;
        if (idx && count > (n - 4) * 2) return fail(m, "index bounds");
        return draw(m, p[3], p[2], 0, NULL, 0, idx, mem);
    }
    if (op == 0x29 && n >= 2) return draw(m, p[1], p[0], 0, p + 2, n - 2, NULL, mem);
    if (op == 0x35 && n) return draw(m, p[0], fmt, tex, p + 1, n - 1, NULL, mem);
    if (op == 0x34 && n == 1) return draw(m, p[0], fmt, tex, NULL, 0, NULL, mem);
    if (op == 0x36 && n == 1) { m->pending = p[0]; return 0; }
    if (op == 0x33 && n == 3 && m->pending) {
        unsigned ctl = m->pending; m->pending = 0;
        const uint16_t *idx = memory(m, mem, p[1], (ctl >> 16) * 2u);
        return idx ? draw(m, ctl, fmt, tex, NULL, 0, idx, mem) : -1;
    }
    return fail(m, "unsupported packet");
}
