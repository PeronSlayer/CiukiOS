/* The server's one wait boundary for the pinned X server's block/wakeup
 * protocol, serving every KMS DDX port (ATI 6.14.6, nouveau 1.0.1) and the
 * historical DRI server. Order follows dix/dixutils.c, os/WaitFor.c and
 * dix/dispatch.c (1.7.7): RegisterBlockAndWakeupHandlers appends, the block
 * pass runs in registration order and the wakeup pass in reverse; a removal
 * during a pass only marks the handler (dropped when the pass ends); a
 * registration during a pass starts on the next one. Platform glue only.
 * SPDX-License-Identifier: MIT */
#include "xddx_events.h"
#include "xddx_objects.h"
#include "xddx_drm.h"
#define EVENT_HANDLERS 128u

struct xddx_event_handler {
    struct xddx_event_handler *next, *prev;
    BlockHandlerProcPtr block;
    WakeupHandlerProcPtr wakeup;
    pointer data;
    unsigned long owner;
    Bool deleted;
};
struct xddx_event_socket {
    struct xddx_event_socket *next;
    int fd;
    unsigned long owner;
};
/* Exact callback type for upstream's intentional NoopDDA registration. */
void xddx_noop_block(pointer data, struct timeval **timeout, pointer mask)
{ (void)data; (void)timeout; (void)mask; }

unsigned xddx_events_references(uint32_t lo, uint32_t hi)
{
    unsigned count = 0;
    for (struct xddx_event_handler *h = xddx_current ? xddx_current->event_handlers : NULL; h; h = h->next) {
        /* Deleted records remain retained until the dispatch returns. */
        uint32_t block = (uint32_t)(uintptr_t)h->block, wakeup = (uint32_t)(uintptr_t)h->wakeup;
        uint32_t data = (uint32_t)(uintptr_t)h->data;
        count += h->block && block >= lo && block < hi;
        count += h->wakeup && wakeup >= lo && wakeup < hi;
        count += h->data && data >= lo && data < hi;
    }
    return count;
}

static void collect(void)
{
    struct xddx *p = xddx_current;
    if (!p || p->event_dispatch) return;
    struct xddx_event_handler **link = &p->event_handlers;
    while (*link) {
        struct xddx_event_handler *h = *link;
        if (!h->deleted) { link = &h->next; continue; }
        *link = h->next;
        if (h->next) h->next->prev = h->prev;
        xfree(h);
    }
}
Bool RegisterBlockAndWakeupHandlers(BlockHandlerProcPtr block, WakeupHandlerProcPtr wakeup, pointer data)
{
    struct xddx *p = xddx_current;
    if (!p || p->fault || !block || !wakeup) return FALSE;
    unsigned count = 0;
    for (struct xddx_event_handler *q = p->event_handlers; q; q = q->next) count++;
    if (count >= EVENT_HANDLERS) return FALSE;
    struct xddx_event_handler *h = xcalloc(1, sizeof(*h)), *last = NULL;
    if (!h) return FALSE;
    h->block = block; h->wakeup = wakeup; h->data = data; h->owner = p->alloc_owner;
    struct xddx_event_handler **link = &p->event_handlers;
    while (*link) { last = *link; link = &last->next; }
    h->prev = last; *link = h;
    return TRUE;
}
void RemoveBlockAndWakeupHandlers(BlockHandlerProcPtr block, WakeupHandlerProcPtr wakeup, pointer data)
{
    for (struct xddx_event_handler *h = xddx_current ? xddx_current->event_handlers : NULL; h; h = h->next)
        if (!h->deleted && h->block == block && h->wakeup == wakeup && h->data == data) {
            h->deleted = TRUE; break;
        }
    collect();
}
/* fx-r300 c24 merge: the handler list without the screens' hooks, the
 * sockets or the timers, for a historical server's own dispatch
 * (dix_legacy.c xddx_legacy_block/wakeup). Snapshot of the last record:
 * registrations made by a callback start on the next pass; removals are
 * seen at once (deleted records are skipped and collected afterwards).
 * FALSE: no server, or a dispatch is already running (no recursion). */
Bool xddx_events_run(Bool wakeup, struct timeval **timeout, int result, pointer mask)
{
    struct xddx *p = xddx_current;
    if (!p || p->event_dispatch) return FALSE;
    struct xddx_event_handler *last = p->event_handlers;
    while (last && last->next) last = last->next;
    if (!last) return TRUE;
    p->event_dispatch++;
    if (!wakeup) {
        for (struct xddx_event_handler *h = p->event_handlers; h; h = h->next) {
            if (!h->deleted) h->block(h->data, timeout, mask);
            if (h == last) break;
        }
    } else {
        for (struct xddx_event_handler *h = last; h; h = h->prev)
            if (!h->deleted) h->wakeup(h->data, result, mask);
    }
    p->event_dispatch--;
    collect();
    return TRUE;
}
/* A general socket's readiness: the port's nonblocking hook when it has
 * its own DRM transport (ATI KMS), else a file of the server's libdrm
 * personality (xddx/drm.c). A provider with poll support reports actual
 * readiness. Older providers retain their nonblocking-read/EAGAIN contract. */
