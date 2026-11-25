#ifndef CIUKI_XDDX_SHADOW_H
#define CIUKI_XDDX_SHADOW_H
/* Native profile has no shadow/damage client. SPDX-License-Identifier: MIT */
#include "xddx_dix.h"
typedef struct { RegionRec region; } DamageRec, *DamagePtr;
typedef struct { DamagePtr pDamage; } shadowBufRec, *shadowBufPtr;
#define DamageRegion(d) (&(d)->region)
typedef void (*ShadowUpdateProc)(ScreenPtr, shadowBufPtr);
Bool shadowSetup(ScreenPtr);
Bool shadowAdd(ScreenPtr, PixmapPtr, ShadowUpdateProc, void *, int, void *);
void shadowRemove(ScreenPtr, PixmapPtr);

#endif
