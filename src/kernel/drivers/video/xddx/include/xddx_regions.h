/* Integer pixman service for pinned native X regions. SPDX-License-Identifier: MIT */
#ifndef XDDX_REGIONS_H
#define XDDX_REGIONS_H
#include "xddx.h"
#include <string.h>
#define _X_INLINE inline
#define NullBox ((BoxPtr)0)
#ifndef MIN
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define MAX(a,b) ((a) > (b) ? (a) : (b))
#endif
typedef int pixman_bool_t;
typedef enum { PIXMAN_REGION_OUT, PIXMAN_REGION_IN, PIXMAN_REGION_PART } pixman_region_overlap_t;
void xddx_region16_set_static_pointers(BoxPtr, RegDataPtr, RegDataPtr);
void xddx_region16_init(RegionPtr);
void xddx_region16_init_with_extents(RegionPtr, const BoxRec *);
void xddx_region16_fini(RegionPtr);
int xddx_region16_equal(const RegionRec *, const RegionRec *);
int xddx_region16_copy(RegionPtr, const RegionRec *);
int xddx_region16_intersect(RegionPtr, const RegionRec *, const RegionRec *);
int xddx_region16_union(RegionPtr, const RegionRec *, const RegionRec *);
int xddx_region16_subtract(RegionPtr, const RegionRec *, const RegionRec *);
int xddx_region16_inverse(RegionPtr, const RegionRec *, const BoxRec *);
pixman_region_overlap_t xddx_region16_contains_rectangle(const RegionRec *, const BoxRec *);
void xddx_region16_translate(RegionPtr, int, int);
void xddx_region16_reset(RegionPtr, const BoxRec *);
int xddx_region16_contains_point(const RegionRec *, int, int, BoxPtr);
int xddx_region16_not_empty(const RegionRec *);
int xddx_region16_selfcheck(RegionPtr);
int xddx_region16_init_rects(RegionPtr, const BoxRec *, int);
Bool miRegionBroken(RegionPtr);
int miClipSpans(RegionPtr, DDXPointPtr, int *, int, DDXPointPtr, int *, int);
#endif
