/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 4: the references of the nouveau DRM units outside the
 * module (excluded.c holds the nvkm side; the two cannot share a unit:
 * nouveau_bios.h and nvkm's subdev/bios/bit.h both define struct
 * bit_entry). */
#include "port.h"
/* ---- the nouveau DRM units' references outside the module ----------------
 * Each entry is a recorded refusal or the documented no-op of a service the
 * nv2d owner replaces (design section 16.3). Display, legacy VBIOS tables,
 * fbcon, hwmon and VGA switching stay with the owner (build.py
 * DISPLAY_OWNER); round 9 links the display units (build.py DISPLAY): the
 * module creates its CRTCs, encoders and connectors under the layer's
 * OBJECTS policy (never committed; gpu-platform-complete.md 13.2) and the
 * owner keeps the scanout. The NV50+ copy and fence classes are never reached on the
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
#include <drm/drm_mode_config.h>
#include <drm/display/drm_dp_helper.h>      /* round 9: the DP seams */
#include <drm/display/drm_dp_mst_helper.h>
#include "nouveau_encoder.h"

/* nouveau_fbcon.c's module option (upstream default, nouveau_fbcon.c:57-58),
 * printed by nouveau_display_options; the unit is owner-kept (build.py
 * DISPLAY_OWNER). Round 9: nouveau_connector.c's options are its own. */
int nouveau_nofbaccel = 0;

/* Round 9 (design 21.5): the display units are linked (build.py DISPLAY):
 * nouveau_display.c, nouveau_connector.c, nouveau_bios.c and dispnv04 replace
 * the headless nouveau_display_create of rounds 7-8 and the stubs beside it.
 * Their references outside the module are the NV50+/DisplayPort entry points
 * and fbcon's (below): recorded refusals and no-ops, each unreachable on
 * NV30-NV4x for the upstream reason given. */
int nv50_display_create(struct drm_device *dev)
{ (void)dev; return ciuki_nv61_excluded("nv50_display_create"); }   /* nouveau_display.c:711-716: NV04_DISP takes nv04_display_create */
int nouveau_dp_detect(struct nouveau_connector *c, struct nouveau_encoder *e)
{ (void)c; (void)e; ciuki_nv61_excluded("nouveau_dp_detect"); return NOUVEAU_DP_NONE; }   /* nouveau_connector.c:426: a DP encoder only */
void nouveau_dp_irq(struct nouveau_drm *drm, struct nouveau_connector *c)
{ (void)drm; (void)c; ciuki_nv61_excluded("nouveau_dp_irq"); }   /* nouveau_connector.c:1194: a DP connector's IRQ event only */
enum drm_mode_status nv50_dp_mode_valid(struct drm_connector *c, struct nouveau_encoder *e,
                                        const struct drm_display_mode *m, unsigned *clock)
{ (void)c; (void)e; (void)m; (void)clock; ciuki_nv61_excluded("nv50_dp_mode_valid"); return MODE_BAD; }   /* :1085, DCB_OUTPUT_DP */
bool nv50_has_mst(struct nouveau_drm *drm)
{ (void)drm; ciuki_nv61_excluded("nv50_has_mst"); return false; }   /* nouveau_connector.c:1120, after a DP check */
/* The layer has no DisplayPort helpers (third_party/linux-drm-6.1.100
 * display/drm_dp_helper.c and drm_dp_mst_topology.c are not compiled):
 * nouveau_connector.c calls these for DisplayPort/eDP connectors only
 * (:917, :933, :1388) and the MST check for an atomic driver (:1123;
 * pre-NV50 is not atomic, dispnv04/disp.c:236-237). An amendment request
 * to fx-gpuplat if NV50+ ever joins (it is outside the baseline). */
void drm_dp_aux_init(struct drm_dp_aux *aux) { (void)aux; ciuki_nv61_excluded("drm_dp_aux_init"); }
int drm_dp_aux_register(struct drm_dp_aux *aux) { (void)aux; return ciuki_nv61_excluded("drm_dp_aux_register"); }
void drm_dp_aux_unregister(struct drm_dp_aux *aux) { (void)aux; ciuki_nv61_excluded("drm_dp_aux_unregister"); }
int drm_dp_mst_root_conn_atomic_check(struct drm_connector_state *s, struct drm_dp_mst_topology_mgr *mgr)
{ (void)s; (void)mgr; return ciuki_nv61_excluded("drm_dp_mst_root_conn_atomic_check"); }
/* fbdev emulation stays off (DISPLAY_OWNER): upstream's own answers without
 * an fbdev helper. nouveau_fbcon_output_poll_changed returns at once when
 * drm->fbcon is NULL (nouveau_fbcon.c:491-498), the case of a driver whose
 * nouveau_fbcon_init created none; the accel save/restore are called only by
 * mode_set_base_atomic (dispnv04/crtc.c:912-924), the fb_helper's kernel
 * debugger path, which needs an fbdev helper. */
void nouveau_fbcon_output_poll_changed(struct drm_device *dev) { (void)dev; }
void nouveau_fbcon_accel_save_disable(struct drm_device *dev) { (void)dev; ciuki_nv61_excluded("nouveau_fbcon_accel_save_disable"); }
void nouveau_fbcon_accel_restore(struct drm_device *dev) { (void)dev; ciuki_nv61_excluded("nouveau_fbcon_accel_restore"); }

/* nouveau_bios.c is compiled with its nouveau_bios_init/_takedown renamed
 * (build.py flags: ciuki_nv61_bios_init_upstream/_takedown_upstream, no
 * source change; PATCHES.md "Build-time adaptations"). Their slot in
 * nouveau_drm_device_init (right after nouveau_ttm_init, before anything is
 * allocated; nouveau_drm.c:596-602) is where the owner's VRAM outside the 3D
 * heap is reserved (D3, device.c); the upstream parse of the legacy VBIOS
 * tables (DCB, LVDS/TMDS, fp mode table) runs after it, and the reservation
 * goes after upstream's takedown (nouveau_drm.c:636-639, 674-677). */
int ciuki_nv61_bios_init_upstream(struct drm_device *dev);
void ciuki_nv61_bios_takedown_upstream(struct drm_device *dev);
int nouveau_bios_init(struct drm_device *dev)
{
    int ret = ciuki_nv61_reserve_vram(nouveau_drm(dev));
    if (ret)
        return ret;
    ret = ciuki_nv61_bios_init_upstream(dev);
    if (ret)
        ciuki_nv61_release_vram(nouveau_drm(dev));   /* fail_bios: no takedown follows */
    return ret;
}
void nouveau_bios_takedown(struct drm_device *dev)
{
    ciuki_nv61_bios_takedown_upstream(dev);
    ciuki_nv61_release_vram(nouveau_drm(dev));
}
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

