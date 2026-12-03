/* Private ATI DDX copy endpoint; no public SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_DDX_PRESENT_H
#define CIUKI_RADEON_DDX_PRESENT_H
#include "xddx.h"
#include "xddx_dri2.h"
/* The active KMS screen owns both EXA pixmaps. The display/service
 * reservation excludes CPU/UMS access, VT changes, and competing CS entry
 * for this whole call. No fd authentication or BO ownership is invented.
 * Success means submitted to the GPU; it does not mean displayed. */
int radeon_ddx_present_pixmaps(PixmapPtr source, PixmapPtr front);
/* Retained DRI2 VRAM back attachment for the native renderer. The caller
 * imports name on an authenticated primary (or an actual PRIME service),
 * renders, submits, and releases even on failure. Owner changes cancel the
 * token. No native activation, wire ABI or display-completion claim. */
int radeon_ddx_present_acquire(ScreenPtr, struct xddx_dri2_present *);
int radeon_ddx_present_submit(ScreenPtr, unsigned token);
int radeon_ddx_present_release(ScreenPtr, unsigned token);
/* fx-r300 c22 (design 21.36): a GL window's DRI2 back (DRI2GetBuffers
 * BackLeft of the window: the driver's CreateBuffer of its size, VRAM) and
 * DRI2CopyRegion FrontLeft <- BackLeft for a window (radeon_dri2_copy_region
 * with the window's pixmap, the screen's front, as destination at the
 * window's origin x,y; the clip: 1..RADEON_DDX_WINDOW_BOXES visible boxes
 * in screen coordinates, each inside the window and the screen). Same
 * native authority as the screen's back; submitted, not displayed. */
#define RADEON_DDX_WINDOW_BOXES 32u
int radeon_ddx_window_acquire(ScreenPtr, unsigned width, unsigned height, struct xddx_dri2_present *);
int radeon_ddx_window_copy(ScreenPtr, unsigned token, int x, int y, const BoxRec *boxes, unsigned count);
int radeon_ddx_window_release(ScreenPtr, unsigned token);
#endif
