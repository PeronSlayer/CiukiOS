/* fx-r300 continuation 16: the native activation worker of the ATI 6.14.6
 * KMS composition (docs/design/f7-family-radeon-r300.md 21.23).
 * SPDX-License-Identifier: MIT
 *
 * The X server's InitOutput for one Radeon on the bound KMS module, on the
 * shared server (xddx): xddx_open runs the libpciaccess PROBE_DETECT match
 * of DriverRec RADEON (radeon_probe.c:291-309, radeon_device_match), the
 * generation's DRM lease is bound (ciuki_radeon_drm_begin), and xddx_enter
 * runs radeon_pci_probe -> radeon_get_scrninfo (radeon_probe.c:142-232),
 * which selects the KMS entry points only when drmCheckModesettingSupported
 * accepts the device's own bus id, then PreInit_KMS, ScreenInit_KMS and
 * CreateScreenResources_KMS. Nothing here programs the chip: modes, memory
 * and command submission go through the KMS module's ioctls.
 *
 * Teardown follows the server and Linux: CloseScreen (RADEONCloseScreen_KMS
 * drops DRM master; radeon_kms.c:865-901), then the server process's exit,
 * which Linux performs as exit_mm (every GEM mapping the process still has)
 * before exit_files (drm_release of every DRM file it still holds):
 * ATI never closes its DRM file (pRADEONEnt->fd, radeon_kms.c:436-484) or
 * unmaps its front buffer object, the process exit does. Then the
 * generation's lease ends and FreeScreen/the server's memory go
 * (xf86DeleteScreen -> RADEONFreeScreen_KMS). */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "radeon.h"
#include "radeon_drm_native.h"
#include "radeon_kms_activation.h"
#include "xf86drm.h"
#include "xf86Crtc.h"
#include "drmmode_display.h"
#include "radeon_bo.h"
#include "radeon_present.h"
#include "dri2.h"

extern DriverRec RADEON;

/* RADEONPreInitVisual (radeon_driver.c:1315-1370): depths 8, 15, 16 and 24
 * (24 at 32 bpp). KMS scanout on R300-R4xx is linear (no color tiling on a
 * 1.7.7 server: radeon_kms.c PreInit_KMS without EXA_MIXED_PIXMAPS), whose
 * pitch alignment drmmode_get_pitch_align gives as 64 pixels
 * (drmmode_display.c:1210-1216). fx-r300 c25 (design 21.45): the screen is
 * the mode's size (no Display Virtual line: xf86InitialConfiguration sizes
 * virtualX from the mode, kms_virtual_from_mode below) and PreInit_KMS
 * computes displayWidth = RADEON_ALIGN(virtualX, 64) (radeon_kms.c:803-805);
 * the layout's pitch must be exactly that displayWidth, so an 800-pixel
 * mode is an 800-pixel screen on an 832-pixel pitch. The mode itself is
 * validated by the connector's probed list (find_mode). */
static int kms_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned vram_kb)
{
    (void)device; (void)vram_kb;
    if (!l || !m || !m->width || !m->height || m->width > 4096 || m->height > 4096) return -22;
    if (!((l->bpp == 32 && l->depth == 24) || (l->bpp == 16 && (l->depth == 16 || l->depth == 15)) ||
          (l->bpp == 8 && l->depth == 8)))
        return -22;
    if (l->pitch_pixels != CIUKI_RADEON_KMS_PITCH(m->width)) return -22;
    return 0;
}
/* fx-r300 c25: ATI KMS has no Virtual line in its Display subsection; the
 * screen is sized from the mode as X.Org 1.7.7 does without one. */
static bool kms_virtual_from_mode(void) { return true; }
/* XAA's screen clip, unused by EXA: the visible screen's last row. */
static int kms_last_row(ScrnInfoPtr scrn) { return scrn ? scrn->virtualY - 1 : -1; }
/* xf86DeleteScreen (common/xf86Helper.c): the driver's FreeScreen. */
static void kms_screen_dispose(ScrnInfoPtr scrn)
{
    if (scrn && scrn->FreeScreen) scrn->FreeScreen(scrn->scrnIndex, 0);
}
static const char *const kms_modules[] = {"fb", "exa", "ramdac", "shadow", "dri2", NULL};
static const char *const *kms_driver_modules(void) { return kms_modules; }
/* fx-r300 continuation 20 (f7-family-radeon-r300.md 21.31): the KMS
 * server opts in to the shared Render picture layer, so fbPictureInit
 * (radeon_kms.c ScreenInit) creates the screen's PictureScreenRec and
 * exaComposite reaches the R300/R400 Composite hooks radeon_exa_funcs.c
 * installs when RenderAccel is on (its default). */
