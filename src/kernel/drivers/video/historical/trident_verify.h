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
    struct gpuhist_trident_surface depth; /* XP; i1 only for Z-buffered records (16/24-bit) */
    /* i1 only, used by textured records: the display owner's texture heap,
     * pinned like the colour/depth surfaces. offset/bytes are framebuffer
     * byte positions; pitch and cpp are unused. Disjoint from colour/depth. */
    struct gpuhist_trident_surface texture;
    /* i1 only: a second colour target of the same format and pitch as
     * `colour` (the back buffer). bytes == 0: none. A record may draw to
     * either; the destination register must equal one of the two. */
    struct gpuhist_trident_surface back;
};
/* copy is immutable kernel storage, never a live client mapping. Success
 * grants no lease or execution authority. No pointer is retained, and an
 * invalid suffix refuses the ENTIRE stream. Zero pairs is not a submission. */
int gpuhist_trident_verify(const struct gpuhist_trident_binding *,
                          const struct gpuhist_trident_pair *copy, unsigned pairs);
/* Length in pairs of the single command record that starts at copy[0]
 * (i1: variable, state plus one triangle; XP: fixed 23), or a negative errno
 * when that record is invalid or extends past `left`. The executor walks a
 * verified stream with it, so the verifier and executor cannot disagree on
 * record boundaries. Same checks as gpuhist_trident_verify for that record. */
int gpuhist_trident_record_pairs(const struct gpuhist_trident_binding *,
                                 const struct gpuhist_trident_pair *copy, unsigned left);
#endif
