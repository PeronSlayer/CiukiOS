/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 4: the references of the nouveau DRM units outside the
 * module (excluded.c holds the nvkm side; the two cannot share a unit:
 * nouveau_bios.h and nvkm's subdev/bios/bit.h both define struct
 * bit_entry). */
#include "port.h"
/* ---- the nouveau DRM units' references outside the module ----------------
 * Each entry is a recorded refusal or the documented no-op of a service the
 * nv2d owner replaces (design section 16.3). Display, legacy VBIOS tables,
 * fbcon, hwmon and VGA switching are the round-4 display units
 * (build.py LATER[4]: dispnv04, nouveau_display.c, nouveau_bios.c,
 * nouveau_connector.c, ...); until they are compiled the module is headless
 * (no CRTC, no connector: nouveau_drm_device_init skips nouveau_display_init
 * when mode_config.num_crtc is 0, nouveau_drm.c:603-607) and the owner keeps
 * the scanout. The NV50+ copy and fence classes are never reached on the
 * chips this module binds (nouveau_bo_move_init tries each class with
 * nvif_object_ctor first, nouveau_bo.c:1012-1067; nouveau_accel_init picks
 * the fence implementation by family, nouveau_drm.c:330-360). */
#include "nouveau_drv.h"
#include "nouveau_bios.h"
#include "nouveau_bo.h"
#include "nouveau_display.h"
#include "nouveau_fbcon.h"
#include "nouveau_fence.h"
#include "nouveau_hwmon.h"
#include "nouveau_vga.h"
#include "nouveau_connector.h"
#include <core/tegra.h>
#include <drm/drm_aperture.h>
#include <drm/drm_prime.h>
#include <drm/drm_mode_config.h>   /* round 7: the headless mode configuration */

/* nouveau_connector.c and nouveau_fbcon.c module options (upstream defaults:
 * nouveau_connector.c:47-73, nouveau_fbcon.c:59-61), printed by
 * nouveau_display_options; the units themselves are round 4's. */
int nouveau_tv_disable = 0;
int nouveau_ignorelid = 0;
int nouveau_duallink = 1;
int nouveau_hdmimhz = 0;
int nouveau_nofbaccel = 0;

/* Round 7: since fx-gpuplat round 4 the layer runs the upstream KMS core,
 * so drm_dev_register of a DRIVER_MODESET driver validates and registers the
 * mode configuration (drm_drv.c drm_dev_register -> drm_mode_config_validate,
 * drm_modeset_register_all), which needs it initialised. Until the display
 * units are compiled this is upstream's nouveau_display_create
 * (nouveau_display.c:659-743) on its headless branch, the one Linux takes
 * for a board whose VBIOS lists no DCB entry: the display record, the mode
 * configuration with nouveau's limits for the family, no display object, no
 * CRTC/encoder/connector, drm_mode_config_reset. Left out because they act
 * only on connectors, which do not exist here: the scaling/DVI-I connector
 * properties and the connector poll helper (drm_kms_helper_poll_init/
 * disable). nouveau_mode_config_funcs (fb_create, output_poll_changed) lives
 * in nouveau_display.c with the display units: no funcs record is set, and
 * the layer's OBJECTS policy gives fb_create its refusal (kms.c
 * ldrm_kms_bind). The record of the excluded display stays. */
int nouveau_display_create(struct drm_device *dev)
{
    struct nouveau_drm *drm = nouveau_drm(dev);
    struct nouveau_display *disp;
    int ret;

    ciuki_nv61_excluded("nouveau_display_create");   /* headless until dispnv04 */
    disp = drm->display = kzalloc(sizeof(*disp), GFP_KERNEL);
    if (!disp)
        return -ENOMEM;
    ret = drm_mode_config_init(dev);
    if (ret) {
        drm->display = NULL;
        kfree(disp);
        return ret;
    }
    dev->mode_config.min_width = 0;
    dev->mode_config.min_height = 0;
    if (drm->client.device.info.family < NV_DEVICE_INFO_V0_CELSIUS) {
        dev->mode_config.max_width = 2048;
        dev->mode_config.max_height = 2048;
    } else {
        /* Celsius to Curie (NV1x-NV4x, the chips this module binds) */
        dev->mode_config.max_width = 4096;
        dev->mode_config.max_height = 4096;
    }
    dev->mode_config.preferred_depth = 24;
    dev->mode_config.prefer_shadow = 1;
    dev->mode_config.async_page_flip = drm->client.device.info.chipset >= 0x11;
    drm_mode_config_reset(dev);
    return 0;
}

