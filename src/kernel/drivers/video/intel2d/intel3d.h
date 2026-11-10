/* Contained gen2 command backend; production ownership is a separate gate.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_INTEL3D_PRIVATE_H
#define CIUKI_INTEL3D_PRIVATE_H
#include "../render3d.h"
#include "../render3d_qualify.h"

#define INTEL3D_WORDS 128u
#define INTEL3D_SAVED_WORDS 256u
#define INTEL3D_LIMIT 64u
#define INTEL3D_TEXTURE_BYTES (256u * 1024u)
#define INTEL3D_WAIT_US 50000u

/* All offsets are GPU aperture offsets inside a separately claimed heap.
 * The owner must provide pinned backing, presenter/engine serialization,
 * generation checks and bounded callbacks. No callback may allocate or log.
 * submit completes publication, gen2 flush, breadcrumb AND engine idle;
 * idle proves CPU access safe. Neither success is inferred from ring empty.
 * Snapshot owners use save/restore. A sole 3D writer may instead install a
 * permanent shadow baseline (D-F2); failed idle still forbids submission.
 * No production owner supplies these hooks until the design gates close. */
struct intel3d_io {
    void *ctx;
    bool (*owns)(void *, uint32_t, struct render3d_extent);
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
    uint64_t (*now)(void *);
    int (*idle)(void *, uint64_t);
    int (*save)(void *, uint32_t *, unsigned, uint64_t);
    int (*restore)(void *, const uint32_t *, unsigned, uint64_t);
    int (*read)(void *, uint32_t, void *, unsigned);
    int (*write)(void *, uint32_t, const void *, unsigned);
    int (*submit)(void *, const uint32_t *, unsigned, uint64_t);
    void (*quarantine)(void *);
    /* Real 2D FILL/COPY/readback/restore test, not an idle-only check.
     * Required after every probe window, including a restored failure. */
    int (*selfcheck2d)(void *, uint64_t);
    void (*yield)(void *); /* reference work only, outside presenter */
};
struct intel3d_packet {
    unsigned count;
    uint32_t words[INTEL3D_WORDS];
};
struct intel3d_device {
    struct render3d_qualification *qualification;
    struct intel3d_io io;
    struct render3d_extent heap;
    uint32_t generation;
    uint16_t pci_device;
    bool qualified, probing, locked, lost;
    bool fullsize_qualified, precision_qualified;
    uint32_t mode_width, mode_height, texture_bytes;
    uint64_t packets, triangles, transfers;
    /* The baseline references permanent owner resources, never client ones.
     * The owner is the only 3D writer; the 2D path must not touch 3D state. */
    bool shadow_baseline, baseline_valid, fullsize_testing, precision_testing;
    struct intel3d_packet baseline;
    /* fx-3dquar (render3d_contained): INTEL3D_DIRTY_STATE from the first
     * submitted packet until the baseline (or saved state) was resubmitted
     * and the engine proved idle again. unproved: the last idle proof or
     * 2D self-check failed. guard_overrun: a guard word was overwritten.
     * refused: a contained qualification failure (3D off for this boot, 2D
     * kept); contained: the last loss or refusal was contained. */
    uint32_t dirty;
    bool refused, contained, unproved, guard_overrun;
};
#define INTEL3D_DIRTY_STATE 1u
/* The containment decision; charge=true for a failed idle proof or 2D
 * self-check after a job, which is never contained (even after a refusal). */
void intel3d_fault(struct intel3d_device *, bool charge);
enum intel3d_probe_phase { INTEL3D_MINIMUM, INTEL3D_FULLSIZE, INTEL3D_PRECISION };
/* fx-trust-hw, owner decision 2026-11-10 (AGENTS.md "Driver method"): the
 * full-size and precision comparisons with the scalar model, and the D16
 * plane-span envelope the oracle needed, gate features only when set (host
 * tests); diagnostics otherwise. With it clear a precision phase whose scenes
 * drew, restored and passed the 2D self-check admits texturing (Windows 98 /
 * Mesa i915 model: the sampler is trusted). The minimum still decides. */
extern bool intel3d_precision_gate;
/* All storage is allocated by the owner before presenter entry. hw and scalar
 * have disjoint canonical shadows of identical shapes. The request is large:
 * keep it off the kernel stack. One step runs one comparison outside/inside
 * presenter ownership and performs the 2D self-check before returning. */
struct intel3d_probe {
    enum intel3d_probe_phase phase;
    unsigned next, cases, samples, color_error, depth_error;
    unsigned failed_case, failed_resource, failed_pixel;
    uint32_t expected, actual;
    int error;
    /* fx-trust-hw: reference differences seen with the gate off (diagnostics). */
    unsigned oracle_mismatches;
    bool active;
    struct render3d_request *request;
    struct render3d_resource *hw[R3D_REFS], *scalar[R3D_REFS];
};
/* Pure helpers; no callback, write or application-visible capability. */
uint32_t intel3d_fixed_ieee(int32_t, unsigned);
int intel3d_layout(struct render3d_resource *);
uint32_t intel3d_mip_row(const struct render3d_resource *, unsigned);
int intel3d_validate(const struct intel3d_device *, const struct render3d_request *,
                     struct render3d_resource *const [R3D_REFS]);
int intel3d_encode(const struct intel3d_device *, const struct render3d_request *,
                   struct render3d_resource *const [R3D_REFS], unsigned,
                   struct intel3d_packet *);
const struct render3d_backend *intel3d_backend(void);
/* Pure baseline construction. Both textures and depth are required so every
 * address/state touched by the encoder is returned to owner-owned storage. */
int intel3d_baseline(struct intel3d_device *, const struct render3d_request *,
                     struct render3d_resource *const [R3D_REFS]);
int intel3d_probe_begin(struct intel3d_device *, struct intel3d_probe *);
/* 0 = another budgeted window, 1 = completed, negative = refusal/fault.
 * Under intel3d_precision_gate precision is diagnostic only (no measured
 * silicon envelope); without it a clean precision phase admits texturing. */
int intel3d_probe_step(struct intel3d_device *, struct intel3d_probe *);
uint32_t intel3d_heap_bytes(unsigned width,unsigned height);
/* Shared-owner glue. Allocation/claims remain in driver.c. */
struct intel_engine;
struct vfs;
int intel2d_3d_link(struct intel_engine **,void **,struct render3d_extent *,uint32_t *);
bool intel2d_3d_live(uint32_t,struct render3d_extent);
int intel2d_3d_memory(bool,uint32_t,void *,unsigned);
int intel2d_3d_submit(const uint32_t *,unsigned,uint64_t);
void intel3d_bind_vfs(struct vfs *);
void intel3d_boot_diagnostic(void);
int intel3d_owner_stop(void);
int intel3d_owner_attach(struct render3d_service *,const struct render3d_host *,uint32_t);
void intel3d_owner_detach(struct render3d_service *,void *);
#endif