static bool kms_render(void) { return true; }
static const struct xddx_hooks kms_hooks = {
    .driver_render = kms_render,
    .screen_dispose = kms_screen_dispose,
    .driver_modules = kms_driver_modules,
    .dri2_master = drmIsMaster,
    .dri2_auth = drmAuthMagic,
    .event_ready = ciuki_radeon_drm_event_ready,
    .virtual_from_mode = kms_virtual_from_mode,
};
const struct xddx_driver ciuki_radeon_kms_driver = {
    .driver = &RADEON,
    .mode_valid = kms_mode_valid,
    .last_row = kms_last_row,
    .hooks = &kms_hooks,
};

/* The process exit of a server that never reached a screen, or whose
 * screen closed: views, files, lease (radeon_drm_transport.c
 * ciuki_radeon_drm_exit over the shared core's xddx_drm_fini), then the
 * instance. */
static int finish(struct xddx *p)
{
    int e = ciuki_radeon_drm_exit();
    if (e && e != -22) return e; /* -22: no lease was bound */
    return xddx_destroy(p);
}

int ciuki_radeon_kms_activate(const struct xddx_pci *pci, const struct xddx_services *sv,
                              const struct xddx_option *options, unsigned count,
                              unsigned pid, unsigned generation,
                              const struct xddx_layout *layout, const struct xddx_mode *mode,
                              struct xddx **out)
{
    if (!out || !pci || !sv || !layout || !mode || !generation || pci->vendor != 0x1002) return -22;
    *out = NULL;
    if (kms_mode_valid(pci->device, layout, mode, 0)) return -22;
    /* fx-gpumerge round 6: the server's one libdrm core (xddx/drm.c) opens,
     * maps and reads through these services' DRM file operations, here the
     * bound RADEON.CKM transport. One activated server at a time (the
     * transport binds one generation), so one record. */
    static struct xddx_services kms_services;
    if (xddx_current) return -16;
    kms_services = *sv;
    kms_services.drm = &ciuki_radeon_drm_ops;
    kms_services.drm_ctx = NULL;
    struct xddx *p = NULL;
    int e = xddx_open(&ciuki_radeon_kms_driver, pci, &kms_services, options, count, &p);
    if (e) return e;
    e = ciuki_radeon_drm_begin(pid, generation);
    if (e) {
        int d = xddx_destroy(p);
        return d ? d : e;
    }
    e = xddx_enter(p, layout, mode);
    if (e) {
        /* A failed server start: the screen (if any) was closed or is
         * retained by xddx_enter's checked path; close it, then exit. */
        int c = xddx_close(p);
        if (c) return c;
        c = finish(p);
        return c ? c : e;
    }
    /* radeon_get_scrninfo selects UMS when the module refuses KMS: never
     * admitted here (the native UMS lifecycle is not this worker's). */
    ScrnInfoPtr scrn = p->current ? p->current->scrn : NULL;
    RADEONInfoPtr info = scrn ? RADEONPTR(scrn) : NULL;
    if (!scrn || scrn->PreInit != RADEONPreInit_KMS || !info || !info->kms_enabled) {
        int c = xddx_close(p);
        if (c) return c;
        c = finish(p);
        return c ? c : -95;
    }
    *out = p;
    return 0;
}

int ciuki_radeon_kms_deactivate(struct xddx *p)
{
    if (!p || p != xddx_current) return -22;
    int e = xddx_close(p);
    if (e) return e;
    return finish(p);
}

/* fx-r300 continuation 18 (design 21.29): what the display owner needs of
 * the activated server beyond the server's own entry points (xddx_port.h).
 *
 * The CPU-access precondition of upstream's RADEONPrepareAccess_CS
 * (radeon_exa.c:355-359): radeon_cs_flush_indirect sends every queued
 * command to the module, then radeon_bo_map, whose libdrm bo_map waits for
 * the buffer object (radeon_bo_gem.c bo_map: GEM_SET_DOMAIN); the DRI2 copy
 * throttles on the front the same way (radeon_dri2.c:484 radeon_bo_wait).
 * The KMS WaitMarker returns at once (radeon_exa_funcs.c RADEONSync), so a
 * synchronous 2D entry point of the owner ends with this. */
