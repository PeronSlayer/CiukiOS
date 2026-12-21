/* Render vocabulary of the shared server: xorg-server 1.7.7 render/picture.h
 * and render/picturestr.h. The picture record itself is in xddx_dix.h.
 * fx-r300 continuation 20: PictFormatRec and PictureScreenRec are the
 * pinned records, member for member (picturestr.h 47-55, 336-397); the
 * Render picture layer (render.c, f7-family-radeon-r300.md 21.31) creates
 * them for a port that opts in (struct xddx_hooks driver_render). Members
 * whose procedures the native server does not implement (glyphs, traps,
 * indexed colormaps, windows) keep their pinned slot as a typed pointer
 * and stay NULL.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_RENDER_H
#define XDDX_RENDER_H
#include "randrstr.h"
typedef struct { xFixed vector[3]; } PictVector, *PictVectorPtr;
#define xFixedToDouble(f) ((double)(f) / 65536.0)
#define IntToxFixed(i) ((xFixed)((i) * 65536))
#define xFixed1 65536
#define PICT_TYPE_BGRA 8
#define PICT_FORMAT_RGB(f) ((f) & 0xfff)
#define PICT_b8g8r8a8 PICT_FORMAT(32,PICT_TYPE_BGRA,8,8,8,8)
#define PICT_b8g8r8x8 PICT_FORMAT(32,PICT_TYPE_BGRA,0,8,8,8)
#define SubPixelHorizontalBGR 2
#define PictFilterFast 2
#define PictFilterGood 3
#define PictFilterBest 4
#define PictFilterConvolution 5
#define RepeatNone 0
#define SourcePictTypeSolidFill 0
#define SourcePictTypeLinear 1
#define SourcePictTypeRadial 2
#define SourcePictTypeConical 3
#define SourcePictClassUnknown 0
#define SourcePictClassHorizontal 1
#define SourcePictClassVertical 2
typedef SourcePict XddxSourcePict;
typedef struct _PictureStub PictureRec;

/* picturestr.h 32-55. */
typedef struct { CARD32 pixel; CARD16 red, green, blue, alpha; } xIndexValue; /* renderproto.h */
typedef struct _DirectFormat {
    CARD16 red, redMask;
    CARD16 green, greenMask;
    CARD16 blue, blueMask;
    CARD16 alpha, alphaMask;
} DirectFormatRec;
typedef struct _IndexFormat {
    VisualID vid;
    ColormapPtr pColormap;
    int nvalues;
    xIndexValue *pValues;
    void *devPrivate;
} IndexFormatRec;
struct _PictFormatStub {
    CARD32 id;
    CARD32 format;
    unsigned char type;
    unsigned char depth;
    DirectFormatRec direct;
    IndexFormatRec index;
};
typedef struct _PictFormatStub PictFormatRec;
#define PictTypeIndexed 0 /* render.h */
#define PictTypeDirect 1

/* picturestr.h 203-397. */
typedef struct { char *alias; int alias_id; int filter_id; } PictFilterAliasRec, *PictFilterAliasPtr;
typedef int (*CreatePictureProcPtr)(PicturePtr);
typedef void (*DestroyPictureProcPtr)(PicturePtr);
typedef int (*ChangePictureClipProcPtr)(PicturePtr, int clipType, pointer value, int n);
typedef void (*DestroyPictureClipProcPtr)(PicturePtr);
typedef int (*ChangePictureTransformProcPtr)(PicturePtr, PictTransform *);
typedef int (*ChangePictureFilterProcPtr)(PicturePtr, int filter, xFixed *params, int nparams);
typedef void (*DestroyPictureFilterProcPtr)(PicturePtr);
typedef void (*ChangePictureProcPtr)(PicturePtr, Mask);
typedef void (*ValidatePictureProcPtr)(PicturePtr, Mask);
typedef void (*CompositeProcPtr)(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc,
                                 INT16 ySrc, INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width,
                                 CARD16 height);
typedef void (*XddxRenderSlotProcPtr)(void); /* a pinned slot this server leaves NULL */
/* picturestr.h 1.7.7 250-334 (fx-intelops round 3): the Render screen
 * functions a DDX's acceleration installs (xf86-video-intel 2.21.15
 * uxa.c uxa_driver_init), typed as upstream; renderproto's trapezoid. */
typedef struct { xPointFixed p1, p2; } xLineFixed;
typedef struct { xFixed top, bottom; xLineFixed left, right; } xTrapezoid;
typedef struct { unsigned int type; unsigned int class; CARD32 color; } PictSolidFill, *PictSolidFillPtr;
typedef void (*GlyphsProcPtr)(CARD8 op, PicturePtr pSrc, PicturePtr pDst, PictFormatPtr maskFormat, INT16 xSrc,
                              INT16 ySrc, int nlists, GlyphListPtr lists, GlyphPtr *glyphs);
typedef void (*CompositeRectsProcPtr)(CARD8 op, PicturePtr pDst, xRenderColor *color, int nRect, xRectangle *rects);
typedef void (*RasterizeTrapezoidProcPtr)(PicturePtr pMask, xTrapezoid *trap, int x_off, int y_off);
typedef void (*TrapezoidsProcPtr)(CARD8 op, PicturePtr pSrc, PicturePtr pDst, PictFormatPtr maskFormat, INT16 xSrc,
                                  INT16 ySrc, int ntrap, xTrapezoid *traps);
