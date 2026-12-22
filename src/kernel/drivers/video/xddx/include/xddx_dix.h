/* CiukiOS X server service shim shared by the DDX ports (xddx).
 * SPDX-License-Identifier: MIT
 *
 * The xf86 DDX interface headers (xf86str.h, xf86.h, vgaHW.h, xaa.h,
 * xf86Cursor.h, ...) are the unmodified xorg-server 1.7.7 files under
 * ../../xserver. This header supplies only what those files and the driver
 * take from the device-independent X server (dix, mi, fb, the X protocol
 * headers), libpciaccess and the C library. Names, layouts and values follow
 * xorg-server 1.7.7 (include/misc.h, include/scrnintstr.h, include/regionstr.h,
 * include/colormapst.h, hw/xfree86/common/compiler.h, xproto X.h/Xmd.h) and
 * libpciaccess 0.10 (pciaccess.h); only members the port reads are kept.
 * Nothing here programs hardware. */
#ifndef XDDX_DIX_H
#define XDDX_DIX_H
/* Native DDX viewport/cursor interaction (mi/mipointer.c). */
extern struct xddx_input_info { void *pointer; } inputInfo;
void miPointerGetPosition(void *, int *, int *);
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
double fabs(double);
void xddx_i2c_forget(int);
int xddx_scan_gamma(const char *, double *, int *);
#include <stdio.h>

/* ---- configuration of the X server the drivers are built for ----
 * (a driver port's own config.h supplies its PACKAGE_VERSION macros) */
#ifndef XSERVER_LIBPCIACCESS
#define XSERVER_LIBPCIACCESS 1
#endif
#define HAVE_XEXTPROTO_71 1
#define XORG_VERSION_CURRENT 10707000
#define XvExtension 1
/* include/cursor.h:58-60: alpha cursors exist in a server built with Render.
 * A port whose driver's config.h takes RENDER from xorg-server.h passes
 * -DRENDER to every source of its combined object (its build.py), so that
 * xf86CursorInfoRec has one layout in the driver and in the server role. */
#ifdef RENDER
#define ARGB_CURSOR
#endif
#define XFreeXDGA 1
#define DPMSExtension 1
#define _X_INLINE inline
#define _X_EXPORT
#define _X_ATTRIBUTE_PRINTF(a, b) __attribute__((format(printf, a, b)))
#define _X_DEPRECATED
#define _X_INTERNAL
#define fabs(x) __builtin_fabs(x) /* identical in libc/math.h */
/* rint: newlib fdlibm s_rint.c under this private name (xddx/math/rint.c,
 * in every port's shared sources; fx-xddxinteg round 2). */
double xddx_rint(double);
#define rint xddx_rint
#define _X_UNUSED __attribute__((unused))
#define _XFUNCPROTOBEGIN
#define _XFUNCPROTOEND
#define X_BIG_ENDIAN 4321
#define X_LITTLE_ENDIAN 1234
#define X_BYTE_ORDER X_LITTLE_ENDIAN
#define IMAGE_BYTE_ORDER 0 /* LSBFirst */
#define BITMAP_BIT_ORDER 0
#define LOG2_BYTES_PER_SCANLINE_PAD 2
#define MAXSCREENS 16
#define MAXFORMATS 8

/* ---- Xmd.h / X.h / misc.h ---- */
typedef uint8_t CARD8;
typedef uint16_t CARD16;
typedef uint32_t CARD32;
typedef uint64_t CARD64;
typedef int8_t INT8;
typedef int16_t INT16;
typedef int32_t INT32;
typedef int64_t INT64;
typedef CARD8 BYTE;
typedef CARD8 BOOL;
/* Xmd.h (xproto 7.0.16) bit-field suffixes of the protocol records, empty
 * off WORD64 (xf86driproto 2.1.0's request/reply records use them). */
#define B32
#define B16
typedef int Bool;
typedef void *pointer;
typedef CARD32 XID;
typedef CARD32 Atom;
typedef CARD32 Time;
typedef CARD32 Pixel;
typedef CARD32 VisualID;
typedef CARD32 Mask;
typedef unsigned short Rotation;
#define SubPixelUnknown 0
#define SubPixelHorizontalRGB 1
#define SubPixelHorizontalBGR 2
#define SubPixelVerticalRGB 3
#define SubPixelVerticalBGR 4
#define SubPixelNone 5
typedef XID Window, Drawable, Font, Pixmap, Cursor, Colormap, GContext, KeySym;
typedef unsigned char KeyCode;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#ifndef NULL
#define NULL ((void *)0)
#endif
#define None 0L
#define Success 0
#define BadValue 2
#define BadMatch 8
#define BadAlloc 11
#define BadAccess 10
#define BadImplementation 17
#define LSBFirst 0
#define MSBFirst 1
#define StaticGray 0
#define GrayScale 1
#define StaticColor 2
#define PseudoColor 3
#define TrueColor 4
#define DirectColor 5
#define DynamicClass 1
#define StaticGrayMask (1 << StaticGray)
#define GrayScaleMask (1 << GrayScale)
#define StaticColorMask (1 << StaticColor)
#define PseudoColorMask (1 << PseudoColor)
#define TrueColorMask (1 << TrueColor)
#define DirectColorMask (1 << DirectColor)
#define GXclear 0x0
#define GXand 0x1
#define GXandReverse 0x2
#define GXcopy 0x3
#define GXandInverted 0x4
#define GXnoop 0x5
#define GXxor 0x6
#define GXor 0x7
#define GXnor 0x8
#define GXequiv 0x9
#define GXinvert 0xa
#define GXorReverse 0xb
#define GXcopyInverted 0xc
#define GXorInverted 0xd
#define GXnand 0xe
#define GXset 0xf
#define ScreenSaverReset 0
#define ScreenSaverActive 1
#define SCREEN_SAVER_ON 0
#define SCREEN_SAVER_OFF 1
#define SCREEN_SAVER_FORCER 2
#define SCREEN_SAVER_CYCLE 3
#define DPMSModeOn 0
#define DPMSModeStandby 1
#define DPMSModeSuspend 2
#define DPMSModeOff 3
#define XvInputMask 0x00000001
#define XvOutputMask 0x00000002
#define XvVideoMask 0x00000004
#define XvStillMask 0x00000008
#define XvImageMask 0x00000010
#define XvPixmapMask 0x00010000
#define XvWindowMask 0x00020000
#define XvGettable 0x01
#define XvSettable 0x02
#define XvRGB 0
#define XvYUV 1
#define XvPacked 0
#define XvPlanar 1
#define XvTopToBottom 0
#define XvBottomToTop 1
#define XvBadAlloc 5 /* Xv.h */
#define DRAWABLE_WINDOW 0 /* pixmap.h */
#define DRAWABLE_PIXMAP 1
#define min(a, b) (((a) < (b)) ? (a) : (b))
#define max(a, b) (((a) > (b)) ? (a) : (b))
/* include/misc.h: signed remainder in [0,b), shared by Render and FB. */
#define modulus(a,b,d) if (((d) = (a) % (b)) < 0) (d) += (b)
#define MAXSHORT 32767
#define MINSHORT (-MAXSHORT)
#define BitmapBytePad(w) ((((w) + 31) >> 5) << 2)
/* dix/globals.c currentTime: the server time stamp, in milliseconds since
 * the platform clock started (xddx_timestamp; months stay 0). */
