/* SPDX-License-Identifier: MIT
 * Independent host model of the Trident Blade XP engine as far as the
 * fx-tridentxp round 2 grammar defines it (docs/design/
 * trident-blade-3d-commands.md, "XP engine"). It shares no code with the
 * builder, the verifier or the executor: it sees register writes through an
 * MMIO callback and, when the DMA doorbell (0x2368) is written, fetches the
 * command buffer from its own bus-address map and executes it.
 * Documented/observed behaviour only: interior pixel centres, no silicon edge
 * rules, no dither, no texture, fog or stipple (those words are counted as
 * unsupported and nothing is drawn). Conventions that are exact-chip items:
 * Z [0,1] stored as round(z * 0xffff) (16-bit) or round(z * 0xffffff)
 * (32-bit slot); 565 write-mask bits select whole channels. */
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
    unsigned kicks, triangles, pixels, zfails, afails, unsupported, busy_reads;
    unsigned write_lo, write_hi;   /* byte range of every pixel/Z write */
    uint32_t fmt;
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
static void xpm_draw(struct xpm *m, const uint32_t *vw)
{
    const uint32_t en = m->r[0xc04 / 4];
    const unsigned z = !!(m->fmt & 0x8000), per = z ? 4 : 3;
    struct { double x, y, z; uint32_t c; } p[3];
    for (unsigned i = 0; i < 3; ++i) {
        const uint32_t *q = vw + i * per;
        p[i].x = xpm_f(q[0]); p[i].y = xpm_f(q[1]); p[i].z = z ? xpm_f(q[2]) : 0; p[i].c = q[per - 1];
    }
    ++m->triangles;
    const double area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
    if (!area) return;
    const uint32_t cfmt = m->r[0xc54 / 4], cbase = m->r[0xc50 / 4];
    const unsigned dcpp = (cfmt >> 16 & 0xff) == 0x33 ? 4 : 2, dpitch = cfmt & 0xffff;
    const uint32_t zctl = m->r[0xc28 / 4], zbase = m->r[0xc24 / 4];
    const unsigned zbytes = (zctl >> 17 & 1) ? 4 : 2, zpitch = zctl & 0xffff;
    const unsigned y1 = m->r[0xc80 / 4] >> 16 & 0xfff, y2 = m->r[0xc80 / 4] & 0xfff,
        x1 = m->r[0xc84 / 4] >> 16 & 0xfff, x2 = m->r[0xc84 / 4] & 0xfff;
    const uint32_t mask = m->r[0xc94 / 4], at = m->r[0xc34 / 4], bl = m->r[0xc3c / 4];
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
        if ((en >> 15 & 1) && !xpm_cmp(at >> 29, (unsigned)S[0], at >> 16 & 255)) { ++m->afails; continue; }
        unsigned zv = 0, zoff = 0;
        if (en >> 20 & 1) {
            const double zz = l[0] * p[0].z + l[1] * p[1].z + l[2] * p[2].z;
            zv = (unsigned)floor(zz * (zbytes == 2 ? 65535.0 : 16777215.0) + .5);
            zoff = zbase + y * zpitch + x * zbytes;
            unsigned old = 0;
            assert((uint64_t)zoff + zbytes <= m->vram_bytes);
            if (zbytes == 2) { uint16_t s; memcpy(&s, m->vram + zoff, 2); old = s; }
            else { uint32_t s; memcpy(&s, m->vram + zoff, 4); old = s & 0xffffff; }
            if (!xpm_cmp(zctl >> 29, zv, old)) { ++m->zfails; continue; }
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
}
static void xpm_execute(struct xpm *m, const uint32_t *w, unsigned n)
{
    for (unsigned i = 0; i < n;) {
        const uint32_t t = w[i];
        if ((t & 0xffff000fu) == 0x7f88000fu) {
            assert(i + 1 < n);
            m->r[(t >> 4) & 0x3ff] = w[i + 1];
            i += 2;
        } else if (t == 0xff800000u) ++i;
        else if (t >> 20 == 0xffc) { m->fmt = t; ++i; }
        else if (t >> 21 == 0x7ff) {
            const unsigned prim = m->fmt & 0xf0, per = 2 + !!(m->fmt & 0x8000) + !!(m->fmt & 0x4000) +
                !!(m->fmt & 0x2000) + !!(m->fmt & 0x1000) + ((m->fmt & 0xc00) ? 2 : 0);
            if (prim != 0x20 || t != 0xffe08081u || (m->fmt & 0x5c00) || !(m->fmt & 0x2000)) {
                ++m->unsupported;
                const unsigned nv = (t & 0x8000) ? (prim == 0x20 ? 3 : prim == 0x10 ? 2 : 1) : 1;
                i += 1 + nv * per;
                continue;
            }
            assert(i + 1 + 3 * per <= n);
            xpm_draw(m, w + i + 1);
            i += 1 + 3 * per;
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
