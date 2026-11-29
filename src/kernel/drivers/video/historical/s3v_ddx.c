/* SPDX-License-Identifier: MIT */
#define _XF86DRI_SERVER_
#include "s3v_ddx.h"
#include <string.h>
#include "dri_transport.h"
#include "dri_protocol.h"
#include "xddx_legacy.h"
#include "dri_physical.h"
#include "dri_screen.h"
/* Round 18: the DMA core is opened BEFORE the original DDX runs, with the module-private SAREA right after the
 * X server's own record, exactly where S3VDRIScreenInit later puts it (sarea.h of the pinned XFree86 DRI). */
unsigned gpuhist_s3v_sarea_offset(void) { return sizeof(XF86DRISAREARec); }
static struct gpuhist_s3v_native physical_native;
static bool physical_native_reserved;
static unsigned long physical_native_generation;
static struct xddx *physical_native_framebuffer; /* survives config mutation/generation loss */

static bool layout_valid(const struct gpuhist_s3v_layout *layout, unsigned bytes, unsigned vram)
{
    /* Original s3v_driver.c reserves the final 1 KiB for the cursor, even
     * when hidden. Page-aligned texture storage must leave its entire page.
     * Order/subtract extents so hostile offsets never wrap into free space. */
    if (!layout || !bytes || vram <= 1024) return false;
    unsigned end = vram - 1024;
    return bytes <= end && layout->back >= bytes && layout->depth >= layout->back &&
        layout->depth - layout->back >= bytes && layout->texture >= layout->depth &&
        layout->texture - layout->depth >= bytes && layout->texture_bytes &&
        layout->texture <= end && layout->texture_bytes <= end - layout->texture &&
        !((layout->back | layout->depth | layout->texture | layout->texture_bytes) & 4095u);
}