static Bool socket_known(int fd)
{ return fd >= 0 && (XDDX_HOOK(event_ready) || xddx_drm_fd_valid(fd)); }
static int socket_ready(int fd)
{
    if (XDDX_HOOK(event_ready)) return XDDX_HOOK(event_ready)(fd);
    return xddx_drm_ready(fd);
}
void AddGeneralSocket(int fd)
{
    struct xddx *p = xddx_current;
    if (!p || p->fault) return;
    if (!socket_known(fd)) { p->fault = "event_socket_unavailable"; return; }
    unsigned count = 0;
    for (struct xddx_event_socket *s = p->event_sockets; s; s = s->next) {
        if (s->fd == fd && s->owner == p->alloc_owner) return;
        count++;
    }
    if (count == XDDX_EVENT_FDS) { p->fault = "event_socket_limit"; return; }
    struct xddx_event_socket *s = xcalloc(1, sizeof(*s));
    if (!s) { p->fault = "event_socket_allocation"; return; }
    s->fd = fd; s->owner = p->alloc_owner;
    s->next = p->event_sockets; p->event_sockets = s;
}
void RemoveGeneralSocket(int fd)
{
    struct xddx *p = xddx_current;
    if (!p) return;
    struct xddx_event_socket **link = &p->event_sockets;
    while (*link) {
        struct xddx_event_socket *s = *link;
        if (s->fd == fd && s->owner == p->alloc_owner) { *link = s->next; xfree(s); return; }
        link = &s->next;
    }
}
void xddx_events_release(unsigned long owner)
{
    struct xddx *p = xddx_current;
    if (!p) return;
    if (p->event_dispatch) { p->fault = "cleanup_during_event"; return; }
    for (struct xddx_event_handler *h = p->event_handlers; h; h = h->next)
        if (owner == ~0ul || h->owner == owner) h->deleted = TRUE;
    collect();
    struct xddx_event_socket **link = &p->event_sockets;
    while (*link) {
        struct xddx_event_socket *s = *link;
        if (owner == ~0ul || s->owner == owner) { *link = s->next; xfree(s); }
        else link = &s->next;
    }
    /* A screen torn down without DRICloseScreen (a failed start) leaves no
     * handler behind its released descriptors. */
    for (unsigned i = 0; i < sizeof(p->sigio) / sizeof(*p->sigio); i++)
        if (p->sigio[i].f && (owner == ~0ul || p->sigio[i].owner == owner)) p->sigio[i] = (struct xddx_sigio){0};
}

/* hw/xfree86/os-support/shared/sigio.c 1.7.7 xf86InstallSIGIOHandler
 * 120-187 and xf86RemoveSIGIOHandler 189-251 (fx-intelops round 6). Linux
 * sets O_ASYNC/F_SETOWN on the descriptor and runs the handler from SIGIO
 * when select() finds it readable (xf86SIGIO 89-116). The server here has
 * no signals: it runs on the serialized display worker, so a handler runs
 * at the dispatch turn's readiness point (sigio_poll below) for a
 * descriptor the DRM personality reports readable, under the allocation
 * owner that installed it. A descriptor that is not one of the server's
 * DRM files cannot be put in asynchronous mode (fcntl fails: 0, not
 * installed), and a full table answers 0, as upstream's loop end. */
int xf86InstallSIGIOHandler(int fd, void (*f)(int, void *), void *closure)
{
    struct xddx *p = xddx_current;
    if (!p || !f || !xddx_drm_fd_valid(fd)) return 0;
    /* sigio.c 1.7.7 replaces a matching descriptor's callback and closure.
     * Native choice: search matches before filling an earlier free slot. */
    for (unsigned i = 0; i < sizeof(p->sigio) / sizeof(*p->sigio); i++)
        if (p->sigio[i].f && p->sigio[i].fd == fd) {
            p->sigio[i] = (struct xddx_sigio){fd, f, closure, p->alloc_owner};
            return 1;
        }
    for (unsigned i = 0; i < sizeof(p->sigio) / sizeof(*p->sigio); i++) {
        if (p->sigio[i].f) continue;
        p->sigio[i] = (struct xddx_sigio){fd, f, closure, p->alloc_owner};
        return 1;
    }
    return 0;
}
int xf86RemoveSIGIOHandler(int fd)
{
    struct xddx *p = xddx_current;
    int removed = 0;
    if (!p) return 0;
    for (unsigned i = 0; i < sizeof(p->sigio) / sizeof(*p->sigio); i++)
        if (p->sigio[i].f && p->sigio[i].fd == fd) { p->sigio[i] = (struct xddx_sigio){0}; removed = 1; }
    return removed;
}
/* xf86SIGIO: a zero-timeout readiness query over the installed descriptors,
 * each ready one's handler called once. */
