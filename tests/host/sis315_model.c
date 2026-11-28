/* SPDX-License-Identifier: MIT
 * Host chip model of the SiS 315/330 3D engine; see sis315_model.h. Decoding follows
 * docs/design/sis315-3d-commands.md section by section. */
#include "sis315_model.h"
#include <math.h>
#include <string.h>

#define R(m, r) ((m)->reg[((r) - 0x8000u) / 4u])

static float fl(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}

void sis315_model_init(struct sis315_model *m, uint8_t *vram, unsigned vram_bytes, uint32_t vm_base,
                       unsigned chip_class)
{
    memset(m, 0, sizeof *m);
    m->vram = vram;
    m->vram_bytes = vram_bytes;
    m->vm_base = vm_base;
    m->chip_class = chip_class;
    m->lowest = ~0ul;
}

static int fail(struct sis315_model *m, const char *why)
{
    if (!m->error) m->error = why;
    return -1;
}

static uint8_t *at(struct sis315_model *m, uint32_t address, unsigned bytes, int write)
{
    uint32_t offset = address - m->vm_base;
    if (address < m->vm_base || offset >= m->vram_bytes || bytes > m->vram_bytes - offset) return 0;
    if (write && m->allowed && !m->allowed(m->allowed_ctx, offset, bytes)) {
        m->violations++;
        return 0;
    }
    if (write) {
        if (offset < m->lowest) m->lowest = offset;
        if (offset + bytes - 1u > m->highest || m->highest == 0) m->highest = offset + bytes - 1u;
    }
    return m->vram + offset;
}

/* Section 7: the 2D fill packet. */
static int fill(struct sis315_model *m, const uint32_t *d)
{
    unsigned x = d[0] & 0xffffu, y = d[0] >> 16, pitch = d[2] & 0xffffu, w = d[3] & 0xffffu,
             h = d[3] >> 16, depth = (d[5] >> 16) & 3u, bpp = depth == 2 ? 4u : depth == 1 ? 2u : 0u;
    if ((d[5] & 0xff00u) != 0xf000u || !bpp || (d[5] & ~0x0003ff00u)) return fail(m, "fill command");
    for (unsigned j = 0; j < h; ++j)
        for (unsigned i = 0; i < w; ++i) {
            uint8_t *p = at(m, d[1] + (y + j) * pitch + (x + i) * bpp, bpp, 1);
            if (!p) return fail(m, "fill outside video memory");
            if (bpp == 4) memcpy(p, &d[4], 4);
            else { uint16_t v = (uint16_t)d[4]; memcpy(p, &v, 2); }
            m->pixels_written++;
        }
    m->fills++;
    return 0;
}

struct vtx { float x, y, z, inv_w, s, t; float c[4]; /* a r g b, 0..1 */ };

static int transform(struct sis315_model *m, const uint32_t *w, unsigned words, struct vtx *o)
{
    float in[4] = {fl(w[0]), fl(w[1]), fl(w[2]), 1}, clip[4];
    for (unsigned r = 0; r < 4; ++r) {
        clip[r] = 0;
        for (unsigned k = 0; k < 4; ++k) clip[r] += fl(R(m, 0x95a0 + 4 * (k * 4 + r))) * in[k];
    }
    if (!(clip[3] > 1e-6f)) return 1; /* behind the eye: the model does not clip, it drops */
    float nx = clip[0] / clip[3], ny = clip[1] / clip[3], nz = clip[2] / clip[3];
    float bias = m->chip_class == 0x800 ? 786432.0f : 0.0f;
    o->x = (float)((double)nx * fl(R(m, 0x9408)) + fl(R(m, 0x940c)) - bias);
    o->y = (float)((double)ny * fl(R(m, 0x9410)) + fl(R(m, 0x9414)) - bias);
    o->z = nz * fl(R(m, 0x9418)) + fl(R(m, 0x941c));
    o->inv_w = 1.0f / clip[3];
    /* Outside +-2^20 pixels (or non-finite) the model drops the primitive: no hardware guard-band
     * behaviour is claimed (spec E5). */
    if (!(fabsf(o->x) < 1048576.0f && fabsf(o->y) < 1048576.0f && isfinite(o->z))) return 1;
    o->c[0] = (float)(w[3] >> 24) / 255.0f;
    o->c[1] = (float)((w[3] >> 16) & 255u) / 255.0f;
    o->c[2] = (float)((w[3] >> 8) & 255u) / 255.0f;
    o->c[3] = (float)(w[3] & 255u) / 255.0f;
    o->s = words >= 6 ? fl(w[4]) : 0;
    o->t = words >= 6 ? fl(w[5]) : 0;
    return 0;
}

