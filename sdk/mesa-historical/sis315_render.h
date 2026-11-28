/* SPDX-License-Identifier: MIT
 * CiukiOS addition to the private Mesa 6.5.3 recovery port (fx-sis315 round 2): the SiS 315/330
 * renderer inside Mesa 6.5.3 (owner decision 2026-11-26: where no complete historical source
 * exists, the renderer is completed inside Mesa 6.5.3 with the CiukiOS additions listed as
 * changes to upstream; third_party/mesa-6.5.3-historical/PATCHES.md, Round 18).
 *
 * The engine transforms vertices itself (docs/design/sis315-3d-commands.md Section 5), so the
 * renderer is a TNL pipeline stage placed after Mesa's own transform, lighting, texgen and
 * texture-matrix stages and before Mesa's render stage: it sends the object coordinates, Mesa's
 * lit colours and transformed texture coordinates, and the model-view-projection matrix; every
 * state or primitive it does not handle runs on Mesa's own swrast path, after the hardware
 * stream was submitted. Not installed; no GPU mapping: the platform supplies submit and upload.
 */
#ifndef CIUKI_GPUHIST_SIS315_RENDER_H
#define CIUKI_GPUHIST_SIS315_RENDER_H
#include "sis315_emit.h"

struct __GLcontextRec;

#define SIS315_RENDER_WORDS 16384u /* one submission: the kernel's SIS315_3D_MAX_WORDS */
#define SIS315_RENDER_TEXTURES 64u

struct sis315_render_hooks {
    void *ctx;
    /* One copied stream to the kernel owner (verify, execute, idle proof): 0 or a negative errno. */
    int (*submit)(void *ctx, const uint32_t *words, unsigned count);
    /* Bytes into the session's texture heap at the given video-memory offset. */
    int (*upload)(void *ctx, unsigned offset, const void *data, unsigned bytes);
};

struct sis315_render {
    struct sis315_target target;     /* colour_offset is rewritten per draw (front/back) */
    unsigned front_offset, back_offset;
    unsigned heap_offset, heap_bytes, heap_used;
    struct sis315_render_hooks hooks;
    int force_software;              /* diagnostic: every batch on Mesa's swrast path */
    /* Statistics. */
    unsigned long hw_batches, sw_batches, hw_vertices, submissions, uploads, clears_hw, clears_sw;
    int error;                       /* first submit/upload error: later batches use swrast */
    /* Private. */
    unsigned count, initialised;
    struct { const void *object; unsigned offset, width, height; } cache[SIS315_RENDER_TEXTURES];
    void *saved[8];
    uint32_t words[SIS315_RENDER_WORDS];
};

/* Installs the stage and the driver hooks into a Mesa 6.5.3 context created with swrast, vbo,
 * tnl and swrast_setup (the osmesa recipe). The render record must outlive the context. 0 or
 * -EINVAL / -ENOSPC (more than 16 contexts). */
int sis315_render_install(struct __GLcontextRec *ctx, struct sis315_render *r);
void sis315_render_uninstall(struct __GLcontextRec *ctx);
/* Submits the pending stream (also done by glFlush/glFinish, swrast span access and a full
 * buffer). */
int sis315_render_flush(struct sis315_render *r);
#endif
