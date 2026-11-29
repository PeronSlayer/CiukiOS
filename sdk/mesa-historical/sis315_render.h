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
 * submit and upload. Round 4: the 24/8 surface starts in the 32-bit layout and moves to the stencil
 * layout at its first stencil use (glEnable(GL_STENCIL_TEST), glClearStencil with a non-zero
 * value), with the depth contents converted by the platform, as the vendor ICD does. Round 5: the
 * 0x8B0C word follows the vendor ICD's per-context shadow (its dependency on the GL call order), and
 * nothing but those two calls switches the layout; a stencil clear before it emits nothing. Round 7:
 * glBitmap is drawn by the chip as the ICD draws it (spec 7.3), and glReadPixels, glRasterPos and
 * glWindowPos validate the 0x8B0C shadow as the ICD's do.
 */
#ifndef CIUKI_GPUHIST_SIS315_RENDER_H
#define CIUKI_GPUHIST_SIS315_RENDER_H
#include "sis315_emit.h"

struct __GLcontextRec;
struct gl_texture_image;

/* One submission: the kernel's SIS315_3D_MAX_WORDS. Round 12: a full vertex block (a packet of up
 * to SIS315_MAX_PACKET_WORDS) with its records and the initialisation block. */
#define SIS315_RENDER_WORDS 40960u
#define SIS315_RENDER_TEXTURES 64u
#define SIS315_RENDER_TAGS 64u

struct sis315_render_hooks {
    void *ctx;
    /* One copied stream to the kernel owner (verify, execute, idle proof): 0 or a negative errno. */
    int (*submit)(void *ctx, const uint32_t *words, unsigned count);
    /* Bytes into the session's texture heap at the given video-memory offset. */
    int (*upload)(void *ctx, unsigned offset, const void *data, unsigned bytes);
    /* SIS315_Z24S8 targets (required for them): the surface's first stencil use. Every 32-bit word
     * of the depth surface is shifted right by two in video memory and the platform's spans switch
     * to the stencil layout (sis315_planes_stencil_layout), as sisgl.dll converts its depth buffer
     * at 0x69077BB4 (spec 6.2, round 4). Called once, after the pending stream was submitted. */
    int (*stencil_layout)(void *ctx);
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
    unsigned long layout_switches;   /* 24/8 surface moved to the stencil layout (0 or 1) */
    unsigned long bitmaps_hw, bitmaps_sw; /* round 7: glBitmap on the chip (spec 7.3) or on Mesa's path */
    int error;                       /* first submit/upload error: later batches use swrast */
    /* Private. */
    unsigned count;
    struct sis315_render_texture cache[SIS315_RENDER_TEXTURES];
    /* Images specified as GL_RGB with a 5-6-5 packed type: the ICD keeps them 16-bit (spec 6.4). */
    const void *rgb565[SIS315_RENDER_TAGS];
    /* sisgl.dll's 0x8B0C shadow (spec 6.2, round 5): the word, and a stencil call since the
     * last validation. */
    uint32_t zs_word;
    int zs_derive;
    /* Round 7: the origin of the glBitmap call in progress (the driver hook gets only the floored
     * position, the ICD uses the exact one). */
    float bm_xorig, bm_yorig;
    int bm_orig;
    /* Round 9 (spec 5.1): sisgl.dll's lighting words for this context (sis315_light_validate), and each light's eye
     * position and spot direction computed with the ICD's arithmetic at glLightfv/glLightiv time,
     * with the Mesa values they stand for (a change through another path, glPopAttrib for one,
     * falls back to Mesa's). Statistics: batches lit on the chip, lit by Mesa. */
    uint32_t light_shadow[SIS315_LIGHT_WORDS];
    /* light_pending: one of the calls after which sisgl.dll runs its lighting validation happened
     * since the last validation (spec 5.1). rescale: the ICD's rescale factor, mv: the model-view
     * it was last validated for (mv_valid). */
    int light_pending, mv_valid;
    float rescale, mv[16];
    /* Round 10 (spec 5.1): the ICD's colour-material colour. A lighting validation takes the
     * current colour, a glColor* call outside glBegin/glEnd (immediate or replayed from a list)
     * sets it, colours inside glBegin/glEnd and colour arrays do not; a batch's material words carry
     * the value at its first glBegin (batch_colour, batch_open), a draw without glBegin the value at
     * the draw. */
    float cm_colour[4], batch_colour[4];
    int batch_open;
    /* Round 11 (spec 4, 5.1): a batch lasts across packets until a call that ends it (glFlush,
     * glFinish, the CPU pixel paths, glAccum, a glMaterial change, glPopAttrib of the lighting group,
     * glEnable(GL_COLOR_MATERIAL)); run_open: the pipeline run in progress has taken its colour (a
     * pending validation takes the current colour once per run). joined: runs drawn into the packet
     * an earlier run opened, as sisgl.dll merges separate draws into one packet. */
    int run_open;
    unsigned long joined;
    /* The ICD's colour-material components [side][ambient, diffuse, specular, emission]: the
     * colour at the last glBegin that tracked them (vmat, valid bit 4 * side + component), and the
     * value Mesa's material had after that batch (vmat_mesa: Mesa's later value differs only after
     * a glMaterial call, which the ICD takes too). */
    float vmat[2][4][4], vmat_mesa[2][4][4];
    unsigned vmat_valid;
    struct sis315_render_light {
        float position[4], direction[3];
        float mesa_position[4], mesa_direction[3];
        int position_valid, direction_valid;
    } lights[SIS315_LIGHTS];
    unsigned long lit_hw, lit_sw;
    /* Round 12 (spec 4, "Packet capacity"): the GL draw in progress (its mode, whether it came from
     * vertex arrays, the primitives staged since its last chunk out of the chunk's size) and the
     * packets closed at the full vertex block. */
    int arrays, chunk_defer;
    unsigned chunk_mode, chunk_units, chunk_size;
    unsigned long block_closes;
    /* Round 13 (spec 4 and 7, item R12-1): drawn, a draw has sent its state block since this
     * submission began (sisgl.dll's glClear sends its state block before the fill only while none
     * has); block_extra_words, the words of the clear blocks in the stream that sisgl.dll's own
     * blocks do not carry (the position of "Packet capacity" leaves them out). Item R12-2: the
     * slots of the last lit draw, which sisgl.dll's unlit blocks repeat (slots_valid). */
    int drawn, slots_valid;
    unsigned block_extra_words, slot_lights;
    struct sis315_light slot_light[SIS315_LIGHTS];
    unsigned long clear_blocks;
    char *extensions;                /* round 12: GL_EXTENSIONS with the vendor's extensions (get_string) */
    void *saved[64];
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
/* Round 12: the entry points of GL_KTX_buffer_region, GL_SGIS_multitexture and GL_WIN_swap_hint,
 * which sisgl.dll advertises and Mesa 6.5.3 lacks (docs/design/sis315-3d-commands.md 9.1), by name;
 * NULL for any other name. Their GL_EXTENSIONS entries come from the installed Driver.GetString. */
void *sis315_render_proc(const char *name);
/* The chip format the ICD uploads a GL image as (spec 6.4, the "formats" captures): GL_RGBA4
 * ARGB4444; GL_RGB5, GL_R3_G3_B2 and GL_RGB from a 5-6-5 type XRGB1555; other formats without
 * alpha (RGB, LUMINANCE) XRGB8888; everything else ARGB8888. */
enum sis315_texfmt sis315_render_format(const struct sis315_render *r, const struct gl_texture_image *img);
#endif
