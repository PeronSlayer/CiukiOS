/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 18 (decision 4): the ViRGE off-screen layout planner. Pure arithmetic, no
 * allocation, no hardware access, no kernel service: the physical owner calls it once under the
 * display reservation with the facts of the CURRENT mode and passes the result to
 * s3virge_dri_open_native. It replaces the arithmetic of the original s3v_driver.c (lines
 * 1630-1688), which rounds every offset UP ((x + 0xfff) & ~0xfff) and so places the texture heap
 * on the cursor and the depth/back buffers on top of each other (the source's own comment says
 * "FIXME: alignment"); see third_party/historical-dri1-ddx/s3v/PATCHES.md. */
#ifndef CIUKI_GPUHIST_S3V_LAYOUT_H
#define CIUKI_GPUHIST_S3V_LAYOUT_H
#include "../s3virge/dri.h"
#define GPUHIST_S3V_PAGE 4096u
#define GPUHIST_S3V_CURSOR_BYTES 1024u            /* original FBCursorOffset = videoRambytes - 1024 */
#define GPUHIST_S3V_TEXTURE_MIN (64u * 1024u)     /* smallest texture heap worth admitting */
#define GPUHIST_S3V_MAX_WIDTH 1024u               /* the verifier's coordinate range */
/* The facts of the live mode (all from the borrowed physical snapshot, never from a client). */
struct gpuhist_s3v_plan_request {
    unsigned vram_bytes;      /* framebuffer_bytes of the exact-chip snapshot: 2 MiB or 4 MiB */
    unsigned width, height;   /* visible pixels */
    unsigned pitch;           /* bytes per scanline of the visible plane (displayWidth * cpp) */
    unsigned cpp;             /* bytes per pixel: only 2 (ZRGB1555) is 3D-capable */
    unsigned texture_bytes;   /* 0: the original DDX default for this memory size */
};
/* 0 and *out filled; -22 for impossible facts (not 2/4 MiB, cpp != 2, a mode the verifier cannot
 * address, a pitch that does not hold the width); -28 when the requested texture heap, or the
 * minimum one, does not fit below the depth and back buffers. Every offset and size of *out is
 * page aligned, back >= the visible plane, depth - back >= one buffer, texture - depth >= one
 * buffer, texture + texture_bytes <= the last page that does not contain the cursor. */
int gpuhist_s3v_layout_plan(const struct gpuhist_s3v_plan_request *, struct gpuhist_s3v_layout *);
/* The original DDX's size of one back/depth buffer, for a plan whose pitch is fixed by the DDX. */
unsigned gpuhist_s3v_layout_buffer_bytes(unsigned pitch, unsigned height);
#endif
