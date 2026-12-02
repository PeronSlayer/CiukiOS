/* Internal KMS console provider; no user ABI. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DISPLAY_KMS_H
#define CIUKI_DISPLAY_KMS_H
#include <ciuki/abi.h>
#include <ciuki/ckm_export.h>
struct fb_device;
/* One retained KMS owner for every whole Linux DRM display provider.
 * A provider may publish a native mode inventory (query..poll), or use the
 * firmware inventory and adopt its scanout in the display worker
 * (handover..mode). These are operations on the same exclusive owner,
 * with the same registration, transaction and module-lifetime rules. */
/* fx-r300 continuation 19, P2 (docs/design/f7-family-radeon-r300.md 21.30):
 * the display's KMS scanout owner. One registered provider (a display
 * driver's KMS worker, module code); core/display.c runs its hand-over and
 * hand-back inside its own mode-change transactions, as Linux drm_fb_helper
 * restore/lastclose run the fbdev mode (drm_fb_helper.c,
 * radeon_kms.c:636-639 radeon_driver_lastclose_kms).
 * handover: inside an admitted change (fbdev_change_begin done, firmware
 *   frame revoked). 0: the provider attached its front (fbdev_native_attach,
 *   which ended the change). Error: every step undone; *firmware_owed true
 *   when it had taken the aperture and left it quiesced (the display then
 *   sets the firmware mode and calls restore), false when no device was
 *   touched (the display re-commits the firmware frame).
 * handback: inside an admitted change whose begin detached the scanout
 *   (ops stopped, mapping revoked). 0: withdrawn, released, unloaded and
 *   fbdev_aperture_quiesce'd (fbdev_firmware_ready). Error: the provider
 *   re-attached (fbdev_native_attached, change ended) or, if it could not,
 *   left the change admitted with no frame (the display latches it off).
 * restore: after the firmware mode set, fbdev_aperture_restore with the
 *   confirmed frame, then its own release.
 * fx-r300 c22 (21.35): handback's 0 may also mean that the module stayed
 *   loaded (frozen, nothing mapped, DMA off: the same quiesce proof) for
 *   the next handover, as Linux keeps a KMS driver across a VT switch.
 *   release (optional, NULL: nothing kept): drop what a hand-back kept,
 *   inside the change, after handback or restore; called for a present
 *   lease whose 2D owner may need the device.
 * fx-r300 c23 (21.38), optional both: a present lease's mode through the
 *   provider's running server, as an X client's RandR request (no hand-back).
 *   mode_valid: read-only, 0 when the provider can show target's
 *   width/height/bpp on its attached screen, -EOPNOTSUPP otherwise. mode:
 *   inside an admitted change whose begin detached the scanout: 0, the
 *   target shown and the front attached again (fbdev_native_attach, change
 *   ended; the frame's mode_id is target's); -EOPNOTSUPP with nothing
 *   changed (the display hands back as before); another error after the
 *   previous mode was set back and attached again (change ended), or with
 *   no frame (change admitted: the display latches the provider off). */
struct display_kms_provider {
    int (*query)(struct ciuki_display_info *);
    int (*refresh)(struct ciuki_display_refresh *);
    int (*set)(uint16_t, uint32_t refresh_millihz);
    int (*blank)(bool);
    int (*firmware_begin)(void);
    int (*firmware_end)(bool broker_released);
    void (*poll)(void);
    uint16_t firmware_mode; /* VBE fallback, independent of provider IDs */
    uint32_t firmware_base;
    const char *id;
    void *ctx;
    int (*handover)(void *ctx, const struct fb_device *firmware, bool *firmware_owed);
    int (*handback)(void *ctx);
    int (*restore)(void *ctx, const struct fb_device *confirmed);
    int (*release)(void *ctx);
    int (*mode_valid)(void *ctx, const struct fb_device *target);
    int (*mode)(void *ctx, const struct fb_device *target);
};
/* Thread context. Registration starts the worker before retaining the
 * record; a refusal leaves no owner. Unregister refuses an active native
 * scanout, firmware return, full-screen lease, or a handover in progress.
 * Native-inventory teardown may unregister inside its admitted display hand-back. */
CKM_EXPORT_RETAINS(display_slot, display_kms_unregister) int display_kms_register(const struct display_kms_provider *);
CKM_EXPORT int display_kms_unregister(const struct display_kms_provider *);
CKM_EXPORT void display_kms_changed(void);
/* The scanout is the display's frame (the provider's front attached). */
CKM_EXPORT bool display_kms_attached(void);
/* KM10.7 rule 2: the registered provider's record and functions in [lo, hi). */
unsigned display_kms_references(uint32_t lo, uint32_t hi);
/* Two failed hand-overs in a row latch the provider off for the boot (D7). */
#define DISPLAY_KMS_FAILURE_LIMIT 2u
#endif
