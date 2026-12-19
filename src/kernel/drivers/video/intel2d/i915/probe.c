/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: the probe and teardown of the Linux v6.1.100 i915 module on the
 * display owner's lease (platform glue; round 2, round 4 on the shared
 * Linux DRM layer).
 *
 * Linux reaches i915_driver_probe (i915_driver.c 868-960) through the PCI
 * core. CiukiOS has no Linux bus: the owner leases the device, the layer
 * binds the module (linuxdrm_bind runs device.c's probe glue) and this
 * file runs the same sequence, in the same order, calling the upstream
 * functions, minus the display (modes stay the owner's until the port is
 * the mode provider, port plan P4):
 *   i915_module.c i915_init     init_funcs[] (slab caches, PCI table)
 *   i915_driver_create          832-859   devm_drm_dev_alloc on the
 *                                         function, params, device info
 *   i915_driver_early_probe     380-460   subplatform, locks, workqueues,
 *                                         root GT early, clients, GEM early
 *   intel_gt_probe_all          gt/intel_gt.c 823-870 (one tile: uncore
 *                                         early + MMIO map)
 *   i915_driver_mmio_probe      440-480   bridge, intel_uncore_init_mmio,
 *                                         intel_gt_init_mmio (engines)
 *   i915_driver_hw_probe        574-640   i915_perf_init (612; fx-intelops
 *                                         round 2), intel_gt_assign_ggtt,
 *                                         GGTT probe, GGTT init, memory
 *                                         regions
 *   i915_gem_init               i915_gem.c 1130-1200: i915_init_ggtt,
 *                                         intel_gt_init
 *   intel_irq_install           the polled handler (request_irq on the
 *                                         owner's line 0: the layer's polled
 *                                         mode, gpu-platform-complete.md 4.7)
 *   i915_driver_register        intel_engines_driver_register; device.c
 *                                         then calls drm_dev_register
 * Differences, all platform glue (f7-family-intel-gen2-gen3.md sections 12
 * and 15):
 *  - The GGTT is ballooned to the window: the ranges outside it are
 *    reserved before init_ggtt (the role of intel_vgt_balloon for a GVT-g
 *    guest, i915_vgpu.c), and the vm's clear_range is clamped to the window
 *    (a guest's clears of ballooned entries are not its own: GVT-g drops
 *    them; init_ggtt's guard-page clear is one). Every other GTT write
 *    outside the window is refused by the MMIO gate (glue.c). Round 10
 *    (f7-family-intel-gen2-gen3.md 21.2): the scanout's entries are leased
 *    too; the initial plane object is pinned there at its fixed address
 *    before the balloon (Linux pins it in intel_modeset_init_nogem, before
 *    init_ggtt), the balloon leaves the lease and a colour guard page on
 *    each side free, the gate admits only the leased values there, and a
 *    clear of the lease writes those values back.
 *  - i915_ggtt_enable_hw and intel_setup_mchbar are not called on the
 *    window lease: PCI configuration writes are refused except the two gen3
 *    writes the lead admitted (glue.c); the firmware's enabled GTT stays.
 *    Round 11, with the display lent: i915_ggtt_enable_hw runs where
 *    upstream runs it (i915_driver_hw_probe 638; intel-gtt.c
 *    intel_gmch_enable_gtt: PGETBL_CTL rewritten with the value read at the
 *    probe, on gen2 I830_GMCH_ENABLED in the bridge's I830_GMCH_CTRL, which
 *    the gate admits and does not write when it is already set), as it does
 *    at the return from the firmware (display.c). intel_setup_mchbar stays
 *    uncalled: when the firmware left MCHBAR disabled upstream allocates
 *    bus space for it and writes the bridge's configuration (i915_driver.c
 *    177-214); here the mirror then reads as the firmware left it and
 *    i9xx_hrawclk's default applies (display/intel_cdclk.c).
 *  - Interrupts are polled: GEN2_IER is never written (glue.c refuses it);
 *    irq_mask starts all-masked as gen2_irq_reset leaves IMR; the
 *    breadcrumbs' user-interrupt unmask is harmless with IER clear, and IMR
 *    is put back at destroy. The handler (ciuki_i915_irq_handler) is what
 *    i8xx_irq_handler/i915_irq_handler run for GT_RENDER_USER_INTERRUPT,
 *    called by the layer at every wait step and linuxdrm_poll.
 *  - Gen3 (round 4, lead decisions 5 and 8): the chipset flush is the IFP
 *    page intel-gtt.c sets up (the firmware's I915_IFPADDR, or the page
 *    the platform reserved, cfg.ifp_bus); without one no gen3 request may
 *    start (the TAIL gate) and the probe stops before intel_gt_init.
 *  - The engine's emit_bb_start is wrapped by the CiukiOS batch verifier
 *    (verifier.c, decision D5).
 * Teardown is i915_driver_remove/i915_driver_release (i915_driver.c
 * 1000-1025, 1140-1170) in the same subset, after the port proved the GT
 * idle; the GGTT cleanup puts the owner's window entries back before the
 * GMCH state is released; then the function's devres (the driver core's
 * devres_release_all at unbind: devm_drm_dev_alloc's drm_dev_put frees
 * drm_i915_private after its managed actions) and the module exits. */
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
#include "gem/i915_gem_stolen.h"
#include "intel_memory_region.h"
#include "i915_drm_client.h"
#include "i915_gem.h"
#include "i915_irq.h"
#include "intel_pm.h"
#include "intel_pci_config.h"
#include "gt/intel_gt_regs.h"
#include "gt/gen2_engine_cs.h"
#include "gem/i915_gem_userptr.h"
#include "i915_driver.h"
#include "i915_perf.h"
#include <drm/drm_managed.h>
#include <drm/intel-gtt.h>

