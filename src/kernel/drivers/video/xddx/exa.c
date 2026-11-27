/* Native EXA registration and screen-pixmap services, based on exa.c and
 * exa_accel.c of xorg-server 1.7.7. No chip programming or X Render clients.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "exa.h"
#include "xddx_objects.h"
#include <limits.h>

static int driver_private_key;
struct driver_private { struct xddx *instance; pointer value; };
Bool xddx_bind_pixmap_driver_private(PixmapPtr pixmap, pointer value)
{
    if (!xddx_pixmap_tracked(pixmap) || xddx_current->damage_dispatch ||
        (value && xddx_current->fault)) return FALSE;
    if (!dixRequestPrivate(&driver_private_key, sizeof(struct driver_private))) return FALSE;
    struct driver_private *p = dixLookupPrivate(&pixmap->devPrivates, &driver_private_key);
    if (!p) return FALSE;
    p->instance = value ? xddx_current : NULL;
    p->value = value; /* borrowed: no BO allocation or ownership grant */
    return TRUE;
}
pointer exaGetPixmapDriverPrivate(PixmapPtr pixmap)
{
    if (!xddx_pixmap_tracked(pixmap) || xddx_current->fault || !driver_private_key) return NULL;
    struct driver_private *p = xddx_lookup_private(&pixmap->devPrivates, &driver_private_key);
    return p && p->instance == xddx_current ? p->value : NULL;
}

static struct xddx_screen *screen(ScreenPtr p)
{
    if (!p || p->myNum < 0 || p->myNum >= MAXSCREENS) return NULL;
    struct xddx_screen *s = xddx_screen(xf86Screens[p->myNum]);
    return s && &s->screen == p ? s : NULL;
}
static Bool usable(struct xddx_screen *s)
{
    struct xddx *p = xddx_current;
    if (!s || !s->exa || !p || p->framebuffer_owner || p->state == XDDX_AWAY || p->state == XDDX_BORROWED_3D)
        return FALSE;
    if (s->exa_sync_failed && !p->fault) p->fault = "xddx_exa_sync_failed";
    return !p->fault;
}
ExaDriverPtr exaDriverAlloc(void) { return xcalloc(1, sizeof(ExaDriverRec)); }
Bool exaDriverInit(ScreenPtr pScreen, ExaDriverPtr info)
{
    struct xddx_screen *s = screen(pScreen);
    struct xddx *p = xddx_current;
    if (!s || p->framebuffer_owner || !info || s->exa || s->xaa || info->exa_major != EXA_VERSION_MAJOR ||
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
    while (s->exa->offScreenAreas) {
        ExaOffscreenArea *area = s->exa->offScreenAreas;
        if (area->save) area->save(pScreen, area);
        exaOffscreenFree(pScreen, area);
    }
    s->exa = NULL; /* the DDX owns and frees ExaDriverRec */
}
/* exa_offscreen.c's byte/alignment and save/free contracts for native,
 * resident driver storage. No migration/eviction of X pixmaps is exposed. */
ExaOffscreenArea *exaOffscreenAlloc(ScreenPtr pScreen, int size, int align,
                                   Bool locked, ExaOffscreenSaveProc save, pointer privData)
{
    struct xddx_screen *s = screen(pScreen);
    if (!s || xddx_current->framebuffer_owner || !s->exa || !locked || size <= 0 || align < 0 ||
        s->exa->memorySize > INT_MAX || s->exa->offScreenBase > s->exa->memorySize) return NULL;
    if (!align) align = 1;
    int offset = (int)s->exa->offScreenBase;
    ExaOffscreenArea *prev = NULL, *next = s->exa->offScreenAreas;
    for (;;) {
        int rem = offset % align, pad = rem ? align - rem : 0;
        if (offset > INT_MAX - pad) return NULL;
        offset += pad;
        int end = next ? next->base_offset : (int)s->exa->memorySize;
        if (offset <= end && size <= end - offset) break;
        if (!next) return NULL;
        offset = next->base_offset + next->size;
        prev = next; next = next->next;
    }
    ExaOffscreenArea *area = xcalloc(1, sizeof(*area));
    if (!area) return NULL;
    *area = (ExaOffscreenArea){.base_offset=offset, .offset=offset, .size=size,
        .align=align, .state=ExaOffscreenLocked, .save=save, .privData=privData,
        .prev=prev, .next=next};
    if (prev) prev->next = area; else s->exa->offScreenAreas = area;
    if (next) next->prev = area;
    return area;
}
ExaOffscreenArea *exaOffscreenFree(ScreenPtr pScreen, ExaOffscreenArea *area)
{
    struct xddx_screen *s = screen(pScreen);
    if (!s || xddx_current->framebuffer_owner || !s->exa || !area) return NULL;
    for (ExaOffscreenArea *n=s->exa->offScreenAreas; n; n=n->next) if (n==area) {
        if (n->prev) n->prev->next=n->next; else s->exa->offScreenAreas=n->next;
        if (n->next) n->next->prev=n->prev;
        xfree(n); return NULL; /* upstream: callers must not rely on the return */
    }
    return NULL;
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
