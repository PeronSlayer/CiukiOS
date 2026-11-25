/* Private 16-bit instantiation of the already pinned pixman region core.
 * Native wrappers are transactional; see radeon-ddx-port.md and PATCHES.md.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <limits.h>
#include <string.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
/* pixman 0.46.4 pixman.h/region16.c vocabulary. The existing server records
 * have exactly these fields and types. All core symbols have internal linkage. */
typedef int pixman_bool_t;
typedef enum { PIXMAN_REGION_OUT, PIXMAN_REGION_IN, PIXMAN_REGION_PART } pixman_region_overlap_t;
typedef BoxRec box_type_t;
typedef RegDataRec region_data_type_t;
typedef RegionRec region_type_t;
typedef short primitive_t;
typedef int32_t overflow_int_t;
typedef struct { int x, y; } point_type_t;
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define PREFIX(name) xddx_pixregion##name
#define PIXMAN_REGION_MIN SHRT_MIN
#define PIXMAN_REGION_MAX SHRT_MAX
#define PIXMAN_EXPORT static __attribute__((unused))
#define FUNC __func__
#define unlikely(expr) __builtin_expect((expr), 0)
#define return_if_fail(expr) do { if (!(expr)) { FatalError("region invariant: %s", #expr); return; } } while (0)
#define return_val_if_fail(expr, value) do { if (!(expr)) { FatalError("region invariant: %s", #expr); return (value); } } while (0)
#define critical_if_fail(expr) do { if (!(expr)) FatalError("region invariant: %s", #expr); } while (0)
static void _pixman_log_error(const char *func, const char *message)
{ (void)func; (void)message; FatalError("region invariant"); }
static pixman_bool_t xddx_pixregion_union(RegionPtr, const RegionRec *, const RegionRec *);
#define malloc xddx_malloc
#define realloc xddx_realloc_c
#define free xddx_free
#include "gen/pixman-region.c.inc"
#undef malloc
#undef realloc
#undef free
#pragma clang diagnostic pop

void xddx_region_init(RegionPtr region, const BoxRec *box)
{
    if (!region) return;
    if (box) xddx_pixregion_init_with_extents(region, box);
    else xddx_pixregion_init(region);
}
void xddx_region_uninit(RegionPtr region)
{
    if (!region) return;
    xddx_pixregion_fini(region);
    xddx_pixregion_init(region);
}
static Bool region_operation(RegionPtr dst, const RegionRec *a, const RegionRec *b, int op)
{
    if (!dst || !a || (op && !b)) return FALSE;
    RegionRec tmp;
    xddx_pixregion_init(&tmp);
    Bool ok = op == 0 ? xddx_pixregion_copy(&tmp, a) :
        op == 1 ? xddx_pixregion_intersect(&tmp, a, b) :
        op == 2 ? xddx_pixregion_union(&tmp, a, b) : xddx_pixregion_subtract(&tmp, a, b);
    if (ok) { xddx_pixregion_fini(dst); *dst = tmp; }
    else {
        xddx_pixregion_fini(&tmp);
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
    else xddx_pixregion_translate(region, x, y);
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