static int compare(unsigned func, double a, double b)
{
    switch (func) {
    case 0: return 0;
    case 1: return a < b;
    case 2: return a == b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a != b;
    case 6: return a >= b;
    default: return 1;
    }
}

static float factor(unsigned code, const float src[4], const float dst[4], unsigned ch)
{
    /* ch: 0 = alpha, 1..3 = r g b. Spec Section 6, 0x8B5C. */
    switch (code) {
    case 0: return 0;
    case 1: return 1;
    case 2: return src[ch];
    case 3: return 1 - src[ch];
    case 4: return src[0];
    case 5: return 1 - src[0];
    case 6: return dst[0];
    case 7: return 1 - dst[0];
    case 8: return dst[ch];
    case 9: return 1 - dst[ch];
    case 10: return ch ? fminf(src[0], 1 - dst[0]) : 1;
    default: return 0;
    }
}

/* Texture environment of unit 0 from the combiner words of spec Section 6. */
static int env_of(struct sis315_model *m, int *env, int *tex_alpha)
{
    if (m->chip_class == 0x400) {
        uint32_t c = R(m, 0x8d34), a = R(m, 0x8d44);
        *env = c == 0x50560500 ? 0 : c == 0x60510500 ? 1 : c == 0x61469401 ? 2 : -1;
        *tex_alpha = a == 0x50d83000 ? 1 : a == 0x60c43000 ? 2 : a == 0x50c43000 ? 0 : -1;
    } else {
        uint32_t c = R(m, 0x8db0), a = R(m, 0x8df0), a1 = R(m, 0x8df4);
        *env = c == 0x00002101 ? 0 : c == 0x01002101 ? 1 : c == 0x01006101 ? 2 : -1;
        *tex_alpha = (a == 0x00002101 && a1 == 0x0a068080) ? 1 :
                     (a == 0x01002101 && a1 == 0x0c008080) ? 2 :
                     (a == 0x01002101 && a1 == 0x0a008080) ? 0 : -1;
    }
    return *env < 0 || *tex_alpha < 0 ? -1 : 0;
}

static void texel(struct sis315_model *m, int u, int v, float out[4])
{
    uint32_t fmt = R(m, 0x8ba0) >> 24, size = R(m, 0x8ba8);
    unsigned w = (size >> 12) & 0xfffu, h = size & 0xfffu, bpp = fmt == 0x73 ? 4u : 2u;
    int clamp = (R(m, 0x8ba0) >> 20) & 3u;
    if (clamp) {
        u = u < 0 ? 0 : u >= (int)w ? (int)w - 1 : u;
        v = v < 0 ? 0 : v >= (int)h ? (int)h - 1 : v;
    } else {
        u &= (int)w - 1;
        v &= (int)h - 1;
    }
    const uint8_t *p = at(m, R(m, 0x8bb8) + (unsigned)v * w * bpp + (unsigned)u * bpp, bpp, 0);
    if (!p) { out[0] = out[1] = out[2] = out[3] = 0; fail(m, "texture outside video memory"); return; }
    if (bpp == 4) {
        uint32_t x;
        memcpy(&x, p, 4);
        out[0] = (float)(x >> 24) / 255; out[1] = (float)((x >> 16) & 255) / 255;
        out[2] = (float)((x >> 8) & 255) / 255; out[3] = (float)(x & 255) / 255;
    } else {
        uint16_t x;
        memcpy(&x, p, 2);
        out[0] = 1; out[1] = (float)(x >> 11) / 31; out[2] = (float)((x >> 5) & 63) / 63;
        out[3] = (float)(x & 31) / 31;
    }
}

