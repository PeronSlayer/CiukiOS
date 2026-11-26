/* Private consumed Render vocabulary, server 1.7.7 picture.h/picturestr.h.
 * No X Render endpoint or native pixmap/migration ownership is implied.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_RENDER_H
#define XDDX_RENDER_H
#include "randrstr.h"
typedef struct { xFixed vector[3]; } PictVector, *PictVectorPtr;
#define xFixedToDouble(f) ((double)(f) / 65536.0)
#define IntToxFixed(i) ((xFixed)((i) * 65536))
#define xFixed1 65536
/* server include/misc.h: signed remainder in [0,b). */
#define modulus(a,b,d) if (((d) = (a) % (b)) < 0) (d) += (b)
#define PICT_TYPE_BGRA 8
#define PICT_FORMAT_RGB(f) ((f) & 0xfff)
#define PICT_b8g8r8a8 PICT_FORMAT(32,PICT_TYPE_BGRA,8,8,8,8)
#define PICT_b8g8r8x8 PICT_FORMAT(32,PICT_TYPE_BGRA,0,8,8,8)
#define SubPixelHorizontalBGR 2
#define PictFilterNearest 0
#define PictFilterBilinear 1
#define PictFilterFast 2
#define PictFilterConvolution 5
#define RepeatNone 0
#define SourcePictTypeSolidFill 0
#define SourcePictTypeLinear 1
#define SourcePictTypeRadial 2
#define SourcePictTypeConical 3
typedef union _XddxSourcePict { unsigned type; struct { unsigned type, class; CARD32 color; } solidFill; } XddxSourcePict;
Bool PictureSetSubpixelOrder(ScreenPtr, int);
Bool PictureTransformPoint(PictTransformPtr, PictVectorPtr);
#endif
