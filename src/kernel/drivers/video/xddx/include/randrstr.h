/* XDDX DIX RandR types used by the pristine xf86Crtc.h (server 1.7.7). */
#ifndef XDDX_RANDRSTR_H
#define XDDX_RANDRSTR_H
#include "xddx_dix.h"
#define _X_INLINE inline
typedef int xFixed;
struct pict_f_transform { double m[3][3]; };
typedef void *RRCrtcPtr, *RROutputPtr, *RRPropertyValuePtr, *RRScreenSizePtr;
typedef struct { int matrix[3][3]; } PictTransform;
typedef struct { double matrix[3][3]; } pixman_f_transform;
typedef struct { int matrix[3][3]; } pixman_transform_t;
typedef void *PictFilterPtr, *DamagePtr;
typedef struct { PictTransform transform; pixman_f_transform f_transform, f_inverse; } RRTransformRec, *RRTransformPtr;
Bool RRCrtcGammaSet(RRCrtcPtr, CARD16 *, CARD16 *, CARD16 *);
#define RR_Rotate_0 1
#define RANDR_12_INTERFACE 1
#define RANDR_13_INTERFACE 1
#endif
