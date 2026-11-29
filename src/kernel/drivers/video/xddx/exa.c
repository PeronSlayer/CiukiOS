/* Native EXA registration and screen-pixmap services, based on exa.c and
 * exa_accel.c of xorg-server 1.7.7. No chip programming or X Render clients.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "exa.h"
#include "xddx_objects.h"
#include "xddx_accel.h"
#include "xddx_fb.h"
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
/* exa_driver.c's EXA_HANDLES_PIXMAPS contract: BO storage belongs to the
 * DDX, while DIX owns the independent header. EXA_MIXED_PIXMAPS may use
 * tracked FB storage when the driver declines a resident allocation. */
struct xddx_exa_pixmap {
    struct xddx_exa_pixmap *next;
    PixmapPtr pixmap;
};
static void driver_detach(struct xddx_screen *s, struct xddx_exa_pixmap *n)
{
    /* Read the current binding: native DRI2 may exchange BO privates. */
    struct driver_private *binding = driver_private_key ?
        xddx_lookup_private(&n->pixmap->devPrivates, &driver_private_key) : NULL;
    if (binding && binding->instance == xddx_current) {
        s->exa->DestroyPixmap(&s->screen, binding->value);
        binding->value = NULL; binding->instance = NULL;
    }
    n->pixmap->devPrivate.ptr = NULL;
}
static int driver_attach(struct xddx_screen *s, PixmapPtr pix, int w, int h, int depth, unsigned usage)
{
    struct xddx_exa_pixmap *n = xcalloc(1, sizeof(*n));
    if (!n) return -12;
    int pitch = 0, bpp = xddx_bits_per_pixel(depth);
    void *priv = s->exa->CreatePixmap2(&s->screen, w, h, depth, usage, bpp, &pitch);
    if (!priv) { xfree(n); return -12; }
    if ((w && h && (pitch <= 0 || (uint64_t)w*bpp > (uint64_t)(unsigned)pitch*8 ||
                    (uint64_t)(unsigned)pitch*h > 0x7fffffffU))) {
        s->exa->DestroyPixmap(&s->screen, priv); xfree(n); return -22;
    }
    if (!xddx_bind_pixmap_driver_private(pix, priv)) {
        s->exa->DestroyPixmap(&s->screen, priv); xfree(n); return -12;
    }
    pix->drawable.width = w; pix->drawable.height = h;
    pix->drawable.depth = depth; pix->drawable.bitsPerPixel = bpp;
    pix->devKind = pitch; pix->devPrivate.ptr = NULL;
    n->pixmap = pix; n->next = s->exa_pixmaps; s->exa_pixmaps = n;
    return 0;
}
static PixmapPtr driver_create(ScreenPtr screen_ptr, int w, int h, int depth, unsigned usage)
{
    struct xddx_screen *s = screen(screen_ptr);
    if (!usable(s) || w < 0 || h < 0 || w > s->exa->maxX || h > s->exa->maxY ||
        !xddx_bits_per_pixel(depth)) return NULL;
    PixmapPtr pix = s->exa_create_saved(screen_ptr, 0, 0, depth, usage);
    if (!pix) return NULL;
    int e = driver_attach(s, pix, w, h, depth, usage);
    if (e) {
        s->exa_destroy_saved(pix);
        /* EXA_MIXED_PIXMAPS: a declined GPU allocation may retain ordinary
         * FB storage. Malformed driver pitches never select this path. */
        return e == -12 && (s->exa->flags & EXA_MIXED_PIXMAPS) ?
            s->exa_create_saved(screen_ptr, w, h, depth, usage) : NULL;
    }
    return pix;
}
static Bool driver_destroy(PixmapPtr pix)
{
    struct xddx_screen *s = pix ? screen(pix->drawable.pScreen) : NULL;
    if (!s || !s->exa_destroy_saved || pix->refcnt <= 0) return FALSE;
    if (pix->refcnt == 1) {
        /* A fault keeps the BO/header alive until owner recovery. */
        if (!usable(s)) return FALSE;
        struct xddx_exa_pixmap **link = &s->exa_pixmaps;
        while (*link && (*link)->pixmap != pix) link = &(*link)->next;
        if (*link) {
            struct xddx_exa_pixmap *n = *link;
            driver_detach(s, n); *link = n->next; xfree(n);
        }
    }
    return s->exa_destroy_saved(pix);
}
static Bool driver_init(struct xddx_screen *s)
{
    ScreenPtr screen_ptr = &s->screen;
    if (!screen_ptr->CreatePixmap || !screen_ptr->DestroyPixmap) return FALSE;
    /* EXA creates an empty driver record for the existing screen header;
     * the DDX binds its scanout at CreateScreenResources, after ScreenInit. */
    PixmapRec original = screen_ptr->pixmap;
    if (driver_attach(s, &screen_ptr->pixmap, 0, 0, original.drawable.depth, 0)) return FALSE;
    screen_ptr->pixmap.drawable = original.drawable;
    screen_ptr->pixmap.devKind = original.devKind;
    screen_ptr->pixmap.devPrivate = original.devPrivate;
    s->exa_create_saved = screen_ptr->CreatePixmap; s->exa_destroy_saved = screen_ptr->DestroyPixmap;
    screen_ptr->CreatePixmap = driver_create; screen_ptr->DestroyPixmap = driver_destroy;
    return TRUE;
}
static void driver_fini(struct xddx_screen *s)
{
    while (s->exa_pixmaps) {
        struct xddx_exa_pixmap *n = s->exa_pixmaps;
        driver_detach(s, n); s->exa_pixmaps = n->next; xfree(n);
    }
    if (s->exa_create_saved) s->screen.CreatePixmap = s->exa_create_saved;
    if (s->exa_destroy_saved) s->screen.DestroyPixmap = s->exa_destroy_saved;
    s->exa_create_saved = NULL; s->exa_destroy_saved = NULL;
}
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
        !info->WaitMarker) return FALSE;
    if ((info->flags & EXA_HANDLES_PIXMAPS) &&
        (!info->CreatePixmap2 || !info->DestroyPixmap || !info->PixmapIsOffscreen ||
         !info->PrepareAccess || !info->FinishAccess)) return FALSE;
    /* exa.c 1.7.7: without a pitch limit, assume the maxX pixel limit. */
    if (!info->maxPitchPixels && !info->maxPitchBytes) info->maxPitchPixels = info->maxX;
    s->exa = info;
    s->exa_sync_failed = false;
    info->needsSync = FALSE;
    info->lastMarker = 0;
    if ((info->flags & EXA_HANDLES_PIXMAPS) && !driver_init(s)) { s->exa = NULL; return FALSE; }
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
    if (s->exa->flags & EXA_HANDLES_PIXMAPS) driver_fini(s);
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
    if (s->exa->flags & EXA_HANDLES_PIXMAPS)
        return xddx_pixmap_tracked(pixmap) && !xddx_current->fault &&
            pixmap->drawable.width <= s->exa->maxX && pixmap->drawable.height <= s->exa->maxY &&
            (uint64_t)pixmap->drawable.width * pixmap->drawable.bitsPerPixel <= (uint64_t)(unsigned)pixmap->devKind*8 &&
            s->exa->PixmapIsOffscreen(pixmap);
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

