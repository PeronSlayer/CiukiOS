/* Source-backed S3d candidate. Private kernel interface; GPL-2.0-only. */
#ifndef CIUKI_VIRGE3D_H
#define CIUKI_VIRGE3D_H
#include "../render3d.h"
#define V3D_PAGE 4096u
#define V3D_WORDS 39u
#define V3D_LIMIT 0x400000u
/* S3 ViRGE August 1996, section 19.4, pp.19-24--54. */
#define V3D_CMD 0xb500u
#define V3D_NOP 0xf8000000u
#define V3D_MARKER "3d-s3virge"
struct virge3d_word { uint32_t reg, value; };
struct virge3d_io {
    void *ctx;
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    int (*read_memory)(void *, uint32_t, void *, uint32_t);
    int (*write_memory)(void *, uint32_t, const void *, uint32_t);
    uint64_t (*now)(void *);
    int (*enter)(void *);
    void (*leave)(void *);
    void (*quarantine)(void *);
};
/* fx-trust-hw, owner decision 2026-11-10 (AGENTS.md "Driver method"): the
 * Q2 (mode size) and Q3 (state sweep) comparisons with the scalar model gate
 * features only when set (host tests); diagnostics otherwise. Q1, the
 * engine's own copy, the 2D check and the hang/guard faults always decide. */
extern bool virge3d_precision_gate;
struct virge3d_device {
    struct virge3d_io io;
    struct render3d_extent heap;
    uint32_t generation, device, mode_width, mode_height;
    bool qualified, fullsize_qualified, precision_qualified, lost, locked;
    uint64_t packets, triangles, copies;
    uint32_t failed_reg, expected, actual, guard_offset;
    uint32_t failed_phase;
    /* fx-trust-hw: reference differences seen with the gate off (diagnostics). */
    uint32_t oracle_mismatches;
    /* fx-3dquar (render3d_contained): VIRGE3D_DIRTY_STATE from the first 3D
     * register write until the saved values were rewritten and read back
     * equal on an idle engine. unproved: the job saw no idle proof or an
     * unreadable register. probing: inside virge3d_probe. refused: a
     * contained qualification failure; charged: io.quarantine was called
     * (the 2D owner was charged); contained: the last decision. */
    uint32_t dirty;
    bool probing, refused, contained, unproved, charged;
};
#define VIRGE3D_DIRTY_STATE 1u
/* The containment decision; charge=true for a failed 2D check. */
void virge3d_fault(struct virge3d_device *, bool charge);
/* Owner-only prerequisites. claim_valid must validate the active registry
 * claim and generation, marker_begin must persist a fresh 3d-s3virge marker,
 * and check_2d must test the same owner's real 2D path after restoration.
 * None of these proofs may be synthesized by a client or a family ID. */
struct virge3d_probe_host {
    struct render3d_host host;
    bool (*claim_valid)(void *, struct render3d_extent, uint32_t);
    int (*marker_begin)(void *, const char *, uint16_t, uint16_t);
    int (*marker_end)(void *, const char *, uint16_t, uint16_t);
    int (*check_2d)(void *);
    bool rgb565_attachment;
    uint32_t budget_us;
};
int virge3d_probe(struct virge3d_device *, const struct virge3d_probe_host *);
struct s3_device;
void virge3d_owner_record(struct s3_device *);
uint32_t virge3d_rgb565(uint32_t);
int virge3d_encode(const struct render3d_request *, struct render3d_resource *const [R3D_REFS],
                   struct virge3d_word [V3D_WORDS], unsigned *);
const struct render3d_backend *virge3d_backend(void);
#endif
