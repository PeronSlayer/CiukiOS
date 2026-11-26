/* Failure-atomic native users of the shared region core. No second layout
 * or algorithm; the MI API itself keeps its upstream semantics.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_REGION_TRANSACTION_H
#define XDDX_REGION_TRANSACTION_H
#include "xddx.h"
void xddx_region_init(RegionPtr, const BoxRec *);
void xddx_region_uninit(RegionPtr);
Bool xddx_region_copy(RegionPtr, const RegionRec *);
Bool xddx_region_intersect(RegionPtr, RegionPtr, RegionPtr);
Bool xddx_region_union(RegionPtr, const RegionRec *, const RegionRec *);
Bool xddx_region_subtract(RegionPtr, const RegionRec *, const RegionRec *);
void xddx_region_translate(RegionPtr, int, int);
#undef REGION_NULL
#undef REGION_INIT
#undef REGION_UNINIT
#undef REGION_COPY
#undef REGION_INTERSECT
#undef REGION_UNION
#undef REGION_SUBTRACT
#undef REGION_TRANSLATE
#define REGION_NULL(screen,r) xddx_region_init((r),NULL)
#define REGION_INIT(screen,r,box,n) xddx_region_init((r),(box))
#define REGION_UNINIT(screen,r) xddx_region_uninit(r)
#define REGION_COPY(screen,d,s) xddx_region_copy((d),(s))
#define REGION_INTERSECT(screen,d,a,b) xddx_region_intersect((d),(a),(b))
#define REGION_UNION(screen,d,a,b) xddx_region_union((d),(a),(b))
#define REGION_SUBTRACT(screen,d,a,b) xddx_region_subtract((d),(a),(b))
#define REGION_TRANSLATE(screen,r,x,y) xddx_region_translate((r),(x),(y))
#endif
