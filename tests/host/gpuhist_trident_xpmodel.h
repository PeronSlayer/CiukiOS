/* SPDX-License-Identifier: MIT
 * Independent host model of the Trident Blade XP engine as far as the
 * fx-tridentxp round 2 grammar defines it (docs/design/
 * trident-blade-3d-commands.md, "XP engine"). It shares no code with the
 * builder, the verifier or the executor: it sees register writes through an
 * MMIO callback and, when the DMA doorbell (0x2368) is written, fetches the
 * command buffer from its own bus-address map and executes it.
 * Documented/observed behaviour only: interior sample points (round 6: integer
 * positions, the vendor sending GL positions minus half a pixel), no silicon edge
 * rules, no dither; words it cannot place are counted as unsupported and
 * draw nothing (round 4 added stipple, strips and fills, round 5 the texture
 * unit, see "the texture unit" below). Conventions that are exact-chip items:
 * Z [0,1] stored as round(z * 0xffff) (16-bit) or, round 5 (lead decision
 * 1: the ICD's glClear writes z x 0xffffffff there), round(z * 0xffffffff)
 * (32-bit Z, 0x2c28 bit 17); the 2D fill's 0x2150 read as pitch bytes in
 * bits 31-18 (a multiple of 16) and base / 16 in bits 21-0; 565 write-mask
 * bits select whole channels. Round 3 (also
 * exact-chip items): a point lights pixel (floor x, floor y); a one-pixel
 * line steps max(|dx|,|dy|) pixels from its first vertex (the last vertex's
 * pixel excluded) with linear attributes; fog blends RGB toward 0x2c0c with
 * the interpolated per-vertex factor (bits 31-24 of the fog dword), alpha
 * unchanged. */
#ifndef GPUHIST_TRIDENT_XPMODEL_H
#define GPUHIST_TRIDENT_XPMODEL_H
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

