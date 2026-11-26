/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: the upstream functions the compiled Linux v6.1.100 units
 * reference whose own units are not compiled (build.py), in three kinds:
 *
 *  ABSENT   the subsystem does not exist on gen2/gen3 or in CiukiOS, and the
 *           upstream function would return at once there (the condition is
 *           cited); the stub returns that same value. Not a fault.
 *  REFUSED  a uAPI feature CiukiOS does not offer (dma-buf export, syncobj,
 *           local memory): the stub fails the request with the
 *           error upstream returns when the feature is unavailable.
 *  EXCLUDED a path gen2/gen3 never takes (gen6+ emitters, per-process GTT,
 *           execlists, GuC): reaching one is a port fault (logged; no
 *           hardware write follows), never a panic.
 *
 * Linux v6.1.100 sources: gt/gen6_engine_cs.c, gt/gen6_ppgtt.c,
 * gt/gen7_renderclear.c, gt/intel_gt_irq.c, gt/intel_ppgtt.c,
 * gt/intel_execlists_submission.c, gt/uc/, gt/intel_rc6.c, gt/intel_rps.c,
 * gt/intel_sseu.c, gt/intel_gt_mcr.c, gt/intel_mocs.c, gt/intel_llc.c,
 * gt/intel_gt_clock_utils.c, gt/intel_hwconfig.c, gt/intel_gsc.c,
 * gt/intel_migrate.c, gt/intel_region_lmem.c, gt/intel_sa_media.c,
 * gt/intel_gt_sysfs.c, gt/intel_gt_debugfs.c, gem/i915_gem_shrinker.c,
 * gem/i915_gem_shmem.c (one helper, round 8), gem/i915_gem_dmabuf.c, gem/i915_gem_lmem.c,
 * gem/i915_gem_ttm.c, gem/i915_gem_pm.c, i915_ttm_buddy_manager.c,
 * i915_vgpu.c, i915_perf.c, i915_memcpy.c, i915_irq.c, intel_runtime_pm.c,
 * intel_pm.c, intel_wopcm.c, i915_mitigations.c, gt/shmem_utils.c,
 * gt/intel_renderstate.c's per-gen tables, display/ and drm_syncobj.c. */
#include "port.h"
#include "gt/intel_engine.h"
#include "gt/intel_context.h"
#include "gt/gen6_engine_cs.h"
#include "gt/gen6_ppgtt.h"
#include "gt/gen7_renderclear.h"
#include "gt/intel_gt_irq.h"
#include "gt/intel_gt.h"
#include "gt/intel_gt_mcr.h"
#include "gt/intel_gt_clock_utils.h"
#include "gt/intel_gt_debugfs.h"
#include "gt/intel_gt_sysfs.h"
#include "gt/intel_gsc.h"
#include "gt/intel_hwconfig.h"
#include "gt/intel_llc.h"
#include "gt/intel_migrate.h"
#include "gt/intel_mocs.h"
#include "gt/intel_rc6.h"
#include "gt/intel_rps.h"
#include "gt/intel_region_lmem.h"
#include "gt/intel_sa_media.h"
#include "gt/intel_sseu.h"
#include "gt/intel_execlists_submission.h"
#include "gt/intel_renderstate.h"
#include "gt/uc/intel_uc.h"
#include "gt/uc/intel_guc_submission.h"
#include "gt/shmem_utils.h"
#include "gem/i915_gem_shrinker.h"
#include "gem/i915_gem_userptr.h"
#include "gem/i915_gem_dmabuf.h"
#include "gem/i915_gem_lmem.h"
#include "gem/i915_gem_pm.h"
#include "gem/i915_gem_ttm.h"
#include "i915_ttm_buddy_manager.h"
#include "i915_mitigations.h"
#include "i915_memcpy.h"
#include "i915_perf.h"
#include "i915_vgpu.h"
#include "i915_irq.h"
#include "intel_pm.h"
#include "intel_wopcm.h"
#include "intel_runtime_pm.h"
#include "display/intel_display.h"
#include "display/intel_display_power.h"
#include "display/intel_frontbuffer.h"
#include "display/intel_overlay.h"
#include "display/intel_cdclk.h"
#include "i915_driver.h"
#include <drm/drm_syncobj.h>

