/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 1: the submission seam of the Linux v6.1.100 i915 port.
 *
 * The hardware programming of this path is upstream code compiled unchanged
 * (build.py): the gen2 flush, the i830 CS-TLB batch copy and the gen3 batch
 * start and breadcrumb (gt/gen2_engine_cs.c), the ring (gt/intel_ring.c),
 * the engine set-up, resume, request preamble, submission and stop
 * (gt/intel_ring_submission.c), the GGTT callbacks (gt/intel_ggtt_gmch.c),
 * the GTT and chipset flush (drivers/char/agp/intel-gtt.c) and the device
 * tables (i915_pci.c, intel_device_info.c).
 *
 * This file stands, for round 1 only, for the upstream units that are not
 * ported yet (docs/design/f7-family-intel-gen2-gen3.md, "Port plan"): each
 * function names the Linux v6.1.100 function and lines it follows. It keeps
 * their order of operations and only the state the compiled units read.
 *   SEAM-OBJ  gem/i915_gem_internal.c, i915_gem_object.c, i915_gem_pages.c:
 *             internal objects whose pages are a run of the leased window;
 *   SEAM-VMA  i915_vma.c, gt/intel_ggtt.c: one GGTT VMA per object, placed
 *             at the window entry of its first page (identity), bound with
 *             the upstream ggtt->vm.insert_entries;
 *   SEAM-TL   gt/intel_timeline.c: the engine's timeline in the status page;
 *   SEAM-RQ   i915_request.c, i915_gem_execbuffer.c: request create, commit,
 *             submit, wait and retire for one synchronous client;
 *   SEAM-ENG  gt/intel_engine_cs.c, intel_gt.c, intel_uncore.c,
 *             i915_driver.c: device, GT, engine and register access set-up.
 * Round 2 replaces these with the upstream units (port plan, phase P2). */
#include "port.h"
#include "gt/gen2_engine_cs.h"
#include "gt/intel_engine.h"
#include "gt/intel_engine_regs.h"
#include "gt/intel_gt.h"
#include "gt/intel_gt_regs.h"
#include "gt/intel_ring.h"
#include "gt/intel_timeline.h"
#include "gt/intel_context.h"
#include "gt/intel_breadcrumbs_types.h"
#include "gt/intel_ggtt_gmch.h"
#include "gt/intel_gpu_commands.h"
#include "gem/i915_gem_internal.h"
#include "gem/i915_gem_object.h"
#include "i915_vma.h"
#include "i915_request.h"
#include "i915_scheduler_types.h"
#include <drm/intel-gtt.h>

/* SEAM-OBJ: an internal object and its window run. */
struct ciuki_obj {
    struct drm_i915_gem_object obj;          /* first: container_of from obj.base */
    struct list_head link;
    u32 first, count;                        /* window pages */
    struct sg_table st;
    struct i915_vma *vma;
    struct i915_vma_resource res;
    int map_pins;
};
static struct ciuki_obj *to_ciuki(struct drm_i915_gem_object *o) { return container_of(o, struct ciuki_obj, obj); }

/* SEAM-RQ: the execbuffer's reference on a request's batch object. */
struct ciuki_batch { struct list_head link; u32 seqno; struct drm_i915_gem_object *obj; };

static const struct drm_i915_gem_object_ops ciuki_internal_ops = { .name = "ciuki-internal" };

/* gem/i915_gem_internal.c i915_gem_object_create_internal (163-200) with the
 * pages of i915_gem_object_get_pages_internal (34-110): one contiguous chunk
 * of the window; i915_gem_object_init (gem/i915_gem_object.c 61-90). */
struct drm_i915_gem_object *i915_gem_object_create_internal(struct drm_i915_private *i915, phys_addr_t size)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !size || overflows_type(size, u32)) return ERR_PTR(-E2BIG);
    u32 count = (u32)(PAGE_ALIGN(size) >> PAGE_SHIFT);
    long first = ciuki_i915_window_alloc(count);
    if (first < 0) return ERR_PTR(-ENOSPC);
    struct ciuki_obj *c = kzalloc(sizeof(*c), GFP_KERNEL);
    if (!c || sg_alloc_table(&c->st, 1, GFP_KERNEL)) {
        kfree(c);
        ciuki_i915_window_free((u32)first, count);
        return ERR_PTR(-ENOMEM);
    }
    c->first = (u32)first; c->count = count;
    struct page *pg = &p->pages[first];
    sg_set_page(c->st.sgl, pg, count * PAGE_SIZE, 0);
    sg_dma_address(c->st.sgl) = page_to_phys(pg);
    sg_dma_len(c->st.sgl) = count * PAGE_SIZE;
    memset(pg->virtual, 0, (size_t)count * PAGE_SIZE);
    struct drm_i915_gem_object *obj = &c->obj;
    obj->base.size = (size_t)count * PAGE_SIZE;
    kref_init(&obj->base.refcount);
    obj->base.resv = &obj->base._resv;
    dma_resv_init(obj->base.resv);
    obj->ops = &ciuki_internal_ops;
    INIT_LIST_HEAD(&obj->vma.list);
    obj->mm.pages = &c->st;
    atomic_set(&obj->mm.pages_pin_count, 1);
    obj->read_domains = I915_GEM_DOMAIN_CPU;
    obj->write_domain = I915_GEM_DOMAIN_CPU;
    i915_gem_object_set_cache_coherency(obj, I915_CACHE_NONE);
    list_add_tail(&c->link, &p->objects);
    return obj;
}
/* Stolen memory stays the firmware's and the display owner's: the port never
 * adopts it (intel-ring-gtt-reservation.md); create_ring_vma then takes an
 * internal object, as upstream does when stolen allocation fails. */
struct drm_i915_gem_object *i915_gem_object_create_stolen(struct drm_i915_private *i915, resource_size_t size) { return ERR_PTR(-ENODEV); }
struct drm_i915_gem_object *i915_gem_object_create_lmem(struct drm_i915_private *i915, resource_size_t size, unsigned int flags) { return ERR_PTR(-ENODEV); }
struct drm_i915_gem_object *i915_gem_object_create_shmem(struct drm_i915_private *i915, resource_size_t size) { return ERR_PTR(-ENODEV); }
bool i915_gem_object_is_stolen(const struct drm_i915_gem_object *obj) { return false; }
bool i915_gem_object_is_lmem(struct drm_i915_gem_object *obj) { return false; }
/* i915_gem_object.c i915_gem_object_set_cache_coherency (107-125). */
void i915_gem_object_set_cache_coherency(struct drm_i915_gem_object *obj, unsigned int cache_level)
{
    obj->cache_level = cache_level;
    obj->cache_coherent = cache_level != I915_CACHE_NONE ? I915_BO_CACHE_COHERENT_FOR_READ | I915_BO_CACHE_COHERENT_FOR_WRITE : 0;
    obj->cache_dirty = false;
}
/* gem/i915_gem_pages.c i915_gem_object_pin_map (387-460). Upstream maps a
 * non-LLC object write-combined; CiukiOS keeps the owner's single write-back
 * view of the window (no second, differently cached alias of RAM) and makes
 * CPU stores visible before the GPU reads them: i915_request_submit below
 * publishes through the upstream intel_gmch_gtt_flush (WBINVD + HIC). */
