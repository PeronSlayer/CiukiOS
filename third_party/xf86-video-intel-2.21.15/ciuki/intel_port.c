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
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks = { .wait_answer = wait_answer, .driver_vbe_ddc = driver_vbe_ddc,
    .driver_timeout_proof = driver_timeout_proof, .release_ready = release_ready, .supported_3d = supported_3d,
    .resume_2d = resume_2d };
static const struct xddx_driver driver = { .driver = &record, .mode_valid = valid, .last_row = last_row, .generation_end = generation_end,
    .waits = waits, .wait_count = sizeof(waits) / sizeof(*waits), .hooks = &hooks };
int intel_ddx_open(const struct xddx_pci *p, const struct xddx_services *s,
                   const struct xddx_option *o, unsigned n, struct xddx **out)
{ return xddx_open(&driver, p, s, o, n, out); }

int intel_ddx_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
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
int intel_ddx_destroy(struct xddx *p) { return xddx_destroy(p); }
const char *intel_ddx_fault(const struct xddx *p) { return xddx_fault(p); }
int intel_ddx_leave(struct xddx *p) { return xddx_leave(p); }
int intel_ddx_close(struct xddx *p) { return xddx_close(p); }
int intel_ddx_sync(struct xddx *p) { return xddx_sync(p); }
int intel_ddx_handoff_3d(struct xddx *p) { return xddx_handoff_3d(p); }
int intel_ddx_handback_2d(struct xddx *p) { return xddx_handback_2d(p); }
int intel_ddx_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel) { return xddx_fill(p, x, y, w, h, pixel); }
int intel_ddx_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { return xddx_copy_area(p, sx, sy, dx, dy, w, h); }
int intel_ddx_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg) { return xddx_pattern(p, x, y, w, h, pattern, fg, bg); }
int intel_ddx_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg) { return xddx_expand(p, x, y, w, h, bits, stride, fg, bg); }
int intel_ddx_cursor_image(struct xddx *p, const uint8_t source[512], const uint8_t mask[512]) { return xddx_cursor_image(p, source, mask); }
int intel_ddx_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg) { return xddx_cursor_colors(p, bg, fg); }
int intel_ddx_cursor_move(struct xddx *p, int x, int y) { return xddx_cursor_move(p, x, y); }
int intel_ddx_cursor_show(struct xddx *p, bool show) { return xddx_cursor_show(p, show); }
int intel_ddx_dpms(struct xddx *p, int mode) { return xddx_dpms(p, mode); }
int intel_ddx_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb) { return xddx_palette(p, first, count, rgb); }