int ciuki_radeon_kms_idle(struct xddx *p)
{
    if (!p || p != xddx_current || !p->current || xddx_state(p) != XDDX_ACTIVE) return -22;
    ScrnInfoPtr scrn = p->current->scrn;
    RADEONInfoPtr info = scrn ? RADEONPTR(scrn) : NULL;
    if (!info || !info->kms_enabled || !info->front_bo || !info->cs) return -19;
    if (p->fault) return -5;
    radeon_cs_flush_indirect(scrn);
    if (p->fault) return -5;
    int e = radeon_bo_wait(info->front_bo);
    if (p->fault) return -5;
    return e > 0 ? -5 : e;
}

/* The scanout the server's front is shown on: the DRM file ATI opened
 * (pRADEONEnt->fd, radeon_kms.c:436-484), the framebuffer
 * drmmode_set_desired_modes attached (drmmode->fb_id) and the first enabled
 * CRTC that scans it (drmmode_crtc->mode_crtc, the kernel's crtc id), as
 * radeon_kms_ddx_front_acquire takes them. Width/height/pitch/bpp of the
 * front for the owner's publication. */
int ciuki_radeon_kms_scanout(struct xddx *p, struct ciuki_radeon_kms_scanout *out)
{
    if (!p || !out || p != xddx_current || !p->current || xddx_state(p) != XDDX_ACTIVE) return -22;
    ScrnInfoPtr scrn = p->current->scrn;
    RADEONInfoPtr info = scrn ? RADEONPTR(scrn) : NULL;
    if (!info || !info->kms_enabled || !info->drmmode.fb_id || info->dri2.drm_fd <= 0) return -19;
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(scrn);
    for (int i = 0; config && i < config->num_crtc; i++) {
        xf86CrtcPtr crtc = config->crtc[i];
        drmmode_crtc_private_ptr dc = crtc ? crtc->driver_private : NULL;
        if (!crtc || !crtc->enabled || !dc || !dc->mode_crtc || crtc->rotatedData) continue;
        *out = (struct ciuki_radeon_kms_scanout){
            /* the transport's token of that libdrm descriptor */
            .fd = ciuki_radeon_drm_transport_fd(info->dri2.drm_fd), .framebuffer = info->drmmode.fb_id,
            .crtc = dc->mode_crtc->crtc_id,
            .width = (unsigned)scrn->virtualX, .height = (unsigned)scrn->virtualY,
            .pitch = (unsigned)(scrn->displayWidth * (scrn->bitsPerPixel / 8)), .bpp = (unsigned)scrn->bitsPerPixel,
            .depth = (unsigned)scrn->depth};
        return 0;
    }
    return -19;
}

/* fx-r300 c21 (docs/design/f7-family-radeon-r300.md 21.34): production
 * Gallium PRESENT on the activated server, as Mesa's DRI2 loader uses an X
 * server: DRI2Authenticate (dri2.c 68, ATI's drmAuthMagic on the master,
 * radeon_dri2.c), DRI2GetBuffers' VRAM back of the screen pixmap
 * (radeon_ddx_present_acquire: radeon_dri2_create_buffer) and
 * DRI2CopyRegion back -> front (radeon_ddx_present_submit:
 * radeon_dri2_copy_region with the pinned previous-front radeon_bo_wait
 * throttle, then the CS flushed). Each call is one turn of the single-
 * threaded server; the caller serializes it with the display's presenter. */
static int present_server(struct xddx *p, ScreenPtr *screen)
{
    if (!p || p != xddx_current || !p->current || xddx_state(p) != XDDX_ACTIVE) return -22;
    if (p->fault) return -5;
    *screen = &p->current->screen;
    return 0;
}
int ciuki_radeon_kms_authenticate(struct xddx *p, unsigned magic)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    if (!magic) return -22;
    Bool ok = DRI2Authenticate(screen, (drm_magic_t)magic);
    return p->fault ? -5 : ok ? 0 : -13;
}
int ciuki_radeon_kms_present_acquire(struct xddx *p, struct ciuki_radeon_kms_back *out)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    if (!out) return -22;
    struct xddx_dri2_present image;
    memset(&image, 0, sizeof(image));
    e = radeon_ddx_present_acquire(screen, &image);
    if (e) return p->fault ? -5 : e;
    *out = (struct ciuki_radeon_kms_back){.token = image.token, .name = image.name, .pitch = image.pitch,
        .cpp = image.cpp, .width = image.width, .height = image.height};
    return 0;
}
int ciuki_radeon_kms_present_submit(struct xddx *p, unsigned token)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    e = radeon_ddx_present_submit(screen, token);
    return p->fault ? -5 : e;
}
int ciuki_radeon_kms_present_release(struct xddx *p, unsigned token)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    e = radeon_ddx_present_release(screen, token);
    return p->fault ? -5 : e;
}

