/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 2): ordered execution of a stream that sis315_3d_verify
 * accepted. The words go to the shared 2D/3D command queue through the display owner's queue
 * writer (the upstream xf86-video-sis VRAM-queue macros, sis_port_queue3d), padded with NIL words
 * to whole 128-bit groups (docs/design/sis315-3d-commands.md Section 3). This unit takes no lock,
 * mapping or PCI authority and never retries a partial stream. */
#ifndef CIUKI_SIS315_3D_EXEC_H
#define CIUKI_SIS315_3D_EXEC_H
#include "sis315_3d_verify.h"

#define SIS315_3D_CHUNK 256u /* words handed to the queue writer at once (whole groups) */
struct sis315_3d_io {
    void *ctx;
    /* Appends count words (a multiple of four) to the queue and publishes the write pointer:
     * 0, or a negative errno after an unknown number of groups (the caller quarantines). */
    int (*queue)(void *ctx, const uint32_t *words, unsigned count);
    /* 0 once every engine is idle and every queue empty (Q_STATUS bit 31, the DDX's SiSIdle). */
    int (*idle)(void *ctx);
};
/* -EINVAL for a bad call; the queue writer's error after the first chunk; the idle proof's error.
 * Success includes the idle proof. */
int sis315_3d_execute(const struct sis315_3d_io *, const uint32_t *verified, unsigned words);
#endif
