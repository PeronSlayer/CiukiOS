/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-3: the excluded paths of the Linux v6.1.100 radeon module
 * (docs/design/f7-family-radeon-r300.md sections 3.2, 10 and 11). Kinds:
 *  - traps: the functions of excluded ASIC families (R500, R600 and later,
 *    the IGPs, UVD/VCE/VM/DPM blocks) that radeon_asic.c's tables name, and
 *    the display/PM/userptr paths that are not admitted (decision D4).
 *    build.py binds every such symbol to one of the two functions below
 *    (--defsym), never silently: an unclassified undefined symbol fails the
 *    build. A trap that runs records a fault (the owner quarantines the 3D
 *    service) and returns -ENODEV.
 *  - neutral answers on the admitted paths: functions of units that are not
 *    compiled, called unconditionally by admitted code, whose upstream body
 *    does nothing on R300/R4xx or on a module without display objects.
 *  - PRIME refusals (gpu-platform-complete.md 4.2: no cross-process
 *    sharing): the drm_prime.c helpers radeon_drv.c and radeon_prime.c
 *    name; the layer refuses the PRIME ioctls themselves.
 * Round 3: the DRM core functions round 2 refused here (drm_open,
 * drm_release, drm_poll, drm_read, drm_crtc_find, drm_handle_vblank) are
 * the shared layer's (linuxdrm). */
#include "include/ciuki_radeon_kms_ldrm.h"
#include "radeon.h"

void ciuki_radeon_kms_fault(const char *what, const char *file, int line_no);
int ciuki_radeon_kms_excluded(void);
int ciuki_radeon_kms_not_admitted(void);

int ciuki_radeon_kms_excluded(void)
{
    pr_err("[3d] radeon-kms excluded asic path ran\n");
    ciuki_radeon_kms_fault("excluded asic path", __FILE__, __LINE__);
    return -ENODEV;
}

int ciuki_radeon_kms_not_admitted(void)
{
    pr_err("[3d] radeon-kms path not admitted ran\n");
    ciuki_radeon_kms_fault("path not admitted", __FILE__, __LINE__);
    return -ENODEV;
}

/* A neutral answer whose precondition did not hold. */
#define PRECONDITION_FAILED() ciuki_radeon_kms_fault("neutral answer precondition", __FILE__, __LINE__)

static void refused(const char *what)
{
    pr_debug("radeon-kms: %s refused (one display owner)\n", what);
}

/* linux/vgaarb.h, linux/vga_switcheroo.h: radeon_device_init registers a
 * VGA client and a switcheroo client; one legacy GPU, no decode changes. */
int vga_client_register(struct pci_dev *pdev, unsigned int (*set_decode)(struct pci_dev *, bool))
{ (void)pdev; (void)set_decode; refused("vga_client_register"); return 0; }
int vga_switcheroo_register_client(struct pci_dev *dev, const struct vga_switcheroo_client_ops *ops, bool pm)
{ (void)dev; (void)ops; (void)pm; refused("vga_switcheroo_register_client"); return 0; }
void vga_switcheroo_unregister_client(struct pci_dev *dev) { (void)dev; }
int vga_switcheroo_init_domain_pm_ops(struct device *dev, struct dev_pm_domain *domain)
{ (void)dev; (void)domain; refused("vga_switcheroo_init_domain_pm_ops"); return -EINVAL; }
void vga_switcheroo_fini_domain_pm_ops(struct device *dev) { (void)dev; }

/* drm_probe_helper.h, drm_modeset_lock.h, drm_crtc_helper.h: reached by
 * radeon_device_init/_fini and radeon_gpu_reset (D7) with no mode object
 * (radeon_modeset_init is not run, decision D4): nothing to poll, lock or
 * force. */
void drm_kms_helper_poll_enable(struct drm_device *dev) { (void)dev; refused("drm_kms_helper_poll_enable"); }
void drm_kms_helper_poll_disable(struct drm_device *dev) { (void)dev; }
void drm_modeset_lock_all(struct drm_device *dev) { (void)dev; }
void drm_modeset_unlock_all(struct drm_device *dev) { (void)dev; }
void drm_helper_hpd_irq_event(struct drm_device *dev) { (void)dev; refused("drm_helper_hpd_irq_event"); }
int drm_helper_connector_dpms(struct drm_connector *connector, int mode)
{ (void)connector; (void)mode; refused("drm_helper_connector_dpms"); return -EOPNOTSUPP; }
void drm_helper_resume_force_mode(struct drm_device *dev) { (void)dev; refused("drm_helper_resume_force_mode"); }

/* drm_vblank.c (the layer's round 3, doc 4.7): radeon_irq_kms_init calls
 * drm_vblank_init(ddev, num_crtc). No vblank user is ever registered
 * (decision D4), so the device keeps num_crtcs 0: drm_dev_has_vblank is
 * false and the layer refuses the vblank ioctls, as upstream does for a
 * device without vblank support. */
int drm_vblank_init(struct drm_device *dev, unsigned int num_vblanks)
{ (void)dev; (void)num_vblanks; refused("drm_vblank_init"); return 0; }

