/* Private SiS 300 MMIO backend; GPL-2.0-only. No client addresses. */
#ifndef CIUKI_SIS3D_H
#define CIUKI_SIS3D_H
#include "sis.h"
#include "../render3d.h"
#include "../render3d_qualify.h"
/* The pre-stencil family subset; do not inherit future common features. */
#define SIS3D_FEATURES (R3D_FEATURES | R3D_TEXTURE1)
#define SIS3D_TEXTURE_MIN (256u * 1024u)
#define SIS3D_WAIT_US 20000u
#define SIS3D_READ_LIMIT 100000u
#define SIS3D_QUALIFY_US (30u * 1000000u)
struct sis3d_memory {
    void *ctx;
    uint32_t (*read)(void *, uint32_t, unsigned);
    void (*write)(void *, uint32_t, uint32_t, unsigned);
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
};
/* fx-trust-hw, owner decision 2026-11-10 (AGENTS.md "Driver method"): the
 * comparisons with the scalar model (full-size reference pixels, precision
 * probe) and the envelopes they qualified (1/16-pixel grid, 1/w range, mip
 * gradient) gate features only when set (host tests); diagnostics otherwise. */
extern bool sis3d_precision_gate;
struct sis3d_device {
    struct render3d_qualification *qualification;
    struct sis_engine *engine;
    struct sis3d_memory memory;
    /* fx-gpuhist round 26 (lead decision 2), optional (a separate member: struct sis3d_memory is initialized positionally):
     * the owner's CPU mapping of the claimed linear VRAM (the one memory.read/write go through), `bytes` at card
     * offset `offset`, or NULL outside the claimed range. Valid inside memory.enter/leave. Absent: a 16-bit frame of
     * the other layout than the desktop's is refused (-EOPNOTSUPP). */
    const volatile void *(*view)(void *, uint32_t offset, uint32_t bytes);
    struct render3d_extent heap;
    uint32_t generation, texture_bytes, mode_width, mode_height;
    bool qualified, probing, locked, lost;
    bool minimum_passed, fullsize_qualified, fullsize_testing, perspective_qualified;
    uint64_t packets, triangles, copies, slice_started;
    uint32_t failed_phase, expected, actual, guard_offset;
    uint32_t sample_delta_q16, filter_fraction_bits, precision_samples;
    uint32_t measured_filter_levels[2], precision_phase;
    int32_t precision_error;
    uint32_t sample_count, reference_checksum, hardware_checksum;
    uint32_t max_channel_error, max_depth_error;
    /* fx-trust-hw: reference differences seen with the gate off (diagnostics). */
    uint32_t oracle_mismatches;
    uint64_t fullsize_us;
    uint64_t qualification_started;
    struct render3d_service *consumer;
    void (*lost_notify)(void *);
    int (*reserve)(void *);
    void (*unreserve)(void *);
    /* fx-3dquar (render3d_contained): SIS3D_DIRTY_STATE from the SR1E
     * module write until restore_state verified every saved 3D/2D register
     * and SR1E read back its saved value after a fresh all-engine idle.
     * unproved: the job found no idle proof or an unreadable SR1E before
     * any write. refused: a contained qualification failure (3D off for
     * this boot, 2D and claims kept); contained: the last loss or refusal
     * left the engine idle and restored. */
    uint32_t dirty;
    bool refused, contained, unproved;
};
#define SIS3D_DIRTY_STATE 1u
struct sis3d_level { uint32_t offset, pitch, width, height; };
const struct render3d_backend *sis3d_backend(void);
int sis3d_mip_layout(const struct render3d_resource *, unsigned, struct sis3d_level *);
uint32_t sis3d_texture_bytes(const struct render3d_resource *);
uint32_t sis3d_fixed_ieee(uint32_t, unsigned);
/* A bounded register group, not a hardware command buffer or client ABI. */
struct sis3d_write { uint32_t reg, value; unsigned width; };
int sis3d_triangle(const struct render3d_request *, unsigned, struct sis3d_write [27]);
int sis3d_mode_heap(const struct sis_engine *, const struct fb_device *, uint32_t,
                    struct render3d_extent *, uint32_t *);
int sis3d_probe(struct sis3d_device *);
int sis3d_fullsize_probe(struct sis3d_device *, struct render3d_service *);
void sis3d_bind_vfs(struct vfs *);
void sis3d_boot_diagnostic(struct sis_engine *, const struct fb_device *);
int sis3d_owner_stop(struct sis_engine *);
int sis3d_owner_attach(struct render3d_service *, const struct render3d_host *, uint32_t);
#endif