void *i915_gem_object_pin_map(struct drm_i915_gem_object *obj, enum i915_map_type type)
{
    struct ciuki_obj *c = to_ciuki(obj);
    struct i915_port *p = ciuki_i915_current;
    c->map_pins++;
    return p->pages[c->first].virtual;
}
void *i915_gem_object_pin_map_unlocked(struct drm_i915_gem_object *obj, enum i915_map_type type) { return i915_gem_object_pin_map(obj, type); }
void __i915_gem_object_release_map(struct drm_i915_gem_object *obj) { struct ciuki_obj *c = to_ciuki(obj); if (c->map_pins) c->map_pins--; }
/* i915_gem_pages.c __i915_gem_object_flush_map (467-484): write back the
 * written range of a non-coherent map. */
void __i915_gem_object_flush_map(struct drm_i915_gem_object *obj, unsigned long offset, unsigned long size)
{
    struct ciuki_obj *c = to_ciuki(obj);
    struct i915_port *p = ciuki_i915_current;
    drm_clflush_virt_range((char *)p->pages[c->first].virtual + offset, size);
}
static void unbind(struct ciuki_obj *c);
/* drm_gem.c drm_gem_object_free (via i915_gem_free_object): the last
 * reference. The object is unbound and its window pages are returned. */
void drm_gem_object_free(struct kref *kref)
{
    struct drm_gem_object *base = container_of(kref, struct drm_gem_object, refcount);
    struct ciuki_obj *c = to_ciuki(container_of(base, struct drm_i915_gem_object, base));
    unbind(c);
    if (c->vma) kfree(c->vma);
    dma_resv_fini(&c->obj.base._resv);
    list_del(&c->link);
    ciuki_i915_window_free(c->first, c->count);
    sg_free_table(&c->st);
    kfree(c);
}

/* SEAM-VMA: i915_vma.c vma_create (40-180) for the GGTT. */
struct i915_vma *i915_vma_instance(struct drm_i915_gem_object *obj, struct i915_address_space *vm, const struct i915_gtt_view *view)
{
    struct ciuki_obj *c = to_ciuki(obj);
    if (c->vma) return c->vma;
    struct i915_vma *vma = kzalloc(sizeof(*vma), GFP_KERNEL);
    if (!vma) return ERR_PTR(-ENOMEM);
    vma->vm = vm; vma->ops = &vm->vma_ops; vma->obj = obj;
    vma->size = obj->base.size; vma->display_alignment = I915_GTT_MIN_ALIGNMENT;
    INIT_LIST_HEAD(&vma->closed_link);
    INIT_LIST_HEAD(&vma->obj_link);
    RB_CLEAR_NODE(&vma->obj_node);
    if (i915_is_ggtt(vm)) set_bit(I915_VMA_GGTT_BIT, __i915_vma_flags(vma));
    list_add(&vma->obj_link, &obj->vma.list);
    c->vma = vma;
    return vma;
}
/* gt/intel_ggtt.c intel_ggtt_bind_vma (473-495) and intel_ggtt_unbind_vma
 * (497-501), referenced by the unchanged intel_ggtt_gmch.c. */
void intel_ggtt_bind_vma(struct i915_address_space *vm, struct i915_vm_pt_stash *stash, struct i915_vma_resource *vma_res,
                         enum i915_cache_level cache_level, u32 flags)
{
    u32 pte_flags;
    if (vma_res->bound_flags & (~flags & I915_VMA_BIND_MASK)) return;
    vma_res->bound_flags |= flags;
    pte_flags = 0;
    if (vma_res->bi.readonly) pte_flags |= PTE_READ_ONLY;
    if (vma_res->bi.lmem) pte_flags |= PTE_LM;
    vm->insert_entries(vm, vma_res, cache_level, pte_flags);
    vma_res->page_sizes_gtt = I915_GTT_PAGE_SIZE;
}
void intel_ggtt_unbind_vma(struct i915_address_space *vm, struct i915_vma_resource *vma_res)
{
    vm->clear_range(vm, vma_res->start, vma_res->vma_size);
}
/* i915_vma.c i915_vma_pin_ww (1500-1600) for a GGTT VMA: the node is the
 * window entry of the object's first page; PIN_OFFSET_BIAS is honoured as
 * i915_gem_gtt_insert would (the window lies above the bias or the pin
 * fails); the bind is the upstream callback chain. */
int i915_vma_pin_ww(struct i915_vma *vma, struct i915_gem_ww_ctx *ww, u64 size, u64 alignment, u64 flags)
{
    struct i915_port *p = ciuki_i915_current;
    struct ciuki_obj *c = to_ciuki(vma->obj);
    u64 start = (u64)(p->cfg.gtt_first + c->first) << PAGE_SHIFT;
    if (p->fault) return -EIO;
    if ((flags & PIN_OFFSET_BIAS) && start < (flags & PIN_OFFSET_MASK)) return -ENOSPC;
    if ((flags & PIN_MAPPABLE) && start + vma->size > p->cfg.aperture_bytes) return -ENOSPC;
    if (alignment && !IS_ALIGNED(start, alignment)) return -ENOSPC;
    if (!drm_mm_node_allocated(&vma->node)) {
        vma->node.start = start; vma->node.size = vma->size;
        set_bit(DRM_MM_NODE_ALLOCATED_BIT, &vma->node.flags);
        c->res.bi.pages = &c->st;
        c->res.start = start; c->res.node_size = vma->size; c->res.vma_size = vma->size;
        c->res.vm = vma->vm;
        vma->resource = &c->res;
        vma->pages = &c->st;
        vma->vm->vma_ops.bind_vma(vma->vm, NULL, &c->res, vma->obj->cache_level, I915_VMA_GLOBAL_BIND);
        atomic_or(I915_VMA_GLOBAL_BIND, &vma->flags);
    }
    atomic_inc(&vma->flags);                  /* the pin count lives in the low bits */
    return p->fault ? -EIO : 0;
}
int i915_ggtt_pin(struct i915_vma *vma, struct i915_gem_ww_ctx *ww, u32 align, unsigned int flags)
{ return i915_vma_pin_ww(vma, ww, 0, align, flags | PIN_GLOBAL); }
static void unbind(struct ciuki_obj *c)
{
    struct i915_vma *vma = c->vma;
    if (!vma || !drm_mm_node_allocated(&vma->node)) return;
    if (!ciuki_i915_current->abandoned) vma->vm->vma_ops.unbind_vma(vma->vm, &c->res);
    clear_bit(DRM_MM_NODE_ALLOCATED_BIT, &vma->node.flags);
    atomic_and(~(I915_VMA_BIND_MASK | I915_VMA_PIN_MASK), &vma->flags);
}
struct i915_vma *i915_vma_make_unshrinkable(struct i915_vma *vma) { return vma; }
void i915_vma_make_purgeable(struct i915_vma *vma) { }
void __iomem *i915_vma_pin_iomap(struct i915_vma *vma) { return (void __iomem *)i915_gem_object_pin_map(vma->obj, I915_MAP_WC); }
void i915_vma_unpin_iomap(struct i915_vma *vma) { __i915_gem_object_release_map(vma->obj); }
/* i915_gem.c (ww transactions, 1290-1345): one owner, no contention, so
 * backoff is never needed; fini releases every object the context locked. */
