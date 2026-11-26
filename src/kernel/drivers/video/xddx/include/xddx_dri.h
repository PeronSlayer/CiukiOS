/* Private native DRI1 declarations; no X client resources or provider.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_DRI_H
#define XDDX_DRI_H
#include "xddx.h"
#include "xf86drm.h"
#include "GL/glxint.h"
typedef enum { VTOther, VTStack, VTMove, VTUnmap, VTMap, VTBroken } VTKind;
typedef void (*WindowExposuresProcPtr)(WindowPtr, RegionPtr, RegionPtr);
typedef int (*ValidateTreeProcPtr)(WindowPtr, WindowPtr, VTKind);
typedef void (*PostValidateTreeProcPtr)(WindowPtr, WindowPtr, VTKind);
typedef void (*ClipNotifyProcPtr)(WindowPtr, int, int);
typedef struct timeval *OSTimePtr;
struct _WindowStub { struct _DrawableStub drawable; RegionRec clipList; };
#define _XF86DRI_SERVER_
#include "dri.h"
#include "sarea.h"
int *xddx_errno_location(void);
#endif
