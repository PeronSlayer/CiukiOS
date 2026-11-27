/* XDDX DIX RandR types used by the pristine xf86Crtc.h (server 1.7.7). */
#ifndef XDDX_RANDRSTR_H
#define XDDX_RANDRSTR_H
#include "xddx_dix.h"
#include "X11/Xatom.h"
#define _X_INLINE inline
/* xFixed, PictTransform, pict_f_transform, PictFilterPtr and DamagePtr: the
 * one render/damage vocabulary in xddx_dix.h (fx-xddxinteg). */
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
int RRConfigureOutputProperty(RROutputPtr, Atom, Bool, Bool, Bool, int, INT32 *);
int RRChangeOutputProperty(RROutputPtr, Atom, Atom, int, int, unsigned long, pointer, Bool, Bool);
void RRDeleteOutputProperty(RROutputPtr, Atom);
void RRDeleteAllOutputProperties(RROutputPtr);
RRPropertyPtr RRQueryOutputProperty(RROutputPtr, Atom);
RRPropertyValuePtr RRGetOutputProperty(RROutputPtr, Atom, Bool);
Bool RRPostPendingProperties(RROutputPtr);

typedef struct pict_f_transform pixman_f_transform;
typedef PictTransform pixman_transform_t;
/* Complete consumed rrtransform.h record, from the same 1.7.7 server. */
typedef struct _rrTransform {
    PictTransform transform;
    struct pict_f_transform f_transform;
    struct pict_f_transform f_inverse;
    PictFilterPtr filter;
    xFixed *params;
    int nparams;
    int width;
    int height;
} RRTransformRec, *RRTransformPtr;
void RRTransformInit(RRTransformPtr);
void RRTransformFini(RRTransformPtr);
Bool RRTransformEqual(RRTransformPtr, RRTransformPtr);
Bool RRTransformSetFilter(RRTransformPtr, PictFilterPtr, xFixed *, int, int, int);
Bool RRTransformCopy(RRTransformPtr, RRTransformPtr);
Bool RRTransformCompute(int, int, int, int, Rotation, RRTransformPtr,
                        PictTransformPtr, struct pict_f_transform *, struct pict_f_transform *);
/* Private checked native boundary: FALSE leaves every output unchanged.
 * Matrix coefficients in rr->transform are authoritative; cached floats
 * are reconstructed. `needed` is upstream's nontranslation classification. */
Bool xddx_transform_compute(int, int, int, int, Rotation, RRTransformPtr,
                           PictTransformPtr, struct pict_f_transform *,
                           struct pict_f_transform *, Bool *needed);
Bool RRCrtcGammaSet(RRCrtcPtr, CARD16 *, CARD16 *, CARD16 *);
/* randr/rrscreen.c (fx-svga round 2: xf86-video-vmware VMwareCtrl after a
 * topology change); no RandR client is notified in the native profile. */
void RRSendConfigNotify(ScreenPtr);
#define RR_Rotate_0 1
#define RANDR_12_INTERFACE 1
#define RANDR_13_INTERFACE 1
/* fx-ddxchrome: rotation/reflection and connection vocabulary. */
typedef unsigned short Connection, SubpixelOrder;
#define RR_Rotate_90 2
#define RR_Rotate_180 4
#define RR_Rotate_270 8
#define RR_Reflect_X 16
#define RR_Reflect_Y 32
#ifndef SubPixelUnknown
#define SubPixelUnknown 0
#define SubPixelHorizontalRGB 1
#define SubPixelNone 5
#endif
#endif