void i915_gem_ww_ctx_init(struct i915_gem_ww_ctx *ww, bool intr)
{
    ww_acquire_init(&ww->ctx, &reservation_ww_class);
    INIT_LIST_HEAD(&ww->obj_list);
    ww->intr = intr;
    ww->contended = NULL;
}
static void ww_unlock_all(struct i915_gem_ww_ctx *ww)
{
    struct drm_i915_gem_object *obj;
    while ((obj = list_first_entry_or_null(&ww->obj_list, struct drm_i915_gem_object, obj_link))) {
        list_del(&obj->obj_link);
        i915_gem_object_unlock(obj);
        i915_gem_object_put(obj);
    }
}
void i915_gem_ww_ctx_fini(struct i915_gem_ww_ctx *ww) { ww_unlock_all(ww); ww_acquire_fini(&ww->ctx); }
int i915_gem_ww_ctx_backoff(struct i915_gem_ww_ctx *ww) { ww_unlock_all(ww); ww->contended = NULL; return 0; }

/* SEAM-TL: gt/intel_timeline.c __intel_timeline_create (61-110) over the
 * engine's status page, intel_timeline_pin (170-200), unpin and free. */
struct intel_timeline *intel_timeline_create_from_engine(struct intel_engine_cs *engine, unsigned int offset)
{
    struct intel_timeline *tl = kzalloc(sizeof(*tl), GFP_KERNEL);
    if (!tl) return ERR_PTR(-ENOMEM);
    kref_init(&tl->kref);
    atomic_set(&tl->pin_count, 0);
    tl->gt = engine->gt;
    tl->fence_context = dma_fence_context_alloc(1);
    mutex_init(&tl->mutex);
    INIT_LIST_HEAD(&tl->requests);
    tl->hwsp_ggtt = i915_vma_get(engine->status_page.vma);
    tl->hwsp_offset = offset;
    tl->hwsp_map = engine->status_page.addr;
    tl->hwsp_seqno = (void *)((char *)tl->hwsp_map + offset);
    list_add_tail(&tl->engine_link, &engine->status_page.timelines);
    return tl;
}
int intel_timeline_pin(struct intel_timeline *tl, struct i915_gem_ww_ctx *ww)
{
    if (atomic_add_unless(&tl->pin_count, 1, 0)) return 0;
    int err = i915_ggtt_pin(tl->hwsp_ggtt, ww, 0, PIN_HIGH);
    if (err) return err;
    tl->hwsp_offset = i915_ggtt_offset(tl->hwsp_ggtt) + offset_in_page(tl->hwsp_offset);
    atomic_inc(&tl->pin_count);
    return 0;
}
void intel_timeline_unpin(struct intel_timeline *tl) { atomic_dec_if_positive(&tl->pin_count); }
void intel_timeline_reset_seqno(const struct intel_timeline *tl)
{
    u32 *hwsp_seqno = (u32 *)tl->hwsp_seqno;
    WRITE_ONCE(*hwsp_seqno, tl->seqno);
    drm_clflush_virt_range(hwsp_seqno, 8); /* intel_timeline.c TIMELINE_SEQNO_BYTES */
}
void __intel_timeline_free(struct kref *kref)
{
    struct intel_timeline *tl = container_of(kref, struct intel_timeline, kref);
    list_del(&tl->engine_link);
    i915_vma_put(tl->hwsp_ggtt);
    kfree(tl);
}

/* SEAM-ENG: gt/intel_engine_cs.c intel_engine_set_hwsp_writemask (360-375). */
void intel_engine_set_hwsp_writemask(struct intel_engine_cs *engine, u32 mask)
{
    if (GRAPHICS_VER(engine->i915) < 6 && engine->class != RENDER_CLASS) return;
    if (GRAPHICS_VER(engine->i915) >= 3) ENGINE_WRITE(engine, RING_HWSTAM, mask);
    else ENGINE_WRITE16(engine, RING_HWSTAM, mask);
}
/* gt/intel_engine_cs.c __intel_engine_stop_cs/intel_engine_stop_cs
 * (1458-1520): gen2 has no STOP_RING (-ENODEV); gen3 sets it in MI_MODE
 * and waits for MODE_IDLE. */
int intel_engine_stop_cs(struct intel_engine_cs *engine)
{
    struct intel_uncore *uncore = engine->uncore;
    const i915_reg_t mode = RING_MI_MODE(engine->mmio_base);
    if (GRAPHICS_VER(engine->i915) < 3) return -ENODEV;
    intel_uncore_write_fw(uncore, mode, _MASKED_BIT_ENABLE(STOP_RING));
    if (__intel_wait_for_register_fw(uncore, mode, MODE_IDLE, MODE_IDLE, 1000, CONFIG_DRM_I915_STOP_TIMEOUT, NULL)) {
        if (!((ENGINE_READ_FW(engine, RING_HEAD) ^ ENGINE_READ_FW(engine, RING_TAIL)) & HEAD_ADDR)) return 0;
        return -ETIMEDOUT;
    }
    return 0;
}
/* intel_breadcrumbs.c intel_breadcrumbs_reset (459-475): nothing is armed
 * (no interrupt; completion is polled from the status page). */
void intel_breadcrumbs_reset(struct intel_breadcrumbs *b) { }
void intel_synchronize_hardirq(struct drm_i915_private *i915) { }
static void breadcrumbs_signal(struct irq_work *work) { }
/* intel_uncore.c __intel_wait_for_register_fw (2505-2550): a fast busy
 * wait, then a slow one, both bounded by the clock. */
int __intel_wait_for_register_fw(struct intel_uncore *uncore, i915_reg_t reg, u32 mask, u32 value,
                                 unsigned int fast_timeout_us, unsigned int slow_timeout_ms, u32 *out_value)
{
    u64 end = ciuki_i915_now_ns() + (u64)fast_timeout_us * NSEC_PER_USEC + (u64)slow_timeout_ms * NSEC_PER_MSEC;
    u32 reg_value;
    for (;;) {
        reg_value = intel_uncore_read_fw(uncore, reg);
        if ((reg_value & mask) == value) break;
        if (ciuki_i915_now_ns() >= end) { if (out_value) *out_value = reg_value; return -ETIMEDOUT; }
        ciuki_i915_udelay(2);
    }
    if (out_value) *out_value = reg_value;
    return 0;
}
/* intel_uncore.c gen2 register functions (ASSIGN_RAW_*_MMIO_VFUNCS(gen2)):
 * plain MMIO, no forcewake. */
