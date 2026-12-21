/* Native direct-GLX transport. The renderer is Mesa in the process, while
 * the original DRI module and its resources belong to this server. Each
 * proxy is an address-free reference to that renderer's completed method,
 * not a kernel GL context or a process callback. Pending creates cannot be
 * bound; failed Mesa creates explicitly roll the DRI allocation back.
 * SPDX-License-Identifier: MIT */
#include "xddx_glx_dri.h"
#include "xddx_legacy.h"
#include "xddx_dri.h"
#include "../../../../../sdk/mesa/drivers/i810/glx_wire.h"
/* fx-intelops round 10 (review r3 finding 10): a quarter of the module's
 * 64 DRM contexts (CI810_CONTEXTS) per connection, so one process cannot
 * take them from the others (32 let two connections use them all). */
#define REMOTE_CONTEXTS 16u
#define REMOTE_DRAWABLES 64u /* never exhaust the shared DIX/window tables */
struct remote;
struct proxy {
    struct proxy *next;
    struct remote *remote;
    uint32_t id, hardware;
    Bool ready, retired, is_draw;
    struct xddx_glx_context *context;
    struct xddx_glx_drawable *drawable;
    WindowRec window;
};
struct remote {
    struct remote *next;
    const void *identity;
    ScreenPtr screen;
    ClientRec client;
    struct proxy *objects, *candidate;
    unsigned op;
    uint32_t serial;
};
static struct proxy *lookup(struct remote *r, uint32_t id, Bool draw)
{
    for (struct proxy *p = r->objects; p; p = p->next)
        if (p->id == id && p->is_draw == draw && !p->retired) return p;
    return NULL;
}
static void collect(struct remote *r)
{
    struct proxy **link = &r->objects;
    while (*link) {
        struct proxy *p = *link;
        if (!p->retired) { link = &p->next; continue; }
        if (p->is_draw) {
            xddx_legacy_window_fini(&p->window);
            dixFreePrivates(p->window.devPrivates);
            p->window.devPrivates=NULL;
        }
        *link = p->next; xfree(p);
    }
}
static void *new_context(void *ctx, unsigned hw, void *shared)
{
    struct remote *r = ctx;
    struct proxy *p = r->candidate;
    if (!p || p->is_draw || r->op != CM_GLX_CONTEXT || (shared && !((struct proxy *)shared)->ready)) return NULL;
    p->hardware = hw; return p;
}
static void *new_drawable(void *ctx, unsigned hw)
{
    struct remote *r = ctx;
    struct proxy *p = r->candidate;
    if (!p || !p->is_draw || r->op != CM_GLX_DRAWABLE) return NULL;
    p->hardware = hw; return p;
}
static int destroy_context(void *ctx, void *object)
{
    struct remote *r = ctx; struct proxy *p = object;
    if (r->op != CM_GLX_CONTEXT_DESTROY && r->op != CM_GLX_EXIT) return -EBUSY;
    p->retired = TRUE; return 0;
}
static int destroy_drawable(void *ctx, void *object)
{
    struct remote *r = ctx; struct proxy *p = object;
    if (r->op != CM_GLX_DRAWABLE_DESTROY && r->op != CM_GLX_EXIT) return -EBUSY;
    p->retired = TRUE; return 0;
}
static int bind(void *ctx, void *context, void *draw, void *read)
{
    struct remote *r = ctx;
    struct proxy *c = context, *d = draw, *v = read;
    return r->op == CM_GLX_BIND && c->ready && d->ready && v->ready ? 0 : -EACCES;
}
static int unbind(void *ctx, void *context)
{
    (void)context; struct remote *r = ctx;
    return r->op == CM_GLX_UNBIND || r->op == CM_GLX_CONTEXT_DESTROY || r->op == CM_GLX_EXIT ? 0 : -EBUSY;
}
static int swap(void *ctx, void *draw)
{
    struct remote *r = ctx; struct proxy *p = draw;
    return r->op == CM_GLX_SWAP && p->ready ? 0 : -EACCES;
}
bool xddx_glx_remote_screen_busy(ScreenPtr screen)
{
    for (const struct remote *r = xddx_current ? xddx_current->glx_remotes : NULL; r; r = r->next)
        if (r->screen == screen) return true;
    return false;
}
unsigned xddx_glx_remote_references(uint32_t lo, uint32_t hi)
{
    unsigned count = 0;
    if (!xddx_current) return 0;
    for (const struct remote *r = xddx_current->glx_remotes; r; r = r->next) {
        uint32_t address = (uint32_t)(uintptr_t)r->identity;
        if (address >= lo && address < hi) count++;
    }
    return count;
}
/* The native frontend supplies X visuals for the DDX's complete staged
 * GLX list. Preserve the existing screen visuals and restore them at close. */