static void excluded(const char *what)
{
    ciuki_i915_log("[i915] excluded path reached: %s\n", what);
    ciuki_i915_fault("excluded_path");
}
#define EXCLUDED_INT(name, ...) int name(__VA_ARGS__) { excluded(#name); return -ENODEV; }
#define EXCLUDED_VOID(name, ...) void name(__VA_ARGS__) { excluded(#name); }
#define EXCLUDED_PTR(type, name, ...) type name(__VA_ARGS__) { excluded(#name); return NULL; }
#define ABSENT_VOID(name, ...) void name(__VA_ARGS__) { }

/* ==== EXCLUDED: never taken on gen2/gen3 ================================= */
/* gen5+ emitters and interrupts (gt/gen6_engine_cs.c, gt/intel_gt_irq.c) */
EXCLUDED_INT(gen6_emit_bb_start, struct i915_request *rq, u64 offset, u32 len, unsigned int flags)
EXCLUDED_INT(hsw_emit_bb_start, struct i915_request *rq, u64 offset, u32 len, unsigned int flags)
EXCLUDED_INT(gen6_emit_flush_rcs, struct i915_request *rq, u32 mode)
EXCLUDED_INT(gen6_emit_flush_vcs, struct i915_request *rq, u32 mode)
EXCLUDED_INT(gen6_emit_flush_xcs, struct i915_request *rq, u32 mode)
EXCLUDED_INT(gen7_emit_flush_rcs, struct i915_request *rq, u32 mode)
EXCLUDED_PTR(u32 *, gen6_emit_breadcrumb_rcs, struct i915_request *rq, u32 *cs)
EXCLUDED_PTR(u32 *, gen6_emit_breadcrumb_xcs, struct i915_request *rq, u32 *cs)
EXCLUDED_PTR(u32 *, gen7_emit_breadcrumb_rcs, struct i915_request *rq, u32 *cs)
EXCLUDED_PTR(u32 *, gen7_emit_breadcrumb_xcs, struct i915_request *rq, u32 *cs)
EXCLUDED_VOID(gen6_irq_enable, struct intel_engine_cs *engine)
EXCLUDED_VOID(gen6_irq_disable, struct intel_engine_cs *engine)
EXCLUDED_VOID(hsw_irq_enable_vecs, struct intel_engine_cs *engine)
EXCLUDED_VOID(hsw_irq_disable_vecs, struct intel_engine_cs *engine)
EXCLUDED_VOID(gen5_gt_enable_irq, struct intel_gt *gt, u32 mask)
EXCLUDED_VOID(gen5_gt_disable_irq, struct intel_gt *gt, u32 mask)
/* per-process GTT (HAS_PPGTT is false on gen2/gen3: gt/intel_gtt.c,
 * gt/intel_ppgtt.c, gt/gen6_ppgtt.c) and the gen7 render clear */
EXCLUDED_INT(gen6_ppgtt_pin, struct i915_ppgtt *base, struct i915_gem_ww_ctx *ww)
EXCLUDED_VOID(gen6_ppgtt_unpin, struct i915_ppgtt *base)
EXCLUDED_INT(gen7_setup_clear_gpr_bb, struct intel_engine_cs * const engine, struct i915_vma * const vma)
bool i915_mitigate_clear_residuals(void) { excluded("i915_mitigate_clear_residuals"); return false; }
struct i915_ppgtt *i915_ppgtt_create(struct intel_gt *gt, unsigned long lmem_pt_obj_flags) { excluded("i915_ppgtt_create"); return ERR_PTR(-ENODEV); }
EXCLUDED_INT(i915_vm_alloc_pt_stash, struct i915_address_space *vm, struct i915_vm_pt_stash *stash, u64 size)
EXCLUDED_INT(i915_vm_map_pt_stash, struct i915_address_space *vm, struct i915_vm_pt_stash *stash)
ABSENT_VOID(i915_vm_free_pt_stash, struct i915_address_space *vm, struct i915_vm_pt_stash *stash)   /* empty stash: nothing to free */
EXCLUDED_VOID(ppgtt_bind_vma, struct i915_address_space *vm, struct i915_vm_pt_stash *stash, struct i915_vma_resource *vma_res, enum i915_cache_level cache_level, u32 flags)
EXCLUDED_VOID(ppgtt_unbind_vma, struct i915_address_space *vm, struct i915_vma_resource *vma_res)
/* intel_ppgtt.c i915_ppgtt_init_hw: gen2-5 have nothing to program (the
 * function returns 0 below gen6, 158-170). */
