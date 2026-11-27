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

/* Same native authority as the pixmap endpoint, checked on every call.
 * This never authenticates the renderer or substitutes a render minor for
 * the DDX primary. DRM owns the name/handle and reservation lifetimes. */
static RADEONInfoPtr present_screen(ScreenPtr screen)
{
    if (!xddx_current || xddx_current->fault || !screen || screen->myNum < 0 ||
        screen->myNum >= (int)XDDX_MAX_SCREENS || xddx_current->state != XDDX_ACTIVE) return NULL;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    if (&s->screen != screen || !s->open || !s->scrn || !s->scrn->vtSema ||
        !s->exa || xddx_exa_access_active(screen)) return NULL;
    RADEONInfoPtr info = RADEONPTR(s->scrn);
    if (!info || !info->kms_enabled || !info->dri2.enabled || !info->useEXA ||
        !info->cs || !info->cp || !info->accel_state || info->accel_state->exa != s->exa ||
        !info->bufmgr || !info->csm || ((struct radeon_cs_int *)info->cs)->csm != info->csm ||
        info->csm->fd != info->dri2.drm_fd || info->bufmgr->fd != info->dri2.drm_fd ||
        info->drmmode.fd != info->dri2.drm_fd || drmIsMaster(info->dri2.drm_fd) <= 0) return NULL;
    return info;
}
static int present_error(int error)
{
    if (!error) return 0;
    return error == BadAccess ? -13 : error == BadAlloc ? -12 : error == BadImplementation ? -5 : -22;
}
int radeon_ddx_present_acquire(ScreenPtr screen, struct xddx_dri2_present *out)
{
    RADEONInfoPtr info = present_screen(screen);
    if (!info) return -13;
    if (!out || !screen->GetScreenPixmap) return -22;
    PixmapPtr front = screen->GetScreenPixmap(screen);
    if (!image_valid(front, screen, info->bufmgr)) return -22;
    struct xddx_dri2_present image;
    int error = xddx_dri2_present_acquire(&front->drawable, front->drawable.depth, &image);
    if (error) return present_error(error);
    unsigned attachments[] = {DRI2BufferBackLeft, front->drawable.depth};
    int width, height, count;
    DRI2BufferPtr *buffers = DRI2GetBuffersWithFormat(&front->drawable, &width, &height,
                                                     attachments, 1, &count);
    struct dri2_buffer_priv *back = buffers && count == 2 ? buffers[0]->driverPrivate : NULL;
    struct dri2_buffer_priv *scanout = buffers && count == 2 ? buffers[1]->driverPrivate : NULL;
    struct radeon_exa_pixmap_priv *src = back ? exaGetPixmapDriverPrivate(back->pixmap) : NULL;
    struct radeon_exa_pixmap_priv *dst = scanout ? exaGetPixmapDriverPrivate(scanout->pixmap) : NULL;
    if (!back || !scanout || !image_valid(back->pixmap, screen, info->bufmgr) ||
        !image_valid(scanout->pixmap, screen, info->bufmgr) || !src || !dst ||
        !( ((struct radeon_bo_int *)src->bo)->domains & RADEON_GEM_DOMAIN_VRAM) ||
        dst->bo != info->front_bo || src->bo == dst->bo || src->bo->handle == dst->bo->handle) {
        (void)xddx_dri2_present_release(screen, image.token);
        return -22;
    }
    *out = image;
    return 0;
}
int radeon_ddx_present_submit(ScreenPtr screen, unsigned token)
{
    RADEONInfoPtr info = present_screen(screen);
    if (!info) return -13;
    PixmapPtr front = screen->GetScreenPixmap ? screen->GetScreenPixmap(screen) : NULL;
    if (!image_valid(front, screen, info->bufmgr)) return -22;
    struct radeon_exa_pixmap_priv *priv = exaGetPixmapDriverPrivate(front);
    if (priv->bo != info->front_bo) return -22;
    int error = xddx_dri2_present_copy(&front->drawable, token);
    if (error) return present_error(error);
    radeon_cs_flush_indirect(xf86Screens[screen->myNum]);
    return xddx_current->fault ? -5 : 0;
}
int radeon_ddx_present_release(ScreenPtr screen, unsigned token)
{
    return present_error(xddx_dri2_present_release(screen, token));
}