#define currentTime xddx_timestamp()
typedef struct { CARD32 months, milliseconds; } TimeStamp;
typedef enum {
    X_PROBED, X_CONFIG, X_DEFAULT, X_CMDLINE, X_NOTICE, X_ERROR, X_WARNING,
    X_INFO, X_NONE, X_NOT_IMPLEMENTED, X_UNKNOWN = -1
} MessageType; /* os.h */
typedef int *DevPrivateKey;
typedef struct _Private PrivateRec;
typedef struct _CallbackList *CallbackListPtr;
typedef void (*CallbackProcPtr)(CallbackListPtr *, pointer, pointer);
Bool AddCallback(CallbackListPtr *, CallbackProcPtr, pointer);
Bool DeleteCallback(CallbackListPtr *, CallbackProcPtr, pointer);
extern CallbackListPtr FlushCallback;
char *XNFprintf(const char *, ...);
typedef struct { int numerator, denominator; } XvRationalRec;
#define _printf_attribute(a, b) __attribute__((format(printf, a, b)))
#define _X_ATTRIBUTE_MALLOC
#define _X_NORETURN

/* ---- opaque dix objects the interface headers only point at ---- */
typedef struct _Screen *ScreenPtr;
typedef struct _Visual *VisualPtr;
typedef struct _DrawableStub *DrawablePtr;
typedef struct _PixmapStub *PixmapPtr;
struct _ScrnInfoRec;
typedef struct _GC *GCPtr; /* complete pinned record below */
typedef void (*BackingStoreSaveAreasProcPtr)(void);
typedef void (*BackingStoreRestoreAreasProcPtr)(void);
typedef struct _WindowStub *WindowPtr;
/* DRI1's server callback vocabulary, shared by DRI2-capable DDX drivers. */
typedef enum { VTOther, VTStack, VTMove, VTUnmap, VTMap, VTBroken } VTKind;
struct _Region;
typedef void (*WindowExposuresProcPtr)(WindowPtr, struct _Region *, struct _Region *);
typedef int (*ValidateTreeProcPtr)(WindowPtr, WindowPtr, VTKind);
typedef void (*PostValidateTreeProcPtr)(WindowPtr, WindowPtr, VTKind);
typedef void (*ClipNotifyProcPtr)(WindowPtr, int, int);
typedef Bool (*DestroyWindowProcPtr)(WindowPtr);
/* xproto X11/Xdefs.h (the X server's OSTimePtr and handler types):
 * "typedef struct timeval **OSTimePtr;" and
 * "typedef void (*BlockHandlerProcPtr)(pointer, OSTimePtr, pointer);".
 * xorg-server 1.7.7 dix.h/dixutils.c: the one block/wakeup handler registry
 * of the server (xddx/events.c), shared by the KMS DDX drivers (nouveau's and
 * ATI's drmmode wakeup handlers) and the historical DRI server
 * (DRIBlockHandler, DRIWakeupHandler). */
struct timeval;
typedef struct timeval **OSTimePtr;
typedef void (*BlockHandlerProcPtr)(pointer, OSTimePtr, pointer);
typedef void (*WakeupHandlerProcPtr)(pointer, int, pointer);
Bool RegisterBlockAndWakeupHandlers(BlockHandlerProcPtr, WakeupHandlerProcPtr, pointer);
void RemoveBlockAndWakeupHandlers(BlockHandlerProcPtr, WakeupHandlerProcPtr, pointer);
typedef CARD32 (*ReadMemoryProcPtr)(const void *, int);
typedef void (*WriteMemoryProcPtr)(void *, CARD32, int);
#define xFixedToInt(f) (int)((f) >> 16)   /* render/picture.h 1.7.7: pixman_fixed_to_int, pixman_fixed_frac */
#define xFixedFrac(f) ((f) & 0xffff)
#define SubPixelVerticalRGB 3
#define SubPixelVerticalBGR 4
#define PICT_a2r10g10b10 PICT_FORMAT(32,2,2,10,10,10)
#define PICT_x2r10g10b10 PICT_FORMAT(32,2,0,10,10,10)
#define PICT_a2b10g10r10 PICT_FORMAT(32,3,2,10,10,10)
#define PICT_x2b10g10r10 PICT_FORMAT(32,3,0,10,10,10)

/* dixstruct.h ClientRec and cursorstr.h CursorBits/CursorRec (xorg-server
 * 1.7.7 member order; only the members a port reads). One definition for
 * every port: fx-svga round 2 (xf86-video-vmware vmwarecurs.c, vmwarectrl.c)
 * and fx-ddxsis (xf86-video-sis sis_cursor.c, sis_utility.c), unified in
 * fx-svga round 4. `argb` is unconditional (upstream: under ARGB_CURSOR)
 * because sis_cursor.c reads it outside that guard; it stays the last
 * member, so a port's layout is the same with or without RENDER. */