int i915_ppgtt_init_hw(struct intel_gt *gt) { return 0; }
/* execlists and GuC submission (gen8+) */
EXCLUDED_INT(intel_execlists_submission_setup, struct intel_engine_cs *engine)
EXCLUDED_VOID(intel_execlists_dump_active_requests, struct intel_engine_cs *engine, struct i915_request *hung_rq, struct drm_printer *m)
void intel_execlists_show_requests(struct intel_engine_cs *engine, struct drm_printer *m,
                                   void (*show_request)(struct drm_printer *m, const struct i915_request *rq, const char *prefix, int indent),
                                   unsigned int max) { excluded("intel_execlists_show_requests"); }
EXCLUDED_INT(intel_guc_submission_setup, struct intel_engine_cs *engine)
EXCLUDED_VOID(intel_guc_dump_active_requests, struct intel_engine_cs *engine, struct i915_request *hung_rq, struct drm_printer *m)
EXCLUDED_VOID(intel_guc_find_hung_context, struct intel_engine_cs *engine)
bool intel_guc_virtual_engine_has_heartbeat(const struct intel_engine_cs *ve) { excluded("intel_guc_virtual_engine_has_heartbeat"); return false; }
/* gt/uc/intel_guc.c intel_guc_wait_for_idle: 0 without GuC submission. */
int intel_guc_wait_for_idle(struct intel_guc *guc, long timeout) { return 0; }
ABSENT_VOID(intel_guc_busyness_park, struct intel_gt *gt)     /* only with GuC submission */
ABSENT_VOID(intel_guc_busyness_unpark, struct intel_gt *gt)
/* SSEU and multicast steering (gen8+/gen11+) */
EXCLUDED_INT(intel_context_reconfigure_sseu, struct intel_context *ce, const struct intel_sseu sseu)
u16 intel_slicemask_from_xehp_dssmask(intel_sseu_ss_mask_t dss_mask, int dss_per_slice) { excluded("intel_slicemask_from_xehp_dssmask"); return 0; }
u32 intel_sseu_get_hsw_subslices(const struct sseu_dev_info *sseu, u8 slice) { excluded("intel_sseu_get_hsw_subslices"); return 0; }
unsigned int intel_sseu_subslice_total(const struct sseu_dev_info *sseu) { return 0; }  /* no subslices before gen8 */
ABSENT_VOID(intel_sseu_dump, const struct sseu_dev_info *sseu, struct drm_printer *p)
ABSENT_VOID(intel_sseu_info_init, struct intel_gt *gt)        /* gen7+ only (intel_sseu.c 637-660) */
ABSENT_VOID(intel_gt_mcr_init, struct intel_gt *gt)           /* gen11+ steering */
u32 intel_gt_mcr_read(struct intel_gt *gt, i915_reg_t reg, int group, int instance) { excluded("intel_gt_mcr_read"); return 0; }
u32 intel_gt_mcr_read_any_fw(struct intel_gt *gt, i915_reg_t reg) { excluded("intel_gt_mcr_read_any_fw"); return 0; }
u32 intel_gt_mcr_read_any(struct intel_gt *gt, i915_reg_t reg) { excluded("intel_gt_mcr_read_any"); return 0; }   /* round 9: i915_gem_stolen.c gen12 lmem path */
EXCLUDED_VOID(intel_gt_mcr_get_ss_steering, struct intel_gt *gt, unsigned int dss, unsigned int *group, unsigned int *instance)
ABSENT_VOID(intel_gt_mcr_report_steering, struct drm_printer *p, struct intel_gt *gt, bool dump_table)
/* render state tables exist for gen6-gen9 only (intel_renderstate.c
 * render_state_get_rodata returns NULL below gen6: these are never read) */
