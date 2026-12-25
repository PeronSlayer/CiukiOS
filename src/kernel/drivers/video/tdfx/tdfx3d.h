/* Private f7-28 backend; current-boot owner qualification is mandatory.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TDFX3D_H
#define CIUKI_TDFX3D_H
#include "engine.h"
#include "../render3d.h"
#include "../render3d_qualify.h"

#define TDFX3D_PAGE 4096u
#define TDFX3D_TMU_MIN (128u * 1024u)
#define TDFX3D_EXCLUSIONS 64u
/* Do not inherit stencil or future global feature bits after f7-12 merges. */
#define TDFX3D_FEATURES (R3D_FEATURES | R3D_TEXTURE1)
/* fx-tdfxold: TDFX3D_BANSHEE is appended so the existing ordinals keep
 * their meaning (host fixtures loop over 0..1). */
enum tdfx3d_chip { TDFX3D_VOODOO3, TDFX3D_VSA100, TDFX3D_BANSHEE };
/* H3 register and memory formats (Banshee and Voodoo3: RGB565 colour, D16,
 * 24-bit addresses; H3 incsrc/h3defs.h). */
static inline bool tdfx3d_h3(enum tdfx3d_chip chip)
{ return chip == TDFX3D_VOODOO3 || chip == TDFX3D_BANSHEE; }
/* Texture units: one on Banshee (Glide3x h5 gpci.c SST_DEVICE_ID_H3
 * num_tmu=1; Mesa 7.11.2 tdfx_context.c MaxTextureUnits), two otherwise.
 * TMU1 (3D+0x1000) and its extra MMIO page do not exist on Banshee. */
static inline unsigned tdfx3d_tmus(enum tdfx3d_chip chip)
{ return chip == TDFX3D_BANSHEE ? 1u : 2u; }
/* Research metadata, never ciuki_r3d_caps. The shared API has lower limits. */
struct tdfx3d_limits {
    uint32_t address_bytes, texture_size, texture_levels;
    unsigned color_bytes, depth_bytes, texture_units;
};
struct tdfx3d_region {
    struct render3d_extent reserved;
    struct render3d_extent payload;
};
struct tdfx3d_plan {
    struct render3d_extent heap;
    struct tdfx3d_region color[2], depth, linear, tmu[2];
    uint32_t color_pitch, depth_pitch, linear_pitch;
};
/* fx-tdfxall: the f7-28 chip class of a PCI identity. 121a:0005 is Voodoo3;
 * 121a:0007 and 121a:0009 are VSA-100 (Glide3x h5 IS_NAPALM, fxhal.h "H4+
 * 6-9"; xf86-video-tdfx tdfx.h PCI_CHIP_VOODOO4/5).
 * fx-tdfxold: 121a:0003 is Banshee (fxhal.h SST_DEVICE_ID_H3, one TMU);
 * 121a:0004 is Voodoo3 class (fxhal.h SST_DEVICE_ID_H4 "Avenger low speed",
 * gpci.c two TMUs, diget.c GR_HARDWARE "Voodoo3"; the DDX's
 * PCI_CHIP_VELOCITY card type Voodoo3_Unknown). Velocity 100/200 retail
 * boards are 121a:0005 with subsystems 121a:004b/004c: Voodoo3 silicon.
 * -EOPNOTSUPP leaves out unchanged. */
int tdfx3d_chip_of(uint16_t vendor, uint16_t device, enum tdfx3d_chip *out);
int tdfx3d_chip_limits(uint16_t vendor, uint16_t device, struct tdfx3d_limits *);
/* Proposed format restriction only; this never establishes qualification. */
bool tdfx3d_framebuffer_format(enum tdfx3d_chip, const struct fb_device *);
/* Pure plan, not a claim: caller must own heap and provide all exclusions.
 * A complete guarded plan must fit in one contiguous free interval.
 * On failure the output is unchanged. No framebuffer or device write. */
int tdfx3d_plan_vram(enum tdfx3d_chip, struct render3d_extent,
    const struct render3d_extent *, unsigned, uint32_t, uint32_t, struct tdfx3d_plan *);
int tdfx3d_fixed_ieee(int32_t, unsigned, uint32_t *);
uint16_t tdfx3d_rgb565(uint32_t);
uint32_t tdfx3d_xrgb8888(uint16_t);

/* Same signature as the existing 2D owner, with both time and read bounds.
 * These helpers do not mark an engine CPU-safe or qualified. An owner must
 * quarantine and retain claims when either returns an error. Never call
 * without the presenter's engine exclusion and a live MMIO mapping. */
struct tdfx3d_wait_result {
    uint32_t status, reads;
    uint64_t elapsed_us;
    bool touched;
};
int tdfx3d_wait(const struct tdfx_io *, unsigned, bool, struct tdfx3d_wait_result *);
int tdfx3d_fence(const struct tdfx_io *, struct tdfx3d_wait_result *);

/* Guarded direct-register executor shared by probes and the backend.
 * The owner proves a claimed heap, durable marker and exclusive shadows.
 * Public RGB565 attachments retain canonical opaque ARGB8888 RAM shadows.
 * Private varying-plane experiments never broaden production capabilities. */
