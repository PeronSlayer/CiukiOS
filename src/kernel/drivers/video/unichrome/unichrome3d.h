/* Owner-private VIA PCI backend; no public ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_UNICHROME3D_H
#define CIUKI_UNICHROME3D_H
#include "../render3d.h"
#include "engine.h"

#define UC3D_LEVELS 10u
#define UC3D_MAX_TEXTURE 512u
#define UC3D_MAX_WORDS 15000u /* Linux v6.1 VIA_PCI_BUF_SIZE / 4 */
#define UC3D_TEXTURE_MIN (256u * 1024u)
#define UC3D_UMA_MAX (64u * 1024u * 1024u) /* existing northbridge decoder */
#define UC3D_HEADER2 0xf210f110u
#define UC3D_NOTEX 0x00010000u
#define UC3D_TEX0 0x00020000u
#define UC3D_TEX1 0x01020000u
#define UC3D_TEXGENERAL 0xfe020000u
#define UC3D_ZTEST 0x2000u
#define UC3D_ZWRITE 0x1000u
#define UC3D_ALPHAWRITE 0x400u
#define UC3D_TEXTURE 0xe0u /* texture mapping, cache and perspective */
/* Implemented subset: no stencil or D24/S8 (the later shared flags). */
#define UC3D_FEATURES (R3D_FEATURES | R3D_TEXTURE1)
/* Background qualification budgets (contract B.1, f7-13 model). */
#define UC3D_PROBE_TOTAL_US 5000000u
#define UC3D_PROBE_PHASE_US 1500000u
#define UC3D_PROBE_MARKER_US 1000000u
/* Cached-evidence Q1 recheck in a later mode generation (f7-15 model). */
#define UC3D_REVALIDATE_US 250000u
#define UC3D_MODE_READY_US 2000000u
/* Q2 lease/desktop target sizes evaluated once per layout, current first. */
#define UC3D_TARGETS 4u
/* Runtime budgets derived from Q2's measured fill and transfer rates:
 * one admitted job spends at most UC3D_JOB_US of engine time on draws at
 * the slowest measured Q2 rate; deadlines add a x4 margin and the clears
 * and copy, within [UC_WAIT_US, UC3D_WAIT_MAX_US]. A chip too slow for
 * UC3D_WORK_MIN pixels inside that cap refuses Q4 cleanly. */
#define UC3D_JOB_US 16000u
#define UC3D_MARGIN 4u
#define UC3D_WORK_MIN 4096u
#define UC3D_WAIT_MAX_US 250000u
#define UC3D_TRANSFER_SLACK_US 20000u
#define UC3D_TRANSFER_MAX_US 2000000u
enum uc3d_chip { UC3D_UNKNOWN, UC3D_CLE266, UC3D_KM400, UC3D_K8M800, UC3D_PM800 };
struct uc3d_surface {
    uint32_t first, bytes, width, height, pitch;
};
struct uc3d_level {
    uint32_t first, pitch, width, height;
};
struct uc3d_texture {
    uint32_t first, bytes, width, height, levels;
    struct uc3d_level level[UC3D_LEVELS];
};
/* Trusted owner bindings; payload extents exclude their guard pages. A heap
 * is an already claimed region, not an address supplied by a client. */
struct uc3d_bindings {
    struct render3d_extent heap;
    struct uc3d_surface color, depth;
    struct uc3d_texture texture[2];
};
struct uc3d_verified {
    uint32_t words, groups, triangles, texture_units;
};
enum uc3d_chip uc3d_chip_class(uint16_t, uint16_t);
bool uc3d_framebuffer_format(const struct fb_device *);
uint32_t uc3d_fixed_ieee(uint32_t, unsigned);
int uc3d_surface_layout(uint32_t, uint32_t, uint32_t, bool, struct uc3d_surface *);
int uc3d_texture_layout(uint32_t, uint32_t, uint32_t, uint32_t, struct uc3d_texture *);
/* Largest free page-aligned run in measured VRAM. The caller supplies ALL
 * scanout/lease/cursor/firmware/MMIO reservations and claims the result. */
int uc3d_heap_candidate(uint32_t, uint32_t, const struct render3d_extent *, unsigned,
                       uint32_t, struct render3d_extent *);
