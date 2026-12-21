/* Intel legacy DDX instance. SPDX-License-Identifier: MIT */
#include "config.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#include "i810.h"
#pragma clang diagnostic pop
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "intel_port.h"
#include "../../../../sdk/mesa/drivers/i810/glx_wire.h"
#include "../upstream/src/legacy/legacy.h"

static Bool probe(DriverPtr d, int flags)
{
    struct xddx *p = xddx_current;
    if (!p || p->pci.vendor != 0x8086) return FALSE;
    switch (p->pci.device) {
    case PCI_CHIP_I810: case PCI_CHIP_I810_DC100: case PCI_CHIP_I810_E: case PCI_CHIP_I815: break;
    default: return FALSE;
    }
    if (flags & PROBE_DETECT) return TRUE;
    ScrnInfoPtr s = xf86ConfigPciEntity(NULL, 0, 0, NULL, NULL, NULL, NULL, NULL, NULL);
    if (!s) return FALSE;
    s->driverVersion = INTEL_VERSION;
    s->driverName = INTEL_DRIVER_NAME;
    s->name = INTEL_NAME;
    s->driverPrivate = (void *)(uintptr_t)1;
    return lg_i810_init(s);
}
static DriverRec record = { .driverVersion = INTEL_VERSION, .driverName = INTEL_DRIVER_NAME,
    .Probe = probe, .AvailableOptions = lg_i810_available_options };
static int valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned ram)
{
    (void)device;
    if (!l || !m || (l->bpp != 8 && l->bpp != 16 && l->bpp != 24) ||
        (l->depth != 8 && l->depth != 15 && l->depth != 16 && l->depth != 24) ||
        (l->bpp == 8) != (l->depth == 8) || (l->bpp == 24) != (l->depth == 24) ||
        l->pitch_pixels < m->width || l->pitch_pixels > 4096 || l->pitch_pixels % 64 ||
        m->height < 200 || m->height > 1200 ||
        (ram && (uint64_t)l->pitch_pixels * (l->bpp / 8) * m->height > (uint64_t)ram * 1024)) return -22;
    /* PreInit's original clock/CRTC/ValidMode checks decide the actual
     * timing, including EDID modes absent from the server's default table. */
    return m->width >= 320 && m->width <= 4096 ? 0 : -22;
}
/* ScreenInit can fail before the driver installs its CloseScreen wrapper.
 * Release its heap records just as CloseScreen does. Shared AGP cleanup owns
 * every successfully allocated key, including keys upstream discarded after
 * an optional bind failed. */
static void generation_end(ScrnInfoPtr scrn, bool failed)
{
    struct xddx_screen *s = xddx_screen(scrn);
    I810Ptr i = I810PTR(scrn);
    if (!i || ((uintptr_t)i & 1)) return;
    if (failed) {
        if (i->AccelInfoRec) {
            xfree(i->AccelInfoRec->ScanlineColorExpandBuffers);
            XAADestroyInfoRec(i->AccelInfoRec);
            i->AccelInfoRec = NULL;
        }
        xfree(i->ScanlineColorExpandBuffers);
        i->ScanlineColorExpandBuffers = NULL;
        if (i->CursorInfoRec && (!s || s->cursor != i->CursorInfoRec))
            xf86DestroyCursorInfoRec(i->CursorInfoRec);
        i->CursorInfoRec = NULL;
        xfree(i->LpRing); i->LpRing = NULL;
        i->DoneFrontAlloc = FALSE;
        i->GttBound = 0;
        i->FbBase = i->MMIOBase = NULL;
    } else if (s) s->cursor = NULL; /* I810CloseScreen already freed it */
}
static const struct xddx_wait waits[] = {
    { LP_RING + RING_HEAD, 32, true, 0, 0, 0 }
};
static uint32_t wait_answer(const struct xddx_wait *w)
{
    struct xddx *p = xddx_current;
    if (!p || w->offset != LP_RING + RING_HEAD) return w->done;
    struct xddx_screen *s = p->current;
    if (!s && p->alloc_owner && p->alloc_owner <= XDDX_MAX_SCREENS)
        s = &p->screens[p->alloc_owner - 1];
    I810Ptr i = s && s->scrn ? I810PTR(s->scrn) : NULL;
    return i && !((uintptr_t)i & 1) && i->LpRing ? (uint32_t)i->LpRing->tail : 0;
}
static bool driver_vbe_ddc(void) { return true; }
/* After an engine timeout, release waits for the owner's gpu_quiesce proof
 * (xddx_release_ready) and never re-synchronizes the timed-out ring. */
