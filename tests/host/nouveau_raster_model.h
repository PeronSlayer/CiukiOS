/* SPDX-License-Identifier: MIT
 * Functional subset for fx-nvvieux: linear RGB565/XRGB8888/ARGB8888,
 * untextured Gouraud GL_TRIANGLES, NV04 TL vertices and NV10/NV20 fixed
 * function immediate/array vertices. Not a texture/depth/stencil emulator.
 * Method definitions: pinned Mesa 7.11.2 nv{04,10,20}_3d.xml.h;
 * emission/transform layout: nv*_render.c, nv*_state_fb.c/nv*_state_tnl.c,
 * nouveau_util.h OUT_RINGm. See docs/validation/fx-nvvieux.md.
 * Included after the DMA and object lookup functions of nouveau_gpu_model.h.
 */
#ifndef NOUVEAU_RASTER_MODEL_H
#define NOUVEAU_RASTER_MODEL_H
/* One backing model per translation unit. The kernel model uses DMA/RAMHT
 * lookup; the older DRM stand-in supplies bounded BO/handle lookup instead.
 * Both decode the same methods and rasterize the same triangle subset. */
#ifndef NV_RASTER_GPU
#define NV_RASTER_GPU struct nvgm
#define NV_RASTER_OBJECT nvgm_object
#define NV_RASTER_DMA nvgm_dma
#endif
#include "../../third_party/mesa-7.11.2/src/mesa/drivers/dri/nouveau/nv04_3d.xml.h"
#include "../../third_party/mesa-7.11.2/src/mesa/drivers/dri/nouveau/nv10_3d.xml.h"
#include "../../third_party/mesa-7.11.2/src/mesa/drivers/dri/nouveau/nv20_3d.xml.h"

static double nvgm_float(uint32_t word)
{
    float f;
    memcpy(&f, &word, sizeof(f));
    return f;
}

static double nvgm_edge(const struct nvgm_vertex *a, const struct nvgm_vertex *b, double x, double y)
{
    return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x);
}

static unsigned nvgm_unorm(double f, unsigned max)
{
    if (f <= 0) return 0;
    if (f >= 1) return max;
    return (unsigned)(f * max + 0.5);
}

static void nvgm_triangle(NV_RASTER_GPU *g, struct nvgm_object *o, const struct nvgm_vertex *v)
{
    struct nvgm_object *s = o;
    uint32_t format, pitch, offset, dma, horizontal, vertical;
    if (o->grclass == 0x54 || o->grclass == 0x55) {
        if (!o->dma[3]) { g->raster_errors++; return; }
        s = NV_RASTER_OBJECT(g, o->dma[3]);
        format = s->graph[NV04_CONTEXT_SURFACES_3D_FORMAT / 4];
        pitch = s->graph[NV04_CONTEXT_SURFACES_3D_PITCH / 4] & 0xffff;
        offset = s->graph[NV04_CONTEXT_SURFACES_3D_OFFSET_COLOR / 4];
        horizontal = s->graph[NV04_CONTEXT_SURFACES_3D_CLIP_HORIZONTAL / 4];
        vertical = s->graph[NV04_CONTEXT_SURFACES_3D_CLIP_VERTICAL / 4];
        dma = s->dma[1];
    } else {
        /* Celsius and Kelvin use the same target-method layout. */
        format = s->graph[NV10_3D_RT_FORMAT / 4];
        pitch = s->graph[NV10_3D_RT_PITCH / 4] & 0xffff;
        offset = s->graph[NV10_3D_COLOR_OFFSET / 4];
        horizontal = s->graph[NV10_3D_RT_HORIZ / 4];
        vertical = s->graph[NV10_3D_RT_VERT / 4];
        dma = s->dma[5];

    }
    unsigned color = format & 15, cpp = color == 3 ? 2 : 4;
    unsigned x0 = horizontal & 0xffff, y0 = vertical & 0xffff;
    unsigned width = horizontal >> 16, height = vertical >> 16;
    if ((format & 0xf00) != 0x100 || (color != 3 && color != 5 && color != 8) ||
        !dma || !width || !height || x0 + width > 2048 || y0 + height > 2048 ||
        pitch < (x0 + width) * cpp) { g->raster_errors++; return; }
    for (unsigned i = 0; i < 3; i++) {
        if (!__builtin_isfinite(v[i].x) || !__builtin_isfinite(v[i].y) ||
            v[i].x < -65536 || v[i].x > 65536 || v[i].y < -65536 || v[i].y > 65536) {
            g->raster_errors++; return;
        }
        for (unsigned k = 0; k < 4; k++) if (!__builtin_isfinite(v[i].color[k])) { g->raster_errors++; return; }
    }
    double area = nvgm_edge(v, v + 1, v[2].x, v[2].y);
    if (!area) return;
    g->triangles++;
    if (g->drop_triangles) return; /* mutation: successful fences without rendering */
    for (unsigned y = y0; y < y0 + height; y++) for (unsigned x = x0; x < x0 + width; x++) {
        double w[3] = {nvgm_edge(v + 1, v + 2, x + 0.5, y + 0.5) / area,
                       nvgm_edge(v + 2, v, x + 0.5, y + 0.5) / area,
                       nvgm_edge(v, v + 1, x + 0.5, y + 0.5) / area};
        if (w[0] < 0 || w[1] < 0 || w[2] < 0) {
            if (!g->smear_triangles) continue;
            /* Mutation: a faulty engine writes outside the primitive. */
            w[0] = 1; w[1] = w[2] = 0;
        }
        double c[4] = {0};
        for (unsigned k = 0; k < 4; k++) for (unsigned i = 0; i < 3; i++) c[k] += w[i] * v[i].color[k];
        uint64_t at = (uint64_t)offset + (uint64_t)y * pitch + x * cpp;
        if (at > UINT32_MAX) { g->raster_errors++; return; }
        uint8_t *pixel = NV_RASTER_DMA(g, dma, (uint32_t)at, cpp);
        if (!pixel) { g->raster_errors++; return; }
        uint32_t packed = cpp == 2 ? (nvgm_unorm(c[0], 31) << 11) | (nvgm_unorm(c[1], 63) << 5) | nvgm_unorm(c[2], 31) :
            (nvgm_unorm(c[3], 255) << 24) | (nvgm_unorm(c[0], 255) << 16) | (nvgm_unorm(c[1], 255) << 8) | nvgm_unorm(c[2], 255);
        memcpy(pixel, &packed, cpp);
        g->fragments++;
    }
}

