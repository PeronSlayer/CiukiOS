/* SPDX-License-Identifier: MIT
 * Host chip model of the SiS 315/330 3D engine (fx-sis315 rounds 2-3): executes a command stream
 * in the grammar of docs/design/sis315-3d-commands.md against a simulated video memory. It is the
 * reference for the host tests, not a hardware oracle: where the specification leaves a detail
 * open (exact-chip items E3, E5, E7, E10, E11, rasterisation and level-of-detail rules) the model
 * makes the plain assumption written next to the code. Round 9: lit vertices (0x8ADC = 1) are lit
 * from the transform-and-lighting words with GL's per-vertex equation (spec 5.1, item E16). */
#ifndef CIUKI_SIS315_MODEL_H
#define CIUKI_SIS315_MODEL_H
#include <stdint.h>

struct sis315_model {
    uint8_t *vram;
    unsigned vram_bytes;
    uint32_t vm_base;          /* subtracted from every engine address (spec Section 8) */
    unsigned chip_class;       /* 0x400 or 0x800 */
    uint32_t reg[0x2000 / 4];  /* 3D registers 0x8000..0x9FFC */
    /* Statistics and containment evidence. */
    unsigned long pixels_written, fills, packets, primitives, writes3d, culled, clipped;
    unsigned long lowest, highest; /* byte range of video memory written; lowest > highest: none */
    /* Optional containment oracle: every write is checked; refusals are counted, not executed. */
    int (*allowed)(void *ctx, unsigned long offset, unsigned bytes);
    void *allowed_ctx;
    unsigned long violations;
    const char *error;         /* first decode/execution error, NULL while the stream is valid */
};

void sis315_model_init(struct sis315_model *, uint8_t *vram, unsigned vram_bytes, uint32_t vm_base,
                       unsigned chip_class);
/* Executes the words; returns 0, or -1 with m->error set (execution stops at the bad record). */
int sis315_model_run(struct sis315_model *, const uint32_t *words, unsigned count);
/* The model's Z24S8 word convention (spec 6.2, exact-chip item E10): stencil in bits 31:24, the
 * Z32 depth encoding shifted right by two in bits 23:0. */
uint32_t sis315_model_z24s8(float z, unsigned stencil);
#endif