int uc3d_verify(const uint32_t *, size_t, const struct uc3d_bindings *, struct uc3d_verified *);
/* Pure address/vertex fixtures, not a full fixed-function state encoder.
 * Output is unchanged on failure; success returns the number of words.
 * Target compare is the hardware ordinal (NEVER=0, LT=1, ..., ALWAYS=7),
 * not the public render3d_compare enum. */
int uc3d_target_packet(const struct uc3d_bindings *, unsigned, unsigned, uint32_t *, size_t);
int uc3d_texture_packet(const struct uc3d_texture *, unsigned, uint32_t *, size_t);
int uc3d_triangle_packet(const struct render3d_vertex [3], unsigned,
                         const int32_t [3][2], uint32_t *, size_t);
/* State image has no addresses. Only these finite, audited encodings pass
 * the verifier. Textures in canonical RAM are expanded to local ARGB8888. */
int uc3d_state_packet(const struct render3d_state *, unsigned, uint32_t *, size_t);
bool uc3d_state_word(unsigned, uint32_t);
bool uc3d_sampler_word(unsigned, unsigned, uint32_t);
#define UC3D_COMMAND_WORDS 10000u
struct uc3d_memory {
    void *ctx;
    uint32_t (*read)(void *, uint32_t, unsigned);
    void (*write)(void *, uint32_t, uint32_t, unsigned);
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
    bool (*valid)(void *);
};
/* fx-trust-hw, owner decision 2026-11-10 (AGENTS.md "Driver method"): the
 * comparisons with the scalar model (Q2 full-size reference pixels, the Q3
 * precision probe and its filter-level count) and the envelopes they
 * qualified (1/16-pixel grid, 1/w range, mip gradient) gate features only
 * when set (host tests); diagnostics otherwise. Q1 (the minimum) decides. */
extern bool uc3d_precision_gate;
struct uc3d_device {
    struct uc_engine *engine;
    struct uc3d_memory memory;
    struct render3d_extent heap;
    uint32_t generation, mode_width, mode_height, texture_bytes;
    uint32_t mesa_chipset;
    bool qualified, fullsize_qualified, perspective_qualified, probing, locked, lost;
    bool mesa_transaction;
    unsigned recovery_qualified;
    /* Copied by the shared drawable service before this file's CONTROL.
     * The drawable lock/presenter reservation spans the complete request. */
    struct render3d_window xvmc_window;
    bool xvmc_clip_valid;
    struct render3d_service *consumer;
    void (*lost_notify)(void *);
    void (*probe_record)(void *, unsigned, unsigned, unsigned, unsigned, uint64_t, int);
    /* Optional, between bounded windows of an entered transfer (memory.ctx):
     * releases only the presenter mutex; the drawing claim is kept. */
    void (*job_yield)(void *);
    /* Optional background pacing, called only outside engine ownership.
     * Nonzero ends qualification (budget); it yields the CPU otherwise. */
    int (*probe_checkpoint)(void *);
    /* Non-yielding earliest owner budget check, safe inside engine windows. */
    int (*probe_check)(void *);
    /* Optional owner heap for the first/last hardware context (f7-15). */
    int (*reserve)(void *);
    void (*unreserve)(void *);
    uint32_t commands[UC3D_COMMAND_WORDS], baseline[160];
    unsigned baseline_words;
    struct uc3d_bindings baseline_bindings;
    uint64_t packets, triangles, copies, fragments, started;
    /* Engine wait bound: UC_WAIT_US until Q4 derives it from Q2. */
    uint32_t wait_us, job_work;
    /* Q2 measurements: slowest engine ns/pixel, CPU ns per VRAM access. */
    uint32_t fill_ns, transfer_ns;
    /* fx-trust-hw: reference differences seen with the gate off (diagnostics). */
    uint32_t oracle_mismatches;
    uint64_t engine_us, engine_pixels, transfer_until, execution_until, restore_until;
    /* Runtime evidence: on-demand downloads, uploads, skipped uploads. */
    uint64_t downloads, download_pixels, uploads, upload_pixels, upload_skips;
    uint32_t failed_phase, expected, actual, guard_offset, precision_phase, samples;
    uint32_t channel_error, depth_error;
    uint32_t filter_levels[2];
    /* fx-3dquar (render3d_contained): UC3D_DIRTY_STATE from the job's first
     * engine write until the HC baseline was redispatched, the 2D self-check
     * passed and the engine proved idle (D-F2 restore chain). refused: a
     * contained qualification failure (3D off for this boot, 2D kept);
     * contained: the last loss or refusal left the engine idle and restored. */
    uint32_t dirty;
    bool refused, contained;
};
#define UC3D_DIRTY_STATE 1u
const struct render3d_backend *uc3d_backend(void);
int uc3d_dispatch(struct uc3d_device *, const uint32_t *, unsigned, const struct uc3d_bindings *);
/* Offscreen self-check, never the scanout activation test. */
int uc3d_selfcheck(struct uc3d_device *);
/* Runtime inside enter/leave; qualification outside ownership after restore.
 * Copy every step'th row (and the last row), complete guards checked. */
