/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: the Linux v3.3 nouveau units outside the port, by the
 * owner's exception to driver rule 3 (2026-11-20 01:32): modesetting and
 * display (nouveau_display.c, nv04_display.c, nouveau_fbcon.c, nv04_crtc.c
 * and the other output units), the VBIOS interpreter (nouveau_bios.c,
 * nouveau_hw.c PLL code), GPIO, power management, and every NV30+/NV40/
 * NV50/NVC0/NVD0 engine the shared engine table of nouveau_state.c names.
 * The port admits only NV04-NV2x, so the NV30+ entries are never reached;
 * they fail like an absent engine. The entries the NV04-NV2x path does
 * reach return what lets the original code continue without that unit, as
 * stated next to each. Prototypes are the original declarations of the
 * vendored headers. docs/design/nouveau-complete-module-plan.md lists what
 * porting each excluded unit needs. */
#include "drmP.h"
#include "nouveau_drv.h"
#include "nouveau_fbcon.h"
#include "nouveau_pm.h"
#include "nouveau_gpio.h"
#include "nouveau_hw.h"
#include "nouveau_vm.h"
#include "nouveau_mm.h"
#include "nv50_display.h"

/* VBIOS (nouveau_bios.c): the VBE BIOS POSTed the adapter; no table is parsed or script run. */
int nouveau_bios_init(struct drm_device * a0)
{
    return 0;
}
/* VBIOS. */
void nouveau_bios_takedown(struct drm_device *dev)
{
    return;
}
/* modesetting (nouveau_display.c): no CRTC is created, mode_config.num_crtc stays 0. */
int nouveau_display_create(struct drm_device *dev)
{
    return 0;
}
/* modesetting. */
void nouveau_display_destroy(struct drm_device *dev)
{
    return;
}
int nouveau_display_dumb_create(struct drm_file * a0, struct drm_device * a1, struct drm_mode_create_dumb *args)
{
    return -ENODEV;
}
int nouveau_display_dumb_destroy(struct drm_file * a0, struct drm_device * a1, uint32_t handle)
{
    return -ENODEV;
}
int nouveau_display_dumb_map_offset(struct drm_file * a0, struct drm_device * a1, uint32_t handle, uint64_t *offset)
{
    return -ENODEV;
}
void nouveau_display_fini(struct drm_device *dev)
{
    return;
}
int nouveau_display_init(struct drm_device *dev)
{
    return -ENODEV;
}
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
/* modesetting: no page flip is queued (NvSw method 0x0500). */
int nouveau_finish_page_flip(struct nouveau_channel * a0, struct nouveau_page_flip_state * a1)
{
    return -EINVAL;
}
/* GPIO (nouveau_gpio.c): no GPIO table without the VBIOS. */
int nouveau_gpio_create(struct drm_device * a0)
{
    return 0;
}
/* GPIO. */
void nouveau_gpio_destroy(struct drm_device * a0)
{
    return;
}
/* VBIOS PLL limits (nouveau_hw.c): unknown, so nv04_timer_init keeps the firmware PTIMER ratio as Linux does for an unknown input clock. */
int nouveau_hw_get_clock(struct drm_device * a0, enum pll_types plltype)
{
    return 0;
}
/* power management. */
void nouveau_pm_fini(struct drm_device *dev)
{
    return;
}
/* power management (nouveau_pm.c). */
int nouveau_pm_init(struct drm_device *dev)
{
    return 0;
}
void nouveau_pm_resume(struct drm_device *dev)
{
    return;
}
int nouveau_run_vbios_init(struct drm_device * a0)
{
    return -ENODEV;
}
void nouveau_vblank_disable(struct drm_device *dev, int crtc)
{
    return;
}
int nouveau_vblank_enable(struct drm_device *dev, int crtc)
{
    return -ENODEV;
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
int nouveau_voltage_gpio_get(struct drm_device * a0)
{
    return -ENODEV;
}
int nouveau_voltage_gpio_set(struct drm_device * a0, int voltage)
{
    return -ENODEV;
}
int nv04_display_create(struct drm_device * a0)
{
    return -ENODEV;
}
void nv04_display_destroy(struct drm_device * a0)
{
    return;
}
/* modesetting (nv04_display.c): the CRTCs stay with the VBE/nv2d owner. */
int nv04_display_early_init(struct drm_device * a0)
{
    return 0;
}
void nv04_display_fini(struct drm_device * a0)
{
    return;
}
int nv04_display_init(struct drm_device * a0)
{
    return -ENODEV;
}
/* modesetting. */
void nv04_display_late_takedown(struct drm_device * a0)
{
    return;
}
int nv04_pm_clocks_get(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return -ENODEV;
}
void * nv04_pm_clocks_pre(struct drm_device * a0, struct nouveau_pm_level * a1)
{
    return NULL;
}
int nv04_pm_clocks_set(struct drm_device * a0, void * a1)
{
    return -ENODEV;
}
int nv10_gpio_drive(struct drm_device *dev, int line, int dir, int out)
{
    return -ENODEV;
}
void nv10_gpio_fini(struct drm_device *dev)
{
    return;
}
int nv10_gpio_init(struct drm_device *dev)
{
    return -ENODEV;
}
void nv10_gpio_irq_enable(struct drm_device * a0, int line, bool on)
{
    return;
}
int nv10_gpio_sense(struct drm_device *dev, int line)
{
    return -ENODEV;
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
int nv40_temp_get(struct drm_device *dev)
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
int nv84_temp_get(struct drm_device *dev)
{
    return -ENODEV;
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
/* VBIOS BIT tables (memory timings, power management). */
int bit_table(struct drm_device * a0, u8 id, struct bit_entry * a2)
{
    return -ENOENT;
}
