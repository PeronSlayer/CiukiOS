/* SPDX-License-Identifier: MIT
 * Private D5 building block for the historical s3v port. No ioctl is admitted
 * by this helper, and it does not execute hardware. Input must be a kernel
 * copy; the eventual owner supplies trusted colour-only state and surfaces.
 * Texture, depth, arbitrary register/state packets and DMA control are refused.
 * A complete family verifier/owner still needs the other documented gates. */
#ifndef CIUKI_HISTORICAL_S3V_VERIFY_H
#define CIUKI_HISTORICAL_S3V_VERIFY_H
#include <stdint.h>
#include "dri_clip.h"
int gpuhist_s3v_verify_triangle(const uint32_t *copy, unsigned words,
                                unsigned width, unsigned height);
/* Private kernel-owner snapshot, pinned throughout verification/execution.
 * This is NOT a client screen/SAREA record. Only the original 5631 engine's
 * colour grammar is supported here; textures/depth and other IDs refuse. */
struct gpuhist_s3v_binding {
    unsigned owner;
    unsigned generation;
    unsigned surface_owner;
    unsigned surface_generation;
    unsigned device;
    unsigned width;
    unsigned height;
    unsigned framebuffer_bytes;
    unsigned offset;
    unsigned bytes;
    unsigned pitch;
    unsigned cpp;
    unsigned x1;
    unsigned y1;
    unsigned x2;
    unsigned y2;
    /* Round 18 (S3 databook DB019-B 15.4.6, 15.4.8, 19.4): the 16-bit depth buffer and the texture
     * heap this owner pinned for the same context. A zero byte count grants nothing: the stream then
     * keeps the colour-only grammar. Both are kernel-pinned extents, never client records, and must
     * be disjoint from the colour surface and from each other. */
    unsigned depth_offset;
    unsigned depth_bytes;
    unsigned texture_offset;
    unsigned texture_bytes;
    /* Round 19 (decision 1): the window clip authority of a windowed client. Inactive (all zero): the whole
     * surface, exactly the round 18 grammar. Active, with the colour surface being the screen plane
     * (offset 0): DEST_BASE and the clip registers of every state block may describe any rectangle of the
     * screen as long as the screen rectangle they select (DEST_BASE's pixel plus the clip, DB019-B 19.4:
     * the clip is relative to DEST_BASE) lies inside ONE of these boxes, the desktop's visible boxes of the
     * window. An active set on another surface (the back buffer) changes nothing: its pixels are the
     * client's and the kernel's own copy into the boxes is the swap. */
    struct gpuhist_clip_set clip;
    /* Round 20 (decision 6, the swap through the kernel): nonzero marks a SWAP binding, pinned only for the
     * kernel's own composed BitBLT stream (gpuhist_s3v_swap_compose): the back plane at this offset copied onto
     * the screen plane (offset 0), inside the clip boxes when a window clip is active. A swap binding verifies
     * nothing else (gpuhist_s3v_verify_swap). The 3D grammar of a client's stream accepts exactly one 2D command: round 21's
     * Rectangle Fill of its own colour or depth plane (s3v_verify.c s3v_fill, DB019-B 15.4.4.2), its hardware clear. */
    unsigned swap_source;
    /* The screen position of the back plane's 0,0 pixel for the swap: a windowed client renders its window at the
     * plane's origin and the kernel copies each visible box from (box - origin). Zero for a full-screen lease. */
    int32_t swap_x, swap_y;
};
/* Full copied stream, including mandatory state: a bare geometry packet
 * cannot inherit another context's destination/stride/command. No writes,
 * leases or mappings. Caller separately authenticates the hardware context
 * and snapshots/converts SAREA; no SAREA field grants resource authority. */
int gpuhist_s3v_verify_stream(const struct gpuhist_s3v_binding *,
                            const uint32_t *copy, unsigned words);
/* Round 20, decision 6 (S3 databook DB019-B 15.4.4.1 BitBLT, 19.4 registers MMA4D4..MMA50C): the kernel's own
 * screen swap. Mesa 6.5.3's s3vSwapBuffers is a 2D BitBLT through the client's DMA stream that ignores the
 * cliprects (its own FIXME), and the 3D grammar refuses 2D commands, so the swap is composed by the kernel, one
 * canonical 16-word packet per box (header 0xa4d4 length 15, then SRC_BASE .. RDEST_XY in the word order and the
 * constants of s3vSwapBuffers, ITA/FDO excepted as they only apply to image transfers). */
#define GPUHIST_S3V_SWAP_WORDS 16u
#define GPUHIST_S3V_SWAP_MAX_WORDS (GPUHIST_S3V_SWAP_WORDS * GPUHIST_CLIP_BOXES)
/* box = x1,y1,x2,y2 (exclusive), non-empty, inside the surface and inside ONE clip box when a window clip is
 * active (inactive: the whole screen). -22 otherwise. b->swap_source must be set. */
int gpuhist_s3v_swap_compose(const struct gpuhist_s3v_binding *b, const int32_t box[4],
                             uint32_t out[GPUHIST_S3V_SWAP_WORDS]);
/* The stream is a whole number of packets, every one EXACTLY what gpuhist_s3v_swap_compose makes for the box
 * its rectangle registers name, and each box is acceptable to it. Anything else is refused whole. */
int gpuhist_s3v_verify_swap(const struct gpuhist_s3v_binding *b, const uint32_t *words, unsigned count);
#endif