const struct intel_renderstate_rodata gen6_null_state, gen7_null_state, gen8_null_state, gen9_null_state;
EXCLUDED_PTR(struct file *, shmem_create_from_object, struct drm_i915_gem_object *obj)
int shmem_read(struct file *file, loff_t off, void *dst, size_t len) { excluded("shmem_read"); return -ENODEV; }

/* ==== ABSENT on gen2/gen3: the upstream no-op ============================ */
/* uC (HAS_GT_UC false): intel_uc.c 123-136 installs uc_ops_off, whose only
 * op (__uc_check_hw, 418-432) returns 0 when the GuC is unsupported; the
 * empty table gives the same results through intel_uc.h's defaults. */
static const struct intel_uc_ops uc_ops_off;
void intel_uc_init_early(struct intel_uc *uc) { uc->ops = &uc_ops_off; }
ABSENT_VOID(intel_uc_init_mmio, struct intel_uc *uc)
ABSENT_VOID(intel_uc_init_late, struct intel_uc *uc)
ABSENT_VOID(intel_uc_driver_late_release, struct intel_uc *uc)
ABSENT_VOID(intel_uc_driver_remove, struct intel_uc *uc)
ABSENT_VOID(intel_uc_reset_prepare, struct intel_uc *uc)
ABSENT_VOID(intel_uc_reset, struct intel_uc *uc, intel_engine_mask_t stalled)
ABSENT_VOID(intel_uc_reset_finish, struct intel_uc *uc)
ABSENT_VOID(intel_uc_cancel_requests, struct intel_uc *uc)
ABSENT_VOID(intel_uc_suspend, struct intel_uc *uc)
ABSENT_VOID(intel_uc_runtime_suspend, struct intel_uc *uc)
int intel_uc_resume(struct intel_uc *uc) { return 0; }
int intel_uc_runtime_resume(struct intel_uc *uc) { return 0; }
int intel_huc_check_status(struct intel_huc *huc) { return -ENODEV; }   /* intel_huc.c: !HAS_GT_UC -> -ENODEV */
/* RC6 (HAS_RC6 false) and RPS (rps_init leaves it disabled below gen5) */
ABSENT_VOID(intel_rc6_init, struct intel_rc6 *rc6)
ABSENT_VOID(intel_rc6_sanitize, struct intel_rc6 *rc6)
ABSENT_VOID(intel_rc6_enable, struct intel_rc6 *rc6)
ABSENT_VOID(intel_rc6_park, struct intel_rc6 *rc6)
ABSENT_VOID(intel_rc6_unpark, struct intel_rc6 *rc6)
ABSENT_VOID(intel_rc6_fini, struct intel_rc6 *rc6)
ABSENT_VOID(intel_rps_init_early, struct intel_rps *rps)
ABSENT_VOID(intel_rps_init, struct intel_rps *rps)
ABSENT_VOID(intel_rps_sanitize, struct intel_rps *rps)
ABSENT_VOID(intel_rps_enable, struct intel_rps *rps)
ABSENT_VOID(intel_rps_park, struct intel_rps *rps)
ABSENT_VOID(intel_rps_unpark, struct intel_rps *rps)
ABSENT_VOID(intel_rps_boost, struct i915_request *rq)
ABSENT_VOID(intel_rps_dec_waiters, struct intel_rps *rps)
ABSENT_VOID(intel_rps_driver_register, struct intel_rps *rps)
ABSENT_VOID(intel_rps_driver_unregister, struct intel_rps *rps)
/* MOCS (gen9+), LLC (HAS_LLC false), GSC, migration (local memory), the
 * hardware config table (gen12+), local memory and media GT setup */
