/* Native validation for the shared pinned FB rectangle/span dispatch.
 * SPDX-License-Identifier: MIT */
#include "xddx_gc.h"

static int validate(PixmapPtr p, const GC *gc)
{
    if (xddx_fb_validate(p) || !gc || gc->pScreen != p->drawable.pScreen ||
        gc->depth != p->drawable.depth || gc->alu > GXset ||
        (gc->pCompositeClip && REGION_NAR(gc->pCompositeClip))) return -22;
    int prepared = xddx_gc_prepare(p, gc);
    if (prepared) return prepared;
    PixmapPtr pattern = NULL;
    if (gc->fillStyle == FillTiled && !gc->tileIsPixel) pattern = gc->tile.pixmap;
    if (gc->fillStyle == FillStippled || gc->fillStyle == FillOpaqueStippled) pattern = gc->stipple;
    if ((gc->fillStyle != FillSolid && !(gc->fillStyle == FillTiled && gc->tileIsPixel)) &&
        xddx_fb_validate_pattern(p, pattern, gc->fillStyle != FillTiled)) return -22;
    int error = xddx_fb_check_access(p);
    if (!error && pattern) error = xddx_fb_check_access(pattern);
    return error;
}
static int clip(PixmapPtr p, const GC *gc, RegionPtr result)
{
    BoxRec bounds = {0, 0, p->drawable.width, p->drawable.height};
    REGION_INIT(p->drawable.pScreen, result, &bounds, 1);
    if (gc->pCompositeClip && !REGION_INTERSECT(p->drawable.pScreen, result, result, gc->pCompositeClip)) {
        REGION_UNINIT(p->drawable.pScreen, result);
        return -12;
    }
    return 0;
}
int xddx_gc_fill_box(DrawablePtr d, GCPtr gc, int x, int y, int w, int h)
{
    PixmapPtr p = (PixmapPtr)d;
    switch (gc->fillStyle) {
    case FillSolid:
        return xddx_fb_fill(p, NULL, x, y, w, h, gc->fgPixel, gc->alu, gc->planemask);
    case FillTiled:
        if (gc->tileIsPixel)
            return xddx_fb_fill(p, NULL, x, y, w, h, gc->tile.pixel, gc->alu, gc->planemask);
        return xddx_fb_tile(p, NULL, x, y, w, h, gc->tile.pixmap,
                            gc->patOrg.x, gc->patOrg.y, gc->alu, gc->planemask);
    case FillStippled:
    case FillOpaqueStippled:
        return xddx_fb_stipple(p, NULL, x, y, w, h, gc->stipple, gc->patOrg.x, gc->patOrg.y,
                               gc->fgPixel, gc->bgPixel, gc->fillStyle == FillOpaqueStippled,
                               gc->alu, gc->planemask);
    }
    return -22;
}
int xddx_gc_fill_rects(PixmapPtr p, const GC *gc, int count, const xRectangle *rects)
{
    PixmapPtr pattern = gc && gc->fillStyle == FillTiled && !gc->tileIsPixel ? gc->tile.pixmap :
        gc && (gc->fillStyle == FillStippled || gc->fillStyle == FillOpaqueStippled) ? gc->stipple : NULL;
    XDDX_CPU_VIEWS(p, pattern);
    if (count < 0 || count > XDDX_GC_MAX_BATCH || (count && !rects)) return -22;
    int error = validate(p, gc);
    if (error || !count) return error;
    RegionRec effective;
    if ((error = clip(p, gc, &effective))) return error;
    GC local = *gc;
    local.pCompositeClip = &effective;
    /* The original routines do not modify the caller's arrays. The casts
     * only preserve their pinned signatures, shared with upstream UXA. */
    error = xddx_gc_raw_fbPolyFillRect(&p->drawable, &local, count, (xRectangle *)rects);
    REGION_UNINIT(gc->pScreen, &effective);
    return error;
}
int xddx_gc_fill_spans(PixmapPtr p, const GC *gc, int count, const DDXPointRec *points,
                      const int *widths, int sorted)
{
    PixmapPtr pattern = gc && gc->fillStyle == FillTiled && !gc->tileIsPixel ? gc->tile.pixmap :
        gc && (gc->fillStyle == FillStippled || gc->fillStyle == FillOpaqueStippled) ? gc->stipple : NULL;
    XDDX_CPU_VIEWS(p, pattern);
    if (count < 0 || count > XDDX_GC_MAX_BATCH || (count && (!points || !widths))) return -22;
    /* The original loop adds an int width to a signed 16-bit coordinate.
     * Check the entire array before any primitive can touch destination. */
    for (int i = 0; i < count; i++)
        if (widths[i] < 0 || (int64_t)points[i].x + widths[i] > INT32_MAX) return -22;
    int error = validate(p, gc);
    if (error || !count) return error;
    RegionRec effective;
    if ((error = clip(p, gc, &effective))) return error;
    GC local = *gc;
    local.pCompositeClip = &effective;
    error = xddx_gc_raw_fbFillSpans(&p->drawable, &local, count, (DDXPointPtr)points, (int *)widths, sorted);
    REGION_UNINIT(gc->pScreen, &effective);
    return error;
}
static void result(int error)
{
    if (error && xddx_current && !xddx_current->fault) xddx_current->fault = "x_gc_fill_failed";
}
void fbPolyFillRect(DrawablePtr d, GCPtr gc, int count, xRectangle *rects)
{
    if (!d || d->type != DRAWABLE_PIXMAP) { result(-22); return; }
    result(xddx_gc_fill_rects((PixmapPtr)d, gc, count, rects));
}
void fbFillSpans(DrawablePtr d, GCPtr gc, int count, DDXPointPtr points, int *widths, int sorted)
{
    if (!d || d->type != DRAWABLE_PIXMAP) { result(-22); return; }
    result(xddx_gc_fill_spans((PixmapPtr)d, gc, count, points, widths, sorted));
}
