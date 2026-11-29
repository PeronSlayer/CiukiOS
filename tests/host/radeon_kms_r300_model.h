/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 3: a host model of the R300/R4xx 3D engine (VAP, PVS, GA,
 * SU, SC, RS, US, FG, ZB, CB) for the CP model of radeon_kms_cp_test.c.
 * The CP model passes every register write it performs and every type-3
 * packet it fetches; the model renders into GPU memory through r3d_mem.
 * Sources and the limits of the model: radeon_kms_r300_model.c (header
 * comment) and build/codex/r300-model-notes.md. */
#ifndef RADEON_KMS_R300_MODEL_H
#define RADEON_KMS_R300_MODEL_H
#include <stddef.h>
#include <stdint.h>

struct r3d_mem { void *ctx; void *(*gpu_ptr)(void *ctx, uint64_t address, size_t bytes); }; /* NULL: unmapped */
struct r3d_stats {
    unsigned draws, triangles, pixels, unsupported;
    char last_unsupported[160];
    /* additions (fx-r300 round 3) */
    unsigned points, culled, depth_writes, depth_fails, unmapped, packets;
    unsigned tiled_writes; /* pixels written to a macro- or micro-tiled surface (layout note in the .c) */
    unsigned blended; /* fx-r300 c21: pixels blended with the destination (RB3D_BLENDCNTL) */
};
struct r3d;
struct r3d *r3d_create(void);
void r3d_destroy(struct r3d *);
void r3d_reset(struct r3d *);                       /* RBBM soft reset / model_reset: clears everything */
void r3d_write(struct r3d *, uint32_t reg, uint32_t value); /* every register write the CP performs (type-0/1, also ONE_REG_WR repeats), byte offset */
/* A type-3 packet the CP fetched (opcode = header bits 15:8, body = the count dwords after the header).
 * 1: a 3D packet the model executed; 0: not a 3D packet (the CP model handles or skips it);
 * -1: a 3D packet using something the model does not implement (stats.unsupported++, last_unsupported names it). */
int r3d_packet3(struct r3d *, uint32_t opcode, const uint32_t *body, uint32_t count, const struct r3d_mem *);
void r3d_get_stats(const struct r3d *, struct r3d_stats *);

/* Additions (fx-r300 round 3). */
/* The model's copy of a register (the last value written). */
uint32_t r3d_reg(const struct r3d *, uint32_t reg);
/* Byte offset of pixel (x, y) inside a surface described by an
 * RB3D_COLORPITCH0 value (pitch, COLORTILE, COLORMICROTILE, COLORFORMAT),
 * with the model's tiled layout; -1 for a format or layout the model does
 * not implement. Lets a test read back a buffer object it rendered into. */
long long r3d_color_offset(uint32_t colorpitch, unsigned x, unsigned y);
/* The same for a depth surface described by ZB_FORMAT and ZB_DEPTHPITCH. */
long long r3d_depth_offset(uint32_t zb_format, uint32_t depthpitch, unsigned x, unsigned y);
/* Pixel (x, y) of colour buffer 0 as the current RB3D_COLOROFFSET0/
 * COLORPITCH0 describe it (ARGB8888: the stored dword). 0 or -1. */
int r3d_read_color(const struct r3d *, const struct r3d_mem *, unsigned x, unsigned y, uint32_t *value);
/* Depth (and stencil) word of (x, y) as ZB_DEPTHOFFSET/ZB_DEPTHPITCH/
 * ZB_FORMAT describe it (Z24S8: z << 8 | stencil; Z16: z). 0 or -1. */
int r3d_read_depth(const struct r3d *, const struct r3d_mem *, unsigned x, unsigned y, uint32_t *value);
#endif
