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
#include "via_accel.h"
#include "via_cursor.h"
#include "chrome_port.h"
#include "xddx_dri.h"
#include <limits.h>
#include "xddx_xvmc.h"
#include "xddx_xv.h"
#include "xddx_protocol.h"
#include "resource.h"
#include "via_xvmc_client.h"
#include <X11/extensions/XvMCproto.h>

extern DriverRec VIA;
struct chrome_port {
    struct xddx *server;
    const struct chrome_platform *platform;
    uint64_t generation;
    unsigned applications;
    bool application_video;
    struct chrome_application *clients;
    uint8_t recovery_pixels[8*8*4];
    bool recovery_pixels_valid;
    bool command_dma;
    bool retiring;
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
int chrome_port_application_retire(struct chrome_port *p, struct chrome_application *a, uint32_t pid)
{ (void)p;(void)pid;return a ? -95 : 0; }
#endif
static int live(struct chrome_port *port)
{
    if (!port || !port->server || !port->platform) return -22;
    if (port->server->recovering) return -11;
    if (!port->platform->lease_valid(port->platform->services.ctx, port->generation)) return -116;
    return 0;
}
static bool yes(void) { return true; }
static int work_begin(struct chrome_port *p)
{ int e=live(p);return e?e:xddx_dri1_lent_resume(p->server); }
static int work_end(struct chrome_port *p,int error)
{ int e=xddx_dri1_lent_pause(p->server);return error?error:e; }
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
        (!xddx_current->recovering && (via->accel_quarantined || via->xv_surface_quarantined || via->native_vt_failed))) return false;
    /* A status bit alone cannot retire resources used by DMA/another
     * engine. The existing generation-checked owner supplies the stop. */
    return xddx_current->sv->gpu_quiesce &&
        !xddx_current->sv->gpu_quiesce(xddx_current->sv->ctx);
}

static int recover_init(ScrnInfoPtr scrn)
{
    VIAPtr via=VIAPTR(scrn);
    if (!via || via->KMS || via->NoAccel || via->resize_retained_bo || !via->cb.buf ||
        !via->exaDriverPtr || !via->exa_sync_bo || !via->markerBuf || !via->vq_bo) return -5;
    if (!via->video_regs_valid) viaSaveVideo(scrn);
    if (xddx_current->fault) return -5;
    struct chrome_port *p=xddx_current->recovery_private;
    if (!p) return -22;
    via->agpDMA=p->command_dma;
    viaNativeRecoverEngines(scrn);
    return xddx_current->fault ? -5 : 0;
}

