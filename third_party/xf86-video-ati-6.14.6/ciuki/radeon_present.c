/* Platform entry into ATI's unchanged DRI2/EXA copy encoder. The generated
 * view adds checked failure exits; see PATCHES.md. SPDX-License-Identifier: MIT */
#include "gen/radeon_dri2.c"
#include "radeon_present.h"
#include "radeon_bo_int.h"
#include "radeon_cs_int.h"

static Bool image_valid(PixmapPtr pixmap, ScreenPtr screen, struct radeon_bo_manager *manager)
{
    if (!xddx_pixmap_tracked(pixmap) || !xddx_exa_gpu_ready(pixmap) || pixmap->drawable.type != DRAWABLE_PIXMAP ||
        pixmap->drawable.pScreen != screen || !pixmap->drawable.width || !pixmap->drawable.height ||
        pixmap->drawable.width > 8192 || pixmap->drawable.height > 8192 ||
        pixmap->drawable.x || pixmap->drawable.y || pixmap->devKind <= 0 ||
        (pixmap->drawable.bitsPerPixel != 16 && pixmap->drawable.bitsPerPixel != 32)) return FALSE;
    if (xddx_exa_managed_pixmap(pixmap) && !exaPixmapIsOffscreen(pixmap)) return FALSE;
    struct radeon_exa_pixmap_priv *priv = exaGetPixmapDriverPrivate(pixmap);
    if (!priv || !priv->bo || !priv->bo->handle || ((struct radeon_bo_int *)priv->bo)->bom != manager)
        return FALSE;
    unsigned cpp = pixmap->drawable.bitsPerPixel / 8u;
    return (unsigned)pixmap->devKind >= pixmap->drawable.width * cpp &&
        (uint64_t)(unsigned)pixmap->devKind * pixmap->drawable.height <= priv->bo->size;
}

int radeon_ddx_present_pixmaps(PixmapPtr source, PixmapPtr front)
{
    if (!xddx_current || xddx_current->fault) return -5;
    if (!xddx_pixmap_tracked(front) || source == front) return -22;
    ScreenPtr screen = front->drawable.pScreen;
    if (!screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return -22;
    struct xddx_screen *state = &xddx_current->screens[screen->myNum];
    ScrnInfoPtr scrn = state->scrn;
    if (&state->screen != screen || !state->open || !scrn || !scrn->vtSema ||
        xddx_current->state != XDDX_ACTIVE) return -13;
    RADEONInfoPtr info = RADEONPTR(scrn);
    if (!info || !info->kms_enabled || !info->dri2.enabled || !info->useEXA ||
        !info->cs || !info->bufmgr || !info->cp || !info->accel_state || !state->exa ||
        state->exa != info->accel_state->exa || state->exa->pixmapOffsetAlign <= 0 ||
        state->exa->pixmapPitchAlign <= 0 || state->exa->maxX <= 0 || state->exa->maxY <= 0 ||
        !state->exa->PrepareCopy || !state->exa->Copy || !state->exa->DoneCopy)
        return -95;
    const struct radeon_cs_int *cs = (const struct radeon_cs_int *)info->cs;
    if (!info->csm || cs->csm != info->csm || info->csm->fd != info->dri2.drm_fd ||
        info->bufmgr->fd != info->dri2.drm_fd || info->drmmode.fd != info->dri2.drm_fd) return -13;
    if (drmIsMaster(info->dri2.drm_fd) <= 0) return -13;
    exaMoveInPixmap(source);
    exaMoveInPixmap(front);
    if (!image_valid(source, screen, info->bufmgr) || !image_valid(front, screen, info->bufmgr) ||
        source->drawable.width != front->drawable.width || source->drawable.height != front->drawable.height ||
        source->drawable.depth != front->drawable.depth ||
        source->drawable.width > state->exa->maxX || source->drawable.height > state->exa->maxY ||
        source->drawable.bitsPerPixel != front->drawable.bitsPerPixel) return -22;
    struct radeon_exa_pixmap_priv *src = exaGetPixmapDriverPrivate(source);
    struct radeon_exa_pixmap_priv *dst = exaGetPixmapDriverPrivate(front);
    if (src->bo == dst->bo || src->bo->handle == dst->bo->handle || dst->bo != info->front_bo) return -22;
    /* The real primary/master check precedes the pinned previous-front
     * throttle. No render-node GEM_OPEN exception or synthetic master. */
    radeon_bo_ref(src->bo);
    radeon_bo_ref(dst->bo);
    struct dri2_buffer_priv sp = {.pixmap = source, .attachment = DRI2BufferBackLeft, .refcnt = 1};
    struct dri2_buffer_priv dp = {.pixmap = front, .attachment = DRI2BufferFrontLeft, .refcnt = 1};
    DRI2BufferRec sb = {.driverPrivate = &sp}, db = {.driverPrivate = &dp};
    BoxRec box = {0, 0, front->drawable.width, front->drawable.height};
    RegionRec region;
    REGION_INIT(screen, &region, &box, 1);
    radeon_dri2_copy_region(&front->drawable, &region, &db, &sb);
    REGION_UNINIT(screen, &region);
    if (!xddx_current->fault) radeon_cs_flush_indirect(scrn);
    int result = xddx_current->fault ? -5 : 0;
    radeon_bo_unref(src->bo);
    radeon_bo_unref(dst->bo);
    return result;
}
