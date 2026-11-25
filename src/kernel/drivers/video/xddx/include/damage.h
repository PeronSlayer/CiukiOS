/* Native pixmap binding of xorg-server 1.7.7 damage reporting.
 * No X window tree or GC interception. SPDX-License-Identifier: MIT */
#ifndef XDDX_DAMAGE_H
#define XDDX_DAMAGE_H
#include "xddx_dix.h"
typedef struct _Damage *DamagePtr;
typedef enum {
    DamageReportRawRegion, DamageReportDeltaRegion, DamageReportBoundingBox,
    DamageReportNonEmpty, DamageReportNone
} DamageReportLevel;
typedef void (*DamageReportFunc)(DamagePtr, RegionPtr, void *);
typedef void (*DamageDestroyFunc)(DamagePtr, void *);
DamagePtr DamageCreate(DamageReportFunc, DamageDestroyFunc, DamageReportLevel, Bool, ScreenPtr, void *);
void DamageRegister(DrawablePtr, DamagePtr);
void DamageUnregister(DrawablePtr, DamagePtr);
void DamageDestroy(DamagePtr);
void DamageEmpty(DamagePtr);
RegionPtr DamageRegion(DamagePtr);
RegionPtr DamagePendingRegion(DamagePtr);
void DamageRegionAppend(DrawablePtr, RegionPtr);
void DamageRegionProcessPending(DrawablePtr);
void DamageDamageRegion(DrawablePtr, RegionPtr);
void DamageSetReportAfterOp(DamagePtr, Bool);
void xddx_damage_forget(DrawablePtr);
#endif