static void sigio_poll(struct xddx *p)
{
    unsigned long owner = p->alloc_owner;
    for (unsigned i = 0; i < sizeof(p->sigio) / sizeof(*p->sigio) && !p->fault; i++) {
        struct xddx_sigio h = p->sigio[i];
        if (!h.f || xddx_drm_ready(h.fd) <= 0) continue;
        p->alloc_owner = h.owner;
        h.f(h.fd, h.closure);
    }
    p->alloc_owner = owner;
}
int xddx_dispatch(struct xddx *p)
{
    if (!p || p != xddx_current || !p->current || !p->current->scrn) return -22;
    if (p->event_dispatch || p->damage_dispatch || p->state != XDDX_ACTIVE || !p->current->scrn->vtSema ||
        xddx_exa_access_active(&p->current->screen)) return -16;
    if (p->fault) return -5;
    /* fx-intelops round 6: the turn's DRI block/wakeup pair is balanced by
     * the request boundary (dri.c xddx_request_begin), so the server waits
     * again, the DRM lock released, when the turn ends. */
    int busy = xddx_request_begin(p);
    if (busy) return busy;
    struct xddx_screen *s = p->current;
    unsigned long owner = p->alloc_owner;
    /* Snapshot registrations. Callbacks may append, remove or close a
     * descriptor, but cannot destroy this server or change its display VT. */
    struct xddx_fd_set interest = {0}, ready = {0};
    for (struct xddx_event_socket *q = p->event_sockets; q; q = q->next)
        if (!xddx_fd_isset(q->fd, &interest)) interest.fd[interest.count++] = q->fd;
    struct xddx_event_handler *last = p->event_handlers;
    while (last && last->next) last = last->next;
    p->event_dispatch++;
    struct timeval *timeout = NULL;
    p->alloc_owner = (unsigned long)(s - p->screens) + 1;
    /* dix/dispatch.c: FlushAllOutput (os/io.c: CallCallbacks(&FlushCallback))
     * ends each request pass before the next WaitForSomething; the DDX
     * flush callbacks (NVFlushCallback, radeon_flush_callback) submit the
     * commands the native entries since the last pass queued. */
    if (FlushCallback) CallCallbacks(&FlushCallback, NULL);
    if (!p->fault && s->screen.BlockHandler) s->screen.BlockHandler(s->screen.myNum, s->screen.blockData, &timeout, &interest);
    for (struct xddx_event_handler *h = p->event_handlers; h && last && !p->fault; h = h->next) {
        if (!h->deleted) { p->alloc_owner = h->owner; h->block(h->data, &timeout, &interest); }
        if (h == last) break;
    }
    int result = 0;
    if (interest.count > XDDX_EVENT_FDS) result = -22;
    for (unsigned i = 0; result >= 0 && i < interest.count && !p->fault; i++) {
        int fd = interest.fd[i];
        /* A block callback may unregister/close an original descriptor. */
        Bool live = FALSE;
        for (struct xddx_event_socket *q = p->event_sockets; q; q = q->next) if (q->fd == fd) live = TRUE;
        if (!live || xddx_fd_isset(fd, &ready)) continue;
        int e = socket_ready(fd);
        if (e < 0) { result = e; ready.count = 0; }
        else if (e) { ready.fd[ready.count++] = fd; result++; }
    }
    if (result >= 0) sigio_poll(p);
    for (struct xddx_event_handler *h = last; h && !p->fault; h = h->prev)
        if (!h->deleted) { p->alloc_owner = h->owner; h->wakeup(h->data, result, &ready); }
    p->alloc_owner = (unsigned long)(s - p->screens) + 1;
    if (!p->fault && s->screen.WakeupHandler)
        s->screen.WakeupHandler(s->screen.myNum, s->screen.wakeupData, (unsigned long)result, &ready);
    if (!p->fault && result >= 0 && p->timers) TimerCheck();
    p->alloc_owner = owner;
    p->event_dispatch--;
    collect();
    xddx_request_end(p);
    return p->fault ? -5 : result;
}
