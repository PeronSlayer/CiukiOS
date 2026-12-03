/* Native EXA driver/mixed storage glue. Contracts: xorg-server 1.7.7
 * exa_driver.c, exa_mixed.c and exa.c. Chip memory/encoding stays in the DDX.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include <limits.h>

static int storage_key;
struct exa_storage {
    struct exa_storage *next;
    struct xddx *instance;
    PixmapPtr pixmap;
    ExaDriverPtr exa;
    pointer value, sys;
    int sys_pitch, gpu_pitch, index;
    unsigned access;
    Bool owned, sys_owned, external, mapped, sys_active, write;
};

static struct xddx_screen *state(ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS)
        return NULL;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    return screen == &s->screen && s->scrn ? s : NULL;
}
static struct exa_storage *storage(PixmapPtr pixmap, Bool create)
{
    if (!xddx_pixmap_tracked(pixmap)) return NULL;
    if (!storage_key && !create) return NULL;
    if (create && !dixRequestPrivate(&storage_key, sizeof(struct exa_storage))) return NULL;
    struct exa_storage *n = create ? dixLookupPrivate(&pixmap->devPrivates, &storage_key) :
        xddx_lookup_private(&pixmap->devPrivates, &storage_key);
    if (!n || (n->instance && n->instance != xddx_current)) return NULL;
    if (create && !n->instance) { n->instance = xddx_current; n->pixmap = pixmap; }
    return n;
}
Bool xddx_bind_pixmap_driver_private(PixmapPtr pixmap, pointer value)
{
    if (!xddx_current || xddx_current->damage_dispatch || (value && xddx_current->fault)) return FALSE;
    struct exa_storage *n = storage(pixmap, TRUE);
    if (!n || n->owned || n->access) return FALSE;
    n->value = value; /* borrowed fixture/owner private, never destroyed here */
    return TRUE;
}
pointer exaGetPixmapDriverPrivate(PixmapPtr pixmap)
{
    /* FinishAccess and destruction must still find their storage after an
     * operation latches a fault. This lookup never grants permission to draw. */
    struct exa_storage *n = storage(pixmap, FALSE);
    return n && (!xddx_current->fault || n->owned) ? n->value : NULL;
}
static Bool ready(struct xddx_screen *s)
{
    return s && s->exa && !xddx_current->fault && !xddx_current->damage_dispatch &&
        xddx_current->state != XDDX_AWAY && xddx_current->state != XDDX_BORROWED_3D;
}
Bool xddx_exa_gpu_ready(PixmapPtr p)
{
    struct exa_storage *n = storage(p, FALSE);
    return n && !n->access && ready(state(p->drawable.pScreen));
}
Bool xddx_exa_managed_pixmap(PixmapPtr p)
{
    struct exa_storage *n = storage(p, FALSE);
    return n && n->exa;
}
/* exaPixmapIsPinned's native meaning (render.c do_migration, fx-r300 c21):
 * a pixmap under CPU access or with external storage cannot migrate. */
