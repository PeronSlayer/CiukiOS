/* mi.h of the Intel UXA composition: the server's shared mi.h, then the
 * mi/mi.h and mi/migc.h entry points of xorg-server 1.7.7 that the UXA
 * acceleration names (uxa-accel.c's GC ops, uxa.c's GC funcs).
 * SPDX-License-Identifier: MIT */
#include_next "mi.h"
#ifndef CIUKI_INTEL_UXA_MI_H
#define CIUKI_INTEL_UXA_MI_H
void miFillPolygon(DrawablePtr, GCPtr, int shape, int mode, int count, DDXPointPtr);
void miPolyRectangle(DrawablePtr, GCPtr, int nrects, xRectangle *);
int miPolyText8(DrawablePtr, GCPtr, int x, int y, int count, char *chars);
int miPolyText16(DrawablePtr, GCPtr, int x, int y, int count, unsigned short *chars);
void miImageText8(DrawablePtr, GCPtr, int x, int y, int count, char *chars);
void miImageText16(DrawablePtr, GCPtr, int x, int y, int count, unsigned short *chars);
void miPolyFillArc(DrawablePtr, GCPtr, int narcs, xArc *);
void miChangeGC(GCPtr, unsigned long mask);
void miDestroyGC(GCPtr);
void miDestroyClip(GCPtr);
void miChangeClip(GCPtr, int type, pointer pvalue, int nrects);
void miCopyClip(GCPtr dst, GCPtr src);
void miCopyGC(GCPtr src, unsigned long changes, GCPtr dst);
RegionPtr miHandleExposures(DrawablePtr, DrawablePtr, GCPtr, int, int, int, int, int, int, unsigned long);
#endif