ABSENT_VOID(intel_set_mocs_index, struct intel_gt *gt)
ABSENT_VOID(intel_mocs_init, struct intel_gt *gt)
ABSENT_VOID(intel_llc_enable, struct intel_llc *llc)
ABSENT_VOID(intel_gsc_init, struct intel_gsc *gsc, struct drm_i915_private *dev_priv)
ABSENT_VOID(intel_gsc_fini, struct intel_gsc *gsc)
int intel_migrate_init(struct intel_migrate *m, struct intel_gt *gt) { return -ENODEV; }  /* no copy engine context: CPU copies */
ABSENT_VOID(intel_migrate_fini, struct intel_migrate *m)
int intel_gt_init_hwconfig(struct intel_gt *gt) { return 0; }   /* intel_hwconfig.c: !has_table -> 0 */
ABSENT_VOID(intel_gt_fini_hwconfig, struct intel_gt *gt)
struct intel_memory_region *intel_gt_setup_lmem(struct intel_gt *gt) { return ERR_PTR(-ENODEV); }
int intel_sa_mediagt_setup(struct intel_gt *gt, phys_addr_t phys_addr, u32 gsi_offset) { return -ENODEV; }
/* intel_gt_clock_utils.c: the CS timestamp clock (gen4_read_clock_frequency
 * needs the display rawclk). The port measures time with the owner's clock;
 * a zero frequency keeps the ns<->clock helpers at their "unknown" value. */
ABSENT_VOID(intel_gt_init_clock_frequency, struct intel_gt *gt)
ABSENT_VOID(intel_gt_sysfs_register, struct intel_gt *gt)
ABSENT_VOID(intel_gt_sysfs_unregister, struct intel_gt *gt)
ABSENT_VOID(intel_gt_debugfs_register, struct intel_gt *gt)
ABSENT_VOID(intel_wopcm_init, struct intel_wopcm *wopcm)       /* gen9+ */
/* vGPU (i915_vgpu.c): CiukiOS is not a GVT-g guest. The window lease is
 * applied as upstream ballooning would apply it, by probe.c's reservation
 * of the ranges outside the window (intel_vgt_balloon semantics). */
bool intel_vgpu_active(struct drm_i915_private *i915) { return false; }
bool intel_vgpu_has_huge_gtt(struct drm_i915_private *i915) { return false; }
int intel_vgt_balloon(struct i915_ggtt *ggtt) { return 0; }    /* !intel_vgpu_active -> 0 */
ABSENT_VOID(intel_vgt_deballoon, struct i915_ggtt *ggtt)
/* runtime PM (intel_runtime_pm.c): the device stays powered while leased;
 * every reference is granted (a nonzero wakeref, as upstream returns).
 * Round 8: the record's set-up and release as upstream's, for a device
 * without runtime PM (HAS_RUNTIME_PM is false on gen2/gen3) and without
 * CONFIG_DRM_I915_DEBUG_RUNTIME_PM (init/untrack are empty, 296-312):
 * intel_runtime_pm_init_early 646-660 and intel_runtime_pm_driver_release
 * 629-644 (the GTT fault handler's userfault wakeref, gem/i915_gem_mman.c
 * 416-418, needs its record). */
