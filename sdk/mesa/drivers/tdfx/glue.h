/* SPDX-License-Identifier: MIT
 * Boundary between the Glide-side glue (glue.c, compiled with Glide's
 * headers) and the Mesa DRI adapter (tdfx.c, compiled with Mesa's tdfx
 * headers). Plain C types only: the two sides declare Glide differently. */
#ifndef CM_GLIDE_GLUE_H
#define CM_GLIDE_GLUE_H
#include <stdint.h>
struct cm_glide_io {
    void *ctx;
    unsigned char *regs;          /* CM_TDFX_REGS_BYTES register model */
    uint32_t *fifo;               /* the command ring inside the framebuffer image */
    uint32_t fifo_offset, fifo_words;
    int (*submit)(void *ctx, const uint32_t *words, uint32_t count);
    /* write=0: make the LFB image of buffer current; write=1: send it. */
    void (*lfb)(void *ctx, int write, int buffer);
    unsigned physical_chips;      /* identity of the virtual screen's board */
    unsigned physical_samples;    /* kernel-owned offscreen FSAA, logical DRI remains single-sample */
};
struct cm_glide_stats { uint64_t submissions, words, register_reads, register_writes, malformed; };
extern struct cm_glide_stats cm_glide_stats;
void cm_glide_bind(const struct cm_glide_io *);
int cm_glide_flush(void);
int cm_glide_error(void);
void *cm_glide_symbol(const char *);
/* Glide's LFB addresses of front/back/aux (hwcBoardInfo lfbBuffAddr0),
 * the front stride and the LFB stride of the tiled buffers. */
void cm_glide_lfb_layout(uint32_t offsets[3], uint32_t *front_stride, uint32_t *lfb_stride);
#endif