static int native_visuals(ScreenPtr s)
{
    xddx_glx_screen *g = &xddx_current->glx[s->myNum];
    if (g->numVisuals) return 0;
    if (g->pending <= 0 || g->pending > 256 || s->numVisuals <= 0) return -EOPNOTSUPP;
    unsigned n = (unsigned)g->pending, old = (unsigned)s->numVisuals;
    VisualPtr table = xcalloc(old + n, sizeof(*table));
    if (!table) return -ENOMEM;
    memcpy(table, s->visuals, old * sizeof(*table));
    VisualID ids[256];
    for (unsigned i = 0; i < n; i++) {
        const __GLXvisualConfig *c = &g->pGlxVisual[i];
        VisualPtr v = &table[old + i]; *v = table[0];
        ids[i] = v->vid = FakeClientID(0);
        v->class = c->class == -1 ? TrueColor : c->class;
        v->nplanes = c->bufferSize - c->alphaSize;
        v->redMask = c->redMask; v->greenMask = c->greenMask; v->blueMask = c->blueMask;
        v->offsetRed = c->redMask ? __builtin_ctzl(c->redMask) : 0;
        v->offsetGreen = c->greenMask ? __builtin_ctzl(c->greenMask) : 0;
        v->offsetBlue = c->blueMask ? __builtin_ctzl(c->blueMask) : 0;
    }
    VisualPtr previous = s->visuals; s->visuals = table; s->numVisuals = old + n;
    if (!xddx_glx_bind(s, ids, n)) { s->visuals = previous; s->numVisuals = old; xfree(table); return -EINVAL; }
    g->native_visuals = table; g->previous_visuals = previous; g->previous_visual_count = old;
    return 0;
}
int xddx_glx_remote_request(ScreenPtr screen, const void *identity, struct cm_i810_glx_wire *w, uint32_t bytes)
{
    struct xddx *owner = xddx_current;
    if (!owner || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS ||
        screen != &owner->screens[screen->myNum].screen || !identity || !w || bytes < sizeof(*w) ||
        w->config_count > 256 || bytes != sizeof(*w) + w->config_count * sizeof(struct cm_i810_glx_config) ||
        (w->config_count && w->op != CM_GLX_CONFIG) || w->version != CM_I810_GLX_VERSION) return -EINVAL;
    struct remote **link = (struct remote **)&owner->glx_remotes;
    while (*link && (*link)->identity != identity) link = &(*link)->next;
    struct remote *r = *link;
    if (xddx_resources_busy()) return -EBUSY;
    if (w->op == CM_GLX_HELLO) {
        if (r && r->screen != screen) return -EACCES;
        if (r) { w->hardware = !owner->glx[screen->myNum].pGlxVisual; w->epoch = serverGeneration; w->connection = r->serial; return 0; }
        Bool capable = FALSE;
        if (!DRIQueryDirectRenderingCapable(screen, &capable) || !capable) return -ENODEV;
        if (owner->glx[screen->myNum].pGlxVisual) {
            int visual_error = native_visuals(screen);
            if (visual_error) return visual_error;
        }
        w->hardware = !owner->glx[screen->myNum].pGlxVisual;
        if (owner->glx_remote_serial == UINT32_MAX) return -ENOSPC;
        r = xcalloc(1, sizeof(*r));
        if (!r) return -ENOMEM;
        r->identity = identity; r->screen = screen; r->serial = ++owner->glx_remote_serial;
        w->epoch = serverGeneration; w->connection = r->serial;
        for (r->client.index = 1; r->client.index < 256; r->client.index++)
            if (InitClientResources(&r->client)) break;
        if (r->client.index == 256) { xfree(r); return -ENOSPC; }
        *link = r; return 0;
    }
    if (!r) return w->op == CM_GLX_EXIT ? 0 : -EACCES;
    /* A connection's screen is part of its ownership, including EXIT. */
    if (r->screen != screen) return -EACCES;
    if (r->op) return -EBUSY;
    r->op = w->op;
    struct xddx_glx_core core = {r, new_context, destroy_context, new_drawable, destroy_drawable, bind, unbind, swap};
    struct proxy *c = lookup(r, w->context, FALSE), *d = lookup(r, w->draw, TRUE), *v = lookup(r, w->read, TRUE);
    int e = -EINVAL;
    if (w->op == CM_GLX_CONFIG) {
        xddx_glx_screen *g = &owner->glx[screen->myNum];
        const struct cm_i810_glx_config *config = (const void *)(w + 1);
        const struct xddx_hooks *hooks = owner->driver ? owner->driver->hooks : NULL;
        if (!hooks || !hooks->glx_configs_valid || !hooks->glx_configs_valid(config,w->config_count)) {
            e = -EINVAL; goto done;
        }
        if (g->pGlxVisual) { e = 0; goto done; } /* identical provider, concurrent HELLO/CONFIG */
        __GLXvisualConfig *configs = xcalloc(w->config_count, sizeof(*configs));
        void **privates = xcalloc(w->config_count, sizeof(*privates));
        if (!configs || !privates) { xfree(configs); xfree(privates); e = -ENOMEM; goto done; }
        for (uint32_t i = 0; i < w->config_count; i++) {
            /* The descriptor validates the provider set; constructing X
             * masks from its component sizes is family-neutral glue. */
            uint32_t red=config[i].red, green=config[i].green, blue=config[i].blue;
            configs[i] = (__GLXvisualConfig){.vid = (VisualID)-1, .class = TrueColor, .rgba = TRUE,
                .redSize = config[i].red, .greenSize = config[i].green, .blueSize = config[i].blue,
                .redMask = ((1ull << red)-1) << (green+blue),
                .greenMask = ((1ull << green)-1) << blue, .blueMask = (1ull << blue)-1,
                .bufferSize = red+green+blue+config[i].alpha,
                .depthSize = config[i].depth, .stencilSize = config[i].stencil, .doubleBuffer = config[i].double_buffer,
                .accumRedSize = config[i].accum_red, .accumGreenSize = config[i].accum_green,
                .accumBlueSize = config[i].accum_blue, .accumAlphaSize = config[i].accum_alpha,
                .visualRating = config[i].rating, .transparentPixel = config[i].transparent,
                .transparentRed = -1, .transparentGreen = -1, .transparentBlue = -1, .transparentAlpha = -1, .transparentIndex = -1};
        }
        g->pGlxVisual = configs; g->pVisualPriv = privates; g->pending = w->config_count; g->generation = serverGeneration;
        e = native_visuals(screen);
        if (e) { xfree(configs); xfree(privates); g->pGlxVisual = NULL; g->pVisualPriv = NULL; g->pending = 0; }
    } else if (w->op == CM_GLX_CONTEXT || w->op == CM_GLX_DRAWABLE) {
        Bool draw = w->op == CM_GLX_DRAWABLE;
        unsigned count = 0;
        for (struct proxy *p = r->objects; p; p = p->next)
            if (!p->retired && p->is_draw == draw) count++;
        if (count >= (draw ? REMOTE_DRAWABLES : REMOTE_CONTEXTS)) { e = -ENOSPC; goto done; }
        if (owner->glx_remote_serial == UINT32_MAX) { e = -ENOSPC; goto done; }
        struct proxy *share = w->share ? lookup(r, w->share, FALSE) : NULL;
        if (w->share && (!share || !share->ready)) { e = -EACCES; goto done; }
        struct proxy *p = xcalloc(1, sizeof(*p));
        if (!p) { e = -ENOMEM; goto done; }
        p->id = ++owner->glx_remote_serial; p->remote = r; p->is_draw = draw;
        r->candidate = p;
        if (!draw) {
            VisualID visual = 0;
            xddx_glx_screen *g = &owner->glx[screen->myNum];
            for (int i = 0; i < g->numVisuals; i++) {
                const __GLXvisualConfig *v = &g->pGlxVisual[i];
                if (v->rgba && v->bufferSize == 16 && v->depthSize == 16 && v->alphaSize == 0 &&
                    !v->accumRedSize && !v->accumGreenSize && !v->accumBlueSize && !v->accumAlphaSize &&
                    !!v->doubleBuffer == !!(w->format & 1u) && v->stencilSize == (int)(w->format >> 8)) { visual = v->vid; break; }
            }
            e = xddx_glx_context_create(screen, &r->client, visual, &core,
                share ? share->context : NULL, &p->context);
        } else if (!w->width || !w->height || w->width > 2048 || w->height > 2048) e = -EINVAL;
        else {
            p->window.drawable = (DrawableRec){.id = FakeClientID(r->client.index), .pScreen = screen,
                .type = DRAWABLE_WINDOW, .depth = screen->rootDepth, .bitsPerPixel = 16,
                .width = w->width, .height = w->height};
            if (!p->window.drawable.id || !xddx_legacy_window_init(&p->window)) e = -ENOMEM;
            else {
                e = xddx_glx_drawable_create(screen, &r->client, &p->window.drawable, &core, &p->drawable);
                if (e) xddx_legacy_window_fini(&p->window);
            }
        }
        r->candidate = NULL;
        if (e) {
            if (draw) dixFreePrivates(p->window.devPrivates);
            xfree(p);
        }
        else {
            p->next = r->objects; r->objects = p; w->hardware = p->hardware;
            if (draw) w->draw = p->id; else w->context = p->id;
        }
    } else if (w->op == CM_GLX_CONTEXT_COMMIT) { if (c && !c->ready) { c->ready = TRUE; e = 0; } }
    else if (w->op == CM_GLX_DRAWABLE_COMMIT) { if (d && !d->ready) { d->ready = TRUE; e = 0; } }
    else if (w->op == CM_GLX_CONTEXT_DESTROY) { if (c) e = xddx_glx_context_destroy(&r->client, c->context); }
    else if (w->op == CM_GLX_DRAWABLE_DESTROY) { if (d) e = xddx_glx_drawable_destroy(&r->client, d->drawable); }
    else if (w->op == CM_GLX_BIND) { if (c && d && v) e = xddx_glx_make_current(&r->client, c->context, d->drawable, v->drawable); }
    else if (w->op == CM_GLX_UNBIND) { if (c) e = xddx_glx_lose_current(&r->client, c->context); }
    else if (w->op == CM_GLX_SWAP) { if (d) e = xddx_glx_swap(&r->client, d->drawable); }
    else if (w->op == CM_GLX_EXIT) {
        e = xddx_glx_client_close(&r->client);
        if (!e) {
            collect(r); FreeClientResources(&r->client);
            if (xddx_client_active(&r->client) || xddx_client_closing(&r->client)) { e = -EBUSY; goto done; }
            *link = r->next; xfree(r); return 0;
        }
    }
done:
    r->op = 0; collect(r); return e;
}