void intel_runtime_pm_init_early(struct intel_runtime_pm *rpm)
{
    struct drm_i915_private *i915 = container_of(rpm, struct drm_i915_private, runtime_pm);
    struct pci_dev *pdev = to_pci_dev(i915->drm.dev);
    rpm->kdev = &pdev->dev;
    rpm->available = HAS_RUNTIME_PM(i915);
    INIT_LIST_HEAD(&rpm->lmem_userfault_list);
    spin_lock_init(&rpm->lmem_userfault_lock);
    intel_wakeref_auto_init(&rpm->userfault_wakeref, rpm);
}
void intel_runtime_pm_driver_release(struct intel_runtime_pm *rpm)
{
    struct drm_i915_private *i915 = container_of(rpm, struct drm_i915_private, runtime_pm);
    int count = atomic_read(&rpm->wakeref_count);
    (void)i915;                                  /* drm_WARN's device (the layer's macro logs without it) */
    intel_wakeref_auto_fini(&rpm->userfault_wakeref);
    drm_WARN(&i915->drm, count, "i915 raw-wakerefs=%d wakelocks=%d on cleanup\n",
             intel_rpm_raw_wakeref_count(count), intel_rpm_wakelock_count(count));
}
intel_wakeref_t intel_runtime_pm_get(struct intel_runtime_pm *rpm) { return -1; }
intel_wakeref_t intel_runtime_pm_get_if_active(struct intel_runtime_pm *rpm) { return -1; }
intel_wakeref_t intel_runtime_pm_get_if_in_use(struct intel_runtime_pm *rpm) { return -1; }
ABSENT_VOID(intel_runtime_pm_put_unchecked, struct intel_runtime_pm *rpm)
/* interrupts: none armed (polled completion, port.c) */
ABSENT_VOID(intel_synchronize_irq, struct drm_i915_private *i915)
ABSENT_VOID(intel_synchronize_hardirq, struct drm_i915_private *i915)
ABSENT_VOID(intel_runtime_pm_enable_interrupts, struct drm_i915_private *dev_priv)
ABSENT_VOID(intel_runtime_pm_disable_interrupts, struct drm_i915_private *dev_priv)
/* shrinker (gem/i915_gem_shrinker.c): the leased window is all the port's
 * memory and nothing is swapped; no object is ever reclaimed under
 * pressure (an allocation that does not fit fails with -ENOSPC/-ENOMEM),
 * so no shrinker is registered and i915_gem_shrink frees nothing. The
 * shrink and purge lists themselves are kept exactly as upstream: the
 * compiled __i915_gem_object_set_pages (gem/i915_gem_pages.c 77-94) links
 * every shrinkable object (internal objects: i915_gem_internal.c) onto
 * them, and only the functions below (i915_gem_shrinker.c 475-588,
 * reproduced: bookkeeping only) take it off again before its pages and
 * memory go. Round 2 review: these were empty stand-ins, which left freed
 * objects linked on mm.shrink_list (dangling entries for the next
 * list_add_tail, and the drm_WARN_ON(shrink_count) of
 * i915_gem_cleanup_early at every destroy). */
ABSENT_VOID(i915_gem_driver_register__shrinker, struct drm_i915_private *i915)
ABSENT_VOID(i915_gem_driver_unregister__shrinker, struct drm_i915_private *i915)
ABSENT_VOID(i915_gem_shrinker_taints_mutex, struct drm_i915_private *i915, struct mutex *mutex)
unsigned long i915_gem_shrink(struct i915_gem_ww_ctx *ww, struct drm_i915_private *i915, unsigned long target,
                              unsigned long *nr_scanned, unsigned shrink) { return 0; }
void i915_gem_object_make_unshrinkable(struct drm_i915_gem_object *obj)
{
    struct drm_i915_private *i915 = to_i915(obj->base.dev);
    unsigned long flags;
    if (atomic_add_unless(&obj->mm.shrink_pin, 1, 0))
        return;
    spin_lock_irqsave(&i915->mm.obj_lock, flags);
    if (!atomic_fetch_inc(&obj->mm.shrink_pin) && !list_empty(&obj->mm.link)) {
        list_del_init(&obj->mm.link);
        i915->mm.shrink_count--;
        i915->mm.shrink_memory -= obj->base.size;
    }
    spin_unlock_irqrestore(&i915->mm.obj_lock, flags);
}
static void make_shrinkable(struct drm_i915_gem_object *obj, struct list_head *head)
{
    struct drm_i915_private *i915 = to_i915(obj->base.dev);
    unsigned long flags;
    if (!i915_gem_object_is_shrinkable(obj))
        return;
    if (atomic_add_unless(&obj->mm.shrink_pin, -1, 1))
        return;
    spin_lock_irqsave(&i915->mm.obj_lock, flags);
    GEM_BUG_ON(!kref_read(&obj->base.refcount));
    if (atomic_dec_and_test(&obj->mm.shrink_pin)) {
        GEM_BUG_ON(!list_empty(&obj->mm.link));
        list_add_tail(&obj->mm.link, head);
        i915->mm.shrink_count++;
        i915->mm.shrink_memory += obj->base.size;
    }
    spin_unlock_irqrestore(&i915->mm.obj_lock, flags);
}
void __i915_gem_object_make_shrinkable(struct drm_i915_gem_object *obj)
{
    make_shrinkable(obj, &to_i915(obj->base.dev)->mm.shrink_list);
}
void __i915_gem_object_make_purgeable(struct drm_i915_gem_object *obj)
{
    make_shrinkable(obj, &to_i915(obj->base.dev)->mm.purge_list);
}
void i915_gem_object_make_shrinkable(struct drm_i915_gem_object *obj)
{
    GEM_BUG_ON(!i915_gem_object_has_pages(obj));
    __i915_gem_object_make_shrinkable(obj);
}
void i915_gem_object_make_purgeable(struct drm_i915_gem_object *obj)
{
    GEM_BUG_ON(!i915_gem_object_has_pages(obj));
    __i915_gem_object_make_purgeable(obj);
}
ABSENT_VOID(i915_gem_suspend_late, struct drm_i915_private *i915)     /* no system suspend in the port */
/* I915_PARAM_PERF_REVISION: i915_perf.c i915_perf_ioctl_version (5 in
 * v6.1.100); the perf ioctls themselves are not in the port's table. */
