/* CiukiOS host test model of the Intel740 3D engine as docs/design/i740-3d-commands.md
 * describes it: client 0 primitives (triangle and line lists of D3DTLVERTEX-layout
 * vertices), the client 1 registers and records, client 2 stipple/palette loads and the
 * 2D fill/copy packet. It is a reference for the CiukiOS encoder and verifier, not a
 * claim about the chip's exact arithmetic (interpolation precision and the chip's own
 * LOD estimate are exact-chip items). fx-i740 round 5, from Intel's driver
 * (docs/design/i740-3d-commands.md "Rasterisation and texture LOD"): triangles follow
 * the Direct3D convention the HAL passes through unchanged (pixel centres at integer
 * coordinates, top-left fill rule; gfxdd32 has no half-pixel or y-bias constant and
 * reports D3DPRASTERCAPS_SUBPIXEL), the mip level comes from the LOD with register
 * 0x13 as a signed 7-bit bias in 1/16 level (the HAL's D3DRENDERSTATE_MIPMAPLODBIAS
 * handler writes 16 (bias - 1)), the minification filter applies above LOD 0 and
 * address mode 2 mirrors (D3DPTADDRESSCAPS_MIRROR). Every memory access is bounds-checked against the
 * binding: a write outside the colour/depth surfaces or a texture read outside the
 * granted range is counted, never performed.
 * fx-i740win: the 2D packet's BR00 carries the destination pitch in bits 28:16 and the
 * source pitch in bits 12:0 (xf86-video-i740 i740_reg.h SRC_DST_PITCH; BR08 height and
 * width in 13 bits each); a fixture may name a screen (model_screen) that 2D copies may
 * write besides the binding's surfaces: the scanout of a windowed session, which only
 * the kernel's window present writes. 3D fragments never write it. */
#ifndef I740_3D_MODEL_H
#define I740_3D_MODEL_H
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "../../src/kernel/drivers/video/i740/i740_3d_verify.h"

struct i740_model {
    const struct i740_3d_binding *b;
    uint8_t *local;            /* local memory, b->local_bytes */
    const uint8_t *tex;        /* texture range, b->texture_bytes, at b->texture_bus */
    uint16_t reg[I740_3D_REGS];
    uint32_t colour_offset, depth_offset, colour_info, depth_pitch_q, fog;
    int colour, depth;
    uint32_t tex_levels, tex_format, tex_layout, tex_log2, tex_addr[I740_3D_MAX_LEVELS];
    uint16_t palette[256];
    uint32_t stipple[32];
    unsigned violations, pixels, instructions;
    float lod;                 /* fx-i740 round 5: log2 of the texel-to-pixel ratio at the fragment */
    float spec[3];             /* fx-i740 round 5: the fragment's specular RGB (added with register 08) */
    uint32_t screen_offset, screen_pitch, screen_width, screen_height;   /* fx-i740win: 0 width: none */
    unsigned screen_writes;    /* fx-i740win: 16-bit stores of 2D copies into the screen */
};

static inline float m_f32(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }

static inline void model_init(struct i740_model *m, const struct i740_3d_binding *b, uint8_t *local, const uint8_t *tex)
{
    static const uint16_t d[I740_3D_REGS] = {
        [0x00] = 0x000f, [0x04] = 2, [0x0a] = 4, [0x0e] = 1, [0x0f] = 1, [0x10] = 1, [0x11] = 1,
        [0x12] = 3, [0x13] = 0x78, [0x15] = 2, [0x16] = 1, [0x17] = 1, [0x18] = 2, [0x1a] = 8,
        [0x1b] = 3, [0x1e] = 2, [0x20] = 1 };
    memset(m, 0, sizeof *m);
    m->b = b; m->local = local; m->tex = tex;
    memcpy(m->reg, d, sizeof d);
}