static u8 gen2_read8(struct intel_uncore *u, i915_reg_t r, bool t) { return readb(u->regs + i915_mmio_reg_offset(r)); }
static u16 gen2_read16(struct intel_uncore *u, i915_reg_t r, bool t) { return readw(u->regs + i915_mmio_reg_offset(r)); }
static u32 gen2_read32(struct intel_uncore *u, i915_reg_t r, bool t) { return readl(u->regs + i915_mmio_reg_offset(r)); }
static u64 gen2_read64(struct intel_uncore *u, i915_reg_t r, bool t) { return readq(u->regs + i915_mmio_reg_offset(r)); }
static void gen2_write8(struct intel_uncore *u, i915_reg_t r, u8 v, bool t) { writeb(v, u->regs + i915_mmio_reg_offset(r)); }
static void gen2_write16(struct intel_uncore *u, i915_reg_t r, u16 v, bool t) { writew(v, u->regs + i915_mmio_reg_offset(r)); }
static void gen2_write32(struct intel_uncore *u, i915_reg_t r, u32 v, bool t) { writel(v, u->regs + i915_mmio_reg_offset(r)); }

/* SEAM-RQ: the i915_request.c life of one request on the legacy ring. */
static const char *fence_name(struct dma_fence *f) { return "i915"; }
static bool fence_signaled(struct dma_fence *f) { return __i915_request_is_complete(container_of(f, struct i915_request, fence)); }
static void fence_release(struct dma_fence *f) { kfree(container_of(f, struct i915_request, fence)); }
static const struct dma_fence_ops ciuki_fence_ops = {
    .get_driver_name = fence_name, .get_timeline_name = fence_name, .signaled = fence_signaled, .release = fence_release,
};
/* i915_request.c __i915_request_create (890-1015). */
static struct i915_request *request_create(struct intel_context *ce)
{
    struct intel_timeline *tl = ce->timeline;
    struct i915_request *rq = kzalloc(sizeof(*rq), GFP_KERNEL);
    if (!rq) return ERR_PTR(-ENOMEM);
    rq->context = ce; rq->engine = ce->engine; rq->ring = ce->ring;
    rq->execution_mask = ce->engine->mask; rq->i915 = ce->engine->i915;
    spin_lock_init(&rq->lock);
    u32 seqno = tl->seqno += 1 + tl->has_initial_breadcrumb;    /* intel_timeline_get_seqno */
    dma_fence_init(&rq->fence, &ciuki_fence_ops, &rq->lock, tl->fence_context, seqno);
    RCU_INIT_POINTER(rq->timeline, tl);
    rq->hwsp_seqno = tl->hwsp_seqno;
    INIT_LIST_HEAD(&rq->sched.link);
    init_llist_head(&rq->execute_cb);
    rq->reserved_space = 2 * rq->engine->emit_fini_breadcrumb_dw * sizeof(u32);
    rq->head = rq->ring->emit;
    int ret = rq->engine->request_alloc(rq);
    if (ret) {
        ce->ring->emit = rq->head;
        kfree(rq);
        return ERR_PTR(ret);
    }
    rq->infix = rq->ring->emit;
    list_add_tail_rcu(&rq->link, &tl->requests);
    return rq;
}
/* i915_request.c __i915_request_commit (1680-1705) and the queueing of
 * i915_request_add (1770-1830) for an engine without a scheduler. */
static void request_add(struct i915_request *rq)
{
    struct intel_engine_cs *engine = rq->engine;
    u32 *cs;
    rq->reserved_space = 0;
    rq->emitted_jiffies = jiffies;
    cs = intel_ring_begin(rq, engine->emit_fini_breadcrumb_dw);
    if (IS_ERR(cs)) { ciuki_i915_fault("commit_ring_space"); return; }
    rq->postfix = intel_ring_offset(rq, cs);
    engine->submit_request(rq);               /* upstream i9xx_submit_request */
}
/* i915_request.c __i915_request_submit (605-690), called by the unchanged
 * i9xx_submit_request before its RING_TAIL write. CiukiOS addition at the
 * end: publication of every CPU store (ring, batches, objects, GTT entries)
 * through the upstream intel_gmch_gtt_flush, and on gen2 the proof that the
 * chipset flush completed (I830_HIC bit 31 clear); without the proof the
 * port faults and the MMIO gate refuses the TAIL write that follows. */
bool __i915_request_submit(struct i915_request *request)
{
    struct intel_engine_cs *engine = request->engine;
    struct i915_port *p = ciuki_i915_current;
    engine->emit_fini_breadcrumb(request, request->ring->vaddr + request->postfix);
    engine->serial++;
    engine->add_active_request(request);
    clear_bit(I915_FENCE_FLAG_PQUEUE, &request->fence.flags);
    set_bit(I915_FENCE_FLAG_ACTIVE, &request->fence.flags);
    intel_gmch_gtt_flush();
    if (GRAPHICS_VER(engine->i915) == 2 && (intel_uncore_read(engine->uncore, _MMIO(0x70)) & (1u << 31)))
        ciuki_i915_fault("chipset_flush_unproven");
    p->stats.requests++;
    return true;
}
void i915_request_submit(struct i915_request *request) { __i915_request_submit(request); }
/* i915_request.c i915_request_retire (330-390): the ring space up to the
 * request's postfix is free again; the fence is signalled. */
static void request_retire(struct i915_request *rq)
{
    struct i915_port *p = ciuki_i915_current;
    rq->ring->head = rq->postfix;
    list_del(&rq->link);
    if (!list_empty(&rq->sched.link)) list_del_init(&rq->sched.link);
    dma_fence_signal(&rq->fence);
    p->stats.retired++;
    dma_fence_put(&rq->fence);
}
void i915_request_retire_upto(struct i915_request *rq)
{
    struct intel_timeline *tl = i915_request_timeline(rq);
    struct i915_request *tmp;
    do {
        tmp = list_first_entry(&tl->requests, typeof(*tmp), link);
        request_retire(tmp);
    } while (tmp != rq);
}
/* The status page is written by the GPU; the CPU line is written back and
 * invalidated before each read (the owner's model: no snoop is assumed). */
static bool request_done(struct i915_request *rq)
{
    drm_clflush_virt_range((void *)rq->hwsp_seqno, sizeof(u32));
    return i915_request_completed(rq);
}
/* i915_request.c i915_request_wait (2000-2110) without the interrupt: poll
 * the breadcrumb, one wait step at a time, up to the timeout (jiffies). */