int i915_perf_ioctl_version(void) { return 5; }
/* i915_memcpy.c: the SSE4.1 MOVNTDQA path is absent on the i686 baselines
 * (i915_has_memcpy_from_wc() false): callers fall back to memcpy. */
bool i915_memcpy_from_wc(void *dst, const void *src, unsigned long len) { return false; }
void i915_unaligned_memcpy_from_wc(void *dst, const void *src, unsigned long len) { memcpy(dst, src, len); }
/* display (P4, the mode provider): the port owns no plane, frontbuffer or
 * power domain yet; the GEM paths that consult them see "none". */
intel_wakeref_t intel_display_power_get(struct drm_i915_private *dev_priv, enum intel_display_power_domain domain) { return -1; }
ABSENT_VOID(__intel_display_power_put_async, struct drm_i915_private *i915, enum intel_display_power_domain domain, intel_wakeref_t wakeref)
ABSENT_VOID(__intel_fb_flush, struct intel_frontbuffer *front, enum fb_op_origin origin, unsigned int frontbuffer_bits)
ABSENT_VOID(__intel_fb_invalidate, struct intel_frontbuffer *front, enum fb_op_origin origin, unsigned int frontbuffer_bits)
ABSENT_VOID(intel_frontbuffer_put, struct intel_frontbuffer *front)
bool intel_has_pending_fb_unpin(struct drm_i915_private *dev_priv) { return false; }
bool intel_scanout_needs_vtd_wa(struct drm_i915_private *i915) { return false; }
ABSENT_VOID(intel_display_prepare_reset, struct drm_i915_private *dev_priv)
ABSENT_VOID(intel_display_finish_reset, struct drm_i915_private *dev_priv)
ABSENT_VOID(intel_overlay_reset, struct drm_i915_private *dev_priv)
u32 intel_plane_fb_max_stride(struct drm_i915_private *dev_priv, u32 pixel_format, u64 modifier) { return 0; }
unsigned int intel_rotation_info_size(const struct intel_rotation_info *rot_info) { excluded("intel_rotation_info_size"); return 0; }
unsigned int intel_remapped_info_size(const struct intel_remapped_info *rem_info) { excluded("intel_remapped_info_size"); return 0; }
/* intel_pm.c intel_init_clock_gating: on gen2/gen3 only display FIFO and
 * memory-arbitration bits (i830/i85x/gen3_init_clock_gating), which belong
 * to the display owner until the port provides modes (P4). */
ABSENT_VOID(intel_init_clock_gating, struct drm_i915_private *dev_priv)
/* display/intel_cdclk.c intel_read_rawclk returns 0 below display 3; on
 * display 3 it reads the CLKCFG MCHBAR mirror for the display. */
u32 intel_read_rawclk(struct drm_i915_private *dev_priv) { return 0; }
/* i915_driver.c: the Linux driver entry points the unchanged i915_pci.c
 * table names. The port never registers with a bus: probe.c runs the
 * probe sequence on the lease. */
const struct dev_pm_ops i915_pm_ops;
int i915_driver_probe(struct pci_dev *pdev, const struct pci_device_id *ent) { excluded("i915_driver_probe"); return -ENODEV; }
EXCLUDED_VOID(i915_driver_remove, struct drm_i915_private *i915)
EXCLUDED_VOID(i915_driver_shutdown, struct drm_i915_private *i915)
bool intel_modeset_probe_defer(struct pci_dev *pdev) { return false; }
/* i915_utils.c add_taint_for_CI: no CI taint in CiukiOS. */
ABSENT_VOID(add_taint_for_CI, struct drm_i915_private *i915, unsigned int taint)

