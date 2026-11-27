/* Scratch-GC CopyArea for the native DRI2 pixmap path. No X protocol
 * drawing endpoint is exposed by these private records. SPDX-License-Identifier: MIT */
#include "xddx_gc.h"
#include "xddx_accel.h"
#include "xddx_events.h"
#include "xddx_fb.h"
static void fault(void)
{ if (xddx_current && !xddx_current->fault) xddx_current->fault = "xddx_copy_area_failed"; }
static void change_clip(GCPtr gc, int type, pointer value, int n)
{
    (void)n;
    if (type != CT_REGION || !value) { fault(); return; }
    int e = xddx_gc_set_clip(gc, value);
    REGION_DESTROY(gc->pScreen, value); /* ChangeClip consumes the supplied region */
    if (e) fault();
}
static void validate_gc(GCPtr gc, unsigned long changes, DrawablePtr draw)
{
    (void)changes;
    if (!gc || !draw || draw->type != DRAWABLE_PIXMAP || gc->pScreen != draw->pScreen || gc->depth != draw->depth) {
        fault(); return;
    }
    BoxRec bounds = {0, 0, draw->width, draw->height};
    RegionPtr result = REGION_CREATE(gc->pScreen, &bounds, 1);
    if (!result || REGION_NAR(result)) { if (result) REGION_DESTROY(gc->pScreen, result); fault(); return; }
    if (gc->clientClipType == CT_REGION) {
        RegionRec clip;
        REGION_NULL(gc->pScreen, &clip);
        Bool ok = REGION_COPY(gc->pScreen, &clip, gc->clientClip);
        if (ok) {
            REGION_TRANSLATE(gc->pScreen, &clip, gc->clipOrg.x, gc->clipOrg.y);
            ok = REGION_INTERSECT(gc->pScreen, result, result, &clip);
        }
        REGION_UNINIT(gc->pScreen, &clip);
        if (!ok) { REGION_DESTROY(gc->pScreen, result); fault(); return; }
    } else if (gc->clientClipType != CT_NONE) { REGION_DESTROY(gc->pScreen, result); fault(); return; }
    if (gc->freeCompClip && gc->pCompositeClip) REGION_DESTROY(gc->pScreen, gc->pCompositeClip);
    gc->pCompositeClip = result; gc->freeCompClip = 1;
}
static RegionPtr copy_area(DrawablePtr src, DrawablePtr dst, GCPtr gc,
                           int sx, int sy, int w, int h, int dx, int dy)
{
    if (!src || !dst || !gc || src->type != DRAWABLE_PIXMAP || dst->type != DRAWABLE_PIXMAP ||
        src->pScreen != dst->pScreen || !xddx_fb_copy_storage(src, dst) ||
        !gc->pCompositeClip || REGION_NAR(gc->pCompositeClip) || w < 0 || h < 0 ||
        sx < 0 || sy < 0 || dx < 0 || dy < 0 || sx > (int)src->width - w || sy > (int)src->height - h ||
        dx > (int)dst->width - w || dy > (int)dst->height - h) { fault(); return NULL; }
    if (!w || !h || (xddx_current && xddx_current->fault)) return NULL;
    int count = REGION_NUM_RECTS(gc->pCompositeClip);
    BoxPtr boxes = REGION_RECTS(gc->pCompositeClip);
    /* Native DRI2 copies equal-sized pixmaps. The reverse canonical region
     * traversal preserves source pixels for overlapping self copies. */
    Bool reverse = src == dst && (dy > sy || (dy == sy && dx > sx));
    for (int n = 0; n < count; n++) {
        BoxPtr box = &boxes[reverse ? count - n - 1 : n];
        int x1 = max(dx, box->x1), y1 = max(dy, box->y1);
        int x2 = min(dx + w, box->x2), y2 = min(dy + h, box->y2);
        if (x2 <= x1 || y2 <= y1) continue;
        int e = xddx_exa_copy_pixmaps((PixmapPtr)src, (PixmapPtr)dst,
                                     sx + x1 - dx, sy + y1 - dy, x1, y1, x2 - x1, y2 - y1,
                                     gc->alu, gc->planemask);
        if (e) { fault(); break; }
    }
    return NULL; /* scratch native GC requests no GraphicsExpose events */
}
static GCFuncs funcs = {.ValidateGC = validate_gc, .DestroyGC = (void (*)(GCPtr))FreeScratchGC,
                        .ChangeClip = change_clip, .DestroyClip = miDestroyClip};
static GCOps ops = {.CopyArea = copy_area};
GCPtr GetScratchGC(unsigned depth, ScreenPtr screen)
{
    GCPtr gc = xddx_gc_create(screen, depth);
    if (gc) { gc->funcs = &funcs; gc->ops = &ops; gc->graphicsExposures = FALSE; }
    return gc;
}
void FreeScratchGC(GCPtr gc) { (void)xddx_gc_destroy(gc); }
void ValidateGC(DrawablePtr draw, GCPtr gc)
{ if (gc && gc->funcs && gc->funcs->ValidateGC) gc->funcs->ValidateGC(gc, gc->stateChanges, draw); else fault(); }
