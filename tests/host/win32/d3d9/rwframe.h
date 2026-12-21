/* SPDX-License-Identifier: MIT
 * Counters at the Wine, GL and SuperSavage boundaries of --rwframe. */
#ifndef RWFRAME_H
#define RWFRAME_H
struct rw_metrics {
    unsigned loads, samplers, tables, allocations;
    unsigned packets, textured, begin, elements, exchanges, queued, uploaded, triangles;
    unsigned desc, control, blend, diffuse, display_queries;
    unsigned pressure_start, draws_per_texture;
    unsigned ms, lru, mru, nonalloc, parameters, used, largest;
    unsigned enabled, disabled;
};
extern struct rw_metrics rw;
extern int d3d_rwframe;
extern void rw_measure(struct rw_metrics *) __attribute__((weak));
extern unsigned rw_base_level(void) __attribute__((weak));
extern const unsigned char *rw_local_texture(unsigned bytes) __attribute__((weak));
#endif
