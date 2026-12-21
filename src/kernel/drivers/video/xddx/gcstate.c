/* Native scratch GC lifetime and failure-atomic client clip glue.
 * Rendering and composite clipping live in the single shared FB/MI server.
 * SPDX-License-Identifier: MIT */
#include "xddx_gc.h"

struct xddx_gc_node {
    GC gc;
    struct xddx_gc_node *next;
};

static struct xddx_screen *screen_state(ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 ||
        screen->myNum >= (int)XDDX_MAX_SCREENS) return NULL;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    return screen == &s->screen ? s : NULL;
}
static struct xddx_gc_node **find(const GC *gc)
{
    if (!xddx_current || !gc) return NULL;
    /* Compare addresses before dereferencing: borrowed stack GCs and
     * already released records are never mistaken for managed storage. */
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        struct xddx_gc_node **link = &xddx_current->screens[i].gcs;
        while (*link) {
            if (&(*link)->gc == gc) return link;
            link = &(*link)->next;
        }
    }
    return NULL;
}
GCPtr xddx_gc_create(ScreenPtr screen, int depth)
{
    struct xddx_screen *s = screen_state(screen);
    if (!s || !BitsPerPixel(depth)) return NULL;
    struct xddx_gc_node *node = xcalloc(1, sizeof(*node));
    if (!node) return NULL;
    node->gc.pScreen = screen;
    node->gc.depth = depth;
    node->gc.alu = GXcopy;
    node->gc.planemask = ~0UL;
    node->gc.bgPixel = 1;
    node->gc.tileIsPixel = 1;
    node->gc.graphicsExposures = 1;
    node->gc.miTranslate = 1;
    node->gc.serialNumber = NEXT_SERIAL_NUMBER;
    node->next = s->gcs;
    s->gcs = node;
    return &node->gc;
}
static void replace_clip(GCPtr gc, RegionPtr region)
{
    miDestroyClip(gc);
    gc->clientClip = region;
    gc->clientClipType = region ? CT_REGION : CT_NONE;
    gc->stateChanges |= XDDX_GC_CLIP_MASK;
}
int xddx_gc_set_clip(GCPtr gc, const RegionRec *region)
{
    if (!find(gc) || (region && REGION_NAR(region))) return -22;
    RegionPtr copy = NULL;
    if (region) {
        copy = REGION_CREATE(gc->pScreen, NULL, 0);
        if (!copy || REGION_NAR(copy)) return -12;
        if (!REGION_COPY(gc->pScreen, copy, (RegionPtr)region)) {
            REGION_DESTROY(gc->pScreen, copy);
            return -12;
        }
    }
    replace_clip(gc, copy);
    return 0;
}
int xddx_gc_set_clip_rects(GCPtr gc, int count, const xRectangle *rects, int ordering)
{
    if (!find(gc) || count < 0 || count > XDDX_GC_MAX_BATCH ||
        (count && !rects) || (ordering != CT_UNSORTED && ordering != CT_YSORTED &&
                             ordering != CT_YXSORTED && ordering != CT_YXBANDED)) return -22;
    /* Protocol VerifyRectOrder is outside this native API. Always ask the
     * original MI code to canonicalize, including a claimed YXBANDED list. */
    RegionPtr region = RECTS_TO_REGION(gc->pScreen, count, (xRectangle *)rects, CT_UNSORTED);
    if (!region) return -12;
    if (REGION_NAR(region)) {
        REGION_DESTROY(gc->pScreen, region);
        return -12;
    }
    replace_clip(gc, region);
    return 0;
}
int xddx_gc_copy_clip(GCPtr dst, GCPtr src)
{
    if (!find(dst) || !find(src) || dst->pScreen != src->pScreen) return -22;
    if (dst == src) return 0;
    return xddx_gc_set_clip(dst, src->clientClip);
}
int xddx_gc_set_clip_bitmap(GCPtr gc, PixmapPtr bitmap)
{
    if (!find(gc) || (bitmap && bitmap->drawable.pScreen != gc->pScreen)) return -22;
    if (!bitmap) return xddx_gc_set_clip(gc, NULL);
    RegionPtr region = NULL;
    int error = xddx_fb_bitmap_region(bitmap, &region);
    if (error) return error;
    replace_clip(gc, region);
    return 0;
}
int xddx_gc_prepare(PixmapPtr pixmap, const GC *borrowed)
{
    if (!find(borrowed)) return 0; /* existing synchronous borrowed GC */
    GCPtr gc = (GCPtr)borrowed;
    if (xddx_fb_validate(pixmap) || gc->pScreen != pixmap->drawable.pScreen ||
        gc->depth != pixmap->drawable.depth ||
        (gc->clientClipType != CT_NONE && gc->clientClipType != CT_REGION) ||
        (gc->clientClipType == CT_REGION &&
         (!gc->clientClip || REGION_NAR((RegionPtr)gc->clientClip)))) return -22;
    /* Original MI local-pixmap branch, on temporary state: no caller clip
     * translation and no old-composite destruction before all allocations
     * and intersections succeed. Recompute on every fill, including changes
     * of drawable, dimensions and clip origin without a serial notification. */
    GC local = *gc;
    local.freeCompClip = 0;
    local.pCompositeClip = NULL;
    int error = xddx_gc_raw_composite(&local, &pixmap->drawable);
    if (error) {
        if (local.pCompositeClip) REGION_DESTROY(gc->pScreen, local.pCompositeClip);
        return error;
    }
    if (gc->freeCompClip) REGION_DESTROY(gc->pScreen, gc->pCompositeClip);
    gc->pCompositeClip = local.pCompositeClip;
    gc->freeCompClip = 1;
    gc->stateChanges &= ~XDDX_GC_CLIP_MASK;
    gc->serialNumber = pixmap->drawable.serialNumber;
    return 0;
}
int xddx_gc_destroy(GCPtr gc)
{
    struct xddx_gc_node **link = find(gc);
    if (!link) return -22;
    struct xddx_gc_node *node = *link;
    *link = node->next;
    miDestroyClip(gc);
    miDestroyGC(gc);
    dixFreePrivates(gc->devPrivates);
    xfree(node);
    return 0;
}
/* fx-intelops round 4 (item 1c): the record of a GC whose screen's
 * CreateGC installed its own funcs (fb's GC layer through UXA): FreeGC
 * already ran the funcs' DestroyClip and DestroyGC; only the record and its
 * privates go (dixFreeObjectWithPrivates). */
int xddx_gc_release(GCPtr gc)
{
    struct xddx_gc_node **link = find(gc);
    if (!link) return -22;
    struct xddx_gc_node *node = *link;
    *link = node->next;
    dixFreePrivates(gc->devPrivates);
    xfree(node);
    return 0;
}
void xddx_gc_screen_fini(ScreenPtr screen)
{
    struct xddx_screen *s = screen_state(screen);
    if (!s) return;
    while (s->gcs) (void)xddx_gc_destroy(&s->gcs->gc);
}
