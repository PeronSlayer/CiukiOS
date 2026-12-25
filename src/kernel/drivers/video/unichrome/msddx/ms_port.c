/* The modesetting DDX's own Probe, PreInit, ScreenInit and VT callbacks on
 * the one native server (fx-chromeh6 part 3, D2), as nv2d/ddx/nouveau_port.c
 * hosts nouveau's. SPDX-License-Identifier: MIT */
#include "config.h"
#include "xf86.h"
#include "xf86Crtc.h"
#include "xf86drm.h"
#include "xf86drmMode.h"
#include "compat-api.h"
#include "driver.h"
#include "ms_port.h"
#include "xddx_drm.h"
extern DriverRec modesetting;

/* chrome9_kms.c chrome9_primary_formats: XRGB8888 only, and
 * chrome9_gem_dumb_create accepts bpp 32 only. */
static int valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned ram)
{
    (void)device; (void)ram;
    if (!l || !m || l->bpp != 32 || l->depth != 24 || m->width < 320 || m->height < 200 ||
        m->width > 4096 || m->height > 4096 || l->pitch_pixels < m->width || l->pitch_pixels > 4096)
        return -22;
    return 0; /* the KMS outputs (drmmode_output_get_modes) choose the timing */
}
static int last_row(ScrnInfoPtr s) { return s->virtualY - 1; }
static bool individual_modes(void) { return true; }
static bool release_ready(ScrnInfoPtr scrn)
{
    struct xddx *p = xddx_current;
    (void)scrn;
    /* A failed DRM request (quarantined module, revoked lease) keeps every
     * object and mapping for the owner's retained teardown. */
    return p && p->state != XDDX_AWAY && !p->fault;
}
static int abort_start(ScrnInfoPtr scrn)
{
    if (scrn->vtSema && scrn->LeaveVT) scrn->LeaveVT(scrn->scrnIndex, 0);
    return xddx_current->fault ? -5 : 0;
}
static void dispose(ScrnInfoPtr scrn)
{
    xddx_events_release((unsigned long)scrn->scrnIndex + 1);
    if (scrn->FreeScreen) scrn->FreeScreen(scrn->scrnIndex, 0);
}
static void generation_end(ScrnInfoPtr scrn, bool failed)
{
    (void)failed;
    xddx_events_release((unsigned long)scrn->scrnIndex + 1);
}
static bool halt(void) { return true; }
static const struct xddx_hooks hooks = {
    .individual_modes = individual_modes, .screen_dispose = dispose, .release_ready = release_ready,
    .driver_halt_on_fault = halt, .driver_timeout_proof = halt, .driver_abort_start = abort_start,
};
static const struct xddx_driver driver = {
    .driver = &modesetting, .mode_valid = valid, .last_row = last_row,
    .generation_end = generation_end, .hooks = &hooks
};
int chrome9_ddx_open(const struct xddx_pci *pci, const struct xddx_services *services, struct xddx **out)
{
    if (!services || !services->drm) return -95;
    return xddx_open(&driver, pci, services, NULL, 0, out);
}
int chrome9_ddx_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p->fault) return -5;
    return xddx_enter(p, l, m);
}
int chrome9_ddx_leave(struct xddx *p) { return xddx_leave(p); }
int chrome9_ddx_destroy(struct xddx *p) { return xddx_destroy(p); }
int chrome9_ddx_sync(struct xddx *p) { return xddx_sync(p); }
int chrome9_ddx_dispatch(struct xddx *p) { return xddx_dispatch(p); }
static modesettingPtr screen_ms(const struct xddx *p)
{
    if (!p || p->state != XDDX_ACTIVE || !p->current || !p->current->scrn) return NULL;
    return modesettingPTR(p->current->scrn);
}
bool chrome9_ddx_cursor_capable(const struct xddx *p)
{
    modesettingPtr ms = screen_ms(p);
    return ms && !p->fault && p->current->cursor && !ms->drmmode.sw_cursor;
}
/* The presenter's 32x32 cursor in the X bitmap format xddx_cursor_image
 * takes (64 rows of 8 bytes, least significant bit leftmost). */