long i915_request_wait(struct i915_request *rq, unsigned int flags, long timeout)
{
    struct i915_port *p = ciuki_i915_current;
    p->stats.waits++;
    while (!request_done(rq)) {
        if (p->fault || (p->io.valid && !p->io.valid(p->io.ctx))) return -EIO;
        if (!timeout) return -ETIME;
        timeout = schedule_timeout(timeout);
    }
    return timeout ? timeout : 1;
}

/* i915_utils.c i915_vtd_active (100-112): no IOMMU, not a guest. */
bool i915_vtd_active(struct drm_i915_private *i915) { return false; }

/* The device: i915_driver.c i915_driver_create (832-859) and
 * i915_driver_early_probe (340), the GT scratch of intel_gt.c (654-656),
 * the status page of intel_engine_cs.c init_status_page (720-790) and the
 * engine fields of intel_engine_setup (330-470). */
static const struct pci_device_id *match(struct i915_port *p)
{
    const struct pci_device_id *id = p->pci_driver ? p->pci_driver->id_table : NULL;
    for (; id && id->vendor; id++)
        if (id->vendor == PCI_VENDOR_ID_INTEL && id->device == p->cfg.pci_device) return id;
    return NULL;
}
static int create_device(struct i915_port *p)
{
    int err = i915_pci_register_driver();
    if (err) return err;
    const struct pci_device_id *ent = match(p);
    if (!ent) return -ENODEV;
    const struct intel_device_info *match_info = (const struct intel_device_info *)ent->driver_data;
    struct drm_i915_private *i915 = kzalloc(sizeof(*i915), GFP_KERNEL);
    if (!i915) return -ENOMEM;
    p->i915 = i915;
    i915->drm.dev = &p->gpu.dev;
    pci_set_drvdata(&p->gpu, i915);
    memcpy(mkwrite_device_info(i915), match_info, sizeof(*match_info));
    memcpy(RUNTIME_INFO(i915), &INTEL_INFO(i915)->__runtime, sizeof(*RUNTIME_INFO(i915)));
    RUNTIME_INFO(i915)->device_id = p->cfg.pci_device;
    intel_device_info_subplatform_init(i915);
    if (GRAPHICS_VER(i915) < 2 || GRAPHICS_VER(i915) > 3) return -ENODEV;
    i915->bridge_dev = &p->bridge;
    struct intel_uncore *uncore = &i915->uncore;
    uncore->i915 = i915;
    uncore->regs = ciuki_i915_map(p->cfg.mmio_bus, CIUKI_I915_MMIO_BYTES, CIUKI_MAP_REGS);
    uncore->funcs.mmio_readb = gen2_read8; uncore->funcs.mmio_readw = gen2_read16;
    uncore->funcs.mmio_readl = gen2_read32; uncore->funcs.mmio_readq = gen2_read64;
    uncore->funcs.mmio_writeb = gen2_write8; uncore->funcs.mmio_writew = gen2_write16;
    uncore->funcs.mmio_writel = gen2_write32;
    struct intel_gt *gt = to_gt(i915);
    gt->i915 = i915; gt->uncore = uncore; gt->info.id = 0;
    struct i915_ggtt *ggtt = kzalloc(sizeof(*ggtt), GFP_KERNEL);
    if (!ggtt) return -ENOMEM;
    gt->ggtt = ggtt;
    ggtt->vm.gt = gt; ggtt->vm.i915 = i915; ggtt->vm.is_ggtt = true;
    ggtt->pin_bias = I915_GTT_PAGE_SIZE;     /* intel_ggtt.c ggtt_probe_hw: no GuC WOPCM */
    kref_init(&ggtt->vm.ref);
    /* intel_gt.c kernel_vm (456-466): without full PPGTT the GT's VM is the
     * GGTT; vm_alias then yields &ggtt->alias->vm with no alias (NULL). */
    gt->vm = i915_vm_get(&ggtt->vm);
    p->window_touched = true;
    err = intel_ggtt_gmch_probe(ggtt);       /* upstream; intel_gmch_probe of intel-gtt.c */
    if (err) return err;
    p->gmch_probed = true;
    if (!ggtt->vm.total || !ggtt->mappable_end) return -ENODEV;
    p->stats.platform = intel_platform_name(INTEL_INFO(i915)->platform);
    p->stats.graphics_ver = GRAPHICS_VER(i915);
    p->stats.hws_physical = HWS_NEEDS_PHYSICAL(i915);
    return 0;
}
static int create_engine(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    struct intel_gt *gt = to_gt(i915);
    struct i915_ggtt *ggtt = gt->ggtt;
    /* intel_gt.c intel_gt_init_scratch: 256 KiB on gen2 (the i830 CS TLB
     * workaround copies batches there), 4 KiB otherwise; PIN_HIGH. */
    struct drm_i915_gem_object *obj = i915_gem_object_create_internal(i915, GRAPHICS_VER(i915) == 2 ? SZ_256K : SZ_4K);
    if (IS_ERR(obj)) return (int)PTR_ERR(obj);
    gt->scratch = i915_vma_instance(obj, &ggtt->vm, NULL);
    if (IS_ERR(gt->scratch)) return (int)PTR_ERR(gt->scratch);
    int err = i915_ggtt_pin(gt->scratch, NULL, 0, PIN_HIGH);
    if (err) return err;
    struct intel_engine_cs *engine = kzalloc(sizeof(*engine), GFP_KERNEL);
    struct i915_sched_engine *se = kzalloc(sizeof(*se), GFP_KERNEL);
    struct intel_breadcrumbs *b = kzalloc(sizeof(*b), GFP_KERNEL);
    if (!engine || !se || !b) { kfree(engine); kfree(se); kfree(b); return -ENOMEM; }
    p->engine = engine; p->breadcrumbs = b;
    engine->i915 = i915; engine->gt = gt; engine->uncore = gt->uncore;
    engine->id = RCS0; engine->legacy_idx = RCS0; engine->mask = BIT(RCS0);
    engine->class = RENDER_CLASS; engine->instance = 0;
    engine->mmio_base = RENDER_RING_BASE;
    strscpy(engine->name, "rcs0", sizeof(engine->name));
    engine->props.stop_timeout_ms = CONFIG_DRM_I915_STOP_TIMEOUT;
    INIT_LIST_HEAD(&se->requests);
    engine->sched_engine = se;
    kref_init(&b->ref);
    spin_lock_init(&b->irq_lock);
    init_irq_work(&b->irq_work, breadcrumbs_signal);
    engine->breadcrumbs = b;
    INIT_LIST_HEAD(&engine->status_page.timelines);
    gt->engine[RCS0] = engine; gt->engine_class[RENDER_CLASS][0] = engine;
    /* init_status_page: an internal page, snooped (LLC) caching, CPU map;
     * with HWS_NEEDS_PHYSICAL it is addressed physically (HWS_PGA). */
    obj = i915_gem_object_create_internal(i915, PAGE_SIZE);
    if (IS_ERR(obj)) return (int)PTR_ERR(obj);
    p->status = obj;
    i915_gem_object_set_cache_coherency(obj, I915_CACHE_LLC);
    engine->status_page.vma = i915_vma_instance(obj, &ggtt->vm, NULL);
    if (IS_ERR(engine->status_page.vma)) return (int)PTR_ERR(engine->status_page.vma);
    engine->status_page.addr = i915_gem_object_pin_map(obj, I915_MAP_WB);
    err = intel_ring_submission_setup(engine);  /* upstream: vfuncs, timeline, ring, pins */
    if (err) return err;
    p->ring_set_up = true;
    /* intel_engine_cs.c engine_init_common: the kernel context, pinned
     * (ring_context_alloc: the legacy ring and timeline). */
    struct intel_context *ce = kzalloc(sizeof(*ce), GFP_KERNEL);
    if (!ce) return -ENOMEM;
    kref_init(&ce->ref);
    ce->engine = engine; ce->ops = engine->cops; ce->vm = &ggtt->vm;
    ce->ring = engine->legacy.ring;
    ce->timeline = intel_timeline_get(engine->legacy.timeline);
    INIT_LIST_HEAD(&ce->signals);
    set_bit(CONTEXT_ALLOC_BIT, &ce->flags);
    atomic_set(&ce->pin_count, 1);
    engine->kernel_context = ce; p->ce = ce;
    /* intel_engine_cs.c measure_breadcrumb_dw (1210-1250): emit the final
     * breadcrumb into a scratch frame and count its dwords. */
    struct { struct intel_ring ring; struct i915_request rq; u32 cs[2048]; } *frame = kzalloc(sizeof(*frame), GFP_KERNEL);
    if (!frame) return -ENOMEM;
    frame->ring.vaddr = frame->cs; frame->ring.size = sizeof(frame->cs); frame->ring.wrap = BITS_PER_TYPE(frame->ring.size) - ilog2(frame->ring.size);
    frame->ring.effective_size = frame->ring.size;
    intel_ring_update_space(&frame->ring);
    frame->rq.i915 = i915; frame->rq.engine = engine; frame->rq.context = ce; frame->rq.ring = &frame->ring;
    RCU_INIT_POINTER(frame->rq.timeline, ce->timeline);
    frame->rq.hwsp_seqno = ce->timeline->hwsp_seqno;
    u32 *end = engine->emit_fini_breadcrumb(&frame->rq, frame->cs);
    engine->emit_fini_breadcrumb_dw = (unsigned int)(end - frame->cs);
    kfree(frame);
    engine->set_default_submission(engine);
    p->stats.i830_cs_workaround = engine->emit_bb_start == i830_emit_bb_start;
    err = engine->resume(engine);             /* upstream xcs_resume */
    if (err || p->fault) return err ? err : -EIO;
    p->engine_up = true;
    return 0;
}

