/* fb.h of the Intel UXA composition: the server's shared fb.h, then the rest
 * of xorg-server 1.7.7 fb/fb.h that the UXA acceleration names (its CPU
 * fallbacks uxa-unaccel.c, its GC funcs uxa.c and its CPU image paths
 * uxa-accel.c). Prototypes and drawable-access macros are fb.h 629-740 and
 * its declarations; fbGetWindowPixmap is the native server's window pixmap
 * (the screen's GetWindowPixmap: borrowed windows carry no fb window
 * private). Kept out of the shared header, whose server units define their
 * own fb vocabulary. SPDX-License-Identifier: MIT */
/* xddx_fb.h names C's bool; config.h has already brought in xf86.h (whose
 * xf86Opt.h ValueUnion has a member named bool) through xddx.h. */
#include <stdbool.h>
#include_next "fb.h"
#ifndef CIUKI_INTEL_UXA_FB_H
#define CIUKI_INTEL_UXA_FB_H
#include "xddx_fb.h"
#include "xddx_render.h"
typedef void (*fbCopyProc)(DrawablePtr, DrawablePtr, GCPtr, BoxPtr, int, int, int, Bool, Bool, Pixel, void *);
#define fbPrepareAccess(pPix)
#define fbFinishAccess(pDraw)
#define fbGetExpose(pGC) ((pGC)->fExpose)
#define fbGetFreeCompClip(pGC) ((pGC)->freeCompClip)
#define fbGetRotatedPixmap(pGC) ((pGC)->pRotatedPixmap)
#define fbGetScreenPixmap(s) ((PixmapPtr)(s)->devPrivate)
#define fbGetWindowPixmap(pWin) ((*((WindowPtr)(pWin))->drawable.pScreen->GetWindowPixmap)((WindowPtr)(pWin)))
#define __fbPixDrawableX(pPix) 0
#define __fbPixDrawableY(pPix) 0
#define __fbPixOffXWin(pPix) (__fbPixDrawableX(pPix))
#define __fbPixOffYWin(pPix) (__fbPixDrawableY(pPix))
#define __fbPixOffXPix(pPix) (__fbPixDrawableX(pPix))
#define __fbPixOffYPix(pPix) (__fbPixDrawableY(pPix))
#define fbGetDrawablePixmap(pDrawable, pixmap, xoff, yoff) { \
    if ((pDrawable)->type != DRAWABLE_PIXMAP) { \
        (pixmap) = fbGetWindowPixmap(pDrawable); \
        (xoff) = __fbPixOffXWin(pixmap); \
        (yoff) = __fbPixOffYWin(pixmap); \
    } else { \
        (pixmap) = (PixmapPtr)(pDrawable); \
        (xoff) = __fbPixOffXPix(pixmap); \
        (yoff) = __fbPixOffYPix(pixmap); \
    } \
    fbPrepareAccess(pDrawable); \
}
#define fbGetPixmapBitsData(pixmap, pointer, stride, bpp) { \
    (pointer) = (FbBits *)(pixmap)->devPrivate.ptr; \
    (stride) = ((int)(pixmap)->devKind) / sizeof(FbBits); (void)(stride); \
    (bpp) = (pixmap)->drawable.bitsPerPixel; (void)(bpp); \
}
#define fbGetPixmapStipData(pixmap, pointer, stride, bpp) { \
    (pointer) = (FbStip *)(pixmap)->devPrivate.ptr; \
    (stride) = ((int)(pixmap)->devKind) / sizeof(FbStip); (void)(stride); \
    (bpp) = (pixmap)->drawable.bitsPerPixel; (void)(bpp); \
}
#define fbGetDrawable(pDrawable, pointer, stride, bpp, xoff, yoff) { \
    PixmapPtr _pPix; \
    fbGetDrawablePixmap(pDrawable, _pPix, xoff, yoff); \
    fbGetPixmapBitsData(_pPix, pointer, stride, bpp); \
}
#define fbGetStipDrawable(pDrawable, pointer, stride, bpp, xoff, yoff) { \
    PixmapPtr _pPix; \
    fbGetDrawablePixmap(pDrawable, _pPix, xoff, yoff); \
    fbGetPixmapStipData(_pPix, pointer, stride, bpp); \
}
Bool fbCreateGC(GCPtr pGC);
void fbValidateGC(GCPtr pGC, unsigned long changes, DrawablePtr pDrawable);
void fbGetImage(DrawablePtr pDrawable, int x, int y, int w, int h, unsigned int format, unsigned long planeMask,
                char *d);
