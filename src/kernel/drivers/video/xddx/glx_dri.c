/* Native representation of xorg-server 1.7.7 glx/glxdri.c's context and
 * drawable hooks (219-258, 287-327, 613-740). DRICreate/Destroy calls are
 * the whole upstream DRI module. The mandatory core callbacks belong to
 * the frontend's Mesa provider; the kernel never invents a GL context.
 * Unlike the socket server, native core destruction may refuse a busy
 * GPU: records and borrowed drawables survive for retry.
 * SPDX-License-Identifier: MIT */
#include "xddx_glx_dri.h"
#include "xddx_dri.h"
#include "xddx_legacy.h"
struct xddx_glx_context {
    struct xddx_glx_context *next;
    ScreenPtr screen;
    ClientPtr client;
    uint64_t generation;
    XID id;
    struct xddx_glx_core core;
    void *object;
    struct xddx_glx_drawable *draw, *read;
};
struct xddx_glx_drawable {
    struct xddx_glx_drawable *next;
    ScreenPtr screen;
    ClientPtr client;
    uint64_t generation;
    DrawablePtr drawable;
    XID id;
    struct xddx_glx_core core;
    void *object;
};
static xddx_glx_screen *state(ScreenPtr screen)
{
    struct xddx *p = xddx_current;
    return p && screen && screen->myNum >= 0 && screen->myNum < (int)XDDX_MAX_SCREENS &&
        screen == &p->screens[screen->myNum].screen && p->glx[screen->myNum].generation == serverGeneration
        ? &p->glx[screen->myNum] : NULL;
}
/* DRI2's lookup owns DRI2 windows. Historical DRI1 windows are registered
 * in the native DIX window table and retain their authenticated client. */
