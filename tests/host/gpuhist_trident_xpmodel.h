/* SPDX-License-Identifier: MIT
 * Independent host model of the Trident Blade XP engine as far as the
 * fx-tridentxp round 2 grammar defines it (docs/design/
 * trident-blade-3d-commands.md, "XP engine"). It shares no code with the
 * builder, the verifier or the executor: it sees register writes through an
 * MMIO callback and, when the DMA doorbell (0x2368) is written, fetches the
 * command buffer from its own bus-address map and executes it.
 * Documented/observed behaviour only: interior pixel centres, no silicon edge
 * rules, no dither, no texture or stipple (those words are counted as
 * unsupported and nothing is drawn). Conventions that are exact-chip items:
 * Z [0,1] stored as round(z * 0xffff) (16-bit) or round(z * 0xffffff)
 * (32-bit slot, as CiukiOS's Mesa visual; round 4: the ICD's glClear writes
 * z x 0xffffffff there, a decision recorded in the report); 565 write-mask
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
    uint32_t slot[3][8];
    unsigned slot_valid, style_count, table_sel, table_idx, fills, continuations, stipple_skips;
    uint32_t table[4][64];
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
        zv = (unsigned)floor(zz * (zbytes == 2 ? 65535.0 : 16777215.0) + .5);
        zoff = zbase + y * zpitch + x * zbytes;
        unsigned old = 0;
        assert((uint64_t)zoff + zbytes <= m->vram_bytes);
        if (zbytes == 2) { uint16_t s; memcpy(&s, m->vram + zoff, 2); old = s; }
        else { uint32_t s; memcpy(&s, m->vram + zoff, 4); old = s & 0xffffff; }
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
struct xpm_vertex { double x, y, z, f; uint32_t c; };
static void xpm_vertices(const struct xpm *m, const uint32_t *vw, unsigned n, struct xpm_vertex *p)
{
    const unsigned z = !!(m->fmt & 0x8000), fog = !!(m->fmt & 0x1000), per = 3 + z + fog;
    for (unsigned i = 0; i < n; ++i) {
        const uint32_t *q = vw + i * per;
        p[i].x = xpm_f(q[0]); p[i].y = xpm_f(q[1]); p[i].z = z ? xpm_f(q[2]) : 0;
        p[i].c = q[2 + z]; p[i].f = fog ? (q[3 + z] >> 24) / 255.0 : 1;
    }
}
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
        double px = x + .5, py = y + .5, l[3];
        l[0] = ((p[1].x - px) * (p[2].y - py) - (p[1].y - py) * (p[2].x - px)) / area;
        l[1] = ((p[2].x - px) * (p[0].y - py) - (p[2].y - py) * (p[0].x - px)) / area;
        l[2] = 1 - l[0] - l[1];
        if (l[0] <= 0 || l[1] <= 0 || l[2] <= 0) continue;
        double S[4] = {0, 0, 0, 0};
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned q = 0; q < 4; ++q) S[q] += l[i] * (p[i].c >> (24 - 8 * q) & 255);
        for (unsigned q = 0; q < 4; ++q) S[q] = floor(S[q] + .5);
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
    const unsigned cpp = cmd == 0xf0010202u ? 4 : 2, pitch = dst >> 18, base = (dst & 0x3ffffu) << 4;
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
            i += 2;
        } else if (t == 0xff800000u) ++i;
        else if ((t == 0xffe07081u || t == 0xffe03881u) && (m->fmt & 0xf0) == 0x20 && m->slot_valid) {
            /* round 4 (stripn:, fann:): one vertex; 0x3881 keeps slots (a, c), 0x7081 keeps (c, b) (derived from
             * the vendor's strip and fan orders; exact-chip item) */
            const unsigned per = 2 + !!(m->fmt & 0x8000) + !!(m->fmt & 0x2000) + !!(m->fmt & 0x1000);
            assert(i + 1 + per <= n && per <= 8);
            uint32_t a[8], b[8], c[8];
            memcpy(a, m->slot[0], sizeof a); memcpy(b, m->slot[1], sizeof b); memcpy(c, m->slot[2], sizeof c);
            if (t == 0xffe03881u) { memcpy(m->slot[0], a, sizeof a); memcpy(m->slot[1], c, sizeof c); }
            else { memcpy(m->slot[0], c, sizeof c); memcpy(m->slot[1], b, sizeof b); }
            memcpy(m->slot[2], w + i + 1, per * 4);
            uint32_t tri[24];
            for (unsigned k = 0; k < 3; ++k) memcpy(tri + k * per, m->slot[k], per * 4);
            ++m->continuations;
            xpm_draw(m, tri);
            i += 1 + per;
        }
        else if (t >> 20 == 0xffc) { m->fmt = t; ++i; }
        else if (t >> 21 == 0x7ff) {
            const unsigned prim = m->fmt & 0xf0, per = 2 + !!(m->fmt & 0x8000) + !!(m->fmt & 0x4000) +
                !!(m->fmt & 0x2000) + !!(m->fmt & 0x1000) + ((m->fmt & 0xc00) ? 2 : 0);
            const unsigned nv = (t & 0x8000) ? (prim == 0x20 ? 3 : prim == 0x10 ? 2 : 1) : 1;
            const uint32_t want = prim == 0x10 ? 0xffe88081u : 0xffe08081u;
            if ((t & ~(prim == 0x10 ? 1u << 20 : 0)) != want || (m->fmt & 0x4c00) || !(m->fmt & 0x2000)) {
                ++m->unsupported;
                i += 1 + nv * per;
                continue;
            }
            assert(i + 1 + nv * per <= n);
            m->slot_valid = prim == 0x20;
            if (prim == 0x20) {
                for (unsigned k = 0; k < 3 && per <= 8; ++k) memcpy(m->slot[k], w + i + 1 + k * per, per * 4);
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