typedef void (*TrianglesProcPtr)(CARD8 op, PicturePtr pSrc, PicturePtr pDst, PictFormatPtr maskFormat, INT16 xSrc,
                                 INT16 ySrc, int ntri, xTriangle *tris);
typedef void (*TriStripProcPtr)(CARD8 op, PicturePtr pSrc, PicturePtr pDst, PictFormatPtr maskFormat, INT16 xSrc,
                                INT16 ySrc, int npoint, xPointFixed *points);
typedef void (*TriFanProcPtr)(CARD8 op, PicturePtr pSrc, PicturePtr pDst, PictFormatPtr maskFormat, INT16 xSrc,
                              INT16 ySrc, int npoint, xPointFixed *points);
typedef void (*AddTrapsProcPtr)(PicturePtr pPicture, INT16 xOff, INT16 yOff, int ntrap, xTrap *traps);
typedef void (*AddTrianglesProcPtr)(PicturePtr pPicture, INT16 xOff, INT16 yOff, int ntri, xTriangle *tris);
typedef Bool (*RealizeGlyphProcPtr)(ScreenPtr pScreen, GlyphPtr glyph);
typedef void (*UnrealizeGlyphProcPtr)(ScreenPtr pScreen, GlyphPtr glyph);
typedef struct _PictureScreen {
    PictFormatPtr formats;
    PictFormatPtr fallback;
    int nformats;
    CreatePictureProcPtr CreatePicture;
    DestroyPictureProcPtr DestroyPicture;
    ChangePictureClipProcPtr ChangePictureClip;
    DestroyPictureClipProcPtr DestroyPictureClip;
    ChangePictureProcPtr ChangePicture;
    ValidatePictureProcPtr ValidatePicture;
    CompositeProcPtr Composite;
    GlyphsProcPtr Glyphs;
    CompositeRectsProcPtr CompositeRects;
    XddxRenderSlotProcPtr DestroyWindow;   /* DestroyWindowProcPtr */
    CloseScreenProcPtr CloseScreen;
    XddxRenderSlotProcPtr StoreColors;     /* StoreColorsProcPtr */
    XddxRenderSlotProcPtr InitIndexed;
    XddxRenderSlotProcPtr CloseIndexed;
    XddxRenderSlotProcPtr UpdateIndexed;
    int subpixel;
    PictFilterPtr filters;
    int nfilters;
    PictFilterAliasPtr filterAliases;
    int nfilterAliases;
    ChangePictureTransformProcPtr ChangePictureTransform;
    ChangePictureFilterProcPtr ChangePictureFilter;
    DestroyPictureFilterProcPtr DestroyPictureFilter;
    TrapezoidsProcPtr Trapezoids;
    TrianglesProcPtr Triangles;
    TriStripProcPtr TriStrip;
    TriFanProcPtr TriFan;
    RasterizeTrapezoidProcPtr RasterizeTrapezoid;
    AddTrianglesProcPtr AddTriangles;
    AddTrapsProcPtr AddTraps;
    RealizeGlyphProcPtr RealizeGlyph;
    UnrealizeGlyphProcPtr UnrealizeGlyph;
} PictureScreenRec, *PictureScreenPtr;
/* picturestr.h 156-157: the screen's Render private. NULL while the port
 * has not opted in (render.c xddx_picture_screen). */
PictureScreenPtr xddx_picture_screen(ScreenPtr);
#define GetPictureScreenIfSet(s) xddx_picture_screen(s)
#define GetPictureScreen(s) xddx_picture_screen(s)

Bool PictureSetSubpixelOrder(ScreenPtr, int);
Bool PictureTransformPoint(PictTransformPtr, PictVectorPtr);
/* The Render entry points of picture.c, filter.c and mipict.c that the
 * server's own clients (xf86Rotate.c, the native composite service) call. */
extern ClientPtr serverClient;
PicturePtr CreatePicture(CARD32 pid, DrawablePtr, PictFormatPtr, Mask vmask, XID *vlist, ClientPtr, int *error);
PicturePtr CreateSolidPicture(CARD32 pid, xRenderColor *color, int *error);
int ChangePicture(PicturePtr, Mask vmask, XID *vlist, DevUnion *ulist, ClientPtr);
int SetPictureTransform(PicturePtr, PictTransform *);
int SetPictureFilter(PicturePtr, char *name, int len, xFixed *params, int nparams);
int SetPicturePictFilter(PicturePtr, PictFilterPtr, xFixed *params, int nparams);
PictFilterPtr PictureFindFilter(ScreenPtr, char *name, int len);
void ValidatePicture(PicturePtr);
int FreePicture(pointer value, XID pid);
void CompositePicture(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                      INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width, CARD16 height);
PictFormatPtr PictureMatchFormat(ScreenPtr, int depth, CARD32 format);
/* PictureMatchVisual for the root visual (render.c; xf86Rotate.c X1). */
PictFormatPtr xddx_root_picture_format(ScreenPtr);
Bool miComputeCompositeRegion(RegionPtr, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc,
                              INT16 ySrc, INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width,
                              CARD16 height);
Bool fbPictureInit(ScreenPtr, PictFormatPtr formats, int nformats);
/* fb/fbpict.c fbComposite and fb/fbtrap.c fbAddTraps (render.c), the fb
 * Render entry points a DDX's acceleration calls directly (UXA). */
void fbComposite(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                 INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width, CARD16 height);
void fbAddTraps(PicturePtr pPicture, INT16 x_off, INT16 y_off, int ntrap, xTrap *traps);
#endif
