/* SPDX-License-Identifier: MIT
 * Independent host chip model of the documented VIA VT8601A (Trident
 * CyberBlade i1) setup/rasterization/pixel engines for the scene grammar.
 * It replays register writes and decodes the sequential vertex stream from
 * the documentation only (rev.1.82 pp.105-133); it shares no code with the
 * builder, the verifier or Mesa. Documented behaviour only: interior pixel
 * centres, no silicon edge rules, no mip LOD selection (levels > 0 are
 * rejected by the model), no dither, fog or specular.
 * Conventions that are exact-chip items (ledger): W scales U/V perspective
 * weights (u = sum(l_i u_i W_i) / sum(l_i W_i)). Z normalisation is off as
 * in Trident's Blade 3D ICD: Z arrives in buffer units (16-bit buffer: the
 * value is the Z scaled to 0xffff00, stored as value/256). Round 5 (lead
 * decision 1, the ICD's 24-bit pixel format): a 24-bit Z in a 32-bit slot
 * (VT8601A p.133: the MSB byte unused) arrives as (1 - z) x 0xffffff / 2 with
 * the GL compare codes unchanged; the model stores twice the value in bits
 * 23-0 (the ICD's clear writes (1 - z) x 0xffffff there, bit 31 set), keeps
 * the upper byte, and compares the de-inverted values 0xffffff - v (exact-chip
 * items: the factor 2, the compare direction, which the manual's compare text
 * does not state per depth). The polygon opcode is 0101 as the ICD issues it
 * (fx-tridentxp round 2). Round 6 (lead decision 2): with `z32` set the model
 * reads a 32-bit Z slot as the vendor's -z=32 path (z x 0xffffff / 2 at the
 * vertex, the clear z x 0x7fffff80): it stores 256 x the value in all 32 bits and
 * compares directly; the two readings cannot both be the silicon's (exact-chip
 * item). Textured RE lines and points (round 6, VT8601A p.122) sample at
 * u = U / W, v = V / W per walked pixel; a point record of size n > 1 is
 * walked literally, n + 1 rows (exact-chip item). */
#ifndef GPUHIST_TRIDENT_I1MODEL_H
#define GPUHIST_TRIDENT_I1MODEL_H
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

