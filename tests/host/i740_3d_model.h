/* CiukiOS host test model of the Intel740 3D engine as docs/design/i740-3d-commands.md
 * describes it: client 0 primitives (triangle and line lists of D3DTLVERTEX-layout
 * vertices), the client 1 registers and records, client 2 stipple/palette loads and the
 * 2D fill/copy packet. It is a reference for the CiukiOS encoder and verifier, not a
 * claim about the chip's exact arithmetic (pixel centres, fill rule, interpolation
 * precision are exact-chip items). Every memory access is bounds-checked against the
 * binding: a write outside the colour/depth surfaces or a texture read outside the
 * granted range is counted, never performed. */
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
static inline uint32_t m_sample(struct i740_model *m, float u, float v)
{
    unsigned l2 = m->tex_log2 & 0xffff, s2 = m->tex_log2 >> 16;
    unsigned W = 1u << l2, H = 1u << s2;
    if (m->tex_layout == I740_3D_TEX_TALL) { float t = u; u = v; v = t; } /* stored transposed */
    float fu = u * W - 0.5f, fv = v * H - 0.5f;
    int clamp_u = m->reg[0x0e] == 3, clamp_v = m->reg[0x0f] == 3;
    if (m->tex_layout == I740_3D_TEX_TALL) { int t = clamp_u; clamp_u = clamp_v; clamp_v = t; }
    int bilinear = m->reg[0x11] == 2;
    int x0 = (int)floorf(bilinear ? fu : u * W), y0 = (int)floorf(bilinear ? fv : v * H);
    #define WRAP(c, n, cl) ((cl) ? ((c) < 0 ? 0 : (c) >= (int)(n) ? (int)(n) - 1 : (c)) : (((c) % (int)(n)) + (int)(n)) % (int)(n))
    if (!bilinear) return m_texel(m, 0, (unsigned)WRAP(x0, W, clamp_u), (unsigned)WRAP(y0, H, clamp_v));
    float ax = fu - (float)x0, ay = fv - (float)y0;
    uint32_t t[4] = {
        m_texel(m, 0, (unsigned)WRAP(x0, W, clamp_u), (unsigned)WRAP(y0, H, clamp_v)),
        m_texel(m, 0, (unsigned)WRAP(x0 + 1, W, clamp_u), (unsigned)WRAP(y0, H, clamp_v)),
        m_texel(m, 0, (unsigned)WRAP(x0, W, clamp_u), (unsigned)WRAP(y0 + 1, H, clamp_v)),
        m_texel(m, 0, (unsigned)WRAP(x0 + 1, W, clamp_u), (unsigned)WRAP(y0 + 1, H, clamp_v)) };
    #undef WRAP
    uint32_t out = 0;
    for (int c = 0; c < 32; c += 8) {
        float a = (float)((t[0] >> c) & 255) * (1 - ax) + (float)((t[1] >> c) & 255) * ax;
        float b = (float)((t[2] >> c) & 255) * (1 - ax) + (float)((t[3] >> c) & 255) * ax;
        out |= (uint32_t)(a * (1 - ay) + b * ay + 0.5f) << c;
    }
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

struct m_vtx { float x, y, z, w, c[4], fog, u, v; };
static inline struct m_vtx m_vertex(const uint32_t *p)
{
    struct m_vtx v = { m_f32(p[0]), m_f32(p[1]), m_f32(p[2]), m_f32(p[3]),
        { (float)((p[4] >> 16) & 255) / 255.f, (float)((p[4] >> 8) & 255) / 255.f, (float)(p[4] & 255) / 255.f, (float)(p[4] >> 24) / 255.f },
        (float)(p[5] >> 24) / 255.f, m_f32(p[6]), m_f32(p[7]) };
    if (!(p[4] >> 24)) v.c[3] = 1.f; /* the driver leaves alpha 0 when nothing reads it */
    return v;
}
static inline float m_edge(const struct m_vtx *a, const struct m_vtx *b, float x, float y)
{ return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x); }

static inline void m_triangle(struct i740_model *m, struct m_vtx a, struct m_vtx b, struct m_vtx c)
{
    float area = m_edge(&a, &b, c.x, c.y);
    if (area == 0) return;
    int x0 = (int)floorf(fminf(a.x, fminf(b.x, c.x))), x1 = (int)ceilf(fmaxf(a.x, fmaxf(b.x, c.x)));
    int y0 = (int)floorf(fminf(a.y, fminf(b.y, c.y))), y1 = (int)ceilf(fmaxf(a.y, fmaxf(b.y, c.y)));
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float w0 = m_edge(&b, &c, px, py) / area, w1 = m_edge(&c, &a, px, py) / area, w2 = m_edge(&a, &b, px, py) / area;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float col[4];
            for (int i = 0; i < 4; ++i) col[i] = a.c[i] * w0 + b.c[i] * w1 + c.c[i] * w2;
            float q = a.w * w0 + b.w * w1 + c.w * w2;
            float u = (a.u * a.w * w0 + b.u * b.w * w1 + c.u * c.w * w2) / q;
            float v = (a.v * a.w * w0 + b.v * b.w * w1 + c.v * c.w * w2) / q;
            m_fragment(m, x, y, a.z * w0 + b.z * w1 + c.z * w2, col, a.fog * w0 + b.fog * w1 + c.fog * w2, u, v);
        }
}
static inline void m_line(struct i740_model *m, struct m_vtx a, struct m_vtx b)
{
    float dx = b.x - a.x, dy = b.y - a.y;
    int n = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy)));
    if (n < 1) n = 1;
    for (int i = 0; i <= n; ++i) {
        float t = (float)i / (float)n, col[4];
        for (int k = 0; k < 4; ++k) col[k] = a.c[k] + (b.c[k] - a.c[k]) * t;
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
            unsigned h = p[at + 11] >> 16, wb = p[at + 11] & 0xffff, pitch = p[at + 1] >> 16;
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < wb; x += 2) {
                    uint32_t dst = p[at + 8] + y * pitch + x;
                    if (p[at + 5] == I740_3D_BLT_COPY) m_w16(m, dst, m_r16(m, p[at + 7] + y * pitch + x));
                    else m_w16(m, dst, (uint16_t)p[at + 2]);
                }
        } else if (client == 4 || client == 5) len = (w == 0x80000001u) ? 3 : (w >> 16) == 0x8002 ? 2 : 1;
        else return -1;
        at += len;
    }
    return 0;
}
#endif
