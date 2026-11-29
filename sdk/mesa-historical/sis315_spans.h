/* SPDX-License-Identifier: MIT
 * CiukiOS addition to the private Mesa 6.5.3 recovery port (fx-sis315 round 3): Mesa 6.5.3
 * renderbuffers over the SiS 315/330 surfaces, for the software fallback (swrast spans) and
 * glReadPixels. Colour: A8R8G8B8 or R5G6B5. Depth: 16-bit, the 26-bit floating Z32 word
 * (docs/design/sis315-3d-commands.md 6.2), or the 24/8 surface: the Z32 word until the first
 * stencil use, then depth bits 23:0 (the Z32 word shifted right by two, as sisgl.dll converts the
 * buffer at its 0x69077BB4) and stencil bits 31:24 (round 4; before the switch the surface has
 * no stencil storage: stencil reads 0, writes are ignored). The platform supplies the byte
 * address of a pixel of a plane; nothing here maps or touches a device.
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
    unsigned stencil_layout;        /* SIS315_Z24S8: 0 in the 32-bit layout, 1 in the stencil layout */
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
/* The 24/8 surface's first stencil use (spec 6.2): every 32-bit word of plane 2 is shifted right
 * by two, as sisgl.dll does to its depth buffer, and the planes switch to the stencil layout.
 * Once only (a second call does nothing). 0, or -EINVAL when the planes are not a 24/8 surface. */
int sis315_planes_stencil_layout(struct sis315_planes *);
/* The depth bits of the visual for a layout (16 or 24; Z32 is presented as 24-bit to Mesa). */
unsigned sis315_visual_depth_bits(enum sis315_depth);
#endif
