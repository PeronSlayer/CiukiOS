/* The server's one DRI2, for every KMS DDX port: xorg-server 1.7.7
 * hw/xfree86/dri2/dri2.c lifetimes (screen record, refcounted drawable
 * private, buffers reused or destroyed on each GetBuffers, CopyRegion) and
 * the version-4 scheduling interface as xorg-server 1.9.0 dri2.c serves it
 * (DRI2ScreenInit accepts a record without a scheduler; DRI2SwapBuffers then
 * blits). One drawable record serves the native storage/present/window
 * paths (fx-r300: ATI 6.14.6, DRI2 version 3 behaviour) and the native client
 * drawables with queued swaps (fx-ddxnouveau: nouveau 1.0.1, version 4).
 * The DDX owns buffer creation, copies, scheduling and exchange; no X
 * protocol. SPDX-License-Identifier: MIT */
#include "xddx_dri2.h"
#include "xddx_events.h"
#include "xddx_drm.h"
#include "xddx_fb.h"
#include <limits.h>
#include <string.h>

#define MAX_BUFFERS 16
#define MAX_DRIVER_NAMES 16u
/* 1.7.7 dri2.c DRI2DrawableRec: one per drawable, refcounted. client is
 * the native client that registered it (xddx_dri2_create; NULL while only
 * server references hold it); pending/blocked/waiting/scheduling are the
 * swap and MSC state of the version-4 interface (1.9.0 swapsPending,
 * blockedClient). */
struct native_drawable {
    struct native_drawable *next;
    DrawablePtr drawable;
    ClientPtr client;
    unsigned refs;
    int width, height, depth, bpp, count;
    DRI2BufferPtr *buffers;
    unsigned presenter;
    unsigned pending;
    Bool blocked, scheduling, waiting;
    CARD64 swap_count;
};
struct native_present {
    struct native_present *next;
    struct native_drawable *drawable;
    struct xddx_dri2_present image;
};
/* fx-r300 c22 (f7-family-radeon-r300.md 21.36): the DRI2 drawable of a
 * window. X.Org 1.7.7 keys DRI2 on a WindowPtr; this server has no
 * WindowRec, so a window is its shape (a DrawableRec of type
 * DRAWABLE_WINDOW with the window's size, the screen's depth and bpp) and
 * the token naming it. Its back buffer is the driver's own CreateBuffer
 * (BackLeft) of that size, as DRI2GetBuffers creates it for a window; its
 * front is the screen pixmap, as GetWindowPixmap answers without
 * Composite, so no FrontLeft buffer is created. */
/* fx-intelops round 4 (item 1b): the window is a WindowRec (windowstr.h
 * 1.7.7) whose drawable is that shape; a native window has no position or
 * visible region of its own (the caller's copy gives them). */
struct native_window {
    struct native_window *next;
    struct _WindowStub window;   /* WindowRec */
    DRI2BufferPtr back;
    struct xddx_dri2_present image;
};
struct xddx_dri2 {
    DRI2InfoRec info;
    const char **names;
    struct native_drawable *drawables;
    struct native_present *presents;
    struct native_window *windows;
};
/* Never reset at screen teardown: a stale token cannot alias a later
 * generation, even if the allocator reuses all the same record addresses. */
static unsigned present_serial;
static struct xddx_screen *screen_state(ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS)
        return NULL;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    return &s->screen == screen && s->scrn ? s : NULL;
}
/* The screen's DRI2 file is a live primary master: the port's hook when it
 * has its own DRM transport (ATI KMS: the bound module's master file), else
 * a file of the server's libdrm personality (xddx/drm.c, nouveau). */
static Bool master(int fd)
{
    return XDDX_HOOK(dri2_master) ? XDDX_HOOK(dri2_master)(fd) > 0 : xddx_drm_fd_valid(fd);
}
/* fx-intelops round 4: the screen's DRI2 serves the driver's own buffers
 * (CreateBuffer, CopyRegion, DestroyBuffer), whatever the driver's
 * acceleration: UXA (xf86-video-intel 2.21.15) keeps a pixmap's BO in its
 * own private (intel_get_pixmap_bo), EXA in the server's. */