struct i1m_pair { uint32_t reg, value, width; };
struct i1m {
    unsigned char *vram;       /* the whole framebuffer window */
    unsigned vram_bytes;
    uint32_t r[0x100];         /* GE registers 0x2100 + 4*i */
    unsigned seq;              /* sequential words consumed since the type write */
    unsigned loading;
    uint32_t vw[3 * 8];
    unsigned triangles, pixels, zfails, afails;
    /* fx-tridentxp round 4: strip/fan working slots, RE line/point data, style count, fills */
    uint32_t rw[32];
    unsigned expect, slot, se_open, style_count, lines, fills, style_skips;
    unsigned tex_lo, tex_hi; /* byte range of every texel read (hi exclusive) */
    unsigned z32;            /* round 6: the -z=32 reading of a 32-bit Z slot (see above) */
    unsigned re_texels;      /* round 6: textured RE fragments */
};
static float i1m_f(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static uint32_t i1m_rd(const struct i1m *m, unsigned off)
{
    uint32_t v = 0;
    assert(off + 4 <= m->vram_bytes);
    memcpy(&v, m->vram + off, 4);
    return v;
}
static unsigned i1m_cmp(unsigned f, unsigned a, unsigned b) /* a = incoming, b = stored */
{
    switch (f) {
    case 0: return 0; case 1: return a < b; case 2: return a == b; case 3: return a <= b;
    case 4: return a > b; case 5: return a != b; case 6: return a >= b; default: return 1;
    }
}
static void i1m_texel(struct i1m *m, int tx, int ty, double out[4], unsigned *key)
{
    const uint32_t c = m->r[(0xa0) / 4];
    const unsigned fmt = c >> 12 & 7, trx = c & 15, try_ = c >> 4 & 15;
    const unsigned w = 1u << trx, h = 1u << try_, bpt = fmt == 7 ? 4 : 2;
    const unsigned mode[2] = {c >> 28 & 3, c >> 26 & 3};
    int p[2] = {tx, ty}, size[2] = {(int)w, (int)h};
    for (unsigned a = 0; a < 2; ++a) {
        if (mode[a] == 0) p[a] = ((p[a] % size[a]) + size[a]) % size[a];
        else if (mode[a] == 1) {
            int period = 2 * size[a], q = ((p[a] % period) + period) % period;
            p[a] = q < size[a] ? q : period - 1 - q;
        } else p[a] = p[a] < 0 ? 0 : p[a] >= size[a] ? size[a] - 1 : p[a];
    }
    const unsigned row = (w * bpt + 7) & ~7u;
    const unsigned at = m->r[0xdc / 4] + p[1] * row + p[0] * bpt;
    if (!m->tex_hi || at < m->tex_lo) m->tex_lo = at;
    if (at + bpt > m->tex_hi) m->tex_hi = at + bpt;
    uint32_t t = bpt == 4 ? i1m_rd(m, at) : 0;
    if (bpt == 2) { uint16_t s; assert(at + 2 <= m->vram_bytes); memcpy(&s, m->vram + at, 2); t = s; }
    double a = (m->r[0xa4 / 4] >> 24) & 255, r, g, b;
    if (fmt == 4) { r = (t >> 11 & 31) * 255 / 31.; g = (t >> 5 & 63) * 255 / 63.; b = (t & 31) * 255 / 31.; }
    else if (fmt == 5) { a = (t >> 15 & 1) * 255; r = (t >> 10 & 31) * 255 / 31.; g = (t >> 5 & 31) * 255 / 31.; b = (t & 31) * 255 / 31.; }
    else if (fmt == 6) { a = (t >> 12 & 15) * 17; r = (t >> 8 & 15) * 17; g = (t >> 4 & 15) * 17; b = (t & 15) * 17; }
    else { a = t >> 24 & 255; r = t >> 16 & 255; g = t >> 8 & 255; b = t & 255; }
    *key = 0;
    if ((c >> 18 & 1) &&
        (((unsigned)floor(r + .5) << 16 | (unsigned)floor(g + .5) << 8 | (unsigned)floor(b + .5)) ==
         (m->r[0xa4 / 4] & 0xffffff))) { a = 0; *key = 1; }
    out[0] = a; out[1] = r; out[2] = g; out[3] = b;
}
/* Pixel engine for one fragment: alpha test, Z (zz in the setup engine's buffer units), blending, write.
 * fx-tridentxp round 4: shared by the setup-engine triangles and the rasterization-engine lines. */
static void i1m_pixel(struct i1m *m, unsigned x, unsigned y, double a, double r, double g, double b, double zz)
{
    const uint32_t cmd = m->r[0x44 / 4];
    const uint32_t dest = m->r[0xb8 / 4];
    const unsigned dcpp = (dest >> 29) == 2 ? 4 : 2, dpitch = (dest >> 20 & 0x1ff) * 8 * dcpp,
        dbase = (dest & 0xfffff) * 8;
    const uint32_t zr = m->r[0xd8 / 4];
    const unsigned zbytes = (zr >> 30) ? 4 : 2, zpitch = (zr >> 20 & 0x1ff) * 8 * zbytes, zbase = (zr & 0xfffff) * 8;
    const unsigned ztest = cmd >> 26 & 1, atest = cmd >> 25 & 1, blend = cmd >> 23 & 1;
    const uint32_t af = m->r[0x80 / 4], zf = m->r[0x4c / 4];
    unsigned ai = (unsigned)a, ri = (unsigned)r, gi = (unsigned)g, bi = (unsigned)b;
    if (atest && !i1m_cmp(af >> 16 & 15, ai, af >> 8 & 255)) { ++m->afails; return; }
    unsigned zv = 0, zoff = 0;
    const unsigned z32 = m->z32 && zbytes == 4;
    if (ztest) {
        /* the RE's Z is signed internally (p.121); the pixel engine gets an unsigned value: clamp (model) */
        const double zs = floor((zbytes == 2 ? zz / 256 : z32 ? 256 * zz : 2 * zz) + .5),
                     zlim = zbytes == 2 ? 0xffff : z32 ? 4294967295.0 : 0xffffff;
        zv = zs < 0 ? 0 : zs > zlim ? (unsigned)zlim : (unsigned)zs;
        zoff = zbase + y * zpitch + x * zbytes;
        unsigned old = zbytes == 2 ? ((uint16_t)i1m_rd(m, zoff)) : z32 ? i1m_rd(m, zoff) : i1m_rd(m, zoff) & 0xffffff;
        if (zbytes == 2) { uint16_t s; memcpy(&s, m->vram + zoff, 2); old = s; }
        if (!(zbytes == 2 || z32 ? i1m_cmp(zf & 7, zv, old) : i1m_cmp(zf & 7, 0xffffffu - zv, 0xffffffu - old))) {
            ++m->zfails; return;
        }
    }
    const unsigned doff = dbase + y * dpitch + x * dcpp;
    if (blend) {
        uint32_t d = 0;
        if (dcpp == 4) d = i1m_rd(m, doff);
        else { uint16_t s; memcpy(&s, m->vram + doff, 2);
            d = 0xff000000u | ((uint32_t)((s >> 11) * 255 / 31) << 16) |
                ((uint32_t)((s >> 5 & 63) * 255 / 63) << 8) | (uint32_t)((s & 31) * 255 / 31); }
        double D[4] = {d >> 24 & 255, d >> 16 & 255, d >> 8 & 255, d & 255}, S[4] = {ai, ri, gi, bi}, o[4];
        const unsigned sf = af & 15, df = af >> 4 & 15;
        for (unsigned q = 1; q < 4; ++q) {
            double sw, dw;
            switch (sf) {
            case 0: sw = 0; break; case 1: sw = 1; break; case 4: sw = S[0] / 255; break;
            case 5: sw = 1 - S[0] / 255; break; case 6: sw = D[0] / 255; break;
            case 7: sw = 1 - D[0] / 255; break; case 8: sw = D[q] / 255; break;
            case 9: sw = 1 - D[q] / 255; break;
            default: { double f = fmin(S[0] / 255, 1 - D[0] / 255); sw = f; }
            }
            switch (df) {
            case 0: dw = 0; break; case 1: dw = 1; break; case 2: dw = S[q] / 255; break;
            case 3: dw = 1 - S[q] / 255; break; case 4: dw = S[0] / 255; break;
            case 5: dw = 1 - S[0] / 255; break; case 6: dw = D[0] / 255; break;
            default: dw = 1 - D[0] / 255;
            }
            o[q] = fmin(255, S[q] * sw + D[q] * dw);
        }
        ri = (unsigned)floor(o[1] + .5); gi = (unsigned)floor(o[2] + .5); bi = (unsigned)floor(o[3] + .5);
    }
    if (dcpp == 4) { uint32_t o = 0xff000000u | ri << 16 | gi << 8 | bi; memcpy(m->vram + doff, &o, 4); }
    else { uint16_t o = (uint16_t)((ri * 31 + 127) / 255 << 11 | (gi * 63 + 127) / 255 << 5 | (bi * 31 + 127) / 255);
           memcpy(m->vram + doff, &o, 2); }
    /* Z-write mode bits 6-5 (vendor ICD): 01 = no write; 10 = write where
     * alpha passed (alpha-failed fragments never reach this point). */
    if (ztest && !(zf >> 5 & 1)) {
        if (zbytes == 2) { uint16_t o = (uint16_t)zv; memcpy(m->vram + zoff, &o, 2); }
        else { uint32_t o = z32 ? zv : (i1m_rd(m, zoff) & 0xff000000u) | zv; memcpy(m->vram + zoff, &o, 4); }
    }
    ++m->pixels;
}
/* Texture unit 0 at texel coordinates (u, v) of level 0, then the texture function (p.131) on the fragment colour.
 * 0 when a colour-keyed texel discards the fragment. Shared by triangles and (round 6) RE lines and points. */
static int i1m_textured(struct i1m *m, double u, double v, double *a, double *r, double *g, double *b)
{
    const unsigned texfn = m->r[0x44 / 4] >> 24 & 1;
    const uint32_t tf = m->r[0x50 / 4];
    double t[4], t2[4]; unsigned key = 0, k2;
    const uint32_t c = m->r[0xa0 / 4];
    if (c >> 20 & 1) { /* bilinear magnify */
        double fu = u - .5, fv = v - .5, iu = floor(fu), iv = floor(fv), du = fu - iu, dv = fv - iv;
        double acc[4] = {0, 0, 0, 0}; unsigned dead = 0;
        for (unsigned j = 0; j < 4; ++j) {
            double wgt = (j & 1 ? du : 1 - du) * (j & 2 ? dv : 1 - dv);
            i1m_texel(m, (int)iu + (j & 1), (int)iv + (j >> 1), t2, &k2);
            for (unsigned q = 0; q < 4; ++q) acc[q] += wgt * t2[q];
            if (wgt >= .5 && k2) dead = 1;
        }
        for (unsigned q = 0; q < 4; ++q) t[q] = floor(acc[q] + .5);
        key = dead;
    } else i1m_texel(m, (int)floor(u), (int)floor(v), t, &key);
    if ((c >> 18 & 1) && (t[0] == 0 || key)) return 0; /* keyed texel: discarded */
    if (texfn) {
        const unsigned cf = tf & 3, afn = tf >> 2 & 3;
        double src[4] = {*a, *r, *g, *b};
        *a = afn == 0 ? t[0] : afn == 1 ? *a : floor(t[0] * src[0] / 255 + .5);
        for (unsigned q = 1; q < 4; ++q) {
            /* cf 3 (round 3, the vendor's GL_DECAL; exact-chip item): texel over fragment by texel alpha */
            double s = src[q], nv = cf == 0 ? t[q] : cf == 1 ? s : cf == 3 ?
                floor((t[q] * t[0] + s * (255 - t[0])) / 255 + .5) : floor(t[q] * s / 255 + .5);
            if (q == 1) *r = nv; else if (q == 2) *g = nv; else *b = nv;
        }
    }
    return 1;
}
static void i1m_draw(struct i1m *m)
{
    const uint32_t cmd = m->r[0x44 / 4], attr = m->r[0x30 / 4];
    const unsigned z = attr >> 31, tex = attr >> 30 & 1, persp = attr >> 29 & 1, col = attr >> 28 & 1;
    const unsigned words = col + persp + 2 * tex + z + 2;
    assert((cmd >> 28) == 5 && "model: polygon opcode 0101 only");
    assert((attr & 8u) && !(attr & 0x40u) && "model: sub-pixel on, Z normalisation off");
    struct { double x, y, z, w, u, v; uint32_t c; } p[3];
    for (unsigned i = 0; i < 3; ++i) {
        const uint32_t *q = m->vw + i * words;
        unsigned k = 0;
        p[i].c = col ? q[k++] : 0xffffffffu;
        p[i].w = persp ? i1m_f(q[k++]) : 1;
        if (tex) { p[i].u = i1m_f(q[k]); p[i].v = i1m_f(q[k + 1]); k += 2; }
        p[i].z = z ? i1m_f(q[k++]) : 0;
        p[i].x = i1m_f(q[k]); p[i].y = i1m_f(q[k + 1]);
    }
    const double area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
    ++m->triangles;
    if (!area) return;
    const unsigned x1 = m->r[0x54 / 4] & 0xfff, y1 = m->r[0x54 / 4] >> 16 & 0xfff,
        x2 = m->r[0x58 / 4] & 0xfff, y2 = m->r[0x58 / 4] >> 16 & 0xfff;
    (void)cmd;
    assert(!(tex && (m->r[0xa0 / 4] >> 23 & 1)) && "model: no mip LOD");
    for (unsigned y = y1; y <= y2; ++y) for (unsigned x = x1; x <= x2; ++x) {
        double px = x + .5, py = y + .5, l[3];
        l[0] = ((p[1].x - px) * (p[2].y - py) - (p[1].y - py) * (p[2].x - px)) / area;
        l[1] = ((p[2].x - px) * (p[0].y - py) - (p[2].y - py) * (p[0].x - px)) / area;
        l[2] = 1 - l[0] - l[1];
        if (l[0] <= 0 || l[1] <= 0 || l[2] <= 0) continue;
        double a = 0, r = 0, g = 0, b = 0;
        for (unsigned i = 0; i < 3; ++i) {
            a += l[i] * (p[i].c >> 24 & 255); r += l[i] * (p[i].c >> 16 & 255);
            g += l[i] * (p[i].c >> 8 & 255); b += l[i] * (p[i].c & 255);
        }
        a = floor(a + .5); r = floor(r + .5); g = floor(g + .5); b = floor(b + .5);
        if (tex) {
            double wsum = 0, u = 0, v = 0;
            for (unsigned i = 0; i < 3; ++i) { double wi = l[i] * p[i].w; wsum += wi; u += wi * p[i].u; v += wi * p[i].v; }
            u /= wsum; v /= wsum;
            if (!i1m_textured(m, u, v, &a, &r, &g, &b)) continue;
        }
        double zz = l[0] * p[0].z + l[1] * p[1].z + l[2] * p[2].z;
        i1m_pixel(m, x, y, a, r, g, b, zz);
    }
}
/* fx-tridentxp round 4: one rasterization-engine line or point (VT8601A p.119 type, p.120 Bresenham edge,
 * p.121 colour/Z, p.128 style). Model conventions (exact-chip items): the walk lights the start pixel and
 * stops before the end coordinate on the major axis; an error term below zero takes the minor step (the
 * vendor's constants are the classic Bresenham ones negated); the style count advances once per walked
 * pixel, bit (count / step) of the mask enabling it, and restarts when 0x216c is written. */
static int i1m_s13(uint32_t v) { v &= 0x1fffu; return (v & 0x1000u) ? (int)v - 0x2000 : (int)v; }
static int i1m_c12(uint32_t v) { assert(!(v & 15u)); return (int)(int16_t)(uint16_t)v / 16; }
static void i1m_re(struct i1m *m)
{
    const uint32_t cmd = m->r[0x44 / 4], attr = m->r[0x30 / 4], type = m->r[0x3c / 4];
    assert((cmd >> 28) == 4 && (attr & 9u) == 9u && "model: RE line opcode 0100, Bresenham, sub-pixel");
    const unsigned flat = attr >> 5 & 1, z = attr >> 31, tex = attr >> 30 & 1, tw = tex ? 9 : 0;
    assert(!tex || ((attr >> 29 & 1) && (cmd >> 24 & 1) && !(m->r[0xa0 / 4] >> 23 & 1)) &&
           "model: textured RE lines with perspective, no mip LOD");
    const uint32_t *w = m->rw;
    const int ys = i1m_c12(w[0] >> 16), xs = i1m_c12(w[0] & 0xffffu), end = i1m_c12(type & 0xffffu);
    const unsigned swap = w[1] >> 29 & 1;
    const int k1 = i1m_s13(w[1] >> 16), k2 = i1m_s13(w[1]);
    int e = i1m_s13(w[2] >> 16);
    const int majdir = (w[1] >> 31) ? -1 : 1, mindir = (w[1] >> 30 & 1) ? -1 : 1;
    const int n = end > ys ? end - ys : ys - end;
    const uint32_t c0 = w[3 + tw];
    const int32_t grad[4] = {flat ? 0 : (int32_t)w[5 + tw], flat ? 0 : (int32_t)w[7 + tw],
                             flat ? 0 : (int32_t)w[9 + tw], flat ? 0 : (int32_t)w[11 + tw]};   /* B, G, R, A, 20.12 */
    const uint32_t *zq = w + tw + (flat ? 4 : 12);
    const int64_t z0 = z ? (int32_t)zq[0] : 0, zg = z ? (int32_t)zq[2] : 0;
    const unsigned x1 = m->r[0x54 / 4] & 0xfff, y1 = m->r[0x54 / 4] >> 16 & 0xfff,
        x2 = m->r[0x58 / 4] & 0xfff, y2 = m->r[0x58 / 4] >> 16 & 0xfff;
    const unsigned style = cmd >> 27 & 1, mask = m->r[0x6c / 4] & 0xffffu, step = (m->r[0x6c / 4] >> 16 & 255) + 1;
    int major = ys, minor = xs;
    ++m->lines;
    for (int i = 0; i < n; ++i) {
        const int X = swap ? major : minor, Y = swap ? minor : major;
        int lit = 1;
        if (style) { lit = mask >> ((m->style_count / step) & 15) & 1; ++m->style_count; if (!lit) ++m->style_skips; }
        if (lit && X >= 0 && Y >= 0 && (!(cmd & 1u) || ((unsigned)X >= x1 && (unsigned)X <= x2 &&
                                                       (unsigned)Y >= y1 && (unsigned)Y <= y2))) {
            assert(cmd & 1u && "model: lines are drawn with clipping");
            double ch[4];
            for (unsigned q = 0; q < 4; ++q) {
                int64_t v = ((int64_t)(c0 >> (8 * q) & 255) << 12) + (int64_t)i * grad[q];
                v >>= 12;
                ch[q] = v < 0 ? 0 : v > 255 ? 255 : (double)v;
            }
            double a = ch[3], r = ch[2], g = ch[1], b = ch[0];
            if (tex) {
                /* round 6: U, V in 16.16 and W in 4.28 per major step (p.122); the texel is (U / W, V / W) */
                const double W = ((double)(int32_t)w[9] + (double)i * (int32_t)w[11]) / 268435456.0,
                             U = ((double)(int32_t)w[3] + (double)i * (int32_t)w[6]) / 65536.0,
                             V = ((double)(int32_t)w[4] + (double)i * (int32_t)w[8]) / 65536.0;
                assert(W > 0 && "model: positive W");
                ++m->re_texels;
                lit = i1m_textured(m, U / W, V / W, &a, &r, &g, &b);   /* a keyed texel discards the fragment */
            }
            if (lit) i1m_pixel(m, (unsigned)X, (unsigned)Y, a, r, g, b, (double)(z0 + i * zg) / 128.0);
        }
        major += majdir;
        if (e < 0) { minor += mindir; e += k1; } else e += k2;
    }
}
/* fx-tridentxp round 4: the fill (opcode 0010, constant foreground; X.Org blade_xaa.c), triggered by the
 * corner write. 16-bit surfaces take the low half of the replicated colour. */
static void i1m_fill(struct i1m *m)
{
    const uint32_t cmd = m->r[0x44 / 4], dest = m->r[0xb8 / 4], fg = m->r[0x60 / 4];
    assert(cmd == 0x20080008u && "model: constant fill only");
    const unsigned cpp = (dest >> 29) == 2 ? 4 : 2, pitch = (dest >> 20 & 0x1ff) * 8 * cpp, base = (dest & 0xfffff) * 8;
    const unsigned x1 = m->r[0x08 / 4] & 0xfff, y1 = m->r[0x08 / 4] >> 16 & 0xfff,
        x2 = m->r[0x0c / 4] & 0xfff, y2 = m->r[0x0c / 4] >> 16 & 0xfff;
    for (unsigned y = y1; y <= y2; ++y) for (unsigned x = x1; x <= x2; ++x) {
        const unsigned at = base + y * pitch + x * cpp;
        assert(at + cpp <= m->vram_bytes);
        if (cpp == 4) memcpy(m->vram + at, &fg, 4);
        else { uint16_t v = (uint16_t)fg; memcpy(m->vram + at, &v, 2); }
    }
    ++m->fills;
}
/* Replays pairs; the sequential vertex window starts at 0x2140 after a type write. */
static void i1m_write(struct i1m *m, uint32_t reg, uint32_t value)
{
    assert(reg >= 0x2100 && reg < 0x2500);
    if (m->loading) {
        assert(reg == 0x2140 + m->seq * 4);
        if (m->loading == 3) {                       /* RE line/point data */
            m->rw[m->seq++] = value;
            if (m->seq == m->expect) { m->loading = 0; m->seq = 0; i1m_re(m); }
            return;
        }
        const uint32_t a = m->r[0x30 / 4];
        const unsigned words = (a >> 28 & 1) + (a >> 29 & 1) + 2 * (a >> 30 & 1) + (a >> 31) + 2;
        if (m->loading == 1) {                       /* three new vertices */
            m->vw[m->seq++] = value;
            if (m->seq == 3 * words) { m->loading = 0; m->seq = 0; i1m_draw(m); }
        } else {                                     /* one vertex into working slot m->slot (p.117) */
            m->vw[m->slot * words + m->seq++] = value;
            if (m->seq == words) { m->loading = 0; m->seq = 0; i1m_draw(m); }
        }
        return;
    }
    m->r[(reg - 0x2100) / 4] = value;
    if (reg == 0x216c) m->style_count = 0;        /* p.128: writing the style restarts its count */
    if (reg == 0x213c) {
        m->seq = 0;
        if ((value >> 30) == 1) {
            if (value >> 21 & 1) { assert(value == 0x50200002u || value == 0x40200002u); m->loading = 1; }
            else {
                assert(m->se_open && (value & ~0x10180003u) == 0x40000000u && (value >> 19 & 3) <= 2);
                m->slot = value >> 19 & 3;
                m->loading = 2;
            }
            m->se_open = !(value >> 28 & 1);
        } else {
            assert((value & 0xffff0000u) == 0x12000000u && "model: RE line, last, major edge parameters");
            const uint32_t a = m->r[0x30 / 4];
            m->expect = 3 + ((a >> 30 & 1) ? 9 : 0) + ((a & 0x20u) ? 1 : 9) + ((a >> 31) ? 5 : 0);
            m->loading = 3;
        }
    }
    if (reg == 0x210c && (m->r[0x44 / 4] >> 28) == 2) i1m_fill(m);
}
#endif
