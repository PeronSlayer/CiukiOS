/* Native bindings for pinned EXA payload/Xv key fill/XvMC refusal semantics.
 * No X extension or driver acceleration is fabricated here.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "damage.h"
#include "xf86xvmc.h"
#include <limits.h>

#include "gen/xf86xvmc.c.inc"
/* xf86xvmc.c refuses first if XvMCScreenInitProc is absent. Native xddx has
 * no XvMC protocol/resource provider. Publish no hooks or resources. */
Bool xf86XvMCScreenInit(ScreenPtr screen, int count, XF86MCAdaptorPtr *adaptors)
{
    (void)screen; (void)count; (void)adaptors;
    return FALSE;
}
static Bool native_pixmap(PixmapPtr pixmap)
{
    if (!xddx_current || !pixmap || pixmap->drawable.type != DRAWABLE_PIXMAP || !pixmap->drawable.pScreen)
        return FALSE;
    ScreenPtr screen = pixmap->drawable.pScreen;
    if (screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    struct xddx_screen *state = &xddx_current->screens[screen->myNum];
    return state->used && state->scrn && state->scrn == xf86Screens[screen->myNum] && state->scrn->pScreen == screen;
}
/* exa.c: driverPriv is borrowed from the EXA pixmap record. It is not a BO
 * allocation or ownership grant. The native port must detach it at teardown. */
Bool xddx_bind_pixmap_driver_private(PixmapPtr pixmap, pointer payload)
{
    if (!native_pixmap(pixmap) || (pixmap->exa_instance && pixmap->exa_instance != xddx_current) ||
        xddx_current->damage_dispatch || (payload && xddx_current->fault)) return FALSE;
    pixmap->exa_instance = payload ? xddx_current : NULL;
    pixmap->exa_driver_private = payload;
    return TRUE;
}
pointer exaGetPixmapDriverPrivate(PixmapPtr pixmap)
{
    return native_pixmap(pixmap) && pixmap->exa_instance == xddx_current ? pixmap->exa_driver_private : NULL;
}
/* xf86xv.c uses a foreground GC + PolyFillRect; native CPU pixmaps instead
 * bind the same clipped operation to their borrowed storage and notify damage.
 * Window/include-inferiors is an absent endpoint, and is refused. */
void xf86XVFillKeyHelperDrawable(DrawablePtr drawable, CARD32 key, RegionPtr region)
{
    if (!xddx_current || xddx_current->fault || !drawable || !region) return;
    PixmapPtr pixmap = (PixmapPtr)drawable;
    if (!native_pixmap(pixmap) || xddx_current->damage_dispatch || !pixmap->devPrivate.ptr ||
        !drawable->width || !drawable->height || drawable->depth < 1 || drawable->depth > drawable->bitsPerPixel ||
        (drawable->bitsPerPixel != 8 && drawable->bitsPerPixel != 16 &&
         drawable->bitsPerPixel != 24 && drawable->bitsPerPixel != 32) ||
        pixmap->devKind < drawable->width * (drawable->bitsPerPixel / 8) ||
        pixmap->devKind > INT_MAX / drawable->height) {
        xddx_current->fault = "xv_key_drawable_refused"; return;
    }
    ScreenPtr screen = drawable->pScreen;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    if (!scrn->vtSema) return;
    RegionRec clipped, bounds;
    BoxRec box = {drawable->x, drawable->y, drawable->x + drawable->width, drawable->y + drawable->height};
    if ((int)drawable->x + drawable->width > SHRT_MAX || (int)drawable->y + drawable->height > SHRT_MAX) {
        xddx_current->fault = "xv_key_bounds_refused"; return;
    }
    REGION_NULL(screen, &clipped); REGION_INIT(screen, &bounds, &box, 1);
    if (!REGION_INTERSECT(screen, &clipped, region, &bounds)) return;
    unsigned bytes = drawable->bitsPerPixel / 8;
    CARD32 mask = drawable->depth == 32 ? 0xffffffffu : (1u << drawable->depth) - 1;
    BoxPtr rects = REGION_RECTS(&clipped);
    int count = REGION_NUM_RECTS(&clipped);
    for (int r = 0; r < count; r++) {
        for (int y = rects[r].y1 - drawable->y; y < rects[r].y2 - drawable->y; y++) {
            unsigned char *row = (unsigned char *)pixmap->devPrivate.ptr + (unsigned long)y * pixmap->devKind;
            for (int x = rects[r].x1 - drawable->x; x < rects[r].x2 - drawable->x; x++) {
                unsigned char *pixel = row + (unsigned)x * bytes;
                CARD32 old = 0;
                for (unsigned b = 0; b < bytes; b++) old |= (CARD32)pixel[b] << (8 * b);
                CARD32 value = (old & ~mask) | (key & mask);
                for (unsigned b = 0; b < bytes; b++) pixel[b] = value >> (8 * b);
            }
        }
    }
    DamageDamageRegion(drawable, &clipped);
    /* Pinned helper leaves its caller's region in drawable coordinates. */
    if (!xddx_current->fault) REGION_TRANSLATE(screen, region, -drawable->x, -drawable->y);
    REGION_UNINIT(screen, &clipped);
}