typedef struct _ClientStub {
    int index;
    pointer requestBuffer;
    Bool swapped;
    XID errorValue;
    int sequence;
    int noClientException;
    unsigned int req_len;
    /* fx-intelops round 3: dixstruct.h ClientRec devPrivates (1.7.7 keeps it
     * after the members above; xf86-video-intel uxa/intel_dri.c keys its
     * per-client swap state on it). Last member. */
    PrivateRec *devPrivates;
} ClientRec, *ClientPtr;
typedef struct _ColormapStub *ColormapPtr;
typedef struct _CursorBits {
    unsigned char *source, *mask;
    Bool emptyMask;
    unsigned short width, height, xhot, yhot;
    int refcnt;
    CARD32 *argb;
} CursorBits, *CursorBitsPtr;
typedef CursorBits XddxCursorBits; /* retained-upload views use the one layout */
typedef struct _CursorStub {
    CursorBitsPtr bits;
    unsigned short foreRed, foreGreen, foreBlue, backRed, backGreen, backBlue;
    int refcnt;
} CursorRec, *CursorPtr;
typedef struct _PictureStub *PicturePtr;
typedef struct _XvPortRec *XvPortPtr;
typedef struct _XvAdaptor *XvAdaptorPtr;
typedef struct _XvImage *XvImagePtr;
pointer exaGetPixmapDriverPrivate(PixmapPtr);
typedef struct _Font *FontPtr; /* fontsproto 2.1.0 font.h */
typedef struct _CharInfo *CharInfoPtr; /* font.h */
typedef struct _GlyphStub *GlyphPtr;
typedef struct _GlyphListStub *GlyphListPtr;
typedef struct _PictFormatStub *PictFormatPtr;
/* Render protocol operations and packed pixman format codes (picture.h). */
#define PICT_FORMAT(bpp,type,a,r,g,b) (((bpp)<<24)|((type)<<16)|((a)<<12)|((r)<<8)|((g)<<4)|(b))
#define PICT_TYPE_A 1
#define PICT_TYPE_ARGB 2
#define PICT_TYPE_ABGR 3
#define PICT_FORMAT_TYPE(f) (((f)>>16)&255)
#define PICT_FORMAT_BPP(f) ((f)>>24)
#define PICT_FORMAT_A(f) (((f)>>12)&15)
#define PICT_FORMAT_R(f) (((f)>>8)&15)
#define PICT_FORMAT_G(f) (((f)>>4)&15)
#define PICT_FORMAT_B(f) ((f)&15)
#define RepeatNormal 1
#define RepeatPad 2
#define RepeatReflect 3
#define PictOpDisjointClear 16
#define PictOpDisjointSrc 17
#define PictOpDisjointDst 18
#define PictOpConjointClear 32
#define PictOpConjointSrc 33
#define PictOpConjointDst 34
#define PictOpClear 0
#define PictOpSrc 1
#define PictOpDst 2
#define PictOpOver 3
#define PictOpOverReverse 4
#define PictOpIn 5
#define PictOpInReverse 6
#define PictOpOut 7
#define PictOpOutReverse 8
#define PictOpAtop 9
#define PictOpAtopReverse 10
#define PictOpXor 11
#define PictOpAdd 12
#define PictOpSaturate 13
#define PICT_a8r8g8b8 PICT_FORMAT(32,2,8,8,8,8)
#define PICT_x8r8g8b8 PICT_FORMAT(32,2,0,8,8,8)
#define PICT_a8b8g8r8 PICT_FORMAT(32,3,8,8,8,8)
#define PICT_x8b8g8r8 PICT_FORMAT(32,3,0,8,8,8)
#define PICT_r5g6b5 PICT_FORMAT(16,2,0,5,6,5)
#define PICT_b5g6r5 PICT_FORMAT(16,3,0,5,6,5)
#define PICT_a1r5g5b5 PICT_FORMAT(16,2,1,5,5,5)
#define PICT_x1r5g5b5 PICT_FORMAT(16,2,0,5,5,5)
#define PICT_a1b5g5r5 PICT_FORMAT(16,3,1,5,5,5)
#define PICT_x1b5g5r5 PICT_FORMAT(16,3,0,5,5,5)
#define PICT_a4r4g4b4 PICT_FORMAT(16,2,4,4,4,4)
#define PICT_a4b4g4r4 PICT_FORMAT(16,3,4,4,4,4)
#define PICT_x4r4g4b4 PICT_FORMAT(16,2,0,4,4,4)
#define PICT_x4b4g4r4 PICT_FORMAT(16,3,0,4,4,4)
#define PICT_a8 PICT_FORMAT(8,1,8,0,0,0)
#define PICT_a4 PICT_FORMAT(4,1,4,0,0,0)
#define PICT_a1 PICT_FORMAT(1,1,1,0,0,0)
#define PICT_r8g8b8 PICT_FORMAT(24,2,0,8,8,8)
#define PICT_b8g8r8 PICT_FORMAT(24,3,0,8,8,8)
typedef uint32_t PictFormatShort;
typedef int32_t xFixed;
/* render/picture.h 1.7.7: PictTransform is pixman's transform. A unit that
 * includes pixman.h first (xf86-video-intel's UXA, fx-intelops round 3)
 * uses pixman's records; the others get the same layouts here. */
#ifndef PIXMAN_H__
struct pixman_transform { xFixed matrix[3][3]; };
#endif
typedef struct pixman_transform PictTransform, *PictTransformPtr;
/* xorg-server 1.7.7 render/picturestr.h: filter indices and PictFilterRec
 * (fx-r300 continuation 20: the record the Render picture layer keeps). */
#define PictFilterNearest 0
#define PictFilterBilinear 1
#ifdef PIXMAN_H__
#define pict_f_vector pixman_f_vector       /* picturestr.h 1.7.7 59-60 */
#define pict_f_transform pixman_f_transform
#else
struct pict_f_transform { double m[3][3]; };
#endif
typedef Bool (*PictFilterValidateParamsProcPtr)(ScreenPtr pScreen, int id, xFixed *params, int nparams,
                                                int *width, int *height);
