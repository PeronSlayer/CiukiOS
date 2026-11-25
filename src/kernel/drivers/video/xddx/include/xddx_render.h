/* Private consumed Render vocabulary, server 1.7.7 picture.h/picturestr.h.
 * No X Render endpoint or native pixmap/migration ownership is implied.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_RENDER_H
#define XDDX_RENDER_H
#include "randrstr.h"
typedef CARD32 PictFormatShort;
typedef struct { xFixed vector[3]; } PictVector, *PictVectorPtr;
#define xFixedToDouble(f) ((double)(f) / 65536.0)
#define IntToxFixed(i) ((xFixed)((i) * 65536))
#define xFixed1 65536
/* server include/misc.h: signed remainder in [0,b). */
#define modulus(a,b,d) if (((d) = (a) % (b)) < 0) (d) += (b)
#define PICT_TYPE_A 1
#define PICT_TYPE_ARGB 2
#define PICT_TYPE_ABGR 3
#define PICT_TYPE_BGRA 8
#define PICT_FORMAT(bpp,type,a,r,g,b) (((bpp)<<24)|((type)<<16)|((a)<<12)|((r)<<8)|((g)<<4)|(b))
#define PICT_FORMAT_BPP(f) ((f) >> 24)
#define PICT_FORMAT_A(f) (((f) >> 12) & 15)
#define PICT_FORMAT_R(f) (((f) >> 8) & 15)
#define PICT_FORMAT_G(f) (((f) >> 4) & 15)
#define PICT_FORMAT_B(f) ((f) & 15)
#define PICT_FORMAT_RGB(f) ((f) & 0xfff)
#define PICT_FORMAT_TYPE(f) (((f) >> 16) & 0xff)
#define PICT_a8r8g8b8 PICT_FORMAT(32,PICT_TYPE_ARGB,8,8,8,8)
#define PICT_x8r8g8b8 PICT_FORMAT(32,PICT_TYPE_ARGB,0,8,8,8)
#define PICT_a8b8g8r8 PICT_FORMAT(32,PICT_TYPE_ABGR,8,8,8,8)
#define PICT_x8b8g8r8 PICT_FORMAT(32,PICT_TYPE_ABGR,0,8,8,8)
#define PICT_b8g8r8a8 PICT_FORMAT(32,PICT_TYPE_BGRA,8,8,8,8)
#define PICT_b8g8r8x8 PICT_FORMAT(32,PICT_TYPE_BGRA,0,8,8,8)
#define PICT_r8g8b8 PICT_FORMAT(24,PICT_TYPE_ARGB,0,8,8,8)
#define PICT_b8g8r8 PICT_FORMAT(24,PICT_TYPE_ABGR,0,8,8,8)
#define PICT_r5g6b5 PICT_FORMAT(16,PICT_TYPE_ARGB,0,5,6,5)
#define PICT_a1r5g5b5 PICT_FORMAT(16,PICT_TYPE_ARGB,1,5,5,5)
#define PICT_x1r5g5b5 PICT_FORMAT(16,PICT_TYPE_ARGB,0,5,5,5)
#define PICT_a8 PICT_FORMAT(8,PICT_TYPE_A,8,0,0,0)
#define SubPixelHorizontalBGR 2
#define PictOpClear 0
#define PictOpSrc 1
#define PictOpDst 2
#define PictOpOver 3
#define PictOpAdd 12
#define PictFilterNearest 0
#define PictFilterBilinear 1
#define PictFilterFast 2
#define PictFilterConvolution 5
#define RepeatNone 0
#define RepeatNormal 1
#define RepeatPad 2
#define RepeatReflect 3
#define SourcePictTypeSolidFill 0
#define SourcePictTypeLinear 1
#define SourcePictTypeRadial 2
#define SourcePictTypeConical 3
typedef union { unsigned type; struct { unsigned type, class; CARD32 color; } solidFill; } XddxSourcePict;
struct _PictureStub {
    DrawablePtr pDrawable;
    PictFormatPtr pFormat;
    PictFormatShort format;
    Bool repeat, componentAlpha;
    unsigned repeatType;
    PictTransformPtr transform;
    int filter;
    XddxSourcePict *pSourcePict;
};
Bool PictureSetSubpixelOrder(ScreenPtr, int);
Bool PictureTransformPoint(PictTransformPtr, PictVectorPtr);
#endif
