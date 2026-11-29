/* SPDX-License-Identifier: MIT */
#define _XF86DRI_SERVER_
#include "trident_ddx.h"
#include <string.h>
#include "dri_transport.h"
#include "dri_protocol.h"
#include "xddx_legacy.h"
#include "dri_physical.h"
#include "dri_screen.h"
#include "trident_verify.h"
/* Round 18: where the DMA core puts the module-private SAREA (right after the X server's own record) and its
 * size, as TRIDENTDRIScreenInit lays them out (sarea.h, trident_dri.h of the pinned XFree86 DRI). */
unsigned gpuhist_trident_sarea_offset(void) { return sizeof(XF86DRISAREARec); }
unsigned gpuhist_trident_sarea_bytes(void) { return sizeof(TRIDENTSAREAPriv); }
static struct gpuhist_trident_native physical_native;
static bool physical_native_reserved;
static unsigned long physical_native_generation;
static struct xddx *physical_native_framebuffer; /* survives config mutation/generation loss */

int gpuhist_trident_native_prepare(const struct gpuhist_dri_physical *p, void **out)
{
    if (!out) return -22;
    if (physical_native_reserved) return -16;
    if (!p) return -22;
    if (!gpuhist_trident_blade_engine(p->device) && p->device != 0x9910) return -95;
    struct gpuhist_dri_screen_config c;
    int e = gpuhist_dri_native_screen(&c, p, true);
    if (e) return e;
    if ((uint64_t)p->visible_bytes * 3 + 4096 > p->framebuffer_bytes) return -22;
    e = xddx_fbman_hold(c.port, &physical_native);
    if (e) return e;
    physical_native_framebuffer = c.port;
    physical_native.config = c;
    physical_native_generation = serverGeneration;
    physical_native_reserved = true;
    *out = &physical_native;
    return 0;
}
int gpuhist_trident_native_release(void *ctx)
{
    if (!physical_native_reserved || ctx != &physical_native) return -22;
    if (physical_native.operating || physical_native.port || physical_native.scrn ||
        physical_native.generation || physical_native.backend.server || physical_native.ddx.backend) return -16;
    int e = xddx_fbman_release(physical_native_framebuffer, &physical_native);
    if (e) return e;
    physical_native_framebuffer = NULL;
    memset(&physical_native, 0, sizeof(physical_native));
    physical_native_reserved = false;
    physical_native_generation = 0;
    return 0;
}
bool gpuhist_trident_native_matches(void *ctx, struct xddx *port, unsigned device,
                                   unsigned bus, unsigned slot, unsigned function)
{
    const struct gpuhist_trident_native *n = ctx;
    if (n == &physical_native && (!physical_native_reserved ||
        physical_native_generation != serverGeneration)) return false;
    if (!n || n->operating || n->port || n->backend.server || n->ddx.backend ||
        !port || xddx_current != port || port->state != XDDX_ACTIVE || port->fault ||
        !port->current || !port->current->open) return false;
    const struct gpuhist_dri_screen_config *c = &n->config;
    return c->port == port && c->scrn && c->scrn == port->current->scrn &&
        c->scrn->pScreen == &port->current->screen && c->scrn->scrnIndex >= 0 &&
        c->scrn->scrnIndex < (int)XDDX_MAX_SCREENS &&
        port->current == &port->screens[c->scrn->scrnIndex] &&
        xf86Screens[c->scrn->scrnIndex] == c->scrn && c->device == device &&
        c->bus == bus && c->slot == slot && c->function == function;
}
TRIDENTPtr gpuhist_trident_ddx_record(ScrnInfoPtr scrn)
{
    struct gpuhist_dri_backend *b = xddx_current ? xddx_current->historical_dri_backend : NULL;
    TRIDENTPtr t = b ? b->family : NULL;
    return b && !strcmp(b->server->config.driver, "trident_dri") && t &&
        t->backend == b && t->scrn == scrn && b->generation == serverGeneration ? t : NULL;
}
Bool gpuhist_trident_ddx_bind(TRIDENTPtr t, struct gpuhist_dri_backend *b, ScrnInfoPtr scrn,
                             unsigned device, unsigned bus, unsigned slot, unsigned function)
{
    if (!t || t->backend || !b || !xddx_current || xddx_current->historical_dri_backend != b ||
        b->family || b->generation != serverGeneration || dri1_server_live(b->server) ||
        b->server->open || strcmp(b->server->config.driver, "trident_dri") ||
        !b->server->config.version || b->server->config.register_bytes != 0x20000 ||
        !scrn || scrn->scrnIndex < 0 || scrn->scrnIndex >= (int)XDDX_MAX_SCREENS ||
        xf86Screens[scrn->scrnIndex] != scrn ||
        scrn->pScreen != &xddx_current->screens[scrn->scrnIndex].screen ||
        !((scrn->bitsPerPixel == 16 && scrn->depth == 16) ||
          (scrn->bitsPerPixel == 32 && scrn->depth == 24)) ||
        scrn->virtualX <= 0 || scrn->virtualY <= 0 || scrn->displayWidth < scrn->virtualX ||
        scrn->virtualX > 2048 || scrn->virtualY > 2048 || scrn->displayWidth > 2048 ||
        scrn->videoRam <= 0 || (uint64_t)(unsigned)scrn->videoRam * 1024 != b->server->config.framebuffer_bytes ||
        (uint64_t)(unsigned)scrn->displayWidth * (unsigned)(scrn->bitsPerPixel / 8) *
            (unsigned)scrn->virtualY * 3 + 4096 >
            b->server->config.framebuffer_bytes || bus > 255 || slot > 31 || function > 7 || device > 65535)
        return FALSE;
    char busid[64];
    snprintf(busid, sizeof(busid), "PCI:%u:%u:%u", bus, slot, function);
    if (strcmp(busid, b->server->config.busid)) return FALSE;
    *t = (struct gpuhist_trident_ddx){.backend=b, .scrn=scrn,
        .pci={.chipType=(int)device}, .address={(int)bus, (int)slot, (int)function},
        .FbAddress=b->server->config.framebuffer, .FbMapSize=b->server->config.framebuffer_bytes,
        .IOAddress=b->server->config.registers, .drmSubFD=-1};
    t->PciInfo = &t->pci; t->pci.thisCard = &t->address;
    b->family = t;
    return TRUE;
}
Bool gpuhist_trident_ddx_ready(ScreenPtr screen)
{
    if (!screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    TRIDENTPtr t = gpuhist_trident_ddx_record(xf86Screens[screen->myNum]);
    return t && t->scrn->pScreen == screen && !dri1_server_live(t->backend->server);
}
Bool gpuhist_trident_ddx_visuals_valid(TRIDENTPtr t)
{
    if (!t || !xddx_current) return FALSE;
    xddx_glx_screen *g = &xddx_current->glx[t->scrn->scrnIndex];
    return t->pVisualConfigs && t->pVisualConfigsPriv && t->visual_ptrs &&
        g->pending == t->numVisualConfigs && g->pGlxVisual && g->pVisualPriv;
}
void gpuhist_trident_ddx_visuals_release(TRIDENTPtr t)
{
    if (!t || !t->backend || t->backend->server->open) return;
    xddx_glx_release((unsigned)t->scrn->scrnIndex + 1);
    xfree(t->visual_ptrs); xfree(t->pVisualConfigsPriv); xfree(t->pVisualConfigs);
    t->visual_ptrs = NULL; t->pVisualConfigsPriv = NULL; t->pVisualConfigs = NULL;
    t->numVisualConfigs = 0; t->finished = FALSE;
}
Bool gpuhist_trident_ddx_unbind(TRIDENTPtr t)
{
    if (!t || gpuhist_trident_ddx_record(t->scrn) != t || t->pDRIInfo ||
        t->backend->server->open || t->pVisualConfigs || t->pVisualConfigsPriv || t->visual_ptrs) return FALSE;
    t->backend->family = NULL;
    memset(t, 0, sizeof(*t));
    return TRUE;
}

Bool gpuhist_trident_ddx_symbol(const char *name)
{
    if (!gpuhist_dri_loader_loaded() || !name) return FALSE;
    return gpuhist_dri_loader_symbol(name) != NULL;
}

/* Original Trident native lifecycle on the physical owner's retained server.
 * Deliberately does not manufacture a ScrnInfo, server generation or caller. */
int gpuhist_trident_native_attach(void *ctx, struct dri1_server *server,
                                   struct gpuhist_dri_transport *transport)
{
    struct gpuhist_trident_native *n = ctx;
    if (!n) return -22;
    if (n == &physical_native && (!physical_native_reserved ||
        physical_native_generation != serverGeneration)) return -13;
    if (n->operating || n->port || n->backend.server || n->ddx.backend) return -16;
    const struct gpuhist_dri_screen_config c = n->config;
    if (!server || !transport || transport->server != server ||
        !c.port || xddx_current != c.port || c.port->fault ||
        c.port->state != XDDX_ACTIVE || !c.port->current || !c.port->current->open ||
        !c.scrn || c.port->current->scrn != c.scrn || c.scrn->scrnIndex < 0 ||
        c.scrn->scrnIndex >= (int)XDDX_MAX_SCREENS ||
        c.port->current != &c.port->screens[c.scrn->scrnIndex] ||
        c.scrn->pScreen != &c.port->current->screen ||
        xf86Screens[c.scrn->scrnIndex] != c.scrn) return -13;
    const xddx_glx_screen *g = &c.port->glx[c.scrn->scrnIndex];
    if (g->pGlxVisual || g->pVisualPriv || g->numVisuals || g->pending ||
        c.port->historical_dri_backend || c.port->historical_dri_loader ||
        c.port->historical_dri_extension || CheckExtension(XF86DRINAME)) return -16;
    n->operating = TRUE;
    int scope = gpuhist_dri_transport_server_scope(transport);
    if (scope) { n->operating = FALSE; return scope; }
    n->port = c.port;
    n->scrn = c.scrn;
    n->generation = serverGeneration;
    unsigned long saved_owner = c.port->alloc_owner;
    c.port->alloc_owner = (unsigned)c.scrn->scrnIndex + 1;
    int e = -13;
    if (gpuhist_dri_backend_bind(&n->backend, server, gpuhist_dri_transport_caller, transport) &&
        gpuhist_trident_ddx_bind(&n->ddx, &n->backend, c.scrn, c.device,
                                 c.bus, c.slot, c.function)) {
        e = -12;
        if (gpuhist_dri_module_start() &&
            gpuhist_TRIDENTDRIScreenInit(c.scrn->pScreen) &&
            gpuhist_TRIDENTDRIFinishScreenInit(c.scrn->pScreen)) e = 0;
    }
    c.port->alloc_owner = saved_owner;
    n->operating = FALSE;
    /* No local rollback: attach runs inside the transaction's server scope.
     * The owner leaves it and retries this SAME native record on failure. */
    return e;
}
int gpuhist_trident_native_detach(void *ctx)
{
    struct gpuhist_trident_native *n = ctx;
    if (!n) return -22;
    if (n->operating) return -16;
    if (!n->port) return n->backend.server || n->ddx.backend ? -16 : 0;
    if (xddx_current != n->port || serverGeneration != n->generation || !n->scrn ||
        n->scrn->scrnIndex < 0 || n->scrn->scrnIndex >= (int)XDDX_MAX_SCREENS ||
        xf86Screens[n->scrn->scrnIndex] != n->scrn ||
        n->scrn->pScreen != &n->port->screens[n->scrn->scrnIndex].screen) return -13;
    /* Published extension/resource types must be closed by the normal server
     * before backend retirement. Never close unrelated extensions here. */
    if (CheckExtension(XF86DRINAME) || xddx_extensions_busy() || xddx_resources_busy() ||
        xddx_legacy_busy()) return -16;
    n->operating = TRUE;
    int e = 0;
    if (n->ddx.backend) {
        gpuhist_TRIDENTDRICloseScreen(n->scrn->pScreen);
        if (!gpuhist_trident_ddx_unbind(&n->ddx)) e = -16;
    }
    if (!e && n->backend.server && !gpuhist_dri_backend_unbind(&n->backend)) e = -16;
    if (!e) { n->port = NULL; n->scrn = NULL; n->generation = 0; }
    n->operating = FALSE;
    return e;
}