/* nouveau_display_destroy (nouveau_display.c:754-775) of the headless record. */
void nouveau_display_destroy(struct drm_device *dev)
{
    struct nouveau_drm *drm = nouveau_drm(dev);
    struct nouveau_display *disp = drm->display;

    if (!disp)
        return;
    drm_mode_config_cleanup(dev);
    drm->display = NULL;
    kfree(disp);
}
int nouveau_display_init(struct drm_device *dev, bool resume, bool runtime)
{ (void)dev; (void)resume; (void)runtime; return ciuki_nv61_excluded("nouveau_display_init"); }
void nouveau_display_fini(struct drm_device *dev, bool suspend, bool runtime) { (void)dev; (void)suspend; (void)runtime; }
void nouveau_display_hpd_resume(struct drm_device *dev) { (void)dev; }
int nouveau_display_suspend(struct drm_device *dev, bool runtime) { (void)dev; (void)runtime; return 0; }
void nouveau_display_resume(struct drm_device *dev, bool runtime) { (void)dev; (void)runtime; }
int nouveau_display_dumb_create(struct drm_file *f, struct drm_device *dev, struct drm_mode_create_dumb *args)
{ (void)f; (void)dev; (void)args; ciuki_nv61_excluded("nouveau_display_dumb_create"); return -EOPNOTSUPP; }
/* nouveau_bios.c parses the legacy VBIOS tables for dispnv04 (DCB, LVDS,
 * TMDS, fp mode table); nvkm's bios subdevice has already shadowed and
 * checked the image. Without the display the tables have no consumer.
 * Its slot in nouveau_drm_device_init (right after nouveau_ttm_init, before
 * anything is allocated) is where the owner's VRAM outside the 3D heap is
 * reserved (D3, device.c); when nouveau_bios.c is compiled (display units)
 * its nouveau_bios_init/_takedown are renamed by the build and called from
 * here after the reservation. */
int nouveau_bios_init(struct drm_device *dev)
{
    ciuki_nv61_excluded("nouveau_bios_init");
    return ciuki_nv61_reserve_vram(nouveau_drm(dev));
}
void nouveau_bios_takedown(struct drm_device *dev) { ciuki_nv61_release_vram(nouveau_drm(dev)); }
int nouveau_run_vbios_init(struct drm_device *dev) { (void)dev; return ciuki_nv61_excluded("nouveau_run_vbios_init"); }
/* No fbdev console (the owner's console), no hwmon class, no VGA arbiter or
 * switcheroo (the owner decodes legacy VGA). */
int nouveau_fbcon_init(struct drm_device *dev) { (void)dev; return 0; }
void nouveau_fbcon_fini(struct drm_device *dev) { (void)dev; }
void nouveau_fbcon_set_suspend(struct drm_device *dev, int state) { (void)dev; (void)state; }
int nouveau_hwmon_init(struct drm_device *dev) { (void)dev; return 0; }
void nouveau_hwmon_fini(struct drm_device *dev) { (void)dev; }
void nouveau_vga_init(struct nouveau_drm *drm) { (void)drm; }
void nouveau_vga_fini(struct nouveau_drm *drm) { (void)drm; }
void nouveau_vga_lastclose(struct drm_device *dev) { (void)dev; }