/* fx-r300 c22 (design 21.36): DRI2 of a GL window (radeon_present.c). */
int ciuki_radeon_kms_window_acquire(struct xddx *p, unsigned width, unsigned height, struct ciuki_radeon_kms_back *out)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    if (!out) return -22;
    struct xddx_dri2_present image;
    memset(&image, 0, sizeof(image));
    e = radeon_ddx_window_acquire(screen, width, height, &image);
    if (e) return p->fault ? -5 : e;
    *out = (struct ciuki_radeon_kms_back){.token = image.token, .name = image.name, .pitch = image.pitch,
        .cpp = image.cpp, .width = image.width, .height = image.height};
    return 0;
}
int ciuki_radeon_kms_window_submit(struct xddx *p, unsigned token, int x, int y,
                                   const struct ciuki_radeon_kms_box *boxes, unsigned count)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    if (!boxes || !count || count > RADEON_DDX_WINDOW_BOXES) return -22;
    BoxRec b[RADEON_DDX_WINDOW_BOXES];
    for (unsigned i = 0; i < count; i++) {
        if (boxes[i].x1 < -32768 || boxes[i].x2 > 32767 || boxes[i].y1 < -32768 || boxes[i].y2 > 32767) return -22;
        b[i] = (BoxRec){(short)boxes[i].x1, (short)boxes[i].y1, (short)boxes[i].x2, (short)boxes[i].y2};
    }
    e = radeon_ddx_window_copy(screen, token, x, y, b, count);
    return p->fault ? -5 : e;
}
int ciuki_radeon_kms_window_release(struct xddx *p, unsigned token)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    e = radeon_ddx_window_release(screen, token);
    return p->fault ? -5 : e;
}

/* fx-r300 c23 (docs/design/f7-family-radeon-r300.md 21.38): a full-screen
 * game's mode through the running server. X.Org 1.7.7 RandR 1.2
 * RRSetCrtcConfig reaches xf86RandR12CrtcSet (xf86RandR12.c 1140-1248),
 * which sets the mode on the CRTC with xf86CrtcSetModeTransform and saves
 * it as the desired mode for EnterVT; the screen keeps its size, so ATI's
 * drmmode_set_mode_major (drmmode_display.c 315) scans the same front
 * (drmModeSetCrtc with drmmode->fb_id) from (0,0). The mode is the compat
 * output's probed one of that size, the first in its list as
 * xf86RandR12SetConfig's lookup with rate 0 takes it. Natively the output
 * stays on the CRTC (no other output is moved). */
static xf86CrtcPtr crtc_of(ScrnInfoPtr scrn, xf86OutputPtr *output)
{
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(scrn);
    if (!config || config->compat_output < 0 || config->compat_output >= config->num_output) return NULL;
    xf86OutputPtr o = config->output[config->compat_output];
    if (!o || !o->crtc || !o->crtc->enabled) return NULL;
    *output = o;
    return o->crtc;
}
static DisplayModePtr probed_mode(xf86OutputPtr o, unsigned width, unsigned height)
{
    for (DisplayModePtr m = o->probed_modes; m; m = m->next)
        if (m->status == MODE_OK && (unsigned)m->HDisplay == width && (unsigned)m->VDisplay == height &&
            !(m->Flags & (V_INTERLACE | V_DBLSCAN)))
            return m;
    return NULL;
}
int ciuki_radeon_kms_crtc_valid(struct xddx *p, unsigned width, unsigned height, unsigned bpp)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    ScrnInfoPtr scrn = p->current->scrn;
    xf86OutputPtr o = NULL;
    xf86CrtcPtr crtc = scrn ? crtc_of(scrn, &o) : NULL;
    if (!crtc || !width || !height || bpp != (unsigned)scrn->bitsPerPixel || width > (unsigned)scrn->virtualX ||
        height > (unsigned)scrn->virtualY || crtc->rotation != RR_Rotate_0 || !probed_mode(o, width, height))
        return -95;
    return 0;
}
int ciuki_radeon_kms_crtc_set(struct xddx *p, unsigned width, unsigned height)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    ScrnInfoPtr scrn = p->current->scrn;
    if (ciuki_radeon_kms_crtc_valid(p, width, height, (unsigned)scrn->bitsPerPixel)) return -95;
    xf86OutputPtr o = NULL;
    xf86CrtcPtr crtc = crtc_of(scrn, &o);
    DisplayModeRec mode = *probed_mode(o, width, height);
    if (!xf86CrtcSetMode(crtc, &mode, RR_Rotate_0, 0, 0)) return -5;
    return p->fault ? -5 : 0;
}

