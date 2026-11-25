/* RandR vocabulary at the native DDX boundary; no X protocol endpoint.
 * Names and field types follow xorg-server 1.7.7 randr/randrstr.h and
 * render/picturestr.h. Like xddx_dix.h, only consumed members are kept;
 * these private records cannot cross into an external X server library.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_RANDRSTR_H
#define XDDX_RANDRSTR_H
#include "xddx_dix.h"
typedef unsigned short Connection;
typedef unsigned short SubpixelOrder;
typedef INT32 xFixed;
typedef struct { xFixed matrix[3][3]; } PictTransform, *PictTransformPtr;
struct pict_f_transform { double m[3][3]; };
typedef struct _PictFilter *PictFilterPtr;
typedef struct _rrCrtc *RRCrtcPtr;
typedef struct _rrOutput *RROutputPtr;
typedef struct _rrOutput RROutputRec;
typedef struct _rrProperty *RRPropertyPtr;
struct _rrCrtc {
    pointer devPrivate;
    ScreenPtr pScreen;
    int gammaSize;
    CARD16 *gammaRed, *gammaGreen, *gammaBlue;
};
struct _rrOutput {
    RRCrtcPtr crtc;
    ScreenPtr pScreen;
    RRPropertyPtr properties;
    Bool pendingProperties;
    void *devPrivate;
    unsigned long property_serial; /* native notification; no X clients */
};
struct xddx_randr {
    RROutputPtr primaryOutput;
    int numCrtcs, numOutputs;
    RRCrtcPtr *crtcs;
    RROutputPtr *outputs;
    Bool (*rrCrtcSetGamma)(ScreenPtr, RRCrtcPtr);
    /* Private native screen ownership; xddx_randr_init leaves these zero for
     * caller-owned registries. No external X server shares this record. */
    Bool owned, resources_ready;
    ScreenPtr screen;
    struct _ScrnInfoRec *scrn;
    struct xddx *instance;
    struct xddx_randr *next;
    unsigned long owner;
    CloseScreenProcPtr close;
    CreateScreenResourcesProcPtr create_resources;
};
Bool xddx_randr_init(ScreenPtr, struct xddx_randr *);
void xddx_randr_detach(ScreenPtr);
RROutputPtr RRFirstOutput(ScreenPtr);
typedef struct _rrMode *RRModePtr;
typedef struct _rrPropertyValue {
    Atom type;
    short format;
    long size;
    pointer data;
} RRPropertyValueRec, *RRPropertyValuePtr;
typedef struct _rrProperty {
    struct _rrProperty *next;
    Atom propertyName;
    Bool is_pending, range, immutable;
    int num_valid;
    INT32 *valid_values;
    RRPropertyValueRec current, pending;
} RRPropertyRec;
typedef struct _rrScreenSize *RRScreenSizePtr;
#define RANDR_12_INTERFACE 1
#define RANDR_13_INTERFACE 1
#define SubPixelUnknown 0
#define SubPixelHorizontalRGB 1
#define SubPixelNone 6
#define PropModeReplace 0
#define PropModePrepend 1
#define PropModeAppend 2
int RRConfigureOutputProperty(RROutputPtr, Atom, Bool, Bool, Bool, int, INT32 *);
int RRChangeOutputProperty(RROutputPtr, Atom, Atom, int, int, unsigned long, pointer, Bool, Bool);
void RRDeleteOutputProperty(RROutputPtr, Atom);
void RRDeleteAllOutputProperties(RROutputPtr);
RRPropertyPtr RRQueryOutputProperty(RROutputPtr, Atom);
RRPropertyValuePtr RRGetOutputProperty(RROutputPtr, Atom, Bool);
Bool RRPostPendingProperties(RROutputPtr);
#include "rrtransform.h"
Bool RRCrtcGammaSet(RRCrtcPtr, CARD16 *, CARD16 *, CARD16 *);
#define RR_Rotate_0 1
#define RR_Rotate_90 2
#define RR_Rotate_180 4
#define RR_Rotate_270 8
#define RR_Reflect_X 16
#define RR_Reflect_Y 32
#endif