static void sample(struct sis315_model *m, float s, float t, float out[4])
{
    unsigned size = R(m, 0x8ba8), w = (size >> 12) & 0xfffu, h = size & 0xfffu;
    float u = s * (float)w, v = t * (float)h;
    /* Model assumption for out-of-range coordinates: saturate (repeat masks the low bits anyway). */
    u = isfinite(u) ? fmaxf(-1048576.0f, fminf(1048576.0f, u)) : 0;
    v = isfinite(v) ? fmaxf(-1048576.0f, fminf(1048576.0f, v)) : 0;
    if (!R(m, 0x8ba4)) { texel(m, (int)floorf(u), (int)floorf(v), out); return; }
    u -= .5f; v -= .5f;
    int u0 = (int)floorf(u), v0 = (int)floorf(v);
    float fu = u - (float)u0, fv = v - (float)v0, a[4], b[4], c[4], d[4];
    texel(m, u0, v0, a); texel(m, u0 + 1, v0, b); texel(m, u0, v0 + 1, c); texel(m, u0 + 1, v0 + 1, d);
    for (unsigned i = 0; i < 4; ++i)
        out[i] = (a[i] * (1 - fu) + b[i] * fu) * (1 - fv) + (c[i] * (1 - fu) + d[i] * fu) * fv;
}

static void pixel(struct sis315_model *m, int x, int y, double z, const float colour[4])
{
    uint32_t enable = R(m, 0x8b00), cy = R(m, 0x8b64), cx = R(m, 0x8b68);
    int x0 = (int)((cx >> 13) & 0x1fffu), x1 = (int)(cx & 0x1fffu), y0 = (int)((cy >> 13) & 0x1fffu),
        y1 = (int)(cy & 0x1fffu);
    float src[4], dst[4];
    if (x < x0 || x > x1 || y < y0 || y > y1) return; /* spec E5: the clip bounds every write */
    memcpy(src, colour, sizeof src);
    if (enable & 0x20000u) {
        uint32_t al = R(m, 0x8b18);
        if (!compare((al >> 24) & 7u, floor(src[0] * 255 + .5), (al >> 16) & 255u)) return;
    }
    if (enable & 0x80000u) {
        uint32_t zc = R(m, 0x8b08), zbytes = (zc & 0x00800000u) ? 4u : 2u;
        uint8_t *zp = at(m, R(m, 0x8b14) * 4u + (unsigned)y * (zc & 0xfffu) * 4u + (unsigned)x * zbytes,
                         zbytes, 0);
        if (!zp) { fail(m, "depth outside video memory"); return; }
        double zc01 = z < 0 ? 0 : z > 1 ? 1 : z; /* model assumption: depth clamps to [0, 1] */
        double scaled = zbytes == 4 ? floor(zc01 * 4294967295.0 + .5) : floor(zc01 * 65535.0 + .5);
        double old;
        if (zbytes == 4) { uint32_t v; memcpy(&v, zp, 4); old = v; }
        else { uint16_t v; memcpy(&v, zp, 2); old = v; }
        if (!compare((zc >> 16) & 7u, scaled, old)) return;
        if (enable & 0x100000u) {
            zp = at(m, R(m, 0x8b14) * 4u + (unsigned)y * (zc & 0xfffu) * 4u + (unsigned)x * zbytes, zbytes, 1);
            if (zbytes == 4) { uint32_t v = (uint32_t)scaled; memcpy(zp, &v, 4); }
            else { uint16_t v = (uint16_t)scaled; memcpy(zp, &v, 2); }
        }
    }
    uint32_t cc = R(m, 0x8b20), cbytes = ((cc >> 16) & 0xffu) == 0x33 ? 4u : 2u;
    uint8_t *cp = at(m, R(m, 0x8b28) * 2u + (unsigned)y * (cc & 0xfffu) * 4u + (unsigned)x * cbytes, cbytes, 1);
    if (!cp) { fail(m, "colour outside video memory"); return; }
    uint32_t old = 0, mask = R(m, 0x8b24), out;
    if (cbytes == 4) memcpy(&old, cp, 4);
    else { uint16_t v; memcpy(&v, cp, 2); old = v; }
    if (cbytes == 4) {
        dst[0] = (float)(old >> 24) / 255; dst[1] = (float)((old >> 16) & 255) / 255;
        dst[2] = (float)((old >> 8) & 255) / 255; dst[3] = (float)(old & 255) / 255;
    } else {
        dst[0] = 1; dst[1] = (float)(old >> 11) / 31; dst[2] = (float)((old >> 5) & 63) / 63;
        dst[3] = (float)(old & 31) / 31;
    }
    if (enable & 2u) {
        uint32_t bl = R(m, 0x8b5c);
        float res[4];
        for (unsigned ch = 0; ch < 4; ++ch)
            res[ch] = fminf(1, src[ch] * factor((bl >> 4) & 15u, src, dst, ch) +
                                   dst[ch] * factor(bl & 15u, src, dst, ch));
        memcpy(src, res, sizeof res);
    }
    if (cbytes == 4) {
        out = 0;
        for (unsigned ch = 0; ch < 4; ++ch) {
            float v = fminf(1, fmaxf(0, src[ch]));
            out |= (uint32_t)floorf(v * 255 + .5f) << (24 - 8 * ch);
        }
        out = (out & mask) | (old & ~mask);
        memcpy(cp, &out, 4);
    } else {
        unsigned r = (unsigned)floorf(fminf(1, fmaxf(0, src[1])) * 31 + .5f),
                 g = (unsigned)floorf(fminf(1, fmaxf(0, src[2])) * 63 + .5f),
                 b = (unsigned)floorf(fminf(1, fmaxf(0, src[3])) * 31 + .5f);
        uint16_t v = (uint16_t)((r << 11) | (g << 5) | b), keep = 0;
        if (!(mask & 0x00ff0000u)) keep |= 0xf800;
        if (!(mask & 0x0000ff00u)) keep |= 0x07e0;
        if (!(mask & 0x000000ffu)) keep |= 0x001f;
        v = (uint16_t)((v & ~keep) | (old & keep));
        memcpy(cp, &v, 2);
    }
    m->pixels_written++;
}

