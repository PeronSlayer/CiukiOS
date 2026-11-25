#ifndef XDDX_RANDRSTR_H
#define XDDX_RANDRSTR_H
#include "xddx_dix.h"
typedef unsigned short Rotation, Connection, SubpixelOrder;
typedef void *RRCrtcPtr, *RROutputPtr, *RRModePtr, *RRScreenSizePtr;
typedef struct { int unused; } RRTransformRec, *RRTransformPtr;
typedef struct { long value; } xRRPropertyValue, *RRPropertyValuePtr;
#define RR_Rotate_0 1
#define RR_Rotate_90 2
#define RR_Rotate_180 4
#define RR_Rotate_270 8
#define RR_Reflect_X 16
#define RR_Reflect_Y 32
#define SubPixelUnknown 0
#define SubPixelHorizontalRGB 1
#define SubPixelNone 5
#endif
