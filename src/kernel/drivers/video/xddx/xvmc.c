/* Whole pinned X.Org 1.7.7 XvMC bridge/extension on native DIX resources.
 * Platform glue supplies authority, borrowed XVideo ports and failure bounds.
 * No decoder, register sequence or client MMIO mapping is implemented here.
 * SPDX-License-Identifier: MIT */
#include "xddx_xvmc.h"
#include "xddx_objects.h"
#include "xddx_protocol.h"
#include "resource.h"
#include "X11/extensions/Xv.h"
#include "X11/extensions/XvMC.h"
#include "X11/extensions/Xvproto.h"
#include "X11/extensions/XvMCproto.h"
#include <string.h>
#include "gen/xvdix.h.inc"
#include "xf86xvpriv.h"
#include "xf86xvmc.h"

/* include/protocol-versions.h in the same pinned 1.7.7 server. */
#define SERVER_XVMC_MAJOR_VERSION 1
#define SERVER_XVMC_MINOR_VERSION 1
#define bytes_to_int32(n) (((n) + 3) >> 2)
#define DixReadAccess (1u << 0)
#define DixUseAccess (1u << 24)
#define DixDestroyAccess (1u << 2)
#define BadIDChoice 14

struct xddx_xvmc_server {
    unsigned long context_type, surface_type, subpicture_type, port_type;
    int request, event, error;
};
enum native_resource_kind { NATIVE_CONTEXT, NATIVE_SURFACE, NATIVE_SUBPICTURE };
/* A context outlives its DIX name while children hold references. Keep its
 * retirement record until the original final-reference destructor runs. */
struct native_resource {
    struct native_resource *next;
    pointer ticket, value;
    enum native_resource_kind kind;
    bool retiring, destroyed;
};
struct xddx_xvmc_screen {
    xddx_xvmc_authorize authorize;
    void *ctx;
    uint64_t generation;
    unsigned live;
    bool checking;
    struct native_resource *resources;
    XvScreenRec xv;
    XvPortRecPrivatePtr *privates;
};
static int native_xv_key;
#define XF86XvScreenKey (&native_xv_key)
#define XvMCRTContext (xddx_current->xvmc->context_type)
#define XvMCRTSurface (xddx_current->xvmc->surface_type)
#define XvMCRTSubpicture (xddx_current->xvmc->subpicture_type)
#define XvMCReqCode (xddx_current->xvmc->request)
#define XvMCEventBase (xddx_current->xvmc->event)
#define XvMCErrorBase (xddx_current->xvmc->error)

static struct xddx_screen *native_screen(ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS)
        return NULL;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    return &s->screen == screen && s->scrn && s->scrn->pScreen == screen ? s : NULL;
}
int xddx_xvmc_rebind(ScreenPtr screen,uint64_t old,uint64_t next)
{
    struct xddx_screen *s=native_screen(screen);
    if (!s || !next || xddx_current->state!=XDDX_AWAY || !s->dri1_vt_retained ||
        s->scrn->vtSema || xddx_current->fault || xddx_current->fault_hold ||
        xddx_xvmc_transition_busy(screen)) return -16;
    if (!s->xvmc) return 0;
    if (s->xvmc->generation!=old) return -116;
    s->xvmc->generation=next;
    return 0;
}
static Bool native_ready(ScreenPtr screen, Bool retirement)
{
    struct xddx_screen *s = native_screen(screen);
    struct xddx_xvmc_screen *m = s ? s->xvmc : NULL;
    if (!m || m->checking || xddx_current->fault || xddx_current->fault_hold ||
        xddx_current->state == XDDX_BORROWED_3D) return FALSE;
    m->checking = true;
    Bool ok = m->authorize(m->ctx, m->generation, retirement);
    /* A driver's private quarantine can outlive clearing the transport
     * fault. The established owner-retirement proof remains authoritative. */
    if (ok && retirement && XDDX_HOOK(release_ready)) ok = XDDX_HOOK(release_ready)(s->scrn);
    m->checking = false;
    return ok && !xddx_current->fault && !xddx_current->fault_hold;
}
static Bool native_retire_ready(ScreenPtr screen) { return native_ready(screen, TRUE); }
static unsigned native_live(ScreenPtr screen)
{ struct xddx_screen *s = native_screen(screen); return s && s->xvmc ? s->xvmc->live : 0; }
static struct native_resource *native_record(ScreenPtr screen, pointer value)
{
    struct xddx_screen *s = native_screen(screen);
    struct native_resource *r = s && s->xvmc ? s->xvmc->resources : NULL;
    while (r && r->value != value) r = r->next;
    return r;
}
static void native_retired(ScreenPtr screen, pointer value)
{
    struct xddx_screen *s = native_screen(screen);
    if (!s || !s->xvmc) return;
    struct native_resource **link = &s->xvmc->resources;
    while (*link && (*link)->value != value) link = &(*link)->next;
    if (*link) {
        struct native_resource *r = *link;
        *link = r->next;
        xfree(r);
        if (s->xvmc->live) s->xvmc->live--;
    }
}
static Bool native_destroy(ScreenPtr, pointer, enum native_resource_kind);

