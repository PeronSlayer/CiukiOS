/* Original OpenChrome DRI cache and libdrm hash on private native storage.
 * Presenter/resource exclusion and the locked drawable snapshot are held by
 * the caller. No client hardware lock, SAREA write or mapping is granted.
 * SPDX-License-Identifier: MIT */
#include "via_xvmc_drawable.h"
#include "xf86drm.h"
#include "drm_sarea.h"
#include <string.h>
#define malloc xddx_malloc
#define calloc xddx_calloc
#define free xddx_free
#define XFree xddx_free
#include "gen/xvmc_xf86drmRandom.h.inc"
#include "gen/xvmc_xf86drmRandom.c.inc"
#include "gen/xvmc_xf86drmHash.h.inc"
#include "gen/xvmc_xf86drmHash.c.inc"
struct chrome_xvmc_drawables {
    void *hash;
    drm_sarea_t area;
    PixmapPtr pixmap;
    RegionPtr clip;
    bool (*ready)(void *);
    void *ctx;
    unsigned references;
};
typedef struct chrome_xvmc_drawables NXD_Display;
typedef PixmapPtr NXD_Drawable;
static bool NXD_ready(NXD_Display *d) { return d && d->ready && d->ready(d->ctx); }
static Bool NXD_uniDRICreateDrawable(NXD_Display *d, int screen, PixmapPtr draw, drm_drawable_t *out)
{
    if (!NXD_ready(d) || !draw || draw != d->pixmap || screen != draw->drawable.pScreen->myNum) return FALSE;
    *out = 1; d->references++; return TRUE;
}
static void NXD_uniDRIDestroyDrawable(NXD_Display *d, int screen, PixmapPtr draw)
{ (void)screen; (void)draw; if (d->references) d->references--; }
static Bool NXD_uniDRIGetDrawableInfo(NXD_Display *d, int screen, PixmapPtr draw,
    unsigned *index, unsigned *stamp, int *x, int *y, int *w, int *h,
    int *front_count, drm_clip_rect_t **front, int *back_x, int *back_y,
    int *back_count, drm_clip_rect_t **back)
{
    if (!NXD_ready(d) || draw != d->pixmap || !d->clip ||
        screen != draw->drawable.pScreen->myNum || REGION_NAR(d->clip)) return FALSE;
    int count = REGION_NUM_RECTS(d->clip);
    if (count < 0 || (size_t)count > (size_t)-1 / sizeof(**front)) return FALSE;
    /* A zero-clip snapshot is a real empty drawable, not the original
     * no-update sentinel. Its owned zero-length allocation remains freeable. */
    drm_clip_rect_t *copy = xalloc(count ? (size_t)count * sizeof(*copy) : sizeof(*copy));
    if (!copy) return FALSE;
    BoxPtr boxes = REGION_RECTS(d->clip);
    for (int i=0; i<count; i++) copy[i]=(drm_clip_rect_t){boxes[i].x1,boxes[i].y1,boxes[i].x2,boxes[i].y2};
    if (!NXD_ready(d)) { xfree(copy); return FALSE; }
    *index=0; *stamp=d->area.drawableTable[0].stamp;
    *x=draw->drawable.x; *y=draw->drawable.y; *w=draw->drawable.width; *h=draw->drawable.height;
    *front_count=count; *front=copy; *back_count=0; *back=NULL; *back_x=*x; *back_y=*y;
    return TRUE;
}
/* The surrounding native guard owns the real server lock for the whole
 * operation. Original client unlock/relock edges borrow that exclusion. */
#undef DRM_UNLOCK
#undef DRM_LOCK
#undef DRM_LIGHT_LOCK
#define DRM_UNLOCK(fd, lock, context) ((void)0)
#define DRM_LOCK(fd, lock, context, flags) ((void)0)
#define DRM_LIGHT_LOCK(fd, lock, context) ((void)0)
#include "gen/via_xvmc_drawable.c.inc"

struct chrome_xvmc_drawables *chrome_xvmc_drawables_create(void)
{
    struct chrome_xvmc_drawables *d=xcalloc(1,sizeof(*d));
    if (!d) return NULL;
    d->hash=NXD_drmHashCreate();
    if (!d->hash) { xfree(d); return NULL; }
    return d;
}
int chrome_xvmc_drawable(struct chrome_xvmc_drawables **cache, PixmapPtr draw, RegionPtr clip,
                         bool (*ready)(void *), void *ctx, Bool *touched)
{
    if (!cache || !draw || !clip || REGION_NAR(clip) || !ready || !ready(ctx) || !touched) return -13;
    struct chrome_xvmc_drawables *d=*cache;
    if (!d) {
        d=chrome_xvmc_drawables_create(); if (!d) return -12;
        *cache=d;
    }
    d->pixmap=draw; d->clip=clip; d->ready=ready; d->ctx=ctx;
    /* Each native request owns a fresh locked snapshot. Invalidate the
     * original stamp even when geometry matches: clipping may have changed.
     * Cache entries/owned front/back arrays keep their upstream lifetime. */
    if (!++d->area.drawableTable[0].stamp) ++d->area.drawableTable[0].stamp;
    NXD_drawableInfo *info=NULL;
    int error=NXD_getDRIDrawableInfoLocked(d->hash,d,draw->drawable.pScreen->myNum,
        draw,0,0,0,&d->area,TRUE,&info,sizeof(*info));
    if (!error && NXD_ready(d)) *touched=info->touched;
    else error=1;
    d->pixmap=NULL; d->clip=NULL; d->ready=NULL; d->ctx=NULL;
    return error ? -13 : 0;
}
void chrome_xvmc_drawables_destroy(struct chrome_xvmc_drawables *d)
{
    if (!d) return;
    NXD_driDestroyHashContents(d->hash);
    NXD_drmHashDestroy(d->hash);
    xfree(d);
}