/* ---- polled interrupt service --------------------------------------------- */
/* What i8xx_irq_handler/i915_irq_handler do on GT_RENDER_USER_INTERRUPT
 * (i915_irq.c 3200-3420, intel_engine_cs_irq): signal the engine's
 * breadcrumbs. IIR is not read or acknowledged: no interrupt is delivered
 * (IER clear), and the breadcrumbs compare the seqno in the status page,
 * which is what the signalling needs. */
irqreturn_t ciuki_i915_irq_handler(int irq, void *arg)
{
    struct i915_port *p = ciuki_i915_current;
    struct intel_engine_cs *engine;
    enum intel_engine_id id;
    bool armed = false;
    (void)arg;
    if (!p || !p->i915 || p->abandoned) return IRQ_NONE;
    /* Round 11: while the firmware has the display the polled service
     * reads no register (upstream's handlers return at once then too:
     * intel_irqs_enabled is false after intel_runtime_pm_disable_interrupts,
     * i915_irq.c 4053, 4156). */
    if (p->firmware_turn) return IRQ_NONE;
    p->stats.irq_polls++;
    /* Round 11 (display.c header 2): the handler intel_irq_install
     * registered (i8xx_irq_handler/i915_irq_handler: IIR, PIPESTAT vblank
     * and underrun, hotplug, errors), then the breadcrumbs as before. */
    if (p->upstream_irq) {
        p->stats.irq_upstream++;
        if (p->upstream_irq(irq, p->upstream_irq_arg) == IRQ_HANDLED) armed = true;
    }
    if (!p->gt_init) return armed ? IRQ_HANDLED : IRQ_NONE;
    for_each_engine(engine, to_gt(p->i915), id)
        if (engine->breadcrumbs && READ_ONCE(engine->breadcrumbs->irq_armed)) {
            intel_engine_signal_breadcrumbs(engine);
            armed = true;
        }
    return armed ? IRQ_HANDLED : IRQ_NONE;
}

/* ---- the balloon: the GGTT outside the window ----------------------------- */
/* Round 10 (contract 21.2): a clear of the scanout lease puts the leased
 * values back. Linux clears an unbound plane object's entries only after
 * the display stopped scanning them (intel_modeset_driver_remove disables
 * the planes before the framebuffers go); here the owner's plane keeps
 * scanning them out, so they return to the values it leased (the same
 * stolen pages the bind wrote). */
