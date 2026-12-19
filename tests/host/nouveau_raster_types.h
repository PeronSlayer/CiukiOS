/* SPDX-License-Identifier: MIT
 * Per-object state shared by the DRM stand-in and the PFIFO/PGRAPH model.
 * No driver implementation or expected pixels live here. */
#ifndef NOUVEAU_RASTER_TYPES_H
#define NOUVEAU_RASTER_TYPES_H
struct nvgm_vertex { double x, y, color[4]; };
struct nvgm_object {
    uint32_t inst, grclass;
    uint32_t dma[8];
    uint32_t m[16];
    uint32_t graph[0x2000 / 4];
    struct nvgm_vertex vertices[3];
    unsigned primitive, nvertices;
    double ddx_quad[4][4]; /* screen x/y, raw rectangle s/t */
    unsigned ddx_vertices, ddx_primitive;
    int live;
};
#endif
