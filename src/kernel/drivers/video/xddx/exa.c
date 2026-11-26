/* Native EXA registration and screen-pixmap services, based on exa.c and
 * exa_accel.c of xorg-server 1.7.7. No chip programming or X Render clients.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "exa.h"

static struct xddx_screen *screen(ScreenPtr p)
{
    if (!p || p->myNum < 0 || p->myNum >= MAXSCREENS) return NULL;
    struct xddx_screen *s = xddx_screen(xf86Screens[p->myNum]);
    return s && &s->screen == p ? s : NULL;
}
static Bool usable(struct xddx_screen *s)
{
    struct xddx *p = xddx_current;
    if (!s || !s->exa || !p || p->state == XDDX_AWAY || p->state == XDDX_BORROWED_3D)
        return FALSE;
    if (s->exa_sync_failed && !p->fault) p->fault = "xddx_exa_sync_failed";
    return !p->fault;
}
ExaDriverPtr exaDriverAlloc(void) { return xcalloc(1, sizeof(ExaDriverRec)); }
Bool exaDriverInit(ScreenPtr pScreen, ExaDriverPtr info)
{
    struct xddx_screen *s = screen(pScreen);
    struct xddx *p = xddx_current;
    if (!s || !info || s->exa || s->xaa || info->exa_major != EXA_VERSION_MAJOR ||
        info->exa_minor > EXA_VERSION_MINOR || info->exa_minor < 0 ||
        !info->memoryBase || info->memoryBase != p->fb_map || !info->memorySize ||
        info->memorySize > p->fb_bytes || info->offScreenBase > info->memorySize ||
        info->pixmapOffsetAlign <= 0 || info->pixmapPitchAlign <= 0 ||
        info->maxX <= 0 || info->maxY <= 0 || !info->PrepareSolid || !info->Solid ||
        !info->DoneSolid || !info->PrepareCopy || !info->Copy || !info->DoneCopy ||
        !info->WaitMarker || (info->flags & EXA_HANDLES_PIXMAPS)) return FALSE;
    /* exa.c 1.7.7: without a pitch limit, assume the maxX pixel limit. */
    if (!info->maxPitchPixels && !info->maxPitchBytes) info->maxPitchPixels = info->maxX;
    s->exa = info;
    s->exa_sync_failed = false;
    info->needsSync = FALSE;
    info->lastMarker = 0;
    return TRUE;
}
void exaDriverFini(ScreenPtr pScreen)
{
    struct xddx_screen *s = screen(pScreen);
    if (!s || !s->exa) return;
    if (!usable(s)) return;
    exaWaitSync(pScreen);
    if (!usable(s) || s->exa->needsSync) return;
    s->exa = NULL; /* the DDX owns and frees ExaDriverRec */
}
Bool xddx_exa_pixmap_valid(PixmapPtr pixmap)
{
    struct xddx_screen *s = pixmap ? screen(pixmap->drawable.pScreen) : NULL;
    if (!s || !s->exa || pixmap->devKind <= 0 || !pixmap->drawable.width || !pixmap->drawable.height ||
        !pixmap->drawable.bitsPerPixel || pixmap->drawable.bitsPerPixel > 32) return FALSE;
    uintptr_t base = (uintptr_t)s->exa->memoryBase, address = (uintptr_t)pixmap->devPrivate.ptr;
    unsigned long bytes = s->exa->memorySize;
    uint64_t row = ((uint64_t)pixmap->drawable.width * pixmap->drawable.bitsPerPixel + 7) / 8;
    uint64_t span = (uint64_t)(pixmap->drawable.height - 1) * (unsigned)pixmap->devKind + row;
    return address >= base && address - base <= bytes && row <= (unsigned)pixmap->devKind &&
        span <= bytes - (address - base) && pixmap->drawable.width <= s->exa->maxX &&
        pixmap->drawable.height <= s->exa->maxY;
}
unsigned long exaGetPixmapOffset(PixmapPtr pixmap)
{
    if (!xddx_exa_pixmap_valid(pixmap)) return ~0ul;
    struct xddx_screen *s = screen(pixmap->drawable.pScreen);
    return (uintptr_t)pixmap->devPrivate.ptr - (uintptr_t)s->exa->memoryBase;
}
unsigned long exaGetPixmapPitch(PixmapPtr pixmap)
{ return pixmap && pixmap->devKind > 0 ? (unsigned long)pixmap->devKind : 0; }
void exaMarkSync(ScreenPtr pScreen)
{
    struct xddx_screen *s = screen(pScreen);
    if (!usable(s)) return;
    ExaDriverPtr exa = s->exa;
    exa->needsSync = TRUE;
    int marker = exa->MarkSync ? exa->MarkSync(pScreen) : 0;
    if (xddx_current->fault) { s->exa_sync_failed = true; return; }
    exa->lastMarker = marker;
}
void exaWaitSync(ScreenPtr pScreen)
{
    struct xddx_screen *s = screen(pScreen);
    if (usable(s) && s->exa->needsSync) {
        if (!s->exa->WaitMarker) {
            xddx_current->fault = "xddx_exa_wait_missing";
            s->exa_sync_failed = true;
            return;
        }
        s->exa->WaitMarker(pScreen, s->exa->lastMarker);
        if (xddx_current->fault) { s->exa_sync_failed = true; return; }
        s->exa->needsSync = FALSE;
    }
}