static inline int m_in_surface(const struct i740_model *m, uint32_t off, unsigned bytes)
{
    const struct i740_3d_binding *b = m->b;
    uint64_t size = (uint64_t)b->pitch * b->height;
    unsigned base[3] = { b->front, b->back, b->depth };
    for (int i = 0; i < 3; ++i)
        if (off >= base[i] && (uint64_t)off + bytes <= base[i] + size) return 1;
    return 0;
}
/* fx-i740win: the screen a fixture names (model_screen): [offset, offset + pitch * height), width pixels per row. */
static inline void model_screen(struct i740_model *m, uint32_t offset, uint32_t pitch, uint32_t width, uint32_t height)
{
    m->screen_offset = offset; m->screen_pitch = pitch; m->screen_width = width; m->screen_height = height;
}
static inline int m_in_screen(const struct i740_model *m, uint32_t off, unsigned bytes)
{
    if (!m->screen_width || !m->screen_pitch || off < m->screen_offset) return 0;
    uint32_t rel = off - m->screen_offset;
    return rel / m->screen_pitch < m->screen_height && rel % m->screen_pitch + bytes <= m->screen_width * 2u;
}
static inline void m_w16(struct i740_model *m, uint32_t off, uint16_t v)
{
    if (!m_in_surface(m, off, 2) || (uint64_t)off + 2 > m->b->local_bytes) { m->violations++; return; }
    memcpy(m->local + off, &v, 2);
}
static inline uint16_t m_r16(struct i740_model *m, uint32_t off)
{
    uint16_t v = 0;
    if (!m_in_surface(m, off, 2) || (uint64_t)off + 2 > m->b->local_bytes) { m->violations++; return 0; }
    memcpy(&v, m->local + off, 2);
    return v;
}
static inline uint8_t m_tex8(struct i740_model *m, uint32_t bus)
{
    if (bus < m->b->texture_bus || bus - m->b->texture_bus >= m->b->texture_bytes) { m->violations++; return 0; }
    return m->tex[bus - m->b->texture_bus];
}

/* texel fetch from the strip layout, returned as ARGB8888 */
static inline uint32_t m_565(uint16_t v)
{
    uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    return 0xff000000u | ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}
static inline uint32_t m_4444(uint16_t v)
{
    uint32_t a = (v >> 12) & 15, r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
    return (a * 17u) << 24 | (r * 17u) << 16 | (g * 17u) << 8 | b * 17u;
}
static inline uint32_t m_texel(struct i740_model *m, unsigned level, unsigned sx, unsigned sy)
{
    unsigned l2 = m->tex_log2 & 0xffff, s2 = m->tex_log2 >> 16;
    unsigned w = level >= l2 ? 1u : 1u << (l2 - level), h = level >= s2 ? 1u : 1u << (s2 - level);
    unsigned bits = (m->tex_format == I740_3D_TEX_CI8_565 || m->tex_format == I740_3D_TEX_CI8_4444) ? 8 :
                    m->tex_format == I740_3D_TEX_CI4_4444 ? 4 : 16;
    unsigned stride = (h < 32 ? 32 : h) * 8;
    unsigned x = sx % w, y = sy % h, bitx = x * bits;
    uint32_t at = m->tex_addr[level] + (bitx / 64) * stride + y * 8 + (bitx % 64) / 8;
    if (bits == 16) {
        uint16_t v = (uint16_t)(m_tex8(m, at) | m_tex8(m, at + 1) << 8);
        return m->tex_format == I740_3D_TEX_RGB565 ? m_565(v) : m_4444(v);
    }
    unsigned idx = m_tex8(m, at);
    if (bits == 4) idx = (x & 1) ? idx >> 4 : idx & 15;
    return m->tex_format == I740_3D_TEX_CI8_565 ? m_565(m->palette[idx]) : m_4444(m->palette[idx]);
}
/* One level: nearest or bilinear, wrap (1), mirror (2) or clamp (3) per axis. */
static inline uint32_t m_sample_level(struct i740_model *m, unsigned level, float u, float v, int bilinear)
{
    unsigned l2 = m->tex_log2 & 0xffff, s2 = m->tex_log2 >> 16;
    unsigned W = level >= l2 ? 1u : 1u << (l2 - level), H = level >= s2 ? 1u : 1u << (s2 - level);
    unsigned mode_u = m->reg[0x0e], mode_v = m->reg[0x0f];
    if (m->tex_layout == I740_3D_TEX_TALL) { float t = u; u = v; v = t; unsigned x = mode_u; mode_u = mode_v; mode_v = x; } /* stored transposed */
    float fu = u * W - 0.5f, fv = v * H - 0.5f;
    int x0 = (int)floorf(bilinear ? fu : u * W), y0 = (int)floorf(bilinear ? fv : v * H);
    #define ADDR(c, n, md) ((md) == 3 ? ((c) < 0 ? 0 : (c) >= (int)(n) ? (int)(n) - 1 : (c)) : \
        (md) == 2 ? ((((c) % (2 * (int)(n))) + 2 * (int)(n)) % (2 * (int)(n)) < (int)(n) ? \
                     (((c) % (2 * (int)(n))) + 2 * (int)(n)) % (2 * (int)(n)) : \
                     2 * (int)(n) - 1 - (((c) % (2 * (int)(n))) + 2 * (int)(n)) % (2 * (int)(n))) : \
        (((c) % (int)(n)) + (int)(n)) % (int)(n))
    if (!bilinear) return m_texel(m, level, (unsigned)ADDR(x0, W, mode_u), (unsigned)ADDR(y0, H, mode_v));
    float ax = fu - (float)x0, ay = fv - (float)y0;
    uint32_t t[4] = {
        m_texel(m, level, (unsigned)ADDR(x0, W, mode_u), (unsigned)ADDR(y0, H, mode_v)),
        m_texel(m, level, (unsigned)ADDR(x0 + 1, W, mode_u), (unsigned)ADDR(y0, H, mode_v)),
        m_texel(m, level, (unsigned)ADDR(x0, W, mode_u), (unsigned)ADDR(y0 + 1, H, mode_v)),
        m_texel(m, level, (unsigned)ADDR(x0 + 1, W, mode_u), (unsigned)ADDR(y0 + 1, H, mode_v)) };
    #undef ADDR
    uint32_t out = 0;
    for (int c = 0; c < 32; c += 8) {
        float a = (float)((t[0] >> c) & 255) * (1 - ax) + (float)((t[1] >> c) & 255) * ax;
        float b = (float)((t[2] >> c) & 255) * (1 - ax) + (float)((t[3] >> c) & 255) * ax;
        out |= (uint32_t)(a * (1 - ay) + b * ay + 0.5f) << c;
    }
    return out;
}
/* fx-i740 round 5: level selection. LOD <= 0 magnifies (register 0x11), above it the
 * minification filter (0x10: 1 nearest, 2 linear, 3 nearest in a mip level, 4 linear in
 * a mip level). For mip levels the LOD gets register 0x13's bias, a signed 7-bit value
 * in 1/16 level with 0x70 (-16) as Direct3D's bias 0 (gfxdd32 0xB00BFA6A: 16 (bias - 1),
 * clamped to -64..63); the level is its integer part, and with mip mode 0 (register
 * 0x0A) the two levels around it are blended. Intel's OpenGL layer writes 0x78 (-8,
 * half a level up) for nearest mip levels, so truncation picks the nearest level as
 * OpenGL 1.1 section 3.8.1 asks, and 0x70 for linear ones. */