/* NV50+ copy engines and fences: never reached on NV30-NV4x/NV6x. */
int nv50_bo_move_init(struct nouveau_channel *c, u32 h) { (void)c; (void)h; return ciuki_nv61_excluded("nv50_bo_move_init"); }
int nvc0_bo_move_init(struct nouveau_channel *c, u32 h) { (void)c; (void)h; return ciuki_nv61_excluded("nvc0_bo_move_init"); }
int nve0_bo_move_init(struct nouveau_channel *c, u32 h) { (void)c; (void)h; return ciuki_nv61_excluded("nve0_bo_move_init"); }
#define NV61_EXCLUDED_MOVE(name) \
    int name(struct nouveau_channel *c, struct ttm_buffer_object *bo, struct ttm_resource *o, struct ttm_resource *n) \
    { (void)c; (void)bo; (void)o; (void)n; return ciuki_nv61_excluded(#name); }
NV61_EXCLUDED_MOVE(nv50_bo_move_m2mf)
NV61_EXCLUDED_MOVE(nv84_bo_move_exec)
NV61_EXCLUDED_MOVE(nva3_bo_move_copy)
NV61_EXCLUDED_MOVE(nvc0_bo_move_m2mf)
NV61_EXCLUDED_MOVE(nvc0_bo_move_copy)
NV61_EXCLUDED_MOVE(nve0_bo_move_copy)
int nv50_fence_create(struct nouveau_drm *d) { (void)d; return ciuki_nv61_excluded("nv50_fence_create"); }
int nv84_fence_create(struct nouveau_drm *d) { (void)d; return ciuki_nv61_excluded("nv84_fence_create"); }
int nvc0_fence_create(struct nouveau_drm *d) { (void)d; return ciuki_nv61_excluded("nvc0_fence_create"); }
/* Tegra SoC devices (nouveau_platform.c, CONFIG_NOUVEAU_PLATFORM_DRIVER). */
int nvkm_device_tegra_new(const struct nvkm_device_tegra_func *f, struct platform_device *p, const char *cfg,
                          const char *dbg, bool detect, bool mmio, u64 mask, struct nvkm_device **out)
{
    (void)f; (void)p; (void)cfg; (void)dbg; (void)detect; (void)mmio; (void)mask; (void)out;
    return ciuki_nv61_excluded("nvkm_device_tegra_new");
}

/* DRM core entry points the shared layer does not carry (amendment 12 of
 * gpu-platform-complete.md: the layer to adopt them). */
/* drivers/video/aperture.c via drm_aperture.c: Linux removes firmware
 * framebuffer drivers (vesafb, efifb) before a native driver takes the
 * scanout. On CiukiOS the nv2d owner keeps the scanout and the VBE
 * fallback; the module takes no scanout, so nothing is removed. */
int drm_aperture_remove_conflicting_pci_framebuffers(struct pci_dev *pdev, const struct drm_driver *req_driver)
{ (void)pdev; (void)req_driver; return 0; }
/* drm_drv.c: true only with the "nomodeset" command-line option, which
 * CiukiOS does not have. */
bool drm_firmware_drivers_only(void) { return false; }
/* PRIME (cross-process buffer sharing) is refused by the platform
 * (gpu-platform-complete.md 4.2): nouveau's driver table names these
 * helpers; every call is a refusal. Import is refused, so an object never
 * carries an attachment to destroy. */
int drm_gem_prime_fd_to_handle(struct drm_device *dev, struct drm_file *f, int prime_fd, uint32_t *handle)
{ (void)dev; (void)f; (void)prime_fd; (void)handle; ciuki_nv61_excluded("drm_gem_prime_fd_to_handle"); return -EOPNOTSUPP; }
int drm_gem_prime_handle_to_fd(struct drm_device *dev, struct drm_file *f, uint32_t handle, uint32_t flags, int *prime_fd)
{ (void)dev; (void)f; (void)handle; (void)flags; (void)prime_fd; ciuki_nv61_excluded("drm_gem_prime_handle_to_fd"); return -EOPNOTSUPP; }
int drm_gem_prime_mmap(struct drm_gem_object *obj, struct vm_area_struct *vma)
{ (void)obj; (void)vma; ciuki_nv61_excluded("drm_gem_prime_mmap"); return -EOPNOTSUPP; }
struct sg_table *drm_prime_pages_to_sg(struct drm_device *dev, struct page **pages, unsigned int nr_pages)
{ (void)dev; (void)pages; (void)nr_pages; ciuki_nv61_excluded("drm_prime_pages_to_sg"); return ERR_PTR(-EOPNOTSUPP); }
void drm_prime_gem_destroy(struct drm_gem_object *obj, struct sg_table *sg)
{ (void)obj; (void)sg; WARN(1, "nouveau61: drm_prime_gem_destroy without an import"); }
int drm_prime_sg_to_dma_addr_array(struct sg_table *sgt, dma_addr_t *addrs, int max_pages)
{ (void)sgt; (void)addrs; (void)max_pages; ciuki_nv61_excluded("drm_prime_sg_to_dma_addr_array"); return -EOPNOTSUPP; }