struct xpm {
    unsigned char *vram;
    unsigned vram_bytes;
    const uint32_t *bus_view;  /* host view of the bus-master buffer */
    uint32_t bus_base;
    unsigned bus_words;
    uint32_t r[0x1000 / 4];    /* 0x2000 + 4*i */
    uint32_t dma_len, dma_addr;
    unsigned kicks, triangles, lines, points, pixels, zfails, afails, unsupported, busy_reads;
    unsigned write_lo, write_hi;   /* byte range of every pixel/Z write */
    uint32_t fmt;
    /* fx-tridentxp round 4: strip slots, line-stipple count, indexed tables, fills */
    uint32_t slot[3][12];   /* round 8: up to 12 words per vertex (X Y Z W ARGB fog U V U1 V1) */
    unsigned slot_valid, style_count, table_sel, table_idx, fills, continuations, stipple_skips;
    uint32_t table[4][64];
    unsigned texels, tex_lo, tex_hi;   /* round 5: textured fragments; byte range of every texel read */
    unsigned wrap;                     /* round 6: the wrap bits of the first texture block's 0x2d00 */
    unsigned wrap1, texels1;           /* round 8: unit 1's wrap bits (second block's 0x2d00); unit-1 texel fetches */
};
static float xpm_f(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static unsigned xpm_cmp(unsigned f, unsigned a, unsigned b)
{
    switch (f) {
    case 0: return 0; case 1: return a < b; case 2: return a == b; case 3: return a <= b;
    case 4: return a > b; case 5: return a != b; case 6: return a >= b; default: return 1;
    }
}
static void xpm_touch(struct xpm *m, unsigned off, unsigned n)
{
    assert((uint64_t)off + n <= m->vram_bytes);
    if (!m->write_hi || off < m->write_lo) m->write_lo = off;
    if (off + n > m->write_hi) m->write_hi = off + n;
}
static double xpm_factor(uint32_t code, const double S[4], const double D[4], unsigned q)
{
    const int minus = (code & 0x4100) == 0x4100;
    double v;
    switch (code & ~0x4100u) {
    case 0x0000: v = 0; break;
    case 0x0420: v = S[q] / 255; break;
    case 0x0820: v = S[0] / 255; break;
    case 0x0c40: v = D[0] / 255; break;
    case 0x1040: v = D[q] / 255; break;
    case 0x1400: v = q ? fmin(S[0] / 255, 1 - D[0] / 255) : 1; return v; /* SATURATE, 0x1500 & ~0x4100 */
    default: assert(!"model: unknown blend factor"); v = 0;
    }
    return minus ? 1 - v : v;
}
/* One fragment at pixel (x, y) with colour S (A, R, G, B in 0..255, rounded), window Z zz and fog factor f. */
static void xpm_pixel(struct xpm *m, unsigned x, unsigned y, double S[4], double zz, double f)
{
    const uint32_t en = m->r[0xc04 / 4];
    const uint32_t cfmt = m->r[0xc54 / 4], cbase = m->r[0xc50 / 4];
    const unsigned dcpp = (cfmt >> 16 & 0xff) == 0x33 ? 4 : 2, dpitch = cfmt & 0xffff;
    const uint32_t zctl = m->r[0xc28 / 4], zbase = m->r[0xc24 / 4];
    const unsigned zbytes = (zctl >> 17 & 1) ? 4 : 2, zpitch = zctl & 0xffff;
    const unsigned y1 = m->r[0xc80 / 4] >> 16 & 0xfff, y2 = m->r[0xc80 / 4] & 0xfff,
        x1 = m->r[0xc84 / 4] >> 16 & 0xfff, x2 = m->r[0xc84 / 4] & 0xfff;
    const uint32_t mask = m->r[0xc94 / 4], at = m->r[0xc34 / 4], bl = m->r[0xc3c / 4];
    if (x < x1 || x >= x2 || y < y1 || y >= y2) return;
    /* round 4 (exact-chip convention): polygon stipple entry y mod 32, bit 31 - x mod 32 (C:stipple, pstip:) */
    if ((en >> 12 & 1) && !(m->table[3][y & 31] >> (31 - (x & 31)) & 1)) { ++m->stipple_skips; return; }
    if (en >> 2 & 1) {                                   /* fog: RGB toward the fog colour, alpha kept */
        const uint32_t fc = m->r[0xc0c / 4];
        for (unsigned q = 1; q < 4; ++q) S[q] = floor(f * S[q] + (1 - f) * (fc >> (24 - 8 * q) & 255) + .5);
    }
    if ((en >> 15 & 1) && !xpm_cmp(at >> 29, (unsigned)S[0], at >> 16 & 255)) { ++m->afails; return; }
    unsigned zv = 0, zoff = 0;
    if (en >> 20 & 1) {
        zv = (unsigned)floor(zz * (zbytes == 2 ? 65535.0 : 4294967295.0) + .5);
        zoff = zbase + y * zpitch + x * zbytes;
        unsigned old = 0;
        assert((uint64_t)zoff + zbytes <= m->vram_bytes);
        if (zbytes == 2) { uint16_t s; memcpy(&s, m->vram + zoff, 2); old = s; }
        else { uint32_t s; memcpy(&s, m->vram + zoff, 4); old = s; }
        if (!xpm_cmp(zctl >> 29, zv, old)) { ++m->zfails; return; }
    }
    const unsigned doff = cbase + y * dpitch + x * dcpp;
    assert((uint64_t)doff + dcpp <= m->vram_bytes);
    double D[4] = {255, 0, 0, 0};
    uint32_t old = 0;
    if (dcpp == 4) { memcpy(&old, m->vram + doff, 4); for (unsigned q = 0; q < 4; ++q) D[q] = old >> (24 - 8 * q) & 255; }
    else { uint16_t s; memcpy(&s, m->vram + doff, 2); old = s;
        D[1] = (s >> 11) * 255 / 31; D[2] = (s >> 5 & 63) * 255 / 63; D[3] = (s & 31) * 255 / 31; }
    double o[4] = {S[0], S[1], S[2], S[3]};
    if (en >> 1 & 1)
        for (unsigned q = 0; q < 4; ++q)
            o[q] = floor(fmin(255, S[q] * xpm_factor(bl >> 16, S, D, q) + D[q] * xpm_factor(bl & 0xffff, S, D, q)) + .5);
    xpm_touch(m, doff, dcpp);
    if (dcpp == 4) {
        uint32_t v = (uint32_t)o[0] << 24 | (uint32_t)o[1] << 16 | (uint32_t)o[2] << 8 | (uint32_t)o[3];
        v = (v & mask) | (old & ~mask);
        memcpy(m->vram + doff, &v, 4);
    } else {
        uint16_t v = (uint16_t)(((unsigned)o[1] * 31 + 127) / 255 << 11 | ((unsigned)o[2] * 63 + 127) / 255 << 5 |
                                ((unsigned)o[3] * 31 + 127) / 255);
        uint16_t keep = (uint16_t)(((mask >> 16 & 0xf8) == 0xf8 ? 0 : 0xf800) | ((mask >> 8 & 0xfc) == 0xfc ? 0 : 0x07e0) |
                                   ((mask & 0xf8) == 0xf8 ? 0 : 0x001f));
        v = (uint16_t)((v & ~keep) | (old & keep));
        memcpy(m->vram + doff, &v, 2);
    }
    if ((en >> 20 & 1) && (en >> 19 & 1)) {
        xpm_touch(m, zoff, zbytes);
        if (zbytes == 2) { uint16_t s = (uint16_t)zv; memcpy(m->vram + zoff, &s, 2); }
        else { uint32_t s = zv; memcpy(m->vram + zoff, &s, 4); }
    }
    ++m->pixels;
}
struct xpm_vertex { double x, y, z, f, w, u, v, u1, v1; uint32_t c; };
/* round 8 (mtri:): the vertex words of the format; the second U/V pair (0x300) follows the first */
static unsigned xpm_per(uint32_t fmt)
{
    return 3 + !!(fmt & 0x8000) + !!(fmt & 0x1000) + !!(fmt & 0x4000) + ((fmt & 0xc00) ? 2 : 0) + ((fmt & 0x300) ? 2 : 0);
}
static void xpm_vertices(const struct xpm *m, const uint32_t *vw, unsigned n, struct xpm_vertex *p)
{
    const unsigned z = !!(m->fmt & 0x8000), fog = !!(m->fmt & 0x1000), w = !!(m->fmt & 0x4000),
        uv = (m->fmt & 0xc00) ? 2 : 0, uv1 = (m->fmt & 0x300) ? 2 : 0, per = xpm_per(m->fmt);
    for (unsigned i = 0; i < n; ++i) {
        const uint32_t *q = vw + i * per;
        p[i].x = xpm_f(q[0]); p[i].y = xpm_f(q[1]); p[i].z = z ? xpm_f(q[2]) : 0;
        p[i].w = w ? xpm_f(q[2 + z]) : 1;
        p[i].c = q[2 + z + w]; p[i].f = fog ? (q[3 + z + w] >> 24) / 255.0 : 1;
        p[i].u = uv ? xpm_f(q[3 + z + w + fog]) : 0; p[i].v = uv ? xpm_f(q[4 + z + w + fog]) : 0;
        p[i].u1 = uv1 ? xpm_f(q[5 + z + w + fog]) : 0; p[i].v1 = uv1 ? xpm_f(q[6 + z + w + fog]) : 0;
    }
}
/* ---- fx-tridentxp round 5: the texture unit (tex: captures; exact-chip conventions noted) -------------------
 * Level l: base 0x2d50 + 4l, row pitch / width / height in the 16-bit halves of 0x2d80.. / 0x2d98.. / 0x2db0..
 * (level 2k in bits 31-16, 2k + 1 in 15-0); format byte 0x2d00 bits 15-8; filters 0x2d30; GL_REPEAT wrap. Texel
 * centres at (i + 0.5) / size; LOD from the pixel's U/V derivatives as GL 1.1 section 3.8.5 defines it (the
 * engine's own LOD arithmetic is an exact-chip item); combiner 0x2d04 read as colour selector in bits 15-8 (0x12
 * texel x fragment, 0x11 fragment, 0x22 texel, 0x21 GL DECAL) and alpha selector in bits 7-0 (0x04 / 0x14 texel x
 * fragment, 0x12 fragment, 0x24 texel), the reading under which every captured word gives its GL environment.
 * Round 6 (exact-chip items): bits 23-16 = 0xd0 select GL BLEND for the colour, C = Cf (1 - Ct) + Cc Ct with Cc the
 * environment colour of 0x2d2c (16 bpp: A8 R5 G6 B5 bytes, 32 bpp: A8R8G8B8); the 0x2d00 low byte's bit 1 / bit 4
 * clamp s / t to the edge texels (GL_CLAMP; whether the engine blends a border colour under linear filtering is not
 * known, the model clamps to the edge). */
static unsigned xpm_half(const struct xpm *m, unsigned reg, unsigned l)
{
    return m->r[(reg - 0x2000 + 4 * (l / 2)) / 4] >> (l & 1 ? 0 : 16) & 0xffffu;
}
/* round 8 (mtri:, exact-chip reading): a unit is (first slot, format byte, wrap bits, filter, combiner): unit 0 slot 0,
 * 0x2d00 bits 15-8, block 1's wrap, 0x2d30, 0x2d04; unit 1 the slot of 0x2d38 bits 27-24, 0x2d0c bits 7-0, block 2's
 * wrap, 0x2d34, 0x2d14. Unit 0's levels end at unit 1's first slot when unit 1 is on. */
struct xpm_unit { unsigned first, end, fb, wrap; uint32_t filter, combiner; };
static void xpm_texel(struct xpm *m, const struct xpm_unit *un, unsigned level, int tx, int ty, double out[4])
{
    const unsigned l = un->first + level, fb = un->fb, wf = xpm_half(m, 0x2d98, l), hf = xpm_half(m, 0x2db0, l);
    const unsigned w = wf & 0xfff, h = hf & 0xfff, pitch = xpm_half(m, 0x2d80, l), bpt = fb == 0x40 || fb == 0x20 || fb == 0x30 ? 1 : 2;
    assert(w && h && pitch == w * bpt && "model: level fields");
    const unsigned wrap = un->wrap;   /* round 6: bit 1 clamps s, bit 4 clamps t (block 1; block 2 writes 0x80) */
    const unsigned x = (wrap & 2) ? (unsigned)(tx < 0 ? 0 : tx >= (int)w ? (int)w - 1 : tx)
                                  : (unsigned)(((tx % (int)w) + (int)w) % (int)w),
                   y = (wrap & 0x10) ? (unsigned)(ty < 0 ? 0 : ty >= (int)h ? (int)h - 1 : ty)
                                     : (unsigned)(((ty % (int)h) + (int)h) % (int)h);
    const unsigned at = m->r[(0xd50 + 4 * l) / 4] + y * pitch + x * bpt;
    assert((uint64_t)at + bpt <= m->vram_bytes);
    if (!m->tex_hi || at < m->tex_lo) m->tex_lo = at;
    if (at + bpt > m->tex_hi) m->tex_hi = at + bpt;
    if (un->first) ++m->texels1;
    unsigned t = m->vram[at];
    if (bpt == 2) t |= (unsigned)m->vram[at + 1] << 8;
    double a = 255, r, g, b;
    switch (fb) {
    case 0x8c: a = (t >> 12) * 17; r = (t >> 8 & 15) * 17; g = (t >> 4 & 15) * 17; b = (t & 15) * 17; break;
    case 0x84: r = (t >> 11) * 255 / 31.; g = (t >> 5 & 63) * 255 / 63.; b = (t & 31) * 255 / 31.; break;
    case 0x88: a = (t >> 15) * 255; r = (t >> 10 & 31) * 255 / 31.; g = (t >> 5 & 31) * 255 / 31.; b = (t & 31) * 255 / 31.; break;
    case 0x40: a = t; r = g = b = 0; break;
    case 0x20: r = g = b = t; break;
    case 0x28: a = t >> 8; r = g = b = t & 255; break;
    case 0x30: a = r = g = b = t; break;
    default: assert(!"model: texel format"); r = g = b = 0;
    }
    out[0] = a; out[1] = r; out[2] = g; out[3] = b;
}
static void xpm_level_sample(struct xpm *m, const struct xpm_unit *un, unsigned l, double u, double v, unsigned linear,
                             double out[4])
{
    const double w = xpm_half(m, 0x2d98, un->first + l) & 0xfff, h = xpm_half(m, 0x2db0, un->first + l) & 0xfff;
    if (!linear) { xpm_texel(m, un, l, (int)floor(u * w), (int)floor(v * h), out); return; }
    const double x = u * w - .5, y = v * h - .5, fx = x - floor(x), fy = y - floor(y);
    double t[4][4];
    for (unsigned k = 0; k < 4; ++k) xpm_texel(m, un, l, (int)floor(x) + (int)(k & 1), (int)floor(y) + (int)(k >> 1), t[k]);
    for (unsigned q = 0; q < 4; ++q)
        out[q] = (1 - fx) * (1 - fy) * t[0][q] + fx * (1 - fy) * t[1][q] + (1 - fx) * fy * t[2][q] + fx * fy * t[3][q];
}
static struct xpm_unit xpm_unit_of(const struct xpm *m, unsigned unit)
{
    const unsigned two = (m->r[0xc04 / 4] & 0x700) == 0x700, first1 = m->r[0xd38 / 4] >> 24 & 15;
    if (!unit) return (struct xpm_unit){0, two ? first1 : 12, m->r[0xd00 / 4] >> 8 & 0xff, m->wrap, m->r[0xd30 / 4], m->r[0xd04 / 4]};
    return (struct xpm_unit){first1, 12, m->r[0xd0c / 4] & 0xff, m->wrap1, m->r[0xd34 / 4], m->r[0xd14 / 4]};
}
/* Level-0 size of a unit (for its LOD). */
static void xpm_unit_size(const struct xpm *m, unsigned unit, double *w, double *h)
{
    const struct xpm_unit un = xpm_unit_of(m, unit);
    *w = xpm_half(m, 0x2d98, un.first) & 0xfff; *h = xpm_half(m, 0x2db0, un.first) & 0xfff;
}
static void xpm_texture_unit(struct xpm *m, unsigned unit, double u, double v, double lod, double S[4])
{
    const struct xpm_unit un = xpm_unit_of(m, unit);
    const uint32_t f = un.filter, cw = un.combiner;
    const unsigned mip = f >> 24 & 3, minl = !!(f & 0x90000), magl = !!(f & 0x2400);
    assert(un.first < 12 && "model: unit 1 slot");
    unsigned levels = 0;
    while (un.first + levels < un.end && xpm_half(m, 0x2d98, un.first + levels)) ++levels;
    double T[4];
    const double c = magl && !minl && mip == 1 ? .5 : 0;   /* GL 1.1 3.8.6 */
    if (lod <= c || !mip) xpm_level_sample(m, &un, 0, u, v, lod <= c ? magl : minl, T);
    else {
        const double top = levels - 1;
        if (mip == 1) {
            double d = lod <= .5 ? 0 : ceil(lod + .5) - 1;
            xpm_level_sample(m, &un, (unsigned)fmin(d, top), u, v, minl, T);
        } else {
            const double lo = fmin(floor(lod), top), hi = fmin(lo + 1, top), fr = lod >= top ? 0 : lod - floor(lod);
            double a[4], b[4];
            xpm_level_sample(m, &un, (unsigned)lo, u, v, minl, a);
            xpm_level_sample(m, &un, (unsigned)hi, u, v, minl, b);
            for (unsigned q = 0; q < 4; ++q) T[q] = (1 - fr) * a[q] + fr * b[q];
        }
    }
    for (unsigned q = 0; q < 4; ++q) T[q] = floor(T[q] + .5);
    /* round 8 (exact-chip reading): unit 1's colour selectors 0x82 / 0x84 / 0x42 / 0x44 read as unit 0's 0x12 / 0x11 /
     * 0x22 / 0x21 with the previous stage's output in place of the fragment colour (the reading under which every
     * captured unit-1 word gives its GL environment) */
    unsigned cs = cw >> 8 & 0xff;
    const unsigned as = cw & 0xff;
    if (unit) {
        switch (cs) {
        case 0x82: cs = 0x12; break;
        case 0x84: cs = 0x11; break;
        case 0x42: cs = 0x22; break;
        case 0x44: cs = 0x21; break;
        default: assert(!"model: unit-1 colour selector");
        }
    }
    double o[4];
    const unsigned c32 = (m->r[0xc54 / 4] >> 16 & 0xff) == 0x33;
    const uint32_t ec = m->r[0xd2c / 4];
    const double env[4] = {ec >> 24, c32 ? (ec >> 16 & 255) : (ec >> 16 & 31) * 255 / 31.,
                           c32 ? (ec >> 8 & 255) : (ec >> 8 & 63) * 255 / 63., c32 ? (ec & 255) : (ec & 31) * 255 / 31.};
    for (unsigned q = 1; q < 4; ++q) {
        if ((cw >> 16 & 0xff) == 0xd0) {   /* round 6: GL BLEND (texenvcolor: captures) */
            assert(cs == 0x12 && "model: BLEND colour selector");
            o[q] = floor((S[q] * (255 - T[q]) + env[q] * T[q]) / 255 + .5);
            continue;
        }
        switch (cs) {
        case 0x12: o[q] = floor(T[q] * S[q] / 255 + .5); break;
        case 0x11: o[q] = S[q]; break;
        case 0x22: o[q] = T[q]; break;
        case 0x21: o[q] = floor((S[q] * (255 - T[0]) + T[q] * T[0]) / 255 + .5); break;
        default: assert(!"model: combiner colour selector"); o[q] = 0;
        }
    }
    switch (as) {
    case 0x04: case 0x14: o[0] = floor(T[0] * S[0] / 255 + .5); break;
    case 0x12: o[0] = S[0]; break;
    case 0x24: o[0] = T[0]; break;
    default: assert(!"model: combiner alpha selector"); o[0] = 0;
    }
    for (unsigned q = 0; q < 4; ++q) S[q] = o[q];
    ++m->texels;
}
static void xpm_texture(struct xpm *m, double u, double v, double lod, double S[4]) { xpm_texture_unit(m, 0, u, v, lod, S); }
static int xpm_two_units(const struct xpm *m) { return (m->fmt & 0x300) && (m->r[0xc04 / 4] & 0x700) == 0x700; }
static void xpm_draw(struct xpm *m, const uint32_t *vw)
{
    struct xpm_vertex p[3];
    xpm_vertices(m, vw, 3, p);
    ++m->triangles;
    const double area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
    if (!area) return;
    const unsigned y1 = m->r[0xc80 / 4] >> 16 & 0xfff, y2 = m->r[0xc80 / 4] & 0xfff,
        x1 = m->r[0xc84 / 4] >> 16 & 0xfff, x2 = m->r[0xc84 / 4] & 0xfff;
    for (unsigned y = y1; y < y2; ++y) for (unsigned x = x1; x < x2; ++x) {
        /* round 6 (lead decision 4, exact-chip convention): the vendor sends GL's window position minus half a
         * pixel, so the engine is taken to sample pixel (x, y) at integer coordinates */
        double px = x, py = y, l[3];
        l[0] = ((p[1].x - px) * (p[2].y - py) - (p[1].y - py) * (p[2].x - px)) / area;
        l[1] = ((p[2].x - px) * (p[0].y - py) - (p[2].y - py) * (p[0].x - px)) / area;
        l[2] = 1 - l[0] - l[1];
        if (l[0] <= 0 || l[1] <= 0 || l[2] <= 0) continue;
        double S[4] = {0, 0, 0, 0};
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned q = 0; q < 4; ++q) S[q] += l[i] * (p[i].c >> (24 - 8 * q) & 255);
        for (unsigned q = 0; q < 4; ++q) S[q] = floor(S[q] + .5);
        if ((m->r[0xc04 / 4] & 0x500) == 0x500) {
            /* perspective-correct s, t: weights l_i W_i; derivatives from the neighbouring pixel centres */
            double uvq[3][4];
            for (unsigned k = 0; k < 3; ++k) {
                const double qx = px + (k == 1), qy = py + (k == 2);
                double b0 = ((p[1].x - qx) * (p[2].y - qy) - (p[1].y - qy) * (p[2].x - qx)) / area;
                double b1 = ((p[2].x - qx) * (p[0].y - qy) - (p[2].y - qy) * (p[0].x - qx)) / area, b2 = 1 - b0 - b1;
                const double d = b0 * p[0].w + b1 * p[1].w + b2 * p[2].w;
                uvq[k][0] = (b0 * p[0].w * p[0].u + b1 * p[1].w * p[1].u + b2 * p[2].w * p[2].u) / d;
                uvq[k][1] = (b0 * p[0].w * p[0].v + b1 * p[1].w * p[1].v + b2 * p[2].w * p[2].v) / d;
                uvq[k][2] = (b0 * p[0].w * p[0].u1 + b1 * p[1].w * p[1].u1 + b2 * p[2].w * p[2].u1) / d;   /* round 8 */
                uvq[k][3] = (b0 * p[0].w * p[0].v1 + b1 * p[1].w * p[1].v1 + b2 * p[2].w * p[2].v1) / d;
            }
            for (unsigned unit = 0; unit < 1u + (unsigned)xpm_two_units(m); ++unit) {
                double tw, th;
                xpm_unit_size(m, unit, &tw, &th);
                const unsigned c = 2 * unit;
                const double dux = (uvq[1][c] - uvq[0][c]) * tw, dvx = (uvq[1][c + 1] - uvq[0][c + 1]) * th;
                const double duy = (uvq[2][c] - uvq[0][c]) * tw, dvy = (uvq[2][c + 1] - uvq[0][c + 1]) * th;
                const double rho = fmax(sqrt(dux * dux + dvx * dvx), sqrt(duy * duy + dvy * dvy));
                xpm_texture_unit(m, unit, uvq[0][c], uvq[0][c + 1], rho > 0 ? log2(rho) : -100, S);
            }
        }
        xpm_pixel(m, x, y, S, l[0] * p[0].z + l[1] * p[1].z + l[2] * p[2].z,
                  l[0] * p[0].f + l[1] * p[1].f + l[2] * p[2].f);
    }
}
static void xpm_point(struct xpm *m, const uint32_t *vw)
{
    struct xpm_vertex p[1];
    xpm_vertices(m, vw, 1, p);
    ++m->points;
    double S[4];
    for (unsigned q = 0; q < 4; ++q) S[q] = p[0].c >> (24 - 8 * q) & 255;
    /* round 7 (tpoint:): a textured point samples the vertex's s, t (GL 1.1 3.3: every fragment of a point takes the
     * vertex's coordinates; no derivative, so the magnification filter) */
    if ((m->fmt & 0x4c00) == 0x4c00) xpm_texture(m, p[0].u, p[0].v, -100, S);
    if (xpm_two_units(m)) xpm_texture_unit(m, 1, p[0].u1, p[0].v1, -100, S);   /* round 8: mprim:0 */
    if (p[0].x >= 0 && p[0].y >= 0) xpm_pixel(m, (unsigned)floor(p[0].x), (unsigned)floor(p[0].y), S, p[0].z, p[0].f);
}
static void xpm_line(struct xpm *m, const uint32_t *vw)
{
    struct xpm_vertex p[2];
    xpm_vertices(m, vw, 2, p);
    ++m->lines;
    const double dx = p[1].x - p[0].x, dy = p[1].y - p[0].y;
    const unsigned n = (unsigned)ceil(fmax(fabs(dx), fabs(dy)));
    const uint32_t en = m->r[0xc04 / 4], ls = m->r[0xc8c / 4];
    for (unsigned k = 0; k < n; ++k) {
        const double t = (double)k / n, x = p[0].x + dx * t, y = p[0].y + dy * t;
        /* round 4 (exact-chip convention): the line pattern advances once per stepped pixel, bit
         * (count / factor) mod 16 enabling it; draw bit 20 restarts the count */
        if (en >> 11 & 1) {
            const unsigned factor = (ls & 0xffff) ? ls & 0xffff : 1, bit = ls >> 16 >> ((m->style_count++ / factor) & 15) & 1;
            if (!bit) { ++m->stipple_skips; continue; }
        }
        double S[4];
        for (unsigned q = 0; q < 4; ++q)
            S[q] = floor((1 - t) * (p[0].c >> (24 - 8 * q) & 255) + t * (p[1].c >> (24 - 8 * q) & 255) + .5);
        if ((m->fmt & 0x4c00) == 0x4c00) {
            /* round 7 (tline:, exact-chip convention): s, t perspective-correct along the line (weights (1 - t) W0
             * and t W1); the LOD from the change of the texel position over one stepped pixel */
            double uv[2][4];
            for (unsigned j = 0; j < 2; ++j) {
                const double tt = (double)(k + j) / n, d = (1 - tt) * p[0].w + tt * p[1].w;
                uv[j][0] = ((1 - tt) * p[0].w * p[0].u + tt * p[1].w * p[1].u) / d;
                uv[j][1] = ((1 - tt) * p[0].w * p[0].v + tt * p[1].w * p[1].v) / d;
                uv[j][2] = ((1 - tt) * p[0].w * p[0].u1 + tt * p[1].w * p[1].u1) / d;   /* round 8: mprim:1 */
                uv[j][3] = ((1 - tt) * p[0].w * p[0].v1 + tt * p[1].w * p[1].v1) / d;
            }
            for (unsigned unit = 0; unit < 1u + (unsigned)xpm_two_units(m); ++unit) {
                double tw, th;
                xpm_unit_size(m, unit, &tw, &th);
                const unsigned c = 2 * unit;
                const double du = (uv[1][c] - uv[0][c]) * tw, dv = (uv[1][c + 1] - uv[0][c + 1]) * th, rho = sqrt(du * du + dv * dv);
                xpm_texture_unit(m, unit, uv[0][c], uv[0][c + 1], rho > 0 ? log2(rho) : -100, S);
            }
        }
        if (x >= 0 && y >= 0)
            xpm_pixel(m, (unsigned)floor(x), (unsigned)floor(y), S, (1 - t) * p[0].z + t * p[1].z,
                      (1 - t) * p[0].f + t * p[1].f);
    }
}
/* round 4: the 2D solid fill (X.Org xp_xaa.c; vendor C:clear): 0x2150 pitch << 18 | base >> 4, 0x2138 x << 16 | y,
 * 0x2140 w << 16 | h, colour 0x2158, bytes per pixel from the command (1: 16-bit, 2: 32-bit), unclipped. */
