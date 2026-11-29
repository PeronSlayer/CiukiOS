/* Serialized native block/wakeup dispatch. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_events.h"
#include "xddx_drm.h"
#include "xddx_objects.h"
#include <sys/select.h>
CallbackListPtr FlushCallback;
static ClientRec native_server_client;
ClientPtr serverClient = &native_server_client;
/* The server's one block/wakeup registry (xorg-server 1.7.7 dixutils.c):
 * RegisterBlockAndWakeupHandlers appends, BlockHandler runs the handlers in
 * registration order and WakeupHandler in reverse order, and a removal
 * during a pass only marks the handler (deleted/handlerDeleted), which is
 * dropped when the pass ends. A handler registered during a pass starts on
 * the next pass. Users: the nouveau DDX (drmmode wakeup handler, through
 * xddx_events_dispatch) and the historical DRI server (DRIBlockHandler and
 * DRIWakeupHandler, through xddx_legacy_block/wakeup). */
struct xddx_event_handler {
    struct xddx_event_handler *next;
    BlockHandlerProcPtr block;
    WakeupHandlerProcPtr wake;
    pointer data;
    unsigned long owner, serial;
    Bool removed;
};
Bool RegisterBlockAndWakeupHandlers(BlockHandlerProcPtr b, WakeupHandlerProcPtr w, pointer data)
{
    struct xddx *p = xddx_current;
    if (!p || !b || !w || p->event_serial == ~0ul) return FALSE;
    struct xddx_event_handler *h = xcalloc(1, sizeof(*h));
    if (!h) return FALSE;
    h->block = b; h->wake = w; h->data = data;
    h->owner = p->alloc_owner;
    h->serial = ++p->event_serial;
    h->next = p->event_handlers; p->event_handlers = h;
    return TRUE;
}
static void sweep(struct xddx *p)
{
    struct xddx_event_handler **link = &p->event_handlers;
    while (*link) {
        struct xddx_event_handler *h = *link;
        if (h->removed) { *link = h->next; xfree(h); } else link = &h->next;
    }
}
void RemoveBlockAndWakeupHandlers(BlockHandlerProcPtr b, WakeupHandlerProcPtr w, pointer data)
{
    struct xddx *p = xddx_current;
    if (!p) return;
    /* dixutils.c removes the first match only. */
    struct xddx_event_handler *match = NULL;
    for (struct xddx_event_handler *h = p->event_handlers; h; h = h->next)
        if (!h->removed && h->block == b && h->wake == w && h->data == data && (!match || h->serial < match->serial))
            match = h;
    if (!match) return;
    match->removed = TRUE;
    if (!p->event_dispatch) sweep(p);
}
/* The next live handler after `after` in registration order (reverse: before
 * it), registered no later than `last`. */
static struct xddx_event_handler *next_handler(struct xddx *p, unsigned long after, unsigned long last, Bool reverse)
{
    struct xddx_event_handler *best = NULL;
    for (struct xddx_event_handler *h = p->event_handlers; h; h = h->next) {
        if (h->removed || h->serial > last || (reverse ? h->serial >= after : h->serial <= after)) continue;
        if (!best || (reverse ? h->serial > best->serial : h->serial < best->serial)) best = h;
    }
    return best;
}
static void pass(struct xddx *p, Bool wakeup, OSTimePtr timeout, int result, pointer mask)
{
    unsigned long last = p->event_serial, at = wakeup ? ~0ul : 0;
    for (struct xddx_event_handler *h; (h = next_handler(p, at, last, wakeup)); ) {
        at = h->serial;
        if (wakeup) h->wake(h->data, result, mask); else h->block(h->data, timeout, mask);
    }
}
static void run(Bool wakeup, OSTimePtr timeout, int result, pointer mask)
{
    struct xddx *p = xddx_current;
    if (!p || p->event_dispatch) return;   /* no recursive dispatch */
    p->event_dispatch++;
    pass(p, wakeup, timeout, result, mask);
    p->event_dispatch--;
    sweep(p);
}
void xddx_events_block(OSTimePtr timeout, pointer mask) { run(FALSE, timeout, 0, mask); }
void xddx_events_wakeup(int result, pointer mask) { run(TRUE, NULL, result, mask); }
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
     * a provider's EAGAIN means there were no events this pass. The block
     * pass, then the wakeup pass (WaitForSomething's order). */
    pass(p, FALSE, NULL, 0, &ready);
    pass(p, TRUE, NULL, 0, &ready);
    p->event_dispatch--;
    sweep(p);
    return p->fault ? -5 : 0;
}
void xddx_events_release_owner(unsigned long owner)
{
    struct xddx *p = xddx_current;
    if (!p || p->event_dispatch) return;
    for (struct xddx_event_handler *h = p->event_handlers; h; h = h->next)
        if (owner == ~0ul || h->owner == owner) h->removed = TRUE;
    sweep(p);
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