static bool driver_timeout_proof(void) { return true; }
static bool release_ready(ScrnInfoPtr scrn)
{
    (void)scrn;
    struct xddx *p = xddx_current;
    return p && ((!p->engine_timeouts && p->state != XDDX_BORROWED_3D) ||
                 (p->sv->gpu_quiesce && !p->sv->gpu_quiesce(p->sv->ctx)));
}
static bool supported_3d(void) { return true; }
static int resume_2d(ScrnInfoPtr scrn)
{
    /* Original I810DRISwapContext DRI_3D_SYNC action, after the native
     * owner's stop proof. The original XAA sync publishes the cache flush. */
    I810RefreshRing(scrn);
    I810SelectBuffer(scrn, I810_SELECT_FRONT);
    I810Sync(scrn);
    if (I810PTR(scrn)->AccelInfoRec) I810PTR(scrn)->AccelInfoRec->NeedToSync = FALSE;
    return 0;
}
static int last_row(ScrnInfoPtr s) { return I810PTR(s)->FbMemBox.y2 - 1; }
/* fx-intelops round 4 item 3: a server with a DRM provider (the i810 DRM
 * module's, intelddx/owner.c) runs the checked failed-start path
 * (server.c close_screen), which restores through the driver's hook instead
 * of the legacy LeaveVT branch. As X.Org after a failed I810ScreenInit: the
 * VT is left (I810LeaveVT syncs the ring and restores the mode) only if the
 * screen entered it; a latched access fault refuses (retained). */
static int abort_start(ScrnInfoPtr scrn)
{
    if (xddx_current && xddx_current->fault) return -5;
    if (!scrn->vtSema) return 0;
    scrn->LeaveVT(scrn->scrnIndex, 0);
    if (xddx_current && xddx_current->fault) return -5;
    scrn->vtSema = FALSE;
    return 0;
}
/* Native table admission for the pinned i810 Mesa provider. */
static bool glx_configs_valid(const void *records, unsigned count)
{
        /* i810screen.c i810FillInModes + common/utils.c driCreateConfigs:
         * 16-bit depth, stencil 0/8, single/double, accumulation 0/16.
         * Validate the complete pinned provider set before publishing any
         * global visual. One process cannot omit/poison another's formats. */
        if (count != 8) return false;
        const struct cm_i810_glx_config *config = records;
        unsigned seen = 0;
        for (uint32_t i = 0; i < count; i++) {
            unsigned accum = config[i].accum_red;
            if (config[i].red != 5 || config[i].green != 6 || config[i].blue != 5 || config[i].alpha ||
                config[i].depth != 16 || (config[i].stencil != 0 && config[i].stencil != 8) ||
                config[i].double_buffer > 1 || (accum != 0 && accum != 16) ||
                config[i].accum_green != accum || config[i].accum_blue != accum || config[i].accum_alpha != 0 ||
                config[i].transparent != 0x8000u /* GLX_NONE */ ||
                config[i].rating != ((accum || config[i].stencil) ? 0x8001u /* GLX_SLOW_CONFIG */ : 0x8000u)) {
                return false;
            }
            unsigned bit = 1u << (config[i].double_buffer | (!!config[i].stencil << 1) | (!!accum << 2));
            if (seen & bit) return false;
            seen |= bit;
        }
    return true;
}
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks = { .wait_answer = wait_answer, .driver_vbe_ddc = driver_vbe_ddc,
    .driver_timeout_proof = driver_timeout_proof, .release_ready = release_ready, .supported_3d = supported_3d,
    .glx_configs_valid = glx_configs_valid, .resume_2d = resume_2d, .driver_abort_start = abort_start };
static const struct xddx_driver driver = { .driver = &record, .mode_valid = valid, .last_row = last_row, .generation_end = generation_end,
    .waits = waits, .wait_count = sizeof(waits) / sizeof(*waits), .hooks = &hooks };