static Bool native_context_guard(pointer value, XID id)
{
    (void)id;
    XvMCContextPtr p = value;
    return native_retire_ready(p->pScreen) &&
        (p->refcnt > 1 || native_destroy(p->pScreen, p, NATIVE_CONTEXT));
}
static Bool native_surface_guard(pointer value, XID id)
{
    (void)id;
    XvMCContextPtr p = ((XvMCSurfacePtr)value)->context;
    return native_retire_ready(p->pScreen) && native_destroy(p->pScreen, value, NATIVE_SURFACE) &&
        (p->refcnt > 1 || native_destroy(p->pScreen, p, NATIVE_CONTEXT));
}
static Bool native_subpicture_guard(pointer value, XID id)
{
    (void)id;
    XvMCContextPtr p = ((XvMCSubpicturePtr)value)->context;
    return native_retire_ready(p->pScreen) && native_destroy(p->pScreen, value, NATIVE_SUBPICTURE) &&
        (p->refcnt > 1 || native_destroy(p->pScreen, p, NATIVE_CONTEXT));
}
static Bool native_initialized(ScreenPtr);

static int native_lookup(pointer *out, XID id, RESTYPE type, ClientPtr client, Mask access)
{
    if (out) *out = NULL;
    if (!out || !xddx_current || !xddx_current->xvmc || !xddx_client_active(client)) return BadAccess;
    if (type != xddx_current->xvmc->port_type && CLIENT_ID(id) != (unsigned)client->index)
        return BadAccess;
    if (access != DixReadAccess && access != DixUseAccess && access != DixDestroyAccess) return BadAccess;
    pointer value = LookupIDByType(id, type);
    if (!value) return BadValue;
    ScreenPtr screen;
    if (type == xddx_current->xvmc->port_type) screen = ((XvPortPtr)value)->pAdaptor->pScreen;
    else if (type == XvMCRTContext) screen = ((XvMCContextPtr)value)->pScreen;
    else if (type == XvMCRTSurface) screen = ((XvMCSurfacePtr)value)->context->pScreen;
    else if (type == XvMCRTSubpicture) screen = ((XvMCSubpicturePtr)value)->context->pScreen;
    else return BadAccess;
    if (!native_initialized(screen) || !native_ready(screen, access == DixDestroyAccess)) return BadAccess;
    if (type != xddx_current->xvmc->port_type) {
        struct native_resource *r = native_record(screen, value);
        if (!r || (r->retiring && access != DixDestroyAccess)) return BadAccess;
    }
    *out = value;
    return Success;
}
#define dixLookupResourceByType native_lookup
#undef VALIDATE_XV_PORT
#define VALIDATE_XV_PORT(id, port, access) do { \
    int rc = native_lookup((pointer *)&(port), (id), xddx_current->xvmc->port_type, client, (access)); \
    if (rc != Success) return rc; \
} while (0)

