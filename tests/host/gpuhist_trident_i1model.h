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
 * value is the Z scaled to 0xffff00, stored as value/256; 32-bit slot: the
 * value is stored as is, round-to-nearest). The polygon opcode is 0101 as
 * the ICD issues it (fx-tridentxp round 2). */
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
    unsigned tex_lo, tex_hi; /* byte range of every texel read (hi exclusive) */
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
static void i1m_draw(struct i1m *m)
{
    const uint32_t cmd = m->r[0x44 / 4], attr = m->r[0x30 / 4];
    const unsigned z = attr >> 31, tex = attr >> 30 & 1, persp = attr >> 29 & 1, col = attr >> 28 & 1;
    const unsigned words = col + persp + 2 * tex + z + 2;
    const uint32_t dest = m->r[0xb8 / 4];
    const unsigned dcpp = (dest >> 29) == 2 ? 4 : 2, dpitch = (dest >> 20 & 0x1ff) * 8 * dcpp,
        dbase = (dest & 0xfffff) * 8;
    const uint32_t zr = m->r[0xd8 / 4];
    const unsigned zbytes = (zr >> 30) ? 4 : 2, zpitch = (zr >> 20 & 0x1ff) * 8 * zbytes, zbase = (zr & 0xfffff) * 8;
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
    const unsigned ztest = cmd >> 26 & 1, atest = cmd >> 25 & 1, texfn = cmd >> 24 & 1, blend = cmd >> 23 & 1;
    const uint32_t af = m->r[0x80 / 4], zf = m->r[0x4c / 4], tf = m->r[0x50 / 4];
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
            if ((c >> 18 & 1) && (t[0] == 0 || key)) continue; /* keyed texel: discarded */
            if (texfn) {
                const unsigned cf = tf & 3, afn = tf >> 2 & 3;
                double src[4] = {a, r, g, b};
                a = afn == 0 ? t[0] : afn == 1 ? a : floor(t[0] * src[0] / 255 + .5);
                for (unsigned q = 1; q < 4; ++q) {
                    /* cf 3 (round 3, the vendor's GL_DECAL; exact-chip item): texel over fragment by texel alpha */
                    double s = src[q], nv = cf == 0 ? t[q] : cf == 1 ? s : cf == 3 ?
                        floor((t[q] * t[0] + s * (255 - t[0])) / 255 + .5) : floor(t[q] * s / 255 + .5);
                    if (q == 1) r = nv; else if (q == 2) g = nv; else b = nv;
                }
            }
        }
        unsigned ai = (unsigned)a, ri = (unsigned)r, gi = (unsigned)g, bi = (unsigned)b;
        if (atest && !i1m_cmp(af >> 16 & 15, ai, af >> 8 & 255)) { ++m->afails; continue; }
        unsigned zv = 0, zoff = 0;
        if (ztest) {
            double zz = l[0] * p[0].z + l[1] * p[1].z + l[2] * p[2].z;
            zv = (unsigned)floor((zbytes == 2 ? zz / 256 : zz) + .5);
            if (zv > (zbytes == 2 ? 0xffffu : 0xffffffu)) zv = zbytes == 2 ? 0xffffu : 0xffffffu;
            zoff = zbase + y * zpitch + x * zbytes;
            unsigned old = zbytes == 2 ? ((uint16_t)i1m_rd(m, zoff)) : i1m_rd(m, zoff) & 0xffffff;
            if (zbytes == 2) { uint16_t s; memcpy(&s, m->vram + zoff, 2); old = s; }
            if (!i1m_cmp(zf & 7, zv, old)) { ++m->zfails; continue; }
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
            else { uint32_t o = zv; memcpy(m->vram + zoff, &o, 4); }
        }
        ++m->pixels;
    }
}
/* Replays pairs; the sequential vertex window starts at 0x2140 after a type write. */
static void i1m_write(struct i1m *m, uint32_t reg, uint32_t value)
{
    assert(reg >= 0x2100 && reg < 0x2500);
    if (m->loading) {
        assert(reg == 0x2140 + m->seq * 4);
        const uint32_t a = m->r[0x30 / 4];
        const unsigned words = (a >> 28 & 1) + (a >> 29 & 1) + 2 * (a >> 30 & 1) + (a >> 31) + 2;
        m->vw[m->seq++] = value;
        if (m->seq == 3 * words) { m->loading = 0; m->seq = 0; i1m_draw(m); }
        return;
    }
    m->r[(reg - 0x2100) / 4] = value;
    if (reg == 0x213c) { assert(value == 0x50200002u); m->loading = 1; m->seq = 0; }
}
#endif