static Bool driver_ready(struct xddx_screen *s)
{
    return s && s->dri2 && !xddx_current->fault && !xddx_current->damage_dispatch &&
        xddx_current->state == XDDX_ACTIVE && s->scrn->vtSema && master(s->dri2->info.fd);
}
/* The native storage and client paths also use the server's EXA pixmaps. */
static Bool ready(struct xddx_screen *s) { return driver_ready(s) && s->exa; }
static void free_info(struct xddx_dri2 *d)
{
    if (!d) return;
    for (unsigned i = 0; d->names && i < d->info.numDrivers; i++) xfree((void *)d->names[i]);
    xfree(d->names); xfree((void *)d->info.driverName); xfree((void *)d->info.deviceName); xfree(d);
}
Bool DRI2ScreenInit(ScreenPtr screen, DRI2InfoPtr info)
{
    struct xddx_screen *s = screen_state(screen);
    if (!s || s->dri2 || !info || info->version < 2 || info->version > DRI2INFOREC_VERSION ||
        !info->driverName || !info->deviceName || !info->CreateBuffer || !info->DestroyBuffer ||
        !info->CopyRegion || xddx_current->fault) return FALSE;
    if (XDDX_HOOK(dri2_master) ? !XDDX_HOOK(dri2_auth) || XDDX_HOOK(dri2_master)(info->fd) <= 0
                               : !xddx_drm_fd_valid(info->fd)) return FALSE;
    /* 1.9.0: the version-4 fields exist from version 4 on; a scheduler is
     * the three callbacks together (the swap, MSC query and MSC wait). */
    const Bool v4 = info->version >= 4;
    const Bool scheduler = v4 && (info->ScheduleSwap || info->GetMSC || info->ScheduleWaitMSC);
    if (scheduler && (!info->ScheduleSwap || !info->GetMSC || !info->ScheduleWaitMSC)) return FALSE;
    const unsigned named = v4 ? info->numDrivers : 0;
    if (named > MAX_DRIVER_NAMES || (named && !info->driverNames)) return FALSE;
    struct xddx_dri2 *d = xcalloc(1, sizeof(*d));
    if (!d) return FALSE;
    d->info = *info;
    if (!v4) {
        d->info.ScheduleSwap = NULL; d->info.GetMSC = NULL; d->info.ScheduleWaitMSC = NULL;
    }
    d->info.numDrivers = 0; d->info.driverNames = NULL;
    d->info.driverName = xstrdup(info->driverName);
    d->info.deviceName = xstrdup(info->deviceName);
    d->names = xcalloc(named ? named : 1, sizeof(*d->names));
    if (!d->info.driverName || !d->info.deviceName || !d->names) { free_info(d); return FALSE; }
    /* 1.9.0 dri2.c: "Driver too old: use the old-style driverName field"
     * for version 3 or no names; a NULL name is a driver type the DDX does
     * not support. */
    for (unsigned i = 0; i < (named ? named : 1); i++) {
        const char *name = named ? info->driverNames[i] : info->driverName;
        if (name && !(d->names[i] = xstrdup(name))) { free_info(d); return FALSE; }
        d->info.numDrivers++;
    }
    d->info.driverNames = d->names;
    s->dri2 = d;
    return TRUE;
}
Bool DRI2Connect(ScreenPtr screen, unsigned type, int *fd, const char **driver, const char **device)
{
    struct xddx_screen *s = screen_state(screen);
    if (!ready(s) || !fd || !driver || !device || type >= s->dri2->info.numDrivers ||
        !s->dri2->names[type]) return FALSE;
    *fd = s->dri2->info.fd; *driver = s->dri2->names[type]; *device = s->dri2->info.deviceName;
    return TRUE;
}
Bool DRI2Authenticate(ScreenPtr screen, xddx_dri2_magic_t magic)
{
    struct xddx_screen *s = screen_state(screen);
    if (!ready(s)) return FALSE;
    /* 1.7.7 dri2.c: drmAuthMagic on the screen's file. */
    return XDDX_HOOK(dri2_auth) ? !XDDX_HOOK(dri2_auth)(s->dri2->info.fd, magic) :
                                  !drmAuthMagic(s->dri2->info.fd, magic);
}
static struct native_drawable *find_drawable(struct xddx_screen *s, DrawablePtr draw)
{
    for (struct native_drawable *n = s && s->dri2 ? s->dri2->drawables : NULL; n; n = n->next)
        if (n->drawable == draw) return n;
    return NULL;
}
/* A native client's drawable: its own registration, or any for the server. */
static struct native_drawable *find(DrawablePtr draw, ClientPtr client)
{
    struct native_drawable *n = draw ? find_drawable(screen_state(draw->pScreen), draw) : NULL;
    return n && client && (client == serverClient || client == n->client) ? n : NULL;
}
static Bool queued(const struct native_drawable *n)
{ return n->pending || n->waiting || n->scheduling || n->blocked; }
int DRI2CreateDrawable(DrawablePtr draw)
{
    if (!draw || draw->type != DRAWABLE_PIXMAP || !xddx_pixmap_tracked((PixmapPtr)draw)) return BadMatch;
    struct xddx_screen *s = screen_state(draw->pScreen);
    if (!ready(s) || xddx_exa_access_active(draw->pScreen)) return BadAccess;
    struct native_drawable *n = find_drawable(s, draw);
    if (n) {
        if (n->refs == UINT_MAX) return BadAlloc;
        n->refs++; return Success;
    }
    if (((PixmapPtr)draw)->refcnt == INT_MAX) return BadAlloc;
    n = xcalloc(1, sizeof(*n));
    if (!n) return BadAlloc;
    n->drawable = draw; n->refs = 1; n->next = s->dri2->drawables; s->dri2->drawables = n;
    ((PixmapPtr)draw)->refcnt++;
    return Success;
}
static void destroy_drawable(struct xddx_screen *s, struct native_drawable *n)
{
    struct native_drawable **p = &s->dri2->drawables;
    while (*p && *p != n) p = &(*p)->next;
    if (*p) *p = n->next;
    for (int i = 0; i < n->count; i++) s->dri2->info.DestroyBuffer(n->drawable, n->buffers[i]);
    xfree(n->buffers);
    n->drawable->pScreen->DestroyPixmap((PixmapPtr)n->drawable);
    xfree(n);
}
void DRI2DestroyDrawable(DrawablePtr draw)
{
    struct xddx_screen *s = draw ? screen_state(draw->pScreen) : NULL;
    struct native_drawable *n = find_drawable(s, draw);
    if (s && xddx_exa_access_active(draw->pScreen)) return;
    if (n && n->refs > 1) { n->refs--; return; }
    /* The last reference: queued swaps keep the record until they retire. */
    if (n && !queued(n)) destroy_drawable(s, n);
}
int xddx_dri2_busy(ScreenPtr screen)
{
    struct xddx_screen *s = screen_state(screen);
    for (struct native_drawable *n = s && s->dri2 ? s->dri2->drawables : NULL; n; n = n->next)
        if (queued(n)) return 1;
    return 0;
}
void DRI2CloseScreen(ScreenPtr screen)
{
    struct xddx_screen *s = screen_state(screen);
    if (!s || !s->dri2) return;
    /* A CPU access borrowing the records, or a swap the DDX still holds
     * (fx-ddxnouveau: ScheduleSwap retained the buffers), keeps everything
     * until it ends.
     * fx-gpumerge round 4 (lead decision 5): a latched fault keeps
     * everything too, exactly as EXA does (exa_pixmaps.c destroy_pixmap
     * keeps a driver BO and its header, exa.c exaDriverFini stops): the
     * buffers are driver objects of an engine nothing has proved idle, so
     * DestroyBuffer is not called until the owner's recovery clears the
     * fault; the server's own teardown (objects.c xddx_objects_screen_fini)
     * then closes the screen. Before, the screen closed after a loss. */
    if (xddx_exa_access_active(screen) || xddx_dri2_busy(screen) || (xddx_current && xddx_current->fault)) return;
    xddx_dri2_invalidate(screen);
    while (s->dri2->windows) (void)xddx_dri2_window_release(screen, s->dri2->windows->image.token);
    while (s->dri2->drawables) destroy_drawable(s, s->dri2->drawables);
    free_info(s->dri2); s->dri2 = NULL;
}
static DRI2BufferPtr *get_buffers(DrawablePtr draw, int *w, int *h, unsigned *attachments,
                                 int count, int *out_count, Bool formats)
{
    struct xddx_screen *s = draw ? screen_state(draw->pScreen) : NULL;
    struct native_drawable *n = find_drawable(s, draw);
    if (!ready(s) || !n || queued(n) || xddx_exa_access_active(draw->pScreen) || !w || !h || !out_count ||
        count < 0 || count >= MAX_BUFFERS || (count && !attachments) || !draw->width || !draw->height) return NULL;
    unsigned names[MAX_BUFFERS], fmt[MAX_BUFFERS];
    unsigned front_format = 0;
    Bool back = FALSE, front = FALSE, reused[MAX_BUFFERS] = {FALSE};
    for (int i = 0; i < count; i++) {
        names[i] = attachments[i * (formats ? 2 : 1)]; fmt[i] = formats ? attachments[2 * i + 1] : 0;
        if (names[i] > DRI2BufferDepthStencil) return NULL;
        for (int j = 0; j < i; j++) if (names[i] == names[j]) return NULL;
        back |= names[i] == DRI2BufferBackLeft; front |= names[i] == DRI2BufferFrontLeft;
        if (names[i] == DRI2BufferBackLeft) front_format = fmt[i];
    }
    if (back && !front) { names[count] = DRI2BufferFrontLeft; fmt[count] = front_format; count++; }
    /* A presenter can retain exported names across asynchronous rendering.
     * Repeating the identical query is safe; changing/reallocating its
     * attachments first requires release or owner invalidation. */
    if (n->presenter) {
        if (n->width != draw->width || n->height != draw->height || n->depth != draw->depth ||
            n->bpp != draw->bitsPerPixel || n->count != count) return NULL;
        for (int i = 0; i < count; i++)
            if (n->buffers[i]->attachment != names[i] || n->buffers[i]->format != fmt[i]) return NULL;
        *w = n->width; *h = n->height; *out_count = n->count;
        return n->buffers;
    }
    DRI2BufferPtr *buffers = xcalloc(count ? count : 1, sizeof(*buffers));
    if (!buffers) return NULL;
    for (int i = 0; i < count; i++) {
        if (n->width == draw->width && n->height == draw->height && n->depth == draw->depth &&
            n->bpp == draw->bitsPerPixel)
            for (int j = 0; j < n->count; j++)
                if (n->buffers[j]->attachment == names[i] && n->buffers[j]->format == fmt[i]) {
                    buffers[i] = n->buffers[j]; reused[j] = TRUE; break;
                }
        if (!buffers[i]) buffers[i] = s->dri2->info.CreateBuffer(draw, names[i], fmt[i]);
        if (!buffers[i] || xddx_current->fault) {
            for (int k = 0; k <= i; k++) if (buffers[k]) {
                Bool old = FALSE;
                for (int j = 0; j < n->count; j++) old |= buffers[k] == n->buffers[j];
                if (!old) s->dri2->info.DestroyBuffer(draw, buffers[k]);
            }
            xfree(buffers); return NULL;
        }
    }
    for (int j = 0; j < n->count; j++) if (!reused[j]) s->dri2->info.DestroyBuffer(draw, n->buffers[j]);
    xfree(n->buffers); n->buffers = buffers; n->count = count; n->width = draw->width; n->height = draw->height;
    n->depth = draw->depth; n->bpp = draw->bitsPerPixel;
    *w = n->width; *h = n->height; *out_count = n->count;
    return buffers;
}
DRI2BufferPtr *DRI2GetBuffers(DrawablePtr draw, int *w, int *h, unsigned *a, int count, int *out)
{ return get_buffers(draw, w, h, a, count, out, FALSE); }
DRI2BufferPtr *DRI2GetBuffersWithFormat(DrawablePtr draw, int *w, int *h, unsigned *a, int count, int *out)
{ return get_buffers(draw, w, h, a, count, out, TRUE); }
int DRI2CopyRegion(DrawablePtr draw, RegionPtr region, unsigned dest, unsigned source)
{
    struct xddx_screen *s = draw ? screen_state(draw->pScreen) : NULL;
    struct native_drawable *n = find_drawable(s, draw);
    if (!ready(s) || !n || xddx_exa_access_active(draw->pScreen)) return BadAccess;
    if (n->width != draw->width || n->height != draw->height || n->depth != draw->depth ||
        n->bpp != draw->bitsPerPixel) return BadMatch;
    if (!region || REGION_NAR(region)) return BadValue;
    DRI2BufferPtr from = NULL, to = NULL;
    for (int i = 0; i < n->count; i++) {
        if (n->buffers[i]->attachment == source) from = n->buffers[i];
        if (n->buffers[i]->attachment == dest) to = n->buffers[i];
    }
    if (!from || !to || from == to) return BadMatch;
    s->dri2->info.CopyRegion(draw, region, to, from);
    return xddx_current->fault ? BadImplementation : Success;
}
/* 1.9.0 dri2.c: minor 3 when the DDX schedules swaps (version 4), else 1
 * (buffers and formats); the lowest over the initialized screens. */
