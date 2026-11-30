/* Private BO-backed DRI2 CopyArea dispatch. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_COPY_H
#define CIUKI_XDDX_COPY_H
#include "xddx_gc.h"
/* A synchronous copy-only scratch GC, never installed as a screen's
 * general GC. Both pixmaps must be tracked, driver-backed and distinct.
 * Their storage must not alias. The caller holds the display reservation
 * and active VT throughout.
 * No CPU fallback is attempted for a driver-backed object. */
GCPtr xddx_copy_gc_get(unsigned depth, ScreenPtr);
void xddx_copy_gc_free(GCPtr);
void xddx_copy_gc_validate(DrawablePtr, GCPtr);
#endif