#define TDFX3D_REGISTERS 80u
struct tdfx3d_register { uint32_t offset, value; };
struct tdfx3d_commands {
    struct tdfx3d_register state[TDFX3D_REGISTERS];
    struct tdfx3d_register triangle[40];
    unsigned states, triangles;
    uint32_t clear_mode, draw_mode, clear_color, clear_depth;
};
struct tdfx3d_memory {
    void *ctx;
    uint32_t (*read)(void *, uint32_t, unsigned);
    void (*write)(void *, uint32_t, uint32_t, unsigned);
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
    int (*check_2d)(void *);
    void (*quarantine)(void *);
};
/* fx-trust-hw, owner decision 2026-11-10 (AGENTS.md "Driver method"): the
 * Q2/Q3 comparisons with the scalar model and the 1/16-pixel vertex grid gate
 * features only when set (host tests); diagnostics otherwise. Without it an
 * off-grid vertex is truncated to the chip's 12.4 vertex format, as Glide and
 * Mesa's tdfx driver snap window coordinates. Q1 and real faults decide. */
extern bool tdfx3d_precision_gate;
struct tdfx3d_experiment {
    struct render3d_qualification *qualification;
    enum tdfx3d_chip chip;
    struct tdfx_io io;
    struct tdfx3d_memory memory;
    struct render3d_extent heap;
    uint32_t generation;
    bool claimed, parked, marker_fresh, shadow_valid, lost, locked, sgram;
    struct tdfx3d_register baseline[TDFX3D_REGISTERS];
    unsigned baseline_count;
    uint64_t triangles, copies, register_writes;
    uint32_t failed_phase, guard_offset;
    bool restored;
    /* One service reservation spans mirrored slots in these TMU halves. */
    uint32_t texture_first, texture_bytes, mode_width, mode_height;
    /* fx-d3d89 round 3: the mode's colour depth (fb_device.bpp at
     * qualification): the depth buffers the family's OpenGL offers follow it
     * (tdfx3d_backend.c caps). */
    uint32_t mode_bpp;
    bool qualified, probing, cpu_idle, phase_pass[4];
    uint32_t expected, actual, samples, qualification_phase;
    /* fx-trust-hw: reference differences seen with the gate off (diagnostics). */
    uint32_t oracle_mismatches;
    uint64_t cpu_copies, uploads;
    struct render3d_service *consumer;
    void (*detach_notify)(void *);
    int (*reserve)(void *);
    void (*unreserve)(void *);
    void (*yield)(void *);
    bool (*owner_ready)(void *);
    void (*record_phase)(void *, unsigned, int, uint64_t);
    /* fx-3dquar (render3d_contained): TDFX3D_DIRTY_STATE from the first
     * register write until the baseline shadow was replayed, the engine
     * fenced idle, guards/textures verified and the 2D check passed
     * (restored). unproved: that restore or the initial fence failed.
     * refused: a contained qualification failure (3D off for this boot, 2D
     * and claims kept); charged: memory.quarantine ran; contained: the last
     * decision. */
    uint32_t dirty;
    bool refused, contained, unproved, charged;
};
#define TDFX3D_DIRTY_STATE 1u
/* The containment decision; charge=true for a failed 2D check. */
void tdfx3d_fault(struct tdfx3d_experiment *, bool charge);
/* Baseline whitelist enumeration; caller supplies the actual shadow values. */
unsigned tdfx3d_shadow_registers(enum tdfx3d_chip, struct tdfx3d_register [TDFX3D_REGISTERS]);
bool tdfx3d_register_allowed(enum tdfx3d_chip, uint32_t, bool command);
/* Pure preflight of every resource, state and gradient; failure leaves out
 * unchanged. The production backend adds its stricter measured envelope. */
int tdfx3d_encode(const struct tdfx3d_experiment *, const struct render3d_request *,
    struct render3d_resource *const [R3D_REFS], struct tdfx3d_commands *);
/* Executes only through the explicitly armed experiment seam. Restores
 * shadow state and proves idle/guards/2D before returning CPU-safe success.
 * A failed idle never permits CPU VRAM access. No software rasterization. */
int tdfx3d_experiment_run(struct tdfx3d_experiment *, const struct render3d_request *,
    struct render3d_resource *const [R3D_REFS]);
uint32_t tdfx3d_texture_address(const struct tdfx3d_experiment *, const struct render3d_resource *, unsigned);
int tdfx3d_layout(void *, struct render3d_resource *);
const struct render3d_backend *tdfx3d_backend(void);
/* fx-tdfxold: the same backend with the chip's feature mask (Banshee: no
 * R3D_TEXTURE1), for the service the owner attaches. */
const struct render3d_backend *tdfx3d_backend_chip(enum tdfx3d_chip);
/* Q1-Q3 execute real commands and compare to a separate scalar service.
 * Q4 is committed by the owner only after durable marker clear. */
int tdfx3d_qualify(struct tdfx3d_experiment *, const struct render3d_host *);
void tdfx3d_boot_diagnostic(struct tdfx_engine *, struct vfs *);
int tdfx3d_owner_stop(struct tdfx_engine *);
void tdfx3d_owner_reset(struct tdfx_engine *);
void tdfx3d_owner_reset_complete(struct tdfx_engine *, bool);
int tdfx3d_owner_recover(struct render3d_service *, void *);
bool tdfx3d_owner_pending(uint32_t);
/* Display marker worker only, outside presenter; healthy stopped owner only. */
int tdfx3d_owner_retire_marker(struct vfs *);
int tdfx3d_owner_attach(struct render3d_service *, const struct render3d_host *, uint32_t);
/* fx-gap61 (G5): mesa_platform.c only. */
volatile uint8_t *tdfx3d_owner_linear(const void *, uint32_t, uint32_t *, uint32_t *, struct tdfx_engine **);
#endif