static void bitmap(const uint32_t rows[32], uint8_t out[64 * 8])
{
    memset(out, 0, 64 * 8);
    for (unsigned y = 0; y < 32; y++)
        for (unsigned x = 0; x < 32; x++)
            if (rows[y] & (0x80000000u >> x)) out[y * 8 + x / 8] |= (uint8_t)(1u << (x & 7));
}
int chrome9_ddx_cursor_image(struct xddx *p, const uint32_t mask[32], const uint32_t image[32],
                             uint32_t bg_rgb, uint32_t fg_rgb)
{
    if (!p || p->fault) return -5;
    if (!mask || !image) return -22;
    if (!chrome9_ddx_cursor_capable(p)) return -95;
    uint8_t source[64 * 8], shape[64 * 8];
    bitmap(image, source); bitmap(mask, shape);
    int e = xddx_cursor_use(p, 0, 0);
    if (!e) e = xddx_cursor_colors(p, bg_rgb, fg_rgb);
    if (!e) e = xddx_cursor_image(p, source, shape);
    /* drmmode_load_cursor_argb falls back to the software cursor when the
     * module refuses MODE_CURSOR (no cursor plane: cursor_sf off). */
    if (!e && !chrome9_ddx_cursor_capable(p)) e = -95;
    return p->fault ? -5 : e;
}
int chrome9_ddx_cursor_move(struct xddx *p, int x, int y)
{
    if (!p || p->fault) return -5;
    int e = xddx_cursor_move(p, x, y); return p->fault ? -5 : e;
}
int chrome9_ddx_cursor_show(struct xddx *p, bool show)
{
    if (!p || p->fault) return -5;
    int e = xddx_cursor_show(p, show); return p->fault ? -5 : e;
}
const char *chrome9_ddx_fault(const struct xddx *p) { return xddx_fault(p); }
int chrome9_ddx_surface(struct xddx *p, struct chrome9_ddx_surface *out)
{
    modesettingPtr ms = screen_ms(p);
    if (!ms || !out || p->fault) return -5;
    ScrnInfoPtr scrn = p->current->scrn;
    struct dumb_bo *front = ms->drmmode.front_bo;
    /* ShadowFB stays off: chrome9 does not report DRM_CAP_DUMB_PREFER_SHADOW
     * (driver.c PreInit: prefer_shadow from the capability). */
    if (!front || !front->ptr || ms->drmmode.shadow_enable || !ms->drmmode.fb_id) return -95;
    uint64_t need = (uint64_t)front->pitch * (unsigned)scrn->virtualY;
    if (!front->pitch || need > front->size || (unsigned)scrn->bitsPerPixel != 32) return -22;
    *out = (struct chrome9_ddx_surface){.pixels = front->ptr, .bytes = front->size, .pitch = front->pitch,
        .width = (uint32_t)scrn->virtualX, .height = (uint32_t)scrn->virtualY,
        .bpp = (uint32_t)scrn->bitsPerPixel, .depth = (uint32_t)scrn->depth, .fb_id = ms->drmmode.fb_id};
    return 0;
}
int chrome9_ddx_start(const struct xddx_pci *pci, const struct xddx_services *services,
                      const struct xddx_layout *layout, const struct xddx_mode *mode,
                      struct xddx **out, struct chrome9_ddx_surface *surface)
{
    if (!out || !surface) return -22;
    *out = NULL;
    /* No option overrides: an X server without a Device section's options
     * (driver.c Options: SWcursor off, kmsdev default, ShadowFB from the
     * capability). */
    int e = chrome9_ddx_open(pci, services, out);
    if (!e) e = chrome9_ddx_enter(*out, layout, mode);
    if (!e) e = chrome9_ddx_surface(*out, surface);
    /* The server's first cursor load, as 1.7.7's start shows the root
     * window's cursor (dix/main.c InitRootWindow, then InitCoreDevices ->
     * devices.c EnableDevice -> events.c InitializeSprite -> DisplayCursor
     * -> xf86CursorSetCursor): the release
     * learns there whether the module has a cursor plane
     * (drmmode_load_cursor_argb: MODE_CURSOR refused -> sw_cursor), so the
     * owner's capabilities are final from the start. A transparent shape,
     * hidden: the presenter defines its own pointer. */
    if (!e && chrome9_ddx_cursor_capable(*out)) {
        static const uint32_t clear[32];
        int c = chrome9_ddx_cursor_image(*out, clear, clear, 0, 0);
        if (c && c != -95) e = c;
        if (!e && chrome9_ddx_cursor_capable(*out)) e = chrome9_ddx_cursor_show(*out, false);
    }
    return e;
}