static int resolve(DrawablePtr *out, XID id, ClientPtr client)
{
    if (dixLookupDrawable(out, id, client, 0, DixReadAccess) == Success) return Success;
    WindowPtr window = xddx_legacy_lookup(id, client);
    *out = window ? &window->drawable : NULL;
    return window ? Success : 9; /* X.h BadDrawable */
}
static Bool client_live(ClientPtr c)
{ return xddx_client_active(c) || xddx_client_closing(c); }
static Bool core_valid(const struct xddx_glx_core *c)
{
    return c && c->create_context && c->destroy_context && c->create_drawable && c->destroy_drawable &&
        c->bind && c->unbind && c->swap;
}
static Bool same_core(const struct xddx_glx_core *a, const struct xddx_glx_core *b)
{
    return a->ctx == b->ctx && a->create_context == b->create_context &&
        a->destroy_context == b->destroy_context && a->create_drawable == b->create_drawable &&
        a->destroy_drawable == b->destroy_drawable && a->bind == b->bind && a->unbind == b->unbind && a->swap == b->swap;
}
static unsigned in_module(const void *p, uint32_t lo, uint32_t hi)
{
    uint32_t address = (uint32_t)(uintptr_t)p; /* kernel addresses are 32 bit */
    return p && address >= lo && address < hi;
}
static unsigned core_references(const struct xddx_glx_core *c, uint32_t lo, uint32_t hi)
{
    const void *roots[] = {c->ctx, c->create_context, c->destroy_context,
        c->create_drawable, c->destroy_drawable, c->bind, c->unbind, c->swap};
    unsigned n = 0;
    for (unsigned i = 0; i < sizeof(roots) / sizeof(*roots); i++) n += in_module(roots[i], lo, hi);
    return n;
}
unsigned xddx_glx_references(uint32_t lo, uint32_t hi)
{
    if (!xddx_current) return 0;
    unsigned n = xddx_glx_remote_references(lo, hi);
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        const xddx_glx_screen *g = &xddx_current->glx[i];
        for (const struct xddx_glx_context *c = g->contexts; c; c = c->next) {
            /* A retained root inside the module is enough to veto unload;
             * never inspect that module's storage during the dry-run scan. */
            if (in_module(c, lo, hi)) { n++; break; }
            n += core_references(&c->core, lo, hi) + in_module(c->object, lo, hi) +
                in_module(c->screen, lo, hi) + in_module(c->client, lo, hi) +
                in_module(c->draw, lo, hi) + in_module(c->read, lo, hi);
        }
        for (const struct xddx_glx_drawable *d = g->drawables; d; d = d->next) {
            if (in_module(d, lo, hi)) { n++; break; }
            n += core_references(&d->core, lo, hi) + in_module(d->object, lo, hi) +
                in_module(d->screen, lo, hi) + in_module(d->client, lo, hi) + in_module(d->drawable, lo, hi);
        }
    }
    return n;
}
static struct xddx_glx_context *context(ClientPtr client, const struct xddx_glx_context *token)
{
    if (!client_live(client) || !xddx_current) return NULL;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++)
        for (struct xddx_glx_context *c = xddx_current->glx[i].contexts; c; c = c->next)
            if (c == token && c->client == client && c->generation == xddx_client_generation(client->index)) return c;
    return NULL;
}
static struct xddx_glx_drawable *drawable(ClientPtr client, const struct xddx_glx_drawable *token)
{
    if (!client_live(client) || !xddx_current) return NULL;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++)
        for (struct xddx_glx_drawable *d = xddx_current->glx[i].drawables; d; d = d->next)
            if (d == token && d->client == client && d->generation == xddx_client_generation(client->index)) return d;
    return NULL;
}
int xddx_glx_context_create(ScreenPtr s, ClientPtr client, VisualID vid, const struct xddx_glx_core *core,
                            struct xddx_glx_context *share, struct xddx_glx_context **out)
{
    if (!out) return -EINVAL;
    *out = NULL;
    xddx_glx_screen *g = state(s);
    if (!g || !xddx_client_active(client) || !core_valid(core)) return -EINVAL;
    if (g->busy) return -EBUSY;
    if (share && (!context(client, share) || share->screen != s || !same_core(core, &share->core))) return -EACCES;
    Bool allowed = FALSE, capable = FALSE;
    for (int i = 0; i < g->numVisuals; i++) if (g->pGlxVisual[i].vid == vid) allowed = TRUE;
    VisualPtr visual = NULL;
    for (int i = 0; i < s->numVisuals; i++) if (s->visuals[i].vid == vid) visual = &s->visuals[i];
    if (!allowed || !visual || !DRIQueryDirectRenderingCapable(s, &capable) || !capable) return -EOPNOTSUPP;
    struct xddx_glx_context *c = xcalloc(1, sizeof(*c));
    if (!c) return -ENOMEM;
    c->id = FakeClientID(0);
    drm_context_t hw = 0;
    g->busy = 1;
    if (!c->id || !DRICreateContext(s, visual, c->id, &hw)) { g->busy = 0; xfree(c); return -ENOMEM; }
    c->object = core->create_context(core->ctx, hw, share ? share->object : NULL);
    if (!c->object) {
        DRIDestroyContext(s, c->id); g->busy = 0; xfree(c); return -ENOMEM;
    }
    c->screen = s; c->client = client; c->generation = xddx_client_generation(client->index); c->core = *core;
    c->next = g->contexts; g->contexts = c; g->busy = 0; *out = c;
    return 0;
}
int xddx_glx_lose_current(ClientPtr client, struct xddx_glx_context *token)
{
    struct xddx_glx_context *c = context(client, token);
    if (!c) return -EACCES;
    xddx_glx_screen *g = state(c->screen);
    if (!g || g->busy) return -EBUSY;
    if (!c->draw && !c->read) return 0;
    g->busy = 1;
    int e = c->core.unbind(c->core.ctx, c->object);
    if (!e) c->draw = c->read = NULL;
    g->busy = 0; return e;
}
int xddx_glx_context_destroy(ClientPtr client, struct xddx_glx_context *token)
{
    struct xddx_glx_context *c = context(client, token);
    if (!c) return -EACCES;
    int e = xddx_glx_lose_current(client, c);
    if (e) return e;
    xddx_glx_screen *g = state(c->screen);
    g->busy = 1;
    e = c->core.destroy_context(c->core.ctx, c->object);
    if (!e) {
        DRIDestroyContext(c->screen, c->id);
        struct xddx_glx_context **link = &g->contexts;
        while (*link != c) link = &(*link)->next;
        *link = c->next; xfree(c);
    }
    g->busy = 0; return e;
}
int xddx_glx_drawable_create(ScreenPtr s, ClientPtr client, DrawablePtr draw, const struct xddx_glx_core *core,
                             struct xddx_glx_drawable **out)
{
    if (!out) return -EINVAL;
    *out = NULL;
    xddx_glx_screen *g = state(s);
    if (!g || !xddx_client_active(client) || !core_valid(core) || !draw || draw->pScreen != s ||
        draw->type != DRAWABLE_WINDOW) return -EINVAL;
    if (g->busy) return -EBUSY;
    DrawablePtr resolved = NULL;
    Bool capable = FALSE;
    if (!DRIQueryDirectRenderingCapable(s, &capable) || !capable) return -EOPNOTSUPP;
    if (resolve(&resolved, draw->id, client) != Success || resolved != draw) return -EACCES;
    struct xddx_glx_drawable *d = xcalloc(1, sizeof(*d));
    if (!d) return -ENOMEM;
    drm_drawable_t hw = 0;
    g->busy = 1;
    if (!DRICreateDrawable(s, serverClient, draw, &hw)) { g->busy = 0; xfree(d); return -ENOMEM; }
    d->object = core->create_drawable(core->ctx, hw);
    if (!d->object) { DRIDestroyDrawable(s, serverClient, draw); g->busy = 0; xfree(d); return -ENOMEM; }
    d->screen = s; d->client = client; d->generation = xddx_client_generation(client->index);
    d->drawable = draw; d->id = draw->id; d->core = *core;
    d->next = g->drawables; g->drawables = d; g->busy = 0; *out = d;
    return 0;
}
int xddx_glx_drawable_destroy(ClientPtr client, struct xddx_glx_drawable *token)
{
    struct xddx_glx_drawable *d = drawable(client, token);
    if (!d) return -EACCES;
    xddx_glx_screen *g = state(d->screen);
    if (!g || g->busy) return -EBUSY;
    for (struct xddx_glx_context *c = g->contexts; c; c = c->next)
        if (c->draw == d || c->read == d) return -EBUSY;
    g->busy = 1;
    int e = d->core.destroy_drawable(d->core.ctx, d->object);
    if (!e) {
        /* DestroyWindow may already have removed the DRI private. Resolve
         * the XID before dereferencing borrowed window storage. */
        DrawablePtr live = NULL;
        if (resolve(&live, d->id, d->client) == Success && live == d->drawable)
            DRIDestroyDrawable(d->screen, serverClient, live);
        struct xddx_glx_drawable **link = &g->drawables;
        while (*link != d) link = &(*link)->next;
        *link = d->next; xfree(d);
    }
    g->busy = 0; return e;
}
int xddx_glx_make_current(ClientPtr client, struct xddx_glx_context *token, struct xddx_glx_drawable *draw,
                          struct xddx_glx_drawable *read)
{
    struct xddx_glx_context *c = context(client, token);
    struct xddx_glx_drawable *d = drawable(client, draw), *r = drawable(client, read);
    if (!c || !d || !r || c->screen != d->screen || c->screen != r->screen ||
        !same_core(&c->core, &d->core) || !same_core(&c->core, &r->core)) return -EACCES;
    DrawablePtr live = NULL;
    if (resolve(&live, d->id, client) != Success || live != d->drawable ||
        resolve(&live, r->id, client) != Success || live != r->drawable) return -ENODEV;
    xddx_glx_screen *g = state(c->screen);
    if (!g || g->busy) return -EBUSY;
    g->busy = 1;
    int e = c->core.bind(c->core.ctx, c->object, d->object, r->object);
    if (!e) { c->draw = d; c->read = r; }
    g->busy = 0; return e;
}
int xddx_glx_swap(ClientPtr client, struct xddx_glx_drawable *token)
{
    struct xddx_glx_drawable *d = drawable(client, token);
    if (!d) return -EACCES;
    DrawablePtr live = NULL;
    if (resolve(&live, d->id, client) != Success || live != d->drawable) return -ENODEV;
    xddx_glx_screen *g = state(d->screen);
    if (!g || g->busy) return -EBUSY;
    g->busy = 1;
    int e = d->core.swap(d->core.ctx, d->object);
    g->busy = 0; return e;
}
int xddx_glx_client_close(ClientPtr client)
{
    if (!xddx_current) return 0;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        xddx_glx_screen *g = &xddx_current->glx[i];
        if (g->busy) return -EBUSY;
        struct xddx_glx_context *c = g->contexts;
        while (c) { struct xddx_glx_context *next = c->next;
            if (c->client == client) { int e = xddx_glx_context_destroy(client, c); if (e) return e; }
            c = next;
        }
        struct xddx_glx_drawable *d = g->drawables;
        while (d) { struct xddx_glx_drawable *next = d->next;
            if (d->client == client) { int e = xddx_glx_drawable_destroy(client, d); if (e) return e; }
            d = next;
        }
    }
    return 0;
}
bool xddx_glx_screen_busy(ScreenPtr screen)
{
    xddx_glx_screen *g = state(screen);
    return xddx_glx_remote_screen_busy(screen) ||
           (g && (g->busy || g->contexts || g->drawables));
}
