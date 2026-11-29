/* CiukiOS X server service shim shared by the DDX ports (xddx): the
 * device-independent server objects and protocol vocabulary of drivers that
 * wrap screen functions, read a cursor's record and register protocol
 * extensions (fx-svga round 2: xf86-video-vmware 13.4.0 vmwarecurs.c,
 * vmwarectrl.c, vmwarexinerama.c, vmwarevideo.c). fx-svga named it
 * xddx_objects.h; fx-xddxinteg round 2 renamed it, since xddx_objects.h is
 * the CPU pixmap/private header of fx-ddxintel, and removed what the shared
 * headers already define (DrawableRec, the Render picture record, the MI
 * region extents, Rotation, DamageDamageRegion: xddx_dix.h and
 * native_regions.h; XF86ConfMonitorPtr: the pristine xf86Parser.h).
 * SPDX-License-Identifier: MIT
 *
 * Names, member order and values follow xorg-server 1.7.7 (include/
 * pixmapstr.h, windowstr.h, cursorstr.h, dixstruct.h, dix.h, misc.h,
 * extnsionst.h, extension.h, render/picturestr.h, randr/randrstr.h,
 * miext/damage/damage.h), the core protocol (Xproto.h xReq, xGenericReply)
 * and xineramaproto 1.2 (panoramiXproto.h); only the members a port reads are
 * kept. Reached through the wrappers cursorstr.h, extnsionst.h and
 * X11/extensions/panoramiXproto.h, never from xddx_dix.h
 * itself: ports that include none of them see none of this.
 * Nothing here programs hardware. */
#ifndef XDDX_PROTOCOL_H
#define XDDX_PROTOCOL_H
#include "xddx_dix.h"

/* ---- windowstr.h, picturestr.h (DrawableRec and the picture record:
 * xddx_dix.h) ---- */
typedef struct _WindowStub WindowRec;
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

/* ---- cursorstr.h: CursorBits and CursorRec live in xddx_dix.h (fx-svga
 * round 4: one definition with fx-ddxsis) ---- */
int FreeCursor(pointer pCurs, XID cid); /* dix/cursor.c: drops one reference */

/* ---- dixstruct.h, dix.h, misc.h, Xproto.h: ClientRec, xReq, xGenericReply,
 * the REQUEST macros, swapl/swaps and WriteToClient live in xddx_dix.h ---- */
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
    PrivateRec *devPrivates;
} ExtensionEntry;
ExtensionEntry *AddExtension(char *name, int NumEvents, int NumErrors, int (*MainProc)(ClientPtr),
                             int (*SwappedMainProc)(ClientPtr), void (*CloseDownProc)(ExtensionEntry *),
                             unsigned short (*MinorOpcodeProc)(ClientPtr));
ExtensionEntry *CheckExtension(const char *extname);
unsigned short StandardMinorOpcode(ClientPtr);
/* Serialized native frontend only: request/reply buffers are kernel-owned.
 * The request is copied/aligned before a handler may modify it. ClientPtr
 * must be the live identity registered by the authenticated frontend.
 * The caller establishes display ownership separately. Replies are bounded
 * and X11-padded; no socket transport or user pointer is accepted here. */
int xddx_extension_dispatch(ClientPtr, const void *request, unsigned bytes,
                            void *reply, unsigned capacity, unsigned *written);
/* Audited native providers opt in explicitly. Other historical extension
 * registrations remain undispatchable, as before this frontend existed. */
Bool xddx_extension_enable(const char *name);
Bool xddx_extensions_busy(void);
/* Borrowed authenticated ClientPtr only during native extension dispatch.
 * The kernel transport maps it to a real process/file; its index is not
 * a process identity. NULL for internal server work. */
ClientPtr xddx_extension_client(void);

/* randrstr.h (Rotation, RRSendConfigNotify) and damage.h
 * (DamageDamageRegion in xddx_dix.h) are the shared headers of that name. */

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