static pointer native_reserve(ClientPtr client, XID id, RESTYPE type, ScreenPtr screen)
{
    if (!LegalNewID(id, client) || !native_ready(screen, FALSE)) return NULL;
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = screen->myNum + 1;
    struct native_resource *r = xcalloc(1, sizeof(*r));
    if (r) {
        r->kind = type == XvMCRTContext ? NATIVE_CONTEXT :
            type == XvMCRTSurface ? NATIVE_SURFACE : NATIVE_SUBPICTURE;
        r->ticket = xddx_resource_reserve(id, type);
        if (!r->ticket) { xfree(r); r = NULL; }
    }
    xddx_current->alloc_owner = owner;
    return r;
}
static void native_cancel(pointer ticket)
{
    struct native_resource *r = ticket;
    if (r && xddx_resource_cancel(r->ticket)) xfree(r);
}
static Bool native_commit(pointer ticket, pointer value, ScreenPtr screen)
{
    struct native_resource *r = ticket;
    if (!r || !xddx_resource_commit(r->ticket, value)) {
        if (!xddx_current->fault) xddx_current->fault = "xvmc_resource_commit";
        return FALSE; /* retain reservation/backing on an impossible reentry */
    }
    r->ticket = NULL;
    r->value = value;
    r->next = native_screen(screen)->xvmc->resources;
    native_screen(screen)->xvmc->resources = r;
    native_screen(screen)->xvmc->live++;
    return TRUE;
}
static Bool native_reply(ClientPtr client, void *reply, unsigned bytes, int dwords, CARD32 *data, XID id)
{
    if (xddx_current->fault || xddx_current->fault_hold ||
        dwords < 0 || (unsigned)dwords > (65536u - bytes) / 4u || (dwords && !data) ||
        WriteToClient(client, bytes, reply) < 0 ||
        (dwords && WriteToClient(client, (unsigned)dwords * 4u, (char *)data) < 0)) {
        FreeResource(id, RT_NONE); /* guard retains it if retirement is unsafe */
        return FALSE;
    }
    return TRUE;
}
static Bool native_dispatch_ready(ClientPtr client)
{
    if (!xddx_current || xddx_current->state != XDDX_ACTIVE || !xddx_client_active(client)) return FALSE;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++)
        if (native_initialized(&xddx_current->screens[i].screen) &&
            native_ready(&xddx_current->screens[i].screen, FALSE)) return TRUE;
    return FALSE;
}
static Bool native_extension_init(void);
static void native_drop_ports(ScreenPtr);
#include "gen/xvmc.c.inc"
#include "gen/xf86xvmc.c.inc"

/* Run the original void driver callback while DIX still owns the name and
 * client. Its native fault contract is checked before references can fall.
 * A completed child stays marked if its final context fails afterwards. */
static Bool native_destroy(ScreenPtr screen, pointer value, enum native_resource_kind kind)
{
    struct native_resource *r = native_record(screen, value);
    XvMCScreenPtr priv = XVMC_GET_PRIVATE(screen);
    if (!r || r->kind != kind || !priv) return FALSE;
    if (r->destroyed) return TRUE;
    if (!native_retire_ready(screen)) return FALSE;
    r->retiring = true;
    if (kind == NATIVE_CONTEXT) {
        XvMCContextPtr p = value;
        if (p->refcnt != 1) return FALSE;
        /* The upstream callback observes the final-reference count. Restore
         * it until the original resource destructor commits that decrement. */
        p->refcnt = 0;
        priv->adaptors[p->adapt_num].DestroyContext(p);
        p->refcnt = 1;
    } else if (kind == NATIVE_SURFACE) {
        XvMCSurfacePtr p = value;
        priv->adaptors[p->context->adapt_num].DestroySurface(p);
    } else {
        XvMCSubpicturePtr p = value;
        priv->adaptors[p->context->adapt_num].DestroySubpicture(p);
    }
    if (xddx_current->fault || xddx_current->fault_hold) return FALSE;
    r->destroyed = true;
    /* A lease may change after successful destruction. Retain the name,
     * but remember completion before checking that postcondition. */
    return native_retire_ready(screen);
}

