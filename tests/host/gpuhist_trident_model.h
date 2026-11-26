/* SPDX-License-Identifier: MIT
 * Independent host model of decoded colour vertices. No Mesa rasterizer.
 * VIA VT8601A pp.115-118: XY geometry, Gouraud ARGB interpolation. The XP
 * source uses the same IEEE vertex quantities through different ports.
 * Interior samples only: this is not an exact silicon edge-rule claim.
 */
#ifndef GPUHIST_TRIDENT_MODEL_H
#define GPUHIST_TRIDENT_MODEL_H
#include <math.h>
#include <stdint.h>
struct gpuhist_trident_model_vertex {
    float x;
    float y;
    uint32_t colour;
};
static double gpuhist_trident_edge(const struct gpuhist_trident_model_vertex *a,
    const struct gpuhist_trident_model_vertex *b, double x, double y)
{
    return (b->x - (double)a->x) * (y - a->y) -
           (b->y - (double)a->y) * (x - a->x);
}
static unsigned gpuhist_trident_raster(
    const struct gpuhist_trident_model_vertex v[3], uint32_t out[32][32])
{
    unsigned pixels = 0;
    double area = gpuhist_trident_edge(&v[0], &v[1], v[2].x, v[2].y);
    if (!area) return 0;
    for (unsigned y = 0; y < 32; ++y) for (unsigned x = 0; x < 32; ++x) {
        double weights[3] = {
            gpuhist_trident_edge(&v[1], &v[2], x + .5, y + .5) / area,
            gpuhist_trident_edge(&v[2], &v[0], x + .5, y + .5) / area,
            gpuhist_trident_edge(&v[0], &v[1], x + .5, y + .5) / area
        };
        if (weights[0] <= 0 || weights[1] <= 0 || weights[2] <= 0) continue;
        uint32_t colour = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            double channel = 0;
            for (unsigned i = 0; i < 3; ++i)
                channel += weights[i] * ((v[i].colour >> shift) & 255u);
            if (channel < 0) channel = 0;
            if (channel > 255) channel = 255;
            colour |= (uint32_t)floor(channel + .5) << shift;
        }
        out[y][x] = colour;
        ++pixels;
    }
    return pixels;
}
#endif
