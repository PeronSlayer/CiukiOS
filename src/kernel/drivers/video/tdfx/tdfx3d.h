/* Source-backed preparation for f7-28. No backend nomination or admission.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TDFX3D_H
#define CIUKI_TDFX3D_H
#include "engine.h"
#include "../render3d.h"

#define TDFX3D_PAGE 4096u
#define TDFX3D_TMU_MIN (128u * 1024u)
#define TDFX3D_EXCLUSIONS 64u
enum tdfx3d_chip { TDFX3D_VOODOO3, TDFX3D_VSA100 };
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
#endif
