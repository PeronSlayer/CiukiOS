/* The upstream DDX's own Probe, PreInit, ScreenInit and VT callbacks on
 * the one native server. SPDX-License-Identifier: MIT */
#include "config.h"
#include "nv_include.h"
#include "nouveau_port.h"
#include "xddx_drm.h"
#include "dri2.h"
extern DriverRec NV;
void nouveau_ddx_generation_cleanup(ScrnInfoPtr, Bool);
void nouveau_ddx_kms_dispose(ScrnInfoPtr);

static int valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned ram)
{
    (void)device; (void)ram;
    if (!l || !m || (l->bpp != 16 && l->bpp != 32) ||
        (l->depth != 15 && l->depth != 16 && l->depth != 24) ||
        (l->bpp == 32) != (l->depth == 24) || m->width < 320 || m->height < 200 ||
        m->width > 4096 || m->height > 4096 || l->pitch_pixels < m->width || l->pitch_pixels > 4096)
        return -22;
    return 0; /* upstream KMS outputs/ValidMode choose the actual timing */
}
static int last_row(ScrnInfoPtr s) { return s->virtualY - 1; }
static bool individual_modes(void) { return true; }
static bool driver_render(void) { return true; }
static int sync_pixmap(PixmapPtr pixmap)
{
    NVPtr n = NVPTR(xf86ScreenToScrn(pixmap->drawable.pScreen));
    struct nouveau_bo *bo = nouveau_pixmap_bo(pixmap);
    if (!n || n->NoAccel || !n->pushbuf || !bo || xddx_current->fault) return -5;
    int e = nouveau_pushbuf_kick(n->pushbuf, n->pushbuf->channel);
    if (!e) e = nouveau_bo_wait(bo, NOUVEAU_BO_RDWR, n->client);
    if (e) {
        xddx_current->fault = "nouveau_ddx_channel_fence";
        struct xddx_screen *s = xddx_screen(xf86ScreenToScrn(pixmap->drawable.pScreen));
        if (s) s->exa_sync_failed = true;
    }
    return e;
}
static bool release_ready(ScrnInfoPtr scrn)
{
    struct xddx *p = xddx_current;
    if (!p || p->state == XDDX_AWAY || xddx_dri2_busy(scrn->pScreen)) return false;
    struct xddx_screen *s = xddx_screen(scrn);
    /* A failed DRM channel remains quarantined for this binding. The
     * family must never free its leases or turn a fence failure into a new
     * submission. No driver-level reset is an idle proof. */
    if (p->fault || p->engine_timeouts || (s && s->exa_sync_failed)) return false;
    if (s && s->failed_start) {
        if (!p->sv->gpu_quiesce || p->sv->gpu_quiesce(p->sv->ctx)) return false;
        /* Only allocation/init failure with a stopped owner reaches here.
         * Teardown must not submit the partially constructed push buffer. */
        if (s->exa) s->exa->needsSync = FALSE;
    }
    return true;
}
static int abort_start(ScrnInfoPtr scrn)
{
    if (scrn->vtSema && scrn->LeaveVT) scrn->LeaveVT(scrn->scrnIndex, 0);
    return xddx_current->fault ? -5 : 0;
}
static void dispose(ScrnInfoPtr scrn)
{
    NVPtr n = NVPTR(scrn);
    xddx_events_release((unsigned long)scrn->scrnIndex + 1);
    struct xddx_screen *s = xddx_screen(scrn);
    if (s) s->drm_master_fd = 0;
    if (!n) return;
    /* NVFreeScreen omits the libdrm client and library-version utility
     * record; release them before it releases the device they reference. */
    nouveau_ddx_kms_dispose(scrn);
    nouveau_client_del(&n->client); n->client = NULL;
    drmFreeVersion(n->pLibDRMVersion); n->pLibDRMVersion = NULL;
    if (scrn->FreeScreen) scrn->FreeScreen(scrn->scrnIndex, 0);
}
static void generation_end(ScrnInfoPtr scrn, bool failed)
{
    xddx_events_release((unsigned long)scrn->scrnIndex + 1);
    nouveau_ddx_generation_cleanup(scrn, failed);
}
static bool halt(void) { return true; }
static const struct xddx_hooks hooks = {
    .individual_modes = individual_modes, .screen_dispose = dispose,
    .release_ready = release_ready, .driver_halt_on_fault = halt,
    .driver_timeout_proof = halt, .sync_pixmap = sync_pixmap, .driver_abort_start = abort_start,
    .driver_render = driver_render
};
static const struct xddx_driver driver = {
    .driver = &NV, .mode_valid = valid, .last_row = last_row,
    .generation_end = generation_end, .hooks = &hooks
};
int nouveau_ddx_open(const struct xddx_pci *pci, const struct xddx_services *services,
                     const struct xddx_option *options, unsigned count, struct xddx **out)
{
    if (!services || !services->drm) return -95;
    return xddx_open(&driver, pci, services, options, count, out);
}
int nouveau_ddx_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p->fault || p->engine_timeouts) return -5;
    int e = xddx_enter(p, l, m);
    if (!e && (!p->current || !p->current->exa || !p->current->dri2)) {
        p->fault = "nouveau_ddx_unaccelerated_screen"; return -95;
    }
    return e;
}
int nouveau_ddx_leave(struct xddx *p) { return xddx_leave(p); }
int nouveau_ddx_destroy(struct xddx *p) { return xddx_destroy(p); }
int nouveau_ddx_sync(struct xddx *p) { return xddx_sync(p); }
int nouveau_ddx_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel)
{ return xddx_fill(p, x, y, w, h, pixel); }
int nouveau_ddx_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h)
{ return xddx_copy(p, sx, sy, dx, dy, w, h); }
bool nouveau_ddx_cursor_capable(const struct xddx *p)
{ return p && p->state == XDDX_ACTIVE && p->current && p->current->cursor && !p->fault && !p->engine_timeouts; }
int nouveau_ddx_cursor_image(struct xddx *p, const uint8_t source[512], const uint8_t mask[512], uint32_t bg, uint32_t fg)
{
    if (!p || p->fault || p->engine_timeouts) return -5;
    if (!source || !mask) return -22;
    int e = xddx_cursor_use(p, 0, 0);
    if (!e) e = xddx_cursor_colors(p, bg, fg);
    if (!e) e = xddx_cursor_image(p, source, mask);
    return p && p->fault ? -5 : e;
}
int nouveau_ddx_cursor_move(struct xddx *p, int x, int y)
{
    if (!p || p->fault || p->engine_timeouts) return -5;
    int e=xddx_cursor_move(p,x,y);return p->fault ? -5 : e;
}
int nouveau_ddx_cursor_show(struct xddx *p, bool show)
{
    if (!p || p->fault || p->engine_timeouts) return -5;
    int e=xddx_cursor_show(p,show);return p->fault ? -5 : e;
}
const char *nouveau_ddx_fault(const struct xddx *p) { return xddx_fault(p); }
int nouveau_ddx_surface(struct xddx *p, struct nouveau_ddx_surface *out)
{
    if (!p || !out || p->state != XDDX_ACTIVE || !p->current || p->fault) return -5;
    ScrnInfoPtr scrn = p->current->scrn;
    NVPtr n = NVPTR(scrn);
    if (!n || n->NoAccel || n->ShadowFB || n->wfb_enabled || !n->scanout ||
        !n->scanout->map || n->Architecture >= NV_ARCH_50) return -95;
    /* Pre-Tesla allocate_surface uses a linear pitch even with the DDX's
     * tiled_scanout preference. The persistent libdrm map pins this BO. */
    unsigned pitch = (unsigned)scrn->displayWidth * (unsigned)scrn->bitsPerPixel / 8;
    if (!pitch || (uint64_t)pitch * scrn->virtualY > n->scanout->size) return -22;
    int e = nouveau_ddx_sync(p);
    if (e) return e;
    *out = (struct nouveau_ddx_surface){.pixels = n->scanout->map, .offset = n->scanout->offset,
        .bytes = n->scanout->size, .pitch = pitch, .width = scrn->virtualX,
        .height = scrn->virtualY, .bpp = scrn->bitsPerPixel, .depth = scrn->depth};
    return 0;
}
int nouveau_ddx_start(const struct xddx_pci *pci, const struct xddx_services *services,
                      const struct xddx_layout *layout, const struct xddx_mode *mode,
                      struct xddx **out, struct nouveau_ddx_surface *surface)
{
    if (!out || !surface) return -22;
    *out=NULL;
    /* fx-gpunv A9: no option overrides. The DDX takes its own defaults as
     * an X server without an xorg.conf Device section gives them
     * (xf86-video-nouveau 1.0.1 nv_driver.c 816-842): GLXVBlank stays its
     * X_DEFAULT (disabled; can_sync_to_vblank answers false, so a DRI2
     * swap blits at once), PageFlip follows NOUVEAU_GETPARAM_HAS_PAGEFLIP,
     * which both kernels answer 1 (Linux v3.3 nouveau_state.c 1232-1234,
     * v6.1.100 nouveau_abi16.c 233-235); can_exchange still needs
     * DRI2CanFlip (xddx/dri2.c). GL clients pace their swaps on the
     * kernel's vblank themselves (Mesa nouveau.c / Gallium frontend.c
     * through CIUKI_DRM_WAIT_VBLANK). */
    int e=nouveau_ddx_open(pci,services,NULL,0,out);
    if (!e) e=nouveau_ddx_enter(*out,layout,mode);
    if (!e) e=nouveau_ddx_surface(*out,surface);
    return e;
}

int nouveau_ddx_reserve_rows(struct xddx *p,unsigned rows,struct nouveau_ddx_surface *out)
{
    if(!p || p!=xddx_current || !p->current || p->state!=XDDX_ACTIVE || !out)return -22;
    struct xddx_screen *s=p->current;ScrnInfoPtr scrn=s->scrn;
    xf86CrtcConfigPtr config=XF86_CRTC_CONFIG_PTR(scrn);
    if(rows<p->mode.height || rows>4096 || !s->exa ||
       !(s->exa->flags&EXA_HANDLES_PIXMAPS) || !config || !config->funcs || !config->funcs->resize)return -95;
    int e=nouveau_ddx_sync(p);if(e)return e;
    if(rows!=(unsigned)scrn->virtualY && !config->funcs->resize(scrn,scrn->virtualX,(int)rows))return p->fault?-5:-12;
    e=nouveau_ddx_surface(p,out);if(e)return e;
    if(out->height!=rows || (uint64_t)rows*out->pitch>out->bytes ||
       s->screen.pixmap.drawable.height<rows)return -5;
    return xddx_resident_rows(p,rows);
}
int nouveau_ddx_resident_rows(struct xddx *p,unsigned rows)
{ return xddx_resident_rows(p,rows); }
