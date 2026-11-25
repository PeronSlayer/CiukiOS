/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2: the probe and teardown of the Linux v6.1.100 i915 module
 * on the display owner's lease (platform glue; replaces round 1's seam.c).
 *
 * Linux reaches i915_driver_probe (i915_driver.c 868-960) through the PCI
 * core. CiukiOS has no Linux bus: the owner leases the device and this file
 * runs the same sequence, in the same order, calling the upstream
 * functions, minus the display (modes stay the owner's until the port is
 * the mode provider, port plan P4) and minus interrupts (polled mode):
 *   i915_driver_create          832-859   device info, runtime info, params
 *   i915_driver_early_probe     380-460   subplatform, locks, workqueues,
 *                                         root GT early, clients, GEM early
 *   intel_gt_probe_all          gt/intel_gt.c 823-870 (one tile: uncore
 *                                         early + MMIO map)
 *   i915_driver_mmio_probe      440-480   bridge, intel_uncore_init_mmio,
 *                                         intel_gt_init_mmio (engines)
 *   i915_driver_hw_probe        574-640   intel_gt_assign_ggtt, GGTT probe,
 *                                         GGTT init, memory regions
 *   i915_gem_init               i915_gem.c 1130-1200: i915_init_ggtt,
 *                                         intel_gt_init (gen2)
 *   i915_driver_register        intel_engines_driver_register (the uAPI
 *                                         engines and the legacy ring map)
 * Differences, all platform glue (f7-family-intel-gen2-gen3.md section 12):
 *  - The GGTT is ballooned to the window: the ranges outside it are
 *    reserved before init_ggtt (the role of intel_vgt_balloon for a GVT-g
 *    guest, i915_vgpu.c), and the vm's clear_range is clamped to the window
 *    (a guest's clears of ballooned entries are not its own: GVT-g drops
 *    them; init_ggtt's guard-page clear is one). Every other GTT write
 *    outside the window is refused by the MMIO gate (port.c).
 *  - i915_ggtt_enable_hw and intel_setup_mchbar are not called: PCI
 *    configuration writes are refused; the firmware's enabled GTT stays.
 *  - No interrupt is installed (intel_irq_install not called, GEN2_IER is
 *    never written: port.c refuses it). irq_mask starts all-masked as
 *    gen2_irq_reset leaves IMR; the breadcrumbs' user-interrupt unmask is
 *    harmless with IER clear, and IMR is put back at destroy. The upstream
 *    breadcrumb signalling an interrupt would trigger runs from the port's
 *    poll (ciuki_i915_poll_engines, every wait step and entry exit).
 *  - Gen3: stops before intel_gt_init. Its chipset flush is the IFP page,
 *    which the lease does not name (decision 5), so no gen3 request may
 *    start; the GGTT, regions and GEM objects are set up and torn down.
 *  - The engine's emit_bb_start is wrapped by the CiukiOS gen2 batch
 *    verifier (verifier.c, decision D5).
 * Teardown is i915_driver_remove/i915_driver_release (i915_driver.c
 * 1000-1025, 1140-1170) in the same subset, after the port proved the GT
 * idle; the GGTT cleanup puts the owner's window entries back before the
 * GMCH state is released. abandon frees the port's allocation arena
 * without running any of it (the lease is gone: no register, GTT or window
 * access). */
#include "port.h"
#include "gt/intel_gt.h"
#include "gt/intel_gt_pm.h"
#include "gt/intel_gt_requests.h"
#include "gt/intel_engine.h"
#include "gt/intel_engine_regs.h"
#include "gt/intel_ggtt_gmch.h"
#include "gt/intel_breadcrumbs.h"
#include "gt/intel_ring.h"
#include "gt/intel_engine_user.h"
#include "gt/intel_context.h"
#include "gem/i915_gem_context.h"
#include "gem/i915_gem_object.h"
#include "i915_active.h"
#include "i915_request.h"
#include "i915_scheduler.h"
#include "i915_vma.h"
#include "i915_vma_resource.h"
#include "gem/i915_gem_region.h"
#include "gem/i915_gem_internal.h"
#include "intel_memory_region.h"
#include "i915_drm_client.h"
#include "i915_gem.h"
#include "i915_irq.h"
#include "intel_pci_config.h"
#include "gt/intel_gt_regs.h"
#include "gt/gen2_engine_cs.h"
#include "gem/i915_gem_userptr.h"
#include <drm/drm_managed.h>
#include <drm/intel-gtt.h>

void ciuki_i915_drop_due(void);
bool ciuki_i915_due_pending(void);

/* ---- polled interrupt service --------------------------------------------- */
/* What i8xx_irq_handler/i915_irq_handler do on GT_RENDER_USER_INTERRUPT
 * (i915_irq.c, intel_engine_cs_irq): signal the engine's breadcrumbs. */
void ciuki_i915_poll_engines(void)
{
    struct i915_port *p = ciuki_i915_current;
    struct intel_engine_cs *engine;
    enum intel_engine_id id;
    if (!p || !p->i915 || !p->gt_init || p->abandoned) return;
    for_each_engine(engine, to_gt(p->i915), id)
        if (engine->breadcrumbs && READ_ONCE(engine->breadcrumbs->irq_armed)) intel_engine_signal_breadcrumbs(engine);
}

/* ---- the balloon: the GGTT outside the window ----------------------------- */
static void window_clear_range(struct i915_address_space *vm, u64 start, u64 length)
{
    struct i915_port *p = ciuki_i915_current;
    u64 first = (u64)p->cfg.gtt_first << PAGE_SHIFT, end = first + ((u64)p->cfg.gtt_count << PAGE_SHIFT);
    u64 s = max(start, first), e = min(start + length, end);
    if (s < e) p->clear_range(vm, s, e - s);
    if (s >= e || s != start || e != start + length) p->stats.dropped_clears++;
}
/* As i915_vgpu.c vgt_balloon_space/vgt_deballoon_space (Linux v6.1.100
 * 186-206 and 148-163): a ballooned range counts in ggtt->vm.reserved, so
 * DRM_IOCTL_I915_GEM_GET_APERTURE (i915_gem.c 92-112) reports the window as
 * the available aperture, the figure libdrm_intel and xf86-video-intel
 * size their working set from (round 3, lead decision 2). */
static int balloon(struct i915_port *p, struct i915_ggtt *ggtt)
{
    u64 first = (u64)p->cfg.gtt_first << PAGE_SHIFT, end = first + ((u64)p->cfg.gtt_count << PAGE_SHIFT);
    int err = 0;
    if (first) {
        p->balloon[0] = (struct drm_mm_node){ .start = 0, .size = first, .color = I915_COLOR_UNEVICTABLE };
        err = drm_mm_reserve_node(&ggtt->vm.mm, &p->balloon[0]);
        if (!err) ggtt->vm.reserved += p->balloon[0].size;
    }
    if (!err && end < ggtt->vm.total) {
        p->balloon[1] = (struct drm_mm_node){ .start = end, .size = ggtt->vm.total - end, .color = I915_COLOR_UNEVICTABLE };
        err = drm_mm_reserve_node(&ggtt->vm.mm, &p->balloon[1]);
        if (!err) ggtt->vm.reserved += p->balloon[1].size;
    }
    return err;
}
static void deballoon(struct i915_port *p)
{
    struct i915_ggtt *ggtt = p->i915 ? to_gt(p->i915)->ggtt : NULL;
    for (unsigned i = 0; i < 2; i++) if (drm_mm_node_allocated(&p->balloon[i])) {
        if (ggtt) ggtt->vm.reserved -= p->balloon[i].size;
        drm_mm_remove_node(&p->balloon[i]);
    }
}
/* The GGTT's cleanup (gmch_ggtt_remove): first every window entry goes
 * back to the value the owner leased it with, read back and published
 * through the still-live upstream intel_gmch_gtt_flush; then the GMCH
 * state is released. */
static void (*gmch_cleanup)(struct i915_address_space *);
static void window_cleanup(struct i915_address_space *vm)
{
    struct i915_port *p = ciuki_i915_current;
    deballoon(p);
    if (p->saved_pte && p->window_touched && !p->abandoned) {
        for (u32 i = 0; i < p->cfg.gtt_count; i++) p->io.pte_write(p->io.ctx, p->cfg.gtt_first + i, p->saved_pte[i]);
        for (u32 i = 0; i < p->cfg.gtt_count; i++)
            if (p->io.pte_read(p->io.ctx, p->cfg.gtt_first + i) != p->saved_pte[i]) ciuki_i915_fault("window_restore");
        intel_gmch_gtt_flush();
        p->window_touched = false;
    }
    gmch_cleanup(vm);
    p->gmch_probed = false;
}

/* ---- create ------------------------------------------------------------- */
static void set_bar(struct pci_dev *d, int bar, u32 start, u32 bytes)
{
    d->resource[bar].start = start; d->resource[bar].end = start + bytes - 1; d->resource[bar].flags = IORESOURCE_MEM;
}
/* Linux pci_dev of the leased functions: the GPU at 00:02.0 with its BARs
 * (gen2: GMADR BAR0, MMADR BAR1; gen3: MMADR BAR0, GMADR BAR2, GTTADR
 * BAR3 - intel-gtt.c I810_GMADR_BAR/I810_MMADR_BAR/I915_GMADR_BAR) and the
 * host bridge at 00:00.0. */
static void setup_pci(struct i915_port *p)
{
    struct pci_dev *g = &p->gpu, *b = &p->bridge;
    p->bus0.number = 0;
    g->vendor = PCI_VENDOR_ID_INTEL; g->device = p->cfg.pci_device; g->revision = p->cfg.revision;
    g->subsystem_vendor = p->cfg.subsystem_vendor; g->subsystem_device = p->cfg.subsystem_device;
    g->devfn = PCI_DEVFN(2, 0); g->bus = &p->bus0; g->class = PCI_CLASS_DISPLAY_VGA << 8;
    bool gen3 = p->cfg.gtt_bus != 0;
    set_bar(g, gen3 ? 0 : 1, p->cfg.mmio_bus, CIUKI_I915_MMIO_BYTES);
    set_bar(g, gen3 ? 2 : 0, p->cfg.aperture_bus, p->cfg.aperture_bytes);
    if (gen3) set_bar(g, 3, p->cfg.gtt_bus, p->cfg.aperture_bytes / 1024);
    b->vendor = PCI_VENDOR_ID_INTEL; b->device = p->cfg.bridge_device; b->devfn = PCI_DEVFN(0, 0); b->bus = &p->bus0;
    b->class = 0x060000;
}
static const struct pci_device_id *match(struct i915_port *p)
{
    const struct pci_device_id *id = p->pci_driver ? p->pci_driver->id_table : NULL;
    for (; id && id->vendor; id++)
        if (id->vendor == PCI_VENDOR_ID_INTEL && id->device == p->cfg.pci_device) return id;
    return NULL;
}
/* i915_module.c i915_init (init_funcs[], 20-60): the module's slab caches
 * and its PCI table, for the life of one port (i915_exit at destroy). The
 * nomodeset check, the PMU, the selftests and perf sysctls are not part of
 * the port. */
static const struct { int (*init)(void); void (*exit)(void); } module_funcs[] = {
    { i915_active_module_init, i915_active_module_exit },
    { i915_context_module_init, i915_context_module_exit },
    { i915_gem_context_module_init, i915_gem_context_module_exit },
    { i915_objects_module_init, i915_objects_module_exit },
    { i915_request_module_init, i915_request_module_exit },
    { i915_scheduler_module_init, i915_scheduler_module_exit },
    { i915_vma_module_init, i915_vma_module_exit },
    { i915_vma_resource_module_init, i915_vma_resource_module_exit },
    { i915_pci_register_driver, i915_pci_unregister_driver },
};
static unsigned modules_up;
static void module_exit_all(void)
{
    while (modules_up) module_funcs[--modules_up].exit();
}
static int probe(struct i915_port *p)
{
    int err = 0;
    for (modules_up = 0; modules_up < ARRAY_SIZE(module_funcs); modules_up++)
        if ((err = module_funcs[modules_up].init())) { module_exit_all(); return err; }
    p->id = match(p);
    if (!p->id) return -ENODEV;
    const struct intel_device_info *info = (const struct intel_device_info *)p->id->driver_data;
    if (info->__runtime.graphics.ip.ver < 2 || info->__runtime.graphics.ip.ver > 3) return -ENODEV;
    /* i915_driver_create */
    struct drm_i915_private *i915 = kzalloc(sizeof(*i915), GFP_KERNEL);
    if (!i915) return -ENOMEM;
    p->i915 = i915;
    i915->drm.dev = &p->gpu.dev;
    pci_set_drvdata(&p->gpu, i915);
    i915->params = i915_modparams;            /* i915_params_copy: no string parameter is set */
    memcpy(mkwrite_device_info(i915), info, sizeof(*info));
    memcpy(RUNTIME_INFO(i915), &INTEL_INFO(i915)->__runtime, sizeof(*RUNTIME_INFO(i915)));
    RUNTIME_INFO(i915)->device_id = p->cfg.pci_device;
    err = ciuki_i915_drm_init(p);
    if (err) return err;
    /* i915_driver_early_probe */
    intel_device_info_subplatform_init(i915);
    /* i915_driver_probe: disable_rpm_wakeref_asserts for the probe; the
     * leased device stays powered for the port's life, so they stay off. */
    disable_rpm_wakeref_asserts(&i915->runtime_pm);
    spin_lock_init(&i915->irq_lock);
    spin_lock_init(&i915->gpu_error.lock);
    mutex_init(&i915->sb_lock);
    i915->wq = alloc_ordered_workqueue("i915", 0);
    err = intel_root_gt_init_early(i915);
    if (err) return err;
    i915_drm_clients_init(&i915->clients, i915);
    i915_gem_init_early(i915);
    p->probed_early = true;
    /* intel_gt_probe_all (one tile) */
    struct intel_gt *gt = to_gt(i915);
    gt->name = "Primary GT";
    gt->info.engine_mask = RUNTIME_INFO(i915)->platform_engine_mask;
    intel_uncore_init_early(gt->uncore, gt);
    err = intel_uncore_setup_mmio(gt->uncore, pci_resource_start(&p->gpu, GRAPHICS_VER(i915) == 2 ? GEN2_GTTMMADR_BAR : GTTMMADR_BAR));
    if (err) return err;
    i915->gt[0] = gt;
    /* i915_driver_mmio_probe */
    i915->bridge_dev = &p->bridge;
    err = intel_uncore_init_mmio(gt->uncore);
    if (err) return err;
    err = drmm_add_action_or_reset(&i915->drm, intel_uncore_fini_mmio, gt->uncore);
    if (err) return err;
    err = intel_gt_init_mmio(gt);
    if (err) return err;
    p->probed_mmio = true;
    /* i915_driver_hw_probe */
    err = intel_gt_assign_ggtt(gt);
    if (err) return err;
    p->window_touched = true;                 /* intel_gmch_probe may write the scratch page */
    err = i915_ggtt_probe_hw(i915);
    if (err) return err;
    p->gmch_probed = p->ggtt_probed = true;
    struct i915_ggtt *ggtt = gt->ggtt;
    if (!ggtt->vm.total || !ggtt->mappable_end || ((u64)p->cfg.gtt_first + p->cfg.gtt_count) << PAGE_SHIFT > ggtt->mappable_end)
        return -ENODEV;
    p->clear_range = ggtt->vm.clear_range;
    ggtt->vm.clear_range = window_clear_range;
    gmch_cleanup = ggtt->vm.cleanup;
    ggtt->vm.cleanup = window_cleanup;
    err = i915_ggtt_init_hw(i915);
    if (err) return err;
    p->ggtt_init = true;
    err = balloon(p, ggtt);
    if (err) return err;
    err = intel_memory_regions_hw_probe(i915);
    if (err) return err;
    p->regions = true;
    p->stats.platform = intel_platform_name(INTEL_INFO(i915)->platform);
    p->stats.graphics_ver = GRAPHICS_VER(i915);
    p->stats.hws_physical = HWS_NEEDS_PHYSICAL(i915);
    /* i915_gem_init */
    err = i915_gem_init_userptr(i915);
    if (err) return err;
    err = i915_init_ggtt(i915);
    if (err) return err;
    p->gem_init = true;
    if (GRAPHICS_VER(i915) != 2) return 0;     /* gen3: no request until the IFP lease (decision 5) */
    i915->irq_mask = ~0u;                     /* gen2_irq_reset leaves IMR all masked */
    p->saved_imr = intel_uncore_read16(gt->uncore, GEN2_IMR);
    err = intel_gt_init(gt);
    if (err) return err;
    p->gt_init = true;
    /* i915_driver_register -> i915_gem_driver_register (i915_gem.c): the
     * uAPI engine list and legacy ring map EXECBUFFER2 selects from. */
    intel_engines_driver_register(i915);
    struct intel_engine_cs *engine = gt->engine[RCS0];
    if (!engine) return -ENODEV;
    p->stats.engine = true;
    p->stats.i830_cs_workaround = engine->emit_bb_start == i830_emit_bb_start;
    p->stats.ring_bytes = engine->legacy.ring ? engine->legacy.ring->size : 0;
    return ciuki_i915_verifier_install(engine);
}

/* ---- teardown ------------------------------------------------------------- */
/* i915_driver_remove + i915_driver_release, GEM/GT subset, in order. */
static void teardown(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    if (!i915) return;
    struct intel_gt *gt = to_gt(i915);
    if (p->gt_init) {
        ciuki_i915_verifier_fini(gt->engine[RCS0]);
        i915_gem_driver_remove(i915);        /* intel_gt_driver_remove: wedge on fini, suspend, rings stopped */
        i915_gem_driver_release(i915);       /* intel_gt_driver_release */
        p->gt_init = false;
    }
    if (p->probed_mmio && gt->engine[RCS0]) {
        /* What the owner leased back: HWS_PGA, the write mask and IMR. */
        intel_uncore_write(gt->uncore, HWS_PGA, p->cfg.hws_pga);
        if (GRAPHICS_VER(i915) >= 3) intel_uncore_write(gt->uncore, RING_HWSTAM(RENDER_RING_BASE), p->cfg.hwstam);
        else intel_uncore_write16(gt->uncore, RING_HWSTAM(RENDER_RING_BASE), (u16)p->cfg.hwstam);
        if (GRAPHICS_VER(i915) == 2 && p->stats.engine) intel_uncore_write16(gt->uncore, GEN2_IMR, p->saved_imr);
        if (intel_uncore_read(gt->uncore, HWS_PGA) != p->cfg.hws_pga) ciuki_i915_fault("hws_restore");
    }
    if (p->regions) { intel_memory_regions_driver_release(i915); p->regions = false; }
    if (p->ggtt_init) {
        i915_ggtt_driver_release(i915);      /* ggtt_cleanup_hw -> window_cleanup */
        i915_gem_drain_freed_objects(i915);
        i915_ggtt_driver_late_release(i915);
        p->ggtt_init = p->ggtt_probed = false;
    } else if (p->ggtt_probed) {
        window_cleanup(&gt->ggtt->vm);       /* probed, not initialised: only the GMCH state */
        p->ggtt_probed = false;
    }
    if (p->probed_early) {
        /* i915_driver_late_release */
        i915_gem_cleanup_early(i915);
        intel_gt_driver_late_release_all(i915);
        i915_drm_clients_fini(&i915->clients);
        p->probed_early = false;
    }
    ciuki_i915_rcu_quiesce();
    ciuki_i915_drop_due();
    ciuki_i915_drm_fini(p);
    if (p->i915) { kfree(p->i915); p->i915 = NULL; }
    module_exit_all();
}

/* The GT pins at create, each with i915_ggtt_pin, which retries an
 * -ENOSPC for ever ("Unlike i915_vma_pin, we don't take no for an
 * answer!", i915_vma.c 1580-1603): the 16 KiB ring, the status page, the
 * 256 KiB gen2 scratch (gt/intel_gt.c 650-656) and the verifier's 256 KiB
 * shadow pool, with the colour guard pages beside the balloons
 * (gt/intel_ggtt.c 94-98). Linux's GGTT is the whole aperture; a leased
 * window below this is refused here, before any upstream code runs (round
 * 3: pages no longer limit the window, decision 2). The same floor bounds
 * the page budget. */
#define CIUKI_I915_WINDOW_MIN 256u
int i915_port_create(const struct i915_port_io *io, const struct i915_port_config *cfg, struct i915_port **out)
{
    if (cfg && ((cfg->gtt_count && cfg->gtt_count < CIUKI_I915_WINDOW_MIN) || (cfg->ram_pages && cfg->ram_pages < CIUKI_I915_WINDOW_MIN)))
        return -ENOSPC;
    if (!io || !cfg || !out || !io->mmio_read || !io->mmio_write || !io->pci_read || !io->pte_read || !io->pte_write ||
        !io->wbinvd || !io->clflush || !io->now_ns || !io->relax || !io->alloc || !io->free || !io->valid ||
        !io->run_alloc || !io->run_free || !cfg->gtt_count || !cfg->ram_pages ||
        !cfg->mmio_bus || !cfg->aperture_bytes || !cfg->aperture_bus ||
        (u64)cfg->gtt_first + cfg->gtt_count > cfg->aperture_bytes / PAGE_SIZE) return -EINVAL;
    struct i915_port *p = io->alloc(io->ctx, sizeof(*p));
    if (!p) return -ENOMEM;
    memset(p, 0, sizeof(*p));
    p->io = *io; p->cfg = *cfg;
    INIT_LIST_HEAD(&p->drmm); INIT_LIST_HEAD(&p->files);
    ciuki_i915_arena_release(p);              /* initialises the arena */
    ciuki_i915_enter(p);
    int err = -ENOMEM;
    INIT_LIST_HEAD(&p->runs);
    p->saved_pte = kcalloc(cfg->gtt_count, sizeof(u32), GFP_KERNEL);
    if (!p->saved_pte) goto fail;
    for (u32 i = 0; i < cfg->gtt_count; i++) {
        p->saved_pte[i] = io->pte_read(io->ctx, cfg->gtt_first + i);
        /* The owner leases unused entries only (its own adoption rule). */
        if (p->saved_pte[i] & 1u) { err = -EBUSY; goto fail; }
    }
    p->stats.window_pages = cfg->gtt_count;
    p->stats.ram_pages = cfg->ram_pages;
    setup_pci(p);
    err = probe(p);
    if (err) goto fail;
    *out = p;
    ciuki_i915_leave();
    return 0;
fail:
    if (!err) err = -EIO;
    teardown(p);
    if (p->fault && err != -ENODEV && err != -EBUSY && err != -EINVAL) err = -EIO;
    if (p->window_touched) {
        /* The GGTT never reached its cleanup: put the window back here. */
        for (u32 i = 0; p->saved_pte && i < p->cfg.gtt_count; i++) p->io.pte_write(p->io.ctx, p->cfg.gtt_first + i, p->saved_pte[i]);
        p->io.wbinvd(p->io.ctx);
    }
    bool faulted = p->fault != NULL;
    p->in_poll = true;                        /* no due work while freeing */
    if (!faulted) ciuki_i915_runs_release(p, true);   /* the engine never ran on them */
    ciuki_i915_current = NULL;
    if (!faulted) { ciuki_i915_arena_release(p); io->free(io->ctx, p); }
    else if (io->log) io->log(io->ctx, "[i915] create failed with a fault: the lease is kept");
    return err;
}

/* ---- destroy, abandon, poll, stats -------------------------------------- */
/* The engine is proven idle at the last TAIL it was given: HEAD == TAIL and
 * neither moves over a second read (after a fault refused a TAIL, the
 * requests it carried never reached the hardware; the upstream wedge on
 * fini then cancels them, as gt/intel_ring_submission.c reset_cancel). */
static bool engine_stopped(struct i915_port *p)
{
    struct intel_engine_cs *engine = to_gt(p->i915)->engine[RCS0];
    u32 head = ENGINE_READ_FW(engine, RING_HEAD) & HEAD_ADDR, tail = ENGINE_READ_FW(engine, RING_TAIL) & TAIL_ADDR;
    udelay(1000);
    return head == tail && (ENGINE_READ_FW(engine, RING_HEAD) & HEAD_ADDR) == head &&
           (ENGINE_READ_FW(engine, RING_TAIL) & TAIL_ADDR) == tail;
}
int i915_port_destroy(struct i915_port *p)
{
    if (!p) return 0;
    ciuki_i915_enter(p);
    if (!p->io.valid(p->io.ctx)) { ciuki_i915_leave(); return -ENODEV; }   /* lease lost: i915_port_abandon */
    if (!list_empty(&p->files)) { ciuki_i915_leave(); return -EBUSY; }
    if (p->gt_init) {
        struct intel_gt *gt = to_gt(p->i915);
        bool idle = p->fault ? engine_stopped(p) : intel_gt_wait_for_idle(gt, (long)msecs_to_jiffies(100)) == 0;
        if (!idle) {
            if (p->io.log) p->io.log(p->io.ctx, "[i915] destroy refused: the engine is not idle; everything is kept");
            ciuki_i915_leave();
            return -EBUSY;
        }
    }
    teardown(p);
    bool clean = !p->fault;
    struct i915_port_io io = p->io;
    if (!list_empty(&p->runs) && io.log) {
        char line[96];
        snprintf(line, sizeof(line), "[i915] destroy: %u pages in %u runs left after the teardown\n", p->used_pages, p->stats.runs);
        io.log(io.ctx, line);
    }
    ciuki_i915_runs_release(p, true);         /* the engine is proven idle (or stopped after a fault) */
    kfree(p->saved_pte);
    p->saved_pte = NULL;
    p->log_leftovers = true;
    ciuki_i915_arena_release(p);              /* nothing is left after a clean teardown */
    if (p->arena_leftovers && io.log) {
        char line[96];
        snprintf(line, sizeof(line), "[i915] destroy: %u allocations left after the teardown\n", p->arena_leftovers);
        io.log(io.ctx, line);
    }
    ciuki_i915_current = NULL;
    io.free(io.ctx, p);
    return clean ? 0 : -EIO;
}
int i915_port_abandon(struct i915_port *p)
{
    if (!p) return 0;
    if (p->io.valid(p->io.ctx)) return -EBUSY;
    ciuki_i915_current = p;
    p->abandoned = true;
    ciuki_i915_drop_due();
    /* intel-gtt.c keeps its state in a static (intel_private): release it,
     * or the next port's intel_gmch_probe would reuse this one's.
     * intel_gmch_remove touches no register or GTT entry (it frees the
     * scratch page and drops the PCI references). */
    if (p->gmch_probed) intel_gmch_remove();
    /* The runs are not given back: the hardware may still use them; the
     * owner keeps them claimed (i915_port.h run_free). */
    ciuki_i915_runs_release(p, false);
    ciuki_i915_arena_release(p);              /* every allocation of the port; no upstream code runs */
    struct i915_port_io io = p->io;
    ciuki_i915_current = NULL;
    io.free(io.ctx, p);
    return 0;
}
int i915_port_poll(struct i915_port *p)
{
    if (!p) return -EINVAL;
    ciuki_i915_enter(p);
    int err = p->fault ? -EIO : 0;
    ciuki_i915_leave();
    return err;
}
void i915_port_stats(const struct i915_port *p, struct i915_port_stats *out)
{
    if (!p || !out) return;
    *out = p->stats;
    if (p->i915 && p->gt_init) {
        struct intel_engine_cs *engine = to_gt(p->i915)->engine[RCS0];
        if (engine && engine->legacy.timeline) out->seqno = engine->legacy.timeline->seqno;
    }
}
