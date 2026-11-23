/* SPDX-License-Identifier: MIT
 * fx-anim3d: the desktop's GL compositor over the static Mesa DRI driver.
 * Private (not an installed SDK header), like ciuki_mesa.h.
 *
 * A GL compositor moves a window as a texture drawn by the 3D engine
 * (docs/design/window-animations.md sections 13.4 and 15). This helper owns
 * the GL side of that for the desktop: one screen-sized DRM client of the
 * desktop's own (CIUKI_DRM_DESKTOP_TOKEN, card texture heap only), the
 * window image as strip textures, one textured quad a strip drawn into the
 * private front plane by the complete Mesa 7.11.2 savage driver, and the
 * plane copied into screen boxes by the kernel (CIUKI_DRM_PRESENT_BOXES,
 * Linux v6.1 savage_dispatch_swap's BCI copy per box). Nothing here programs
 * a Savage register: the state, texture tiling and command stream are
 * Mesa's, the verification Linux's (driver rule 3).
 *
 * The API takes integers only (the desktop's compositor is integer code);
 * the floating point stays in Mesa and in compositor.c.
 */
#ifndef CIUKI_MESA_COMPOSITOR_H
#define CIUKI_MESA_COMPOSITOR_H
#include "device.h"
#include <stdint.h>
/* A strip texture: CM_COMP_STRIP_ROWS texel rows, of which the inner
 * CM_COMP_STRIP_INNER carry image rows and the first and last repeat the
 * neighbouring strips' rows, so bilinear filtering is continuous across the
 * seams. 64 rows of a 512-texel strip (CM_COMP_TILE_W) are 128 KiB: one
 * kernel transfer record (the bound is 256 KiB). */
#define CM_COMP_STRIP_ROWS 64u
#define CM_COMP_STRIP_INNER 62u
/* A strip is at most CM_COMP_TILE_W texels wide: Mesa's savage context sizes
 * GL_MAX_TEXTURE_SIZE so that a full mip chain fits every texture unit in
 * the card heap (savage_xmesa.c driCalculateMaxTextureLevels, two units,
 * not allow_larger_textures): with the 4.28 MiB heap a screen-sized client
 * leaves at 1024x768x32, 512. A wider image is a grid of strips; a column
 * seam is not filtered across (CLAMP_TO_EDGE at both sides of it). */
#define CM_COMP_TILE_W 512u
#define CM_COMP_STRIPS 64u
#define CM_COMP_MAX_WIDTH 2048u
struct cm_comp;
struct cm_comp_config {
    uint32_t width, height;      /* the screen (the client's size) */
    uint32_t generation;         /* framebuffer generation */
    uint32_t token;              /* CIUKI_DRM_DESKTOP_TOKEN */
    /* fx-anim3d round 5: the off-screen rows the desktop's 2D cache keeps
     * beside the client (abi.h: the desktop's QUERY/OPEN resource); its heap
     * starts after them. 0: none (the whole heap). */
    uint32_t keep_rows;
};
/* fx-anim3d round 5: the smallest card texture heap whose context still
 * offers the strips' CM_COMP_TILE_W texels. Mesa 7.11.2 savage_xmesa.c
 * 428-438 calls driCalculateMaxTextureLevels (dri/common/texmem.c 975-1035,
 * fill_in_maximums and get_max_size) with 4 bytes a texel, mipmaps_at_once
 * 12 and two texture units: a size is offered when two full mip chains of it
 * fit the heap, each (4^(log2+1) - 1) / 3 texels of 4 bytes rounded up to the
 * heap's granularity, the heap's size rounded down to it. That granularity is
 * driCreateTextureHeap's (texmem.c 683-710, savage_xmesa.c 394-403:
 * 2^driLog2((size - 1) / SAVAGE_NR_TEX_REGIONS), 16 regions, at least 2^11),
 * not the loader's logTextureGranularity: 2^18 for heaps of 2-4 MiB, 2^19 up
 * to 8 MiB. For 512 texels: 2 x 1,572,864 bytes (a chain of 1,398,100 bytes
 * in 256 KiB units), and no smaller heap reaches it (below 2 MiB two chains
 * need 2,883,584 bytes). A heap a page smaller makes cm_comp_open refuse
 * (-95; tests/host/mesa_anim3d_test.c checks both sides with the real Mesa). */
#define CM_COMP_HEAP_MIN (2u*(((4u*((1u<<20)-1u)/3u)+262143u)&~262143u))
struct cm_comp_stats {
    uint64_t upload_bytes;       /* texture bytes Mesa uploaded */
    uint64_t submissions, command_bytes, vertex_bytes, draws;
    uint64_t frames, presents, boxes;
    uint32_t fallback_mask;      /* Mesa software fallbacks (must stay 0) */
    uint64_t software_spans;     /* software span accesses (must stay 0) */
    uint32_t card_texture_bytes; /* the client's card texture heap */
    uint32_t texture_need;       /* what the current image's strips take */
    int error;                   /* first refused request; the helper does nothing more */
};
/* Card texture bytes the strips of a w x h image take (0: too wide). */
uint32_t cm_comp_texture_need(uint32_t w, uint32_t h);
/* QUERY the layout the device would give (no client, no authority taken):
 * 0 and the card texture heap's bytes, or the kernel's refusal (EACCES:
 * not qualified, quarantined or busy; ENODEV...). */
