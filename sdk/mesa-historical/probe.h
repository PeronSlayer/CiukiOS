/* SPDX-License-Identifier: MIT
 * Private host recovery probes, not a public SDK or device submission ABI.
 * They exercise upstream primitive emitters; they do not open hardware. */
#ifndef CIUKI_GPUHIST_PROBE_H
#define CIUKI_GPUHIST_PROBE_H
#include <stdint.h>
struct gpuhist_vertex {
    float x;
    float y;
    uint32_t argb;
};
struct gpuhist_pair {
    uint32_t reg;
    uint32_t value;
    uint32_t width;
};
struct gpuhist_trident_capture {
    struct gpuhist_pair *pairs;
    unsigned count;
    unsigned capacity;
    int error;
};
int gpuhist_s3v_triangle(unsigned width, unsigned height,
                         const struct gpuhist_vertex vertices[3],
                         uint32_t *words, unsigned capacity);
/* Call the application slot with no GL context: it must refuse without
 * output. A debug/quad draw is never application triangle evidence. */
int gpuhist_trident_triangle(struct gpuhist_pair *pairs, unsigned capacity);
/* Explicitly the upstream hardcoded DrawTriangle experiment, not GL input. */
int gpuhist_trident_debug_triangle(struct gpuhist_pair *pairs, unsigned capacity);
int gpuhist_trident_byte_transport(struct gpuhist_pair *pairs, unsigned capacity);
#endif
