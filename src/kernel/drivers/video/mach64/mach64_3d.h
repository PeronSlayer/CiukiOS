/* Private Mach64 (Rage Pro / LT Pro / Mobility) 3D backend, f7-27.
 * Register programming: docs/design/f7-family-ati-mach64.md (pinned sources).
 * No client ever sees a VRAM address or a register. GPL-2.0-only. */
#ifndef CIUKI_MACH64_3D_H
#define CIUKI_MACH64_3D_H
#include "../render3d.h"
#include "../render3d_qualify.h"
#include "engine.h"
struct vfs;
#define MACH64_3D_FEATURES (R3D_FEATURES | R3D_TEXTURE1)
#define MACH64_3D_TEXTURE_MIN (256u * 1024u)
/* Q2 scratch: one 256-square and one 128-square level plus their guards. */
#define MACH64_3D_FULL_TEXTURES (256u * 256u * 4u + 128u * 128u * 4u + 4u * 4096u)
#define MACH64_3D_MAX_TEXTURE 1024u      /* mach64_context.c:195-206, log2 10 */
#define MACH64_3D_QUALIFIED_TEXTURE 256u /* largest size the Q3 phases sample */
#define MACH64_3D_TRIANGLE_WRITES 31u
#define MACH64_3D_STATE_WRITES 32u
#define MACH64_3D_BATCH_WRITES (256u * MACH64_3D_TRIANGLE_WRITES)
#define MACH64_3D_SAVED 17u
#define MACH64_3D_PHASES 12u
#define MACH64_3D_QUALIFY_US (30u * 1000000u)
_Static_assert(MACH64_3D_BATCH_WRITES+MACH64_3D_STATE_WRITES<=M64_3D_WRITE_LIMIT,
    "Mach64 staging must fit the bounded transport");
/* Offsets are absolute VRAM bytes inside the claimed heap. */
struct mach64_3d_memory {
    void *ctx;
    uint32_t (*read)(void *, uint32_t, unsigned);
    void (*write)(void *, uint32_t, uint32_t, unsigned);
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
};
struct mach64_3d_saved {
    uint32_t value[MACH64_3D_SAVED];
    uint32_t texture[11];
    unsigned level;
    bool valid;
};
/* fx-trust-hw, owner decision 2026-11-10 (AGENTS.md "Driver method"): the
 * comparisons with the scalar model (full-size reference pixels, the
 * precision/alpha/blend phases) and the envelopes they qualified (1/4-pixel
 * grid, 1/w range, D16 plane span) gate features only when set (host tests);
 * diagnostics otherwise. */
extern bool mach64_3d_precision_gate;
struct mach64_3d_device {
    struct render3d_qualification *qualification;
    struct m64_engine *engine;
    struct mach64_3d_memory memory;
    struct render3d_extent heap;
    uint32_t generation, texture_bytes, mode_width, mode_height;
    /* fx-m64true round 2: the geometry Q2 qualified (the envelope of every
     * hardware surface), the scanout's own size when its buffers fit the
     * heap, else the largest smaller geometry that fits (mach64_3d_fit);
     * 0 means the scanout size. mode_width/height stay the scanout's. */
    uint32_t qualify_width, qualify_height;
    bool qualified, probing, locked, lost, minimum_qualified;
    bool fullsize_qualified, fullsize_testing;
    bool perspective_qualified, alpha_qualified, blend_qualified;
    uint32_t sample_delta_q16, filter_fraction_bits, precision_samples;
    uint32_t measured_filter_levels[2], precision_phase;
    int32_t precision_error, alpha_error, blend_error;
    uint32_t selfchecks;
    int32_t selfcheck_error;
    uint32_t sample_count, reference_checksum, hardware_checksum;
    uint32_t max_channel_error, max_depth_error, coverage_mismatches;
    /* fx-trust-hw: reference differences seen with the gate off (diagnostics). */
    uint32_t oracle_mismatches;
    uint64_t fullsize_us, qualification_started;
    uint64_t packets, triangles, copies, clears;
    uint32_t failed_phase, failed_register, expected, actual, guard_offset;
    struct m64_budget budget;
    struct mach64_3d_saved saved;
    uint32_t written_textures; /* TEX_n_OFF bitmask written in this window */
    struct m64_write writes[MACH64_3D_BATCH_WRITES + MACH64_3D_STATE_WRITES];
    struct render3d_service *consumer;
    void (*lost_notify)(void *);
    int (*reserve)(void *);
    void (*unreserve)(void *);
    /* fx-3dquar (render3d_contained): MACH64_3D_DIRTY_STATE once a job wrote
     * an engine register (render3d_writes moved) until restore_state
     * verified the saved set after an idle proof. refused: a contained
     * qualification failure (3D off for this boot, 2D and claim kept);
     * contained: the last loss or refusal left the engine idle and restored. */
    uint32_t dirty;
    bool refused, contained;
    /* guard_offset also carries a coverage-mismatch pixel index; this is
     * set only when a guard word was found overwritten. */
    bool guard_overrun;
    /* The job's read-only preflight found the engine busy, its FIFO in
     * error or its registers unreadable: no idle proof, never contained. */
    bool unproved;
};
#define MACH64_3D_DIRTY_STATE 1u
/* Pure encoders, host-tested against the independent register decoder. */
uint32_t mach64_3d_fixed_ieee(uint32_t, unsigned);
uint32_t mach64_3d_ratio_ieee(uint64_t, uint64_t);
bool mach64_3d_on_grid(const struct render3d_vertex *);
int mach64_3d_triangle(const struct render3d_request *, unsigned, bool,
                       struct m64_write [MACH64_3D_TRIANGLE_WRITES], unsigned *);
uint32_t mach64_3d_pitch(const struct render3d_resource *);
uint32_t mach64_3d_padded_bytes(const struct render3d_resource *);
int mach64_3d_mode_heap(const struct m64_engine *, const struct fb_device *,
                        struct render3d_extent *, uint32_t *minimum, uint32_t *full);
/* fx-m64true round 2: the Q2 budget of one geometry (two ARGB8888 colour
 * surfaces, D16 and the Q2 textures, each with its guards), and the largest
 * geometry, the scanout's first and then the classic full-screen sizes no
 * larger than it, whose budget fits the bytes free (0, or -ENOMEM). */
uint32_t mach64_3d_full_bytes(uint32_t width, uint32_t height);
int mach64_3d_fit(uint32_t width, uint32_t height, uint32_t bytes,
                  uint32_t *fit_width, uint32_t *fit_height, uint32_t *full);
const struct render3d_backend *mach64_3d_backend(void);
/* Boot qualification Q1 (minimum) and Q2/Q3 (mode size and precision).
 * Entered only after claims, mapping and a fresh durable marker. */
int mach64_3d_probe(struct mach64_3d_device *);
int mach64_3d_fullsize_probe(struct mach64_3d_device *, struct render3d_service *);
void mach64_3d_bind_vfs(struct vfs *);
void mach64_3d_boot_diagnostic(struct m64_engine *, const struct fb_device *);
int mach64_3d_owner_stop(struct m64_engine *);
/* fx-q3exit round 2: after the 2D stop's idle proof (driver.c op_stop). */
void mach64_3d_owner_retire(struct m64_engine *);
int mach64_3d_owner_attach(struct render3d_service *, const struct render3d_host *, uint32_t);
#endif
