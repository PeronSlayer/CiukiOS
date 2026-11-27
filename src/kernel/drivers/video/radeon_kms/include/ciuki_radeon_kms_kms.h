/* SPDX-License-Identifier: GPL-2.0-only
 * Round 13: the real shared Linux KMS vocabulary. Only debugfs and PCI
 * aperture/AGP registration declarations remain private to this overlay. */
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

/* Round 13: the display path uses the shared upstream declarations. */
#include <drm/drm_edid.h>
#include <drm/display/drm_dp_helper.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_fb_helper.h>

/* drm_debugfs.h */
struct drm_info_list { const char *name; int (*show)(struct seq_file *, void *); u32 driver_features; void *data; };
struct drm_info_node { struct drm_minor *minor; const struct drm_info_list *info_ent; struct list_head list; struct dentry *dent; };

/* drm_agpsupport.h: struct drm_agp_head is upstream drm_legacy.h's (vendored). */
#include <drm/drm_legacy.h>

/* drm_aperture.h */
int drm_aperture_remove_conflicting_pci_framebuffers(struct pci_dev *pdev, const struct drm_driver *req_driver);
#endif
