/* CiukiOS X server service shim shared by the DDX ports (xddx): the
 * device-independent server objects and protocol vocabulary of drivers that
 * wrap screen functions, read a cursor's record and register protocol
 * extensions (fx-svga round 2: xf86-video-vmware 13.4.0 vmwarecurs.c,
 * vmwarectrl.c, vmwarexinerama.c, vmwarevideo.c).
 * SPDX-License-Identifier: MIT
 *
 * Names, member order and values follow xorg-server 1.7.7 (include/
 * pixmapstr.h, windowstr.h, cursorstr.h, dixstruct.h, dix.h, misc.h,
 * extnsionst.h, extension.h, render/picturestr.h, randr/randrstr.h,
 * miext/damage/damage.h), the core protocol (Xproto.h xReq, xGenericReply)
 * and xineramaproto 1.2 (panoramiXproto.h); only the members a port reads are
 * kept. Reached through the wrappers cursorstr.h, extnsionst.h, randrstr.h,
 * damage.h, xf86Parser.h and X11/extensions/panoramiXproto.h, never from
 * xddx_dix.h itself: ports that include none of them see none of this.
 * Nothing here programs hardware. */
#ifndef XDDX_OBJECTS_H
#define XDDX_OBJECTS_H
#include "xddx_dix.h"

/* ---- pixmapstr.h, windowstr.h, picturestr.h ---- */
struct _DrawableStub {
    unsigned char type, class, depth, bitsPerPixel;
    XID id;
    short x, y;
    unsigned short width, height;
    ScreenPtr pScreen;
    unsigned long serialNumber;
};
typedef struct _DrawableStub DrawableRec;
struct _WindowStub { DrawableRec drawable; };
typedef struct _WindowStub WindowRec;
struct _PictureStub { DrawablePtr pDrawable; };
typedef struct _PictureStub PictureRec;
typedef void (*CompositeProcPtr)(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                                 INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width, CARD16 height);
typedef struct _PictureScreen { CompositeProcPtr Composite; } PictureScreenRec, *PictureScreenPtr;
/* picturestr.h GetPictureScreenIfSet: NULL while the screen has no Render
 * private. fbPictureInit is a registration only (xserver.c), so there is
 * none; drivers then skip their Composite wrapper. */
PictureScreenPtr xddx_picture_screen(ScreenPtr);
#define GetPictureScreenIfSet(s) xddx_picture_screen(s)
#define GetPictureScreen(s) xddx_picture_screen(s)
#define REGION_EXTENTS(screen, region) (&(region)->extents)

/* ---- cursorstr.h ---- */
typedef struct _CursorBits {
    unsigned char *source, *mask;
    Bool emptyMask;
    unsigned short width, height, xhot, yhot;
    int refcnt;
#ifdef ARGB_CURSOR
    CARD32 *argb;
#endif
} CursorBits, *CursorBitsPtr;
struct _CursorStub {
    CursorBitsPtr bits;
    unsigned short foreRed, foreGreen, foreBlue, backRed, backGreen, backBlue;
    int refcnt;
};
typedef struct _CursorStub CursorRec;
int FreeCursor(pointer pCurs, XID cid); /* dix/cursor.c: drops one reference */

/* ---- dixstruct.h, dix.h, misc.h, Xproto.h: protocol dispatch ---- */
struct _ClientStub {
    int index;
    pointer requestBuffer;
    Bool swapped;
    XID errorValue;
    int sequence;
    int noClientException;
    unsigned int req_len;
};
typedef struct _ClientStub ClientRec;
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
/* misc.h:215-225 */
void SwapShorts(short *list, unsigned long count);
#define LengthRestS(stuff) ((client->req_len << 1) - (sizeof(*stuff) >> 1))
#define SwapRestS(stuff) SwapShorts((short *)(stuff + 1), LengthRestS(stuff))
int dixLookupWindow(WindowPtr *result, XID id, ClientPtr client, Mask access_mode);

/* ---- extnsionst.h, extension.h ---- */
typedef struct _ExtensionEntry {
    int index;
    void (*CloseDown)(struct _ExtensionEntry *);
    char *name;
    int base, eventBase, eventLast, errorBase, errorLast, num_aliases;
    char **aliases;
    pointer extPrivate;
    unsigned short (*MinorOpcode)(ClientPtr);
    pointer devPrivates;
} ExtensionEntry;
ExtensionEntry *AddExtension(char *name, int NumEvents, int NumErrors, int (*MainProc)(ClientPtr),
                             int (*SwappedMainProc)(ClientPtr), void (*CloseDownProc)(ExtensionEntry *),
                             unsigned short (*MinorOpcodeProc)(ClientPtr));
