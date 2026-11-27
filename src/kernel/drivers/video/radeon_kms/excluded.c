/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-4: the excluded paths of the Linux v6.1.100 radeon module
 * (docs/design/f7-family-radeon-r300.md sections 3.2, 10 and 11). Kinds:
 *  - traps: the functions of excluded ASIC families (R500, R600 and later,
 *    the IGPs, UVD/VCE/VM/DPM blocks) that radeon_asic.c's tables name, and
 *    registration/PM paths and display blocks absent from R300/R4xx.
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
 * the shared layer's (linuxdrm). Round 4: drm_vblank_init and
 * drm_mode_object_find are the layer's too (its round 3). */
#include "include/ciuki_radeon_kms_ldrm.h"
/* radeon.h includes the upstream TTM headers, whose inline loops compare
 * an int with an unsigned constant (ttm_resource.h 312); Linux builds them
 * with -Wno-sign-compare (scripts/Makefile.extrawarn). */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#include "radeon.h"
#pragma clang diagnostic pop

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

/* drm_probe_helper.c, drm_modeset_lock.c, drm_crtc_helper.c: reached by
 * radeon_device_init/_fini and radeon_gpu_reset (D7) with no mode object
 * (radeon_modeset_init is not run, decision D4). The layer compiles these
 * upstream units since its round 4 (KMS object core); device.c initialises
 * the mode configuration as radeon_modeset_init's first step does, so they
 * run upstream's code on an empty configuration: nothing to poll
 * (poll_enabled false), the mode locks taken and released, no CRTC to
 * force. Round 6: the stand-ins are gone. */

/* drm_vblank.c (radeon_irq_kms_init's drm_vblank_init) and
 * drm_mode_object.c (drm_crtc_find of the CS checker's vline packet,
 * r100.c 1473; RADEON_INFO CRTC_FROM_ID) are the layer's since its round 3
 * (gpu-platform-complete.md 12.5): upstream drm_vblank_init and a mode-object
 * registry without objects, so a client's lookup answers -ENOENT/-EINVAL,
 * never a trap. */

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

/* ---- drm_prime.c: refused (no cross-process sharing, doc 4.2) ------------- */
struct sg_table *drm_prime_pages_to_sg(struct drm_device *dev, struct page **pages, unsigned int nr_pages)
{ (void)dev; (void)pages; (void)nr_pages; return ERR_PTR(-EOPNOTSUPP); }
struct dma_buf *drm_gem_prime_export(struct drm_gem_object *obj, int flags)
{ (void)obj; (void)flags; return ERR_PTR(-EOPNOTSUPP); }
void drm_prime_gem_destroy(struct drm_gem_object *obj, struct sg_table *sg)
{ (void)obj; (void)sg; PRECONDITION_FAILED(); /* no imported object can exist */ }
int drm_gem_prime_handle_to_fd(struct drm_device *dev, struct drm_file *file_priv, u32 handle, u32 flags,
                               int *prime_fd)
{ (void)dev; (void)file_priv; (void)handle; (void)flags; (void)prime_fd; return -EOPNOTSUPP; }
int drm_gem_prime_fd_to_handle(struct drm_device *dev, struct drm_file *file_priv, int prime_fd, u32 *handle)
{ (void)dev; (void)file_priv; (void)prime_fd; (void)handle; return -EOPNOTSUPP; }
int drm_gem_prime_mmap(struct drm_gem_object *obj, struct vm_area_struct *vma)
{ (void)obj; (void)vma; return -EOPNOTSUPP; }

/* Round 13: no Linux fbcon on CiukiOS (CONFIG_DRM_FBDEV_EMULATION off).
 * Do not allocate a competing console or disable the current scanout. */
int radeon_fbdev_init(struct radeon_device *rdev) { (void)rdev; return 0; }
void radeon_fbdev_fini(struct radeon_device *rdev)
{ if (rdev->mode_info.rfbdev) PRECONDITION_FAILED(); }
void radeon_fbdev_set_suspend(struct radeon_device *rdev, int state)
{ (void)state; if (rdev->mode_info.rfbdev) PRECONDITION_FAILED(); }
bool radeon_fbdev_robj_is_fb(struct radeon_device *rdev, struct radeon_bo *robj)
{ (void)robj; if (rdev->mode_info.rfbdev) PRECONDITION_FAILED(); return false; }

/* radeon_audio.c:233-236,376-385,696-713. No DCE2 audio on R300/R4xx. */
#include "radeon_audio.h"
void radeon_audio_detect(struct drm_connector *connector, struct drm_encoder *encoder,
                         enum drm_connector_status status)
{
    struct radeon_device *rdev = connector->dev->dev_private;
    (void)encoder; (void)status;
    if (ASIC_IS_DCE2(rdev)) PRECONDITION_FAILED();
}
void radeon_audio_mode_set(struct drm_encoder *encoder, struct drm_display_mode *mode)
{
    (void)mode;
    if (to_radeon_encoder(encoder)->audio) PRECONDITION_FAILED();
}
void radeon_audio_dpms(struct drm_encoder *encoder, int mode)
{
    (void)mode;
    if (to_radeon_encoder(encoder)->audio) PRECONDITION_FAILED();
}

/* No Linux backlight class provider is registered in this port. Upstream
 * encoder initialization handles the error and frees its private data.
 * This is an explicit unsupported service, never a successful fake device. */
#include <linux/backlight.h>
struct backlight_device *backlight_device_register(const char *name, struct device *parent,
    void *data, const struct backlight_ops *ops, const struct backlight_properties *props)
{
    (void)name; (void)parent; (void)data; (void)ops; (void)props;
    return ERR_PTR(-EOPNOTSUPP);
}
void backlight_device_unregister(struct backlight_device *bd)
{ if (bd) PRECONDITION_FAILED(); }

/* radeon_pm.c:1692-1699,1810-1816. The existing BIOS-clock policy has
 * no power states; upstream returns before taking locks or touching clocks. */
void radeon_pm_compute_clocks(struct radeon_device *rdev)
{
    if (rdev->pm.pm_method == PM_METHOD_DPM || rdev->pm.num_power_states >= 2) PRECONDITION_FAILED();
}
