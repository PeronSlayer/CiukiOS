/* Historical DIX slots and block/wakeup dispatch on the ONE native server.
 * No obsolete DevUnion array is aliased with keyed PrivateRec storage.
 * The owner holds serialization and window/clip lifetime during dispatch.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_legacy.h"
#include "xddx_events.h"
#include "resource.h"
#include <string.h>
#define NATIVE_WINDOWS 4096u
struct legacy_window {
    struct legacy_window *next;
    WindowPtr window;
    unsigned long owner;
    uint64_t client_generation;
};
struct xddx_legacy {
    unsigned screens, windows, window_count, dispatch;
    unsigned sizes[XDDX_MAX_SCREENS][XDDX_LEGACY_PRIVATES];
    struct legacy_window *head;
};
static struct xddx_legacy *state(Bool create)
{
    if (!xddx_current) return NULL;
    struct xddx_legacy *d = xddx_current->legacy_dix;
    if (!d && create) {
        d = xddx_global_alloc(sizeof(*d), 1);
        xddx_current->legacy_dix = d;
    }
    return d;
}
/* A tree walk or a block/wakeup pass (xddx/events.c) is running. */
static Bool busy(const struct xddx_legacy *d)
{
    return (d && d->dispatch) || (xddx_current && xddx_current->event_dispatch);
}
static int screen_index(ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS ||
        screen != &xddx_current->screens[screen->myNum].screen) return -1;
    return screen->myNum;
}
int AllocateScreenPrivateIndex(void)
{
    struct xddx_legacy *d = state(TRUE);
    return d && d->screens < XDDX_LEGACY_PRIVATES ? (int)d->screens++ : -1;
}
int AllocateWindowPrivateIndex(void)
{
    struct xddx_legacy *d = state(TRUE);
    return d && d->windows < XDDX_LEGACY_PRIVATES ? (int)d->windows++ : -1;
}
Bool AllocateWindowPrivate(ScreenPtr screen, int index, unsigned bytes)
{
    struct xddx_legacy *d = state(FALSE);
    int s = screen_index(screen);
    if (!d || busy(d) || s < 0 || index < 0 || (unsigned)index >= d->windows || bytes > 65536u) return FALSE;
    if (d->sizes[s][index]) return d->sizes[s][index] == bytes;
    if (!bytes) return TRUE; /* zero-size means a borrowed pointer slot */
    struct legacy_window *n;
    for (n = d->head; n; n = n->next) if (n->window->drawable.pScreen == screen) {
        /* A zero-sized slot may already hold an extension's borrowed pointer.
         * Never overwrite/free it as if it were an owned private allocation. */
        if (n->window->legacyPrivates[index].ptr) break;
    }
    if (n) return FALSE;
    for (n = d->head; n; n = n->next) if (n->window->drawable.pScreen == screen) {
        void *p = xddx_global_alloc(bytes, 1);
        if (!p) break;
        n->window->legacyPrivates[index].ptr = p;
    }
    if (n) {
        for (struct legacy_window *r = d->head; r != n; r = r->next)
            if (r->window->drawable.pScreen == screen) {
                xfree(r->window->legacyPrivates[index].ptr);
                r->window->legacyPrivates[index].ptr = NULL;
            }
        return FALSE;
    }
    d->sizes[s][index] = bytes;
    return TRUE;
}
Bool xddx_legacy_window_init(WindowPtr window)
{
    int s = window ? screen_index(window->drawable.pScreen) : -1;
    struct xddx_legacy *d = state(TRUE);
    if (!d || busy(d) || s < 0 || d->window_count == NATIVE_WINDOWS) return FALSE;
    for (struct legacy_window *n = d->head; n; n = n->next) if (n->window == window) return FALSE;
    for (unsigned i = 0; i < XDDX_LEGACY_PRIVATES; i++) if (window->legacyPrivates[i].ptr) return FALSE;
    struct legacy_window *node = xddx_global_alloc(sizeof(*node), 1);
    if (!node) return FALSE;
    for (unsigned i = 0; i < d->windows; i++) if (d->sizes[s][i]) {
        window->legacyPrivates[i].ptr = xddx_global_alloc(d->sizes[s][i], 1);
        if (!window->legacyPrivates[i].ptr) {
            for (unsigned j = 0; j < i; j++) if (d->sizes[s][j]) {
                xfree(window->legacyPrivates[j].ptr);
                window->legacyPrivates[j].ptr = NULL;
            }
            xfree(node);
            return FALSE;
        }
    }
    *node = (struct legacy_window){d->head, window, (unsigned long)s + 1,
                                   xddx_client_generation(CLIENT_ID(window->drawable.id))};
    d->head = node;
    d->window_count++;
    return TRUE;
}
void xddx_legacy_window_fini(WindowPtr window)
{
    struct xddx_legacy *d = state(FALSE);
    if (!d || busy(d) || !window) return;
    struct legacy_window **link = &d->head;
    while (*link && (*link)->window != window) link = &(*link)->next;
    if (!*link) return;
    struct legacy_window *node = *link;
    *link = node->next;
    unsigned s = (unsigned)node->owner - 1;
    for (unsigned i = 0; i < d->windows; i++) {
        if (d->sizes[s][i]) xfree(window->legacyPrivates[i].ptr);
        window->legacyPrivates[i].ptr = NULL;
    }
    d->window_count--;
    xfree(node);
}
WindowPtr xddx_legacy_lookup(XID id, ClientPtr client)
{
    struct xddx_legacy *d = state(FALSE);
    if (!d || !client || !id || (id & ~(XID)0x5fffffff) ||
        (client != serverClient && ((!xddx_client_active(client) && !xddx_client_closing(client)) ||
        CLIENT_ID(id) != (unsigned)client->index))) return NULL;
    WindowPtr found = NULL;
    for (struct legacy_window *n = d->head; n; n = n->next) if (n->window->drawable.id == id) {
        /* An ambiguous borrowed ID never resolves to an arbitrary window. */
        if (found || !n->client_generation ||
            n->client_generation != xddx_client_generation(CLIENT_ID(id)) ||
            screen_index(n->window->drawable.pScreen) < 0 ||
            n->window->drawable.type != DRAWABLE_WINDOW) return NULL;
        found = n->window;
    }
    return found;
}
Bool xddx_legacy_id_exists(XID id)
{
    struct xddx_legacy *d = state(FALSE);
    for (struct legacy_window *n = d ? d->head : NULL; n; n = n->next)
        if (n->window->drawable.id == id) return TRUE;
    return FALSE;
}
int TraverseTree(WindowPtr root, int (*visit)(WindowPtr, pointer), pointer data)
{
    struct xddx_legacy *d = state(FALSE);
    /* xorg-server 1.7.7 dix/window.c TraverseTree: WT_NOMATCH for no root
     * and after a complete walk; WT_STOPWALKING only when the visitor says
     * so (here also when the walk exceeds the server's window bound). */
    if (!d || !root || !visit) return WT_NOMATCH;
    unsigned steps = 0;
    WindowPtr node = root;
    d->dispatch++;
    while (node && ++steps <= NATIVE_WINDOWS * 2u) {
        int result = visit(node, data);
        if (result == WT_STOPWALKING) { d->dispatch--; return result; }
        if (result == WT_WALKCHILDREN && node->firstChild) { node = node->firstChild; continue; }
        while (node && node != root && !node->nextSib && ++steps <= NATIVE_WINDOWS * 2u) node = node->parent;
        if (!node || node == root || steps > NATIVE_WINDOWS * 2u) break;
        node = node->nextSib;
    }
    d->dispatch--;
    return steps > NATIVE_WINDOWS * 2u ? WT_STOPWALKING : WT_NOMATCH;
}
/* Block/wakeup handlers: the server's one list (xddx/events.c
 * xddx_events_run, as xorg-server 1.7.7 dix/dixutils.c BlockHandler and
 * WakeupHandler): block handlers in registration order, wakeups in reverse;
 * a removal during the pass takes effect at once (the record is collected
 * when the pass ends), a registration made during it runs from the next
 * pass; no recursive pass and none during a tree walk. The caller's
 * allocation owner is kept (this path does not switch it per handler as
 * xddx_dispatch does for a screen's loop). */
