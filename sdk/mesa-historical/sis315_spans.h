/* SPDX-License-Identifier: MIT
 * CiukiOS addition to the private Mesa 6.5.3 recovery port (fx-sis315 round 3): Mesa 6.5.3
 * renderbuffers over the SiS 315/330 surfaces, for the software fallback (swrast spans) and
 * glReadPixels. Colour: A8R8G8B8 or R5G6B5. Depth: 16-bit, the 26-bit floating Z32 word
 * (docs/design/sis315-3d-commands.md 6.2), or the Z24S8 word (depth bits 23:0, stencil bits
 * 31:24: the CiukiOS convention of exact-chip item E10). The platform supplies the byte address of
 * a pixel of a plane; nothing here maps or touches a device.
 */
#ifndef CIUKI_GPUHIST_SIS315_SPANS_H
#define CIUKI_GPUHIST_SIS315_SPANS_H
#include "sis315_emit.h"
#include "mtypes.h" /* Mesa 6.5.3 struct gl_renderbuffer */

struct sis315_planes {
    void *ctx;
    /* Address of pixel (x, row) of plane 0 front, 1 back, 2 depth/stencil; row 0 is the top. */
    unsigned char *(*address)(void *ctx, unsigned plane, unsigned x, unsigned row);
    unsigned width, height;
    unsigned colour_bpp;            /* 32 or 16 */
    enum sis315_depth depth_mode;
};

/* The renderbuffer record starts with Mesa's own: a struct gl_renderbuffer pointer is the record. */
struct sis315_rb {
    struct gl_renderbuffer base;
    const struct sis315_planes *planes;
    unsigned plane;
};

/* Fills rb for plane 0/1 (colour), the depth part or the stencil part of plane 2. Returns 0 or
 * -EINVAL (bad plane or layout). */
int sis315_rb_colour(struct sis315_rb *, const struct sis315_planes *, unsigned plane);
int sis315_rb_depth(struct sis315_rb *, const struct sis315_planes *);
int sis315_rb_stencil(struct sis315_rb *, const struct sis315_planes *);
/* The depth bits of the visual for a layout (16 or 24; Z32 is presented as 24-bit to Mesa). */
unsigned sis315_visual_depth_bits(enum sis315_depth);
#endif
