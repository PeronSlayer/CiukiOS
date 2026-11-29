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

/* fx-r300 c22 (docs/design/f7-family-radeon-r300.md 21.36): DRI2 for a GL
 * window, as Mesa's DRI2 loader uses an X server for a window drawable:
 * DRI2GetBuffers BackLeft gives the window its own back of the window's
 * size (radeon_dri2_create_buffer through the native window record,
 * xddx_dri2_window_acquire), and DRI2CopyRegion FrontLeft <- BackLeft of
 * the window's update region is radeon_dri2_copy_region (radeon_dri2.c
 * 439-506) with the window as the destination drawable: a scratch GC of
 * the destination's depth whose clip is the region, ValidateGC on the
 * window (its composite clip: the window's visible boxes), the previous
 * front waited for on a whole-window swap, CopyArea of the back at the
 * window's origin. Without a WindowRec the destination is the pixmap every
 * window is drawn into (GetWindowPixmap without Composite: the screen
 * pixmap), CopyArea's destination point is the window's origin on it, and
 * the clip is the visible boxes the caller computed (screen coordinates),
 * each inside the window and the screen. */
int radeon_ddx_window_acquire(ScreenPtr screen, unsigned width, unsigned height, struct xddx_dri2_present *out)
{
    RADEONInfoPtr info = present_screen(screen);
    if (!info) return -13;
    if (!out || !screen->GetScreenPixmap) return -22;
    PixmapPtr front = screen->GetScreenPixmap(screen);
    if (!image_valid(front, screen, info->bufmgr)) return -22;
    struct xddx_dri2_present image;
    int error = xddx_dri2_window_acquire(screen, width, height, front->drawable.depth, &image);
    if (error) return error == BadValue ? -22 : present_error(error);
    DRI2BufferPtr back = xddx_dri2_window_back(screen, image.token, NULL, NULL);
    struct dri2_buffer_priv *priv = back ? back->driverPrivate : NULL;
    struct radeon_exa_pixmap_priv *src = priv ? exaGetPixmapDriverPrivate(priv->pixmap) : NULL;
    if (!priv || !image_valid(priv->pixmap, screen, info->bufmgr) || !src ||
        !(((struct radeon_bo_int *)src->bo)->domains & RADEON_GEM_DOMAIN_VRAM) || src->bo == info->front_bo ||
        priv->pixmap->drawable.bitsPerPixel != front->drawable.bitsPerPixel) {
        (void)xddx_dri2_window_release(screen, image.token);
        return -22;
    }
    *out = image;
    return 0;
}
int radeon_ddx_window_copy(ScreenPtr screen, unsigned token, int x, int y, const BoxRec *boxes, unsigned count)
{
    RADEONInfoPtr info = present_screen(screen);
    if (!info) return -13;
    if (!boxes || !count || count > RADEON_DDX_WINDOW_BOXES) return -22;
    unsigned width = 0, height = 0;
    DRI2BufferPtr back = xddx_dri2_window_back(screen, token, &width, &height);
    if (!back) return -22;
    struct dri2_buffer_priv *priv = back->driverPrivate;
    PixmapPtr front = screen->GetScreenPixmap ? screen->GetScreenPixmap(screen) : NULL;
    if (!priv || !image_valid(front, screen, info->bufmgr) || !image_valid(priv->pixmap, screen, info->bufmgr))
        return -22;
    struct radeon_exa_pixmap_priv *dst = exaGetPixmapDriverPrivate(front);
    if (dst->bo != info->front_bo) return -22;
    /* The window's rectangle on the screen; every box inside it and the
     * screen (the caller's visible region, already clipped). */
    const long wx1 = x, wy1 = y, wx2 = (long)x + (long)width, wy2 = (long)y + (long)height;
    if (x < -8192 || y < -8192 || x > 8192 || y > 8192) return -22;
    for (unsigned i = 0; i < count; i++) {
        const BoxRec *b = &boxes[i];
        if (b->x1 >= b->x2 || b->y1 >= b->y2 || b->x1 < 0 || b->y1 < 0 || b->x2 > front->drawable.width ||
            b->y2 > front->drawable.height || b->x1 < wx1 || b->y1 < wy1 || b->x2 > wx2 || b->y2 > wy2) return -22;
    }
    RegionRec region;
    REGION_INIT(screen, &region, (BoxPtr)&boxes[0], 1);
    for (unsigned i = 1; i < count; i++) {
        RegionRec one;
        REGION_INIT(screen, &one, (BoxPtr)&boxes[i], 1);
        Bool ok = REGION_UNION(screen, &region, &region, &one);
        REGION_UNINIT(screen, &one);
        if (!ok) { REGION_UNINIT(screen, &region); return -12; }
    }
    GCPtr gc = GetScratchGC(front->drawable.depth, screen);
    RegionPtr clip = gc ? REGION_CREATE(screen, NULL, 0) : NULL;
    if (!gc || !clip || !REGION_COPY(screen, clip, &region)) {
        if (clip) REGION_DESTROY(screen, clip);
        if (gc) FreeScratchGC(gc);
        REGION_UNINIT(screen, &region);
        return -12;
    }
    (*gc->funcs->ChangeClip)(gc, CT_REGION, clip, 0);
    ValidateGC(&front->drawable, gc);
    /* A whole-window swap throttles on the previous one (the window's
     * pixmap: the front). */
    int result = 0;
    if (REGION_NUM_RECTS(&region) == 1) {
        BoxPtr e = REGION_EXTENTS(screen, &region);
        if (e->x1 == wx1 && e->y1 == wy1 && e->x2 == wx2 && e->y2 == wy2 && radeon_bo_wait(dst->bo)) result = -5;
    }
    if (!result) {
        Bool vsync = info->accel_state->vsync;
        info->accel_state->vsync = info->swapBuffersWait;
        (*gc->ops->CopyArea)(&priv->pixmap->drawable, &front->drawable, gc, 0, 0, (int)width, (int)height, x, y);
        info->accel_state->vsync = vsync;
    }
    FreeScratchGC(gc);
    REGION_UNINIT(screen, &region);
    if (result) return result;
    radeon_cs_flush_indirect(xf86Screens[screen->myNum]);
    return xddx_current->fault ? -5 : 0;
}
int radeon_ddx_window_release(ScreenPtr screen, unsigned token)
{
    int error = xddx_dri2_window_release(screen, token);
    return error == BadValue ? -22 : present_error(error);
}