void exaMoveInPixmap(PixmapPtr pixmap)
{
    if (xddx_exa_pixmap_valid(pixmap)) return;
    struct xddx_screen *s = pixmap ? screen(pixmap->drawable.pScreen) : NULL;
    if (!usable(s) || !xddx_pixmap_tracked(pixmap) || xddx_fb_validate(pixmap) ||
        !(s->exa->flags & EXA_HANDLES_PIXMAPS)) return;
    void *cpu = pixmap->devPrivate.ptr;
    int pitch = pixmap->devKind;
    if (driver_attach(s, pixmap, pixmap->drawable.width, pixmap->drawable.height,
                       pixmap->drawable.depth, pixmap->usage_hint)) return;
    /* The CPU allocation remains part of this header's FB backing. Copy
     * its contents into the new resident object through driver CPU access. */
    if (s->exa->PrepareAccess(pixmap, EXA_PREPARE_DEST)) {
        if (!xddx_fb_validate(pixmap)) {
            unsigned row = ((unsigned)pixmap->drawable.width * pixmap->drawable.bitsPerPixel + 7) / 8;
            for (unsigned y = 0; y < pixmap->drawable.height; y++)
                memcpy((char *)pixmap->devPrivate.ptr + y * pixmap->devKind, (char *)cpu + y * pitch, row);
            s->exa->FinishAccess(pixmap, EXA_PREPARE_DEST);
            pixmap->devPrivate.ptr = NULL;
            return;
        }
        s->exa->FinishAccess(pixmap, EXA_PREPARE_DEST);
    }
    if (xddx_current->fault) return; /* retained until owner recovery */
    struct xddx_exa_pixmap *n = s->exa_pixmaps;
    driver_detach(s, n); s->exa_pixmaps = n->next; xfree(n);
    pixmap->devPrivate.ptr = cpu; pixmap->devKind = pitch;
}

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
int xddx_exa_prepare_cpu(PixmapPtr p, int index, void **saved)
{
    struct xddx_screen *s = p ? screen(p->drawable.pScreen) : NULL;
    if (!s || !saved || !xddx_pixmap_tracked(p) || xddx_current->fault ||
        xddx_current->state != XDDX_ACTIVE) return -16;
    *saved = p->devPrivate.ptr;
    if (!s->exa || !(s->exa->flags & EXA_HANDLES_PIXMAPS) || !s->exa->PixmapIsOffscreen(p))
        return p->devPrivate.ptr ? 0 : -22;
    if (!s->exa->PrepareAccess(p, index)) { p->devPrivate.ptr = *saved; return -5; }
    if (xddx_fb_validate(p)) {
        s->exa->FinishAccess(p, index); p->devPrivate.ptr = *saved; return -22;
    }
    return 0;
}
void xddx_exa_finish_cpu(PixmapPtr p, int index, void *saved)
{
    struct xddx_screen *s = p ? screen(p->drawable.pScreen) : NULL;
    if (!s) return;
    if (s->exa && (s->exa->flags & EXA_HANDLES_PIXMAPS) && s->exa->PixmapIsOffscreen(p))
        s->exa->FinishAccess(p, index);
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