static void xpm_fill(struct xpm *m)
{
    const uint32_t cmd = m->r[0x124 / 4], dst = m->r[0x150 / 4], xy = m->r[0x138 / 4], wh = m->r[0x140 / 4];
    assert((cmd == 0xf0010102u || cmd == 0xf0010202u) && m->r[0x128 / 4] == 0x4000u && "model: solid fill only");
    const unsigned cpp = cmd == 0xf0010202u ? 4 : 2, pitch = (dst >> 18) & ~15u, base = (dst & 0x3fffffu) << 4;
    for (unsigned y = 0; y < (wh & 0xffff); ++y) for (unsigned x = 0; x < (wh >> 16); ++x) {
        const unsigned off = base + ((xy & 0xffff) + y) * pitch + ((xy >> 16) + x) * cpp;
        xpm_touch(m, off, cpp);
        if (cpp == 4) memcpy(m->vram + off, &m->r[0x158 / 4], 4);
        else { uint16_t v = (uint16_t)m->r[0x158 / 4]; memcpy(m->vram + off, &v, 2); }
    }
    ++m->fills;
}
static void xpm_execute(struct xpm *m, const uint32_t *w, unsigned n)
{
    for (unsigned i = 0; i < n;) {
        const uint32_t t = w[i];
        if ((t & 0xffff000fu) == 0x7f88000fu) {
            assert(i + 1 < n);
            const unsigned r = (t >> 4) & 0x3ff;
            m->r[r] = w[i + 1];
            if (r == 0xcbc / 4) { m->table_sel = w[i + 1] >> 16 & 3; m->table_idx = w[i + 1] & 63; }
            if (r == 0xcc0 / 4) { m->table[m->table_sel][m->table_idx] = w[i + 1]; m->table_idx = (m->table_idx + 1) & 63; }
            if (r == 0x124 / 4) xpm_fill(m);
            if (r == 0xd00 / 4 && !(w[i + 1] & 0x80)) m->wrap = w[i + 1] & 0x12;   /* round 6 (exact-chip reading) */
            if (r == 0xd00 / 4 && (w[i + 1] & 0x80)) m->wrap1 = w[i + 1] & 0x12;   /* round 8: unit 1 (u1clamps:) */
            i += 2;
        } else if (t == 0xff800000u) ++i;
        else if (((t & ~0x10u) == 0xffe07081u || (t & ~0x10u) == 0xffe03881u) && (m->fmt & 0xf0) == 0x20 &&
                 m->slot_valid && !!(t & 0x10) == !!(m->fmt & 0x300)) {
            /* round 4 (stripn:, fann:): one vertex; 0x3881 keeps slots (a, c), 0x7081 keeps (c, b) (derived from
             * the vendor's strip and fan orders; exact-chip item); round 8: bit 4 with the second U/V pair */
            const unsigned per = xpm_per(m->fmt);
            assert(i + 1 + per <= n && per <= 12);
            uint32_t a[12], b[12], c[12];
            memcpy(a, m->slot[0], sizeof a); memcpy(b, m->slot[1], sizeof b); memcpy(c, m->slot[2], sizeof c);
            if ((t & ~0x10u) == 0xffe03881u) { memcpy(m->slot[0], a, sizeof a); memcpy(m->slot[1], c, sizeof c); }
            else { memcpy(m->slot[0], c, sizeof c); memcpy(m->slot[1], b, sizeof b); }
            memcpy(m->slot[2], w + i + 1, per * 4);
            uint32_t tri[36];
            for (unsigned k = 0; k < 3; ++k) memcpy(tri + k * per, m->slot[k], per * 4);
            ++m->continuations;
            xpm_draw(m, tri);
            i += 1 + per;
        }
        else if (t >> 20 == 0xffc) { m->fmt = t; ++i; }
        else if (t >> 21 == 0x7ff) {
            const unsigned prim = m->fmt & 0xf0, per = xpm_per(m->fmt);
            const unsigned nv = (t & 0x8000) ? (prim == 0x20 ? 3 : prim == 0x10 ? 2 : 1) : 1;
            const uint32_t want = (prim == 0x10 ? 0xffe88081u : 0xffe08081u) | ((m->fmt & 0x300) ? 0x10u : 0);
            /* round 7: lines and points may be textured too (tline:, tpoint:); round 8: the second unit needs the first
             * unit's coordinates and both units' enables (0x2c04 bits 8-10) */
            if ((t & ~(prim == 0x10 ? 1u << 20 : 0)) != want || ((m->fmt & 0x4c00) &&
                ((m->fmt & 0x4c00) != 0x4c00 || (m->r[0xc04 / 4] & 0x500) != 0x500)) || !(m->fmt & 0x2000) ||
                ((m->fmt & 0x300) && ((m->fmt & 0x4f00) != 0x4f00 || (m->r[0xc04 / 4] & 0x700) != 0x700))) {
                ++m->unsupported;
                i += 1 + nv * per;
                continue;
            }
            assert(i + 1 + nv * per <= n);
            m->slot_valid = prim == 0x20;
            if (prim == 0x20) {
                for (unsigned k = 0; k < 3 && per <= 12; ++k) memcpy(m->slot[k], w + i + 1 + k * per, per * 4);
                xpm_draw(m, w + i + 1);
            } else if (prim == 0x10) {
                if (t >> 20 & 1) m->style_count = 0;
                xpm_line(m, w + i + 1);
            }
            else xpm_point(m, w + i + 1);
            i += 1 + nv * per;
        } else { ++m->unsupported; ++i; }
    }
}
static int xpm_read(struct xpm *m, unsigned off, uint32_t *v)
{
    (void)m;
    if (off == 0x2370) { *v = 0; return 0; }
    if (off == 0x2800) { *v = 0x800000ffu; return 0; }
    assert(!"model: unexpected register read");
    return -1;
}
static int xpm_write(struct xpm *m, unsigned off, uint32_t v)
{
    assert(off >= 0x2000 && off < 0x3000);
    m->r[(off - 0x2000) / 4] = v;
    if (off == 0x2368) {
        assert((v & ~1u) == 0xa0000u && m->r[0x36c / 4] == 0x10000000u && !m->r[0x354 / 4]);
        const unsigned qwords = (m->r[0x34c / 4] >> 13) + 1;  /* model: the shift-13 revision */
        const uint32_t addr = m->r[0x350 / 4];
        assert(addr >= m->bus_base && (addr - m->bus_base) / 4 + 2 * qwords <= m->bus_words);
        ++m->kicks;
        xpm_execute(m, m->bus_view + (addr - m->bus_base) / 4, 2 * qwords);
    }
    return 0;
}
#endif
