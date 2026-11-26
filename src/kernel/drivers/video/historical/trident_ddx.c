/* SPDX-License-Identifier: MIT */
#include "trident_ddx.h"
#include <string.h>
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
        scrn->bitsPerPixel != 16 || scrn->depth != 16 ||
        scrn->virtualX <= 0 || scrn->virtualY <= 0 || scrn->displayWidth < scrn->virtualX ||
        scrn->virtualX > 2048 || scrn->virtualY > 2048 || scrn->displayWidth > 2048 ||
        scrn->videoRam <= 0 || (uint64_t)(unsigned)scrn->videoRam * 1024 != b->server->config.framebuffer_bytes ||
        (uint64_t)(unsigned)scrn->displayWidth * 2 * (unsigned)scrn->virtualY * 3 + 4096 >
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
