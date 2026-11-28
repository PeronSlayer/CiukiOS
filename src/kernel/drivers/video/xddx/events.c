/* Serialized native block/wakeup dispatch. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_events.h"
#include "xddx_drm.h"
#include "xddx_objects.h"
#include <sys/select.h>
CallbackListPtr FlushCallback;
static ClientRec native_server_client;
ClientPtr serverClient = &native_server_client;
struct xddx_event_handler {
    struct xddx_event_handler *next;
    BlockHandlerProcPtr block;
    WakeupHandlerProcPtr wake;
    pointer data;
    unsigned long owner;
    Bool removed;
};
Bool RegisterBlockAndWakeupHandlers(BlockHandlerProcPtr b, WakeupHandlerProcPtr w, pointer data)
{
    if (!xddx_current || !b || !w || xddx_current->event_dispatch) return FALSE;
    struct xddx_event_handler *h = xcalloc(1, sizeof(*h));
    if (!h) return FALSE;
    h->block = b; h->wake = w; h->data = data;
    h->owner = xddx_current->alloc_owner;
    h->next = xddx_current->event_handlers; xddx_current->event_handlers = h;
    return TRUE;
}
void RemoveBlockAndWakeupHandlers(BlockHandlerProcPtr b, WakeupHandlerProcPtr w, pointer data)
{
    if (!xddx_current) return;
    struct xddx_event_handler **link = &xddx_current->event_handlers;
    while (*link) {
        struct xddx_event_handler *h = *link;
        if (h->block == b && h->wake == w && h->data == data) {
            if (xddx_current->event_dispatch) { h->removed = TRUE; link = &h->next; }
            else { *link = h->next; xfree(h); }
        } else link = &h->next;
    }
}
void AddGeneralSocket(int fd)
{ if (!xddx_drm_fd_valid(fd) && xddx_current && !xddx_current->fault) xddx_current->fault = "xddx_event_bad_fd"; }
int xddx_events_dispatch(void)
{
    struct xddx *p = xddx_current;
    if (!p || p->fault || p->state != XDDX_ACTIVE || p->event_dispatch) return -16;
    p->event_dispatch++;
    CallCallbacks(&FlushCallback, NULL);
    fd_set ready; FD_ZERO(&ready);
    for (int fd = 32; fd < 256; fd++) if (xddx_drm_fd_valid(fd)) FD_SET(fd, &ready);
    /* Reads are nonblocking: the wakeup handlers see the open DRM files;
     * a provider's EAGAIN means there were no events this pass. */
    for (struct xddx_event_handler *h = p->event_handlers; h; h = h->next) {
        if (!h->removed) h->block(h->data, NULL, &ready);
        if (!h->removed) h->wake(h->data, 0, &ready);
    }
    p->event_dispatch--;
    struct xddx_event_handler **link = &p->event_handlers;
    while (*link) {
        struct xddx_event_handler *h = *link;
        if (h->removed) { *link = h->next; xfree(h); } else link = &h->next;
    }
    return p->fault ? -5 : 0;
}
void xddx_events_release(ScrnInfoPtr scrn)
{
    if (!xddx_current || xddx_current->event_dispatch) return;
    struct xddx_event_handler **link = &xddx_current->event_handlers;
    while (*link) {
        struct xddx_event_handler *h = *link;
        if (!scrn || h->data == scrn || h->owner == (unsigned long)scrn->scrnIndex + 1) {
            *link = h->next; xfree(h);
        } else link = &h->next;
    }
}
