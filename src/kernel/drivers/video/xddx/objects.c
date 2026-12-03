/* Object lifetime glue for the pinned DIX/FB compilation views.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_gc.h"

struct xddx_pixmap_node {
    struct xddx_pixmap_node *next;
    PixmapPtr pixmap;
};
static unsigned long serial_number;
CallbackListPtr FlushCallback; /* DIX callback manager owns/clears the list */

void *xddx_global_alloc(unsigned long bytes, int zero)
{
    if (!xddx_current) return NULL;
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = 0;
    void *p = xddx_alloc(bytes, zero);
    xddx_current->alloc_owner = owner;
    return p;
}
void *xddx_global_realloc(void *old, unsigned long bytes)
{
    if (!xddx_current) return NULL;
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = 0;
    void *p = xddx_realloc(old, bytes);
    xddx_current->alloc_owner = owner;
    return p;
}
unsigned long xddx_next_serial(void)
{
    /* include/gc.h NEXT_SERIAL_NUMBER, pinned X server 1.7.7. */
    return ++serial_number > (1UL << 28) ? (serial_number = 1) : serial_number;
}
int xddx_bits_per_pixel(int depth)
{
    /* Native server formats, matching PixmapBytePad's existing table. */
    switch (depth) {
    case 1: return 1;
    case 4: case 8: return 8;
    case 15: case 16: return 16;
    case 24: case 32: return 32;
    default: return 0;
    }
}
Bool xddx_pixmap_track(PixmapPtr pixmap, ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 ||
        screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    if (screen != &s->screen) return FALSE;
    struct xddx_pixmap_node *node = xcalloc(1, sizeof(*node));
    if (!node) return FALSE;
    node->pixmap = pixmap;
    node->next = s->pixmaps;
    s->pixmaps = node;
    return TRUE;
}
Bool xddx_pixmap_untrack(PixmapPtr pixmap)
{
    ScreenPtr screen = pixmap->drawable.pScreen;
    if (!xddx_current || !screen || screen->myNum < 0 ||
        screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    struct xddx_pixmap_node **link = &xddx_current->screens[screen->myNum].pixmaps;
    while (*link) {
        struct xddx_pixmap_node *node = *link;
        if (node->pixmap == pixmap) {
            *link = node->next;
            xfree(node);
            return TRUE;
        }
        link = &node->next;
    }
    return FALSE;
}
Bool xddx_pixmap_tracked(PixmapPtr pixmap)
{
    if (!xddx_current || !pixmap) return FALSE;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        struct xddx_screen *s = &xddx_current->screens[i];
        if (s->scrn && pixmap == &s->screen.pixmap) return TRUE;
        for (struct xddx_pixmap_node *n = s->pixmaps; n; n = n->next)
            if (n->pixmap == pixmap) return TRUE;
    }
    return FALSE;
}
void xddx_objects_screen_fini(ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 ||
        screen->myNum >= (int)XDDX_MAX_SCREENS) return;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    if (screen != &s->screen) return;
    if (xddx_exa_access_active(screen)) {
        if (!xddx_current->fault) xddx_current->fault = "xddx_cleanup_during_cpu_access";
        return;
    }
    DRI2CloseScreen(screen);
    /* fx-gpumerge round 4 (lead decision 5): DRI2 records DRI2CloseScreen
     * retained (a latched fault, a swap still held) name pixmaps of this
     * screen; the generation's pixmaps stay until it can close, as above. */
    if (s->dri2) {
        if (!xddx_current->fault) xddx_current->fault = "xddx_cleanup_with_dri2_retained";
        return;
    }
    xddx_gc_screen_fini(screen);
    /* End of the stopped generation invalidates all client references. */
    screen->pScratchPixmap = NULL;
    while (s->pixmaps) {
        PixmapPtr pixmap = s->pixmaps->pixmap;
        pixmap->refcnt = 1;
        screen->DestroyPixmap(pixmap);
    }
    xddx_exa_screen_private_fini(screen);
    if (xddx_render_screen_fini) xddx_render_screen_fini(screen); /* fx-r300 c20 */
    dixFreePrivates(screen->pixmap.devPrivates);
    screen->pixmap.devPrivates = NULL;
    dixFreePrivates(screen->devPrivates);
    screen->devPrivates = NULL;
}
void xddx_objects_reset(void)
{
    /* All object deletion callbacks must finish before their keys reset. */
    (void)dixResetPrivates();
    InitCallbackManager();
    serial_number = 0;
}
