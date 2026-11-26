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
int gpuhist_s3v_triangle(unsigned width, unsigned height,
                         const struct gpuhist_vertex vertices[3],
                         uint32_t *words, unsigned capacity);
/* The ordinary upstream triangle callback is empty. This reports the actual
 * number of writes from that callback; the test must not accept a debug or
 * quad primitive as evidence that it renders application triangles. */
int gpuhist_trident_triangle(struct gpuhist_pair *pairs, unsigned capacity);
/* Explicitly the upstream hardcoded DrawTriangle experiment, not GL input. */
int gpuhist_trident_debug_triangle(struct gpuhist_pair *pairs, unsigned capacity);
int gpuhist_trident_byte_transport(struct gpuhist_pair *pairs, unsigned capacity);
#endif
