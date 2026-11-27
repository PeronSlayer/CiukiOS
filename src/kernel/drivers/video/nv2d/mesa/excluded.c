/* SPDX-License-Identifier: GPL-2.0-only
 * Linux v3.3 units outside this NV04-NV2x port: Linux fbcon and later
 * engines. The native CiukiOS console supplies its own framebuffer and
 * retained PM lifetime, without a Linux fbcon instance. fx-nvvieux builds nouveau_bios.c,
 * nouveau_hw.c, nouveau_calc.c, nouveau_gpio.c, nv10_gpio.c and
 * nouveau_i2c.c, the five NV04-NV2x PM units, KMS core/helpers and the
 * original NV04-NV2x display/output units, plus external sensors. Derived
 * source patches are inventoried separately. The native provider owns
 * scanout, console handoff and retained PCI PM; see docs/validation/fx-nvvieux.md. */
#include "drmP.h"
#include "nouveau_drv.h"
#include "nouveau_fbcon.h"
#include "nouveau_pm.h"
#include "nouveau_gpio.h"
#include "nouveau_hw.h"
#include "nouveau_vm.h"
#include "nouveau_mm.h"
#include "nv50_display.h"

void nouveau_fbcon_fini(struct drm_device *dev)
{
    return;
}
int nouveau_fbcon_init(struct drm_device *dev)
{
    return -ENODEV;
}
void nouveau_fbcon_set_suspend(struct drm_device *dev, int state)
{
    return;
}
void nouveau_fbcon_zfill_all(struct drm_device *dev)
{
    return;
}
int nouveau_vm_get(struct nouveau_vm * a0, u64 size, u32 page_shift, u32 access, struct nouveau_vma * a4)
{
    return -ENODEV;
}
void nouveau_vm_map(struct nouveau_vma * a0, struct nouveau_mem * a1)
{
    return;
}
void nouveau_vm_map_sg(struct nouveau_vma * a0, u64 offset, u64 length, struct nouveau_mem * a3)
{
    return;
}
int nouveau_vm_new(struct drm_device * a0, u64 offset, u64 length, u64 mm_offset, struct nouveau_vm ** a4)
{
    return -ENODEV;
}
void nouveau_vm_put(struct nouveau_vma * a0)
{
    return;
}
int nouveau_vm_ref(struct nouveau_vm * a0, struct nouveau_vm ** a1, struct nouveau_gpuobj *pgd)
{
    return -ENODEV;
}
void nouveau_vm_unmap(struct nouveau_vma * a0)
{
    return;
}
void nv30_fb_free_tile_region(struct drm_device *dev, int i)
{
    return;
}
int nv30_fb_init(struct drm_device * a0)
{
    return -ENODEV;
}
void nv30_fb_init_tile_region(struct drm_device *dev, int i, uint32_t addr, uint32_t size, uint32_t pitch, uint32_t flags)
{
    return;
}
void nv30_fb_takedown(struct drm_device * a0)
{
    return;
}
int nv31_mpeg_create(struct drm_device *dev)
{
    return -ENODEV;
}
int nv40_fb_init(struct drm_device * a0)
{
    return -ENODEV;
}
void nv40_fb_set_tile_region(struct drm_device *dev, int i)
{
    return;
}
void nv40_fb_takedown(struct drm_device * a0)
{
    return;
}
int nv40_fifo_create_context(struct nouveau_channel * a0)
{
    return -ENODEV;
}
int nv40_fifo_init(struct drm_device * a0)
{
    return -ENODEV;
}
int nv40_fifo_load_context(struct nouveau_channel * a0)
{
    return -ENODEV;
}
int nv40_fifo_unload_context(struct drm_device * a0)
{
    return -ENODEV;
}
int nv40_graph_create(struct drm_device * a0)
{
    return -ENODEV;
}
int nv40_mc_init(struct drm_device * a0)
{
    return -ENODEV;
}
void nv40_mc_takedown(struct drm_device * a0)
{
    return;
}
int nv40_pm_clocks_get(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return -ENODEV;
}
void * nv40_pm_clocks_pre(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return NULL;
}
int nv40_pm_clocks_set(struct drm_device * a0, void * a1)
{
    return -ENODEV;
}
int nv40_pm_pwm_get(struct drm_device * a0, int a1, u32 * a2, u32 * a3)
{
    return -ENODEV;
}
int nv40_pm_pwm_set(struct drm_device * a0, int a1, u32 a2, u32 a3)
{
    return -ENODEV;
}
int nv50_display_create(struct drm_device *dev)
{
    return -ENODEV;
}
void nv50_display_destroy(struct drm_device *dev)
{
    return;
}
int nv50_display_early_init(struct drm_device *dev)
{
    return -ENODEV;
}
void nv50_display_fini(struct drm_device *dev)
{
    return;
}
int nv50_display_init(struct drm_device *dev)
{
    return -ENODEV;
}
void nv50_display_late_takedown(struct drm_device *dev)
{
    return;
}
int nv50_fb_init(struct drm_device * a0)
{
    return -ENODEV;
}
void nv50_fb_takedown(struct drm_device * a0)
{
    return;
}
void nv50_fb_vm_trap(struct drm_device * a0, int display)
{
    return;
}
int nv50_fifo_channel_id(struct drm_device * a0)
{
    return -ENODEV;
}
int nv50_fifo_create_context(struct nouveau_channel * a0)
{
    return -ENODEV;
}
void nv50_fifo_destroy_context(struct nouveau_channel * a0)
{
    return;
}
int nv50_fifo_init(struct drm_device * a0)
{
    return -ENODEV;
}
int nv50_fifo_load_context(struct nouveau_channel * a0)
{
    return -ENODEV;
}
void nv50_fifo_takedown(struct drm_device * a0)
{
    return;
}
void nv50_fifo_tlb_flush(struct drm_device *dev)
{
    return;
}
int nv50_fifo_unload_context(struct drm_device * a0)
{
    return -ENODEV;
}
int nv50_gpio_drive(struct drm_device *dev, int line, int dir, int out)
{
    return -ENODEV;
}
void nv50_gpio_fini(struct drm_device *dev)
{
    return;
}
int nv50_gpio_init(struct drm_device *dev)
{
    return -ENODEV;
}
void nv50_gpio_irq_enable(struct drm_device * a0, int line, bool on)
{
    return;
}
int nv50_gpio_sense(struct drm_device *dev, int line)
{
    return -ENODEV;
}
int nv50_graph_create(struct drm_device * a0)
{
    return -ENODEV;
}
void nv50_instmem_flush(struct drm_device * a0)
{
    return;
}
int nv50_instmem_get(struct nouveau_gpuobj * a0, struct nouveau_channel * a1, u32 size, u32 align)
{
    return -ENODEV;
}
int nv50_instmem_init(struct drm_device * a0)
{
    return -ENODEV;
}
int nv50_instmem_map(struct nouveau_gpuobj * a0)
{
    return -ENODEV;
}
void nv50_instmem_put(struct nouveau_gpuobj * a0)
{
    return;
}
void nv50_instmem_resume(struct drm_device * a0)
{
    return;
}
int nv50_instmem_suspend(struct drm_device * a0)
{
    return -ENODEV;
}
void nv50_instmem_takedown(struct drm_device * a0)
{
    return;
}
void nv50_instmem_unmap(struct nouveau_gpuobj * a0)
{
    return;
}
int nv50_mc_init(struct drm_device * a0)
{
    return -ENODEV;
}
void nv50_mc_takedown(struct drm_device * a0)
{
    return;
}
int nv50_mpeg_create(struct drm_device *dev)
{
    return -ENODEV;
}
int nv50_pm_clocks_get(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return -ENODEV;
}
void * nv50_pm_clocks_pre(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return NULL;
}
int nv50_pm_clocks_set(struct drm_device * a0, void * a1)
{
    return -ENODEV;
}
int nv50_pm_pwm_get(struct drm_device * a0, int a1, u32 * a2, u32 * a3)
{
    return -ENODEV;
}
int nv50_pm_pwm_set(struct drm_device * a0, int a1, u32 a2, u32 a3)
{
    return -ENODEV;
}
void nv50_vram_del(struct drm_device * a0, struct nouveau_mem ** a1)
{
    return;
}
void nv50_vram_fini(struct drm_device * a0)
{
    return;
}
bool nv50_vram_flags_valid(struct drm_device * a0, u32 tile_flags)
{
    return false;
}
int nv50_vram_init(struct drm_device * a0)
{
    return -ENODEV;
}
int nv50_vram_new(struct drm_device * a0, u64 size, u32 align, u32 size_nc, u32 memtype, struct nouveau_mem ** a5)
{
    return -ENODEV;
}
int nv84_bsp_create(struct drm_device *dev)
{
    return -ENODEV;
}
int nv84_crypt_create(struct drm_device * a0)
{
    return -ENODEV;
}
void nv84_instmem_flush(struct drm_device * a0)
{
    return;
}
int nv84_vp_create(struct drm_device *dev)
{
    return -ENODEV;
}
int nv98_crypt_create(struct drm_device *dev)
{
    return -ENODEV;
}
int nv98_ppp_create(struct drm_device *dev)
{
    return -ENODEV;
}
int nva3_copy_create(struct drm_device *dev)
{
    return -ENODEV;
}
int nva3_pm_clocks_get(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return -ENODEV;
}
void * nva3_pm_clocks_pre(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return NULL;
}
int nva3_pm_clocks_set(struct drm_device * a0, void * a1)
{
    return -ENODEV;
}
int nvc0_copy_create(struct drm_device *dev, int engine)
{
    return -ENODEV;
}
int nvc0_fb_init(struct drm_device * a0)
{
    return -ENODEV;
}
void nvc0_fb_takedown(struct drm_device * a0)
{
    return;
}
int nvc0_fifo_channel_id(struct drm_device * a0)
{
    return -ENODEV;
}
int nvc0_fifo_create_context(struct nouveau_channel * a0)
{
    return -ENODEV;
}
void nvc0_fifo_destroy_context(struct nouveau_channel * a0)
{
    return;
}
void nvc0_fifo_disable(struct drm_device * a0)
{
    return;
}
void nvc0_fifo_enable(struct drm_device * a0)
{
    return;
}
int nvc0_fifo_init(struct drm_device * a0)
{
    return -ENODEV;
}
int nvc0_fifo_load_context(struct nouveau_channel * a0)
{
    return -ENODEV;
}
bool nvc0_fifo_reassign(struct drm_device * a0, bool a1)
{
    return false;
}
void nvc0_fifo_takedown(struct drm_device * a0)
{
    return;
}
int nvc0_fifo_unload_context(struct drm_device * a0)
{
    return -ENODEV;
}
int nvc0_graph_create(struct drm_device * a0)
{
    return -ENODEV;
}
int nvc0_instmem_init(struct drm_device * a0)
{
    return -ENODEV;
}
void nvc0_instmem_resume(struct drm_device * a0)
{
    return;
}
int nvc0_instmem_suspend(struct drm_device * a0)
{
    return -ENODEV;
}
void nvc0_instmem_takedown(struct drm_device * a0)
{
    return;
}
int nvc0_pm_clocks_get(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return -ENODEV;
}
void * nvc0_pm_clocks_pre(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return NULL;
}
int nvc0_pm_clocks_set(struct drm_device * a0, void * a1)
{
    return -ENODEV;
}
bool nvc0_vram_flags_valid(struct drm_device * a0, u32 tile_flags)
{
    return false;
}
int nvc0_vram_init(struct drm_device * a0)
{
    return -ENODEV;
}
int nvc0_vram_new(struct drm_device * a0, u64 size, u32 align, u32 ncmin, u32 memtype, struct nouveau_mem ** a5)
{
    return -ENODEV;
}
int nvd0_display_create(struct drm_device * a0)
{
    return -ENODEV;
}
struct nouveau_bo * nvd0_display_crtc_sema(struct drm_device * a0, int crtc)
{
    return NULL;
}
void nvd0_display_destroy(struct drm_device * a0)
{
    return;
}
void nvd0_display_fini(struct drm_device * a0)
{
    return;
}
int nvd0_display_init(struct drm_device * a0)
{
    return -ENODEV;
}
int nvd0_gpio_drive(struct drm_device *dev, int line, int dir, int out)
{
    return -ENODEV;
}
int nvd0_gpio_sense(struct drm_device *dev, int line)
{
    return -ENODEV;
}

/* MXM belongs to later chipsets. */
int nouveau_mxm_init(struct drm_device *dev) { return 0; }
void nouveau_mxm_fini(struct drm_device *dev) { }
int nv50_display_flip_next(struct drm_crtc *crtc, struct drm_framebuffer *fb,
                          struct nouveau_channel *chan) { return -ENODEV; }
int nvd0_display_flip_next(struct drm_crtc *crtc, struct drm_framebuffer *fb,
                          struct nouveau_channel *chan, u32 interval) { return -ENODEV; }
