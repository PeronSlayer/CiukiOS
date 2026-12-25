/* SPDX-License-Identifier: MIT
 * Private D5 command-copy verifier. No public ABI, mappings or hardware I/O.
 * Target/surface records MUST come from the authenticated display owner,
 * pinned under its reservation for verification AND execution. Client SAREA
 * and packet state are never authority for these records. */
#ifndef CIUKI_HISTORICAL_TRIDENT_VERIFY_H
#define CIUKI_HISTORICAL_TRIDENT_VERIFY_H
#include <stdint.h>
#include "dri_clip.h"

#define GPUHIST_TRIDENT_MAX_PAIRS 4096u
/* fx-tridentxp round 4: vertices of one Blade strip/fan record (= GPUHIST_TRIDENT_STRIP_MAX of the builder) */
#define GPUHIST_TRIDENT_STRIP_MAX_VERTICES 256u

/* The Trident Blade engine: the GEbase 0x2100 3D register set that the VIA
 * VT8601A rev.1.82 documents for the CyberBlade i1 and that Trident's own
 * Windows 2000 Blade 3D OpenGL ICD drives (docs/design/
 * trident-blade-3d-commands.md): Blade3D 9880, CyberBlade i7 8400/8420,
 * CyberBlade i1 8500/8520, CyberBlade Ai1 8600/8620. The XP engine
 * (9910/8820) has a different grammar. */
static inline int gpuhist_trident_blade_engine(unsigned device)
{
    return device == 0x9880 || device == 0x8400 || device == 0x8420 || device == 0x8500 ||
           device == 0x8520 || device == 0x8600 || device == 0x8620;
}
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
    /* Round 19 (decision 1): the window clip authority of a windowed client (dri_clip.h). Inactive: the
     * binding's x1..y2 is the one clip every operation programs, exactly as before. Active, with the colour
     * surface being the screen plane (offset 0): an i1 operation's clip registers (0x2154/0x2158, absolute
     * screen pixels, inclusive corners) may select any rectangle inside ONE of the desktop's boxes. The XP
     * grammar has no clip registers and refuses a windowed screen-plane client (fx-tridentxp). A client's own
     * back buffer (offset != 0) is not affected: the kernel's copy into the boxes is its swap. */
    struct gpuhist_clip_set clip;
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