/* The actual service exists, but an owner must bind before ScreenInit. */
XvMCScreenInitProcPtr XvMCScreenInitProc = XvMCScreenInit;
static Bool native_initialized(ScreenPtr screen)
{
    struct xddx_screen *s = native_screen(screen);
    return s && s->xvmc && dixLookupPrivate(&screen->devPrivates, XvMCScreenKey) &&
        dixLookupPrivate(&screen->devPrivates, XF86XvMCScreenKey);
}

static Bool native_extension_init(void)
{
    XvMCExtensionInit();
    return CheckExtension(XvMCName) && XvMCRTContext && XvMCRTSurface && XvMCRTSubpicture &&
        xddx_resource_guard(XvMCRTContext, native_context_guard) &&
        xddx_resource_guard(XvMCRTSurface, native_surface_guard) &&
        xddx_resource_guard(XvMCRTSubpicture, native_subpicture_guard) &&
        xddx_extension_enable(XvMCName);
}
/* A port resource borrows an array element; removing its name releases no
 * DDX/GPU allocation. native_drop_ports owns the arrays, and the original
 * XVideo DDX retains its per-port data until its own screen teardown. */
static int native_port_destroy(pointer value, XID id) { (void)value; (void)id; return Success; }
static Bool native_port_guard(pointer value, XID id)
{ (void)id; ScreenPtr p = ((XvPortPtr)value)->pAdaptor->pScreen; return !native_live(p) && native_retire_ready(p); }
static void native_drop_ports(ScreenPtr screen)
{
    struct xddx_screen *s = native_screen(screen);
    struct xddx_xvmc_screen *m = s ? s->xvmc : NULL;
    if (!m || m->live) return;
    /* No array may disappear until every borrowed port resource is gone. */
    for (int i = 0; i < m->xv.nAdaptors; i++) {
        XvAdaptorPtr a = &m->xv.pAdaptors[i];
        for (int j = 0; j < a->nPorts; j++) if (a->pPorts[j].id) {
            FreeResource(a->pPorts[j].id, RT_NONE);
            if (LookupIDByType(a->pPorts[j].id, xddx_current->xvmc->port_type)) return;
            a->pPorts[j].id = 0;
        }
    }
    for (int i = 0; i < m->xv.nAdaptors; i++) {
        XvAdaptorPtr a = &m->xv.pAdaptors[i];
        xfree(a->pPorts); xfree(m->privates[i]);
    }
    xfree(m->privates); xfree(m->xv.pAdaptors);
    m->privates = NULL; m->xv.pAdaptors = NULL; m->xv.nAdaptors = 0;
    dixSetPrivate(&screen->devPrivates, XF86XvScreenKey, NULL);
}
static Bool native_prepare_ports(ScreenPtr screen)
{
    struct xddx_screen *s = native_screen(screen);
    if (!s || !native_ready(screen, FALSE) || s->adaptor_count <= 0 || s->adaptor_count > 64 || !s->adaptors)
        return FALSE;
    struct xddx_xvmc_screen *m = s->xvmc;
    if (m->xv.pAdaptors) return FALSE;
    if (!xddx_current->xvmc->port_type) {
        xddx_current->xvmc->port_type = CreateNewResourceType(native_port_destroy);
        if (!xddx_current->xvmc->port_type ||
            !xddx_resource_guard(xddx_current->xvmc->port_type, native_port_guard)) return FALSE;
    }
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = screen->myNum + 1;
    m->xv.pAdaptors = xcalloc(s->adaptor_count, sizeof(XvAdaptorRec));
    m->privates = xcalloc(s->adaptor_count, sizeof(*m->privates));
    if (!m->xv.pAdaptors || !m->privates) goto fail;
    m->xv.nAdaptors = s->adaptor_count;
    for (int i = 0; i < s->adaptor_count; i++) {
        XF86VideoAdaptorPtr a = s->adaptors[i]; XvAdaptorPtr v = &m->xv.pAdaptors[i];
        if (!a || !a->name || a->nPorts <= 0 || a->nPorts > 4096 || !a->pPortPrivates) goto fail;
        v->name = a->name; v->pScreen = screen;
        v->pPorts = xcalloc(a->nPorts, sizeof(XvPortRec));
        m->privates[i] = xcalloc(a->nPorts, sizeof(XvPortRecPrivate));
        if (!v->pPorts || !m->privates[i]) goto fail;
        v->nPorts = a->nPorts;
        for (int j = 0; j < a->nPorts; j++) {
            XvPortPtr p = &v->pPorts[j]; p->pAdaptor = v;
            m->privates[i][j].pScrn = s->scrn; m->privates[i][j].DevPriv = a->pPortPrivates[j];
            p->devPriv.ptr = &m->privates[i][j];
            XID id = FakeClientID(0);
            if (!id || !AddResource(id, xddx_current->xvmc->port_type, p)) goto fail;
            p->id = id;
        }
    }
    if (!dixSetPrivate(&screen->devPrivates, XF86XvScreenKey, &m->xv)) goto fail;
    xddx_current->alloc_owner = owner; return TRUE;
fail:
    xddx_current->alloc_owner = owner; native_drop_ports(screen); return FALSE;
}
Bool xf86XvMCScreenInit(ScreenPtr screen, int count, XF86MCAdaptorPtr *adaptors)
{
    if (!native_screen(screen) || !native_ready(screen, FALSE) || count <= 0 || count > 64 || !adaptors ||
        dixLookupPrivate(&screen->devPrivates, XF86XvMCScreenKey) ||
        dixLookupPrivate(&screen->devPrivates, XvMCScreenKey)) return FALSE;
    for (int i = 0; i < count; i++) {
        XF86MCAdaptorPtr a = adaptors[i];
        if (!a || !a->name || !a->CreateContext || !a->DestroyContext || !a->CreateSurface ||
            !a->DestroySurface ||
            a->num_surfaces <= 0 || a->num_surfaces > 256 || !a->surfaces ||
            a->num_subpictures < 0 || a->num_subpictures > 256 ||
            (a->num_subpictures && (!a->subpictures || !a->CreateSubpicture || !a->DestroySubpicture))) return FALSE;
        for (int j = 0; j < a->num_surfaces; j++) {
            XF86MCSurfaceInfoPtr f = a->surfaces[j];
            if (!f || !f->max_width || !f->max_height ||
                (f->compatible_subpictures && (f->compatible_subpictures->num_xvimages < 0 ||
                 f->compatible_subpictures->num_xvimages > a->num_subpictures ||
                 (f->compatible_subpictures->num_xvimages && !f->compatible_subpictures->xvimage_ids)))) return FALSE;
        }
        for (int j = 0; j < a->num_subpictures; j++) if (!a->subpictures[j]) return FALSE;
    }
    if (!native_prepare_ports(screen)) return FALSE;
    if (xf86XvMCScreenInitCore(screen, count, adaptors)) return TRUE;
    native_drop_ports(screen); return FALSE;
}
int xddx_xvmc_bind(ScreenPtr screen, uint64_t generation, xddx_xvmc_authorize authorize, void *ctx)
{
    struct xddx_screen *s = native_screen(screen);
    if (!s || s->xvmc || !generation || !authorize || !screen->CloseScreen ||
        xddx_current->fault || xddx_resources_busy() || xddx_extensions_busy()) return -22;
    if (!xddx_current->xvmc) {
        xddx_current->xvmc = xddx_global_alloc(sizeof(*xddx_current->xvmc), 1);
        if (!xddx_current->xvmc) return -12;
    }
    s->xvmc = xddx_global_alloc(sizeof(*s->xvmc), 1);
    if (!s->xvmc) return -12;
    s->xvmc->generation = generation; s->xvmc->authorize = authorize; s->xvmc->ctx = ctx;
    if (!native_ready(screen, FALSE)) { xfree(s->xvmc); s->xvmc = NULL; return -13; }
    return 0;
}
bool xddx_xvmc_busy(ScreenPtr screen)
{
    struct xddx_screen *s = native_screen(screen);
    return s && s->xvmc && (s->xvmc->checking || s->xvmc->live || !native_retire_ready(screen));
}
bool xddx_xvmc_transition_busy(ScreenPtr screen)
{
    struct xddx_screen *s=native_screen(screen);
    return xddx_resources_busy() || (s && s->xvmc && s->xvmc->checking);
}
int xddx_xvmc_access(ScreenPtr expected, ClientPtr client, XID id, bool subpicture,
                     xddx_xvmc_visit visit, void *ctx)
{
    pointer value = NULL;
    if (!visit || !native_screen(expected) || !xddx_current->xvmc) return -22;
    if (xddx_current->state != XDDX_ACTIVE ||
        native_lookup(&value, id, subpicture ? XvMCRTSubpicture : XvMCRTSurface,
                      client, DixUseAccess) != Success) return -13;
    XvMCContextPtr context = subpicture ? ((XvMCSubpicturePtr)value)->context :
        ((XvMCSurfacePtr)value)->context;
    ScreenPtr screen = context->pScreen;
    if (screen != expected) return -13;
    struct xddx_screen *s = native_screen(screen);
    if (!s || !s->scrn->vtSema || !native_retire_ready(screen)) return -13;
    struct xddx_xvmc_screen *m = s->xvmc;
    m->checking = true;
    int error = visit(screen, value, subpicture, ctx);
    m->checking = false;
    /* A callback's return cannot conceal generation loss or a transport
     * fault. The enclosing presenter transaction keeps its backing live. */
    if (!native_ready(screen, FALSE) || !xddx_client_active(client) ||
        xddx_current->state != XDDX_ACTIVE || !s->scrn->vtSema) return -13;
    return error;
}
int xddx_xvmc_access_surfaces(ScreenPtr expected, ClientPtr client, const XID *ids, unsigned count,
                            xddx_xvmc_surfaces_visit visit, void *ctx)
{
    const bool subpictures[3] = {false, false, false};
    return xddx_xvmc_access_children(expected, client, ids, subpictures, count, visit, ctx);
}
static int native_context_access(ScreenPtr expected, ClientPtr client, XID id,
                                  xddx_xvmc_context_visit visit, xddx_xvmc_context_commit commit, void *ctx)
{
    pointer value = NULL;
    struct xddx_screen *s = native_screen(expected);
    if (!visit || !s || !xddx_current->xvmc) return -22;
    if (xddx_current->state != XDDX_ACTIVE || !s->scrn->vtSema ||
        native_lookup(&value, id, XvMCRTContext, client, DixUseAccess) != Success ||
        ((XvMCContextPtr)value)->pScreen != expected || !native_retire_ready(expected)) return -13;
    s->xvmc->checking = true;
    int error = visit(expected, value, ctx);
    s->xvmc->checking = false;
    if (!native_ready(expected, FALSE) || !xddx_client_active(client) ||
        xddx_current->state != XDDX_ACTIVE || !s->scrn->vtSema) return -13;
    if (!error && commit) {
        s->xvmc->checking = true;
        commit(value, ctx);
        s->xvmc->checking = false;
    }
    return error;
}
int xddx_xvmc_access_context(ScreenPtr expected, ClientPtr client, XID id,
                            xddx_xvmc_context_visit visit, void *ctx)
{ return native_context_access(expected, client, id, visit, NULL, ctx); }
int xddx_xvmc_update_context(ScreenPtr expected, ClientPtr client, XID id,
                            xddx_xvmc_context_visit visit, xddx_xvmc_context_commit commit, void *ctx)
{
    if (!commit) return -22;
    return native_context_access(expected, client, id, visit, commit, ctx);
}
static int native_children_access(ScreenPtr expected, ClientPtr client, const XID *ids,
                                  const bool *subpictures, unsigned count,
                                  xddx_xvmc_surfaces_visit visit, xddx_xvmc_surfaces_commit commit, void *ctx)
{
    pointer children[3] = {NULL, NULL, NULL};
    struct xddx_screen *s = native_screen(expected);
    if (!ids || !subpictures || !count || count > 3 || !visit || !s || !xddx_current->xvmc) return -22;
    if (xddx_current->state != XDDX_ACTIVE || !s->scrn->vtSema) return -13;
    XvMCContextPtr parent = NULL;
    for (unsigned i = 0; i < count; i++) {
        if (native_lookup(&children[i], ids[i], subpictures[i] ? XvMCRTSubpicture : XvMCRTSurface,
                          client, DixUseAccess) != Success) return -13;
        XvMCContextPtr p = subpictures[i] ? ((XvMCSubpicturePtr)children[i])->context :
            ((XvMCSurfacePtr)children[i])->context;
        if (p->pScreen != expected || (parent && parent != p)) return -13;
        parent = p;
    }
    if (!native_retire_ready(expected)) return -13;
    s->xvmc->checking = true;
    int error = visit(expected, children, count, ctx);
    s->xvmc->checking = false;
    if (!native_ready(expected, FALSE) || !xddx_client_active(client) ||
        xddx_current->state != XDDX_ACTIVE || !s->scrn->vtSema) return -13;
    if (!error && commit) {
        s->xvmc->checking = true;
        commit(children, count, ctx);
        s->xvmc->checking = false;
    }
    return error;
}
int xddx_xvmc_access_children(ScreenPtr expected, ClientPtr client, const XID *ids,
                            const bool *subpictures, unsigned count, xddx_xvmc_surfaces_visit visit, void *ctx)
{ return native_children_access(expected, client, ids, subpictures, count, visit, NULL, ctx); }
int xddx_xvmc_update_children(ScreenPtr expected, ClientPtr client, const XID *ids,
                            const bool *subpictures, unsigned count, xddx_xvmc_surfaces_visit visit,
                            xddx_xvmc_surfaces_commit commit, void *ctx)
{
    if (!commit) return -22;
    return native_children_access(expected, client, ids, subpictures, count, visit, commit, ctx);
}
int xddx_xvmc_update_surfaces(ScreenPtr expected, ClientPtr client, const XID *ids, unsigned count,
                            xddx_xvmc_surfaces_visit visit, xddx_xvmc_surfaces_commit commit, void *ctx)
{
    if (!commit) return -22;
    const bool subpictures[3] = {false, false, false};
    return native_children_access(expected, client, ids, subpictures, count, visit, commit, ctx);
}
int xddx_xvmc_unbind(ScreenPtr screen)
{
    struct xddx_screen *s = native_screen(screen);
    if (!s || !s->xvmc) return 0;
    if (xddx_xvmc_busy(screen) || dixLookupPrivate(&screen->devPrivates, XF86XvMCScreenKey) ||
        dixLookupPrivate(&screen->devPrivates, XvMCScreenKey)) return -16;
    native_drop_ports(screen);
    if (s->xvmc->xv.pAdaptors) return -16;
    xfree(s->xvmc); s->xvmc = NULL; return 0;
}
XID xddx_xvmc_port(ScreenPtr screen, unsigned adaptor, unsigned port)
{
    struct xddx_screen *s = native_screen(screen);
    if (!s || !native_initialized(screen) || !native_ready(screen, FALSE) ||
        adaptor >= (unsigned)s->xvmc->xv.nAdaptors) return 0;
    XvAdaptorPtr a = &s->xvmc->xv.pAdaptors[adaptor];
    return port < (unsigned)a->nPorts ? a->pPorts[port].id : 0;
}
void xddx_xvmc_reset(void)
{
    if (!xddx_current || xddx_resources_busy()) return;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) if (xddx_current->screens[i].xvmc) return;
    xfree(xddx_current->xvmc); xddx_current->xvmc = NULL;
}