ExtensionEntry *CheckExtension(const char *extname);
unsigned short StandardMinorOpcode(ClientPtr);

/* ---- randrstr.h, damage.h, xf86Parser.h ---- */
typedef CARD16 Rotation; /* randr.h */
typedef struct _XF86ConfMonitorStub *XF86ConfMonitorPtr;
void RRSendConfigNotify(ScreenPtr);
void DamageDamageRegion(DrawablePtr, RegionPtr);

/* ---- xineramaproto 1.2 panoramiXproto.h ---- */
#define PANORAMIX_MAJOR_VERSION 1
#define PANORAMIX_MINOR_VERSION 1
#define PANORAMIX_PROTOCOL_NAME "XINERAMA"
#define X_PanoramiXQueryVersion 0
#define X_PanoramiXGetState 1
#define X_PanoramiXGetScreenCount 2
#define X_PanoramiXGetScreenSize 3
#define X_XineramaIsActive 4
#define X_XineramaQueryScreens 5
typedef struct _PanoramiXQueryVersion {
    CARD8 reqType, panoramiXReqType;
    CARD16 length;
    CARD8 clientMajor, clientMinor;
    CARD16 unused;
} xPanoramiXQueryVersionReq;
#define sz_xPanoramiXQueryVersionReq 8
typedef struct {
    CARD8 type, pad1;
    CARD16 sequenceNumber;
    CARD32 length;
    CARD16 majorVersion, minorVersion;
    CARD32 pad2, pad3, pad4, pad5, pad6;
} xPanoramiXQueryVersionReply;
#define sz_xPanoramiXQueryVersionReply 32
typedef struct _PanoramiXGetState {
    CARD8 reqType, panoramiXReqType;
    CARD16 length;
    CARD32 window;
} xPanoramiXGetStateReq;
#define sz_xPanoramiXGetStateReq 8
typedef struct {
    BYTE type, state;
    CARD16 sequenceNumber;
    CARD32 length, window, pad1, pad2, pad3, pad4, pad5;
} xPanoramiXGetStateReply;
#define sz_panoramiXGetStateReply 32
typedef struct _PanoramiXGetScreenCount {
    CARD8 reqType, panoramiXReqType;
    CARD16 length;
    CARD32 window;
} xPanoramiXGetScreenCountReq;
#define sz_xPanoramiXGetScreenCountReq 8
typedef struct {
    BYTE type, ScreenCount;
    CARD16 sequenceNumber;
    CARD32 length, window, pad1, pad2, pad3, pad4, pad5;
} xPanoramiXGetScreenCountReply;
#define sz_panoramiXGetScreenCountReply 32
typedef struct _PanoramiXGetScreenSize {
    CARD8 reqType, panoramiXReqType;
    CARD16 length;
    CARD32 window, screen;
} xPanoramiXGetScreenSizeReq;
#define sz_xPanoramiXGetScreenSizeReq 12
typedef struct {
    BYTE type;
    CARD8 pad1;
    CARD16 sequenceNumber;
    CARD32 length, width, height, window, screen, pad2, pad3;
} xPanoramiXGetScreenSizeReply;
#define sz_panoramiXGetScreenSizeReply 32
typedef struct { CARD8 reqType, panoramiXReqType; CARD16 length; } xXineramaIsActiveReq;
#define sz_xXineramaIsActiveReq 4
typedef struct {
    BYTE type;
    CARD8 pad1;
    CARD16 sequenceNumber;
    CARD32 length, state, pad2, pad3, pad4, pad5, pad6;
} xXineramaIsActiveReply;
#define sz_XineramaIsActiveReply 32
typedef struct { CARD8 reqType, panoramiXReqType; CARD16 length; } xXineramaQueryScreensReq;
#define sz_xXineramaQueryScreensReq 4
typedef struct {
    BYTE type;
    CARD8 pad1;
    CARD16 sequenceNumber;
    CARD32 length, number, pad2, pad3, pad4, pad5, pad6;
} xXineramaQueryScreensReply;
#define sz_XineramaQueryScreensReply 32
typedef struct { INT16 x_org, y_org; CARD16 width, height; } xXineramaScreenInfo;
#define sz_XineramaScreenInfo 8
#endif
