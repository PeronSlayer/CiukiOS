/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 3-4: the KMS declarations radeon_mode.h and the admitted
 * BIOS units name that the shared layer's vendored DRM headers do not carry
 * (drm_edid.h,
 * drm_dp_helper.h, drm_crtc_helper.h, drm_probe_helper.h, drm_fb_helper.h,
 * drm_debugfs.h, drm_aperture.h, drm_agpsupport.h of Linux v6.1.100):
 * structure and member names as upstream, reduced to the members the
 * compiled radeon units use. Decision D4: the display path never runs; the
 * functions declared here are bound to the not-admitted trap
 * (../build.py NOT_ADMITTED). The vendored upstream drm_crtc.h,
 * drm_connector.h, drm_modes.h, drm_plane.h, drm_property.h, drm_vblank.h
 * and drm_mode_config.h are used as they are. */
#ifndef CIUKI_RADEON_KMS_KMS_H
#define CIUKI_RADEON_KMS_KMS_H
#include <drm/drm_mode_object.h>
#include <drm/drm_crtc.h>
#include <drm/drm_connector.h>
#include <drm/drm_modes.h>

/* drm_encoder.h, drm_fourcc.h, drm_framebuffer.h: the upstream headers
 * (vendored by the layer since its round 3). */
#include <drm/drm_encoder.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>

/* drm_edid.h */
#define EDID_LENGTH 128
struct edid { u8 header[8]; u8 data[120]; };
bool drm_edid_is_valid(struct edid *edid);

/* drm_dp_helper.h (display/drm_dp_helper.h) */
#define DP_RECEIVER_CAP_SIZE 0xf
#define DP_MAX_DOWNSTREAM_PORTS 0x10
struct i2c_adapter;
struct drm_dp_aux_msg { unsigned int address; u8 request; u8 reply; void *buffer; size_t size; };
struct drm_dp_aux {
    const char *name;
    struct device *dev;
    struct drm_device *drm_dev;
    struct mutex hw_mutex;
    ssize_t (*transfer)(struct drm_dp_aux *aux, struct drm_dp_aux_msg *msg);
};

/* drm_crtc_helper.h, drm_probe_helper.h, drm_fb_helper.h */
enum mode_set_atomic { LEAVE_ATOMIC_MODE_SET, ENTER_ATOMIC_MODE_SET };
int drm_helper_connector_dpms(struct drm_connector *connector, int mode);
void drm_helper_resume_force_mode(struct drm_device *dev);
void drm_kms_helper_poll_disable(struct drm_device *dev);
void drm_kms_helper_poll_enable(struct drm_device *dev);
void drm_fb_helper_lastclose(struct drm_device *dev);

/* drm_debugfs.h */
struct drm_info_list { const char *name; int (*show)(struct seq_file *, void *); u32 driver_features; void *data; };
struct drm_info_node { struct drm_minor *minor; const struct drm_info_list *info_ent; struct list_head list; struct dentry *dent; };

/* drm_agpsupport.h: struct drm_agp_head is upstream drm_legacy.h's (vendored). */
#include <drm/drm_legacy.h>

/* drm_aperture.h */
int drm_aperture_remove_conflicting_pci_framebuffers(struct pci_dev *pdev, const struct drm_driver *req_driver);
#endif