void DRI2Version(int *major, int *minor)
{
    int lowest = 0;
    for (unsigned i = 0; xddx_current && i < XDDX_MAX_SCREENS; i++) {
        const struct xddx_dri2 *d = xddx_current->screens[i].dri2;
        int screen_minor = d && d->info.ScheduleSwap ? 3 : 1;
        if (d && (!lowest || screen_minor < lowest)) lowest = screen_minor;
    }
    if (major) *major = 1;
    if (minor) *minor = lowest ? lowest : 1;
}

/* ---- fx-ddxnouveau: native client drawables and queued swaps ----------- */
int xddx_dri2_create(DrawablePtr draw, ClientPtr client)
{
    struct xddx_screen *s = draw ? screen_state(draw->pScreen) : NULL;
    if (!s || !s->dri2 || !client || draw->type != DRAWABLE_PIXMAP ||
        xddx_current->state != XDDX_ACTIVE || xddx_current->fault ||
        !xddx_pixmap_tracked((PixmapPtr)draw) ||
        (!xddx_exa_pixmap_valid((PixmapPtr)draw) && xddx_fb_validate((PixmapPtr)draw))) return -22;
    if (find_drawable(s, draw)) return -16;
    if (((PixmapPtr)draw)->refcnt == INT_MAX) return -12;
    struct native_drawable *n = xcalloc(1, sizeof(*n));
    if (!n) return -12;
    n->drawable = draw; n->client = client; n->refs = 1;
    if (!draw->id) draw->id = (XID)xddx_next_serial();
    ((PixmapPtr)draw)->refcnt++;
    n->next = s->dri2->drawables; s->dri2->drawables = n; return 0;
}
int xddx_dri2_buffers(DrawablePtr draw, ClientPtr client, const unsigned *attachments,
                      const unsigned *formats, unsigned count, DRI2BufferPtr *out)
{
    struct native_drawable *n = find(draw, client);
    if (!n || !count || count > MAX_BUFFERS || !attachments || !formats || !out) return -22;
    if (queued(n) || n->presenter || xddx_current->event_dispatch || xddx_current->fault ||
        xddx_current->state != XDDX_ACTIVE || xddx_exa_access_active(draw->pScreen)) return -16;
    for (unsigned i = 0; i < count; i++)
        for (unsigned j = 0; j < i; j++) if (attachments[i] == attachments[j]) return -22;
    struct xddx_dri2 *s = screen_state(draw->pScreen)->dri2;
    DRI2BufferPtr *fresh = xcalloc(count, sizeof(*fresh));
    if (!fresh) return -12;
    for (unsigned i = 0; i < count; i++) {
        fresh[i] = s->info.CreateBuffer(draw, attachments[i], formats[i]);
        if (!fresh[i]) {
            while (i) s->info.DestroyBuffer(draw, fresh[--i]);
            xfree(fresh); return -12;
        }
    }
    for (int i = 0; i < n->count; i++) s->info.DestroyBuffer(draw, n->buffers[i]);
    xfree(n->buffers); n->buffers = fresh; n->count = (int)count;
    n->width = draw->width; n->height = draw->height; n->depth = draw->depth; n->bpp = draw->bitsPerPixel;
    for (unsigned i = 0; i < count; i++) out[i] = fresh[i];
    return 0;
}
int xddx_dri2_swap(DrawablePtr draw, ClientPtr client, unsigned front, unsigned back,
                   CARD64 *target, CARD64 divisor, CARD64 remainder, DRI2SwapEventPtr callback, void *data)
{
    struct native_drawable *n = find(draw, client);
    if (!n || !target || front >= (unsigned)n->count || back >= (unsigned)n->count || front == back ||
        (divisor && remainder >= divisor)) return -22;
    if (n->pending || n->scheduling || xddx_current->event_dispatch || xddx_current->fault ||
        xddx_current->state != XDDX_ACTIVE) return -16;
    struct xddx_dri2 *s = screen_state(draw->pScreen)->dri2;
    if (!s->info.ScheduleSwap) {
        /* 1.9.0 DRI2SwapBuffers: "Old DDX or no swap interval, just blit":
         * CopyRegion of the whole drawable, then DRI2SwapComplete with
         * DRI2_BLIT_COMPLETE. */
        BoxRec box = {0, 0, draw->width, draw->height};
        RegionRec region;
        REGION_INIT(draw->pScreen, &region, &box, 0);
        n->pending++;
        s->info.CopyRegion(draw, &region, n->buffers[front], n->buffers[back]);
        REGION_UNINIT(draw->pScreen, &region);
        DRI2SwapComplete(client, draw, (int)*target, 0, 0, DRI2_BLIT_COMPLETE, callback, data);
        return xddx_current->fault ? -5 : 0;
    }
    n->pending++; n->scheduling = TRUE;
    Bool scheduled = s->info.ScheduleSwap(client, draw, n->buffers[front], n->buffers[back], target,
                                          divisor, remainder, callback, data);
    n->scheduling = FALSE;
    if (!scheduled) {
        if (n->pending) n->pending--;
        return -5;
    }
    return xddx_current->fault ? -5 : 0;
}
void DRI2SwapComplete(ClientPtr client, DrawablePtr draw, int frame, unsigned sec, unsigned usec,
                      int type, DRI2SwapEventPtr callback, void *data)
{
    struct native_drawable *n = find(draw, client);
    if (!n || !n->pending) return;
    n->pending--; n->blocked = FALSE; n->swap_count++;
    if (callback) callback(client, data, type, (CARD64)sec * 1000000 + usec, (CARD64)(unsigned)frame, n->swap_count);
}
void DRI2WaitMSCComplete(ClientPtr client, DrawablePtr draw, int frame, unsigned sec, unsigned usec)
{
    (void)frame; (void)sec; (void)usec;
    struct native_drawable *n = find(draw, client);
    if (n) n->blocked = n->waiting = FALSE;
}
void DRI2BlockClient(ClientPtr client, DrawablePtr draw)
{ struct native_drawable *n = find(draw, client); if (n) n->blocked = TRUE; }
Bool DRI2CanFlip(DrawablePtr draw)
{ (void)draw; return FALSE; } /* native resources are pixmaps, never unredirected root windows */
int dixLookupDrawable(DrawablePtr *out, XID id, ClientPtr client, Mask type, Mask access)
{
    (void)type; (void)access;
    if (!out || !xddx_current) return 9; /* X.h BadDrawable */
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        struct xddx_dri2 *s = xddx_current->screens[i].dri2;
        for (struct native_drawable *n = s ? s->drawables : NULL; n; n = n->next)
            if (n->drawable->id == id && client && (client == serverClient || client == n->client)) {
                *out = n->drawable; return Success;
            }
    }
    return 9; /* BadDrawable */
}
int xddx_dri2_destroy(DrawablePtr draw, ClientPtr client)
{
    struct native_drawable *n = find(draw, client);
    if (!n) return -22;
    if (queued(n) || xddx_current->event_dispatch || xddx_current->fault ||
        xddx_current->state != XDDX_ACTIVE || xddx_exa_access_active(draw->pScreen)) return -16;
    /* The client's reference; server references (a presenter) keep it. */
    if (client != serverClient) n->client = NULL;
    if (n->refs > 1) { n->refs--; return 0; }
    destroy_drawable(screen_state(draw->pScreen), n);
    return 0;
}