typedef struct {
    char *name;
    int id;
    PictFilterValidateParamsProcPtr ValidateParams;
    int width, height;
} PictFilterRec, *PictFilterPtr;
typedef struct _damage *DamagePtr; /* miext/damage/damage.h (opaque here) */
typedef struct _DeviceIntStub *DeviceIntPtr;
typedef struct _InputInfoStub *InputInfoPtr;
typedef struct _PropertyStub *PropertyPtr;
typedef struct _xEventStub *xEventPtr;
typedef struct _xEventStub xEvent;
typedef struct _NewClientInfoStub NewClientInfoRec;
typedef struct _SpriteStub *SpritePtr;
typedef union _DevUnion { pointer ptr; long val; unsigned long uval; pointer (*fptr)(void); } DevUnion;
typedef struct { short x, y; } xPoint;
/* include/miscstruct.h: DDX points are the protocol point type itself. */
typedef xPoint DDXPointRec, *DDXPointPtr;
typedef struct { short x, y; unsigned short width, height; } xRectangle, *xRectanglePtr;
typedef struct { short x1, y1, x2, y2; } xSegment;
typedef struct { short x, y; unsigned short width, height; short angle1, angle2; } xArc;
typedef struct { CARD16 red, green, blue, alpha; } xRenderColor;
typedef struct { INT32 x, y; } xPointFixed;
typedef struct { INT32 l, r, y; } xSpanFix;
typedef struct { xSpanFix top, bot; } xTrap;
typedef struct { xPointFixed p1, p2, p3; } xTriangle;
typedef struct { INT16 x, y; CARD16 width, height; } xGlyphInfoStub;
/* regionstr.h 1.7.7: typedef pixman_box16_t BoxRec (same rule as above). */
#ifndef PIXMAN_H__
struct pixman_box16 { short x1, y1, x2, y2; };
#endif
typedef struct pixman_box16 BoxRec, *BoxPtr;
typedef struct _RegData { long size, numRects; } RegDataRec, *RegDataPtr;
typedef struct _Region { BoxRec extents; RegDataPtr data; } RegionRec, *RegionPtr;
#define NullBox ((BoxPtr)0)
/* xorg-server 1.7.7 render/picturestr.h SourcePict and PictureRec, member
 * for member (fx-r300 continuation 20: the Render picture layer, render.c,
 * creates, validates and frees these; the DDX ports read them). The tag
 * keeps the earlier stub's name, so every port's declarations stay. */
typedef struct { xFixed x; xRenderColor color; } PictGradientStop, *PictGradientStopPtr;
typedef struct { xFixed x, y, radius; } PictCircle, *PictCirclePtr;
typedef union _XddxSourcePict {
    unsigned int type;
    struct { unsigned int type; unsigned int class; CARD32 color; } solidFill;
    struct { unsigned int type; unsigned int class; int nstops; PictGradientStopPtr stops; int stopRange;
             CARD32 *colorTable; int colorTableSize; } gradient;
    struct { unsigned int type; unsigned int class; int nstops; PictGradientStopPtr stops; int stopRange;
             CARD32 *colorTable; int colorTableSize; xPointFixed p1, p2; } linear;
    struct { unsigned int type; unsigned int class; int nstops; PictGradientStopPtr stops; int stopRange;
             CARD32 *colorTable; int colorTableSize; PictCircle c1, c2; double cdx, cdy, dr, A; } radial;
    struct { unsigned int type; unsigned int class; int nstops; PictGradientStopPtr stops; int stopRange;
             CARD32 *colorTable; int colorTableSize; xPointFixed center; xFixed angle; } conical;
} SourcePict, *SourcePictPtr;
struct _PictureStub {
    DrawablePtr pDrawable;
    PictFormatPtr pFormat;
    PictFormatShort format;
    int refcnt;
    CARD32 id;
    PicturePtr pNext;
    unsigned int repeat : 1;
    unsigned int graphicsExposures : 1;
    unsigned int subWindowMode : 1;
    unsigned int polyEdge : 1;
    unsigned int polyMode : 1;
    unsigned int freeCompClip : 1;
    unsigned int clientClipType : 2;
    unsigned int componentAlpha : 1;
    unsigned int repeatType : 2;
    unsigned int unused : 21;
    PicturePtr alphaMap;
    DDXPointRec alphaOrigin;
    DDXPointRec clipOrigin;
    pointer clientClip;
    Atom dither;
    unsigned long stateChanges;
    unsigned long serialNumber;
    RegionPtr pCompositeClip;
    PrivateRec *devPrivates;
    PictTransform *transform;
    int filter;
    xFixed *filter_params;
    int filter_nparams;
    SourcePictPtr pSourcePict;
};
void DamageDamageRegion(DrawablePtr, RegionPtr);
/* scrnintstr.h (fx-svga round 2): the two screen functions a driver wraps
 * to exclude its hardware cursor from framebuffer reads (xf86-video-vmware
 * vmwarecurs.c vmwareCursorHookWrappers). */
typedef void (*GetImageProcPtr)(DrawablePtr, int sx, int sy, int w, int h, unsigned int format,
                                unsigned long planeMask, char *pdstLine);
typedef void (*CopyWindowProcPtr)(WindowPtr, DDXPointRec ptOldOrg, RegionPtr prgnSrc);
/* scrnintstr.h 1.7.7 (fx-intelops round 3: the screen functions UXA wraps). */
typedef void (*GetSpansProcPtr)(DrawablePtr, int wMax, DDXPointPtr ppt, int *pwidth, int nspans,
                                char *pdstStart);
typedef Bool (*CreateGCProcPtr)(GCPtr);
typedef Bool (*ChangeWindowAttributesProcPtr)(WindowPtr, unsigned long mask);
typedef RegionPtr (*BitmapToRegionProcPtr)(PixmapPtr);
/* The pinned MI region API (mi/miregion.c over the vendored pixman 16-bit
 * algorithm, fx-ddxintel) replaces the earlier extent-only REGION_* macros
 * (also fx-svga round 2's xddx_region_equal). */
#include "native_regions.h"
CARD32 xddx_time(void);
TimeStamp xddx_timestamp(void);

/* The complete pinned GC, GCFuncs and GCOps records are shared by every
 * native port. Their presence does not imply a full X client renderer. */
#define GCFunction (1u << 0)
#define GCPlaneMask (1u << 1)
#define GCLineWidth (1u << 4)
#define GCLineStyle (1u << 5)
#define GCFillStyle (1u << 8)
#define FillSolid 0
#define FillTiled 1
#define FillStippled 2
#define FillOpaqueStippled 3
#define LineSolid 0
#define CoordModeOrigin 0
#define CoordModePrevious 1
#include "native_gcstruct.h"
void miZeroPolyArc(DrawablePtr,GCPtr,int,xArc *);
void miPolyPoint(DrawablePtr,GCPtr,int,int,DDXPointPtr);
void miPolyArc(DrawablePtr,GCPtr,int,xArc *);
void XAAMoveDWORDS(CARD32 *,const CARD32 *,int);
GCOps *XAAGetFallbackOps(void);