int intel_ddx_open(const struct xddx_pci *p, const struct xddx_services *s,
                   const struct xddx_option *o, unsigned n, struct xddx **out)
{ return xddx_open(&driver, p, s, o, n, out); }

/* fx-intelops round 6: every entry below is one native request of the
 * DRI1 screen (xddx_request_begin/end, xddx/dri.c): the DRM lock and
 * I810DRISwapContext's LockHeld around it, released when it returns. */
#define NATIVE_REQUEST(p, call) do { int e_ = xddx_request_begin(p); if (e_) return e_; e_ = (call); xddx_request_end(p); return e_; } while (0)
static int enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (p && (p->fault || p->engine_timeouts)) return -5;
    int e = xddx_enter(p, l, m);
    if (!e && p->current) {
        I810Ptr i = I810PTR(p->current->scrn);
        /* X server cursor policy: I810UseHWCursor returns FALSE without
         * physical cursor backing. No native cursor request may upload to
         * CursorStart zero (the visible frame) in that case. */
        if (!i->CursorPhysical && p->current->cursor) {
            xf86DestroyCursorInfoRec(p->current->cursor);
            p->current->cursor = NULL;
            i->CursorInfoRec = NULL;
        }
    }
    return e;
}
int intel_ddx_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m) { NATIVE_REQUEST(p, enter(p, l, m)); }
int intel_ddx_destroy(struct xddx *p) { NATIVE_REQUEST(p, xddx_destroy(p)); }
const char *intel_ddx_fault(const struct xddx *p) { return xddx_fault(p); }
int intel_ddx_leave(struct xddx *p) { NATIVE_REQUEST(p, xddx_leave(p)); }
int intel_ddx_close(struct xddx *p) { NATIVE_REQUEST(p, xddx_close(p)); }
int intel_ddx_sync(struct xddx *p) { NATIVE_REQUEST(p, xddx_sync(p)); }
int intel_ddx_handoff_3d(struct xddx *p) { NATIVE_REQUEST(p, xddx_handoff_3d(p)); }
int intel_ddx_handback_2d(struct xddx *p) { NATIVE_REQUEST(p, xddx_handback_2d(p)); }
int intel_ddx_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel) { NATIVE_REQUEST(p, xddx_fill(p, x, y, w, h, pixel)); }
int intel_ddx_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { NATIVE_REQUEST(p, xddx_copy_area(p, sx, sy, dx, dy, w, h)); }
int intel_ddx_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg) { NATIVE_REQUEST(p, xddx_pattern(p, x, y, w, h, pattern, fg, bg)); }
int intel_ddx_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg) { NATIVE_REQUEST(p, xddx_expand(p, x, y, w, h, bits, stride, fg, bg)); }
int intel_ddx_cursor_image(struct xddx *p, const uint8_t source[512], const uint8_t mask[512]) { NATIVE_REQUEST(p, xddx_cursor_image(p, source, mask)); }
int intel_ddx_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg) { NATIVE_REQUEST(p, xddx_cursor_colors(p, bg, fg)); }
int intel_ddx_cursor_move(struct xddx *p, int x, int y) { NATIVE_REQUEST(p, xddx_cursor_move(p, x, y)); }
int intel_ddx_cursor_show(struct xddx *p, bool show) { NATIVE_REQUEST(p, xddx_cursor_show(p, show)); }
int intel_ddx_dpms(struct xddx *p, int mode) { NATIVE_REQUEST(p, xddx_dpms(p, mode)); }
int intel_ddx_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb) { NATIVE_REQUEST(p, xddx_palette(p, first, count, rgb)); }
unsigned intel_ddx_display_width(const struct xddx *p)
{
    if (!p || p != xddx_current || p->driver != &driver || !p->current || !p->current->open ||
        !p->current->scrn || p->current->scrn->displayWidth <= 0) return 0;
    return (unsigned)p->current->scrn->displayWidth;
}
int intel_ddx_dri_screen(struct xddx *p, struct intel_ddx_dri_screen *out)
{
    if (!p || p != xddx_current || p->driver != &driver || !out || !p->current || !p->current->open ||
        !p->current->scrn) return -22;
    struct xddx_screen *s = p->current;
    I810Ptr i = I810PTR(s->scrn);
    Bool capable = FALSE;
    drm_handle_t sarea = 0, frame = 0;
    char *busid = NULL;
    int origin = 0, size = 0, stride = 0, private_size = 0;
    void *private = NULL;
    if (!i || !i->directRenderingEnabled || !DRIQueryDirectRenderingCapable(&s->screen, &capable) || !capable ||
        !DRIOpenConnection(&s->screen, &sarea, &busid)) return -19;
    if (!DRIGetDeviceInfo(&s->screen, &frame, &origin, &size, &stride, &private_size, &private) ||
        !private || private_size != (int)sizeof(I810DRIRec)) return -5;
    const I810DRIRec *r = private;
    if (r->deviceID < 0 || r->width <= 0 || r->height <= 0 || r->cpp <= 0 || r->fbStride <= 0 ||
        r->auxPitchBits < 0 || r->fbOffset < 0 || r->backOffset < 0 || r->depthOffset < 0 ||
        r->textureOffset < 0 || r->textureSize < 0 || r->logTextureGranularity < 0) return -5;
    *out = (struct intel_ddx_dri_screen){.device_id = (uint32_t)r->deviceID, .width = (uint32_t)r->width,
        .height = (uint32_t)r->height, .cpp = (uint32_t)r->cpp, .pitch = (uint32_t)r->fbStride,
        .pitch_bits = (uint32_t)r->auxPitchBits, .front_offset = (uint32_t)r->fbOffset,
        .back_offset = (uint32_t)r->backOffset, .depth_offset = (uint32_t)r->depthOffset,
        .texture_offset = (uint32_t)r->textureOffset, .texture_bytes = (uint32_t)r->textureSize,
        .log_texture_granularity = (uint32_t)r->logTextureGranularity,
        .sarea_priv_offset = r->sarea_priv_offset, .sarea_token = (uint64_t)sarea};
    return 0;
}
unsigned intel_ddx_capabilities(const struct xddx *p)
{
    if (!p || p != xddx_current || p->driver != &driver || p->fault || p->engine_timeouts ||
        p->state != XDDX_ACTIVE || !p->current || !p->current->scrn->vtSema) return 0;
    const struct xddx_screen *s = p->current;
    const I810Rec *i = I810PTR(s->scrn);
    unsigned caps = s->xaa && s->xaa->SetupForSolidFill && s->xaa->SubsequentSolidFillRect &&
        s->xaa->SetupForScreenToScreenCopy && s->xaa->SubsequentScreenToScreenCopy ? 1u : 0u;
    if (s->cursor && i->CursorPhysical) caps |= 2u;
    return caps;
}