int cm_comp_query(cm_exchange, void *, const struct cm_comp_config *, uint32_t *texture_bytes);
/* OPEN the client and create the GL context (ortho screen projection, no
 * depth, front buffer). 0 and *out, or the refusal. */
int cm_comp_open(struct cm_comp **out, cm_exchange, void *, const struct cm_comp_config *);
/* The image to draw (XRGB8888 rows, stride in pixels); the caller keeps
 * the pixels until cm_comp_close or the next cm_comp_image. Returns the
 * strip count, or a negative errno (too large for the texture heap). */
int cm_comp_image(struct cm_comp *, const uint32_t *pixels, uint32_t stride, uint32_t w, uint32_t h);
/* Upload strip k (Mesa's texstore and tiling, then the kernel's transfer
 * of the texture into the card heap). 0 or the error. */
int cm_comp_load(struct cm_comp *, unsigned strip);
/* Strips loaded so far (all of them: cm_comp_draw may run). */
unsigned cm_comp_loaded(const struct cm_comp *);
/* The image scaled into the screen box (x, y, w, h), alpha 0..256 (256:
 * opaque, no blending), drawn into the private front plane and flushed.
 * 0 or the error. */
int cm_comp_draw(struct cm_comp *, int32_t x, int32_t y, int32_t w, int32_t h, unsigned alpha);
/* fx-anim3d round 2: the image at scale one at (x, y), every strip sampled
 * GL_NEAREST: each pixel is exactly its texel (an opening motion's last
 * frame, which must equal the window). 0 or the error. */
int cm_comp_draw_exact(struct cm_comp *, int32_t x, int32_t y);
/* This machine's textured fill, measured before a motion depends on it:
 * strip 0 of the image (loaded) drawn at scale one as quads tiling the
 * screen box (x, y, w, h), opaque, into the private front plane (never
 * presented: no box of it reaches the screen), then glFinish (Mesa's BCI
 * event emitted and waited for: the engine completed the quads). The
 * caller times the call. 0 or the error. */
int cm_comp_probe(struct cm_comp *, int32_t x, int32_t y, int32_t w, int32_t h);
/* The front plane into these screen boxes ([x1,y1,x2,y2), pairwise
 * disjoint, at most 32); returns when the copies completed. */
int cm_comp_present(struct cm_comp *, const int32_t (*boxes)[4], unsigned count);
/* fx-anim3d round 3 (section 16.9): the same, asynchronous where the kernel
 * can (CIUKI_DRM_PRESENT_ASYNC: the Savage's retained ring, one frame in
 * flight as Mesa savageSwapBuffers' lastSwap): 1 while the copies stay
 * queued (the caller finishes them before its CPU touches the screen), 0
 * once they completed, or the error. */
int cm_comp_present_async(struct cm_comp *, const int32_t (*boxes)[4], unsigned count);
/* Everything the client queued completes and the engine goes back to the
 * 2D owner (a PRESENT_BOXES with no box). 0 or the error. */
int cm_comp_finish(struct cm_comp *);
/* fx-anim3d round 3: the loaded strips stay; the image they carry is now at
 * pixels (same size w x h): later cm_comp_load calls read it there. The
 * strip count, or a negative errno (no grid of that size). */
int cm_comp_retain(struct cm_comp *, const uint32_t *pixels, uint32_t stride, uint32_t w, uint32_t h);
/* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 4): the screen box
 * (x, y, w, h) of the private front plane filled with zero by the engine's
 * solid fill: glClear(GL_COLOR_BUFFER_BIT) under a scissor of the box, which
 * Mesa 7.11.2 emits as SAVAGE_CMD_CLEAR over the drawable's cliprects
 * intersected with the scissor (savageioctl.c savageDDClear 328-430,
 * savageFlushCmdBufLocked 576-600; savagestate.c savageDDScissor 621-635
 * flushes the buffered commands with the old scissor first) and the Linux
 * verifier executes as one BCI_CMD_RECT solid fill per box (savage_state.c
 * savage_dispatch_clear 827-900), the rectangle fill the X.Org savage
 * driver's solid fill uses (savage_exa.c SavageSolid). Queued, not waited
 * for: the requests that follow are ordered behind it on the engine. The
 * kernel marks the front-plane tiles the full-mask fill writes completely
 * as clean instead of zeroing them with the CPU (lazily zeroed planes:
 * savage3d_owner.c mesa_plane_use). 0 or the error. */
int cm_comp_clear(struct cm_comp *, int32_t x, int32_t y, int32_t w, int32_t h);
void cm_comp_close(struct cm_comp *);
void cm_comp_get_stats(const struct cm_comp *, struct cm_comp_stats *);
#endif