/* Linux pci_dev of the leased functions: the GPU at 00:02.0 with its BARs
 * (gen2: GMADR BAR0, MMADR BAR1; gen3: MMADR BAR0, GMADR BAR2, GTTADR
 * BAR3 - intel-gtt.c I810_GMADR_BAR/I810_MMADR_BAR/I915_GMADR_BAR) and the
 * host bridge at 00:00.0. */
static void set_bar(struct pci_dev *d, int bar, u32 start, u32 bytes)
{
    d->resource[bar].start = start; d->resource[bar].end = start + bytes - 1; d->resource[bar].flags = IORESOURCE_MEM;
}
static int setup_pci(struct i915_port *p)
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
    return 0;
}

static void teardown(struct i915_port *p);
int i915_port_create(const struct i915_port_io *io, const struct i915_port_config *cfg, struct i915_port **out)
{
    if (!io || !cfg || !out || !io->mmio_read || !io->mmio_write || !io->pci_read || !io->pte_read || !io->pte_write ||
        !io->wbinvd || !io->clflush || !io->now_ns || !io->relax || !io->alloc || !io->free || !cfg->pages_cpu ||
        !cfg->pages_bus || (cfg->pages_bus & 4095u) || ((uintptr_t)cfg->pages_cpu & 4095u) || !cfg->gtt_count ||
        !cfg->mmio_bus || !cfg->aperture_bytes || !cfg->aperture_bus ||
        (u64)cfg->gtt_first + cfg->gtt_count > cfg->aperture_bytes / PAGE_SIZE ||
        (u64)cfg->pages_bus + (u64)cfg->gtt_count * PAGE_SIZE > 0x100000000ull) return -EINVAL;
    struct i915_port *p = io->alloc(io->ctx, sizeof(*p));
    if (!p) return -ENOMEM;
    memset(p, 0, sizeof(*p));
    p->io = *io; p->cfg = *cfg;
    INIT_LIST_HEAD(&p->objects); INIT_LIST_HEAD(&p->requests);
    ciuki_i915_enter(p);
    int err = -ENOMEM;
    p->pages = kcalloc(cfg->gtt_count, sizeof(*p->pages), GFP_KERNEL);
    p->used = kcalloc(BITS_TO_LONGS(cfg->gtt_count), sizeof(unsigned long), GFP_KERNEL);
    p->saved_pte = kcalloc(cfg->gtt_count, sizeof(u32), GFP_KERNEL);
    if (!p->pages || !p->used || !p->saved_pte) goto fail;
    for (u32 i = 0; i < cfg->gtt_count; i++) {
        p->pages[i].virtual = (char *)cfg->pages_cpu + (size_t)i * PAGE_SIZE;
        p->pages[i].dma = cfg->pages_bus + i * PAGE_SIZE;
        INIT_LIST_HEAD(&p->pages[i].lru);
        p->saved_pte[i] = io->pte_read(io->ctx, cfg->gtt_first + i);
        /* The owner leases unused entries only (its own adoption rule). */
        if (p->saved_pte[i] & 1u) { err = -EBUSY; goto fail; }
    }
    p->stats.window_pages = cfg->gtt_count;
    setup_pci(p);
    err = create_device(p);
    if (!err) err = create_engine(p);
    if (err) goto fail;
    p->stats.ring_bytes = p->engine->legacy.ring->size;
    *out = p;
    ciuki_i915_leave();
    return 0;
fail:
    if (!err) err = -EIO;
    teardown(p);
    if (p->fault && err != -ENODEV && err != -EBUSY && err != -EINVAL) err = -EIO;
    ciuki_i915_leave();
    if (!p->fault) io->free(io->ctx, p);
    else if (io->log) io->log(io->ctx, "[i915] create failed with a fault: the lease is kept");
    return err;
}

