/* Transactional native wrappers over the ONE shared MI/pixman core.
 * SPDX-License-Identifier: MIT */
#include "xddx_region_transaction.h"
#include "xddx_regions.h"
#include <limits.h>
void xddx_region_init(RegionPtr region, const BoxRec *box)
{
    if (!region) return;
    InitRegions();
    if (box) xddx_region16_init_with_extents(region, box);
    else xddx_region16_init(region);
}
void xddx_region_uninit(RegionPtr region)
{
    if (!region) return;
    xddx_region16_fini(region);
    xddx_region16_init(region);
}
static Bool region_operation(RegionPtr dst, const RegionRec *a, const RegionRec *b, int op)
{
    if (!dst || !a || (op && !b)) return FALSE;
    RegionRec tmp;
    xddx_region16_init(&tmp);
    Bool ok = op == 0 ? xddx_region16_copy(&tmp, a) :
        op == 1 ? xddx_region16_intersect(&tmp, a, b) :
        op == 2 ? xddx_region16_union(&tmp, a, b) : xddx_region16_subtract(&tmp, a, b);
    if (ok) { xddx_region16_fini(dst); *dst = tmp; }
    else {
        xddx_region16_fini(&tmp);
        if (xddx_current && !xddx_current->fault) xddx_current->fault = "region_allocation_failed";
    }
    return ok;
}
Bool xddx_region_copy(RegionPtr dst, const RegionRec *src) { return region_operation(dst, src, NULL, 0); }
Bool xddx_region_intersect(RegionPtr dst, RegionPtr a, RegionPtr b) { return region_operation(dst, a, b, 1); }
Bool xddx_region_union(RegionPtr dst, const RegionRec *a, const RegionRec *b) { return region_operation(dst, a, b, 2); }
Bool xddx_region_subtract(RegionPtr dst, const RegionRec *a, const RegionRec *b) { return region_operation(dst, a, b, 3); }
void xddx_region_translate(RegionPtr region, int x, int y)
{
    if (!region) return;
    /* Such a translation is wholly outside the signed-16-bit plane. Avoid
     * overflowing upstream's intermediate int addition for arbitrary callers. */
    if (x >= 65536 || x <= -65536 || y >= 65536 || y <= -65536) xddx_region_uninit(region);
    else xddx_region16_translate(region, x, y);
}

/* Native ownership for server RegionCreate/Destroy. The size is only an
 * allocation hint in the server; the pixman core grows rectangle storage on
 * demand. No arbitrary rectangle count is treated as initialized storage. */
RegionPtr xddx_region_create(const BoxRec *box, int size)
{
    if (size < 0 || !xddx_current || xddx_current->fault) return NULL;
    RegionPtr region = xddx_malloc(sizeof(*region));
    if (region) xddx_region_init(region, box);
    return region;
}
void xddx_region_destroy(RegionPtr region)
{
    if (!region) return;
    xddx_region_uninit(region);
    xddx_free(region);
}