/* ---- fx-r300: retained native attachments (present path) --------------- */
static struct native_present **present_slot(struct xddx_screen *s, unsigned token)
{
    if (!s || !s->dri2 || !token) return NULL;
    struct native_present **p = &s->dri2->presents;
    while (*p && (*p)->image.token != token) p = &(*p)->next;
    return *p ? p : NULL;
}
int xddx_dri2_present_acquire(DrawablePtr draw, unsigned format, struct xddx_dri2_present *out)
{
    struct xddx_screen *s = draw ? screen_state(draw->pScreen) : NULL;
    if (!out || !ready(s) || !s->open || xddx_exa_access_active(draw->pScreen)) return BadAccess;
    struct native_drawable *n = find_drawable(s, draw);
    if (n && (n->presenter || queued(n))) return BadAccess;
    if (present_serial == UINT_MAX) return BadAlloc;
    struct native_present *p = xcalloc(1, sizeof(*p));
    if (!p) return BadAlloc;
    int error = DRI2CreateDrawable(draw);
    if (error) { xfree(p); return error; }
    n = find_drawable(s, draw);
    unsigned attachments[] = {DRI2BufferBackLeft, format};
    int width, height, count;
    DRI2BufferPtr *buffers = DRI2GetBuffersWithFormat(draw, &width, &height, attachments, 1, &count);
    if (!buffers || count != 2 || !buffers[0]->name || !buffers[1]->name ||
        buffers[0]->name == buffers[1]->name || !buffers[0]->cpp ||
        (uint64_t)width * buffers[0]->cpp > buffers[0]->pitch) {
        DRI2DestroyDrawable(draw); xfree(p); return BadAlloc;
    }
    p->drawable = n;
    p->image = (struct xddx_dri2_present){.token = ++present_serial,
        .name = buffers[0]->name, .pitch = buffers[0]->pitch, .cpp = buffers[0]->cpp,
        .format = buffers[0]->format, .width = (unsigned)width, .height = (unsigned)height};
    n->presenter = p->image.token;
    p->next = s->dri2->presents; s->dri2->presents = p;
    *out = p->image;
    return Success;
}
int xddx_dri2_present_copy(DrawablePtr draw, unsigned token)
{
    ScreenPtr screen = draw ? draw->pScreen : NULL;
    struct xddx_screen *s = screen_state(screen);
    struct native_present **slot = present_slot(s, token);
    if (!slot) return BadValue;
    if (!ready(s) || !s->open || xddx_exa_access_active(screen)) return BadAccess;
    struct native_present *p = *slot;
    if (draw != p->drawable->drawable || draw->width != p->image.width ||
        draw->height != p->image.height) return BadMatch;
    BoxRec box = {0, 0, draw->width, draw->height};
    RegionRec region;
    REGION_INIT(screen, &region, &box, 1);
    int error = DRI2CopyRegion(draw, &region, DRI2BufferFrontLeft, DRI2BufferBackLeft);
    REGION_UNINIT(screen, &region);
    return error;
}
int xddx_dri2_present_release(ScreenPtr screen, unsigned token)
{
    struct xddx_screen *s = screen_state(screen);
    struct native_present **slot = present_slot(s, token);
    if (!slot) return BadValue;
    /* Destruction callbacks may unmap BOs; defer them until the CPU access
     * which borrowed those records has ended, including after loss. */
    if (xddx_exa_access_active(screen)) return BadAccess;
    struct native_present *p = *slot;
    *slot = p->next;
    DrawablePtr draw = p->drawable->drawable;
    p->drawable->presenter = 0;
    xfree(p);
    DRI2DestroyDrawable(draw);
    return Success;
}
void xddx_dri2_invalidate(ScreenPtr screen)
{
    struct xddx_screen *s = screen_state(screen);
    if (!s || !s->dri2 || xddx_exa_access_active(screen)) return;
    while (s->dri2->presents)
        (void)xddx_dri2_present_release(screen, s->dri2->presents->image.token);
    /* c22: a mode change reallocates every window's buffers as well
     * (DRI2InvalidateDrawable; the client asks again). */
    while (s->dri2->windows) (void)xddx_dri2_window_release(screen, s->dri2->windows->image.token);
}

