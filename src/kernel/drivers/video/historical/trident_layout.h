/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 18 (decision 4): the Trident back/depth layout, as the ORIGINAL DDX computes it
 * (trident_dri.c TRIDENTDRIScreenInit: backOffset = videoRam*1024 - 2*B - 4096,
 * depthOffset = videoRam*1024 - B - 4096, B = displayWidth * bpp/8 * virtualY). The DDX owns the
 * arithmetic (upstream code unchanged), so this planner evaluates the same formulas on the same facts
 * and REFUSES a mode in which they would overlap the front buffer or take the last page, instead of
 * letting a 3D context draw there. Pure, allocation-free, kernel-only inputs. */
#ifndef CIUKI_GPUHIST_TRIDENT_LAYOUT_H
#define CIUKI_GPUHIST_TRIDENT_LAYOUT_H
#include <stdint.h>
#define GPUHIST_TRIDENT_LAST_PAGE 4096u /* cursor and original reservation, never lent to 3D */
struct gpuhist_trident_plan_request {
    unsigned vram_bytes;      /* framebuffer_bytes of the exact-chip snapshot */
    unsigned display_width;   /* pixels per row of the visible plane (the DDX's displayWidth) */
    unsigned virtual_y;       /* rows of the visible plane */
    unsigned bpp;             /* 16 or 32 (bits) */
    unsigned visible_bytes;   /* bytes of the front buffer the display owner reports */
};
struct gpuhist_trident_layout {
    unsigned buffer_bytes;    /* B, one colour or depth buffer */
    unsigned back, depth;     /* byte offsets (the DDX's backOffset/depthOffset) */
    unsigned pitch;           /* bytes per row of both */
    unsigned cpp;
    /* fx-tridentxp round 3 (CiukiOS addition, not in the DDX): the Blade engine's texture heap, the whole
     * pages between the end of the front buffer and the back buffer, at most GPUHIST_TRIDENT_TEXTURE_MAX
     * bytes; texture_bytes 0 when fewer than GPUHIST_TRIDENT_TEXTURE_MIN bytes remain (textured draws then
     * use Mesa's software path). Never overlaps the front, back or depth buffer. */
    unsigned texture, texture_bytes;
};
#define GPUHIST_TRIDENT_TEXTURE_MIN 262144u
#define GPUHIST_TRIDENT_TEXTURE_MAX 0x400000u
/* 0 and *out filled; -22 impossible facts; -28 the three buffers do not fit below the last page, or
 * the back buffer would overlap the front buffer. back >= visible_bytes, depth >= back + B and
 * depth + B == vram - 4096 always hold on success. */
int gpuhist_trident_layout_plan(const struct gpuhist_trident_plan_request *, struct gpuhist_trident_layout *);
#endif
