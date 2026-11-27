/* miext/damage/damage.h subset (xorg-server 1.7.7). SPDX-License-Identifier: MIT */
#ifndef XDDX_DAMAGE_H
#define XDDX_DAMAGE_H
#include "randrstr.h"
RegionPtr DamageRegion(DamagePtr pDamage);
typedef enum { DamageReportRawRegion, DamageReportDeltaRegion, DamageReportBoundingBox,
               DamageReportNonEmpty, DamageReportNone } DamageReportLevel;
typedef void (*DamageReportFunc)(DamagePtr, RegionPtr, void *);
typedef void (*DamageDestroyFunc)(DamagePtr, void *);
DamagePtr DamageCreate(DamageReportFunc, DamageDestroyFunc, DamageReportLevel, Bool, ScreenPtr, void *);
void DamageRegister(DrawablePtr, DamagePtr);
void DamageUnregister(DrawablePtr, DamagePtr);
void DamageDestroy(DamagePtr);
void DamageEmpty(DamagePtr);
RegionPtr DamagePendingRegion(DamagePtr);
void DamageSetReportAfterOp(DamagePtr, Bool);
void DamageRegionAppend(DrawablePtr, RegionPtr);
void DamageRegionProcessPending(DrawablePtr);
#endif
