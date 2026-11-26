/* Private compilation vocabulary for the COMPLETE historical DRI module.
 * No DRIInfoRec from the newer server revision may cross this interface.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_HISTORICAL_DRI_NATIVE_H
#define CIUKI_HISTORICAL_DRI_NATIVE_H
#include "xddx.h"
#include "xddx_legacy.h"
#include "resource.h"
#include "xf86drm.h"
#include "GL/glxint.h"
#include "native_regions.h"
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
/* Old libdrm spelling, exactly the modern 32-bit token types. */
typedef drm_context_t drmContext, *drmContextPtr;
typedef drm_handle_t drmHandle, *drmHandlePtr;
typedef drm_drawable_t drmDrawable, *drmDrawablePtr;
typedef drm_magic_t drmMagic;
typedef struct { short x1, y1, x2, y2; } XF86DRIClipRectRec, *XF86DRIClipRectPtr;
typedef pointer WindowOptPtr;
typedef xddx_glx_screen __GLXscreenInfo;
#define __glXActiveScreens (xddx_current->glx)
void xf86VDrvMsgVerb(int, MessageType, int, const char *, va_list);
void miPointerPosition(int *, int *);
int drmInstallSIGIOHandler(int, void (*)(int, void *, void *));
int drmRemoveSIGIOHandler(int);
/* Bounded native atomics; never overwrite a lock held by another party. */
Bool gpuhist_dri_try_lock(volatile unsigned *, unsigned value, unsigned long timeout_ms);
Bool gpuhist_dri_unlock(volatile unsigned *, unsigned value);
void gpuhist_dri_lock_fault(void);
/* Wire extension version is supplied by the matching provider/transport;
 * do not conflate it with the newer DRIInfoRec ABI version. */
#define XF86DRI_MAJOR_VERSION 4
#define XF86DRI_MINOR_VERSION 1
#define XF86DRI_PATCH_VERSION 0
#define ExposureMask (1L << 15)
#endif
