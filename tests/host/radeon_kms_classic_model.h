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
#endif
