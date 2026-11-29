/* SPDX-License-Identifier: MIT
 * CiukiOS D5 addition: command-copy verifier for the Utah-GLX NV03 (Riva 128)
 * stream. No public ABI, mapping or hardware I/O. Surface and texture records
 * come from the authenticated display owner, never from the client stream.
 * Grammar, limits and sources: docs/design/gpu-historical-ports.md (Round 14). */
#ifndef CIUKI_NV3_3D_VERIFY_H
#define CIUKI_NV3_3D_VERIFY_H
#include <stdint.h>
#include "../historical/dri_clip.h"

#define NV3_3D_MAX_PAIRS 4096u
/* FIFO byte offsets (riva_hw.h object layouts; sub-channel bases as riva_hw.c
 * UpdateFifoState/nv3SetSurfaces*: ROP 0x0000, clip 0x2000, blit 0x8000,
 * 3D sub-channel 0xE000). */
#define NV3_3D_ROP3 0x0300u
#define NV3_3D_CLIP_TOPLEFT 0x2300u
#define NV3_3D_CLIP_WIDTHHEIGHT 0x2304u
#define NV3_3D_BLT_SRC 0x8300u
#define NV3_3D_BLT_DST 0x8304u
#define NV3_3D_BLT_SIZE 0x8308u
#define NV3_3D_SET_OBJECT 0xe000u
#define NV3_3D_SURFACE_OFFSET 0xe30cu
#define NV3_3D_STATE 0xe304u /* TextureOffset..AlphaTest, six words */
#define NV3_3D_VERTEX 0xf000u /* FogAndIndex..TextureT, eight words */
#define NV3_3D_OBJ_SURF2D_DST 0x80000003u
#define NV3_3D_OBJ_SURF2D_SRC 0x80000004u
#define NV3_3D_OBJ_SURF3D_COLOUR 0x80000005u
#define NV3_3D_OBJ_SURF3D_DEPTH 0x80000006u
#define NV3_3D_OBJ_TRIANGLE 0x80000013u

struct nv3_3d_pair {
    uint32_t offset;
    uint32_t value;
};
struct nv3_3d_surface {
    unsigned offset;
    unsigned pitch; /* bytes */
};
struct nv3_3d_binding {
    unsigned owner;
    unsigned generation;
    unsigned width, height;
    unsigned bpp; /* 15 only: RGB 5-5-5 words, the XFree86 nv driver's NV03 16-bit depth */
    unsigned ram_bytes;
    struct nv3_3d_surface front, back, depth;
    unsigned texture_offset, texture_bytes;
    /* Round 19 (decision 1): the window clip authority of a windowed client (historical/dri_clip.h). Inactive: the
     * leased full screen, exactly the earlier grammar. Active: whatever a triangle or a blit writes on the FRONT
     * (screen) surface, bounding box or destination rectangle clipped by the hardware clip, has to lie inside ONE
     * of the desktop's boxes (the hardware clip is re-judged at every draw, so a clip the stream set before the
     * window moved cannot outlive its boxes); the client's own back buffer is not affected (the swap copies it
     * through the clip into the screen). */
    struct gpuhist_clip_set clip;
};
/* Hardware state the verifier tracks across streams of ONE binding. Start
 * zeroed; updated only when a whole stream verifies. */
struct nv3_3d_state {
    uint8_t surf3d, surf2d, texture; /* set by their operations */
    unsigned colour_offset, depth_offset;
    unsigned dst_offset, src_offset;
    uint32_t clip_x1, clip_y1, clip_x2, clip_y2; /* hardware clip, pixels */
    uint8_t clip_known;
    uint16_t loaded; /* vertex slots with verified coordinates */
    int32_t slot_x[16], slot_y[16]; /* 16.16 floor of each loaded vertex */
    int32_t slot_x_hi[16], slot_y_hi[16]; /* 16.16 ceiling */
};
/* copy is immutable kernel storage. An invalid operation anywhere refuses the
 * WHOLE stream and leaves *state untouched. Zero pairs is not a submission.
 * Success grants no lease or execution authority. */
int nv3_3d_verify(const struct nv3_3d_binding *, struct nv3_3d_state *,
                  const struct nv3_3d_pair *copy, unsigned pairs);
#endif