typedef struct _Visual {
    VisualID vid;
    short class, bitsPerRGBValue, ColormapEntries, nplanes;
    unsigned long redMask, greenMask, blueMask;
    int offsetRed, offsetGreen, offsetBlue;
} VisualRec;
typedef Bool (*CloseScreenProcPtr)(int, ScreenPtr);
typedef Bool (*SaveScreenProcPtr)(ScreenPtr, int);
typedef void (*ScreenBlockHandlerProcPtr)(int, pointer, pointer, pointer);
/* BlockHandlerProcPtr, WakeupHandlerProcPtr and their registry: declared
 * once above (OSTimePtr = struct timeval **). */
void xddx_noop_block(pointer, struct timeval **, pointer);
void AddGeneralSocket(int);
void RemoveGeneralSocket(int);
typedef void (*ScreenWakeupHandlerProcPtr)(int, pointer, unsigned long, pointer);
/* VTKind, the DRI1 window callback types and OSTimePtr: declared once above. */
#define XDDX_LEGACY_PRIVATES 16u
typedef Bool (*CreateScreenResourcesProcPtr)(ScreenPtr);
/* Pinned pixmapstr.h layout, with COMPOSITE disabled in this profile. */
typedef struct _DrawableStub {
    unsigned char type, class, depth, bitsPerPixel;
    XID id;
    short x, y;
    unsigned short width, height;
    ScreenPtr pScreen;
    unsigned long serialNumber;
} DrawableRec;
/* Private native window view shared by old DRI and current DDX consumers.
 * The historic DevUnion slots are distinct from 1.7.7's keyed DIX privates. */
struct _WindowStub {
    DrawableRec drawable;
    RegionRec clipList;
    DevUnion legacyPrivates[XDDX_LEGACY_PRIVATES];
    WindowPtr parent, firstChild, nextSib;
    Bool viewable;
    Mask eventMask;
    struct _WindowOpt *optional; /* windowstr.h WindowOptPtr (record: fbmi/native_fbmi.h) */
    /* fx-intelops round 3: windowstr.h 1.7.7 WindowRec background/border
     * (PixUnion), backgroundState/borderIsPixel and borderClip, read by
     * the UXA acceleration of xf86-video-intel 2.21.15 (uxa.c
     * uxa_change_window_attributes, uxa-accel.c uxa_paint_window).
     * Last members. */
    PixUnion background, border;
    unsigned backgroundState : 2;
    unsigned borderIsPixel : 1;
    RegionRec borderClip;
    /* fx-intelops round 3: the windowstr.h 1.7.7 WindowRec members the fb/mi
     * GC layer reads (third_party/xorg-server-headers/ciuki/fbmi: micopy.c
     * miDoCopy, miexpose.c miHandleExposures, window.c
     * NotClippedByChildren). Last members. */
    RegionRec winSize;
    pointer backStorage;
    unsigned realized : 1;
    /* fx-intelops round 4 item 3: windowstr.h 1.7.7 WindowRec devPrivates
     * (line 131): the keyed DIX privates hw/xfree86/dri/dri.c
     * (DRI_WINDOW_PRIV, dixLookupPrivate/dixSetPrivate on
     * &pWin->devPrivates) and fb's fbGetWindowPixmap use. Last member. */
    PrivateRec *devPrivates;
};
/* window.h 1.7.7 63-66: TraverseTree visitor results (dri.c DRITreeTraversal). */
#define WT_STOPWALKING 0
#define WT_WALKCHILDREN 1
#define WT_DONTWALKCHILDREN 2
#define WT_NOMATCH 3
/* globals.h 1.7.7 line 22: the root window of each screen (NULL: none). */
extern WindowPtr WindowTable[MAXSCREENS];
struct _PixmapStub {
    DrawableRec drawable;
    PrivateRec *devPrivates;
    int refcnt;
    int devKind;
    DevUnion devPrivate;
    unsigned usage_hint;
};
typedef struct _PixmapStub PixmapRec;
typedef PixmapPtr (*CreatePixmapProcPtr)(ScreenPtr, int, int, int, unsigned);
typedef Bool (*DestroyPixmapProcPtr)(PixmapPtr);
typedef PixmapPtr (*GetScreenPixmapProcPtr)(ScreenPtr);
typedef Bool (*ModifyPixmapHeaderProcPtr)(PixmapPtr, int width, int height, int depth, int bitsPerPixel,
                                          int devKind, pointer pPixData);