static void pass(Bool wakeup, OSTimePtr timeout, int result, pointer mask)
{
    struct xddx_legacy *d = state(FALSE);
    if (d && d->dispatch) return;
    (void)xddx_events_run(wakeup, timeout, result, mask);
}
void xddx_legacy_block(OSTimePtr timeout, pointer mask) { pass(FALSE, timeout, 0, mask); }
void xddx_legacy_wakeup(int result, pointer mask) { pass(TRUE, NULL, result, mask); }
Bool xddx_legacy_busy(void)
{
    struct xddx_legacy *d = state(FALSE);
    return busy(d);
}
void xddx_legacy_release(unsigned long owner)
{
    if (xddx_legacy_busy()) return;
    xddx_events_release(owner);   /* the server's one handler list */
    struct xddx_legacy *d = state(FALSE);
    if (!d) return;
    for (;;) {
        struct legacy_window *n = d->head;
        while (n && owner != ~0ul && n->owner != owner) n = n->next;
        if (!n) break;
        xddx_legacy_window_fini(n->window);
    }
    for (unsigned s = 0; s < XDDX_MAX_SCREENS; s++) if (owner == ~0ul || owner == s + 1) {
        memset(d->sizes[s], 0, sizeof(d->sizes[s]));
        memset(xddx_current->screens[s].screen.legacyPrivates, 0, sizeof(DevUnion) * XDDX_LEGACY_PRIVATES);
    }
}
void xddx_legacy_reset(void)
{
    if (xddx_legacy_busy()) return;
    xddx_legacy_release(~0ul);   /* every window and every block/wakeup handler */
    struct xddx_legacy *d = state(FALSE);
    if (!d) return;
    xddx_current->legacy_dix = NULL;
    xfree(d);
}
