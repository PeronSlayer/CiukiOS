/* SPDX-License-Identifier: MIT */
#include "s3v_ddx.h"
#include <string.h>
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
    if (layout->back < bytes || layout->depth < layout->back || layout->depth - layout->back < bytes ||
        layout->texture < layout->depth || layout->texture - layout->depth < bytes ||
        !layout->texture_bytes || layout->texture > b->server->config.framebuffer_bytes ||
        layout->texture_bytes > b->server->config.framebuffer_bytes - layout->texture ||
        ((layout->back | layout->depth | layout->texture | layout->texture_bytes) & 4095u)) return FALSE;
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