/* ---- fx-r300 c22: DRI2 drawables of windows (21.36) ---------------------- */
static struct native_window **window_slot(struct xddx_screen *s, unsigned token)
{
    if (!s || !s->dri2 || !token) return NULL;
    struct native_window **p = &s->dri2->windows;
    while (*p && (*p)->image.token != token) p = &(*p)->next;
    return *p ? p : NULL;
}
int xddx_dri2_window_acquire(ScreenPtr screen, unsigned width, unsigned height, unsigned format,
                             struct xddx_dri2_present *out)
{
    struct xddx_screen *s = screen_state(screen);
    if (!out || !ready(s) || !s->open || xddx_exa_access_active(screen)) return BadAccess;
    PixmapPtr front = screen->GetScreenPixmap ? screen->GetScreenPixmap(screen) : NULL;
    /* A window lies on the screen: at most the screen's size. */
    if (!front || !width || !height || width > (unsigned)front->drawable.width ||
        height > (unsigned)front->drawable.height) return BadValue;
    if (present_serial == UINT_MAX) return BadAlloc;
    struct native_window *w = xcalloc(1, sizeof(*w));
    if (!w) return BadAlloc;
    w->window.drawable = (DrawableRec){.type = DRAWABLE_WINDOW, .depth = front->drawable.depth,
        .bitsPerPixel = front->drawable.bitsPerPixel, .width = (unsigned short)width,
        .height = (unsigned short)height, .pScreen = screen};
    w->window.parent = WindowTable[screen->myNum];
    w->back = s->dri2->info.CreateBuffer(&w->window.drawable, DRI2BufferBackLeft, format);
    if (!w->back || xddx_current->fault || !w->back->name || !w->back->cpp ||
        (uint64_t)width * w->back->cpp > w->back->pitch) {
        if (w->back) s->dri2->info.DestroyBuffer(&w->window.drawable, w->back);
        xfree(w);
        return xddx_current->fault ? BadImplementation : BadAlloc;
    }
    w->image = (struct xddx_dri2_present){.token = ++present_serial, .name = w->back->name,
        .pitch = w->back->pitch, .cpp = w->back->cpp, .format = w->back->format, .width = width, .height = height};
    w->next = s->dri2->windows; s->dri2->windows = w;
    *out = w->image;
    return Success;
}
DRI2BufferPtr xddx_dri2_window_back(ScreenPtr screen, unsigned token, unsigned *width, unsigned *height)
{
    struct xddx_screen *s = screen_state(screen);
    struct native_window **slot = window_slot(s, token);
    if (!slot || !ready(s) || !s->open || xddx_exa_access_active(screen)) return NULL;
    if (width) *width = (*slot)->image.width;
    if (height) *height = (*slot)->image.height;
    return (*slot)->back;
}
int xddx_dri2_window_release(ScreenPtr screen, unsigned token)
{
    struct xddx_screen *s = screen_state(screen);
    struct native_window **slot = window_slot(s, token);
    if (!slot) return BadValue;
    if (xddx_exa_access_active(screen)) return BadAccess;
    struct native_window *w = *slot;
    *slot = w->next;
    s->dri2->info.DestroyBuffer(&w->window.drawable, w->back);
    xfree(w);
    return Success;
}

