/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: the excluded paths of the Linux v6.1.100 radeon module
 * (docs/design/f7-family-radeon-r300.md section 3.2). Two kinds:
 *  - traps: the functions of excluded ASIC families (R500, R600 and later,
 *    the IGPs, UVD/VCE/VM/DPM blocks) that radeon_asic.c's tables name, and
 *    the not-yet-compiled radeon units (bios, display, pm, agp, gem/ttm
 *    front ends) of later rounds. build.py binds every such symbol to one of
 *    the two functions below (--defsym), never silently: an unclassified
 *    undefined symbol fails the build. A trap that runs records a fault (the
 *    owner quarantines the 3D service) and returns -ENODEV.
 *  - refusals with a neutral answer for the display-only DRM helpers and the
 *    VGA arbiter/switcheroo clients the device core calls: one display
 *    owner (radeon2d/VBE) means no KMS state, no vblank users, no hot-plug
 *    polling and no VGA decode changes in this module. */
#include "include/ciuki_radeon_kms_linux.h"

int ciuki_radeon_kms_excluded(void);
int ciuki_radeon_kms_not_admitted(void);

int ciuki_radeon_kms_excluded(void)
{
    ciuki_radeon_kms_log(0, "[3d] radeon-kms excluded asic path ran\n");
    ciuki_radeon_kms_bug(__FILE__, __LINE__);
    return -ENODEV;
}

int ciuki_radeon_kms_not_admitted(void)
{
    ciuki_radeon_kms_log(0, "[3d] radeon-kms path not admitted in this round ran\n");
    ciuki_radeon_kms_bug(__FILE__, __LINE__);
    return -ENODEV;
}

static void refused(const char *what)
{
    ciuki_radeon_kms_log(3, "radeon-kms: %s refused (one display owner)\n", what);
}

/* linux/vgaarb.h, linux/vga_switcheroo.h */
int vga_client_register(struct pci_dev *pdev, unsigned int (*set_decode)(struct pci_dev *, bool))
{ (void)pdev; (void)set_decode; refused("vga_client_register"); return 0; }
int vga_switcheroo_register_client(struct pci_dev *dev, const struct vga_switcheroo_client_ops *ops, bool pm)
{ (void)dev; (void)ops; (void)pm; refused("vga_switcheroo_register_client"); return 0; }
void vga_switcheroo_unregister_client(struct pci_dev *dev) { (void)dev; }
int vga_switcheroo_init_domain_pm_ops(struct device *dev, struct dev_pm_domain *domain)
{ (void)dev; (void)domain; refused("vga_switcheroo_init_domain_pm_ops"); return -EINVAL; }
void vga_switcheroo_fini_domain_pm_ops(struct device *dev) { (void)dev; }

/* drm_probe_helper.h, drm_modeset_lock.h, drm_vblank.h, drm_crtc_helper.h */
void drm_kms_helper_poll_enable(struct drm_device *dev) { (void)dev; refused("drm_kms_helper_poll_enable"); }
void drm_kms_helper_poll_disable(struct drm_device *dev) { (void)dev; }
void drm_modeset_lock_all(struct drm_device *dev) { (void)dev; }
void drm_modeset_unlock_all(struct drm_device *dev) { (void)dev; }
int drm_vblank_init(struct drm_device *dev, unsigned int num_vblanks)
{ (void)dev; (void)num_vblanks; refused("drm_vblank_init"); return 0; /* no vblank user is ever registered */ }
void drm_helper_hpd_irq_event(struct drm_device *dev) { (void)dev; refused("drm_helper_hpd_irq_event"); }
int drm_helper_connector_dpms(struct drm_connector *connector, int mode)
{ (void)connector; (void)mode; refused("drm_helper_connector_dpms"); return -EOPNOTSUPP; }
void drm_helper_resume_force_mode(struct drm_device *dev) { (void)dev; refused("drm_helper_resume_force_mode"); }
struct drm_crtc *drm_crtc_find(struct drm_device *dev, struct drm_file *file_priv, u32 id)
{ (void)dev; (void)file_priv; (void)id; return NULL; /* no CRTC objects exist */ }
bool drm_handle_vblank(struct drm_device *dev, unsigned int pipe)
{ (void)dev; (void)pipe; refused("drm_handle_vblank"); return false; }
