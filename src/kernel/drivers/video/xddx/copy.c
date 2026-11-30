/* Native DRI2-to-EXA dispatch; the DDX emits every hardware command.
 * Clipping follows X server 1.7.7's pixmap-local copy contract.
 * SPDX-License-Identifier: MIT */
#include "xddx_copy.h"

static void fault(const char *reason)
{
    if (xddx_current && !xddx_current->fault) xddx_current->fault = reason;
}
static struct xddx_screen *ready(ScreenPtr screen)
{
    if (!xddx_current || xddx_current->fault || xddx_current->state != XDDX_ACTIVE || !screen ||
        screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return NULL;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    return s->open && &s->screen == screen && s->scrn && s->scrn->vtSema ? s : NULL;
}
static Bool backed(PixmapPtr p, ScreenPtr screen)
{
    return xddx_pixmap_tracked(p) && p->drawable.type == DRAWABLE_PIXMAP &&
        p->drawable.pScreen == screen && p->drawable.width && p->drawable.height &&
        p->drawable.width <= 8192 && p->drawable.height <= 8192 &&
        !p->drawable.x && !p->drawable.y && p->devKind > 0 &&
        (p->drawable.bitsPerPixel == 16 || p->drawable.bitsPerPixel == 32) &&
        (unsigned)p->devKind >= (unsigned)p->drawable.width * (p->drawable.bitsPerPixel / 8u) &&
        exaGetPixmapDriverPrivate(p) && xddx_exa_gpu_ready(p) &&
        (!xddx_exa_managed_pixmap(p) || exaPixmapIsOffscreen(p));
}
static RegionPtr copy_area(DrawablePtr src, DrawablePtr dst, GCPtr gc,
                          int sx, int sy, int w, int h, int dx, int dy)
{
    struct xddx_screen *s = ready(gc->pScreen);
    PixmapPtr from = (PixmapPtr)src, to = (PixmapPtr)dst;
    if (s && src && dst && src->type == DRAWABLE_PIXMAP && dst->type == DRAWABLE_PIXMAP) {
        exaMoveInPixmap(from); exaMoveInPixmap(to);
    }
    if (!s || !s->exa || !src || !dst || src == dst || !backed(from, gc->pScreen) ||
        !backed(to, gc->pScreen) || src->depth != dst->depth || gc->depth != dst->depth ||
        s->exa->maxX <= 0 || s->exa->maxY <= 0 || src->width > s->exa->maxX ||
        dst->width > s->exa->maxX || src->height > s->exa->maxY || dst->height > s->exa->maxY ||
        src->bitsPerPixel != dst->bitsPerPixel || gc->alu > GXset || sx < 0 || sy < 0 || dx < 0 || dy < 0 ||
        w < 0 || h < 0 || w > (int)src->width - sx || h > (int)src->height - sy ||
        w > (int)dst->width - dx || h > (int)dst->height - dy ||
        !s->exa->PrepareCopy || !s->exa->Copy || !s->exa->DoneCopy ||
        (gc->clientClip && REGION_NAR((RegionPtr)gc->clientClip))) {
        fault("xddx_copy_invalid"); return NULL;
    }
    if (!w || !h) return NULL;
    BoxRec box = {dx, dy, dx + w, dy + h};
    RegionRec clipped;
    REGION_INIT(gc->pScreen, &clipped, &box, 1);
    if (gc->clientClip && !REGION_INTERSECT(gc->pScreen, &clipped, &clipped, gc->clientClip)) {
        REGION_UNINIT(gc->pScreen, &clipped); fault("xddx_copy_clip_oom"); return NULL;
    }
    int count = REGION_NUM_RECTS(&clipped);
    if (count && !s->exa->PrepareCopy(from, to, 1, 1, gc->alu, gc->planemask))
        fault("xddx_copy_prepare_failed");
    if (count && !xddx_current->fault) {
        BoxPtr boxes = REGION_RECTS(&clipped);
        for (int i = 0; i < count && !xddx_current->fault; i++) {
            BoxRec b = boxes[i];
            s->exa->Copy(to, sx + b.x1 - dx, sy + b.y1 - dy, b.x1, b.y1,
                         b.x2 - b.x1, b.y2 - b.y1);
        }
        s->exa->DoneCopy(to);
    }
    REGION_UNINIT(gc->pScreen, &clipped);
    return NULL; /* no exposure region for this private pixmap-only GC */
}
static void change_clip(GCPtr gc, int type, pointer value, int count)
{
    if (type != CT_REGION || count || !value) { fault("xddx_copy_clip_invalid"); return; }
    int r = xddx_gc_set_clip(gc, value);
    REGION_DESTROY(gc->pScreen, value); /* ChangeClip takes ownership */
    if (r) fault("xddx_copy_clip_oom");
}
static const GCFuncs funcs = {.ChangeClip = change_clip};
static const GCOps ops = {.CopyArea = copy_area};
GCPtr xddx_copy_gc_get(unsigned depth, ScreenPtr screen)
{
    if (!ready(screen)) return NULL;
    GCPtr gc = xddx_gc_create(screen, depth);
    if (gc) { gc->funcs = (GCFuncs *)&funcs; gc->ops = (GCOps *)&ops; gc->graphicsExposures = FALSE; }
    return gc;
}
void xddx_copy_gc_free(GCPtr gc) { (void)xddx_gc_destroy(gc); }
void xddx_copy_gc_validate(DrawablePtr drawable, GCPtr gc)
{
    if (!gc || !drawable || !ready(gc->pScreen) ||
        !backed((PixmapPtr)drawable, gc->pScreen) || drawable->depth != gc->depth)
        fault("xddx_copy_validate_failed");
}