static void nvgm_emit_vertex(NV_RASTER_GPU *g, struct nvgm_object *o, const double pos[4], const double color[4])
{
    if (o->primitive != 5 || o->nvertices >= 3) { g->raster_errors++; return; }
    unsigned matrix = o->grclass == 0x97 || o->grclass == 0x597 ? NV20_3D_PROJECTION_MATRIX(0) : NV10_3D_PROJECTION_MATRIX(0);
    unsigned trans = o->grclass == 0x97 || o->grclass == 0x597 ? NV20_3D_VIEWPORT_TRANSLATE_X : NV10_3D_VIEWPORT_TRANSLATE_X;
    double p[4] = {0};
    for (unsigned i = 0; i < 4; i++) for (unsigned j = 0; j < 4; j++)
        p[i] += nvgm_float(o->graph[matrix / 4 + 4 * i + j]) * pos[j];
    if (!__builtin_isfinite(p[3]) || p[3] <= 0) { g->raster_errors++; return; }
    struct nvgm_vertex *v = &o->vertices[o->nvertices++];
    v->x = p[0] / p[3] + nvgm_float(o->graph[trans / 4]);
    v->y = p[1] / p[3] + nvgm_float(o->graph[trans / 4 + 1]);
    if (g->chipset < 0x20) { v->x += 2048; v->y += 2048; }
    memcpy(v->color, color, sizeof(v->color));
    if (o->nvertices == 3) { nvgm_triangle(g, o, o->vertices); o->nvertices = 0; }
}

static void nvgm_array_vertex(NV_RASTER_GPU *g, struct nvgm_object *o, uint32_t index)
{
    int kelvin = o->grclass == 0x97 || o->grclass == 0x597;
    double value[2][4] = {{0, 0, 0, 1}, {1, 1, 1, 1}};
    for (unsigned attr = 0; attr < 2; attr++) {
        unsigned a = kelvin && attr == 1 ? 3 : attr;
        unsigned fm = kelvin ? NV20_3D_VTXBUF_FMT(a) : NV10_3D_VTXBUF_FMT(a);
        unsigned om = kelvin ? NV20_3D_VTXBUF_OFFSET(a) : NV10_3D_VTXBUF_OFFSET(a);
        uint32_t fmt = o->graph[fm / 4], off = o->graph[om / 4];
        unsigned fields = (fmt >> 4) & 15, stride = (fmt >> 8) & 255, type = fmt & 15;
        if (!fields) {
            if (!attr) { g->raster_errors++; return; }
            unsigned cm = kelvin ? NV20_3D_VERTEX_COL_4F_R : NV10_3D_VERTEX_COL_4F_R;
            for (unsigned k = 0; k < 4; k++) value[attr][k] = nvgm_float(o->graph[cm / 4 + k]);
            continue;
        }
        if (fields > 4 || (type != 2 && type != 4)) { g->raster_errors++; return; }
        uint64_t at = (uint64_t)(off & 0x0fffffff) + (uint64_t)stride * index;
        uint32_t dma = kelvin ? o->graph[(off & 0x80000000 ? NV20_3D_DMA_VTXBUF1 : NV20_3D_DMA_VTXBUF0) / 4] : o->dma[3];
        if (at > UINT32_MAX) { g->raster_errors++; return; }
        for (unsigned k = 0; k < fields; k++) {
            uint32_t bytes = type == 2 ? 4 : 1, word = 0;
            if (at + k * bytes > UINT32_MAX) { g->raster_errors++; return; }
            uint8_t *p = NV_RASTER_DMA(g, dma, (uint32_t)at + k * bytes, bytes);
            if (!p) { g->raster_errors++; return; }
            memcpy(&word, p, bytes);
            value[attr][k] = type == 2 ? nvgm_float(word) : word / 255.0;
        }
    }
    nvgm_emit_vertex(g, o, value[0], value[1]);
}

