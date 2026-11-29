/* SPDX-License-Identifier: MIT
 * CiukiOS addition to the private Mesa 6.5.3 recovery port (fx-sis315 rounds 2-3): the SiS 315/330
 * renderer inside Mesa 6.5.3 (owner decision 2026-11-26: where no complete historical source
 * exists, the renderer is completed inside Mesa 6.5.3 with the CiukiOS additions listed as
 * changes to upstream; third_party/mesa-6.5.3-historical/PATCHES.md, Rounds 18-19).
 *
 * The engine transforms and clips vertices itself (docs/design/sis315-3d-commands.md Section 5),
 * so the renderer is a TNL pipeline stage placed after Mesa's own transform, lighting, texgen and
 * texture-matrix stages and before Mesa's render stage: it sends the object coordinates, Mesa's
 * lit colours and transformed texture coordinates, the model-view-projection and model-view
 * matrices. Round 3 drives every feature the vendor ICD drives on the chip (fog, stencil, culling,
 * mipmaps, two texture units, the BLEND and ADD environments, its upload formats, 32-bit depth,
 * primitives crossing the clip volume); every state or primitive it does not handle runs on Mesa's
 * own swrast path, after the hardware stream was submitted. No GPU mapping: the platform supplies
 * submit and upload.
 */
#ifndef CIUKI_GPUHIST_SIS315_RENDER_H
#define CIUKI_GPUHIST_SIS315_RENDER_H
#include "sis315_emit.h"

struct __GLcontextRec;
struct gl_texture_image;

#define SIS315_RENDER_WORDS 16384u /* one submission: the kernel's SIS315_3D_MAX_WORDS */
#define SIS315_RENDER_TEXTURES 64u
#define SIS315_RENDER_TAGS 64u

struct sis315_render_hooks {
    void *ctx;
    /* One copied stream to the kernel owner (verify, execute, idle proof): 0 or a negative errno. */
    int (*submit)(void *ctx, const uint32_t *words, unsigned count);
    /* Bytes into the session's texture heap at the given video-memory offset. */
    int (*upload)(void *ctx, unsigned offset, const void *data, unsigned bytes);
};

struct sis315_render_texture {
    const void *object, *image;      /* the texture object and its base image */
    unsigned levels, width, height;
    enum sis315_texfmt format;
    unsigned offset[SIS315_LEVELS];
};

struct sis315_render {
    struct sis315_target target;     /* colour_offset is rewritten per draw (front/back); the
                                      * platform sets depth_mode/depth_bpp for the visual */
    unsigned front_offset, back_offset;
    unsigned heap_offset, heap_bytes, heap_used;
    struct sis315_render_hooks hooks;
    int force_software;              /* diagnostic: every batch on Mesa's swrast path */
    /* Statistics. */
    unsigned long hw_batches, sw_batches, hw_vertices, submissions, uploads, clears_hw, clears_sw;
    int error;                       /* first submit/upload error: later batches use swrast */
    /* Private. */
    unsigned count;
    struct sis315_render_texture cache[SIS315_RENDER_TEXTURES];
    /* Images specified as GL_RGB with a 5-6-5 packed type: the ICD keeps them 16-bit (spec 6.4). */
    const void *rgb565[SIS315_RENDER_TAGS];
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
/* The chip format the ICD uploads a GL image as (spec 6.4, the "formats" captures): GL_RGBA4
 * ARGB4444; GL_RGB5, GL_R3_G3_B2 and GL_RGB from a 5-6-5 type XRGB1555; other formats without
 * alpha (RGB, LUMINANCE) XRGB8888; everything else ARGB8888. */
enum sis315_texfmt sis315_render_format(const struct sis315_render *r, const struct gl_texture_image *img);
#endif
