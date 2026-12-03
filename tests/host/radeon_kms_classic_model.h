/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef RADEON_KMS_CLASSIC_MODEL_H
#define RADEON_KMS_CLASSIC_MODEL_H
#include "radeon_kms_r300_model.h"
struct r1d;
struct r1d *r1d_create(void);
void r1d_destroy(struct r1d *);
void r1d_reset(struct r1d *, int r200);
void r1d_write(struct r1d *, unsigned reg, uint32_t value);
int r1d_packet(struct r1d *, unsigned op, const uint32_t *, unsigned, const struct r3d_mem *);
void r1d_stats(const struct r1d *, unsigned *pixels, unsigned *errors);
/* Byte address in raw BO storage (not an aperture surface-register view).
 * Flags: macro=1, micro=2; depth selects R200's depth-specific swizzle.
 * Implemented by complete pinned Mesa span helpers in the host build. */
int64_t r1d_surface_offset(unsigned cpp, unsigned pitch, unsigned flags,
                           int depth, int r200, unsigned x, unsigned y);
#endif
