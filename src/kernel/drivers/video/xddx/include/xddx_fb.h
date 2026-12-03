/* Shared CPU bitmap services, over the pinned X server FB engines.
 * Internal server vocabulary, not an SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_FB_H
#define CIUKI_XDDX_FB_H
#include "xddx_objects.h"
#include "native_fbbits.h"
/* DDX-internal DRI2 copies use a 32-bit back buffer for a depth-24 front
 * drawable (nouveau_dri2_create_buffer rounds depth to storage bpp). */
static inline Bool xddx_fb_copy_storage(DrawablePtr a, DrawablePtr b)
{
    return a->bitsPerPixel == b->bitsPerPixel &&
        (a->depth == b->depth || (a->bitsPerPixel == 32 &&
         (a->depth == 24 || a->depth == 32) && (b->depth == 24 || b->depth == 32)));
}
/* Every exit from a CPU fallback balances both managed-pixmap views.
 * Nested FB/GC calls reuse EXA's per-pixmap prepare count. */
struct xddx_cpu_views { PixmapPtr dst, src; };
int xddx_fb_cpu_begin(struct xddx_cpu_views *, PixmapPtr dst, PixmapPtr src);
void xddx_fb_cpu_end(struct xddx_cpu_views *);
#define XDDX_CPU_VIEWS(dst, src) \
    struct xddx_cpu_views cpu_views __attribute__((cleanup(xddx_fb_cpu_end))) = {0}; \
    int cpu_error = xddx_fb_cpu_begin(&cpu_views, (dst), (src)); \
    if (cpu_error) return cpu_error
/* Private preflight services for batched GC dispatch. They perform no
 * damage/pixel writes; access may synchronize the current engine. */
int xddx_fb_validate(PixmapPtr);
int xddx_fb_check_access(PixmapPtr);
int xddx_fb_validate_pattern(PixmapPtr dst, PixmapPtr pattern, bool stipple);
/* Borrow a depth/bpp-1 bitmap synchronously. On success *out owns an
 * independent region; errors leave *out unchanged. NULL out is invalid. */
int xddx_fb_bitmap_region(PixmapPtr, RegionPtr *out);
RegionPtr fbPixmapToRegion(PixmapPtr);
/* Separate pinned converter unit; checked callers only. */
RegionPtr xddx_fb_raw_bitmap_region(PixmapPtr);
Bool miRectAlloc(RegionPtr, int);
/* Coordinates are pixmap-local. Rectangles must fit; clip boxes may extend
 * outside them. NULL clip means the whole rectangle. Storage is borrowed,
 * word aligned/padded, with a complete devKind * height byte extent.
 * Failed validation or synchronization makes no pixel writes. */
int xddx_fb_fill(PixmapPtr, RegionPtr, int x, int y, int w, int h,
                 uint32_t pixel, int alu, uint32_t plane_mask);
int xddx_fb_copy(PixmapPtr src, PixmapPtr dst, int sx, int sy, int dx, int dy,
                 int w, int h, int alu, uint32_t plane_mask);
/* Pattern origin is in destination pixmap coordinates. An aliased pattern
 * is refused before drawing. Stipples have depth/bpp 1; opacity is explicit. */
int xddx_fb_tile(PixmapPtr dst, RegionPtr, int x, int y, int w, int h,
                 PixmapPtr tile, int origin_x, int origin_y, int alu, uint32_t plane_mask);
int xddx_fb_stipple(PixmapPtr dst, RegionPtr, int x, int y, int w, int h,
                    PixmapPtr stipple, int origin_x, int origin_y,
                    uint32_t fg, uint32_t bg, bool opaque, int alu, uint32_t plane_mask);
#endif