/* fx-r300 c24 (docs/design/f7-family-radeon-r300.md 21.44, lead decision 1
 * of 2026-11-29 10:52): a present lease's mode larger than (or, on the
 * return, other than) the server's screen, as an X client's RandR 1.0
 * RRSetScreenConfig (X.Org 1.7.7 randr/rrscreen.c 914-947): every CRTC off
 * (RRCrtcSet with no mode: xf86RandR12CrtcSet 1206-1238 clears
 * crtc->enabled, then xf86DisableUnusedFunctions), RRScreenSizeSet ->
 * xf86RandR12ScreenSetSize (xf86RandR12.c 680-745: the driver's resize,
 * ATI's unchanged drmmode_xf86crtc_resize, drmmode_display.c 1269-1449: a
 * new front buffer object of the new size, drmModeAddFB, the old one
 * removed; then the screen and its pixmap take the size), then RRCrtcSet
 * with the mode (native xf86CrtcSetMode, which saves the desired mode for
 * EnterVT). Native differences: no root window, panning or RandR event
 * (no X protocol); EnableDisableFBAccess is the native no-op. */
int ciuki_radeon_kms_screen_valid(struct xddx *p, unsigned width, unsigned height, unsigned bpp)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    ScrnInfoPtr scrn = p->current->scrn;
    xf86CrtcConfigPtr config = scrn ? XF86_CRTC_CONFIG_PTR(scrn) : NULL;
    xf86OutputPtr o = NULL;
    xf86CrtcPtr crtc = scrn ? crtc_of(scrn, &o) : NULL;
    if (!crtc || !config || !config->funcs || !config->funcs->resize || !width || !height ||
        bpp != (unsigned)scrn->bitsPerPixel || crtc->rotation != RR_Rotate_0 || !probed_mode(o, width, height) ||
        (int)width < config->minWidth || (int)width > config->maxWidth || (int)height < config->minHeight ||
        (int)height > config->maxHeight || (width == (unsigned)scrn->virtualX && height == (unsigned)scrn->virtualY))
        return -95;
    return 0;
}
int ciuki_radeon_kms_screen_set(struct xddx *p, unsigned width, unsigned height)
{
    ScreenPtr screen;
    int e = present_server(p, &screen);
    if (e) return e;
    ScrnInfoPtr scrn = p->current->scrn;
    if (ciuki_radeon_kms_screen_valid(p, width, height, (unsigned)scrn->bitsPerPixel)) return -95;
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(scrn);
    xf86OutputPtr o = NULL;
    xf86CrtcPtr crtc = crtc_of(scrn, &o);
    DisplayModeRec mode = *probed_mode(o, width, height), previous = crtc->mode;
    const int old_width = scrn->virtualX, old_height = scrn->virtualY;
    PixmapPtr pixmap = screen->GetScreenPixmap ? screen->GetScreenPixmap(screen) : NULL;
    /* RRCrtcSet(crtc, NULL): the CRTC off. */
    crtc->enabled = FALSE;
    xf86DisableUnusedFunctions(scrn);
    /* xf86RandR12ScreenSetSize. */
    if (scrn->EnableDisableFBAccess) scrn->EnableDisableFBAccess(scrn->scrnIndex, FALSE);
    Bool resized = config->funcs->resize(scrn, (int)width, (int)height);
    if (resized) {
        screen->width = scrn->virtualX;
        screen->height = scrn->virtualY;
        if (pixmap) { pixmap->drawable.width = (unsigned short)width; pixmap->drawable.height = (unsigned short)height; }
    }
    if (scrn->EnableDisableFBAccess) scrn->EnableDisableFBAccess(scrn->scrnIndex, TRUE);
    /* RRCrtcSet(crtc, mode): the new mode, or the previous one on the
     * screen it had (a refused resize changed nothing). */
    crtc->enabled = TRUE;
    if (resized && xf86CrtcSetMode(crtc, &mode, RR_Rotate_0, 0, 0)) return p->fault ? -5 : 0;
    if (resized && config->funcs->resize(scrn, old_width, old_height)) {
        screen->width = scrn->virtualX;
        screen->height = scrn->virtualY;
        if (pixmap) { pixmap->drawable.width = (unsigned short)old_width; pixmap->drawable.height = (unsigned short)old_height; }
    }
    if (!xf86CrtcSetMode(crtc, &previous, RR_Rotate_0, 0, 0)) return -5;
    return resized ? -5 : -12;
}
