/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 26: link stubs for tests/host/mach64_window_present_test.c, which includes mesa_platform.c to drive its
 * present and present_window over the chip model. The platform's module, interrupt, DMA, registry and presenter neighbours
 * are never reached by that test; each stub traps if it ever is. */
#define STUB(name) void name(void) { __builtin_trap(); }
#define STUB_DATA(name, bytes) char name[bytes]
STUB(display_driver_owner) STUB(dri1_kernel_bind) STUB(dri1_kernel_claim) STUB(dri1_kernel_release)
STUB(fbdev_render3d_enter) STUB(fbdev_render3d_interrupted) STUB(fbdev_render3d_leave) STUB(fbdev_render3d_park)
STUB(fbdev_render3d_park_screen) STUB(fbdev_render3d_resume) STUB(fbdev_render3d_yield)
STUB(fbdev_render3d_prepare) STUB(fbdev_render3d_prepared)
STUB(mach64_mesa_bm_register) STUB(mach64_mesa_display) STUB(mach64_mesa_irq_create) STUB(mach64_mesa_irq_destroy)
STUB(mach64_mesa_irq_init) STUB(mach64_mesa_irq_install) STUB(mach64_mesa_irq_uninstall) STUB(mach64_mesa_irq_wait_vblank)
STUB(mach64_mesa_release) STUB(mach64_mesa_writable) STUB(pmm_alloc_contig) STUB(pmm_free) STUB(registry_activate)
STUB(registry_claim) STUB(registry_get) STUB(registry_quiesce) STUB(registry_release) STUB(render3d_init)
STUB(vmm_cache_alias_ok) STUB(vmm_kernel_pte) STUB(vmm_replace_mmio) STUB(vmm_reserve_mmio) STUB(vmm_revoke_mmio)
STUB_DATA(dri1_kernel_platform, 64);
STUB_DATA(mach64_mesa_drm_driver, 256);
