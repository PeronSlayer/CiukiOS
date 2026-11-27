/* Native DRI2 screen/drawable/buffer lifetimes. The DDX owns buffer
 * creation, copies, scheduling and exchange. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_objects.h"
#include "xddx_events.h"
#include "xddx_drm.h"
#include "xddx_fb.h"
#include "dri2.h"
#define DRI2_BUFFERS 16u
struct xddx_dri2_drawable {
    struct xddx_dri2_drawable *next;
    DrawablePtr draw;
    ClientPtr client;
    DRI2BufferPtr buffers[DRI2_BUFFERS];
    unsigned count, pending;
    Bool blocked, scheduling, waiting;
    CARD64 swap_count;
};
struct xddx_dri2_screen {
    DRI2InfoRec info;
    const char **names;
    struct xddx_dri2_drawable *drawables;
};
static struct xddx_screen *screen(ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return NULL;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    return screen == &s->screen ? s : NULL;
}
static struct xddx_dri2_drawable *find(DrawablePtr draw, ClientPtr client)
{
    struct xddx_screen *s = draw ? screen(draw->pScreen) : NULL;
    for (struct xddx_dri2_drawable *d = s && s->dri2 ? s->dri2->drawables : NULL; d; d = d->next)
        if (d->draw == draw && (client == serverClient || client == d->client)) return d;
    return NULL;
}
static void free_info(struct xddx_dri2_screen *d)
{
    if (!d) return;
    for (int i = 0; i < d->info.numDrivers; i++) xfree((void *)d->names[i]);
    xfree(d->names); xfree((void *)d->info.driverName); xfree((void *)d->info.deviceName); xfree(d);
}
Bool DRI2ScreenInit(ScreenPtr screen_ptr, DRI2InfoPtr info)
{
    struct xddx_screen *s = screen(screen_ptr);
    if (!s || s->dri2 || !info || info->version != DRI2INFOREC_VERSION ||
        !xddx_drm_fd_valid(info->fd) || !info->driverName || !info->deviceName ||
        info->numDrivers < 0 || info->numDrivers > 16 || (info->numDrivers && !info->driverNames) ||
        !info->CreateBuffer || !info->DestroyBuffer || !info->CopyRegion ||
        !info->ScheduleSwap || !info->GetMSC || !info->ScheduleWaitMSC) return FALSE;
    struct xddx_dri2_screen *d = xcalloc(1, sizeof(*d));
    if (!d) return FALSE;
    d->info = *info;
    d->info.numDrivers = 0;
    d->info.driverName = xddx_strdup(info->driverName);
    d->info.deviceName = xddx_strdup(info->deviceName);
    d->names = xcalloc(info->numDrivers ? info->numDrivers : 1, sizeof(*d->names));
    if (!d->info.driverName || !d->info.deviceName || !d->names) { free_info(d); return FALSE; }
    for (int i = 0; i < info->numDrivers; i++) {
        d->names[i] = xddx_strdup(info->driverNames[i]);
        if (!d->names[i]) { free_info(d); return FALSE; }
        d->info.numDrivers++;
    }
    d->info.driverNames = d->names;
    s->dri2 = d; return TRUE;
}
int xddx_dri2_create(DrawablePtr draw, ClientPtr client)
{
    struct xddx_screen *s = draw ? screen(draw->pScreen) : NULL;
    if (!s || !s->dri2 || !client || draw->type != DRAWABLE_PIXMAP ||
        xddx_current->state != XDDX_ACTIVE || xddx_current->fault ||
        !xddx_pixmap_tracked((PixmapPtr)draw) ||
        (!xddx_exa_pixmap_valid((PixmapPtr)draw) && xddx_fb_validate((PixmapPtr)draw))) return -22;
    if (find(draw, serverClient)) return -16;
    struct xddx_dri2_drawable *d = xcalloc(1, sizeof(*d));
    if (!d) return -12;
    d->draw = draw; d->client = client;
    if (!draw->id) draw->id = (XID)xddx_next_serial();
    ((PixmapPtr)draw)->refcnt++;
    d->next = s->dri2->drawables; s->dri2->drawables = d; return 0;
}
int xddx_dri2_buffers(DrawablePtr draw, ClientPtr client, const unsigned *attachments,
                      const unsigned *formats, unsigned count, DRI2BufferPtr *out)
{
    struct xddx_dri2_drawable *d = find(draw, client);
    if (!d || !count || count > DRI2_BUFFERS || !attachments || !formats || !out) return -22;
    if (d->pending || d->waiting || d->scheduling || xddx_current->event_dispatch || xddx_current->fault ||
        xddx_current->state != XDDX_ACTIVE) return -16;
    for (unsigned i = 0; i < count; i++)
        for (unsigned j = 0; j < i; j++) if (attachments[i] == attachments[j]) return -22;
    struct xddx_dri2_screen *s = screen(draw->pScreen)->dri2;
    DRI2BufferPtr fresh[DRI2_BUFFERS] = {0};
    for (unsigned i = 0; i < count; i++) {
        fresh[i] = s->info.CreateBuffer(draw, attachments[i], formats[i]);
        if (!fresh[i]) {
            while (i) s->info.DestroyBuffer(draw, fresh[--i]);
            return -12;
        }
    }
    for (unsigned i = 0; i < d->count; i++) s->info.DestroyBuffer(draw, d->buffers[i]);
    d->count = count;
    for (unsigned i = 0; i < count; i++) out[i] = d->buffers[i] = fresh[i];
    return 0;
}
int xddx_dri2_swap(DrawablePtr draw, ClientPtr client, unsigned front, unsigned back,
                   CARD64 *target, CARD64 divisor, CARD64 remainder, DRI2SwapEventPtr callback, void *data)
{
    struct xddx_dri2_drawable *d = find(draw, client);
    if (!d || !target || front >= d->count || back >= d->count || front == back ||
        (divisor && remainder >= divisor)) return -22;
    if (d->pending || d->scheduling || xddx_current->event_dispatch || xddx_current->fault ||
        xddx_current->state != XDDX_ACTIVE) return -16;
    struct xddx_dri2_screen *s = screen(draw->pScreen)->dri2;
    d->pending++; d->scheduling = TRUE;
    Bool scheduled = s->info.ScheduleSwap(client, draw, d->buffers[front], d->buffers[back], target,
                                          divisor, remainder, callback, data);
    d->scheduling = FALSE;
    if (!scheduled) {
        if (d->pending) d->pending--; return -5;
    }
    return xddx_current->fault ? -5 : 0;
}
void DRI2SwapComplete(ClientPtr client, DrawablePtr draw, unsigned frame, unsigned sec, unsigned usec,
                      int type, DRI2SwapEventPtr callback, void *data)
{
    struct xddx_dri2_drawable *d = find(draw, client);
    if (!d || !d->pending) return;
    d->pending--; d->blocked = FALSE; d->swap_count++;
    if (callback) callback(client, data, type, (CARD64)sec * 1000000 + usec, frame, d->swap_count);
}
void DRI2WaitMSCComplete(ClientPtr client, DrawablePtr draw, CARD64 frame, unsigned sec, unsigned usec)
{ (void)frame; (void)sec; (void)usec; struct xddx_dri2_drawable *d = find(draw, client); if (d) d->blocked = d->waiting = FALSE; }
void DRI2BlockClient(ClientPtr client, DrawablePtr draw)
{ struct xddx_dri2_drawable *d = find(draw, client); if (d) d->blocked = TRUE; }
Bool DRI2CanFlip(DrawablePtr draw)
{ (void)draw; return FALSE; } /* native resources are pixmaps, never unredirected root windows */
int dixLookupDrawable(DrawablePtr *out, XID id, ClientPtr client, Mask type, Mask access)
{
    (void)type; (void)access;
    if (!out || !xddx_current) return 9;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        struct xddx_dri2_screen *s = xddx_current->screens[i].dri2;
        for (struct xddx_dri2_drawable *d = s ? s->drawables : NULL; d; d = d->next)
            if (d->draw->id == id && (client == serverClient || client == d->client)) { *out = d->draw; return Success; }
    }
    return 9;
}
int xddx_dri2_destroy(DrawablePtr draw, ClientPtr client)
{
    struct xddx_dri2_drawable *d = find(draw, client);
    if (!d) return -22;
    if (d->pending || d->waiting || d->scheduling || d->blocked || xddx_current->event_dispatch ||
        xddx_current->fault || xddx_current->state != XDDX_ACTIVE) return -16;
    struct xddx_dri2_screen *s = screen(draw->pScreen)->dri2;
    struct xddx_dri2_drawable **link = &s->drawables;
    while (*link != d) link = &(*link)->next;
    for (unsigned i = 0; i < d->count; i++) s->info.DestroyBuffer(draw, d->buffers[i]);
    draw->pScreen->DestroyPixmap((PixmapPtr)draw);
    *link = d->next; xfree(d); return 0;
}
int xddx_dri2_busy(ScreenPtr screen_ptr)
{
    struct xddx_screen *s = screen(screen_ptr);
    for (struct xddx_dri2_drawable *d = s && s->dri2 ? s->dri2->drawables : NULL; d; d = d->next)
        if (d->pending || d->waiting || d->scheduling || d->blocked) return 1;
    return 0;
}
void DRI2CloseScreen(ScreenPtr screen_ptr)
{
    struct xddx_screen *s = screen(screen_ptr);
    if (!s || !s->dri2 || xddx_dri2_busy(screen_ptr) || xddx_current->fault) return;
    while (s->dri2->drawables) if (xddx_dri2_destroy(s->dri2->drawables->draw, serverClient)) return;
    free_info(s->dri2); s->dri2 = NULL;
}