static inline uint32_t m_sample(struct i740_model *m, float u, float v)
{
    unsigned minf = m->reg[0x10];
    if (m->lod <= 0.f || (minf != 3 && minf != 4)) {
        int bilinear = m->lod <= 0.f ? m->reg[0x11] == 2 : minf == 2;
        return m_sample_level(m, 0, u, v, bilinear);
    }
    int bias = (int)(m->reg[0x13] & 0x7fu); if (bias & 0x40) bias -= 0x80;
    float lod = m->lod + (float)(bias + 16) / 16.f;
    int top = m->tex_levels ? (int)m->tex_levels - 1 : 0;
    if (lod < 0) lod = 0;
    int level = (int)lod;
    float frac = lod - (float)level;
    if (level >= top) { level = top; frac = 0; }
    uint32_t a = m_sample_level(m, (unsigned)level, u, v, minf == 4);
    if (m->reg[0x0a] != 0 || frac == 0) return a;
    uint32_t b = m_sample_level(m, (unsigned)level + 1, u, v, minf == 4), out = 0;
    for (int c = 0; c < 32; c += 8)
        out |= (uint32_t)((float)((a >> c) & 255) * (1 - frac) + (float)((b >> c) & 255) * frac + 0.5f) << c;
    return out;
}

static inline int m_cmp(unsigned f, unsigned a, unsigned b)
{
    switch (f) { case 1: return 0; case 2: return a < b; case 3: return a == b; case 4: return a <= b;
    case 5: return a > b; case 6: return a != b; case 7: return a >= b; default: return 1; }
}
static inline float m_factor(unsigned f, int ch, const float *s, const float *d)
{
    switch (f) {
    case 1: return 0; case 2: return 1; case 3: return s[ch]; case 4: return 1 - s[ch];
    case 5: return s[3]; case 6: return 1 - s[3]; case 7: return d[3]; case 8: return 1 - d[3];
    case 9: return d[ch]; case 10: return 1 - d[ch];
    case 11: return ch == 3 ? 1 : (s[3] < 1 - d[3] ? s[3] : 1 - d[3]);
    default: return 0;
    }
}