static void lease_restore(struct i915_port *p, u32 first, u32 count)
{
    for (u32 i = 0; i < count; i++) {
        p->io.pte_write(p->io.ctx, first + i, p->saved_lease[first + i - p->lease_first]);
        p->stats.lease_restores++;
    }
}
static void window_clear_range(struct i915_address_space *vm, u64 start, u64 length)
{
    struct i915_port *p = ciuki_i915_current;
    u64 first = (u64)p->cfg.gtt_first << PAGE_SHIFT, end = first + ((u64)p->cfg.gtt_count << PAGE_SHIFT);
    u64 s = max(start, first), e = min(start + length, end);
    if (s < e) p->clear_range(vm, s, e - s);
    u64 lf = (u64)p->lease_first << PAGE_SHIFT, le = lf + ((u64)p->lease_count << PAGE_SHIFT);
    u64 ls = max(start, lf), lend = min(start + length, le);
    if (p->lease_count && ls < lend && !p->abandoned)
        lease_restore(p, (u32)(ls >> PAGE_SHIFT), (u32)((lend - ls) >> PAGE_SHIFT));
    /* A clear reaching beyond the window and the lease: the rest is the
     * owner's (dropped, as a GVT-g guest's clears of ballooned entries). */
    u64 kept = (s < e ? e - s : 0) + (p->lease_count && ls < lend ? lend - ls : 0);
    if (kept != length) p->stats.dropped_clears++;
}
/* As i915_vgpu.c vgt_balloon_space/vgt_deballoon_space (Linux v6.1.100
 * 186-206 and 148-163): a ballooned range counts in ggtt->vm.reserved, so
 * DRM_IOCTL_I915_GEM_GET_APERTURE (i915_gem.c 92-112) reports the window as
 * the available aperture, the figure libdrm_intel and xf86-video-intel
 * size their working set from (round 3, lead decision 2). It runs where
 * intel_vgt_balloon runs, in init_ggtt's place (round 10: after the
 * initial plane object was pinned, as Linux pins it in
 * intel_modeset_init_nogem before i915_gem_init). Round 10 (contract 21.2):
 * the GGTT outside the window and, when the initial plane object is pinned
 * at its fixed address, outside the scanout lease with one guard page on
 * each side: i915_ggtt_color_adjust (gt/intel_ggtt.c 36-53) keeps a page
 * between nodes of different colours, so a balloon (I915_COLOR_UNEVICTABLE)
 * cannot touch the plane object (I915_CACHE_NONE); the guard pages stay
 * holes no node fits in, their entries the owner's (their clears dropped). */
static int balloon_range(struct i915_port *p, struct i915_ggtt *ggtt, unsigned *slot, u64 start, u64 end)
{
    if (start >= end) return 0;
    if (*slot >= ARRAY_SIZE(p->balloon)) return -EINVAL;
    struct drm_mm_node *n = &p->balloon[(*slot)++];
    *n = (struct drm_mm_node){ .start = start, .size = end - start, .color = I915_COLOR_UNEVICTABLE };
    int err = drm_mm_reserve_node(&ggtt->vm.mm, n);
    if (!err) ggtt->vm.reserved += n->size;
    return err;
}
static int balloon(struct i915_port *p, struct i915_ggtt *ggtt)
{
    u64 total = ggtt->vm.total;
    struct keep_range { u64 s, e; } keep[2];
    unsigned n = 0, slot = 0;
    keep[n].s = (u64)p->cfg.gtt_first << PAGE_SHIFT;
    keep[n].e = keep[n].s + ((u64)p->cfg.gtt_count << PAGE_SHIFT);
    n++;
    if (p->front_vma) {
        u64 fs = p->front_vma->node.start, fe = fs + p->front_vma->node.size;
        keep[n].s = fs >= PAGE_SIZE ? fs - PAGE_SIZE : 0;
        keep[n].e = min(fe + PAGE_SIZE, total);
        n++;
    }
    if (n == 2 && keep[1].s < keep[0].s) { struct keep_range t = keep[0]; keep[0] = keep[1]; keep[1] = t; }
    if (n == 2 && keep[1].s <= keep[0].e) { keep[0].e = max(keep[0].e, keep[1].e); n = 1; }
    u64 at = 0;
    int err = 0;
    for (unsigned i = 0; i < n && !err; i++) {
        err = balloon_range(p, ggtt, &slot, at, keep[i].s);
        at = keep[i].e;
    }
    if (!err) err = balloon_range(p, ggtt, &slot, at, total);
    return err;
}
static void deballoon(struct i915_port *p)
{
    struct i915_ggtt *ggtt = p->i915 ? to_gt(p->i915)->ggtt : NULL;
    for (unsigned i = 0; i < ARRAY_SIZE(p->balloon); i++) if (drm_mm_node_allocated(&p->balloon[i])) {
        if (ggtt) ggtt->vm.reserved -= p->balloon[i].size;
        drm_mm_remove_node(&p->balloon[i]);
    }
}
/* Round 10: the lease's entries as the owner leased them, written and read
 * back (the GGTT cleanup and the teardown's last resort). */
