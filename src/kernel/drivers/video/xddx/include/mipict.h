/* Shared X server vocabulary: xorg-server 1.7.7 render/mipict.h entry
 * points a DDX's Render acceleration names (fx-intelops round 3:
 * xf86-video-intel 2.21.15 uxa-render.c). SPDX-License-Identifier: MIT */
#ifndef XDDX_MIPICT_H
#define XDDX_MIPICT_H
#include "xddx_uxa.h"
Bool miIsSolidAlpha(PicturePtr pSrc);
void miTrapezoidBounds(int ntrap, xTrapezoid *traps, BoxPtr box);
void miTriangleBounds(int ntri, xTriangle *tris, BoxPtr bounds);
void miRenderColorToPixel(PictFormatPtr pPict, xRenderColor *color, CARD32 *pixel);
void miRenderPixelToColor(PictFormatPtr pPict, CARD32 pixel, xRenderColor *color);
#endif