int uc3d_download_rows(struct uc3d_device *, struct render3d_resource *, unsigned step);
/* Qualification's disjoint claimed linear transfers, outside ownership. */
int uc3d_probe_upload(struct uc3d_device *, const struct render3d_request *,
                      struct render3d_resource *const [R3D_REFS]);
/* Service work of one request: sum ceil(span X) * ceil(span Y), exactly
 * render3d.c validate() and the opengl32 admission measure. */
uint64_t uc3d_request_work(const struct render3d_request *);
/* Q4 budgets from fill_ns/transfer_ns for mode_width x mode_height. */
int uc3d_budgets(struct uc3d_device *);
/* Separate gates for the owner's background orchestration. Q1 minimum and
 * Q3 precision run at 64x64; Q2 measures the given full target size. */
int uc3d_probe_minimum(struct uc3d_device *, const struct render3d_host *);
int uc3d_probe_precision(struct uc3d_device *, const struct render3d_host *);
int uc3d_probe_fullsize(struct uc3d_device *, const struct render3d_host *, unsigned, unsigned);
/* All gates for the current mode, then Q4 budgets (single-mode callers). */
int uc3d_probe(struct uc3d_device *, const struct render3d_host *);
void uc3d_boot_diagnostic(struct uc_engine *, const struct fb_device *, struct vfs *, uint32_t);
void uc3d_desktop_presented(uint32_t);
int uc3d_owner_stop(struct uc_engine *);
int uc3d_owner_prepare(uint32_t);
int uc3d_owner_attach(struct render3d_service *, const struct render3d_host *, uint32_t);
bool uc3d_owner_admission_pending(uint32_t);   /* fx-glqual: read-only, render3d_backend.admission_pending */
/* Media requests borrow fbdev's same generation-checked presenter without
 * requiring a mapped Mesa heap. Paired, module-private platform services. */
int uc3d_media_enter(uint32_t);
void uc3d_media_leave(void);
struct uc_mesa_config;
int uc3d_mesa_call(struct uc3d_device *, const struct uc_mesa_config *, int (*)(void *), void *);
int uc3d_mesa_submit(struct uc3d_device *,const struct uc_mesa_config *,const uint32_t *,unsigned);
int uc3d_mesa_initialize(struct uc3d_device *,const struct uc_mesa_config *);
int uc3d_mesa_retire(struct uc3d_device *,const struct uc_mesa_config *);
int uc3d_mesa_transfer(struct uc3d_device *,const struct uc_mesa_config *,unsigned,uint32_t,void *,uint32_t,bool);
int uc3d_mesa_present(struct uc3d_device *,const struct uc_mesa_config *,const struct fb_device *);
int uc3d_mesa_present_plane(struct uc3d_device *,const struct uc_mesa_config *,const struct fb_device *,uint32_t);
/* fx-gpuhist round 24: the windowed swap, one 2D copy per rectangle rect[i] = {sx, sy in the plane at `offset` (the
 * config's front or back), dx, dy on the scanout, width, height} (Mesa 7.11.2 via_ioctl.c viaDoSwapBuffers per
 * cliprect); count 0 proves the guards and the engine idle. */
int uc3d_mesa_present_rects(struct uc3d_device *,const struct uc_mesa_config *,const struct fb_device *,uint32_t,
                            const uint32_t (*)[6],unsigned);
#endif
