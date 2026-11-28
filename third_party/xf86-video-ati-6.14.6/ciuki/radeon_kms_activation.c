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

extern DriverRec RADEON;

/* RADEONPreInitVisual (radeon_driver.c:1315-1370): depths 8, 15, 16 and 24
 * (24 at 32 bpp). KMS scanout on R300-R4xx is linear (no color tiling on a
 * 1.7.7 server: radeon_kms.c PreInit_KMS without EXA_MIXED_PIXMAPS), whose
 * pitch alignment drmmode_get_pitch_align gives as 64 pixels
 * (drmmode_display.c:1210-1216); the request must already be aligned, so
 * the server's layout is exactly the displayWidth PreInit_KMS computes. The
 * mode itself is validated by the connector's probed list (find_mode). */
static int kms_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned vram_kb)
{
    (void)device; (void)vram_kb;
    if (!l || !m || !m->width || !m->height || m->width > 4096 || m->height > 4096) return -22;
    if (!((l->bpp == 32 && l->depth == 24) || (l->bpp == 16 && (l->depth == 16 || l->depth == 15)) ||
          (l->bpp == 8 && l->depth == 8)))
        return -22;
    if (l->pitch_pixels < m->width || l->pitch_pixels > 4096 || l->pitch_pixels % 64) return -22;
    return 0;
}
/* XAA's screen clip, unused by EXA: the visible screen's last row. */
static int kms_last_row(ScrnInfoPtr scrn) { return scrn ? scrn->virtualY - 1 : -1; }
/* xf86DeleteScreen (common/xf86Helper.c): the driver's FreeScreen. */
static void kms_screen_dispose(ScrnInfoPtr scrn)
{
    if (scrn && scrn->FreeScreen) scrn->FreeScreen(scrn->scrnIndex, 0);
}
static const char *const kms_modules[] = {"fb", "exa", "ramdac", "shadow", "dri2", NULL};
static const char *const *kms_driver_modules(void) { return kms_modules; }
static const struct xddx_hooks kms_hooks = {
    .screen_dispose = kms_screen_dispose,
    .driver_modules = kms_driver_modules,
    .dri2_master = drmIsMaster,
    .dri2_auth = drmAuthMagic,
    .event_ready = ciuki_radeon_drm_event_ready,
};
const struct xddx_driver ciuki_radeon_kms_driver = {
    .driver = &RADEON,
    .mode_valid = kms_mode_valid,
    .last_row = kms_last_row,
    .hooks = &kms_hooks,
};

/* The process exit of a server that never reached a screen, or whose
 * screen closed: views, files, lease (radeon_drm.c ciuki_radeon_drm_exit),
 * then the instance. */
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
    struct xddx *p = NULL;
    int e = xddx_open(&ciuki_radeon_kms_driver, pci, sv, options, count, &p);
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