/* one fragment: colour/alpha/fog are 0..1 floats; z 0..1 */
static inline void m_fragment(struct i740_model *m, int x, int y, float z, const float *col, float fog, float u, float v)
{
    const struct i740_3d_binding *b = m->b;
    if (x < 0 || y < 0 || (unsigned)x >= b->width || (unsigned)y >= b->height) return; /* info-rect clip */
    if (m->reg[0x09] && !((m->stipple[y & 31] >> (31 - (x & 31))) & 1u)) return;
    float c[4] = { col[0], col[1], col[2], col[3] };
    if (m->reg[0x0d]) {
        uint32_t t = m_sample(m, u, v);
        float tc[4] = { (float)((t >> 16) & 255) / 255.f, (float)((t >> 8) & 255) / 255.f, (float)(t & 255) / 255.f, (float)(t >> 24) / 255.f };
        if (m->reg[0x12] == 3) for (int i = 0; i < 4; ++i) c[i] *= tc[i];
        else if (m->reg[0x12] == 0) for (int i = 0; i < 4; ++i) c[i] = tc[i];
        else for (int i = 0; i < 3; ++i) c[i] = tc[i] * tc[3] + c[i] * (1 - tc[3]);
    }
    if (m->reg[0x08]) for (int i = 0; i < 3; ++i) { c[i] += m->spec[i]; if (c[i] > 1) c[i] = 1; } /* D3D specular add */
    if (m->reg[0x07]) {
        float fc[3] = { (float)((m->fog >> 16) & 255) / 255.f, (float)((m->fog >> 8) & 255) / 255.f, (float)(m->fog & 255) / 255.f };
        for (int i = 0; i < 3; ++i) c[i] = c[i] * fog + fc[i] * (1 - fog);
    }
    if (m->reg[0x05] && !m_cmp(m->reg[0x1a], (unsigned)(c[3] * 255.f + 0.5f), m->reg[0x19])) return;
    uint32_t zoff = m->depth_offset + (uint32_t)y * m->depth_pitch_q * 8u + (uint32_t)x * 2u;
    unsigned z16 = (unsigned)(z * 65535.f + 0.5f);
    if (m->reg[0x03]) {
        if (!m_cmp(m->reg[0x18], z16, m_r16(m, zoff))) return;
    }
    uint32_t coff = m->colour_offset + (uint32_t)y * b->pitch + (uint32_t)x * 2u;
    if (m->reg[0x06]) {
        uint32_t dv = m_565(m_r16(m, coff));
        float d[4] = { (float)((dv >> 16) & 255) / 255.f, (float)((dv >> 8) & 255) / 255.f, (float)(dv & 255) / 255.f, 1.f };
        float o[3];
        for (int i = 0; i < 3; ++i) {
            o[i] = c[i] * m_factor(m->reg[0x15], i, c, d) + d[i] * m_factor(m->reg[0x16], i, c, d);
            if (o[i] > 1) o[i] = 1;
        }
        memcpy(c, o, sizeof o);
    }
    for (int i = 0; i < 3; ++i) c[i] = c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i];
    uint16_t px = (uint16_t)(((unsigned)(c[0] * 31.f + 0.5f) << 11) | ((unsigned)(c[1] * 63.f + 0.5f) << 5) | (unsigned)(c[2] * 31.f + 0.5f));
    m_w16(m, coff, px);
    if (m->reg[0x03] && (m->reg[0x04] & 1u)) m_w16(m, zoff, (uint16_t)z16);
    m->pixels++;
}