static void lease_put_back(struct i915_port *p)
{
    if (!p->saved_lease || !p->lease_count || p->abandoned) return;
    for (u32 i = 0; i < p->lease_count; i++)
        if (p->io.pte_read(p->io.ctx, p->lease_first + i) != p->saved_lease[i]) {
            p->io.pte_write(p->io.ctx, p->lease_first + i, p->saved_lease[i]);
            p->stats.lease_restores++;
        }
    for (u32 i = 0; i < p->lease_count; i++)
        if (p->io.pte_read(p->io.ctx, p->lease_first + i) != p->saved_lease[i]) ciuki_i915_fault("lease_restore");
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
        lease_put_back(p);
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
static void setup_pci(struct i915_port *p, struct device *parent)
{
    struct pci_dev *g = &p->gpu, *b = &p->bridge;
    memset(g, 0, sizeof(*g));
    memset(b, 0, sizeof(*b));
    p->bus0.number = 0;
    /* The function's struct device as the PCI core initialises it, below
     * the layer's device of the owner's function (its devres runs at the
     * module's remove: teardown). */
    g->dev.init_name = "0000:00:02.0";
    g->dev.parent = parent;
    device_initialize(&g->dev);
    b->dev.init_name = "0000:00:00.0";
    device_initialize(&b->dev);
    g->vendor = PCI_VENDOR_ID_INTEL; g->device = p->cfg.pci_device; g->revision = p->cfg.revision;
    g->subsystem_vendor = p->cfg.subsystem_vendor; g->subsystem_device = p->cfg.subsystem_device;
    g->devfn = PCI_DEVFN(2, 0); g->bus = &p->bus0; g->class = PCI_CLASS_DISPLAY_VGA << 8;
    g->irq = p->cfg.display ? p->cfg.irq : 0;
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
 * nomodeset check, the PMU and the selftests are not part of the port.
 * fx-intelops round 2: the perf sysctls are (init_funcs 73-74, i915_perf.c
 * compiled); without CONFIG_SYSCTL register_sysctl answers NULL and the
 * unregister does nothing (include/linux/sysctl.h 287-294, the overlay). */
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
    { i915_perf_sysctl_register, i915_perf_sysctl_unregister },
};
static unsigned modules_up;
static void module_exit_all(void)
{
    while (modules_up) module_funcs[--modules_up].exit();
}
/* i915_gem_init's GT half (i915_gem.c 1161-1175) and the engine's
 * registration, as rounds 2-10 ran it. */
static int gt_bringup(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    struct intel_gt *gt = to_gt(i915);
    int err;
    /* Gen3 (decision 5): no request without a chipset flush page
     * (intel-gtt.c i9xx_setup_flush found or was given one: p->ifp_page). */
    if (GRAPHICS_VER(i915) == 3 && !p->ifp_page) {
        ciuki_i915_log("[i915] gen3 without a chipset flush page: GEM only, no engine\n");
        return 0;
    }
    if (ciuki_i915_has_display(p)) {
        /* i915_gem_init 1161: the display's and the GT's clock gating
         * (intel_pm.c i830/i85x/gen3_init_clock_gating). */
        intel_init_clock_gating(i915);
    } else {
        i915->irq_mask = ~0u;                 /* gen2_irq_reset/i9xx_irq_reset leave IMR all masked */
    }
    err = intel_gt_init(gt);
    if (err) return err;
    p->gt_init = true;
    if (!ciuki_i915_has_display(p)) {
        /* intel_irq_install: the polled handler (the owner's line is 0);
         * with the display, intel_irq_install itself ran above. */
        err = request_irq(0, ciuki_i915_irq_handler, IRQF_SHARED, DRIVER_NAME, i915);
        if (err) return err;
        p->irq = true;
    }
    /* i915_driver_register -> i915_gem_driver_register (i915_gem.c): the
     * uAPI engine list and legacy ring map EXECBUFFER2 selects from. */
    intel_engines_driver_register(i915);
    struct intel_engine_cs *engine = gt->engine[RCS0];
    if (!engine) return -ENODEV;
    p->stats.engine = true;
    p->stats.i830_cs_workaround = engine->emit_bb_start == i830_emit_bb_start;
    p->stats.ring_bytes = engine->legacy.ring ? engine->legacy.ring->size : 0;
    /* Round 10: where create_ring_vma and intel_gt_init_scratch put them. */
    p->stats.ring_stolen = engine->legacy.ring && i915_gem_object_is_stolen(engine->legacy.ring->vma->obj);
    p->stats.scratch_stolen = gt->scratch && i915_gem_object_is_stolen(gt->scratch->obj);
    return ciuki_i915_verifier_install(engine);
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
    /* i915_driver_create (i915_driver.c 832-859): the drm_device on the
     * function, freed by its devres (teardown). */
    struct drm_i915_private *i915 = devm_drm_dev_alloc(&p->gpu.dev, &ciuki_i915_drm_driver, struct drm_i915_private, drm);
    if (IS_ERR(i915)) return PTR_ERR(i915);
    p->i915 = i915;
    pci_set_drvdata(&p->gpu, i915);
    i915->params = i915_modparams;            /* i915_params_copy: no string parameter is set */
    memcpy(mkwrite_device_info(i915), info, sizeof(*info));
    memcpy(RUNTIME_INFO(i915), &INTEL_INFO(i915)->__runtime, sizeof(*RUNTIME_INFO(i915)));
    RUNTIME_INFO(i915)->device_id = p->cfg.pci_device;
    /* i915_driver_probe 883-885: "Disable nuclear pageflip by default on
     * pre-ILK". */
    if (!i915->params.nuclear_pageflip && DISPLAY_VER(i915) < 5)
        i915->drm.driver_features &= ~DRIVER_ATOMIC;
    if (!ciuki_i915_has_display(p)) {
        /* Round 11: the owner keeps the display: a device without display
         * as upstream defines one (HAS_DISPLAY: no pipe), with what
         * intel_device_info_runtime_init does for it (intel_device_info.c
         * 432-444); that function itself is not called here, it reads the
         * display's raw clock through registers the window lease does not
         * hold. The mode configuration's lists exist and stay empty
         * (intel_has_pending_fb_unpin walks the CRTCs from the fence code,
         * gt/intel_ggtt_fencing.c 354). */
        struct intel_runtime_info *runtime = RUNTIME_INFO(i915);
        runtime->pipe_mask = 0;
        i915->drm.driver_features &= ~(DRIVER_MODESET | DRIVER_ATOMIC);
        memset(&mkwrite_device_info(i915)->display, 0, sizeof(INTEL_INFO(i915)->display));
        runtime->cpu_transcoder_mask = 0;
        memset(runtime->num_sprites, 0, sizeof(runtime->num_sprites));
        memset(runtime->num_scalers, 0, sizeof(runtime->num_scalers));
        runtime->fbc_mask = 0;
        runtime->has_hdcp = false;
        runtime->has_dmc = false;
        runtime->has_dsc = false;
        err = drmm_mode_config_init(&i915->drm);
        if (err) return err;
    }
    /* i915_driver_early_probe */
    intel_device_info_subplatform_init(i915);
    /* i915_driver_probe: disable_rpm_wakeref_asserts for the probe; the
     * leased device stays powered for the port's life, so they stay off. */
    intel_pm_setup(i915);                     /* round 11: early probe 382 (the wakeref count starts at 0) */
    disable_rpm_wakeref_asserts(&i915->runtime_pm);
    /* Round 11: early probe 340 (the unclaimed-register check's record,
     * which the mode-setting code arms after a modeset). */
    intel_uncore_mmio_debug_init_early(i915);
    spin_lock_init(&i915->irq_lock);
    spin_lock_init(&i915->gpu_error.lock);
    mutex_init(&i915->sb_lock);
    ciuki_i915_display_early(p);              /* round 11: the display's locks (345-354) */
    /* Round 8: i915_driver_early_probe (i915_driver.c 359): the runtime-PM
     * record, whose userfault wakeref the GTT fault handler extends
     * (i915_gem_mman.c 416-418). */
    intel_runtime_pm_init_early(&i915->runtime_pm);
    p->rpm_init = true;
    /* i915_driver.c i915_workqueues_init (v6.1.100 120-150): the ordered
     * driver queue (the display's dp_wq is not created: no display). */
    i915->wq = alloc_ordered_workqueue("i915", 0);
    if (!i915->wq) return -ENOMEM;
    err = intel_root_gt_init_early(i915);
    if (err) return err;
    i915_drm_clients_init(&i915->clients, i915);
    i915_gem_init_early(i915);
    p->probed_early = true;
    /* Round 11: i915_driver_early_probe 383-397, software state only (the
     * power-domain records intel_display_power_get counts in, the interrupt
     * and hotplug records, the display and clock-gating function tables). */
    err = ciuki_i915_display_early_late(p);
    if (err) return err;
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
    /* Round 11: i915_driver_mmio_probe 462 (the raw clock of the display;
     * a device without display was set up above). */
    if (ciuki_i915_has_display(p)) intel_device_info_runtime_init(i915);
    err = intel_gt_init_mmio(gt);
    if (err) return err;
    p->probed_mmio = true;
    /* i915_driver_hw_probe */
    /* fx-intelops round 2: i915_driver_hw_probe 612. On gen2/gen3 no OA
     * operation is set (i915_perf.c 4419-4555): perf->i915 stays NULL and
     * the PERF ioctls answer -ENOTSUPP as upstream's on these chips. Its
     * i915_perf_fini (err_perf 699-700, i915_driver_hw_remove 712) is in
     * teardown. */
    i915_perf_init(i915);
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
    err = intel_memory_regions_hw_probe(i915);
    if (err) return err;
    p->regions = true;
    /* Round 11 (i915_driver_hw_probe 638-642), with the display lent. */
    if (ciuki_i915_has_display(p)) {
        err = i915_ggtt_enable_hw(i915);
        if (err) {
            drm_err(&i915->drm, "failed to enable GGTT\n");
            return err;
        }
        /* fx-intelops final round: i915_driver_hw_probe 674 (display.c). */
        ciuki_i915_display_opregion(p);
    }
    p->stats.stolen_usable_pages = drm_mm_initialized(&i915->mm.stolen) ? (u32)(i915->stolen_usable_size >> PAGE_SHIFT) : 0;
    /* Round 9 (P4): intel_modeset_init_nogem's initial plane takeover runs
     * before i915_gem_init (i915_driver.c i915_driver_probe), so the
     * firmware scanout is reserved in stolen before the rings and the
     * scratch take stolen pages (present.c); round 10: pinned at its fixed
     * GGTT address, before the balloon (init_ggtt's intel_vgt_balloon). */
    p->saved_imr = GRAPHICS_VER(i915) == 2 ? intel_uncore_read16(gt->uncore, GEN2_IMR)
                                           : intel_uncore_read(gt->uncore, GEN2_IMR);
    if (ciuki_i915_has_display(p)) {
        /* Round 11 (i915_driver_probe 916-926): intel_modeset_init_noirq,
         * intel_irq_install, intel_modeset_init_nogem, whose
         * intel_crtc_initial_plane_config is upstream's own takeover of
         * the firmware plane (display/intel_plane_initial.c), in place of
         * the round 9-10 stand-in built from cfg.scan_*. */
        err = ciuki_i915_display_noirq(p);
        if (err) return err;
        err = ciuki_i915_display_irq(p);
        if (err) return err;
        err = ciuki_i915_display_nogem(p);
        if (err) return err;
    } else {
        ciuki_i915_takeover(p);
    }
    err = balloon(p, ggtt);
    if (err) return err;
    p->stats.platform = intel_platform_name(INTEL_INFO(i915)->platform);
    p->stats.graphics_ver = GRAPHICS_VER(i915);
    p->stats.hws_physical = HWS_NEEDS_PHYSICAL(i915);
    /* i915_gem_init */
    err = i915_gem_init_userptr(i915);
    if (err) return err;
    err = i915_init_ggtt(i915);
    if (err) return err;
    p->gem_init = true;
    err = gt_bringup(p);
    if (err) return err;
    /* Round 11 (i915_driver_probe 932): intel_modeset_init, the initial
     * commit of the inherited state and hotplug. */
    if (ciuki_i915_has_display(p)) err = ciuki_i915_display_init(p);
    return err;
}

/* ---- teardown ------------------------------------------------------------- */
/* i915_driver_remove + i915_driver_release, GEM/GT subset, in order. */
static void teardown(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    if (!i915) return;
    struct intel_gt *gt = to_gt(i915);
    if (p->irq) { free_irq(0, i915); p->irq = false; }
    ciuki_i915_takeover_release(p);           /* round 9: before the GEM and region teardown */
    /* Round 11: i915_driver_remove 985-997 with the display:
     * intel_modeset_driver_remove, intel_irq_uninstall,
     * intel_modeset_driver_remove_noirq, i915_gem_driver_remove,
     * intel_modeset_driver_remove_nogem; then the release. */
    ciuki_i915_display_remove(p);
    /* Atomic disable queued cleanup on the distinct high-priority queue.
     * Drain it before GEM/regions and the drm_device can be released. */
    flush_workqueue(system_highpri_wq);
    ciuki_i915_display_remove_noirq(p);
    if (p->gt_init) {
        ciuki_i915_verifier_fini(gt->engine[RCS0]);
        i915_gem_driver_remove(i915);        /* intel_gt_driver_remove: wedge on fini, suspend, rings stopped */
    }
    ciuki_i915_display_remove_nogem(p);
    /* fx-intelops round 2: i915_driver_hw_remove 712 (and the probe's
     * out_cleanup_hw/err_perf): i915_perf_fini returns at once while
     * perf->i915 is NULL (before i915_perf_init, and always on gen2/gen3). */
    i915_perf_fini(i915);
    if (p->gt_init) {
        i915_gem_driver_release(i915);       /* intel_gt_driver_release */
        p->gt_init = false;
    }
    if (p->probed_mmio && gt->engine[RCS0]) {
        /* What the owner leased back: HWS_PGA, the write mask and IMR. */
        intel_uncore_write(gt->uncore, HWS_PGA, p->cfg.hws_pga);
        if (GRAPHICS_VER(i915) >= 3) intel_uncore_write(gt->uncore, RING_HWSTAM(RENDER_RING_BASE), p->cfg.hwstam);
        else intel_uncore_write16(gt->uncore, RING_HWSTAM(RENDER_RING_BASE), (u16)p->cfg.hwstam);
        if (GRAPHICS_VER(i915) == 2 && p->stats.engine) intel_uncore_write16(gt->uncore, GEN2_IMR, p->saved_imr);
        else if (p->stats.engine) intel_uncore_write(gt->uncore, GEN2_IMR, p->saved_imr);
        if (intel_uncore_read(gt->uncore, HWS_PGA) != p->cfg.hws_pga) ciuki_i915_fault("hws_restore");
    }
    if (p->regions) {
        /* Round 11: a probe that failed in i915_gem_init reaches here
         * without i915_gem_driver_release, whose
         * i915_gem_drain_freed_objects (i915_gem.c 1238) frees the objects
         * the display's removal put (the firmware plane's stolen object:
         * its release takes its region's lock). Upstream unwinds that
         * failure in the same order (i915_driver_probe 922-924 ->
         * out_cleanup_modeset2 944-948 -> out_cleanup_hw 954-958: the
         * regions released, then the drain); on Linux the deferred free
         * has run on its worker by then (i915_gem_free_object queues it on
         * i915->wq), here queued work runs at wait steps only, so the
         * objects are freed before their regions go. Nothing is pending
         * after a complete GEM release. */
        i915_gem_drain_freed_objects(i915);
        intel_memory_regions_driver_release(i915);
        p->regions = false;
    }
    if (p->ggtt_init) {
        i915_ggtt_driver_release(i915);      /* ggtt_cleanup_hw -> window_cleanup */
        i915_gem_drain_freed_objects(i915);
        i915_ggtt_driver_late_release(i915);
        p->ggtt_init = p->ggtt_probed = false;
    } else if (p->ggtt_probed) {
        window_cleanup(&gt->ggtt->vm);       /* probed, not initialised: only the GMCH state */
        p->ggtt_probed = false;
    }
    if (p->rpm_init) {
        /* i915_driver_release (i915_driver.c 1023-1025), after the GGTT's
         * release and before the late release: the runtime-PM record's
         * release (the userfault wakeref's timer stopped,
         * intel_wakeref_auto_fini). The port's wakerefs are not counted
         * (excluded.c: the device stays powered), so the probe's
         * disable_rpm_wakeref_asserts is undone first, as
         * i915_driver_remove does (1140). */
        enable_rpm_wakeref_asserts(&i915->runtime_pm);
        intel_runtime_pm_driver_release(&i915->runtime_pm);
        p->rpm_init = false;
    }
    if (i915->wq) {
        /* i915_driver.c i915_workqueues_cleanup (in i915_driver_late_release) */
        destroy_workqueue(i915->wq);
        i915->wq = NULL;
    }
    ciuki_i915_display_opregion_fini(p);      /* fx-intelops final round: an OpRegion a failed probe left */
    ciuki_i915_display_late_release(p);       /* round 11: intel_irq_fini, intel_power_domains_cleanup */
    if (p->probed_early) {
        /* i915_driver_late_release */
        i915_gem_cleanup_early(i915);
        intel_gt_driver_late_release_all(i915);
        i915_drm_clients_fini(&i915->clients);
        p->probed_early = false;
    }
}
/* The upstream teardown, then (when the GGTT never reached its cleanup)
 * the window entries put back, the function's devres (drm_i915_private
 * freed after its managed actions) and the module exits. */
void ciuki_i915_teardown(struct i915_port *p)
{
    teardown(p);
    if (p->window_touched && p->saved_pte && !p->abandoned) {
        for (u32 i = 0; i < p->cfg.gtt_count; i++) p->io.pte_write(p->io.ctx, p->cfg.gtt_first + i, p->saved_pte[i]);
        lease_put_back(p);
        p->io.wbinvd(p->io.ctx);
        p->window_touched = false;
    }
    lease_put_back(p);                        /* round 10: a no-op when the cleanup put them back */
    ciuki_i915_aperture_release_all(p);       /* round 10: owner views the vmas did not unmap */
    kfree(p->saved_lease);
    p->saved_lease = NULL;
    p->lease_count = 0;
    if (p->devres) {
        ldrm_devres_release_all(&p->gpu.dev);
        /* setup_pci's initialization references outlive DRM's managed
         * actions. Drop them before this static port can be reused. */
        put_device(&p->gpu.dev);
        put_device(&p->bridge.dev);
        p->devres = false;
    }
    pci_set_drvdata(&p->gpu, NULL);
    p->i915 = NULL;
    kfree(p->saved_pte);
    p->saved_pte = NULL;
    module_exit_all();
}
/* The probe glue's sequence (device.c i915_module_probe): the window
 * entries recorded (the owner leases unused entries only, its own adoption
 * rule; they go back at the GGTT cleanup), the function set up below the
 * layer's device, then the upstream probe. On an error the caller runs
 * ciuki_i915_teardown. */
/* Round 10 (contract 21.2): the scanout lease, the plane's page-rounded
 * rows from its GGTT offset (i915_port.h scan_*), with the values the owner
 * leased; none when the plane is not described, does not fit the GGTT,
 * meets the window, or an entry is not valid. */
static int lease_record(struct i915_port *p)
{
    const struct i915_port_config *c = &p->cfg;
    u64 bytes = (u64)c->scan_pitch * c->scan_height;
    u64 first = c->scan_gtt >> PAGE_SHIFT, end = ((u64)c->scan_gtt + bytes + PAGE_SIZE - 1) >> PAGE_SHIFT;
    u64 entries = (u64)c->aperture_bytes >> PAGE_SHIFT;
    p->lease_first = p->lease_count = 0;
    if (!bytes || end > entries || (first < (u64)c->gtt_first + c->gtt_count && end > c->gtt_first)) return 0;
    u32 *saved = kcalloc((size_t)(end - first), sizeof(u32), GFP_KERNEL);
    if (!saved) return -ENOMEM;
    for (u64 i = first; i < end; i++) {
        saved[i - first] = p->io.pte_read(p->io.ctx, (unsigned)i);
        if (!(saved[i - first] & 1u)) { kfree(saved); return 0; }
    }
    p->saved_lease = saved;
    p->lease_first = (u32)first;
    p->lease_count = (u32)(end - first);
    return 0;
}
int ciuki_i915_probe(struct i915_port *p, struct device *parent)
{
    p->saved_pte = kcalloc(p->cfg.gtt_count, sizeof(u32), GFP_KERNEL);
    if (!p->saved_pte) return -ENOMEM;
    for (u32 i = 0; i < p->cfg.gtt_count; i++) {
        p->saved_pte[i] = p->io.pte_read(p->io.ctx, p->cfg.gtt_first + i);
        /* Round 11: with the display the whole table is lent with the
         * firmware's entries (its 1:1 stolen map), which go back at the
         * hand-back like every other entry. */
        if ((p->saved_pte[i] & 1u) && !ciuki_i915_has_display(p)) return -EBUSY;
    }
    int lerr = ciuki_i915_has_display(p) ? 0 : lease_record(p);
    if (lerr) return lerr;
    setup_pci(p, parent);
    p->devres = true;
    /* A flush page intel-gtt configured for an earlier port stays the
     * module's (glue.c: intel_i9xx_setup_flush does not run again). */
    p->ifp_page = ciuki_i915_module_ifp_page();
    int err = probe(p);
    if (!err && p->fault) err = -EIO;
    return err;
}

/* ---- destroy ------------------------------------------------------------- */
/* The engine is proven idle at the last TAIL it was given: HEAD == TAIL and
 * neither moves over a second read (after a fault refused a TAIL, the
 * requests it carried never reached the hardware; the upstream wedge on
 * fini then cancels them, as gt/intel_ring_submission.c reset_cancel). */
bool ciuki_i915_engine_stopped(struct i915_port *p)
{
    struct intel_engine_cs *engine = to_gt(p->i915)->engine[RCS0];
    u32 head = ENGINE_READ_FW(engine, RING_HEAD) & HEAD_ADDR, tail = ENGINE_READ_FW(engine, RING_TAIL) & TAIL_ADDR;
    udelay(1000);
    return head == tail && (ENGINE_READ_FW(engine, RING_HEAD) & HEAD_ADDR) == head &&
           (ENGINE_READ_FW(engine, RING_TAIL) & TAIL_ADDR) == tail;
}
