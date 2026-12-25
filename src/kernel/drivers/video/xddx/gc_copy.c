/* The server's one scratch-GC CopyArea (fx-gpumerge round 6): the pixmap
 * path of X server 1.7.7's GetScratchGC/ValidateGC/exaCopyArea, serving
 * every DDX port (nouveau_dri2.c, radeon_dri2.c and ATI's present/window
 * copies) under the upstream names. miDoCopy (mi/micopy.c 175-300) clips
 * the destination rectangle by the composite clip, miCopyRegion (34-172)
 * orders the boxes, exaCopyNtoN (exa.c xddx_exa_copy_boxes) copies them on
 * the engine or, as upstream, through the CPU fallback. Only pixmap
 * drawables exist on this server; no X protocol drawing endpoint is
 * exposed. SPDX-License-Identifier: MIT */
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
/* miCopyRegion's box order: for a self copy whose source is above the
 * destination (dy < 0) the bands are walked bottom to top, and right to left
 * within a band when the source is to the left (dx < 0, dy <= 0 for
 * reverse). Writes the order into out[]. */
static void copy_order(const BoxRec *box, int n, Bool careful, int dx, int dy, BoxRec *out,
                       Bool *reverse, Bool *upsidedown)
{
    int at = 0;
    *upsidedown = careful && dy < 0;
    if (*upsidedown) {
        /* keep ordering in each band, reverse order of bands */
        for (int base = n - 1, next = n - 1; base >= 0; base = next) {
            while (next >= 0 && box[base].y1 == box[next].y1) next--;
            for (int i = next + 1; i <= base; i++) out[at++] = box[i];
        }
    } else for (int i = 0; i < n; i++) out[i] = box[i];
    *reverse = careful && dx < 0 && dy <= 0;
    if (careful && dx < 0) {
        /* reverse order of rects in each band */
        for (int base = 0, next = 0; base < n; base = next) {
            while (next < n && out[next].y1 == out[base].y1) next++;
            for (int i = base, j = next - 1; i < j; i++, j--) { BoxRec t = out[i]; out[i] = out[j]; out[j] = t; }
        }
    }
}
static RegionPtr copy_area(DrawablePtr src, DrawablePtr dst, GCPtr gc,
                           int sx, int sy, int w, int h, int dx, int dy)
{
    if (!src || !dst || !gc || src->type != DRAWABLE_PIXMAP || dst->type != DRAWABLE_PIXMAP ||
        src->pScreen != dst->pScreen || gc->pScreen != dst->pScreen || !xddx_fb_copy_storage(src, dst) ||
        !gc->pCompositeClip || REGION_NAR(gc->pCompositeClip) || w < 0 || h < 0 ||
        sx < 0 || sy < 0 || dx < 0 || dy < 0 || sx > (int)src->width - w || sy > (int)src->height - h ||
        dx > (int)dst->width - w || dy > (int)dst->height - h) { fault(); return NULL; }
    if (!w || !h || (xddx_current && xddx_current->fault)) return NULL;
    /* miDoCopy: the destination rectangle (the source is inside its
     * drawable, checked above) clipped by the composite clip. */
    BoxRec rect = {dx, dy, dx + w, dy + h};
    RegionRec region;
    REGION_INIT(gc->pScreen, &region, &rect, 1);
    if (!REGION_INTERSECT(gc->pScreen, &region, &region, gc->pCompositeClip)) {
        REGION_UNINIT(gc->pScreen, &region); fault(); return NULL;
    }
    int count = REGION_NUM_RECTS(&region);
    BoxRec one, *order = count > 1 ? xcalloc((unsigned)count, sizeof(BoxRec)) : &one;
    if (!order) { REGION_UNINIT(gc->pScreen, &region); fault(); return NULL; }
    if (count) {
        Bool reverse, upsidedown;
        int ddx = sx - dx, ddy = sy - dy;
        copy_order(REGION_RECTS(&region), count, src == dst, ddx, ddy, order, &reverse, &upsidedown);
        if (xddx_exa_copy_boxes((PixmapPtr)src, (PixmapPtr)dst, order, count, ddx, ddy, reverse, upsidedown,
                                gc->alu, gc->planemask)) fault();
    }
    if (order != &one) xfree(order);
    REGION_UNINIT(gc->pScreen, &region);
    return NULL; /* scratch GCs request no GraphicsExpose events */
}
static GCFuncs funcs = {.ValidateGC = validate_gc, .DestroyGC = (void (*)(GCPtr))FreeScratchGC,
                        .ChangeClip = change_clip, .DestroyClip = miDestroyClip};
