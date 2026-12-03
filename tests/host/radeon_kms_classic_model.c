/* SPDX-License-Identifier: GPL-2.0-only
 * Host-only functional R100/R200 pipeline for the connected DRM/DDX test.
 * Packet/layout source: Linux 6.1.100 r100.c r100_packet3_check and
 * r100_get_vtx_size; register fields: Mesa 7.11.2 server/radeon_reg.h and
 * r200_reg.h. Ordinary barycentric triangle coverage is independent of
 * Mesa's producer. Only unlit colour and nearest copy textures are modeled.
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
    unsigned vector, component, stride, r200, pixels, errors, pending;
    struct { unsigned size, stride, address; } arrays[16];
    unsigned count;
};
struct vertex { double x, y, z, w, s, t; uint32_t color; };
#define R(m, a) ((m)->reg[(a) / 4])
struct r1d *r1d_create(void) { return calloc(1, sizeof(struct r1d)); }
void r1d_destroy(struct r1d *m) { free(m); }
void r1d_reset(struct r1d *m, int r200) { memset(m, 0, sizeof(*m)); m->r200 = !!r200; }
void r1d_stats(const struct r1d *m, unsigned *pixels, unsigned *errors) { *pixels = m->pixels; *errors = m->errors; }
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
static uint32_t rgba(const uint32_t *p, unsigned components)
{
    unsigned c[4] = {0, 0, 0, 255};
    for (unsigned i = 0; i < components; i++) c[i] = (unsigned)lrint(fmin(1, fmax(0, fp(p[i]))) * 255);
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
    } else if (!m->r200 && (R(m, 0x1c4c) & (1u << 24))) {
        /* RV100's software TNL supplies NDC, not screen coordinates
         * (radeon_swtcl.c radeonSetVertexFormat). The SE still applies
         * the viewport when VPORT_XY_XFORM_ENABLE is set. */
        v->x = v->x * fp(R(m, 0x1d98)) + fp(R(m, 0x1d9c));
        v->y = v->y * fp(R(m, 0x1da0)) + fp(R(m, 0x1da4));
    }
    if (!isfinite(v->x) || !isfinite(v->y) || fabs(v->x) > 1e6 || fabs(v->y) > 1e6 ||
        !isfinite(v->s) || !isfinite(v->t) || fabs(v->s) > 2048 || fabs(v->t) > 2048)
        return fail(m, "vertex coordinate range");
    return 0;
}
static double edge(const struct vertex *a, const struct vertex *b, double x, double y)
{ return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x); }
static int inclusive(const struct vertex *a, const struct vertex *b)
{ return b->y < a->y || (b->y == a->y && b->x > a->x); }
static int triangle(struct r1d *m, const struct vertex *a, const struct vertex *b, const struct vertex *c,
                    const struct r3d_mem *mem)
{
    double area = edge(a, b, c->x, c->y);
    if (!area) return 0;
    if (area < 0) { const struct vertex *t = b; b = c; c = t; area = -area; }
    unsigned texture = !!(R(m, 0x1c38) & 0x10);
    if (((R(m, 0x1c3c) >> 10) & 15) != 6 || (R(m, 0x1c3c) & 0x1c1))
        return fail(m, "colour format, blend or depth test");
    unsigned width = (R(m, 0x1c44) & 0xffff) + 1, height = (R(m, 0x1c44) >> 16) + 1;
    if (width > 2049 || height > 2049) return fail(m, "render extent");
    int x0 = (int)fmax(0, floor(fmin(a->x, fmin(b->x, c->x))));
    int y0 = (int)fmax(0, floor(fmin(a->y, fmin(b->y, c->y))));
    int x1 = (int)fmin(width, ceil(fmax(a->x, fmax(b->x, c->x))));
    int y1 = (int)fmin(height, ceil(fmax(a->y, fmax(b->y, c->y))));
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        double eu = edge(b, c, x + .5, y + .5), ev = edge(c, a, x + .5, y + .5);
        double ew = edge(a, b, x + .5, y + .5);
        if (eu < 0 || (!eu && !inclusive(b, c)) || ev < 0 || (!ev && !inclusive(c, a)) ||
            ew < 0 || (!ew && !inclusive(a, b))) continue;
        double u = eu / area, v = ev / area, w = ew / area;
        uint32_t color = 0;
        for (unsigned channel = 0; channel < 4; channel++) {
            unsigned shift = channel * 8;
            double value = u * ((a->color >> shift) & 255) + v * ((b->color >> shift) & 255) + w * ((c->color >> shift) & 255);
            color |= (unsigned)lrint(fmin(255, fmax(0, value))) << shift;
        }
        if (texture) {
            unsigned fmt = R(m, m->r200 ? 0x2c04 : 0x1c58);
            unsigned sz = R(m, m->r200 ? 0x2c0c : 0x1d04);
            unsigned pitch = R(m, m->r200 ? 0x2c10 : 0x1d08) + 32;
            unsigned offset = R(m, m->r200 ? 0x2d00 : 0x1c5c);
            unsigned address = offset & ~31u;
            if ((fmt & 15) != 6 || !(fmt & 0x80)) return fail(m, "texture format");
            int sx = (int)floor((u * a->s + v * b->s + w * c->s) * ((sz & 0x7ff) + 1));
            int sy = (int)floor((u * a->t + v * b->t + w * c->t) * (((sz >> 16) & 0x7ff) + 1));
            if (sx < 0 || sy < 0) return fail(m, "texture coordinates");
            int64_t at = r1d_surface_offset(4, pitch, (offset >> 2) & 3, 0, m->r200, (unsigned)sx, (unsigned)sy);
            if (at < 0) return fail(m, "texture pitch/tiling");
            void *src = memory(m, mem, (uint64_t)address + (uint64_t)at, 4);
            if (!src) return -1;
            memcpy(&color, src, 4);
        }
        unsigned pitch = R(m, 0x1c48);
        int64_t at = r1d_surface_offset(4, (pitch & 0x3ffe) * 4u, (pitch >> 16) & 3, 0, m->r200, (unsigned)x, (unsigned)y);
        if (at < 0) return fail(m, "colour pitch/tiling");
        void *dst = memory(m, mem, (uint64_t)R(m, 0x1c40) + (uint64_t)at, 4);
        if (!dst) return -1;
        uint32_t old; memcpy(&old, dst, 4); color = (color & R(m, 0x1d84)) | (old & ~R(m, 0x1d84));
        memcpy(dst, &color, 4); m->pixels++;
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