static struct i915_request *find(struct i915_port *p, u32 seqno)
{
    struct i915_request *rq;
    if (!p->ce) return NULL;
    list_for_each_entry(rq, &p->ce->timeline->requests, link) if ((u32)rq->fence.seqno == seqno) return rq;
    return NULL;
}
/* The execbuffer seam (gem/i915_gem_execbuffer.c eb_submit 2240-2290 for
 * one batch, no relocations): the batch object, the request, the batch
 * start, the commit. The batch object stays referenced by the request
 * until it retires (batch_res stands for the execbuffer's VMA reference). */
int i915_port_submit(struct i915_port *p, const uint32_t *batch, uint32_t dwords, const struct i915_port_reloc *relocs,
                     unsigned nrelocs, bool pinned, uint32_t *seqno)
{
    if (!p || !batch || !dwords || !seqno || dwords > SZ_256K / 4 || (nrelocs && !relocs)) return -EINVAL;
    for (unsigned i = 0; i < nrelocs; i++)    /* eb_relocate_entry: inside the object, dword aligned */
        if ((relocs[i].offset & 3) || relocs[i].offset > (dwords - 1) * 4u || relocs[i].delta >= dwords * 4u + PAGE_SIZE) return -EINVAL;
    if (p->stats.graphics_ver == 3) return -EOPNOTSUPP;  /* gen3: Gallium lane; its IFP chipset flush is not leased */
    ciuki_i915_enter(p);
    int err = -EIO;
    struct drm_i915_gem_object *obj = NULL;
    if (!p->engine_up || p->fault) goto out;
    obj = i915_gem_object_create_internal(p->i915, dwords * 4u);
    if (IS_ERR(obj)) { err = (int)PTR_ERR(obj); obj = NULL; goto out; }
    u32 *map = i915_gem_object_pin_map(obj, I915_MAP_WC);
    memcpy(map, batch, dwords * 4u);
    __i915_gem_object_release_map(obj);
    struct i915_vma *vma = i915_vma_instance(obj, &to_gt(p->i915)->ggtt->vm, NULL);
    if (IS_ERR(vma)) { err = (int)PTR_ERR(vma); goto out; }
    err = i915_ggtt_pin(vma, NULL, 0, PIN_USER);
    if (err) goto out;
    if (nrelocs) {                            /* relocate_entry: *addr = target_offset + delta */
        u32 *words = i915_gem_object_pin_map(obj, I915_MAP_WC);
        for (unsigned i = 0; i < nrelocs; i++) words[relocs[i].offset / 4] = i915_ggtt_offset(vma) + relocs[i].delta;
        __i915_gem_object_release_map(obj);
    }
    struct i915_request *rq = request_create(p->ce);
    if (IS_ERR(rq)) { err = (int)PTR_ERR(rq); goto out; }
    err = p->engine->emit_bb_start(rq, i915_ggtt_offset(vma), dwords * 4u, pinned ? I915_DISPATCH_PINNED : 0);
    struct ciuki_batch *bt = kzalloc(sizeof(*bt), GFP_KERNEL);
    if (bt) { bt->seqno = (u32)rq->fence.seqno; bt->obj = obj; list_add_tail(&bt->link, &p->requests); obj = NULL; }
    else ciuki_i915_fault("batch_reference");
    if (err) ciuki_i915_fault("emit_bb_start");
    request_add(rq);                          /* commit and submit even after an error, as upstream */
    *seqno = (u32)rq->fence.seqno;
    p->stats.seqno = *seqno;
    err = p->fault ? -EIO : err;
out:
    if (obj) i915_gem_object_put(obj);
    ciuki_i915_leave();
    return err;
}
static struct ciuki_batch *find_batch(struct i915_port *p, u32 seqno)
{
    struct ciuki_batch *bt;
    list_for_each_entry(bt, &p->requests, link) if (bt->seqno == seqno) return bt;
    return NULL;
}
int i915_port_batch_address(struct i915_port *p, uint32_t seqno, uint32_t *gpu_address)
{
    struct ciuki_batch *bt = p ? find_batch(p, seqno) : NULL;
    if (!bt || !gpu_address) return -ENOENT;
    *gpu_address = (p->cfg.gtt_first + to_ciuki(bt->obj)->first) << PAGE_SHIFT;
    return 0;
}
int i915_port_wait(struct i915_port *p, uint32_t seqno, uint64_t timeout_ns)
{
    if (!p) return -EINVAL;
    ciuki_i915_enter(p);
    int err = 0;
    struct i915_request *rq = find(p, seqno);
    if (!rq) goto out;                        /* already retired */
    long t = i915_request_wait(rq, 0, (long)nsecs_to_jiffies(timeout_ns));
    if (t < 0) { err = (int)t; goto out; }
    /* Retire up to it; drop each retired request's batch object. */
    struct intel_timeline *tl = p->ce->timeline;
    for (;;) {
        struct i915_request *first = list_first_entry(&tl->requests, struct i915_request, link);
        struct ciuki_batch *bt = find_batch(p, (u32)first->fence.seqno);
        bool last = first == rq;
        request_retire(first);
        if (bt) { list_del(&bt->link); i915_gem_object_put(bt->obj); kfree(bt); }
        if (last) break;
    }
    intel_ring_update_space(p->ce->ring);
out:
    ciuki_i915_leave();
    return err;
}

/* Destroy: every request retired, the ring stopped by the upstream
 * reset_prepare (intel_engine_stop_cs + stop_ring), the status page address
 * and write mask put back, every window entry put back as leased and
 * published, the GMCH state released (intel_gmch_remove). */
static struct ciuki_batch *find_batch(struct i915_port *p, u32 seqno);
/* After a fault, the requests the hardware never received (their TAIL
 * write was refused) are cancelled once the engine is proven idle at the
 * last TAIL it was given: HEAD == TAIL and the breadcrumb unchanged over a
 * second read (the role of gt/intel_ring_submission.c reset_cancel, which
 * marks them -EIO, without a reset). */