static void shade(struct sis315_model *m, const struct vtx *v, const float bary[3], float colour[4])
{
    float w = 0, s = 0, t = 0, tex[4];
    for (unsigned ch = 0; ch < 4; ++ch)
        colour[ch] = bary[0] * v[0].c[ch] + bary[1] * v[1].c[ch] + bary[2] * v[2].c[ch];
    if (!(R(m, 0x8b00) & 0x1600u)) return;
    for (unsigned i = 0; i < 3; ++i) {
        w += bary[i] * v[i].inv_w;
        s += bary[i] * v[i].s * v[i].inv_w;
        t += bary[i] * v[i].t * v[i].inv_w;
    }
    sample(m, s / w, t / w, tex);
    int env, tex_alpha;
    if (env_of(m, &env, &tex_alpha)) { fail(m, "unknown texture combiner"); return; }
    for (unsigned ch = 1; ch < 4; ++ch)
        colour[ch] = env == 0 ? colour[ch] * tex[ch] : env == 1 ? tex[ch]
                   : colour[ch] * (1 - tex[0]) + tex[ch] * tex[0];
    colour[0] = tex_alpha == 1 ? colour[0] * tex[0] : tex_alpha == 2 ? tex[0] : colour[0];
}

static double edge(const struct vtx *a, const struct vtx *b, double x, double y)
{
    return ((double)b->x - a->x) * (y - a->y) - ((double)b->y - a->y) * (x - a->x);
}

static void triangle(struct sis315_model *m, const struct vtx *v)
{
    double area = edge(&v[0], &v[1], v[2].x, v[2].y);
    if (area == 0 || !isfinite(area)) return;
    double minx = fmin(v[0].x, fmin(v[1].x, v[2].x)), maxx = fmax(v[0].x, fmax(v[1].x, v[2].x)),
           miny = fmin(v[0].y, fmin(v[1].y, v[2].y)), maxy = fmax(v[0].y, fmax(v[1].y, v[2].y));
    uint32_t cy = R(m, 0x8b64), cx = R(m, 0x8b68);
    double lx = (cx >> 13) & 0x1fffu, hx = cx & 0x1fffu, ly = (cy >> 13) & 0x1fffu, hy = cy & 0x1fffu;
    if (minx < lx) minx = lx;
    if (miny < ly) miny = ly;
    if (maxx > hx) maxx = hx;
    if (maxy > hy) maxy = hy;
    m->primitives++;
    for (int y = (int)ceil(miny); y <= (int)floor(maxy); ++y)
        for (int x = (int)ceil(minx); x <= (int)floor(maxx); ++x) {
            /* Sample at the integer position (the viewport offsets already subtract 0.5). Top-left
             * rule approximation: a sample exactly on an edge belongs to the triangle when the
             * edge is a left or top edge. */
            double e[3] = {edge(&v[1], &v[2], x, y), edge(&v[2], &v[0], x, y), edge(&v[0], &v[1], x, y)};
            int inside = 1;
            for (unsigned i = 0; i < 3 && inside; ++i) {
                double s = area > 0 ? e[i] : -e[i];
                if (s < 0) inside = 0;
                else if (s == 0) {
                    const struct vtx *a = &v[(i + 1) % 3], *b = &v[(i + 2) % 3];
                    double dy = area > 0 ? (double)b->y - a->y : (double)a->y - b->y;
                    double dx = area > 0 ? (double)b->x - a->x : (double)a->x - b->x;
                    if (!(dy < 0 || (dy == 0 && dx > 0))) inside = 0;
                }
            }
            if (!inside) continue;
            float bary[3] = {(float)(e[0] / area), (float)(e[1] / area), (float)(e[2] / area)}, colour[4];
            double z = bary[0] * v[0].z + bary[1] * v[1].z + bary[2] * v[2].z;
            shade(m, v, bary, colour);
            pixel(m, x, y, z, colour);
        }
}

