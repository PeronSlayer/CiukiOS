/* XDDX DIX RandR types used by the pristine xf86Crtc.h (server 1.7.7). */
#ifndef XDDX_RANDRSTR_H
#define XDDX_RANDRSTR_H
#include "xddx_dix.h"
#define _X_INLINE inline
/* xFixed, PictTransform, pict_f_transform, PictFilterPtr and DamagePtr: the
 * one render/damage vocabulary in xddx_dix.h (fx-xddxinteg). */
typedef void *RRCrtcPtr, *RROutputPtr, *RRPropertyValuePtr, *RRScreenSizePtr;
typedef struct { double matrix[3][3]; } pixman_f_transform;
typedef struct { int matrix[3][3]; } pixman_transform_t;
typedef struct { PictTransform transform; pixman_f_transform f_transform, f_inverse; } RRTransformRec, *RRTransformPtr;
Bool RRCrtcGammaSet(RRCrtcPtr, CARD16 *, CARD16 *, CARD16 *);
/* randr/rrscreen.c (fx-svga round 2: xf86-video-vmware VMwareCtrl after a
 * topology change); no RandR client is notified in the native profile. */
void RRSendConfigNotify(ScreenPtr);
#define RR_Rotate_0 1
#define RANDR_12_INTERFACE 1
#define RANDR_13_INTERFACE 1
/* fx-ddxchrome: rotation/reflection and connection vocabulary. */
typedef unsigned short Connection, SubpixelOrder;
typedef void *RRModePtr;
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