static bool cancel_unsubmitted(struct i915_port *p)
{
    struct intel_engine_cs *engine = p->engine;
    struct intel_timeline *tl = p->ce->timeline;
    u32 head = ENGINE_READ_FW(engine, RING_HEAD) & HEAD_ADDR, tail = ENGINE_READ_FW(engine, RING_TAIL) & TAIL_ADDR;
    u32 seen = READ_ONCE(*tl->hwsp_seqno);
    ciuki_i915_udelay(1000);
    if (head != tail || (ENGINE_READ_FW(engine, RING_HEAD) & HEAD_ADDR) != head ||
        (ENGINE_READ_FW(engine, RING_TAIL) & TAIL_ADDR) != tail || READ_ONCE(*tl->hwsp_seqno) != seen) return false;
    while (!list_empty(&tl->requests)) {
        struct i915_request *rq = list_first_entry(&tl->requests, struct i915_request, link);
        struct ciuki_batch *bt = find_batch(p, (u32)rq->fence.seqno);
        if (!__i915_request_is_complete(rq)) dma_fence_set_error(&rq->fence, -EIO);
        request_retire(rq);
        if (bt) { list_del(&bt->link); i915_gem_object_put(bt->obj); kfree(bt); }
    }
    return true;
}
static int quiesce(struct i915_port *p)
{
    struct intel_engine_cs *engine = p->engine;
    if (!engine || !p->ring_set_up) return 0;
    if (p->ce) {
        struct intel_timeline *tl = p->ce->timeline;
        if (!list_empty(&tl->requests)) {
            struct i915_request *last = list_last_entry(&tl->requests, struct i915_request, link);
            int e = i915_port_wait(p, (u32)last->fence.seqno, 100ull * NSEC_PER_MSEC);
            ciuki_i915_enter(p);
            if (e && !(p->fault && p->io.valid(p->io.ctx) && cancel_unsubmitted(p))) return -EBUSY;
        }
    }
    if (p->engine_up) {
        engine->reset.prepare(engine);
        if ((ENGINE_READ_FW(engine, RING_CTL) & RING_VALID) || (ENGINE_READ_FW(engine, RING_HEAD) & HEAD_ADDR) ||
            ENGINE_READ_FW(engine, RING_TAIL)) return -EIO;
    }
    /* The owner's values (i915_port_config): HWS_PGA and the write mask. */
    intel_uncore_write(engine->uncore, HWS_PGA, p->cfg.hws_pga);
    if (GRAPHICS_VER(p->i915) >= 3) ENGINE_WRITE(engine, RING_HWSTAM, p->cfg.hwstam);
    else ENGINE_WRITE16(engine, RING_HWSTAM, p->cfg.hwstam);
    if (intel_uncore_read(engine->uncore, HWS_PGA) != p->cfg.hws_pga) return -EIO;
    p->engine_up = false;
    return 0;
}
static void teardown(struct i915_port *p)
{
    struct drm_i915_gem_object *obj, *n;
    struct ciuki_batch *bt, *btn;
    list_for_each_entry_safe(bt, btn, &p->requests, link) { list_del(&bt->link); i915_gem_object_put(bt->obj); kfree(bt); }
    /* Requests still listed (only after an abandoned lease: destroy retires
     * or cancels every one first) are released without hardware access. */
    if (p->ce) {
        struct i915_request *rq, *rqn;
        list_for_each_entry_safe(rq, rqn, &p->ce->timeline->requests, link) {
            list_del(&rq->link);
            dma_fence_set_error(&rq->fence, -ENODEV);
            dma_fence_put(&rq->fence);
        }
    }
    if (p->ce) { intel_timeline_put(p->ce->timeline); kfree(p->ce); p->ce = NULL; }
    if (p->engine && p->ring_set_up) {
        intel_ring_unpin(p->engine->legacy.ring);
        intel_ring_put(p->engine->legacy.ring);
        intel_timeline_unpin(p->engine->legacy.timeline);
        intel_timeline_put(p->engine->legacy.timeline);
        p->ring_set_up = false;
    }
    if (p->status) { __i915_gem_object_release_map(p->status); }
    if (p->i915 && to_gt(p->i915)->scratch) { i915_vma_unpin(to_gt(p->i915)->scratch); }
    /* Every object still alive is unbound and freed (the last reference
     * belongs to the port: no client survives the destroy). */
    struct ciuki_obj *c, *cn;
    (void)obj; (void)n;
    list_for_each_entry_safe(c, cn, &p->objects, link) {
        unbind(c);
        if (c->vma) { kfree(c->vma); c->vma = NULL; }
        list_del(&c->link);
        ciuki_i915_window_free(c->first, c->count);
        sg_free_table(&c->st);
        kfree(c);
    }
    if (p->engine) { kfree(p->engine->sched_engine); kfree(p->engine); p->engine = NULL; }
    kfree(p->breadcrumbs); p->breadcrumbs = NULL;
    /* Put back every window entry as leased, read it back, publish (only
     * once the GTT may have been written: from the GMCH probe on). */
    if (p->saved_pte && p->window_touched) {
        for (u32 i = 0; i < p->cfg.gtt_count; i++) p->io.pte_write(p->io.ctx, p->cfg.gtt_first + i, p->saved_pte[i]);
        for (u32 i = 0; i < p->cfg.gtt_count; i++)
            if (p->io.pte_read(p->io.ctx, p->cfg.gtt_first + i) != p->saved_pte[i]) ciuki_i915_fault("window_restore");
        p->io.wbinvd(p->io.ctx);
        if (p->gmch_probed) intel_gmch_gtt_flush();
    }
    if (p->gmch_probed) { intel_gmch_remove(); p->gmch_probed = false; }
    if (p->i915) { kfree(to_gt(p->i915)->ggtt); kfree(p->i915); p->i915 = NULL; }
    if (p->pci_driver) i915_pci_unregister_driver();
    kfree(p->pages); kfree(p->used); kfree(p->saved_pte);
    p->pages = NULL; p->used = NULL; p->saved_pte = NULL;
}
/* -EBUSY: the engine is not proven idle; nothing was torn down (the owner
 * keeps the engine quarantined and may call again). Otherwise the port is
 * gone: 0, or -EIO when a fault happened during its life or the window's
 * restoration could not be proven (the owner keeps its pages and stays
 * quarantined until its own start proves the engine). */
int i915_port_destroy(struct i915_port *p)
{
    if (!p) return 0;
    ciuki_i915_enter(p);
    if (!p->io.valid(p->io.ctx)) { ciuki_i915_leave(); return -ENODEV; }   /* lease lost: i915_port_abandon */
    int err = quiesce(p);
    if (err) {
        if (p->io.log) p->io.log(p->io.ctx, "[i915] destroy refused: the engine is not idle; everything is kept");
        ciuki_i915_leave();
        return -EBUSY;
    }
    teardown(p);
    bool clean = !p->fault;
    struct i915_port_io io = p->io;
    ciuki_i915_leave();
    io.free(io.ctx, p);
    return clean ? 0 : -EIO;
}
/* The lease was revoked (io->valid false): the owner has taken the
 * hardware back by its own means; the port frees its software state and
 * touches neither registers nor GTT entries. */
int i915_port_abandon(struct i915_port *p)
{
    if (!p) return 0;
    if (p->io.valid(p->io.ctx)) return -EBUSY;
    ciuki_i915_enter(p);
    p->abandoned = true;                       /* no unbind writes; intel_gmch_remove touches no hardware */
    u32 *saved = p->saved_pte;
    p->saved_pte = NULL;                       /* no window restoration */
    teardown(p);
    kfree(saved);
    struct i915_port_io io = p->io;
    ciuki_i915_leave();
    io.free(io.ctx, p);
    return 0;
}
void i915_port_stats(const struct i915_port *p, struct i915_port_stats *out)
{
    if (!p || !out) return;
    *out = p->stats;
}