static int recovery_fail(const char *reason)
{ if (!xddx_current->fault) xddx_current->fault=reason;return -5; }
static int recover_test(ScrnInfoPtr scrn)
{
    VIAPtr via=VIAPTR(scrn);
    ExaDriverPtr exa=via->exaDriverPtr;
    PixmapPtr pixmap=scrn->pScreen->GetScreenPixmap(scrn->pScreen);
    struct chrome_port *p=xddx_current->recovery_private;
    if (!p || !pixmap || !pixmap->devPrivate.ptr || pixmap->devKind<=0 ||
        scrn->virtualX<8 || scrn->virtualY<8 ||
        (scrn->bitsPerPixel!=16 && scrn->bitsPerPixel!=32)) return -22;
    unsigned cpp=scrn->bitsPerPixel/8;
    uint8_t *pixels=pixmap->devPrivate.ptr;
    if (!viaNativeAccelIdle(scrn,TRUE)) return -5;
#ifdef HAVE_DRI
    if (via->directRenderingType==DRI_1 && xddx_dri1_recover_lock(xddx_current))
        return recovery_fail("openchrome_recovery_lock");
#endif
    /* A failed pixel/marker test keeps its saved pixels in the retained
     * port. A later successful recovery restores the original picture. */
    if (!p->recovery_pixels_valid) {
        for (unsigned y=0;y<8;y++) memcpy(p->recovery_pixels+y*8*cpp,pixels+y*pixmap->devKind,8*cpp);
        p->recovery_pixels_valid=true;
    }
    uint8_t expected[8*8*4];
    for (unsigned y=0;y<8;y++) for (unsigned x=0;x<8*cpp;x++) {
        expected[y*8*cpp+x]=(uint8_t)(19+y*37+x*13);
        pixels[y*pixmap->devKind+x]=expected[y*8*cpp+x];
    }
    mem_barrier();
    for (unsigned y=0;y<4;y++) memcpy(expected+(y+4)*8*cpp+4*cpp,expected+y*8*cpp,4*cpp);
    Bool agp=via->agpDMA;
    via->agpDMA=FALSE; /* Original PCI blitter path, independent of the ring. */
    Bool prepared=exa->PrepareCopy(pixmap,pixmap,1,1,GXcopy,~0u);
    if (prepared) { exa->Copy(pixmap,0,0,4,4,4,4); exa->DoneCopy(pixmap); }
    via->agpDMA=agp;
    if (!prepared || !viaNativeAccelIdle(scrn,TRUE)) return -5;
    for (unsigned y=0;y<8;y++) for (unsigned x=0;x<8*cpp;x++)
        if (pixels[y*pixmap->devKind+x]!=expected[y*8*cpp+x]) return recovery_fail("openchrome_recovery_pixels");
    if (via->agpDMA) {
        /* Original EXA MarkSync emits a blit through command DMA to its
         * owned sync BO. Poison both the CPU word and cached read so an old
         * completion can never pass the new marker round trip. */
        CARD32 next=(via->curMarker+1)&0x7fffffffu;
        via->lastMarkerRead=next^(1u<<30);
        *(volatile CARD32 *)via->markerBuf=via->lastMarkerRead;
        mem_barrier();
        CARD32 marker=exa->MarkSync(scrn->pScreen);
        if (marker!=next || xddx_current->fault) return recovery_fail("openchrome_recovery_marker");
        if (via->cb.pos) via->cb.flushFunc(&via->cb);
        exa->WaitMarker(scrn->pScreen,(int)marker);
        if (xddx_current->fault || *(volatile CARD32 *)via->markerBuf!=marker)
            return recovery_fail("openchrome_recovery_marker");
    }
#ifdef HAVE_DRI
    if (via->directRenderingType==DRI_1) {
        if (via->XvMCEnabled && !viaNativeXvMCRecover(scrn)) return recovery_fail("openchrome_recovery_decoder");
        /* Original interrupted LeaveVT snapshot, if any, belongs to these
         * same BOs. Restore through the original checked DMA path. */
        if (via->driOffScreenSave) viaDRIOffscreenRestore(scrn);
        if (xddx_current->fault || via->driOffScreenSave) return recovery_fail("openchrome_recovery_offscreen");
    }
#endif
    viaNativeRecoverVideo(scrn);
    if (xddx_current->fault || !viaNativeAccelIdle(scrn,TRUE)) return -5;
    if (xddx_current->current->cursor && xddx_current->cursor_shown &&
        xddx_cursor_show(xddx_current,true)) return -5;
    for (unsigned y=0;y<8;y++) memcpy(pixels+y*pixmap->devKind,p->recovery_pixels+y*8*cpp,8*cpp);
    mem_barrier();
    return 0;
}

static int recover_commit(ScrnInfoPtr scrn)
{
    VIAPtr via=VIAPTR(scrn);
    struct chrome_port *p=xddx_current->recovery_private;
    int e=p && p->platform->recover_publish ? p->platform->recover_publish(p->platform->services.ctx) : 0;
    if (e) return e;
    via->accel_quarantined=via->xv_surface_quarantined=via->native_vt_failed=FALSE;
    if (p) p->recovery_pixels_valid=false;
    if (xddx_current->current->exa) xddx_current->current->exa->needsSync=FALSE;
    return 0;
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
    .recover_init=recover_init,.recover_test=recover_test,.recover_commit=recover_commit,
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
    if (!e) e=work_end(p,0);
    if (!e && p->server->current) p->command_dma=VIAPTR(p->server->current->scrn)->agpDMA;
    return e;
}
int chrome_port_leave(struct chrome_port *p)
{
    int e=live(p);if(e)return e;
    /* An interrupted final detach retries its commit without reacquiring a
     * client hardware lock on a device whose original LeaveVT completed. */
    if (p->server->state==XDDX_AWAY) return xddx_leave(p->server);
    e=work_begin(p);return e?e:work_end(p,xddx_leave(p->server));
}
/* fx-chromerec Part 9 (review r6 finding 3): the register half of the
 * retaining owner's "failed return = parked again" contract. X.Org 1.7.7
 * sets vtSema before EnterVT (xf86Events.c:546-549), so the FatalError of a
 * refused EnterVT reaches AbortDDX, which runs LeaveVT for that screen
 * (xf86Init.c:1227-1261). OpenChrome 0.6.0 VIAEnterVT_internal saves every
 * CRTC and output first (upstream/src/via_driver.c:311-322) and then
 * programs the mode (xf86SetDesiredModes, :324-325); VIALeaveVT ends,
 * after its DRI block (:362-377: DRILock, viaAccelSync, ring cleanup), with
 * a tail of register writes only: viaSaveVideo unless IsSecondary
 * (:379-381), every output->funcs->restore (:383-388), every
 * crtc->funcs->restore (:390-395).
 * That tail runs here through the upstream callbacks, unchanged, in the
 * generated view's order (its 0.2.903 mono cursor store after the video
 * save, only when the refused EnterVT's viaMonoCursorRestore consumed the
 * park's image). No DRI lock and no engine wait, so it is safe beside an
 * unproven engine (the Part 7 panic-home rule). Only a refused EnterVT is
 * unwound (the server stayed AWAY); one that completed is an entered
 * device. EnterVT stopped while saving (native_vt_saved false) programmed
 * nothing. An earlier fault is set aside as chrome_port_cpu_idle does, not
 * held in fault_hold: OpenChrome's driver_halt_on_fault hook makes the
 * server suppress every register access while fault_hold is set
 * (xserver.c xddx_inb/outb, xddx_mmio_write). The first fault stays the
 * reported one; a fault of the tail itself fails the unwind. Returns 1 when
 * registers were restored (the next return must program the mode again,
 * chrome_port_vt_reenter), 0 when EnterVT wrote nothing, <0 on failure.
 * fx-chromerec Part 10 (review r7 finding 5): keyed by the durable state,
 * not by the attempt: a server still AWAY whose EnterVT snapshot is complete
 * (native_vt_saved, set by VIAEnterVT_core after its saves and cleared only
 * by a LeaveVT tail that ran without a fault) still owes the restore, even
 * when this attempt refused before EnterVT (a dri1 fault in xddx_enter, a
 * failed retry recovery) and the earlier attempt's tail faulted. */
