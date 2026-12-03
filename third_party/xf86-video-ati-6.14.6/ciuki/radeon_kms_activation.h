/* fx-r300 continuation 16: the native activation worker of the ATI 6.14.6
 * KMS composition (docs/design/f7-family-radeon-r300.md 21.23). Private
 * kernel interface, not a userspace or SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_KMS_ACTIVATION_H
#define CIUKI_RADEON_KMS_ACTIVATION_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"

/* The ATI driver as the shared server loads it: DriverRec RADEON with its
 * libpciaccess probe (radeon_probe.c), the KMS DRM hooks of DRI2 and the
 * event worker, and FreeScreen at screen disposal (xf86DeleteScreen). */
extern const struct xddx_driver ciuki_radeon_kms_driver;

/* fx-r300 c25 (docs/design/f7-family-radeon-r300.md 21.45): the
 * displayWidth ATI's KMS PreInit computes for a screen `width` pixels wide,
 * RADEON_ALIGN(virtualX, drmmode_get_pitch_align(...)) with the R300-R4xx
 * linear scanout's 64 pixels (radeon_kms.c:803-805, drmmode_display.c:
 * 1210-1216). The pitch only: the screen stays `width` pixels wide. */
#define CIUKI_RADEON_KMS_PITCH(width) (((unsigned)(width) + 63u) & ~63u)

/* Xorg's InitOutput for one Radeon on the bound KMS module (Linux
 * radeon.ko port): Probe (radeon_pci_probe selects KMS through
 * drmCheckModesettingSupported on the device's own bus id), PreInit_KMS,
 * ScreenInit_KMS and CreateScreenResources_KMS, with the display
 * generation's DRM lease (pid, generation). Every failure undoes what it
 * did, as a failed server start: the screen is closed, the server
 * process's DRM views and files are released as Linux's exit does, and
 * the instance is destroyed. Returns 0 or negative errno. */
int ciuki_radeon_kms_activate(const struct xddx_pci *, const struct xddx_services *,
                              const struct xddx_option *, unsigned options,
                              unsigned pid, unsigned generation,
                              const struct xddx_layout *, const struct xddx_mode *,
                              struct xddx **out);
/* Server reset and exit: CloseScreen (the driver drops DRM master), the
 * process's DRM mappings then files (exit_mm before exit_files), the
 * generation's lease, then FreeScreen and the server's memory. A refusal
 * (busy front, quarantined device) keeps the instance for a retry. */
int ciuki_radeon_kms_deactivate(struct xddx *);
/* Continuation 18 (design 21.29). Upstream's CPU-access precondition
 * (RADEONPrepareAccess_CS: radeon_cs_flush_indirect, then the front BO
 * waited for): 0 once every queued command reached the module and the
 * front is idle; -5 on a latched server fault. */
int ciuki_radeon_kms_idle(struct xddx *);
/* The DRM file, framebuffer and kernel CRTC of the active scanout (what
 * radeon_kms_ddx_front_acquire takes) and the front's layout. */
struct ciuki_radeon_kms_scanout {
    int fd;
    unsigned framebuffer, crtc, width, height, pitch, bpp, depth;
};
int ciuki_radeon_kms_scanout(struct xddx *, struct ciuki_radeon_kms_scanout *);
/* fx-r300 c21 (design 21.34): production Gallium PRESENT through the
 * server's DRI2, one server turn each, serialized by the caller with the
 * display's presenter. authenticate: DRI2Authenticate of a client primary
 * file's magic (the master's drmAuthMagic): 0, -13 refused. acquire: the
 * screen's retained VRAM back (DRI2GetBuffers BackLeft) and its flink
 * name, -13 while one is held or the server cannot share. submit:
 * DRI2CopyRegion back -> front by the GPU (EXA copy), the CS flushed;
 * success means submitted, not displayed. release: the token's back
 * dropped. -5 on a latched server fault, -22 for a stale token. */
struct ciuki_radeon_kms_back { unsigned token, name, pitch, cpp, width, height; };
int ciuki_radeon_kms_authenticate(struct xddx *, unsigned magic);
int ciuki_radeon_kms_present_acquire(struct xddx *, struct ciuki_radeon_kms_back *);
int ciuki_radeon_kms_present_submit(struct xddx *, unsigned token);
int ciuki_radeon_kms_present_release(struct xddx *, unsigned token);
/* fx-r300 c22 (design 21.36): DRI2 of a GL window on the activated server
 * (radeon_ddx_window_*): acquire a back of width x height (out: token,
 * name, pitch, cpp; -22 larger than the screen), submit the copy of the
 * window at (x,y) through `count` visible boxes {x1, y1, x2, y2} in screen
 * coordinates (1..32), release. One server turn each; -5 on a latched
 * server fault, -22 for a stale token, -13 while off the VT. */
struct ciuki_radeon_kms_box { int x1, y1, x2, y2; };
int ciuki_radeon_kms_window_acquire(struct xddx *, unsigned width, unsigned height, struct ciuki_radeon_kms_back *);
int ciuki_radeon_kms_window_submit(struct xddx *, unsigned token, int x, int y,
                                   const struct ciuki_radeon_kms_box *boxes, unsigned count);
int ciuki_radeon_kms_window_release(struct xddx *, unsigned token);
/* fx-r300 c23 (design 21.38): RandR 1.2 RRSetCrtcConfig's server path on
 * the activated screen (xf86RandR12.c 1140-1248 xf86RandR12CrtcSet ->
 * xf86CrtcSetModeTransform -> ATI drmmode_set_mode_major on the same
 * framebuffer): the compat output's CRTC shows a probed mode of
 * width x height, the screen and its front keep their size. valid is
 * read-only: 0 when that can be done (a mode of that size on the output,
 * no larger than the screen, bpp the screen's), -95 otherwise. set: 0, -95
 * with nothing changed, -5 on a refused mode set or a latched fault (the
 * CRTC keeps its previous mode on a refusal, xf86CrtcSetMode restores it). */
int ciuki_radeon_kms_crtc_valid(struct xddx *, unsigned width, unsigned height, unsigned bpp);
int ciuki_radeon_kms_crtc_set(struct xddx *, unsigned width, unsigned height);
/* fx-r300 c24 (design 21.44): RandR 1.0 RRSetScreenConfig's path for a size
 * other than the screen's: valid (read-only: 0 when the compat output has
 * a probed mode of that size inside the CRTC configuration's size range,
 * unrotated, the screen's bpp, a size the screen does not have; -95
 * otherwise) and set (the CRTC off, ATI's drmmode_xf86crtc_resize, the
 * mode on the CRTC; a new front buffer object, so a new scanout
 * framebuffer: ciuki_radeon_kms_scanout answers it). A refused resize
 * leaves the old screen and mode (-12); a mode refused after the resize
 * restores both (-5). */
int ciuki_radeon_kms_screen_valid(struct xddx *, unsigned width, unsigned height, unsigned bpp);
int ciuki_radeon_kms_screen_set(struct xddx *, unsigned width, unsigned height);
#endif