static GCOps ops = {.CopyArea = copy_area};
/* fx-intelops round 4 (item 1c): on a screen whose port links fb's GC
 * layer (xddx_hooks fb_layer: the Intel UXA composition), a scratch GC is
 * dix/gc.c 1.7.7 CreateScratchGC's: the GC's defaults, then the screen's
 * CreateGC (fbCreateGC, wrapped by UXA's uxa_create_gc), which installs the
 * funcs and ops the driver's copy runs (I830DRI2CopyRegion: ChangeClip,
 * ValidateGC on a window, CopyArea through uxa_copy_area). FreeScratchGC is
 * then FreeGC (gc.c 790-812): the funcs' DestroyClip, the tile and stipple,
 * the funcs' DestroyGC, the record. */
static unsigned char default_dash[2] = {4, 4};   /* gc.c DefaultDash */
/* X11/X.h values (X protocol constants) and gc.h GCLastBit, for the GC
 * defaults below; the server's native headers name only some of them. */
enum { SCRATCH_CAP_BUTT = 1, SCRATCH_JOIN_MITER = 0, SCRATCH_EVEN_ODD = 0, SCRATCH_ARC_PIE_SLICE = 1,
       SCRATCH_CLIP_BY_CHILDREN = 0, SCRATCH_GC_LAST_BIT = 22 };
static GCPtr create_scratch(unsigned depth, ScreenPtr screen)
{
    GCPtr gc = xddx_gc_create(screen, (int)depth);
    if (!gc) return NULL;
    gc->serialNumber = 0;
    gc->fgPixel = 0;
    gc->lineStyle = LineSolid; gc->capStyle = SCRATCH_CAP_BUTT; gc->joinStyle = SCRATCH_JOIN_MITER;
    gc->fillStyle = FillSolid; gc->fillRule = SCRATCH_EVEN_ODD; gc->arcMode = SCRATCH_ARC_PIE_SLICE;
    gc->subWindowMode = SCRATCH_CLIP_BY_CHILDREN; gc->clientClipType = CT_NONE;
    gc->dashOffset = 0; gc->numInDashList = 2; gc->dash = default_dash;
    gc->stateChanges = (1UL << (SCRATCH_GC_LAST_BIT + 1)) - 1;
    gc->funcs = NULL; gc->ops = NULL;
    if (!screen->CreateGC || !screen->CreateGC(gc)) {
        if (gc->funcs) FreeScratchGC(gc);
        else (void)xddx_gc_release(gc);
        return NULL;
    }
    return gc;
}
GCPtr GetScratchGC(unsigned depth, ScreenPtr screen)
{
    if (XDDX_HOOK(fb_layer)) return create_scratch(depth, screen);
    GCPtr gc = xddx_gc_create(screen, depth);
    if (gc) { gc->funcs = &funcs; gc->ops = &ops; gc->graphicsExposures = FALSE; }
    return gc;
}
void FreeScratchGC(GCPtr gc)
{
    if (!gc || gc->funcs == &funcs || !gc->funcs) { (void)xddx_gc_destroy(gc); return; }
    gc->funcs->DestroyClip(gc);
    if (!gc->tileIsPixel && gc->tile.pixmap) gc->pScreen->DestroyPixmap(gc->tile.pixmap);
    if (gc->stipple) gc->pScreen->DestroyPixmap(gc->stipple);
    gc->funcs->DestroyGC(gc);
    if (gc->dash != default_dash) xfree(gc->dash);
    (void)xddx_gc_release(gc);
}
/* dix/gc.c 76-81 ValidateGC: the GC's funcs validate the accumulated
 * changes, which are then cleared, and the GC records the drawable's serial
 * (fb/fbgc.c fbValidateGC recomputes the composite clip when it differs). */
void ValidateGC(DrawablePtr draw, GCPtr gc)
{
    if (!gc || !gc->funcs || !gc->funcs->ValidateGC || !draw) { fault(); return; }
    gc->funcs->ValidateGC(gc, gc->stateChanges, draw);
    gc->stateChanges = 0;
    gc->serialNumber = draw->serialNumber;
}
