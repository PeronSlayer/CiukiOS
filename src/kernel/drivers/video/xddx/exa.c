/* Native EXA registration and screen-pixmap services, based on exa.c and
 * exa_accel.c of xorg-server 1.7.7. No chip programming or X Render clients.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "exa.h"
#include "xddx_objects.h"
#include "xddx_accel.h"
#include "xddx_fb.h"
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
/* EXA_HANDLES_PIXMAPS / EXA_MIXED_PIXMAPS storage (exa_driver.c,
 * exa_mixed.c): the server's one implementation is exa_pixmaps.c. */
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
    /* exa.c 1.7.7 exaDriverInit: a driver that handles its pixmaps names its
     * allocator (CreatePixmap or CreatePixmap2), DestroyPixmap and
     * PixmapIsOffscreen; CPU access goes through Prepare/FinishAccess. */
    if ((info->flags & EXA_HANDLES_PIXMAPS) &&
        ((!info->CreatePixmap && !info->CreatePixmap2) || !info->DestroyPixmap || !info->PixmapIsOffscreen ||
         !info->PrepareAccess || !info->FinishAccess)) return FALSE;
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
            (uint64_t)pixmap->drawable.width * pixmap->drawable.bitsPerPixel <= (uint64_t)(unsigned)pixmap->devKind * 8 &&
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
    return s->exa->flags & EXA_HANDLES_PIXMAPS ? 0 :
        (uintptr_t)pixmap->devPrivate.ptr - (uintptr_t)s->exa->memoryBase;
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
        if (!xddx_current->fault && XDDX_HOOK(sync_pixmap) &&
            XDDX_HOOK(sync_pixmap)(&pScreen->pixmap))
            xddx_current->fault = "xddx_exa_fence_failed";
        if (xddx_current->fault) { s->exa_sync_failed = true; return; }
        s->exa->needsSync = FALSE;
    }
}

/* exaMoveInPixmap/exaMoveOutPixmap: exa_pixmaps.c (exa_mixed.c). */

static int complete(PixmapPtr dst)
{
    exaMarkSync(dst->drawable.pScreen);
    exaWaitSync(dst->drawable.pScreen);
    if (!xddx_current->fault && XDDX_HOOK(sync_pixmap) && XDDX_HOOK(sync_pixmap)(dst))
        xddx_current->fault = "xddx_exa_fence_failed";
    return xddx_current->fault ? -5 : 0;
}
int xddx_exa_sync_pixmap(PixmapPtr dst)
{
    struct xddx_screen *s = dst ? screen(dst->drawable.pScreen) : NULL;
    if (!s || !usable(s) || !xddx_exa_pixmap_valid(dst)) return -22;
    return complete(dst);
}
/* A CPU view of a pixmap for a software fallback (exa_unaccel.c's
 * ExaCheck* wrappers: exaPrepareAccess, fb, exaFinishAccess): a managed
 * (EXA_HANDLES_PIXMAPS) pixmap through exa_pixmaps.c's balanced access, an
 * ordinary FB pixmap as it is. saved restores the header's pointer. */
