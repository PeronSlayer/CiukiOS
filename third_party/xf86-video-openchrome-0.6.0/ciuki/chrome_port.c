/* OpenChrome on the single native X server. No device algorithm here.
 * The existing kernel display owner supplies leases and presenter exclusion.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "via_driver.h"
#include "via_screen.h"
#include "chrome_port.h"
#include "xddx_dri.h"
#include <limits.h>
#include "xddx_xvmc.h"
#include "xddx_xv.h"
#include "xddx_protocol.h"
#include "resource.h"
#include <X11/extensions/XvMCproto.h>

extern DriverRec VIA;
struct chrome_port {
    struct xddx *server;
    const struct chrome_platform *platform;
    uint64_t generation;
    unsigned applications;
    bool application_video;
    struct chrome_application *clients;
};
#ifdef HAVE_DRI
#include "chrome_application.h"
#else
/* XvMC requires DRI in the original release. The UMS-only host composition
 * exercises 2D and must refuse this absent application service. */
bool chrome_port_application_busy(const struct chrome_port *p) { return p && p->applications; }
int chrome_port_application(struct chrome_port *p, struct chrome_application **a, uint32_t pid,
                            struct ciuki_drm_xvmc *r, void *data, unsigned bytes,
                            const struct chrome_application_clip *clip)
{ (void)p;(void)a;(void)pid;(void)r;(void)data;(void)bytes;(void)clip;return -95; }
int chrome_port_application_close(struct chrome_port *p, struct chrome_application *a, uint32_t pid)
{ (void)p;(void)pid;return a ? -95 : 0; }
#endif
static int live(struct chrome_port *port)
{
    if (!port || !port->server || !port->platform) return -22;
    if (!port->platform->lease_valid(port->platform->services.ctx, port->generation)) return -116;
    return 0;
}
static bool yes(void) { return true; }
static int work_begin(struct chrome_port *p)
{ int e=live(p);return e?e:xddx_dri1_resume(p->server); }
static int work_end(struct chrome_port *p,int error)
{ int e=xddx_dri1_pause(p->server);return error?error:e; }
static int mapping_kind(uint64_t base, unsigned flags)
{
    (void)flags;
    return xddx_current && base == xddx_current->pci.bar0 ?
        XDDX_MAP_FRAMEBUFFER : XDDX_MAP_REGISTERS;
}
static const struct xddx_wait status = {VIA_REG_STATUS,32,true,VIA_VR_QUEUE_EMPTY,0,0};
static const struct xddx_wait *physical_wait(uint64_t address, unsigned width)
{
    return xddx_current && width == 32 &&
        address == xddx_current->pci.bar[1] + VIA_REG_STATUS ? &status : NULL;
}
static int mode_valid(uint16_t device, const struct xddx_layout *layout,
                      const struct xddx_mode *mode, unsigned ram)
{
    (void)device; (void)ram;
    /* Hardware limits/UMA/modes are decided by the complete upstream
     * PreInit and ValidMode callbacks. Only native record/arithmetic bounds
     * are checked here, before those callbacks can see invalid input. */
    if (!layout || !mode || !mode->width || !mode->height ||
        mode->width > 32767 || mode->height > 32767 ||
        layout->pitch_pixels < mode->width || layout->pitch_pixels > 32767 ||
        !((layout->bpp == 8 && layout->depth == 8) ||
          (layout->bpp == 16 && (layout->depth == 15 || layout->depth == 16)) ||
          ((layout->bpp == 24 || layout->bpp == 32) && layout->depth == 24))) return -22;
    return 0;
}
static int last_row(ScrnInfoPtr scrn) { return scrn->virtualY - 1; }
static bool release_ready(ScrnInfoPtr scrn)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    if (!via || !xddx_current || xddx_current->fault || via->resize_retained_bo ||
        via->accel_quarantined || via->xv_surface_quarantined || via->native_vt_failed) return false;
    /* A status bit alone cannot retire resources used by DMA/another
     * engine. The existing generation-checked owner supplies the stop. */
    return xddx_current->sv->gpu_quiesce &&
        !xddx_current->sv->gpu_quiesce(xddx_current->sv->ctx);
}
#ifdef HAVE_DRI
static bool vt_ready(ScrnInfoPtr scrn) { return viaNativeXvMCQuiesce(scrn)!=FALSE; }
#endif
static void dispose(ScrnInfoPtr scrn)
{
    if (!scrn) return;
    xf86CrtcConfigPtr config = scrn->privates && xf86CrtcConfigPrivateIndex >= 0 &&
        xf86CrtcConfigPrivateIndex < 8 ? XF86_CRTC_CONFIG_PTR(scrn) : NULL;
    if (config) {
        /* These are the upstream record destructors, after all GPU access
         * has stopped. Drop the configuration before a repeated PreInit. */
        while (config->num_output) xf86OutputDestroy(config->output[0]);
        while (config->num_crtc) xf86CrtcDestroy(config->crtc[0]);
        xfree(config->output);
        xfree(config->crtc);
        xfree(config);
        scrn->privates[xf86CrtcConfigPrivateIndex].ptr = NULL;
    }
    /* The shared generation arena releases the records. Do not follow a
     * driver's freed VIARec on a failed PreInit or release maps twice. */
    if (scrn->FreeScreen && scrn->driverPrivate) scrn->FreeScreen(scrn->scrnIndex, 0);
    /* VIAFreeRec destroys the TV device first. The server may now destroy
     * the remaining bus/device records without leaving that pointer live. */
    xddx_i2c_forget(scrn->scrnIndex);
}
static void generation_end(ScrnInfoPtr scrn, bool failed)
{
    (void)failed;
    /* PreInit mappings were released by server.c. A fresh server run is
     * required rather than reusing callbacks with dangling BAR pointers. */
    struct xddx_screen *screen = xddx_screen(scrn);
    if (screen) screen->preinit = false;
    dispose(scrn);
}
static const struct xddx_hooks hooks = {
    .driver_i2c=yes, .driver_ddc=yes, .driver_halt_on_fault=yes,
    .driver_timeout_proof=yes, .mapping_kind=mapping_kind,
    .physical_wait=physical_wait, .release_ready=release_ready,
#ifdef HAVE_DRI
    .vt_ready=vt_ready,
#endif
    .driver_probe_modes=yes,
    .driver_abort_start=viaNativeAbortStart,
    .screen_dispose=dispose
};
static const struct xddx_driver driver = {
    .driver=&VIA, .mode_valid=mode_valid, .generation_end=generation_end,
    .last_row=last_row, .hooks=&hooks
};
int chrome_port_open(const struct xddx_pci *pci, const struct chrome_platform *platform,
                     const struct xddx_option *options, unsigned count, struct chrome_port **out)
{
    if (out) *out = NULL;
    if (!pci || !platform || !out || !platform->generation || !platform->lease_valid ||
        !platform->services.alloc || !platform->services.free ||
        !platform->services.physical_read || !platform->services.physical_write ||
        !platform->services.pci_at || !platform->services.pci_read) return -22;
    if (pci->vendor != 0x1106 || !pci->primary) return -19;
    if (!platform->lease_valid(platform->services.ctx, platform->generation)) return -116;
    struct chrome_port *port = platform->services.alloc(platform->services.ctx, sizeof(*port));
    if (!port) return -12;
    *port = (struct chrome_port){.platform=platform, .generation=platform->generation};
    int error = xddx_open(&driver, pci, &platform->services, options, count, &port->server);
    if (error) platform->services.free(platform->services.ctx, port, sizeof(*port));
    else *out = port;
    return error;
}
int chrome_port_enter(struct chrome_port *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    int e=live(p);
    if(!e && p->applications) {
        struct xddx_screen *s=p->server->current;
        if(!l || !m || !s || !s->scrn)return -22;
        if(l->bpp!=(unsigned)s->scrn->bitsPerPixel || l->depth!=(unsigned)s->scrn->depth ||
            l->pitch_pixels!=(unsigned)s->scrn->displayWidth || m->width!=(unsigned)s->scrn->virtualX ||
            m->height!=(unsigned)s->scrn->virtualY)return -16;
    }
    if(!e)e=xddx_enter(p->server,l,m);
    return e?e:work_end(p,0);
}
int chrome_port_leave(struct chrome_port *p)
{
    int e=live(p);if(e)return e;
    /* An interrupted final detach retries its commit without reacquiring a
     * client hardware lock on a device whose original LeaveVT completed. */
    if (p->server->state==XDDX_AWAY) return xddx_leave(p->server);
    e=work_begin(p);return e?e:work_end(p,xddx_leave(p->server));
}
int chrome_port_rebind(struct chrome_port *p,uint64_t old,uint64_t next)
{
    if (!p || p->generation!=old || !next || !p->platform->lease_valid(p->platform->services.ctx,next) ||
        p->server!=xddx_current || p->server->state!=XDDX_AWAY || !p->server->current ||
        !p->server->current->dri1_vt_retained || p->server->fault) return -116;
#ifdef HAVE_DRI
    for (struct chrome_application *a=p->clients;a;a=a->next_session)
        if (a->busy || a->generation!=old) return -16;
    int e=xddx_xvmc_rebind(&p->server->current->screen,old,next);
    if (e) return e;
    for (struct chrome_application *a=p->clients;a;a=a->next_session) a->generation=next;
#endif
    p->generation=next;
    return 0;
}
int chrome_port_close(struct chrome_port *p)
{
    int e=live(p);
    if(!e && p->applications)return -16;
    if(!e && p->platform->services.dri1_retire)
        e=p->platform->services.dri1_retire(p->platform->services.drm_ctx);
    if(!e)e=xddx_dri1_resume(p->server);
    return e ? e : work_end(p,xddx_close(p->server));
}
int chrome_port_sync(struct chrome_port *p)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_sync(p->server)); }
int chrome_port_resident_rows(struct chrome_port *p,unsigned rows)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_resident_rows(p->server,rows)); }
int chrome_port_adjust_frame(struct chrome_port *p,unsigned row)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_adjust_frame(p->server,row)); }
int chrome_port_wait_vblank(struct chrome_port *p)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_wait_vblank(p->server)); }
int chrome_port_fill(struct chrome_port *p,int x,int y,int w,int h,uint32_t color)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_fill(p->server,x,y,w,h,color)); }
int chrome_port_copy(struct chrome_port *p,int sx,int sy,int dx,int dy,int w,int h)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_copy(p->server,sx,sy,dx,dy,w,h)); }
int chrome_port_cursor_image(struct chrome_port *p,const uint8_t *s,const uint8_t *m)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_cursor_image(p->server,s,m)); }
int chrome_port_cursor_colors(struct chrome_port *p,uint32_t bg,uint32_t fg)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_cursor_colors(p->server,bg,fg)); }
int chrome_port_cursor_move(struct chrome_port *p,int x,int y)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_cursor_move(p->server,x,y)); }
int chrome_port_cursor_show(struct chrome_port *p,bool show)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_cursor_show(p->server,show)); }
int chrome_port_dpms(struct chrome_port *p,int mode)
{ int e=work_begin(p); return e ? e : work_end(p,xddx_dpms(p->server,mode)); }
int chrome_port_info(struct chrome_port *p,struct chrome_info *out)
{
    if (!out) return -22;
    *out=(struct chrome_info){0};
    int e=live(p); if(e)return e;
    struct xddx_screen *s=p->server->current;
    if(!s || !s->scrn || !s->scrn->driverPrivate)return -19;
    VIAPtr via=VIAPTR(s->scrn);
    if(!via->drmmode.front_bo)return -19;
    *out=(struct chrome_info){.width=s->scrn->virtualX,.height=s->scrn->virtualY,
        .pitch=via->drmmode.front_bo->pitch,.offset=via->drmmode.front_bo->offset,
        .bpp=s->scrn->bitsPerPixel,.depth=s->scrn->depth,.state=p->server->state,
        .accel=s->exa && !via->NoAccel,.cursor=s->cursor!=NULL};
    /* Plan storage within the complete DDX's registered linear EXA bounds,
     * rather than reserving the historical native engine's larger range
     * and asking the shared server to use an inadmissible span. */
    if(out->accel && out->pitch && s->exa->maxY>0 && !(s->exa->flags&EXA_HANDLES_PIXMAPS)) {
        uint64_t rows=s->exa->memorySize/out->pitch;
        out->resident_rows=rows>(unsigned)s->exa->maxY ? (unsigned)s->exa->maxY : (unsigned)rows;
    }
    return 0;
}
const char *chrome_port_fault(const struct chrome_port *p)
{ return p ? xddx_fault(p->server) : NULL; }
int chrome_port_destroy(struct chrome_port *p)
{
    if (!p) return 0;
    if (p->applications) return -16;
    int e=live(p);
    if (e) return e;
    if(p->platform->services.dri1_retire) {
        e=p->platform->services.dri1_retire(p->platform->services.drm_ctx);
        if(e)return e;
    }
    e=xddx_dri1_resume(p->server);
    if(e)return e;
    e=xddx_destroy(p->server);
    if (!e) p->platform->services.free(p->platform->services.ctx,p,sizeof(*p));
    return e;
}