struct m_vtx { float x, y, z, w, c[4], fog, u, v, s[3]; };
static inline struct m_vtx m_vertex(const uint32_t *p)
{
    struct m_vtx v = { m_f32(p[0]), m_f32(p[1]), m_f32(p[2]), m_f32(p[3]),
        { (float)((p[4] >> 16) & 255) / 255.f, (float)((p[4] >> 8) & 255) / 255.f, (float)(p[4] & 255) / 255.f, (float)(p[4] >> 24) / 255.f },
        (float)(p[5] >> 24) / 255.f, m_f32(p[6]), m_f32(p[7]),
        { (float)((p[5] >> 16) & 255) / 255.f, (float)((p[5] >> 8) & 255) / 255.f, (float)(p[5] & 255) / 255.f } };
    if (!(p[4] >> 24)) v.c[3] = 1.f; /* the driver leaves alpha 0 when nothing reads it */
    return v;
}
static inline float m_edge(const struct m_vtx *a, const struct m_vtx *b, float x, float y)
{ return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x); }

/* fx-i740 round 5: Direct3D's top-left rule for a pixel centre exactly on edge (a,b)
 * of the triangle whose third vertex is c (y grows downwards): a horizontal edge with
 * the triangle below it is a top edge, a slanted or vertical edge with the triangle to
 * its right a left edge. */
static inline int m_top_left(const struct m_vtx *a, const struct m_vtx *b, const struct m_vtx *c)
{
    if (a->y == b->y) return c->y > a->y;
    float x = a->x + (c->y - a->y) * (b->x - a->x) / (b->y - a->y);
    return c->x > x;
}
static inline void m_uv(const struct m_vtx *a, const struct m_vtx *b, const struct m_vtx *c, float area,
                        float px, float py, float *u, float *v)
{
    float w0 = m_edge(b, c, px, py) / area, w1 = m_edge(c, a, px, py) / area, w2 = m_edge(a, b, px, py) / area;
    float q = a->w * w0 + b->w * w1 + c->w * w2;
    *u = (a->u * a->w * w0 + b->u * b->w * w1 + c->u * c->w * w2) / q;
    *v = (a->v * a->w * w0 + b->v * b->w * w1 + c->v * c->w * w2) / q;
}
static inline void m_triangle(struct i740_model *m, struct m_vtx a, struct m_vtx b, struct m_vtx c)
{
    float area = m_edge(&a, &b, c.x, c.y);
    if (area == 0) return;
    int tl0 = m_top_left(&b, &c, &a), tl1 = m_top_left(&c, &a, &b), tl2 = m_top_left(&a, &b, &c);
    unsigned l2 = m->tex_log2 & 0xffff, s2 = m->tex_log2 >> 16;
    float tw = (float)(1u << (m->tex_layout == I740_3D_TEX_TALL ? s2 : l2));   /* texels along u, v */
    float th = (float)(1u << (m->tex_layout == I740_3D_TEX_TALL ? l2 : s2));
    int x0 = (int)floorf(fminf(a.x, fminf(b.x, c.x))), x1 = (int)ceilf(fmaxf(a.x, fmaxf(b.x, c.x)));
    int y0 = (int)floorf(fminf(a.y, fminf(b.y, c.y))), y1 = (int)ceilf(fmaxf(a.y, fmaxf(b.y, c.y)));
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            float px = (float)x, py = (float)y;             /* Direct3D: centres at integers */
            float w0 = m_edge(&b, &c, px, py) / area, w1 = m_edge(&c, &a, px, py) / area, w2 = m_edge(&a, &b, px, py) / area;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            if ((w0 == 0 && !tl0) || (w1 == 0 && !tl1) || (w2 == 0 && !tl2)) continue;
            float col[4], u, v, ux, vx, uy, vy;
            for (int i = 0; i < 4; ++i) col[i] = a.c[i] * w0 + b.c[i] * w1 + c.c[i] * w2;
            m_uv(&a, &b, &c, area, px, py, &u, &v);
            if (m->reg[0x0d]) {
                m_uv(&a, &b, &c, area, px + 1, py, &ux, &vx);
                m_uv(&a, &b, &c, area, px, py + 1, &uy, &vy);
                float rx = hypotf((ux - u) * tw, (vx - v) * th), ry = hypotf((uy - u) * tw, (vy - v) * th);
                float rho = rx > ry ? rx : ry;
                m->lod = rho > 0 ? log2f(rho) : -1.f;
            }
            for (int i = 0; i < 3; ++i) m->spec[i] = a.s[i] * w0 + b.s[i] * w1 + c.s[i] * w2;
            m_fragment(m, x, y, a.z * w0 + b.z * w1 + c.z * w2, col, a.fog * w0 + b.fog * w1 + c.fog * w2, u, v);
        }
    m->lod = 0;
}
static inline void m_line(struct i740_model *m, struct m_vtx a, struct m_vtx b)
{
    float dx = b.x - a.x, dy = b.y - a.y;
    int n = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy)));
    if (n < 1) n = 1;
    for (int i = 0; i <= n; ++i) {
        float t = (float)i / (float)n, col[4];
        for (int k = 0; k < 4; ++k) col[k] = a.c[k] + (b.c[k] - a.c[k]) * t;
        for (int k = 0; k < 3; ++k) m->spec[k] = a.s[k] + (b.s[k] - a.s[k]) * t;
        m_fragment(m, (int)floorf(a.x + dx * t), (int)floorf(a.y + dy * t), a.z + (b.z - a.z) * t, col,
                   a.fog + (b.fog - a.fog) * t, a.u + (b.u - a.u) * t, a.v + (b.v - a.v) * t);
    }
}