typedef struct _Screen {
    int myNum;
    short width, height, mmWidth, mmHeight;
    short numVisuals;
    VisualPtr visuals;
    unsigned char rootDepth;
    CloseScreenProcPtr CloseScreen;
    SaveScreenProcPtr SaveScreen;
    CreateScreenResourcesProcPtr CreateScreenResources;
    /* dix BlockHandler/WakeupHandler chain (miScreenInit installs no-ops;
     * xf86-video-tdfx wraps BlockHandler for its Xv timer). */
    ScreenBlockHandlerProcPtr BlockHandler;
    ScreenWakeupHandlerProcPtr WakeupHandler;
    pointer blockData, wakeupData;
    GetScreenPixmapProcPtr GetScreenPixmap;
    ModifyPixmapHeaderProcPtr ModifyPixmapHeader;
    CreatePixmapProcPtr CreatePixmap;
    DestroyPixmapProcPtr DestroyPixmap;
    PrivateRec *devPrivates;
    PixmapPtr pScratchPixmap;
    unsigned int totalPixmapSize;
    pointer devPrivate;
    PixmapRec pixmap; /* fb's screen pixmap (fbScreenInit) */
    /* fb's fbGetImage and fbCopyWindow (fbScreenInit): registrations a
     * driver may wrap (fx-svga round 2). Last members. */
    GetImageProcPtr GetImage;
    CopyWindowProcPtr CopyWindow;
    PixmapPtr (*GetWindowPixmap)(WindowPtr);
    pointer randr_private;
    pointer shadow_private;
    int subpixel_order; /* native display metadata, no Render protocol object */
    RegionPtr (*BitmapToRegion)(PixmapPtr);
    /* scrnintstr.h SourceValidate (miCompositeSourceValidate calls it when
     * set; the native server sets none: no backing store or composite). */
    void (*SourceValidate)(DrawablePtr, int x, int y, int width, int height);
    DevUnion legacyPrivates[XDDX_LEGACY_PRIVATES];
    WindowExposuresProcPtr WindowExposures;
    ValidateTreeProcPtr ValidateTree;
    PostValidateTreeProcPtr PostValidateTree;
    ClipNotifyProcPtr ClipNotify;
    Bool (*SetCursorPosition)(ScreenPtr, int, int, Bool);
    /* fx-intelops round 3: scrnintstr.h 1.7.7 GetSpans, CreateGC and
     * ChangeWindowAttributes, the screen functions xf86-video-intel's UXA
     * wraps (uxa.c uxa_driver_init) beside GetImage, CopyWindow and
     * BitmapToRegion above. Last members. */
    GetSpansProcPtr GetSpans;
    CreateGCProcPtr CreateGC;
    ChangeWindowAttributesProcPtr ChangeWindowAttributes;
    /* scrnintstr.h 1.7.7 QueryBestSize (fb/fbscreen.c fbScreenInit installs
     * fbQueryBestSize; dix/gc.c CreateDefaultTile calls it). Last member. */
    void (*QueryBestSize)(int, unsigned short *, unsigned short *, ScreenPtr);
    /* scrnintstr.h 1.7.7 UnrealizeFont (dix/dixfonts.c CloseFont asks every
     * screen; the native server installs none). Last member. */
    Bool (*UnrealizeFont)(ScreenPtr, FontPtr);
    /* fx-intelops round 4 item 3: scrnintstr.h 1.7.7 DestroyWindow (139,
     * 489), wrapped by hw/xfree86/dri/dri.c DRIDestroyWindow. Last member. */
    Bool (*DestroyWindow)(WindowPtr);
} ScreenRec;
/* fx-vialand: DestroyWindowProcPtr (fx-intelops round 4 item 3 placed its
 * typedef here) is declared once, above with the other DRI1 callback types
 * (fx-chromefin); a repeated typedef is a C11 feature and gnu99 DDX units
 * (SiS) reject it. */
typedef struct { ScreenPtr screens[MAXSCREENS]; int numScreens; } ScreenInfo;
typedef struct { unsigned short red, green, blue; } LOCO;
typedef struct { CARD8 depth, bitsPerPixel, scanlinePad; } PixmapFormatRec, *PixmapFormatPtr;
typedef struct _miPointerScreenFuncRec *miPointerScreenFuncPtr;
typedef struct { CARD16 red, green, blue, pad; } xColorItemStub;
typedef int (*ProcFunctionPtr)(ClientPtr);
typedef struct _OsTimerRec *OsTimerPtr;
typedef CARD32 (*OsTimerCallback)(OsTimerPtr, CARD32, pointer);
#define TimerAbsolute (1 << 0)
#define TimerForceOld (1 << 1)
Bool TimerForce(OsTimerPtr);
void TimerCancel(OsTimerPtr);
void TimerFree(OsTimerPtr);
void TimerCheck(void);
OsTimerPtr TimerSet(OsTimerPtr, int, CARD32, OsTimerCallback, pointer);

/* X server 1.7.7 os-support/xf86_OSproc.h AGP ABI. */
typedef struct _AgpInfo {
    CARD32 bridgeId, agpMode;
    unsigned long base, size, totalPages, systemPages, usedPages;
} AgpInfo, *AgpInfoPtr;
Bool xf86AgpGARTSupported(void);
AgpInfoPtr xf86GetAGPInfo(int);
Bool xf86AcquireGART(int);
Bool xf86ReleaseGART(int);
int xf86AllocateGARTMemory(int, unsigned long, int, unsigned long *);
Bool xf86DeallocateGARTMemory(int, int);
Bool xf86BindGARTMemory(int, int, unsigned long);
Bool xf86UnbindGARTMemory(int, int);
Bool xf86GARTCloseScreen(int);
void dixFreePrivates(PrivateRec *);

/* ---- libpciaccess ---- */
typedef uint64_t pciaddr_t;
struct pci_mem_region {
    void *memory;
    pciaddr_t bus_addr, base_addr, size;
    unsigned is_IO : 1, is_prefetchable : 1, is_64 : 1;
};
struct pci_device {
    uint16_t domain;
    uint8_t bus, dev, func;
    uint16_t vendor_id, device_id, subvendor_id, subdevice_id;
    uint32_t device_class;
    uint8_t revision;
    struct pci_mem_region regions[6];
    pciaddr_t rom_size;
    int irq;
    intptr_t user_data;
    int vgaarb_rsrc;
};
#define PCI_DEV_MAP_FLAG_WRITABLE (1U << 0)
#define PCI_DEV_MAP_FLAG_WRITE_COMBINE (1U << 1)
#define PCI_DEV_MAP_FLAG_CACHABLE (1U << 2)
/* pciaccess.h 0.10: the device table a driver's DriverRec offers PciProbe. */
#define PCI_MATCH_ANY (~0U)
struct pci_id_match {
    uint32_t vendor_id, device_id, subvendor_id, subdevice_id;
    uint32_t device_class, device_class_mask;
    intptr_t match_data;
};
struct pci_device *pci_device_get_parent_bridge(struct pci_device *);
struct pci_device *pci_device_find_by_slot(uint32_t, uint32_t, uint32_t, uint32_t);
int pci_device_map_range(struct pci_device *, pciaddr_t base, pciaddr_t size, unsigned flags, void **addr);
int pci_device_map_legacy(struct pci_device *, pciaddr_t base, pciaddr_t size, unsigned flags, void **addr);
int pci_device_unmap_legacy(struct pci_device *, void *memory, pciaddr_t size);
int pci_device_unmap_range(struct pci_device *, void *memory, pciaddr_t size);
int pci_device_read_rom(struct pci_device *, void *buffer);
int pci_device_has_kernel_driver(struct pci_device *);
/* xddx.md "Video BIOS image" (fx-gap61 mach64ddx2): the initialised video
 * BIOS image a driver copies from the int10 view (BIOSseg << 4) when the vbe
 * module is loaded. Native profile: the platform rom service supplies it;
 * validated as the drivers validate the int10 copy (55h AAh, nonzero size
 * byte); returns the image size (byte 2 * 512, at most max) or 0. */