int gpuhist_s3v_native_prepare(const struct gpuhist_dri_physical *p,
                              const struct gpuhist_s3v_layout *layout, void **out)
{
    if (!out) return -22;
    if (physical_native_reserved) return -16;
    if (!p || !layout) return -22;
    if (p->device != 0x5631) return -95;
    struct gpuhist_dri_screen_config c;
    int e = gpuhist_dri_native_screen(&c, p, false);
    if (e) return e;
    if (!layout_valid(layout, p->visible_bytes, p->framebuffer_bytes)) return -22;
    e = xddx_fbman_hold(c.port, &physical_native);
    if (e) return e;
    physical_native_framebuffer = c.port;
    physical_native.config = c;
    physical_native.layout = *layout;
    physical_native_generation = serverGeneration;
    physical_native_reserved = true;
    *out = &physical_native;
    return 0;
}
int gpuhist_s3v_native_release(void *ctx)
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
bool gpuhist_s3v_native_matches(void *ctx, struct xddx *port, unsigned device,
                               unsigned bus, unsigned slot, unsigned function)
{
    const struct gpuhist_s3v_native *n = ctx;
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
Bool gpuhist_s3v_ddx_symbol(const char *name)
{ return name && gpuhist_dri_loader_loaded() && gpuhist_dri_loader_symbol(name) != NULL; }
S3VPtr gpuhist_s3v_ddx_record(ScrnInfoPtr scrn)
{
    struct gpuhist_dri_backend *b = xddx_current ? xddx_current->historical_dri_backend : NULL;
    S3VPtr s = b ? b->family : NULL;
    return b && !strcmp(b->server->config.driver, "s3v") && s && s->backend == b &&
        s->scrn == scrn && b->generation == serverGeneration ? s : NULL;
}
Bool gpuhist_s3v_ddx_bind(S3VPtr s, struct gpuhist_dri_backend *b, ScrnInfoPtr scrn,
                        unsigned device, unsigned bus, unsigned slot, unsigned function,
                        const struct gpuhist_s3v_layout *layout)
{
    if (!s || s->backend || !b || !xddx_current || xddx_current->historical_dri_backend != b ||
        b->family || b->generation != serverGeneration || dri1_server_live(b->server) ||
        b->server->open || strcmp(b->server->config.driver, "s3v") ||
        !b->server->config.version || !b->server->config.command || !b->server->config.bus_master ||
        b->server->config.register_bytes != S3_NEWMMIO_REGSIZE ||
        (uint64_t)b->server->config.framebuffer + S3_NEWMMIO_REGBASE != b->server->config.registers ||
        !scrn || scrn->scrnIndex < 0 || scrn->scrnIndex >= (int)XDDX_MAX_SCREENS ||
        xf86Screens[scrn->scrnIndex] != scrn ||
        scrn->pScreen != &xddx_current->screens[scrn->scrnIndex].screen ||
        scrn->bitsPerPixel != 16 || scrn->depth != 16 ||
        scrn->virtualX <= 0 || scrn->virtualY <= 0 || scrn->displayWidth < scrn->virtualX ||
        scrn->virtualX > 2048 || scrn->virtualY > 2048 || scrn->displayWidth > 2048 ||
        scrn->videoRam <= 0 || (uint64_t)(unsigned)scrn->videoRam * 1024 != b->server->config.framebuffer_bytes ||
        b->server->config.framebuffer_bytes > INT32_MAX ||
        bus > 255 || slot > 31 || function > 7 || device > 65535 || !layout)
        return FALSE;
    unsigned bytes = (unsigned)scrn->displayWidth * 2 * (unsigned)scrn->virtualY;
    if (!layout_valid(layout, bytes, b->server->config.framebuffer_bytes)) return FALSE;
    char busid[64];
    snprintf(busid, sizeof(busid), "PCI:%u:%u:%u", bus, slot, function);
    if (strcmp(busid, b->server->config.busid)) return FALSE;
    *s = (struct gpuhist_s3v_ddx){.backend=b, .scrn=scrn, .pci={.chipType=(int)device},
        .address={(int)bus, (int)slot, (int)function}, .drmFD=-1, .cpp=2,
        .videoRambytes=(int)b->server->config.framebuffer_bytes, .Stride=scrn->displayWidth * 2,
        .frontPitch=scrn->displayWidth * 2, .bufferSize=bytes, .backOffset=layout->back,
        .depthOffset=layout->depth, .texOffset=layout->texture, .texSize=layout->texture_bytes};
    s->PciInfo=&s->pci; s->pci.thisCard=&s->address; s->pci.memBase[0]=b->server->config.framebuffer;
    b->family=s;
    return TRUE;
}
Bool gpuhist_s3v_ddx_ready(ScreenPtr screen)
{
    if (!screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    S3VPtr s=gpuhist_s3v_ddx_record(xf86Screens[screen->myNum]);
    return s && s->scrn->pScreen == screen && !dri1_server_live(s->backend->server);
}
Bool gpuhist_s3v_ddx_visuals_valid(S3VPtr s)
{
    if (!s || !xddx_current) return FALSE;
    xddx_glx_screen *g=&xddx_current->glx[s->scrn->scrnIndex];
    return s->pVisualConfigs && s->pVisualConfigsPriv && s->visual_ptrs &&
        g->pending == s->numVisualConfigs && g->pGlxVisual && g->pVisualPriv;
}
void gpuhist_s3v_ddx_visuals_release(S3VPtr s)
{
    if (!s || !s->backend || s->backend->server->open) return;
    xddx_glx_release((unsigned)s->scrn->scrnIndex + 1);
    xfree(s->visual_ptrs); xfree(s->pVisualConfigsPriv); xfree(s->pVisualConfigs);
    s->visual_ptrs=NULL; s->pVisualConfigsPriv=NULL; s->pVisualConfigs=NULL;
    s->numVisualConfigs=0; s->finished=FALSE;
}
Bool gpuhist_s3v_ddx_bus_master(S3VPtr s)
{ return s && gpuhist_s3v_ddx_record(s->scrn) == s && !dri1_server_bus_master(s->backend->server); }
Bool gpuhist_s3v_ddx_unbind(S3VPtr s)
{
    if (!s || gpuhist_s3v_ddx_record(s->scrn) != s || s->pDRIInfo || s->buffers ||
        s->backend->server->open || s->pVisualConfigs || s->pVisualConfigsPriv || s->visual_ptrs) return FALSE;
    s->backend->family=NULL;
    memset(s, 0, sizeof(*s));
    return TRUE;
}

/* Original ViRGE native lifecycle on the physical owner's retained server.
 * Deliberately does not manufacture a ScrnInfo, server generation or caller. */
int gpuhist_s3v_native_attach(void *ctx, struct dri1_server *server,
                                   struct gpuhist_dri_transport *transport)
{
    struct gpuhist_s3v_native *n = ctx;
    if (!n) return -22;
    if (n == &physical_native && (!physical_native_reserved ||
        physical_native_generation != serverGeneration)) return -13;
    if (n->operating || n->port || n->backend.server || n->ddx.backend) return -16;
    const struct gpuhist_dri_screen_config c = n->config;
    const struct gpuhist_s3v_layout layout = n->layout;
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
        gpuhist_s3v_ddx_bind(&n->ddx, &n->backend, c.scrn, c.device,
                                 c.bus, c.slot, c.function, &layout)) {
        e = -12;
        if (gpuhist_dri_module_start() &&
            gpuhist_S3VDRIScreenInit(c.scrn->pScreen) &&
            gpuhist_S3VDRIFinishScreenInit(c.scrn->pScreen)) e = 0;
    }
    c.port->alloc_owner = saved_owner;
    n->operating = FALSE;
    /* No local rollback: attach runs inside the transaction's server scope.
     * The owner leaves it and retries this SAME native record on failure. */
    return e;
}
int gpuhist_s3v_native_detach(void *ctx)
{
    struct gpuhist_s3v_native *n = ctx;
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
        gpuhist_S3VDRICloseScreen(n->scrn->pScreen);
        if (!gpuhist_s3v_ddx_unbind(&n->ddx)) e = -16;
    }
    if (!e && n->backend.server && !gpuhist_dri_backend_unbind(&n->backend)) e = -16;
    if (!e) { n->port = NULL; n->scrn = NULL; n->generation = 0; }
    n->operating = FALSE;
    return e;
}
