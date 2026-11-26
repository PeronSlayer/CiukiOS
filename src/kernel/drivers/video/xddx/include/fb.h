/* CiukiOS X server service shim shared by the DDX ports (xddx). SPDX-License-Identifier: MIT */
#include "xddx_dix.h"
/* Implemented shared FB GC slice. Other GC operations remain unavailable. */
void fbPolyFillRect(DrawablePtr, GCPtr, int, xRectangle *);
void fbFillSpans(DrawablePtr, GCPtr, int, DDXPointPtr, int *, int);
RegionPtr fbPixmapToRegion(PixmapPtr);