unsigned int xddx_video_bios(void *scrn, unsigned char *bios, unsigned int max);
int pci_device_cfg_read_u8(struct pci_device *, uint8_t *, pciaddr_t);
int pci_device_cfg_read(struct pci_device *, void *, pciaddr_t, pciaddr_t, pciaddr_t *);
int pci_device_cfg_write(struct pci_device *, const void *, pciaddr_t, pciaddr_t, pciaddr_t *);
struct pci_device *xddx_host_bridge(void);
int pci_device_cfg_read_u32(struct pci_device *, uint32_t *, pciaddr_t);
int pci_device_cfg_write_u32(struct pci_device *, uint32_t, pciaddr_t);
int pci_device_cfg_write_bits(struct pci_device *, uint32_t mask, uint32_t value, pciaddr_t);
int pci_device_has_kernel_driver(struct pci_device *);
/* dixLookupPrivate and friends: the pinned dix/privates.c (native_privates.h). */
struct timeval;
int xddx_gettimeofday(struct timeval *);
#define X_GETTIMEOFDAY(t) xddx_gettimeofday(t)
int xddx_scan_float(const char *,float *);
int strcmp(const char *,const char *);

/* ---- compiler.h: every device access is one platform service call ----
 * xf86 compiler.h implements these as inline port instructions and direct
 * dereferences. The port routes them through the services of the CiukiOS
 * lease that owns the device (and the register model on the host). Width and
 * order of each access are unchanged. */
unsigned xddx_inb(unsigned long port);
void xddx_outb(unsigned long port, unsigned value);
unsigned xddx_inw(unsigned long port);
void xddx_outw(unsigned long port, unsigned value);
unsigned xddx_inl(unsigned long port);
void xddx_outl(unsigned long port, unsigned value);
CARD32 xddx_mmio_read(const void *base, unsigned long offset, unsigned width);
void xddx_mmio_write(void *base, unsigned long offset, unsigned width, CARD32 value);
#define inb(port) ((unsigned char)xddx_inb(port))
#define outb(port, value) xddx_outb((port), (unsigned char)(value))
#define inw(port) ((unsigned short)xddx_inw(port))
#define outw(port, value) xddx_outw((port), (unsigned short)(value))
#define inl(port) ((unsigned int)xddx_inl(port))
#define outl(port, value) xddx_outl((port), (unsigned int)(value))
#define MMIO_IN8(base, offset) ((CARD8)xddx_mmio_read((base), (offset), 8))
#define MMIO_IN16(base, offset) ((CARD16)xddx_mmio_read((base), (offset), 16))
#define MMIO_IN32(base, offset) xddx_mmio_read((base), (offset), 32)
#define MMIO_OUT8(base, offset, value) xddx_mmio_write((base), (offset), 8, (CARD8)(value))
#define MMIO_OUT16(base, offset, value) xddx_mmio_write((base), (offset), 16, (CARD16)(value))
#define MMIO_OUT32(base, offset, value) xddx_mmio_write((base), (offset), 32, (CARD32)(value))
#define MMIO_MOVE32(base, offset, val) MMIO_OUT32(base, offset, val) /* compiler.h, i386 */
#define mem_barrier() ((void)0)
#define write_mem_barrier() ((void)0)
#define slowbcopy_tobus(src, dst, count) xddx_bus_copy((dst), (src), (count))
#define slowbcopy_frombus(src, dst, count) xddx_bus_copy((dst), (src), (count))
#define xf86SlowBcopy(src, dst, count) xddx_bus_copy((dst), (src), (count))
void xddx_bus_copy(void *dst, const void *src, int count);

/* ---- os.h / C library ---- */
void *xddx_alloc(unsigned long bytes, int zero);
void *xddx_realloc(void *old, unsigned long bytes);
void xddx_free(void *);
#define xalloc(n) xddx_alloc((n), 0)
#define xcalloc(n, s) xddx_alloc((unsigned long)(n) * (s), 1)
#define xnfcalloc(n, s) xddx_alloc((unsigned long)(n) * (s), 1)
#define xnfalloc(n) xddx_alloc((n), 0)
#define xrealloc(p, n) xddx_realloc((p), (n))
#define xnfrealloc(p, n) xddx_realloc((p), (n))
#define xfree(p) xddx_free(p)
#define Xalloc(n) xddx_alloc((n), 0)
#define Xfree(p) xddx_free(p)
#define DebugF(...) ((void)0) /* os.h without DEBUG */
/* The C library allocator over the same X server heap, for drivers that
 * follow xorg-server 1.13's removal of xalloc/xfree and mix both (a port's
 * config.h maps malloc/calloc/realloc/free to these). */
void *xddx_malloc(size_t bytes);
void *xddx_calloc(size_t count, size_t bytes);
void *xddx_realloc_c(void *old, size_t bytes);
/* os.h xstrdup/xnfstrdup (os/utils.c Xstrdup, XNFstrdup): a copy on the X
 * server heap, NULL for NULL (fx-svga round 2). */
char *xddx_strdup(const char *);
#define xstrdup(s) xddx_strdup(s)
#define xnfstrdup(s) xddx_strdup(s)
/* xf86_OSproc.h: drivers bracket an index/value register pair against the
 * SIGIO input handler (xf86-video-vmware vmwareReadReg/vmwareWriteReg).
 * CiukiOS delivers no input from a signal handler: every entry into a port
 * runs under the presenter's lock, so there is nothing to block. */
int xf86BlockSIGIO(void);
void xf86UnblockSIGIO(int);
/* xf86_OSproc.h */
#define VIDMEM_FRAMEBUFFER 0x01
#define VIDMEM_MMIO 0x02
#define VIDMEM_MMIO_32BIT 0x04
#define VIDMEM_READSIDEEFFECT 0x08
#define VIDMEM_SPARSE 0x10
#define VIDMEM_READONLY 0x20
void xf86UnMapVidMem(int screenNum, pointer base, unsigned long size);
void ErrorF(const char *format, ...) _X_ATTRIBUTE_PRINTF(1, 2);
void FatalError(const char *format, ...) _X_ATTRIBUTE_PRINTF(1, 2);
/* fx-intelops round 3 (xserver.c): os.h LogVMessageVerb/LogMessage, dix.h
 * SaveScreens, xf86.h xf86LoadKernelModule, the later servers' exported
 * xf86getBoolValue (1.7.7 xf86Option.c GetBoolValue) and the server's libc
 * rand. */
