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
    /* fx-tridentxp round 3 (production client, trident_gl.c): the XP engine's command-DMA words go to `words`
     * (built by trident_xp.c); NULL keeps the recovered 23-pair MMIO record of the host probes. `flush`, when
     * set, sends what is staged (pairs or words) and empties the sink before a record that does not fit. */
    uint32_t *words;
    unsigned word_count;
    unsigned word_capacity;
    int (*flush)(struct gpuhist_trident_capture *);
    unsigned dropped;   /* upstream register writes a production sink dropped (not the verified grammar) */
    /* fx-tridentxp round 4: submissions sent by `flush`: state a record relies on (the XP polygon-stipple table)
     * is loaded again in every submission that uses it, since another client may run in between. */
    unsigned flushes;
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
