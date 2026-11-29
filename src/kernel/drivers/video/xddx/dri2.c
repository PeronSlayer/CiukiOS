/* Native storage side of X server 1.7.7 DRI2: real DDX callbacks and
 * referenced pixmaps. Scheduling/protocol require separate services.
 * SPDX-License-Identifier: MIT */
#include "xddx_dri2.h"
#include <limits.h>
#include <string.h>

#define MAX_BUFFERS 16
struct native_drawable {
    struct native_drawable *next;
    DrawablePtr drawable;
    unsigned refs;
    int width, height, depth, bpp, count;
    DRI2BufferPtr *buffers;
    unsigned presenter;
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
struct native_window {
    struct native_window *next;
    DrawableRec shape;
    DRI2BufferPtr back;
    struct xddx_dri2_present image;
};
struct xddx_dri2 {
    DRI2InfoRec info;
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
static Bool ready(struct xddx_screen *s)
{
    return s && s->dri2 && s->exa && !xddx_current->fault && !xddx_current->damage_dispatch &&
        xddx_current->state == XDDX_ACTIVE && s->scrn->vtSema &&
        XDDX_HOOK(dri2_master) && XDDX_HOOK(dri2_master)(s->dri2->info.fd) > 0;
}
Bool DRI2ScreenInit(ScreenPtr screen, DRI2InfoPtr info)
{
    struct xddx_screen *s = screen_state(screen);
    if (!s || s->dri2 || !info || info->version < 2 || info->version > DRI2INFOREC_VERSION ||
        !info->driverName || !info->deviceName || !info->CreateBuffer || !info->DestroyBuffer ||
        !info->CopyRegion || !XDDX_HOOK(dri2_auth) || !XDDX_HOOK(dri2_master) ||
        XDDX_HOOK(dri2_master)(info->fd) <= 0 || xddx_current->fault) return FALSE;
    struct xddx_dri2 *d = xcalloc(1, sizeof(*d));
    if (!d) return FALSE;
    d->info = *info;
    d->info.driverName = xstrdup(info->driverName);
    d->info.deviceName = xstrdup(info->deviceName);
    if (!d->info.driverName || !d->info.deviceName) {
        xfree((void *)d->info.driverName); xfree((void *)d->info.deviceName); xfree(d); return FALSE;
    }
    s->dri2 = d;
    return TRUE;
}
Bool DRI2Connect(ScreenPtr screen, unsigned type, int *fd, const char **driver, const char **device)
{
    struct xddx_screen *s = screen_state(screen);
    if (!ready(s) || type != DRI2DriverDRI || !fd || !driver || !device) return FALSE;
    *fd = s->dri2->info.fd; *driver = s->dri2->info.driverName; *device = s->dri2->info.deviceName;
    return TRUE;
}
Bool DRI2Authenticate(ScreenPtr screen, drm_magic_t magic)
{
    struct xddx_screen *s = screen_state(screen);
    return ready(s) && XDDX_HOOK(dri2_auth) && !XDDX_HOOK(dri2_auth)(s->dri2->info.fd, magic);
}
static struct native_drawable *find_drawable(struct xddx_screen *s, DrawablePtr draw)
{
    for (struct native_drawable *n = s && s->dri2 ? s->dri2->drawables : NULL; n; n = n->next)
        if (n->drawable == draw) return n;
    return NULL;
}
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
    if (n && --n->refs == 0) destroy_drawable(s, n);
}
void DRI2CloseScreen(ScreenPtr screen)
{
    struct xddx_screen *s = screen_state(screen);
    if (!s || !s->dri2) return;
    if (xddx_exa_access_active(screen)) return;
    xddx_dri2_invalidate(screen);
    while (s->dri2->windows) (void)xddx_dri2_window_release(screen, s->dri2->windows->image.token);
    while (s->dri2->drawables) destroy_drawable(s, s->dri2->drawables);
    xfree((void *)s->dri2->info.driverName); xfree((void *)s->dri2->info.deviceName);
    xfree(s->dri2); s->dri2 = NULL;
}
static DRI2BufferPtr *get_buffers(DrawablePtr draw, int *w, int *h, unsigned *attachments,
                                 int count, int *out_count, Bool formats)
{
    struct xddx_screen *s = draw ? screen_state(draw->pScreen) : NULL;
    struct native_drawable *n = find_drawable(s, draw);
    if (!ready(s) || !n || xddx_exa_access_active(draw->pScreen) || !w || !h || !out_count || count < 0 || count >= MAX_BUFFERS ||
        (count && !attachments) || !draw->width || !draw->height) return NULL;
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
void DRI2Version(int *major, int *minor)
{ if (major) *major = 1; if (minor) *minor = 1; /* buffers/formats, no scheduling */ }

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
    if (n && n->presenter) return BadAccess;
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
    w->shape = (DrawableRec){.type = DRAWABLE_WINDOW, .depth = front->drawable.depth,
        .bitsPerPixel = front->drawable.bitsPerPixel, .width = (unsigned short)width,
        .height = (unsigned short)height, .pScreen = screen};
    w->back = s->dri2->info.CreateBuffer(&w->shape, DRI2BufferBackLeft, format);
    if (!w->back || xddx_current->fault || !w->back->name || !w->back->cpp ||
        (uint64_t)width * w->back->cpp > w->back->pitch) {
        if (w->back) s->dri2->info.DestroyBuffer(&w->shape, w->back);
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
    s->dri2->info.DestroyBuffer(&w->shape, w->back);
    xfree(w);
    return Success;
}