/* The server has one running driver instance. The original DDX owns this
 * non-evictable front within its normal AGP allocation; no new BO or GTT
 * allocation is made by the display-platform reference. */
static struct intel_ddx_front retained_front;
static int front_descriptor(struct xddx *p, struct intel_ddx_front *out)
{
    if (!p || p != xddx_current || p->driver != &driver || !out) return -22;
    if (p->mapping_callbacks || p->framebuffer_owner || p->allocator_callbacks || p->event_dispatch) return -16;
    struct xddx_screen *s = p->current;
    if (p->state != XDDX_ACTIVE || p->fault || p->engine_timeouts || !s ||
        !s->open || !s->scrn || !s->scrn->vtSema) return -5;
    ScrnInfoPtr scrn = s->scrn;
    I810Ptr i = I810PTR(scrn);
    DisplayModePtr m = scrn->currentMode;
    /* fx-intelops round 6: with DRI the DDX allocates the front inside the
     * DRM's system memory (i810_dri.c 567-575 drmAgpAlloc/drmAgpBind of
     * sysmemHandle at GTT offset 0, SavedSysMem 476-481; I810AllocateFront
     * 757) and never calls I810AllocateGARTMemory or xf86AcquireGART
     * (i810_driver.c 1585-1592, i810_memory.c 344-349), so GttBound and the
     * server's GART records do not apply. */
    const bool dri = i && i->directRenderingEnabled;
    if (!i || (!dri && !i->GttBound) || !i->DoneFrontAlloc || !m || scrn->frameX0 || scrn->frameY0 ||
        scrn->displayWidth <= 0 || m->HDisplay <= 0 || m->VDisplay <= 0 ||
        m->HDisplay > scrn->displayWidth || m->VDisplay > scrn->virtualY ||
        (scrn->bitsPerPixel != 8 && scrn->bitsPerPixel != 16 && scrn->bitsPerPixel != 24) ||
        i->cpp != scrn->bitsPerPixel / 8 || i->FrontBuffer.Start < 0 ||
        i->FrontBuffer.End < i->FrontBuffer.Start || !p->fb_map || i->FbBase != p->fb_map) return -5;
    uint64_t pitch = (uint64_t)(unsigned)scrn->displayWidth * (unsigned)i->cpp;
    uint64_t bytes = pitch * (unsigned)m->VDisplay, offset = i->FrontBuffer.Start;
    if (!bytes || pitch > UINT32_MAX || bytes > UINT32_MAX || offset > UINT32_MAX ||
        offset + bytes > p->fb_bytes || bytes > i->FrontBuffer.Size ||
        offset + bytes > i->FrontBuffer.End) return -5;
    if (dri) {
        if (!i->sysmemHandle || i->SavedSysMem.Start != 0 || offset + bytes > (uint64_t)i->SavedSysMem.End)
            return -5;
    } else {
        bool bound = false;
        for (unsigned n = 0; n < XDDX_AGP_ALLOCATIONS; n++) {
            const struct xddx_agp_allocation *a = &s->agp[n];
            if (a->live && a->bound && a->key == i->VramKey && a->offset <= offset &&
                offset + bytes <= (uint64_t)a->offset + a->bytes) bound = true;
        }
        if (!bound || p->agp_owner != (unsigned)scrn->scrnIndex + 1) return -5;
    }
    *out = (struct intel_ddx_front){.offset = (uint32_t)offset, .bytes = (uint32_t)bytes,
        .pitch = (uint32_t)pitch, .width = (uint32_t)m->HDisplay, .height = (uint32_t)m->VDisplay,
        .bpp = (unsigned)scrn->bitsPerPixel, .depth = (unsigned)scrn->depth};
    return 0;
}
int intel_ddx_front_retain(struct xddx *p, const void *identity, struct intel_ddx_front *out)
{
    if (!identity || !out) return -22;
    struct intel_ddx_front front;
    int e = front_descriptor(p, &front);
    if (!e && p->scanout_owner) e = -16;
    if (!e) e = xddx_sync(p);
    if (!e) e = xddx_scanout_hold(p, identity);
    if (e) return e;
    retained_front = front;
    *out = front;
    return 0;
}
static int front_access(struct xddx *p, const void *identity, intel_ddx_front_fn fn, void *ctx);
int intel_ddx_front_access(struct xddx *p, const void *identity, intel_ddx_front_fn fn, void *ctx)
{ NATIVE_REQUEST(p, front_access(p, identity, fn, ctx)); }
static int front_access(struct xddx *p, const void *identity, intel_ddx_front_fn fn, void *ctx)
{
    if (!p || p != xddx_current || !identity || !fn) return -22;
    if (p->scanout_owner != identity) return -13;
    struct intel_ddx_front front;
    int e = front_descriptor(p, &front);
    if (!e && (front.offset != retained_front.offset || front.bytes != retained_front.bytes ||
        front.pitch != retained_front.pitch || front.width != retained_front.width ||
        front.height != retained_front.height || front.bpp != retained_front.bpp ||
        front.depth != retained_front.depth)) e = -5;
    if (!e) e = xddx_sync(p);
    if (e) return e;
    p->mapping_callbacks++;
    e = fn(ctx, &front);
    p->mapping_callbacks--;
    if (p->fault || p->engine_timeouts) return -5;
    return e > 0 ? -5 : e;
}
int intel_ddx_front_release(struct xddx *p, const void *identity)
{
    int e = xddx_scanout_release(p, identity);
    if (!e) memset(&retained_front, 0, sizeof(retained_front));
    return e;
}

#include "xddx_glx_dri.h"
int intel_ddx_glx_request(struct xddx *p, const void *identity, struct cm_i810_glx_wire *wire, uint32_t bytes)
{
    if (!p || p != xddx_current || !p->current || !p->current->open) return -19;
    NATIVE_REQUEST(p, xddx_glx_remote_request(&p->current->screen, identity, wire, bytes));
}
