/* SPDX-License-Identifier: MIT
 * Private D5 command-copy verifier. No public ABI, mappings or hardware I/O.
 * Target/surface records MUST come from the authenticated display owner,
 * pinned under its reservation for verification AND execution. Client SAREA
 * and packet state are never authority for these records. */
#ifndef CIUKI_HISTORICAL_TRIDENT_VERIFY_H
#define CIUKI_HISTORICAL_TRIDENT_VERIFY_H
#include <stdint.h>

#define GPUHIST_TRIDENT_MAX_PAIRS 4096u
struct gpuhist_trident_pair {
    uint32_t reg;
    uint32_t value;
    uint32_t width;
};
struct gpuhist_trident_surface {
    unsigned owner;
    unsigned generation;
    unsigned offset;
    unsigned bytes;
    unsigned pitch; /* bytes, not the client's pixel-pitch units */
    unsigned cpp;
};
struct gpuhist_trident_binding {
    unsigned owner;
    unsigned generation;
    unsigned device;
    unsigned width;
    unsigned height;
    unsigned framebuffer_bytes;
    unsigned x1;
    unsigned y1;
    unsigned x2;
    unsigned y2;
    struct gpuhist_trident_surface colour;
    struct gpuhist_trident_surface depth; /* XP only; i1 never accesses it */
};
/* copy is immutable kernel storage, never a live client mapping. Success
 * grants no lease or execution authority. No pointer is retained, and an
 * invalid suffix refuses the ENTIRE stream. Zero pairs is not a submission. */
int gpuhist_trident_verify(const struct gpuhist_trident_binding *,
                          const struct gpuhist_trident_pair *copy, unsigned pairs);
#endif