void fbGetSpans(DrawablePtr pDrawable, int wMax, DDXPointPtr ppt, int *pwidth, int nspans, char *pchardstStart);
void fbSetSpans(DrawablePtr pDrawable, GCPtr pGC, char *src, DDXPointPtr ppt, int *pwidth, int nspans,
                int fSorted);
void fbPutImage(DrawablePtr pDrawable, GCPtr pGC, int depth, int x, int y, int w, int h, int leftPad, int format,
                char *pImage);
RegionPtr fbCopyArea(DrawablePtr pSrcDrawable, DrawablePtr pDstDrawable, GCPtr pGC, int xIn, int yIn,
                     int widthSrc, int heightSrc, int xOut, int yOut);
RegionPtr fbCopyPlane(DrawablePtr pSrcDrawable, DrawablePtr pDstDrawable, GCPtr pGC, int xIn, int yIn,
                      int widthSrc, int heightSrc, int xOut, int yOut, unsigned long bitplane);
void fbPolyPoint(DrawablePtr pDrawable, GCPtr pGC, int mode, int npt, xPoint *pptInit);
void fbPolyLine(DrawablePtr pDrawable, GCPtr pGC, int mode, int npt, DDXPointPtr ppt);
void fbPolySegment(DrawablePtr pDrawable, GCPtr pGC, int nseg, xSegment *pseg);
void fbPolyArc(DrawablePtr pDrawable, GCPtr pGC, int narcs, xArc *parcs);
void fbImageGlyphBlt(DrawablePtr pDrawable, GCPtr pGC, int x, int y, unsigned int nglyph, CharInfoPtr *ppci,
                     pointer pglyphBase);
void fbPolyGlyphBlt(DrawablePtr pDrawable, GCPtr pGC, int x, int y, unsigned int nglyph, CharInfoPtr *ppci,
                    pointer pglyphBase);
void fbPushPixels(GCPtr pGC, PixmapPtr pBitmap, DrawablePtr pDrawable, int dx, int dy, int xOrg, int yOrg);
Bool fbChangeWindowAttributes(WindowPtr pWin, unsigned long mask);
void fbCopyWindow(WindowPtr pWin, DDXPointRec ptOldOrg, RegionPtr prgnSrc);
void fbCopyNtoN(DrawablePtr pSrcDrawable, DrawablePtr pDstDrawable, GCPtr pGC, BoxPtr pbox, int nbox, int dx,
                int dy, Bool reverse, Bool upsidedown, Pixel bitplane, void *closure);
RegionPtr fbDoCopy(DrawablePtr pSrcDrawable, DrawablePtr pDstDrawable, GCPtr pGC, int xIn, int yIn,
                   int widthSrc, int heightSrc, int xOut, int yOut, fbCopyProc copyProc, Pixel bitplane,
                   void *closure);
void fbCopyRegion(DrawablePtr pSrcDrawable, DrawablePtr pDstDrawable, GCPtr pGC, RegionPtr pDstRegion, int dx,
                  int dy, fbCopyProc copyProc, Pixel bitPlane, void *closure);
void fbAddTraps(PicturePtr pPicture, INT16 xOff, INT16 yOff, int ntrap, xTrap *traps);
void fbAddTriangles(PicturePtr pPicture, INT16 xOff, INT16 yOff, int ntri, xTriangle *tris);
void fbComposite(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                 INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width, CARD16 height);
void fbBltStip(FbStip *src, FbStride srcStride, int srcX, FbStip *dst, FbStride dstStride, int dstX, int width,
               int height, int alu, FbBits pm, int bpp);
void fbPadPixmap(PixmapPtr pPixmap);
PixmapPtr fb24_32ReformatTile(PixmapPtr pOldTile, int bitsPerPixel);
Bool fbScreenInit(ScreenPtr pScreen, pointer pbits, int xsize, int ysize, int dpix, int dpiy, int width, int bpp);
#endif
