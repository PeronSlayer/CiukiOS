/* Native DRI2 storage services on the pinned server ABI. No X protocol.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_DRI2_H
#define CIUKI_XDDX_DRI2_H
#include "xddx_objects.h"
#include "xf86drm.h"
#include "dri2.h"
/* Private native attachment snapshot. The token retains the registered
 * DDX buffers, not a CPU view. All calls run under the display/DRM
 * reservation. Close and mode changes cancel tokens; a VT switch keeps
 * them, as 1.7.7 keeps DRI2 buffers (fx-r300 c22); no pointer escapes. */
struct xddx_dri2_present {
    unsigned token;
    unsigned name;
    unsigned pitch;
    unsigned cpp;
    unsigned format;
    unsigned width;
    unsigned height;
};
int xddx_dri2_present_acquire(DrawablePtr, unsigned, struct xddx_dri2_present *);
int xddx_dri2_present_copy(DrawablePtr, unsigned);
int xddx_dri2_present_release(ScreenPtr, unsigned);
void xddx_dri2_invalidate(ScreenPtr);
/* fx-r300 c22 (f7-family-radeon-r300.md 21.36): DRI2 drawables of windows,
 * as 1.7.7 dri2.c serves a WindowPtr (DRI2CreateDrawable, DRI2GetBuffers
 * BackLeft, DRI2CopyRegion FrontLeft <- BackLeft). No WindowRec: the window
 * is its shape (DRAWABLE_WINDOW, the window's size, the screen's depth),
 * its back the driver's CreateBuffer of that size, its front the screen
 * pixmap (GetWindowPixmap without Composite). acquire: a new window's back
 * and its token (BadValue: larger than the screen); back: the token's
 * buffer and size while the server owns its VT (NULL otherwise); release:
 * DestroyBuffer. Close and mode changes release them (invalidate); a VT
 * switch keeps them. The copy is the driver's (its CopyRegion for a window:
 * the screen pixmap as the destination at the window's origin, the
 * window's visible boxes as the clip). */
int xddx_dri2_window_acquire(ScreenPtr, unsigned width, unsigned height, unsigned format,
                             struct xddx_dri2_present *);
DRI2BufferPtr xddx_dri2_window_back(ScreenPtr, unsigned token, unsigned *width, unsigned *height);
int xddx_dri2_window_release(ScreenPtr, unsigned token);
#endif