/* ==== REFUSED: uAPI features CiukiOS does not offer ====================== */
/* dma-buf export (gpu-platform-complete.md 3: PRIME refused) */
struct dma_buf *i915_gem_prime_export(struct drm_gem_object *gem_obj, int flags) { return ERR_PTR(-EOPNOTSUPP); }
/* Round 8: USERPTR is compiled (gem/i915_gem_userptr.c); its put_pages
 * calls this helper of gem/i915_gem_shmem.c (not compiled: region.c is the
 * port's system region), its body as upstream's (v6.1.100 353-381). */
void __i915_gem_object_release_shmem(struct drm_i915_gem_object *obj, struct sg_table *pages, bool needs_clflush)
{
    struct drm_i915_private *i915 = to_i915(obj->base.dev);
    GEM_BUG_ON(obj->mm.madv == __I915_MADV_PURGED);
    if (obj->mm.madv == I915_MADV_DONTNEED)
        obj->mm.dirty = false;
    if (needs_clflush && (obj->read_domains & I915_GEM_DOMAIN_CPU) == 0 &&
        !(obj->cache_coherent & I915_BO_CACHE_COHERENT_FOR_READ))
        drm_clflush_sg(pages);
    __start_cpu_write(obj);
    if (!HAS_LLC(i915) && !IS_DGFX(i915))
        obj->cache_dirty = true;
}
/* local memory and TTM regions (discrete GPUs only) */
struct drm_i915_gem_object *i915_gem_object_create_lmem(struct drm_i915_private *i915, resource_size_t size, unsigned int flags) { return ERR_PTR(-ENODEV); }
struct drm_i915_gem_object *__i915_gem_object_create_lmem_with_ps(struct drm_i915_private *i915, resource_size_t size, resource_size_t page_size, unsigned int flags) { return ERR_PTR(-ENODEV); }
bool i915_gem_object_is_lmem(struct drm_i915_gem_object *obj) { return false; }
void __iomem *i915_gem_object_lmem_io_map(struct drm_i915_gem_object *obj, unsigned long n, unsigned long size) { excluded("i915_gem_object_lmem_io_map"); return NULL; }
struct intel_memory_region *i915_gem_ttm_system_setup(struct drm_i915_private *i915, u16 type, u16 instance) { return ERR_PTR(-ENODEV); }
void i915_ttm_buddy_man_avail(struct ttm_resource_manager *man, u64 *avail, u64 *avail_visible) { *avail = 0; *avail_visible = 0; }
int i915_ttm_buddy_man_reserve(struct ttm_resource_manager *man, u64 start, u64 size) { return -ENODEV; }
/* ttm_resource_manager_debug: the layer's (TTM, round 4). */
/* syncobj (drm_syncobj.c): no syncobj handle exists, so every lookup fails
 * as upstream's does for an unknown handle (execbuffer's fence arrays then
 * return -ENOENT). */
struct drm_syncobj *drm_syncobj_find(struct drm_file *file_private, u32 handle) { return NULL; }
int drm_syncobj_create(struct drm_syncobj **out_syncobj, uint32_t flags, struct dma_fence *fence) { return -EOPNOTSUPP; }
EXCLUDED_VOID(drm_syncobj_free, struct kref *kref)
EXCLUDED_VOID(drm_syncobj_replace_fence, struct drm_syncobj *syncobj, struct dma_fence *fence)
EXCLUDED_VOID(drm_syncobj_add_point, struct drm_syncobj *syncobj, struct dma_fence_chain *chain, struct dma_fence *fence, uint64_t point)
/* dma-fence-array/chain (drivers/dma-buf): the layer's units (round 4). */
/* drm_prime.c (the layer refuses PRIME, gpu-platform-complete.md 4.2): no
 * object is ever imported, so i915_gem_object.c's import_attach branch of
 * __i915_gem_free_object never reaches it. */
EXCLUDED_VOID(drm_prime_gem_destroy, struct drm_gem_object *obj, struct sg_table *sg)