int chrome_port_vt_unwind(struct chrome_port *p)
{
    if (!p) return -22;
    struct xddx *server = p->server;
    struct xddx_screen *screen = server->current;
    if (server != xddx_current || !screen || !screen->scrn || !screen->scrn->driverPrivate) return -16;
    ScrnInfoPtr scrn = screen->scrn;
    VIAPtr via = VIAPTR(scrn);
    /* fx-chromerec Part 11 (review r8 finding 1): "nothing owed" only when
     * no snapshot is owed. A server that is not AWAY (EnterVT completed and
     * left it ACTIVE) keeps Part 9's refusal: its registers are an entered
     * device's, and the full VIALeaveVT is not register-only. */
    if (!via->native_vt_saved) return 0;   /* nothing owed */
    if (server->state != XDDX_AWAY || server->recovering || server->fault_hold ||
        server->event_dispatch || server->framebuffer_owner || server->mapping_callbacks) return -16;
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(scrn);
    const char *earlier = server->fault;
    server->fault = NULL; server->recovering = true; via->native_vt_entering = TRUE;
    xddx_wait_begin();
    if (!via->IsSecondary)
        viaSaveVideo(scrn);
    if (!server->fault && via->native_mono && !via->native_mono->CursorImage)
        viaMonoCursorStore(scrn);
    for (int i = 0; i < config->num_output && !server->fault; i++) {
        xf86OutputPtr output = config->output[i];
        if (output->funcs->restore)
            output->funcs->restore(output);
    }
    for (int i = 0; i < config->num_crtc && !server->fault; i++) {
        xf86CrtcPtr crtc = config->crtc[i];
        if (crtc->funcs->restore)
            crtc->funcs->restore(crtc);
    }
    const char *own = server->fault;
    via->native_vt_entering = FALSE; server->recovering = false;
    server->fault = earlier ? earlier : own;
    if (own) return -5;
    via->native_vt_saved = FALSE;   /* as VIALeaveVT after its tail */
    return 1;
}
/* fx-chromerec Part 9: the register head of EnterVT for a return whose
 * previous attempt was unwound (chrome_port_vt_unwind) and whose retry was
 * certified by the owner's recovery. xddx_recover publishes the screen
 * ACTIVE without EnterVT (a verified VT return), which was enough while a
 * refused EnterVT left its mode programmed; after the unwind the registers
 * hold the state EnterVT saved on entry. This runs OpenChrome 0.6.0
 * VIAEnterVT_internal's register part through the upstream callbacks,
 * unchanged: every crtc->funcs->save and output->funcs->save
 * (upstream/src/via_driver.c:311-322), xf86SetDesiredModes (:324-325) and
 * viaRestoreVideo unless IsSecondary (:328-330), with the generated view's
 * 0.2.903 mono cursor restore before the video restore. Its DRI block
 * (:332-339: ring init, offscreen restore, DRIUnlock) is not repeated: the
 * recovery re-initialised the engines and the return transaction owns the
 * DRI lock (chrome_port_return_commit). A snapshot an earlier refused head
 * already took is kept, so the next LeaveVT restores the state at the
 * first entry. A failure leaves the server ACTIVE with its fault: an
 * entered device (the lane report's residual), retried by the next
 * recovery. fx-chromerec Part 10 (review r7 finding 6): also after an
 * in-attempt recovery whose EnterVT did not complete, and followed by the
 * step xddx_enter runs after a successful EnterVT (xddx_vt_colormap:
 * CMapEnterVT's palette and xf86VTSwitch's SaveScreen, skipped when the
 * scanout was kept), so an 8-bit visual gets its colormap back. */