static void segment(struct sis315_model *m, const struct vtx *a, const struct vtx *b)
{
    double dx = (double)b->x - a->x, dy = (double)b->y - a->y;
    int steps = (int)ceil(fmax(fabs(dx), fabs(dy)));
    m->primitives++;
    for (int i = 0; i < steps; ++i) {
        float f = (float)i / (float)steps, bary[3] = {1 - f, f, 0}, colour[4];
        struct vtx v[3] = {*a, *b, *b};
        shade(m, v, bary, colour);
        pixel(m, (int)floor(a->x + dx * f + .5), (int)floor(a->y + dy * f + .5), a->z + (b->z - a->z) * f,
              colour);
    }
}

static int packet(struct sis315_model *m, const uint32_t *d, unsigned n)
{
    unsigned size = (R(m, 0x8ae0) >> 20) & 0x3fu, prim = R(m, 0x8ae8) & 0xffu, per;
    if (size != 4 && size != 6) return fail(m, "vertex size");
    if (prim == 0x88 || prim == 0x08) per = 3;
    else if (prim == 0xa4 || prim == 0x24) per = 2;
    else if (prim == 0xa0 || prim == 0x20) per = 1;
    else return fail(m, "primitive type");
    if (n % (size * per)) return fail(m, "partial primitive");
    m->packets++;
    for (unsigned i = 0; i < n; i += size * per) {
        struct vtx v[3];
        int dropped = 0;
        for (unsigned k = 0; k < per; ++k) dropped |= transform(m, d + i + k * size, size, &v[k]);
        if (dropped) continue;
        if (per == 3) triangle(m, v);
        else if (per == 2) segment(m, &v[0], &v[1]);
        else {
            float bary[3] = {1, 0, 0}, colour[4];
            struct vtx t[3] = {v[0], v[0], v[0]};
            shade(m, t, bary, colour);
            m->primitives++;
            pixel(m, (int)floor(v[0].x + .5f), (int)floor(v[0].y + .5f), v[0].z, colour);
        }
        if (m->error) return -1;
    }
    return 0;
}

int sis315_model_run(struct sis315_model *m, const uint32_t *w, unsigned count)
{
    unsigned i = 0;
    while (i < count && !m->error) {
        uint32_t h = w[i];
        if (h == 0x168F0000u) { ++i; continue; }
        if ((h & 0xFFFF0000u) == 0x36800000u) {
            unsigned r = h & 0xffffu;
            if (i + 1 >= count) return fail(m, "truncated write");
            if (r < 0x8000u || r > 0x9ffcu || (r & 3u)) return fail(m, "register range");
            R(m, r) = w[i + 1];
            m->writes3d++;
            i += 2;
            continue;
        }
        if (h == 0x968A0005u || h == 0xB68A0000u) {
            unsigned n;
            if (i + 1 >= count || (w[i + 1] & 0xFFF00000u) != 0x62100000u) return fail(m, "packet header");
            n = w[i + 1] & 0xfffffu;
            if (n > count - i - 2) return fail(m, "truncated packet");
            if (h == 0x968A0005u) {
                if (n != 6 || fill(m, w + i + 2)) return fail(m, "fill packet");
            } else if (packet(m, w + i + 2, n)) {
                return -1;
            }
            i += 2 + n;
            continue;
        }
        return fail(m, "unknown record");
    }
    return m->error ? -1 : 0;
}
