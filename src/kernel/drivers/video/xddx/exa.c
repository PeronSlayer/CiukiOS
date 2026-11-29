/* Native EXA registration and screen-pixmap services, based on exa.c and
 * exa_accel.c of xorg-server 1.7.7. No chip programming or X Render clients.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "exa.h"
#include "xddx_objects.h"
#include <limits.h>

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
Bool xddx_exa_usable(ScreenPtr pScreen) { return usable(screen(pScreen)); }
ExaDriverPtr exaDriverAlloc(void) { return xcalloc(1, sizeof(ExaDriverRec)); }
Bool exaDriverInit(ScreenPtr pScreen, ExaDriverPtr info)
{
    struct xddx_screen *s = screen(pScreen);
    struct xddx *p = xddx_current;
    if (!s || p->framebuffer_owner || !info || s->exa || s->xaa || info->exa_major != EXA_VERSION_MAJOR ||
        info->exa_minor > EXA_VERSION_MINOR || info->exa_minor < 0 ||
        (!(info->flags & EXA_HANDLES_PIXMAPS) &&
         (!info->memoryBase || info->memoryBase != p->fb_map || !info->memorySize ||
          info->memorySize > p->fb_bytes || info->offScreenBase > info->memorySize)) ||
        info->pixmapOffsetAlign <= 0 || info->pixmapPitchAlign <= 0 ||
        info->maxX <= 0 || info->maxY <= 0 || !info->PrepareSolid || !info->Solid ||
        !info->DoneSolid || !info->PrepareCopy || !info->Copy || !info->DoneCopy ||
        !info->WaitMarker || ((info->flags & EXA_MIXED_PIXMAPS) && !(info->flags & EXA_HANDLES_PIXMAPS))) return FALSE;
    /* exa.c 1.7.7: without a pitch limit, assume the maxX pixel limit. */
    if (!info->maxPitchPixels && !info->maxPitchBytes) info->maxPitchPixels = info->maxX;
    s->exa = info;
    s->exa_sync_failed = false;
    s->exa_offscreen_counter = 0;
    info->needsSync = FALSE;
    info->lastMarker = 0;
    if ((info->flags & EXA_HANDLES_PIXMAPS) && !xddx_exa_storage_init(pScreen)) {
        s->exa = NULL;
        return FALSE;
    }
    return TRUE;
}
void exaDriverFini(ScreenPtr pScreen)
{
    struct xddx_screen *s = screen(pScreen);
    if (!s || !s->exa) return;
    /* fx-r300 c22 (f7-family-radeon-r300.md 21.35): a screen closed while
     * its VT is away (a KMS server ending on a switched VT) touches no
     * hardware, as upstream 1.7.7 there: pixmaps are destroyed through the
     * driver's DestroyPixmap by FreeResources whatever the VT (exa_driver.c
     * exaDestroyPixmap_driver: no sync), ExaOffscreenFini only frees the
     * area records (exa_offscreen.c), exaDriverFini itself does nothing.
     * Without this the DDX's CloseScreen freed its ExaDriverRec with the
     * storage records still naming it. A latched fault, or work still
     * pending (needsSync: nothing proved the engine idle before the VT
     * went), still stops here; xddx_leave's quiesce synced it otherwise. */
    struct xddx *p = xddx_current;
    const Bool away = p && p->state == XDDX_AWAY && !p->fault && !s->exa->needsSync;
    if (!away) {
        if (!usable(s)) return;
        exaWaitSync(pScreen);
        if (!usable(s) || s->exa->needsSync) return;
    }
    if (!xddx_exa_storage_fini(pScreen)) return;
    while (s->exa->offScreenAreas) {
        ExaOffscreenArea *area = s->exa->offScreenAreas;
        if (area->save && !away) area->save(pScreen, area);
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
void ExaOffscreenMarkUsed(PixmapPtr pixmap)
{
    struct xddx_screen *s = pixmap ? screen(pixmap->drawable.pScreen) : NULL;
    /* Upstream driver pixmaps have no ExaPixmapPriv.area. Their BO
     * migration/usage belongs to the DDX, not EXA's resident allocator. */
    if (!usable(s) || (s->exa->flags & EXA_HANDLES_PIXMAPS) || !xddx_exa_pixmap_valid(pixmap)) return;
    unsigned long offset = exaGetPixmapOffset(pixmap);
    uint64_t span = (uint64_t)(pixmap->drawable.height - 1) * (unsigned)pixmap->devKind +
                   ((uint64_t)pixmap->drawable.width * pixmap->drawable.bitsPerPixel + 7) / 8;
    for (ExaOffscreenArea *area = s->exa->offScreenAreas; area; area = area->next) {
        /* Native areas are locked allocations, with base_offset=offset.
         * Use the usable offset explicitly, as upstream ExaPixmapPriv.area. */
        if (area->state == ExaOffscreenAvail || area->offset < 0 || area->size <= 0 ||
            offset < (unsigned)area->offset) continue;
        uint64_t end = (uint64_t)(unsigned)area->base_offset + (unsigned)area->size;
        if (offset <= end && span <= end - offset) {
            area->last_use = s->exa_offscreen_counter++;
            return;
        }
    }
}
Bool xddx_exa_pixmap_valid(PixmapPtr pixmap)
{
    struct xddx_screen *s = pixmap ? screen(pixmap->drawable.pScreen) : NULL;
    if (!s || !s->exa || pixmap->devKind <= 0 || !pixmap->drawable.width || !pixmap->drawable.height ||
        !pixmap->drawable.bitsPerPixel || pixmap->drawable.bitsPerPixel > 32) return FALSE;
    if (s->exa->flags & EXA_HANDLES_PIXMAPS)
        return xddx_exa_gpu_ready(pixmap) && exaPixmapIsOffscreen(pixmap) && pixmap->drawable.width <= s->exa->maxX &&
            pixmap->drawable.height <= s->exa->maxY &&
            (!s->exa->maxPitchBytes || pixmap->devKind <= s->exa->maxPitchBytes) &&
            (!s->exa->maxPitchPixels ||
             (uint64_t)pixmap->devKind * 8 <= (uint64_t)s->exa->maxPitchPixels * pixmap->drawable.bitsPerPixel);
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