int xddx_exa_prepare_cpu(PixmapPtr p, int index, void **saved)
{
    struct xddx_screen *s = p ? screen(p->drawable.pScreen) : NULL;
    if (!s || !saved || !xddx_pixmap_tracked(p) || xddx_current->fault ||
        xddx_current->state != XDDX_ACTIVE) return -16;
    *saved = p->devPrivate.ptr;
    if (!s->exa || !(s->exa->flags & EXA_HANDLES_PIXMAPS) || !xddx_exa_managed_pixmap(p))
        return p->devPrivate.ptr ? 0 : -22;
    if (!xddx_exa_prepare_access(p, index)) { p->devPrivate.ptr = *saved; return xddx_current->fault ? -5 : -16; }
    if (xddx_fb_validate(p)) {
        exaFinishAccess(&p->drawable, index); p->devPrivate.ptr = *saved; return -22;
    }
    return 0;
}
void xddx_exa_finish_cpu(PixmapPtr p, int index, void *saved)
{
    struct xddx_screen *s = p ? screen(p->drawable.pScreen) : NULL;
    if (!s) return;
    if (s->exa && (s->exa->flags & EXA_HANDLES_PIXMAPS) && xddx_exa_managed_pixmap(p))
        exaFinishAccess(&p->drawable, index);
    p->devPrivate.ptr = saved;
}
int xddx_exa_copy_pixmaps(PixmapPtr src, PixmapPtr dst, int sx, int sy, int dx, int dy,
                          int w, int h, int alu, uint32_t mask)
{
    struct xddx_screen *s = dst ? screen(dst->drawable.pScreen) : NULL;
    if (!s || !src || src->drawable.pScreen != dst->drawable.pScreen ||
        !xddx_pixmap_tracked(src) || !xddx_pixmap_tracked(dst) || w <= 0 || h <= 0 ||
        sx < 0 || sy < 0 || dx < 0 || dy < 0 || sx > (int)src->drawable.width - w ||
        sy > (int)src->drawable.height - h || dx > (int)dst->drawable.width - w ||
        dy > (int)dst->drawable.height - h || !xddx_fb_copy_storage(&src->drawable, &dst->drawable) ||
        src->drawable.bitsPerPixel != dst->drawable.bitsPerPixel || alu < GXclear || alu > GXset) return -22;
    if (xddx_current->fault || xddx_current->state != XDDX_ACTIVE) return -16;
    if (usable(s) && xddx_exa_pixmap_valid(src) && xddx_exa_pixmap_valid(dst)) {
        int xd = src == dst && sx < dx ? -1 : 1, yd = src == dst && sy < dy ? -1 : 1;
        if (s->exa->flags & EXA_TWO_BITBLT_DIRECTIONS) xd = yd = sy < dy || (sy == dy && sx < dx) ? -1 : 1;
        if (s->exa->PrepareCopy(src, dst, xd, yd, alu, mask)) {
            s->exa->Copy(dst, sx, sy, dx, dy, w, h); s->exa->DoneCopy(dst);
            return complete(dst);
        }
        if (xddx_current->fault) return -5;
    }
    void *sp, *dp;
    int e = xddx_exa_prepare_cpu(src, src == dst ? EXA_PREPARE_DEST : EXA_PREPARE_SRC, &sp);
    if (e) return e;
    if (src != dst) {
        e = xddx_exa_prepare_cpu(dst, EXA_PREPARE_DEST, &dp);
        if (e) { xddx_exa_finish_cpu(src, EXA_PREPARE_SRC, sp); return e; }
    } else dp = sp;
    e = xddx_fb_copy(src, dst, sx, sy, dx, dy, w, h, alu, mask);
    if (src != dst) xddx_exa_finish_cpu(src, EXA_PREPARE_SRC, sp);
    xddx_exa_finish_cpu(dst, EXA_PREPARE_DEST, dp);
    return e;
}
int xddx_exa_composite(int op, PicturePtr source, PicturePtr mask, PicturePtr dest,
                       int sx, int sy, int mx, int my, int dx, int dy, int w, int h)
{
    if (!dest || !dest->pDrawable || dest->pDrawable->type != DRAWABLE_PIXMAP ||
        !source || !source->pDrawable || source->pDrawable->type != DRAWABLE_PIXMAP ||
        (mask && (!mask->pDrawable || mask->pDrawable->type != DRAWABLE_PIXMAP))) return -95;
    PixmapPtr d = (PixmapPtr)dest->pDrawable, a = (PixmapPtr)source->pDrawable;
    PixmapPtr m = mask ? (PixmapPtr)mask->pDrawable : NULL;
    struct xddx_screen *s = screen(d->drawable.pScreen);
    /* Like EXA's Render migration: a mixed pixmap may still have FB-only
     * storage after CreatePixmap/CopyArea. The DDX samples BOs, so migrate
     * the operands before asking it to prepare the composite. */
    if (s && usable(s) && a->drawable.pScreen == d->drawable.pScreen &&
        (!m || m->drawable.pScreen == d->drawable.pScreen)) {
        exaMoveInPixmap(a);
        if (m) exaMoveInPixmap(m);
        exaMoveInPixmap(d);
    }
    if (!s || !usable(s) || !xddx_exa_pixmap_valid(d) || !xddx_exa_pixmap_valid(a) ||
        (m && !xddx_exa_pixmap_valid(m)) || a->drawable.pScreen != d->drawable.pScreen ||
        (m && m->drawable.pScreen != d->drawable.pScreen) || w <= 0 || h <= 0 || dx < 0 || dy < 0 ||
        dx > (int)d->drawable.width - w || dy > (int)d->drawable.height - h) return -22;
    if (!s->exa->CheckComposite || !s->exa->PrepareComposite || !s->exa->Composite || !s->exa->DoneComposite ||
        !s->exa->CheckComposite(op, source, mask, dest)) return -95;
    if (!s->exa->PrepareComposite(op, source, mask, dest, a, m, d)) return xddx_current->fault ? -5 : -95;
    s->exa->Composite(d, sx, sy, mx, my, dx, dy, w, h); s->exa->DoneComposite(d);
    return complete(d);
}
