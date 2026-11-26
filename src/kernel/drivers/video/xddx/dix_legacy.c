/* Historical DIX slots and block/wakeup dispatch on the ONE native server.
 * No obsolete DevUnion array is aliased with keyed PrivateRec storage.
 * The owner holds serialization and window/clip lifetime during dispatch.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_legacy.h"
#include "resource.h"
#include <string.h>
#define NATIVE_WINDOWS 4096u
#define NATIVE_HANDLERS 16u
struct legacy_window {
    struct legacy_window *next;
    WindowPtr window;
    unsigned long owner;
    uint64_t client_generation;
};
struct legacy_handler { XddxBlockProc block; XddxWakeupProc wakeup; pointer data; unsigned long owner, serial; };
struct xddx_legacy {
    unsigned screens, windows, window_count, dispatch;
    unsigned sizes[XDDX_MAX_SCREENS][XDDX_LEGACY_PRIVATES];
    struct legacy_window *head;
    struct legacy_handler handlers[NATIVE_HANDLERS];
    unsigned long serial;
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
    if (!d || d->dispatch || s < 0 || index < 0 || (unsigned)index >= d->windows || bytes > 65536u) return FALSE;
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
    if (!d || d->dispatch || s < 0 || d->window_count == NATIVE_WINDOWS) return FALSE;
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
    if (!d || d->dispatch || !window) return;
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
    if (!d || !xddx_client_active(client) || !id || (id & ~(XID)0x5fffffff) ||
        CLIENT_ID(id) != (unsigned)client->index) return NULL;
    WindowPtr found = NULL;
    for (struct legacy_window *n = d->head; n; n = n->next) if (n->window->drawable.id == id) {
        /* An ambiguous borrowed ID never resolves to an arbitrary window. */
        if (found || !n->client_generation ||
            n->client_generation != xddx_client_generation((unsigned)client->index) ||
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
    if (!d || !root || !visit) return WT_STOPWALKING;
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
    return steps > NATIVE_WINDOWS * 2u ? WT_STOPWALKING : WT_WALKCHILDREN;
}
Bool RegisterBlockAndWakeupHandlers(XddxBlockProc block, XddxWakeupProc wakeup, pointer data)
{
    struct xddx_legacy *d = state(TRUE);
    if (!d || !block || !wakeup || d->serial == ~0ul) return FALSE;
    for (unsigned i = 0; i < NATIVE_HANDLERS; i++) if (!d->handlers[i].serial) {
        d->handlers[i] = (struct legacy_handler){block, wakeup, data, xddx_current->alloc_owner, ++d->serial};
        return TRUE;
    }
    return FALSE;
}
void RemoveBlockAndWakeupHandlers(XddxBlockProc block, XddxWakeupProc wakeup, pointer data)
{
    struct xddx_legacy *d = state(FALSE);
    if (d) for (unsigned i = 0; i < NATIVE_HANDLERS; i++) {
        struct legacy_handler *h = &d->handlers[i];
        if (h->serial && h->block == block && h->wakeup == wakeup && h->data == data) {
            memset(h, 0, sizeof(*h)); return;
        }
    }
}
/* Snapshot identities, not raw list pointers: removals take effect at once;
 * registrations/replacements made during dispatch start on the NEXT pass. */
static void dispatch(Bool wakeup, OSTimePtr timeout, int result, pointer mask)
{
    struct xddx_legacy *d = state(FALSE);
    if (!d || d->dispatch) return;
    unsigned long ids[NATIVE_HANDLERS];
    for (unsigned i = 0; i < NATIVE_HANDLERS; i++) ids[i] = d->handlers[i].serial;
    d->dispatch++;
    /* X server block handlers run in registration order; wakeups reverse it. */
    for (unsigned pass = 0; pass < NATIVE_HANDLERS; pass++) {
        unsigned selected = NATIVE_HANDLERS;
        for (unsigned i = 0; i < NATIVE_HANDLERS; i++) if (ids[i] &&
            (selected == NATIVE_HANDLERS || (wakeup ? ids[i] > ids[selected] : ids[i] < ids[selected]))) selected = i;
        if (selected == NATIVE_HANDLERS) break;
        struct legacy_handler h = d->handlers[selected];
        if (h.serial == ids[selected]) {
            if (wakeup) h.wakeup(h.data, result, mask); else h.block(h.data, timeout, mask);
        }
        ids[selected] = 0;
    }
    d->dispatch--;
}
void xddx_legacy_block(OSTimePtr timeout, pointer mask) { dispatch(FALSE, timeout, 0, mask); }
void xddx_legacy_wakeup(int result, pointer mask) { dispatch(TRUE, NULL, result, mask); }
Bool xddx_legacy_busy(void) { struct xddx_legacy *d = state(FALSE); return d && d->dispatch; }
void xddx_legacy_release(unsigned long owner)
{
    struct xddx_legacy *d = state(FALSE);
    if (!d || d->dispatch) return;
    for (;;) {
        struct legacy_window *n = d->head;
        while (n && owner != ~0ul && n->owner != owner) n = n->next;
        if (!n) break;
        xddx_legacy_window_fini(n->window);
    }
    for (unsigned i = 0; i < NATIVE_HANDLERS; i++) if (owner == ~0ul || d->handlers[i].owner == owner)
        memset(&d->handlers[i], 0, sizeof(d->handlers[i]));
    for (unsigned s = 0; s < XDDX_MAX_SCREENS; s++) if (owner == ~0ul || owner == s + 1) {
        memset(d->sizes[s], 0, sizeof(d->sizes[s]));
        memset(xddx_current->screens[s].screen.legacyPrivates, 0, sizeof(DevUnion) * XDDX_LEGACY_PRIVATES);
    }
}
void xddx_legacy_reset(void)
{
    struct xddx_legacy *d = state(FALSE);
    if (!d || d->dispatch) return;
    xddx_legacy_release(~0ul);
    xddx_current->legacy_dix = NULL;
    xfree(d);
}
