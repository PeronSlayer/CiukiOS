/* Shared X server vocabulary: xorg-server 1.7.7 include/dix.h, dixaccess.h,
 * pixmap.h and the X protocol constants (xproto X.h) that the UXA
 * acceleration of xf86-video-intel 2.21.15 names (fx-intelops round 3).
 * Values are the pinned headers'. SPDX-License-Identifier: MIT */
#ifndef XDDX_DIX_SHIM_H
#define XDDX_DIX_SHIM_H
#include "xddx_uxa.h"
#include "resource.h"
/* dix/gc.c and dix/resource.c entry points (xddx gc_copy.c and
 * dix_resources.c): gc.h and resource.h of 1.7.7. */
GCPtr GetScratchGC(unsigned depth, ScreenPtr pScreen);
void FreeScratchGC(GCPtr pGC);
void ValidateGC(DrawablePtr pDraw, GCPtr pGC);
int dixLookupDrawable(DrawablePtr *result, XID id, ClientPtr client, Mask type_mask, Mask access_mode);
int dixLookupResourceByType(pointer *result, XID id, RESTYPE rtype, ClientPtr client, Mask access_mode);
/* pixmap.h 60-71: dixLookupDrawable type masks. */
#ifndef M_ANY
#define M_ANY (-1)
#define M_WINDOW (1 << DRAWABLE_WINDOW)
#define M_DRAWABLE_WINDOW (1 << DRAWABLE_WINDOW)
#define M_DRAWABLE_PIXMAP (1 << DRAWABLE_PIXMAP)
#define M_UNDRAWABLE_WINDOW (1 << UNDRAWABLE_WINDOW)
#endif
/* dixaccess.h 23-50. */
#ifndef DixReadAccess
#define DixReadAccess (1 << 0)
#define DixWriteAccess (1 << 1)
#define DixDestroyAccess (1 << 2)
#define DixCreateAccess (1 << 3)
#define DixGetAttrAccess (1 << 4)
#define DixSetAttrAccess (1 << 5)
#define DixListPropAccess (1 << 6)
#define DixGetPropAccess (1 << 7)
#define DixSetPropAccess (1 << 8)
#define DixGetFocusAccess (1 << 9)
#define DixSetFocusAccess (1 << 10)
#define DixListAccess (1 << 11)
#define DixAddAccess (1 << 12)
#define DixRemoveAccess (1 << 13)
#define DixHideAccess (1 << 14)
#define DixShowAccess (1 << 15)
#define DixBlendAccess (1 << 16)
#define DixGrabAccess (1 << 17)
#define DixFreezeAccess (1 << 18)
#define DixForceAccess (1 << 19)
#define DixInstallAccess (1 << 20)
#define DixUninstallAccess (1 << 21)
#define DixSendAccess (1 << 22)
#define DixReceiveAccess (1 << 23)
#define DixUseAccess (1 << 24)
#define DixManageAccess (1 << 25)
#define DixDebugAccess (1 << 26)
#define DixBellAccess (1 << 27)
#define DixPostAccess (1 << 28)
#endif
/* xproto X.h: errors, image formats, cap/clip/background values and the
 * GC component masks. */
#define BadRequest 1
#define BadValue 2
#define BadWindow 3
#define BadPixmap 4
#define BadAtom 5
#define BadCursor 6
#define BadFont 7
#define BadAccess 10
#define BadDrawable 9
#define BadColor 12
#define BadGC 13
#define BadIDChoice 14
#define BadName 15
#define BadLength 16
#define BadImplementation 17
#define XYBitmap 0
#define XYPixmap 1
#define ZPixmap 2
#define CapNotLast 0
#define CapButt 1
#define CapRound 2
#define CapProjecting 3
#define JoinMiter 0
#define JoinRound 1
#define JoinBevel 2
#define ClipByChildren 0
#define IncludeInferiors 1
#define ParentRelative 1L
#define BackgroundPixel 2L
#define BackgroundPixmap 3L
#define CWBackPixmap (1L << 0)
#define CWBackPixel (1L << 1)
#define CWBorderPixmap (1L << 2)
#define CWBorderPixel (1L << 3)
#define GCForeground (1L << 2)
#define GCBackground (1L << 3)
#define GCCapStyle (1L << 6)
#define GCJoinStyle (1L << 7)
#define GCFillRule (1L << 9)
#define GCTile (1L << 10)
#define GCStipple (1L << 11)
#define GCTileStipXOrigin (1L << 12)
#define GCTileStipYOrigin (1L << 13)
#define GCFont (1L << 14)
#define GCSubwindowMode (1L << 15)
#define GCGraphicsExposures (1L << 16)
#define GCClipXOrigin (1L << 17)
#define GCClipYOrigin (1L << 18)
#define GCClipMask (1L << 19)
#define GCDashOffset (1L << 20)
#define GCDashList (1L << 21)
#define GCArcMode (1L << 22)
#define Complex 0
#define Nonconvex 1
#define Convex 2
/* scrnintstr.h 1.7.7 203-207: CreatePixmap usage hints. */
#define CREATE_PIXMAP_USAGE_SCRATCH 1
#define CREATE_PIXMAP_USAGE_BACKING_PIXMAP 2
#define CREATE_PIXMAP_USAGE_GLYPH_PICTURE 3
/* renderproto render.h: CreatePicture/ChangePicture value masks and the
 * polygon edge modes. */
#define CPRepeat (1 << 0)
#define CPAlphaMap (1 << 1)
#define CPAlphaXOrigin (1 << 2)
#define CPAlphaYOrigin (1 << 3)
#define CPClipXOrigin (1 << 4)
#define CPClipYOrigin (1 << 5)
#define CPClipMask (1 << 6)
#define CPGraphicsExposure (1 << 7)
#define CPSubwindowMode (1 << 8)
#define CPPolyEdge (1 << 9)
#define CPPolyMode (1 << 10)
#define CPDither (1 << 11)
#define CPComponentAlpha (1 << 12)
#define CPLastBit 12
/* render/picture.h 1.7.7 67 (pixman.h precedes the server records). */
#ifdef PIXMAN_H__
#define PICT_FORMAT_COLOR(f) PIXMAN_FORMAT_COLOR(f)
#endif
#define PolyEdgeSharp 0
#define PolyEdgeSmooth 1
#define PolyModePrecise 0
#define PolyModeImprecise 1
/* unistd.h access(2) mode (intel_dri.c probes the DRI driver path). */
#ifndef R_OK
#define R_OK 4
#endif
#endif