/* drm_mode_object.c (KMS objects: decision D3 of gpuplat, not compiled):
 * no mode object exists, so every lookup misses, as upstream's idr lookup
 * of an absent id. Reached by a client: r100_cs_packet_parse_vline (the CS
 * checker's vline wait, r100.c 1473, via drm_crtc_find) and RADEON_INFO
 * CRTC_FROM_ID answer -ENOENT/-EINVAL exactly as upstream on a device
 * without that CRTC; never a trap (a client must not be able to make the
 * owner quarantine the device). */
struct drm_mode_object *drm_mode_object_find(struct drm_device *dev, struct drm_file *file_priv, uint32_t id,
                                             uint32_t type)
{ (void)dev; (void)file_priv; (void)id; (void)type; return NULL; }

/* drm_cache.c drm_need_swiotlb (x86 without memory encryption: whether
 * iomem reaches beyond the DMA mask): the baseline machines have no
 * swiotlb and every page the module gets is below 1 GiB. */
bool drm_need_swiotlb(int dma_bits) { (void)dma_bits; return false; }

/* drm_nomodeset.c: no "nomodeset" parameter on CiukiOS (reached only by
 * radeon_module_init, which module_init never references). */
bool drm_firmware_drivers_only(void) { return false; }

/* radeon_pm.c (power management is not admitted, design 3.2): the engine
 * and memory clocks stay as the BIOS posted them; radeon_get_clock_info
 * (admitted, D4) still records them for RADEON_INFO. */
int radeon_pm_init(struct radeon_device *rdev)
{
    (void)rdev;
    pr_info("radeon-kms: power management not admitted, clocks as posted\n");
    return 0;
}
void radeon_pm_fini(struct radeon_device *rdev) { (void)rdev; }
void radeon_pm_suspend(struct radeon_device *rdev) { (void)rdev; }
void radeon_pm_resume(struct radeon_device *rdev) { (void)rdev; }
int radeon_pm_late_init(struct radeon_device *rdev) { (void)rdev; return 0; } /* DPM only */

/* radeon_uvd.c, radeon_vce.c: R300/R4xx have no UVD or VCE block, so the
 * upstream loops over the session handles never find one. */
void radeon_uvd_free_handles(struct radeon_device *rdev, struct drm_file *filp)
{
    (void)filp;
    if (rdev->uvd.max_handles) PRECONDITION_FAILED();
}
void radeon_vce_free_handles(struct radeon_device *rdev, struct drm_file *filp)
{
    (void)filp;
    for (int i = 0; i < RADEON_MAX_VCE_HANDLES; ++i)
        if (atomic_read(&rdev->vce.handles[i])) PRECONDITION_FAILED();
}

/* radeon_vm.c: pre-Cayman parts have no GPU virtual memory; bo->va stays
 * empty (radeon_gem_va_ioctl refuses them), so radeon_bo_move_notify's
 * invalidation has nothing to walk. */
void radeon_vm_bo_invalidate(struct radeon_device *rdev, struct radeon_bo *bo)
{
    (void)rdev;
    if (!list_empty(&bo->va)) PRECONDITION_FAILED();
}

/* atombios_encoders.c, atombios_crtc.c (radeon_gpu_reset on ATOM boards):
 * no encoder object exists (radeon_modeset_init is not run, decision D4),
 * and the display engine PLL is a DCE4+ block. */
void radeon_atom_encoder_init(struct radeon_device *rdev)
{
    if (!list_empty(&rdev->ddev->mode_config.encoder_list)) PRECONDITION_FAILED();
}
void radeon_atom_disp_eng_pll_init(struct radeon_device *rdev)
{
    if (ASIC_IS_DCE4(rdev)) PRECONDITION_FAILED();
}

/* ---- drm_prime.c: refused (no cross-process sharing, doc 4.2) ------------- */
struct sg_table *drm_prime_pages_to_sg(struct drm_device *dev, struct page **pages, unsigned int nr_pages)
{ (void)dev; (void)pages; (void)nr_pages; return ERR_PTR(-EOPNOTSUPP); }
struct dma_buf *drm_gem_prime_export(struct drm_gem_object *obj, int flags)
{ (void)obj; (void)flags; return ERR_PTR(-EOPNOTSUPP); }
void drm_prime_gem_destroy(struct drm_gem_object *obj, struct sg_table *sg)
{ (void)obj; (void)sg; PRECONDITION_FAILED(); /* no imported object can exist */ }
int drm_prime_sg_to_dma_addr_array(struct sg_table *sgt, dma_addr_t *addrs, int max_pages)
{ (void)sgt; (void)addrs; (void)max_pages; return -EOPNOTSUPP; }
int drm_gem_prime_handle_to_fd(struct drm_device *dev, struct drm_file *file_priv, u32 handle, u32 flags,
                               int *prime_fd)
{ (void)dev; (void)file_priv; (void)handle; (void)flags; (void)prime_fd; return -EOPNOTSUPP; }
int drm_gem_prime_fd_to_handle(struct drm_device *dev, struct drm_file *file_priv, int prime_fd, u32 *handle)
{ (void)dev; (void)file_priv; (void)prime_fd; (void)handle; return -EOPNOTSUPP; }
int drm_gem_prime_mmap(struct drm_gem_object *obj, struct vm_area_struct *vma)
{ (void)obj; (void)vma; return -EOPNOTSUPP; }
