/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 1: refusal stubs for the upstream functions the compiled
 * units reference only on paths gen2/gen3 never take (GRAPHICS_VER >= 5
 * emitters and interrupts, per-process GTT, gen7 render clear, forcewake),
 * or on paths CiukiOS does not admit (GPU reset and hang recovery, the
 * heartbeat, context destruction through the scheduler). Linux v6.1.100
 * source of each: gt/gen6_engine_cs.c, gt/gen6_ppgtt.c, gt/gen7_renderclear.c,
 * gt/intel_gt_irq.c, i915_mitigations.c, intel_uncore.c, gt/intel_context.c,
 * gt/intel_engine_cs.c, gt/intel_engine_heartbeat.c, gt/intel_reset.c,
 * i915_request.c, i915_active.c, i915_vma.c, gt/intel_gtt.c, shmem_utils.c.
 * Reaching one is a port fault (logged, no hardware access follows), never
 * a panic; the owner keeps the engine quarantined. */
#include "port.h"
#include "gt/intel_engine.h"
#include "gt/intel_context.h"
#include "gt/gen6_engine_cs.h"
#include "gt/gen6_ppgtt.h"
#include "gt/gen7_renderclear.h"
#include "gt/intel_gt_irq.h"
#include "gt/intel_reset.h"
#include "gt/intel_engine_heartbeat.h"
#include "i915_mitigations.h"
#include "i915_active.h"
#include "gt/shmem_utils.h"

static void excluded(const char *what)
{
    ciuki_i915_log("[i915] excluded path reached: %s\n", what);
    ciuki_i915_fault("excluded_path");
}
#define REFUSE_INT(name, ...) int name(__VA_ARGS__) { excluded(#name); return -ENODEV; }
#define REFUSE_VOID(name, ...) void name(__VA_ARGS__) { excluded(#name); }
#define REFUSE_PTR(type, name, ...) type name(__VA_ARGS__) { excluded(#name); return NULL; }

/* gen5+ emitters and interrupts (gt/gen6_engine_cs.c, intel_gt_irq.c) */
REFUSE_INT(gen6_emit_bb_start, struct i915_request *rq, u64 offset, u32 len, unsigned int flags)
REFUSE_INT(hsw_emit_bb_start, struct i915_request *rq, u64 offset, u32 len, unsigned int flags)
REFUSE_INT(gen6_emit_flush_rcs, struct i915_request *rq, u32 mode)
REFUSE_INT(gen6_emit_flush_vcs, struct i915_request *rq, u32 mode)
REFUSE_INT(gen6_emit_flush_xcs, struct i915_request *rq, u32 mode)
REFUSE_INT(gen7_emit_flush_rcs, struct i915_request *rq, u32 mode)
REFUSE_PTR(u32 *, gen6_emit_breadcrumb_rcs, struct i915_request *rq, u32 *cs)
REFUSE_PTR(u32 *, gen6_emit_breadcrumb_xcs, struct i915_request *rq, u32 *cs)
REFUSE_PTR(u32 *, gen7_emit_breadcrumb_rcs, struct i915_request *rq, u32 *cs)
REFUSE_PTR(u32 *, gen7_emit_breadcrumb_xcs, struct i915_request *rq, u32 *cs)
REFUSE_VOID(gen6_irq_enable, struct intel_engine_cs *engine)
REFUSE_VOID(gen6_irq_disable, struct intel_engine_cs *engine)
REFUSE_VOID(hsw_irq_enable_vecs, struct intel_engine_cs *engine)
REFUSE_VOID(hsw_irq_disable_vecs, struct intel_engine_cs *engine)
REFUSE_VOID(gen5_gt_enable_irq, struct intel_gt *gt, u32 mask)
REFUSE_VOID(gen5_gt_disable_irq, struct intel_gt *gt, u32 mask)
/* per-process GTT and the gen7 workarounds */
REFUSE_INT(gen6_ppgtt_pin, struct i915_ppgtt *base, struct i915_gem_ww_ctx *ww)
REFUSE_VOID(gen6_ppgtt_unpin, struct i915_ppgtt *base)
REFUSE_INT(gen7_setup_clear_gpr_bb, struct intel_engine_cs * const engine, struct i915_vma * const vma)
bool i915_mitigate_clear_residuals(void) { excluded("i915_mitigate_clear_residuals"); return false; }
REFUSE_VOID(intel_uncore_forcewake_get, struct intel_uncore *uncore, enum forcewake_domains domains)
REFUSE_VOID(intel_uncore_forcewake_put, struct intel_uncore *uncore, enum forcewake_domains domains)
struct drm_i915_gem_object *alloc_pt_dma(struct i915_address_space *vm, int sz) { excluded("alloc_pt_dma"); return ERR_PTR(-ENODEV); }
int shmem_read(struct file *file, loff_t off, void *dst, size_t len) { excluded("shmem_read"); return -ENODEV; }
/* contexts other than the port's pinned kernel context */
struct intel_context *intel_context_create(struct intel_engine_cs *engine) { excluded("intel_context_create"); return ERR_PTR(-ENODEV); }
REFUSE_VOID(intel_context_fini, struct intel_context *ce)
REFUSE_VOID(intel_context_free, struct intel_context *ce)
REFUSE_VOID(intel_context_enter_engine, struct intel_context *ce)
REFUSE_VOID(intel_context_exit_engine, struct intel_context *ce)
/* reset, hang recovery, heartbeat, engine release */
REFUSE_VOID(intel_engine_cleanup_common, struct intel_engine_cs *engine)
REFUSE_INT(intel_engine_pulse, struct intel_engine_cs *engine)
REFUSE_VOID(intel_engine_reset_pinned_contexts, struct intel_engine_cs *engine)
void intel_gt_handle_error(struct intel_gt *gt, intel_engine_mask_t engine_mask, unsigned long flags, const char *fmt, ...) { excluded("intel_gt_handle_error"); }
bool i915_request_active_engine(struct i915_request *rq, struct intel_engine_cs **active) { excluded("i915_request_active_engine"); return false; }
struct i915_request *i915_request_mark_eio(struct i915_request *rq) { excluded("i915_request_mark_eio"); return NULL; }
REFUSE_VOID(__i915_request_reset, struct i915_request *rq, bool guilty)
REFUSE_VOID(__i915_request_skip, struct i915_request *rq)
bool i915_request_set_error_once(struct i915_request *rq, int error) { excluded("i915_request_set_error_once"); return false; }
REFUSE_VOID(i915_request_notify_execute_cb_imm, struct i915_request *rq)
REFUSE_INT(__i915_active_wait, struct i915_active *ref, int state)
REFUSE_VOID(i915_vma_unpin_and_release, struct i915_vma **p_vma, unsigned int flags)
/* i915_driver.c: the Linux driver probe/remove/PM entry points that the
 * unchanged i915_pci.c table names. The port never registers the driver
 * with a bus; the seam matches the table and builds the engine itself. */
#include "i915_driver.h"
#include "display/intel_display.h"
#include "display/intel_cdclk.h"
const struct dev_pm_ops i915_pm_ops;
int i915_driver_probe(struct pci_dev *pdev, const struct pci_device_id *ent) { excluded("i915_driver_probe"); return -ENODEV; }
REFUSE_VOID(i915_driver_remove, struct drm_i915_private *i915)
REFUSE_VOID(i915_driver_shutdown, struct drm_i915_private *i915)
bool intel_modeset_probe_defer(struct pci_dev *pdev) { excluded("intel_modeset_probe_defer"); return false; }
u32 intel_read_rawclk(struct drm_i915_private *dev_priv) { excluded("intel_read_rawclk"); return 0; }