void LogVMessageVerb(MessageType type, int verb, const char *format, va_list args);
void LogMessage(MessageType type, const char *format, ...) _X_ATTRIBUTE_PRINTF(2, 3);
int SaveScreens(int on, int mode);
int xf86LoadKernelModule(const char *name);
Bool xf86getBoolValue(Bool *val, const char *str);
int xddx_rand(void);
void xddx_qsort(void *data, size_t n, size_t size, int (*compare)(const void *, const void *));
Atom MakeAtom(const char *string, unsigned length, Bool makeit);
const char *NameForAtom(Atom atom);
void NoopDDA(void); /* dix.h */
void UpdateCurrentTime(void); /* dix.h */
PixmapPtr GetScratchPixmapHeader(ScreenPtr,int,int,int,int,int,void *);
void FreeScratchPixmapHeader(PixmapPtr);
void SetTimeSinceLastInputEvent(void); /* os.h: the screen saver timer */
/* servermd.h PixmapBytePad with the server's 32-bit scanline pad and its
 * default pixmap formats (depth 1 -> 1 bpp, 4 and 8 -> 8, 15 and 16 -> 16,
 * 24 and 32 -> 32 bpp). */
int xddx_pixmap_byte_pad(int width, int depth);
#define PixmapBytePad(w, d) xddx_pixmap_byte_pad((int)(w), (int)(d))
#define MAKE_ATOM(a) MakeAtom(a, sizeof(a) - 1, TRUE)
/* Delays are a platform service (and are counted by the host model). */
int xddx_usleep(unsigned int microseconds);
#define usleep xddx_usleep

/* ---- globals.h, mi, fb, micmap ---- */
extern ScreenInfo screenInfo;
extern unsigned long serverGeneration;
extern Bool noXvExtension, noPanoramiXExtension, noRenderExtension;
extern int monitorResolution;
void miClearVisualTypes(void);
Bool miSetVisualTypes(int depth, int visuals, int bitsPerRGB, int preferredVis);
Bool miSetPixmapDepths(void);
int miGetDefaultVisualMask(int depth);
Bool miCreateDefColormap(ScreenPtr);
void miInitializeBackingStore(ScreenPtr);
Bool miDCInitialize(ScreenPtr, miPointerScreenFuncPtr);
Bool fbScreenInit(ScreenPtr, pointer bits, int xsize, int ysize, int dpix, int dpiy, int width, int bpp);
Bool fbPictureInit(ScreenPtr, PictFormatPtr, int);
/* fb/fbscreen.c 53 and 59, fb/fballpriv.c 50
 * (third_party/xorg-server-headers/ciuki/fbmi). */
void fbQueryBestSize(int, unsigned short *, unsigned short *, ScreenPtr);
Bool fbUnrealizeFont(ScreenPtr, FontPtr);
Bool fbAllocatePrivates(ScreenPtr, DevPrivateKey *);
Bool fbCreateDefColormap(ScreenPtr); /* fb.h: miCreateDefColormap */
#define DEGREES_0 0
#define DEGREES_90 1
#define DEGREES_180 2
#define DEGREES_270 3

/* ---- xaalocal.h: the accessor xaaROP.c uses ---- */
#define GET_XAAINFORECPTR_FROM_SCRNINFOPTR(pScrn) xddx_xaa_info(pScrn)
struct _XAAInfoRec;
struct _ScrnInfoRec;
struct _XAAInfoRec *xddx_xaa_info(struct _ScrnInfoRec *);

/* Native extension vocabulary. Registrations remain undispatchable until
 * their audited provider opts in to bounded, copied kernel dispatch.
 * xorg-server 1.7.7 dix.h, misc.h, os.h and core Xproto.h. */
typedef struct { CARD8 reqType, data; CARD16 length; } xReq;
typedef struct {
    BYTE type, data1;
    CARD16 sequenceNumber;
    CARD32 length, data00, data01, data02, data03, data04, data05;
} xGenericReply;
#define X_Reply 1
#define BadRequest 1
#define BadWindow 3
#define BadLength 16
#define DixGetAttrAccess (1 << 4)
#define REQUEST(type) type *stuff = (type *)client->requestBuffer
#define REQUEST_SIZE_MATCH(req) if ((sizeof(req) >> 2) != client->req_len) return (BadLength)
#define REQUEST_AT_LEAST_SIZE(req) if ((sizeof(req) >> 2) > client->req_len) return (BadLength)
#define REQUEST_FIXED_SIZE(req, n) \
    if (((sizeof(req) >> 2) > client->req_len) || (((sizeof(req) + (n) + 3) >> 2) != client->req_len)) return (BadLength)
#define swapl(x, n) { \
    n = ((char *)(x))[0]; ((char *)(x))[0] = ((char *)(x))[3]; ((char *)(x))[3] = n; \
    n = ((char *)(x))[1]; ((char *)(x))[1] = ((char *)(x))[2]; ((char *)(x))[2] = n; }
#define swaps(x, n) { n = ((char *)(x))[0]; ((char *)(x))[0] = ((char *)(x))[1]; ((char *)(x))[1] = n; }
int WriteToClient(ClientPtr, int count, char *buf);
struct pci_slot_match { uint32_t domain, bus, dev, func; intptr_t match_data; };
struct pci_device_iterator;
struct pci_device_iterator *pci_slot_match_iterator_create(const struct pci_slot_match *);
struct pci_device *pci_device_next(struct pci_device_iterator *);
void pci_iterator_destroy(struct pci_device_iterator *);
int pci_device_cfg_write_u8(struct pci_device *, uint8_t, pciaddr_t);

int xddx_no_file_open(const char *, int, ...);
int xddx_no_file_close(int);
int xddx_no_file_ioctl(int, unsigned long, ...);
long xddx_no_file_write(int, const void *, size_t);
int xddx_no_file_stat(const char *, void *);
int xddx_no_file_access(const char *, int);
int xddx_sscanf(const char *, const char *, ...);
struct pci_device_iterator *pci_id_match_iterator_create(const struct pci_id_match *);
/* The pinned dix/privates.c API (dixLookupPrivate, dixSetPrivate, ...),
 * for XF86SCRNINFO and every DDX private (fx-ddxintel, fx-xddxinteg). */
#include "native_privates.h"
#endif