static void nvgm_raster_method(NV_RASTER_GPU *g, struct nvgm_object *o, uint32_t method, uint32_t data)
{
    unsigned c = o->grclass;
    if (c == 0x54 || c == 0x55) {
        unsigned first = c == 0x54 ? NV04_TEXTURED_TRIANGLE_DRAWPRIMITIVE(0) : NV04_MULTITEX_TRIANGLE_DRAWPRIMITIVE(0);
        unsigned count = c == 0x54 ? NV04_TEXTURED_TRIANGLE_DRAWPRIMITIVE__LEN : NV04_MULTITEX_TRIANGLE_DRAWPRIMITIVE__LEN;
        unsigned stride = c == 0x54 ? 8 : 10;
        if (method < first || method >= first + count * 4) return;
        for (unsigned tri = 0; tri < (data >> 12 ? 2u : 1u); tri++) {
            struct nvgm_vertex v[3];
            for (unsigned i = 0; i < 3; i++) {
                unsigned index = (data >> (tri * 12 + i * 4)) & 15;
                if (index >= (c == 0x54 ? 16u : 8u)) { g->raster_errors++; return; }
                const uint32_t *word = &o->graph[0x400 / 4 + index * stride];
                v[i].x = nvgm_float(word[0]); v[i].y = nvgm_float(word[1]);
                for (unsigned k = 0; k < 4; k++) v[i].color[k] = ((word[4] >> (k == 3 ? 24 : (2 - k) * 8)) & 255) / 255.0;
            }
            nvgm_triangle(g, o, v);
        }
        return;
    }
    if (c != 0x56 && c != 0x96 && c != 0x99 && c != 0x97 && c != 0x597) return;
    int kelvin = c == 0x97 || c == 0x597;
    unsigned begin = kelvin ? NV20_3D_VERTEX_BEGIN_END : NV10_3D_VTXBUF_BEGIN_END;
    if (method == begin) {
        if (!data && o->nvertices) g->raster_errors++;
        o->primitive = data; o->nvertices = 0;
    } else if (method == (kelvin ? NV20_3D_VTXBUF_BATCH : NV10_3D_VTXBUF_BATCH)) {
        for (unsigned i = 0; i <= data >> 24; i++) nvgm_array_vertex(g, o, (data & 0xffffff) + i);
    } else if (method == (kelvin ? NV20_3D_VTXBUF_ELEMENT_U16 : NV10_3D_VTXBUF_ELEMENT_U16)) {
        nvgm_array_vertex(g, o, data & 0xffff); nvgm_array_vertex(g, o, data >> 16);
    } else if (method == (kelvin ? NV20_3D_VTXBUF_ELEMENT_U32 : NV10_3D_VTXBUF_ELEMENT_U32)) {
        nvgm_array_vertex(g, o, data);
    } else if (method == (kelvin ? NV20_3D_VERTEX_POS_4F_W : NV10_3D_VERTEX_POS_4F_W)) {
        unsigned pm = kelvin ? NV20_3D_VERTEX_POS_4F_X : NV10_3D_VERTEX_POS_4F_X;
        unsigned cm = kelvin ? NV20_3D_VERTEX_COL_4F_R : NV10_3D_VERTEX_COL_4F_R;
        double pos[4], color[4];
        for (unsigned k = 0; k < 4; k++) { pos[k] = nvgm_float(o->graph[pm / 4 + k]); color[k] = nvgm_float(o->graph[cm / 4 + k]); }
        nvgm_emit_vertex(g, o, pos, color);
    }
}
#endif