Bool xddx_exa_access_pinned(PixmapPtr p)
{
    struct exa_storage *n = storage(p, FALSE);
    return n && (n->access || n->external);
}
Bool xddx_exa_access_active(ScreenPtr screen)
{
    struct xddx_screen *s = state(screen);
    for (struct exa_storage *n = s ? s->exa_pixmaps : NULL; n; n = n->next)
        if (n->access) return TRUE;
    return FALSE;
}
static void fault(const char *why)
{ if (xddx_current && !xddx_current->fault) xddx_current->fault = why; }
static void link_storage(struct xddx_screen *s, struct exa_storage *n)
{
    n->exa = s->exa;
    n->next = s->exa_pixmaps;
    s->exa_pixmaps = n;
}
static void unlink_storage(struct xddx_screen *s, struct exa_storage *n)
{
    struct exa_storage **p = &s->exa_pixmaps;
    while (*p && *p != n) p = &(*p)->next;
    if (*p) *p = n->next;
    n->next = NULL;
}
static void release_storage(struct exa_storage *n)
{
    if (n->owned && n->value) n->exa->DestroyPixmap(n->pixmap->drawable.pScreen, n->value);
    if (n->sys_owned) xfree(n->sys);
    n->value = n->sys = NULL;
    n->owned = n->sys_owned = FALSE;
    n->pixmap->devPrivate.ptr = NULL;
}
static Bool limits(PixmapPtr p, int pitch)
{
    return pitch >= 0 && (uint64_t)(unsigned)pitch * p->drawable.height <= INT_MAX &&
        (uint64_t)(unsigned)pitch * 8 >= (uint64_t)p->drawable.width * p->drawable.bitsPerPixel;
}
static Bool allocate_gpu(struct exa_storage *n)
{
    PixmapPtr p = n->pixmap;
    ExaDriverPtr e = n->exa;
    if (n->value) return TRUE;
    if (p->drawable.bitsPerPixel < 8 || p->drawable.width > e->maxX || p->drawable.height > e->maxY)
        return FALSE;
    int pitch = 0;
    pointer priv;
    if (e->CreatePixmap2) {
        priv = e->CreatePixmap2(p->drawable.pScreen, p->drawable.width, p->drawable.height,
                              p->drawable.depth, p->usage_hint, p->drawable.bitsPerPixel, &pitch);
    } else {
        uint64_t row = ((uint64_t)p->drawable.width * p->drawable.bitsPerPixel + 7) / 8;
        row = (row + e->pixmapPitchAlign - 1) / e->pixmapPitchAlign * e->pixmapPitchAlign;
        if (row > INT_MAX || row * p->drawable.height > INT_MAX) return FALSE;
        pitch = (int)row;
        priv = e->CreatePixmap(p->drawable.pScreen, pitch * p->drawable.height, e->pixmapOffsetAlign);
    }
    if (!priv) return FALSE;
    if (!limits(p, pitch) || (e->maxPitchBytes && pitch > e->maxPitchBytes) ||
        (e->maxPitchPixels && (uint64_t)(unsigned)pitch * 8 >
                              (uint64_t)e->maxPitchPixels * p->drawable.bitsPerPixel)) {
        e->DestroyPixmap(p->drawable.pScreen, priv); return FALSE;
    }
    n->value = priv;
    n->owned = TRUE;
    n->gpu_pitch = pitch;
    p->devKind = pitch;
    return TRUE;
}
static Bool system_storage(struct exa_storage *n)
{
    if (n->sys) return TRUE;
    if (!limits(n->pixmap, n->sys_pitch)) return FALSE;
    size_t bytes = (size_t)n->sys_pitch * n->pixmap->drawable.height;
    if (!bytes) return TRUE;
    n->sys = xcalloc(1, bytes);
    n->sys_owned = n->sys != NULL;
    return n->sys != NULL;
}
Bool exaPixmapIsOffscreen(PixmapPtr p)
{
    if (!xddx_pixmap_tracked(p)) return FALSE;
    struct xddx_screen *s = state(p->drawable.pScreen);
    if (!s || !s->exa || !(s->exa->flags & EXA_OFFSCREEN_PIXMAPS)) return FALSE;
    if (!(s->exa->flags & EXA_HANDLES_PIXMAPS)) return xddx_exa_pixmap_valid(p);
    struct exa_storage *n = storage(p, FALSE);
    if (!n || !n->value || n->sys_active) return FALSE;
    pointer saved = p->devPrivate.ptr;
    p->devPrivate.ptr = n->sys;
    Bool result = s->exa->PixmapIsOffscreen(p);
    p->devPrivate.ptr = saved;
    return result;
}
static PixmapPtr drawable_pixmap(DrawablePtr d)
{
    if (!d) return NULL;
    if (d->type == DRAWABLE_PIXMAP) return (PixmapPtr)d;
    return d->type == DRAWABLE_WINDOW && d->pScreen && d->pScreen->GetWindowPixmap ?
        d->pScreen->GetWindowPixmap((WindowPtr)d) : NULL;
}
Bool exaDrawableIsOffscreen(DrawablePtr d) { return exaPixmapIsOffscreen(drawable_pixmap(d)); }
void exaMoveInPixmap(PixmapPtr p)
{
    struct exa_storage *n = storage(p, FALSE);
    struct xddx_screen *s = p ? state(p->drawable.pScreen) : NULL;
    if (!n || !ready(s) || n->access || n->external || !n->exa || exaPixmapIsOffscreen(p)) return;
    Bool existed = n->value != NULL, was_system = n->sys_active;
    if (!allocate_gpu(n)) return;
    n->sys_active = FALSE;
    if (!exaPixmapIsOffscreen(p)) { n->sys_active = was_system; return; }
    if (n->sys && (!n->exa->UploadToScreen || !n->exa->UploadToScreen(p, 0, 0,
            p->drawable.width, p->drawable.height, n->sys, n->sys_pitch) || xddx_current->fault)) {
        /* DRI2/flink clients retain the identity of an existing driver BO.
         * Keep it and the authoritative CPU copy for a later retry. */
        if (!existed) {
            n->exa->DestroyPixmap(p->drawable.pScreen, n->value);
            n->value = NULL; n->owned = FALSE;
        }
        n->sys_active = TRUE; p->devKind = n->sys_pitch;
        return;
    }
    if (n->sys_owned) { xfree(n->sys); n->sys = NULL; n->sys_owned = FALSE; }
    p->devKind = n->gpu_pitch;
    p->devPrivate.ptr = NULL;
}
void exaMoveOutPixmap(PixmapPtr p)
{
    struct exa_storage *n = storage(p, FALSE);
    struct xddx_screen *s = p ? state(p->drawable.pScreen) : NULL;
    if (!n || !ready(s) || n->access || !n->exa || !(n->exa->flags & EXA_MIXED_PIXMAPS) ||
        !n->owned || !exaPixmapIsOffscreen(p) || !system_storage(n)) return;
    if (!n->gpu_pitch) n->gpu_pitch = p->devKind; /* borrowed front BO attached by drmmode */
    if (!n->exa->DownloadFromScreen(p, 0, 0, p->drawable.width, p->drawable.height,
                                   n->sys, n->sys_pitch) || xddx_current->fault) return;
    n->sys_active = TRUE; /* preserve the exported BO until final destruction */
    p->devKind = n->sys_pitch;
    p->devPrivate.ptr = NULL;
}
static PixmapPtr create_pixmap(ScreenPtr screen, int w, int h, int depth, unsigned usage)
{
    struct xddx_screen *s = state(screen);
    if (!ready(s) || w < 0 || h < 0 || w > 32767 || h > 32767) return NULL;
    PixmapPtr p = s->exa_create_pixmap(screen, 0, 0, depth, usage);
    if (!p) return NULL;
    struct exa_storage *n = storage(p, TRUE);
    if (!n || !s->exa_modify_pixmap(p, w, h, depth, 0, PixmapBytePad(w, depth), NULL)) {
        s->exa_destroy_pixmap(p); return NULL;
    }
    link_storage(s, n);
    n->sys_pitch = p->devKind;
    n->sys_active = (s->exa->flags & EXA_MIXED_PIXMAPS) && w && h;
    p->devPrivate.ptr = NULL;
    if ((!(s->exa->flags & EXA_MIXED_PIXMAPS) || ((!w || !h) && p->drawable.bitsPerPixel >= 8)) && !allocate_gpu(n)) {
        unlink_storage(s, n); release_storage(n); s->exa_destroy_pixmap(p); return NULL;
    }
    return p;
}
static Bool destroy_pixmap(PixmapPtr p)
{
    if (!xddx_pixmap_tracked(p)) return FALSE;
    struct xddx_screen *s = state(p->drawable.pScreen);
    struct exa_storage *n = storage(p, FALSE);
    if (!s || !s->exa_destroy_pixmap) return FALSE;
    if (p == &s->screen.pixmap) {
        if (p->refcnt <= 1) return FALSE;
        p->refcnt--; return TRUE; /* borrowed embedded header */
    }
    if (p->refcnt == 1 && n && n->exa) {
        if (n->access) return FALSE;
        /* fx-ddxnouveau (merged in fx-gpumerge round 3): a latched fault
         * keeps the driver's BO and the header until owner recovery; the
         * retained record keeps the module's unbind scanner blocked. */
        if (n->owned && n->value && xddx_current && xddx_current->fault) return FALSE;
        unlink_storage(s, n); release_storage(n); n->exa = NULL;
    }
    return s->exa_destroy_pixmap(p);
}
static Bool modify_header(PixmapPtr p, int w, int h, int depth, int bpp, int pitch, pointer bits)
{
    struct exa_storage *n = storage(p, FALSE);
    struct xddx_screen *s = p ? state(p->drawable.pScreen) : NULL;
    if (!n || !ready(s) || n->access || w > 32767 || h > 32767) return FALSE;
    /* Existing driver storage cannot be resized behind the driver's back.
     * fx-r300 c24 (design 21.44): except the screen pixmap, whose storage
     * is the DDX's front: a resize (ATI drmmode_xf86crtc_resize, from
     * xf86RandR12ScreenSetSize) attaches the new front object first
     * (radeon_set_pixmap_bo) and then sets the header, which X.Org 1.7.7
     * exaModifyPixmapHeader_driver (exa_driver.c 126-171) accepts, taking
     * the new pitch as the pixmap's (sys_pitch, exaSetFbPitch). */
    Bool empty = !p->drawable.width || !p->drawable.height;
    const Bool screen_pixmap = p->drawable.pScreen && p == &p->drawable.pScreen->pixmap;
    if (!bits && !empty && !screen_pixmap && (n->owned || n->sys) && ((w > 0 && w != p->drawable.width) ||
        (h > 0 && h != p->drawable.height) || (depth > 0 && depth != p->drawable.depth) ||
        (bpp > 0 && bpp != p->drawable.bitsPerPixel) ||
        (pitch > 0 && pitch != p->devKind))) return FALSE;
    if (bits && bits == n->sys && n->sys_owned) return FALSE;
    if (n->exa->ModifyPixmapHeader && n->value &&
        n->exa->ModifyPixmapHeader(p, w, h, depth, bpp, pitch, bits)) {
        n->sys = p->devPrivate.ptr; n->sys_pitch = p->devKind;
        p->devPrivate.ptr = NULL; return TRUE;
    }
    if (!s->exa_modify_pixmap(p, w, h, depth, bpp, pitch, bits)) return FALSE;
    if (bits) {
        release_storage(n);
        n->sys = bits; n->sys_pitch = p->devKind; n->external = n->sys_active = TRUE;
    } else if (!n->value || empty || screen_pixmap) n->sys_pitch = p->devKind;
    if (empty || (screen_pixmap && !bits && pitch > 0)) n->gpu_pitch = p->devKind;
    p->devPrivate.ptr = NULL;
    return TRUE;
}
Bool xddx_exa_prepare_access(PixmapPtr p, int index)
{
    struct exa_storage *n = storage(p, FALSE);
    struct xddx_screen *s = p ? state(p->drawable.pScreen) : NULL;
    if (!n || !n->exa || !ready(s) || !s->scrn->vtSema || index < 0 || index >= EXA_NUM_PREPARE_INDICES) return FALSE;
    Bool write = index == EXA_PREPARE_DEST || index == EXA_PREPARE_AUX_DEST;
    if (n->access) {
        if (n->access == UINT_MAX) return FALSE;
        n->write |= index == EXA_PREPARE_DEST || index == EXA_PREPARE_AUX_DEST;
        n->access++; return TRUE;
    }
    /* Match upstream's per-screen six mapping slots, including alternate
     * indices when different pixmaps request the same role. */
    Bool occupied[EXA_NUM_PREPARE_INDICES] = {FALSE};
    for (struct exa_storage *other = s->exa_pixmaps; other; other = other->next)
        if (other->access) occupied[other->index] = TRUE;
    if (occupied[index]) {
        for (index = EXA_NUM_PREPARE_INDICES - 1; index >= 0 && occupied[index]; index--) {}
        if (index < 0) return FALSE;
    }
    Bool offscreen = exaPixmapIsOffscreen(p);
    if (offscreen) {
        exaWaitSync(p->drawable.pScreen);
        if (!ready(s)) return FALSE;
        if (index >= EXA_PREPARE_AUX_DEST && !(n->exa->flags & EXA_SUPPORTS_PREPARE_AUX))
            return FALSE;
        if (!n->exa->PrepareAccess(p, index)) {
            if (!ready(s)) return FALSE;
            exaMoveOutPixmap(p);
            if (exaPixmapIsOffscreen(p)) return FALSE;
        } else {
            n->mapped = TRUE;
            if (!p->devPrivate.ptr || !ready(s)) {
                n->exa->FinishAccess(p, index); n->mapped = FALSE;
                p->devPrivate.ptr = NULL; return FALSE;
            }
        }
    }
    if (!n->mapped) {
        if (!system_storage(n) || !n->sys) return FALSE;
        p->devPrivate.ptr = n->sys; p->devKind = n->sys_pitch;
    }
    n->access = 1; n->index = index;
    n->write = write;
    return TRUE;
}
void exaPrepareAccess(DrawablePtr d, int index)
{ if (!xddx_exa_prepare_access(drawable_pixmap(d), index)) fault("xddx_exa_access_failed"); }
void exaFinishAccess(DrawablePtr d, int index)
{
    (void)index; /* upstream matches the pixmap and the saved driver index */
    PixmapPtr p = drawable_pixmap(d);
    struct exa_storage *n = storage(p, FALSE);
    if (!n || !n->access) { fault("xddx_exa_unbalanced_access"); return; }
    if (--n->access) return;
    if (n->mapped) { n->exa->FinishAccess(p, n->index); n->mapped = FALSE; }
    p->devPrivate.ptr = NULL;
    if (n->sys_active && n->value && !n->external) {
        if (n->write) {
            /* DRI2 clients may use the exported BO as soon as access ends.
             * Publish software writes now, preserving its GEM identity. */
            exaMoveInPixmap(p);
            if (n->sys_active) fault("xddx_exa_upload_failed");
        } else {
            if (n->sys_owned) xfree(n->sys);
            n->sys = NULL; n->sys_owned = n->sys_active = FALSE;
            p->devKind = n->gpu_pitch;
        }
    }
    n->write = FALSE;
}
Bool xddx_exa_storage_init(ScreenPtr screen)
{
    struct xddx_screen *s = state(screen);
    if (!s || !s->exa || !screen->CreatePixmap || !screen->DestroyPixmap || !screen->ModifyPixmapHeader)
        return FALSE;
    ExaDriverPtr e = s->exa;
    if (!(e->flags & EXA_OFFSCREEN_PIXMAPS) || (!e->CreatePixmap && !e->CreatePixmap2) || !e->DestroyPixmap || !e->PixmapIsOffscreen ||
        !e->PrepareAccess || !e->FinishAccess ||
        ((e->flags & EXA_MIXED_PIXMAPS) && (!e->UploadToScreen || !e->DownloadFromScreen))) return FALSE;
    struct exa_storage *n = storage(&screen->pixmap, TRUE);
    if (!n || n->value || n->exa) return FALSE;
    /* Allocate an empty private; drmmode attaches the actual front BO. */
    n->exa = e;
    n->sys = screen->pixmap.devPrivate.ptr;
    n->sys_pitch = screen->pixmap.devKind;
    n->value = e->CreatePixmap ? e->CreatePixmap(screen, 0, 0) :
        e->CreatePixmap2(screen, 0, 0, screen->pixmap.drawable.depth, 0,
                        screen->pixmap.drawable.bitsPerPixel, &n->gpu_pitch);
    if (!n->value) { n->exa = NULL; n->sys = NULL; return FALSE; }
    n->owned = TRUE;
    link_storage(s, n);
    s->exa_create_pixmap = screen->CreatePixmap;
    s->exa_destroy_pixmap = screen->DestroyPixmap;
    s->exa_modify_pixmap = screen->ModifyPixmapHeader;
    screen->CreatePixmap = create_pixmap;
    screen->DestroyPixmap = destroy_pixmap;
    screen->ModifyPixmapHeader = modify_header;
    screen->pixmap.devPrivate.ptr = NULL;
    return TRUE;
}
Bool xddx_exa_storage_fini(ScreenPtr screen)
{
    struct xddx_screen *s = state(screen);
    if (!s) return FALSE;
    for (struct exa_storage *n = s->exa_pixmaps; n; n = n->next)
        if (n->access) return FALSE;
    while (s->exa_pixmaps) {
        struct exa_storage *n = s->exa_pixmaps;
        unlink_storage(s, n); release_storage(n); n->exa = NULL;
    }
    if (s->exa_create_pixmap) {
        screen->CreatePixmap = s->exa_create_pixmap;
        screen->DestroyPixmap = s->exa_destroy_pixmap;
        screen->ModifyPixmapHeader = s->exa_modify_pixmap;
        s->exa_create_pixmap = NULL; s->exa_destroy_pixmap = NULL; s->exa_modify_pixmap = NULL;
    }
    return TRUE;
}
void xddx_exa_screen_private_fini(ScreenPtr screen)
{
    /* Stopped-generation fallback: release the embedded borrowed header's
     * storage before DIX frees its private record, never free the header. */
    struct exa_storage *n = storage(&screen->pixmap, FALSE);
    struct xddx_screen *s = state(screen);
    if (s && n && n->exa && !n->access) {
        unlink_storage(s, n); release_storage(n); n->exa = NULL;
    }
}