/* Executes a stream; returns 0, or -1 on an instruction the model does not know
 * (the model is only run on verified streams). */
static inline int model_run(struct i740_model *m, const uint32_t *p, unsigned n)
{
    unsigned at = 0;
    while (at < n) {
        uint32_t w = p[at];
        unsigned client = w >> 29, len;
        m->instructions++;
        if (client == 0) {
            len = 2 + (w & 0xffff);
            unsigned kind = (w >> 16) & 0x1fff, per = kind ? 16 : 24;
            for (unsigned i = 2; i + per <= len; i += per) {
                if (kind) m_line(m, m_vertex(p + at + i), m_vertex(p + at + i + 8));
                else m_triangle(m, m_vertex(p + at + i), m_vertex(p + at + i + 8), m_vertex(p + at + i + 16));
            }
        } else if (client == 1) {
            unsigned rr = (w >> 16) & 0xff;
            if (!(rr & 0x80)) { if (rr < I740_3D_REGS) m->reg[rr] = (uint16_t)w; len = 1; }
            else {
                len = 2 + (w & 0xffff);
                if (rr == I740_3D_REC_COLOUR) { m->colour_offset = p[at + 1]; m->colour_info = p[at + 2]; m->colour = 1; }
                else if (rr == I740_3D_REC_DEPTH) { m->depth_offset = p[at + 1]; m->depth_pitch_q = p[at + 2]; m->depth = 1; }
                else if (rr == I740_3D_REC_FOG) m->fog = p[at + 1];
                else if (rr == I740_3D_REC_TEXTURE) {
                    m->tex_levels = p[at + 1]; m->tex_format = p[at + 2] >> 16; m->tex_layout = p[at + 2] & 0xffff;
                    m->tex_log2 = p[at + 3];
                    for (unsigned l = 0; l < m->tex_levels && l < I740_3D_MAX_LEVELS; ++l) m->tex_addr[l] = p[at + 4 + l];
                } else return -1;
            }
        } else if (client == 2) {
            len = 2 + (w & 0xffff);
            unsigned rr = (w >> 16) & 0x1fff;
            if (rr == 0) for (unsigned i = 0; i < 32; ++i) m->stipple[i] = p[at + 2 + i];
            else for (unsigned i = 0; i + 2 < len && i < 256; ++i) m->palette[i] = (uint16_t)p[at + 2 + i];
        } else if (client == 3) {
            len = 12;
            unsigned h = (p[at + 11] >> 16) & 0x1fffu, wb = p[at + 11] & 0x1fffu;
            unsigned pitch = (p[at + 1] >> 16) & 0x1fffu, spitch = p[at + 1] & 0x1fffu;
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < wb; x += 2) {
                    uint32_t dst = p[at + 8] + y * pitch + x;
                    if (p[at + 5] == I740_3D_BLT_COPY) {
                        uint16_t v = m_r16(m, p[at + 7] + y * spitch + x);
                        /* fx-i740win: a copy may land on the fixture's screen (the window present) */
                        if (!m_in_surface(m, dst, 2) && m_in_screen(m, dst, 2) && (uint64_t)dst + 2 <= m->b->local_bytes) {
                            memcpy(m->local + dst, &v, 2); m->screen_writes++;
                        } else m_w16(m, dst, v);
                    } else m_w16(m, dst, (uint16_t)p[at + 2]);
                }
        } else if (client == 4 || client == 5) len = (w == 0x80000001u) ? 3 : (w >> 16) == 0x8002 ? 2 : 1;
        else return -1;
        at += len;
    }
    return 0;
}
#endif
