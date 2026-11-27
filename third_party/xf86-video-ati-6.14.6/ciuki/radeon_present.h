/* Private ATI DDX copy endpoint; no public SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_DDX_PRESENT_H
#define CIUKI_RADEON_DDX_PRESENT_H
#include "xddx.h"
/* The active KMS screen owns both EXA pixmaps. The display/service
 * reservation excludes CPU/UMS access, VT changes, and competing CS entry
 * for this whole call. No fd authentication or BO ownership is invented.
 * Success means submitted to the GPU; it does not mean displayed. */
int radeon_ddx_present_pixmaps(PixmapPtr source, PixmapPtr front);
#endif