int chrome_port_vt_reenter(struct chrome_port *p)
{
    if (!p) return -22;
    struct xddx *server = p->server;
    struct xddx_screen *screen = server->current;
    if (server != xddx_current || !screen || !screen->scrn || !screen->scrn->driverPrivate ||
        server->state != XDDX_ACTIVE || server->recovering || server->fault || server->fault_hold ||
        server->event_dispatch || server->framebuffer_owner || server->mapping_callbacks) return -16;
    ScrnInfoPtr scrn = screen->scrn;
    VIAPtr via = VIAPTR(scrn);
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(scrn);
    xddx_wait_begin();
    if (!via->native_vt_saved) {
        for (int i = 0; i < config->num_crtc && !server->fault; i++) {
            xf86CrtcPtr crtc = config->crtc[i];
            if (crtc->funcs->save)
                crtc->funcs->save(crtc);
        }
        for (int i = 0; i < config->num_output && !server->fault; i++) {
            xf86OutputPtr output = config->output[i];
            if (output->funcs->save)
                output->funcs->save(output);
        }
        if (!server->fault) via->native_vt_saved = TRUE;
    }
    if (!server->fault && !xf86SetDesiredModes(scrn) && !server->fault)
        server->fault = "openchrome_vt_reenter_mode";
    if (!server->fault && via->native_mono)
        viaMonoCursorRestore(scrn);
    if (!server->fault && !via->IsSecondary)
        viaRestoreVideo(scrn);
    int e = server->fault ? -5 : xddx_vt_colormap(server);
    if (!e) return 0;
    via->native_vt_failed = TRUE;   /* as VIAEnterVT_internal on a refusal */
    return e;
}
int chrome_port_return_begin(struct chrome_port *p)
{ int e=live(p);return e?e:xddx_dri1_return_begin(p->server); }
int chrome_port_return_commit(struct chrome_port *p)
{ int e=live(p);return e?e:xddx_dri1_return_commit(p->server); }
int chrome_port_return_abort(struct chrome_port *p)
{ return p ? xddx_dri1_return_abort(p->server) : -22; }
int chrome_port_recover_lock(struct chrome_port *p)
{ int e=live(p);return e?e:xddx_dri1_recover_lock(p->server); }
/* fx-chromerec Part 7 (review r4 finding 5): a refused recovery admission
 * releases only the reference chrome_port_recover_lock added. */
int chrome_port_lock_depth(struct chrome_port *p)
{ return p ? xddx_dri1_lock_depth(p->server) : -22; }
int chrome_port_recover_rollback(struct chrome_port *p,int depth)
{ return p ? xddx_dri1_recover_rollback(p->server,depth) : -22; }
int chrome_port_recover(struct chrome_port *p,bool verified_vt_return)
{
    int e=live(p);
    if (e) return e;
    p->server->recovery_private=p;
    e=xddx_recover(p->server,verified_vt_return);
    p->server->recovery_private=NULL;
    return e;
}
bool chrome_port_cpu_idle(struct chrome_port *p)
{
    if (!p || p->server!=xddx_current || !p->server->current || p->server->recovering) return false;
    struct xddx *server=p->server;
    const char *fault=server->fault;
    server->fault=NULL;server->recovering=true;
    xddx_wait_begin();
    bool idle=viaNativeAccelIdle(server->current->scrn,TRUE) && !server->fault;
    server->recovering=false;
    if (fault) server->fault=fault;
    return idle;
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
    if(!e)e=xddx_dri1_lent_resume(p->server);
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
    struct xddx *server=p->server;
    bool failed=server->fault || server->recovery_failed || (server->current && server->current->dri1_vt_retained);
    const char *fault=server->fault;
    enum xddx_state state=server->state;
    if (failed) {
        if (!p->platform->services.gpu_quiesce || p->platform->services.gpu_quiesce(p->platform->services.ctx)) return -16;
        server->recovering=true;server->fault=NULL;
        server->retiring_failed=true;
        p->retiring=true;
        if (server->current) server->current->dri1_vt_retained=false;
        server->state=XDDX_ACTIVE;
    }
    e=xddx_dri1_lent_resume(server);
    if(!e)e=xddx_destroy(server);
    if(e && failed) {
        p->retiring=false;
        server->retiring_failed=false;
        server->recovering=false;server->state=state;
        if(fault && !server->fault)server->fault=fault;
    }
    if (!e) p->platform->services.free(p->platform->services.ctx,p,sizeof(*p));
    return e;
}