/* fx-intelops round 4 (item 1b): DRI2CopyRegion FrontLeft <- BackLeft of a
 * window drawable, as 1.7.7 dri2.c DRI2SwapBuffers/DRI2CopyRegion runs the
 * driver's CopyRegion for a WindowPtr: the window is a WindowRec, a child of
 * the root (WindowTable) at (x, y) on the screen, width x height, realized
 * and viewable, its clipList the caller's visible boxes (screen
 * coordinates, each inside the window and the screen: the region
 * miValidateTree would give it); its pixmap the screen pixmap
 * (GetWindowPixmap without Composite). The FrontLeft buffer is the
 * driver's CreateBuffer of the window (do_get_buffers' real front of a
 * window), BackLeft the caller's buffer of the frame (the driver's own
 * record). The region is the whole window (DRI2SwapBuffers' box), which
 * the driver's ValidateGC intersects with the clipList. */
static Bool window_clip(ScreenPtr screen, RegionPtr out, const BoxRec *boxes, unsigned count)
{
    REGION_NULL(screen, out);
    for (unsigned i = 0; i < count; i++) {
        RegionRec one;
        REGION_INIT(screen, &one, (BoxPtr)&boxes[i], 1);
        Bool ok = REGION_UNION(screen, out, out, &one);
        REGION_UNINIT(screen, &one);
        if (!ok || REGION_NAR(out)) return FALSE;
    }
    return TRUE;
}
int xddx_dri2_window_copy(ScreenPtr screen, DRI2BufferPtr back, int x, int y, unsigned width, unsigned height,
                          const BoxRec *boxes, unsigned count)
{
    struct xddx_screen *s = screen_state(screen);
    if (!driver_ready(s) || !s->open || xddx_exa_access_active(screen) || !screen->GetWindowPixmap) return BadAccess;
    PixmapPtr front = screen->GetScreenPixmap ? screen->GetScreenPixmap(screen) : NULL;
    if (!front || !back || !boxes || !count || count > XDDX_DRI2_WINDOW_BOXES || !width || !height ||
        width > 32767 || height > 32767 || x < -32768 || y < -32768 || x > 32767 - (int)width ||
        y > 32767 - (int)height) return BadValue;
    const long wx2 = (long)x + (long)width, wy2 = (long)y + (long)height;
    for (unsigned i = 0; i < count; i++) {
        const BoxRec *b = &boxes[i];
        if (b->x1 >= b->x2 || b->y1 >= b->y2 || b->x1 < 0 || b->y1 < 0 || b->x2 > front->drawable.width ||
            b->y2 > front->drawable.height || b->x1 < x || b->y1 < y || b->x2 > wx2 || b->y2 > wy2) return BadValue;
    }
    struct _WindowStub win;      /* WindowRec */
    memset(&win, 0, sizeof(win));
    win.drawable = (DrawableRec){.type = DRAWABLE_WINDOW, .depth = front->drawable.depth,
        .bitsPerPixel = front->drawable.bitsPerPixel, .x = (short)x, .y = (short)y,
        .width = (unsigned short)width, .height = (unsigned short)height, .pScreen = screen,
        .serialNumber = NEXT_SERIAL_NUMBER};
    win.parent = WindowTable[screen->myNum];
    win.viewable = TRUE;
    win.realized = 1;
    BoxRec size = {(short)x, (short)y, (short)wx2, (short)wy2};
    REGION_INIT(screen, &win.winSize, &size, 1);
    REGION_NULL(screen, &win.borderClip);
    int error = Success;
    if (!window_clip(screen, &win.clipList, boxes, count) ||
        !REGION_COPY(screen, &win.borderClip, &win.clipList)) error = BadAlloc;
    DRI2BufferPtr dest = NULL;
    if (error == Success) {
        dest = s->dri2->info.CreateBuffer(&win.drawable, DRI2BufferFrontLeft, 0);
        if (!dest || xddx_current->fault) error = xddx_current->fault ? BadImplementation : BadAlloc;
    }
    if (error == Success) {
        BoxRec all = {0, 0, (short)width, (short)height};
        RegionRec region;
        REGION_INIT(screen, &region, &all, 1);
        s->dri2->info.CopyRegion(&win.drawable, &region, dest, back);
        REGION_UNINIT(screen, &region);
        if (xddx_current->fault) error = BadImplementation;
    }
    if (dest) s->dri2->info.DestroyBuffer(&win.drawable, dest);
    REGION_UNINIT(screen, &win.clipList);
    REGION_UNINIT(screen, &win.borderClip);
    REGION_UNINIT(screen, &win.winSize);
    return error != Success ? error : xddx_current->fault ? BadImplementation : Success;
}
