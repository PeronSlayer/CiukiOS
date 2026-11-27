/* Native DRI2 storage services on the pinned server ABI. No X protocol.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_DRI2_H
#define CIUKI_XDDX_DRI2_H
#include "xddx_objects.h"
#include "xf86drm.h"
#include "dri2.h"
/* Private native attachment snapshot. The token retains the registered
 * DDX buffers, not a CPU view. All calls run under the display/DRM
 * reservation. Close/VT/mode changes cancel tokens; no pointer escapes. */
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
#endif
