/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1 host harness, Linux side. Compiled with the port's Linux
 * service headers (src/kernel/drivers/video/radeon_kms/include) and linked
 * with the other unchanged Linux v6.1.100 radeon units, port.c, params.c
 * and excluded.c.
 *
 * 1. r300.c and r420.c are included unchanged, so their static
 *    r300_startup/r420_startup run exactly as upstream (the R100/R200 DRI1
 *    port includes radeon_state.c the same way).
 * 2. rk_init repeats radeon_device_init (radeon_device.c 1290-1420) and
 *    r300_init (r300.c 1502-1589) / r420_init (r420.c 377-460) in their
 *    upstream order, calling the upstream functions. It leaves out only the
 *    steps that are not admitted in round 1 and are bound to the trap in the
 *    port (design section 3.2): radeon_gem_init, radeon_check_arguments
 *    (static; its defaults equal the initial values here), radeon_get_bios
 *    + radeon_combios_init/radeon_atombios_init, radeon_get_clock_info and
 *    radeon_pm_init (BIOS tables, display and power management).
 * 3. The services double: radeon_object.c's buffer-object API and the
 *    TTM/GEM/dma-fence/dma-resv functions the units call. These are
 *    fx-gpuplat's shared services (and radeon_object.c/radeon_ttm.c over
 *    them) from round 2 on; here GTT objects are pinned DMA pages bound
 *    through the upstream radeon_gart_bind, VRAM objects are ranges of the
 *    model's VRAM, and nothing migrates. */
#include "r300.c"
#include "r420.c"
#include "ciuki_radeon_kms.h"
#include "radeon_kms_harness.h"

/* ---- services double: dma-fence (drivers/dma-buf/dma-fence.c semantics) - */
static atomic64_t fence_context = ATOMIC64_INIT(1);

u64 dma_fence_context_alloc(unsigned num)
{
    s64 first = atomic64_read(&fence_context);
    atomic64_add(num, &fence_context);
    return (u64)first;
}

void dma_fence_init(struct dma_fence *fence, const struct dma_fence_ops *ops, spinlock_t *lock, u64 context, u64 seqno)
{
    kref_init(&fence->refcount);
    fence->ops = ops;
    INIT_LIST_HEAD(&fence->cb_list);
    fence->lock = lock;
    fence->context = context;
    fence->seqno = seqno;
    fence->flags = 0;
    fence->error = 0;
}

void dma_fence_free(struct dma_fence *fence) { kfree(fence); }

void dma_fence_release(struct kref *kref)
{
    struct dma_fence *fence = container_of(kref, struct dma_fence, refcount);
    if (fence->ops->release) fence->ops->release(fence);
    else dma_fence_free(fence);
}

int dma_fence_signal_locked(struct dma_fence *fence)
{
    struct list_head cb_list;
    struct dma_fence_cb *cur, *tmp;
    if (test_and_set_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags)) return -EINVAL;
    INIT_LIST_HEAD(&cb_list);
    list_splice_init(&fence->cb_list, &cb_list);
    fence->timestamp = ktime_get();
    set_bit(DMA_FENCE_FLAG_TIMESTAMP_BIT, &fence->flags);
    list_for_each_entry_safe(cur, tmp, &cb_list, node) {
        INIT_LIST_HEAD(&cur->node);
        cur->func(fence, cur);
    }
    return 0;
}

int dma_fence_signal(struct dma_fence *fence)
{
    if (!fence) return -EINVAL;
    spin_lock(fence->lock);
    int r = dma_fence_signal_locked(fence);
    spin_unlock(fence->lock);
    return r;
}

signed long dma_fence_wait_timeout(struct dma_fence *fence, bool intr, signed long timeout)
{
    if (timeout < 0) return -EINVAL;
    return fence->ops->wait ? fence->ops->wait(fence, intr, timeout) : -EINVAL;
}

int dma_fence_add_callback(struct dma_fence *fence, struct dma_fence_cb *cb, dma_fence_func_t func)
{
    if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags)) { INIT_LIST_HEAD(&cb->node); return -ENOENT; }
    spin_lock(fence->lock);
    if (!test_and_set_bit(DMA_FENCE_FLAG_ENABLE_SIGNAL_BIT, &fence->flags) && fence->ops->enable_signaling &&
        !fence->ops->enable_signaling(fence))
        dma_fence_signal_locked(fence);
    int ret = 0;
    if (!test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags)) { cb->func = func; list_add_tail(&cb->node, &fence->cb_list); }
    else { INIT_LIST_HEAD(&cb->node); ret = -ENOENT; }
    spin_unlock(fence->lock);
    return ret;
}

bool dma_fence_remove_callback(struct dma_fence *fence, struct dma_fence_cb *cb)
{
    spin_lock(fence->lock);
    bool ret = !list_empty(&cb->node);
    if (ret) list_del_init(&cb->node);
    spin_unlock(fence->lock);
    return ret;
}

/* ---- dma-resv: the double tracks no reservation fences (one GFX ring) ---- */
struct dma_fence *dma_resv_iter_first(struct dma_resv_iter *cursor) { (void)cursor; return NULL; }
struct dma_fence *dma_resv_iter_next(struct dma_resv_iter *cursor) { (void)cursor; return NULL; }
int dma_resv_reserve_fences(struct dma_resv *obj, unsigned int num_fences) { (void)obj; (void)num_fences; return 0; }

/* ---- TTM execbuf / reservation (no contention in a single client) -------- */
int ttm_bo_reserve(struct ttm_buffer_object *bo, bool interruptible, bool no_wait, struct ww_acquire_ctx *ticket)
{ (void)bo; (void)interruptible; (void)no_wait; (void)ticket; return 0; }
void ttm_bo_unreserve(struct ttm_buffer_object *bo) { (void)bo; }
int ttm_eu_reserve_buffers(struct ww_acquire_ctx *ticket, struct list_head *list, bool intr, struct list_head *dups)
{ (void)ticket; (void)list; (void)intr; (void)dups; return 0; }
void ttm_eu_backoff_reservation(struct ww_acquire_ctx *ticket, struct list_head *list) { (void)ticket; (void)list; }
void ttm_eu_fence_buffer_objects(struct ww_acquire_ctx *ticket, struct list_head *list, struct dma_fence *fence)
{ (void)ticket; (void)list; (void)fence; }
int ttm_bo_lock_delayed_workqueue(struct ttm_device *bdev) { (void)bdev; return 0; }
void ttm_bo_unlock_delayed_workqueue(struct ttm_device *bdev, int resched) { (void)bdev; (void)resched; }

/* ---- buffer objects (radeon_object.c API) ------------------------------- */
/* radeon_ttm.c radeon_get_rdev, as upstream (radeon_object.h's
 * radeon_bo_gpu_offset uses it). */
struct radeon_device *radeon_get_rdev(struct ttm_device *bdev)
{
    struct radeon_mman *mman = container_of(bdev, struct radeon_mman, bdev);
    return container_of(mman, struct radeon_device, mman);
}

struct dbo {
    struct radeon_bo bo;
    struct ttm_resource res;
    void *cpu;
    dma_addr_t bus;
    unsigned long bytes;
    struct page *pages;
    struct page **pagelist;
    dma_addr_t *dma;
    bool bound;
};
static struct {
    struct radeon_device *rdev;
    void *vram;
    unsigned long long vram_bytes, vram_next, gtt_next;
    unsigned live;
} pool;

static struct dbo *dbo_of(struct radeon_bo *bo) { return container_of(bo, struct dbo, bo); }

static void dbo_destroy(struct dbo *d)
{
    if (d->bound) radeon_gart_unbind(pool.rdev, (unsigned)(d->res.start << PAGE_SHIFT), (int)(d->bytes >> PAGE_SHIFT));
    if (d->res.mem_type == TTM_PL_TT) ciuki_radeon_kms_dma_free(d->cpu, d->bytes, d->bus);
    kfree(d->pages);
    kfree(d->pagelist);
    kfree(d->dma);
    pool.live--;
    kfree(d);
}

void drm_gem_object_free(struct kref *kref)
{
    struct drm_gem_object *obj = container_of(kref, struct drm_gem_object, refcount);
    dbo_destroy(dbo_of(gem_to_radeon_bo(obj)));
}

int radeon_bo_create(struct radeon_device *rdev, unsigned long size, int byte_align, bool kernel, u32 domain,
                     u32 flags, struct sg_table *sg, struct dma_resv *resv, struct radeon_bo **bo_ptr)
{
    (void)kernel; (void)sg; (void)resv;
    unsigned long bytes = ALIGN(size, PAGE_SIZE), align = byte_align > (int)PAGE_SIZE ? (unsigned long)byte_align : PAGE_SIZE;
    *bo_ptr = NULL;
    if (!bytes || !(domain & (RADEON_GEM_DOMAIN_VRAM | RADEON_GEM_DOMAIN_GTT))) return -EINVAL;
    struct dbo *d = kzalloc(sizeof(*d), GFP_KERNEL);
    if (!d) return -ENOMEM;
    d->bytes = bytes;
    d->bo.rdev = rdev;
    d->bo.initial_domain = domain;
    d->bo.flags = flags;
    d->bo.surface_reg = -1;
    INIT_LIST_HEAD(&d->bo.list);
    INIT_LIST_HEAD(&d->bo.va);
    d->bo.tbo.bdev = &rdev->mman.bdev;
    d->bo.tbo.base.size = bytes;
    d->bo.tbo.base.resv = &d->bo.tbo.base._resv;
    d->bo.tbo.base.dev = rdev->ddev;
    kref_init(&d->bo.tbo.base.refcount);
    d->bo.tbo.resource = &d->res;
    d->res.num_pages = bytes >> PAGE_SHIFT;
    d->res.bo = &d->bo.tbo;
    if (domain & RADEON_GEM_DOMAIN_VRAM) {
        unsigned long long at = ALIGN(pool.vram_next, (unsigned long long)align);
        if (at + bytes > pool.vram_bytes) { kfree(d); return -ENOMEM; }
        pool.vram_next = at + bytes;
        d->res.mem_type = TTM_PL_VRAM;
        d->res.start = (unsigned long)(at >> PAGE_SHIFT);
        d->cpu = (u8 *)pool.vram + at;
    } else {
        unsigned long long at = ALIGN(pool.gtt_next, (unsigned long long)align);
        if (at + bytes > rdev->mc.gtt_size) { kfree(d); return -ENOMEM; }
        d->cpu = ciuki_radeon_kms_dma_alloc(bytes, &d->bus);
        d->pages = kcalloc(bytes >> PAGE_SHIFT, sizeof(*d->pages), GFP_KERNEL);
        d->pagelist = kcalloc(bytes >> PAGE_SHIFT, sizeof(*d->pagelist), GFP_KERNEL);
        d->dma = kcalloc(bytes >> PAGE_SHIFT, sizeof(*d->dma), GFP_KERNEL);
        if (!d->cpu || !d->pages || !d->pagelist || !d->dma) {
            ciuki_radeon_kms_dma_free(d->cpu, bytes, d->bus);
            kfree(d->pages); kfree(d->pagelist); kfree(d->dma); kfree(d);
            return -ENOMEM;
        }
        for (unsigned long i = 0; i < bytes >> PAGE_SHIFT; i++) {
            d->pages[i].virtual = (u8 *)d->cpu + i * PAGE_SIZE;
            d->pages[i].bus = d->bus + i * PAGE_SIZE;
            d->pagelist[i] = &d->pages[i];
            d->dma[i] = d->pages[i].bus;
        }
        pool.gtt_next = at + bytes;
        d->res.mem_type = TTM_PL_TT;
        d->res.start = (unsigned long)(at >> PAGE_SHIFT);
    }
    pool.live++;
    *bo_ptr = &d->bo;
    return 0;
}

/* radeon_ttm_backend_bind: GTT pages enter the GART when first placed. */
static int dbo_place(struct dbo *d)
{
    if (d->res.mem_type != TTM_PL_TT || d->bound) return 0;
    int r = radeon_gart_bind(pool.rdev, (unsigned)(d->res.start << PAGE_SHIFT), (int)(d->bytes >> PAGE_SHIFT), d->pagelist,
                             d->dma, RADEON_GART_PAGE_VALID | RADEON_GART_PAGE_READ | RADEON_GART_PAGE_WRITE);
    if (!r) d->bound = true;
    return r;
}

int radeon_bo_pin_restricted(struct radeon_bo *bo, u32 domain, u64 max_offset, u64 *gpu_addr)
{
    struct dbo *d = dbo_of(bo);
    if (!(radeon_mem_type_to_domain(d->res.mem_type) & domain)) return -EINVAL;
    int r = dbo_place(d);
    if (r) return r;
    u64 offset = radeon_bo_gpu_offset(bo);
    if (max_offset && offset - (d->res.mem_type == TTM_PL_VRAM ? pool.rdev->mc.vram_start : pool.rdev->mc.gtt_start) +
                          d->bytes > max_offset) return -EINVAL;
    bo->tbo.pin_count++;
    if (gpu_addr) *gpu_addr = offset;
    return 0;
}

int radeon_bo_pin(struct radeon_bo *bo, u32 domain, u64 *gpu_addr) { return radeon_bo_pin_restricted(bo, domain, 0, gpu_addr); }
void radeon_bo_unpin(struct radeon_bo *bo) { if (!WARN_ON(!bo->tbo.pin_count)) bo->tbo.pin_count--; }
int radeon_bo_kmap(struct radeon_bo *bo, void **ptr) { bo->kptr = dbo_of(bo)->cpu; if (ptr) *ptr = bo->kptr; return 0; }
void radeon_bo_kunmap(struct radeon_bo *bo) { bo->kptr = NULL; }
void radeon_bo_unref(struct radeon_bo **bo)
{
    if (*bo) drm_gem_object_put(&(*bo)->tbo.base);
    *bo = NULL;
}
int radeon_bo_init(struct radeon_device *rdev) { (void)rdev; return 0; }
void radeon_bo_fini(struct radeon_device *rdev) { (void)rdev; }
int radeon_bo_evict_vram(struct radeon_device *rdev) { (void)rdev; return 0; }
int radeon_bo_get_surface_reg(struct radeon_bo *bo) { (void)bo; return 0; }
void radeon_ttm_set_active_vram_size(struct radeon_device *rdev, u64 size) { (void)rdev; (void)size; }
bool radeon_ttm_tt_has_userptr(struct radeon_device *rdev, struct ttm_tt *ttm) { (void)rdev; (void)ttm; return false; }

int radeon_bo_list_validate(struct radeon_device *rdev, struct ww_acquire_ctx *ticket, struct list_head *head, int ring)
{
    (void)ring;
    struct radeon_bo_list *lobj;
    LIST_HEAD(duplicates);
    int r = ttm_eu_reserve_buffers(ticket, head, true, &duplicates);
    if (r) return r;
    list_for_each_entry(lobj, head, tv.head) {
        struct radeon_bo *bo = lobj->robj;
        if (!bo->tbo.pin_count && !(radeon_mem_type_to_domain(bo->tbo.resource->mem_type) & lobj->allowed_domains))
            return -EINVAL; /* the double does not migrate */
        r = dbo_place(dbo_of(bo));
        if (r) return r;
        lobj->gpu_offset = radeon_bo_gpu_offset(bo);
        lobj->tiling_flags = bo->tiling_flags;
    }
    (void)rdev;
    return 0;
}

/* ---- GEM handles of the one test client ---------------------------------- */
#define HANDLES 16
static struct drm_gem_object *handles[HANDLES];

struct drm_gem_object *drm_gem_object_lookup(struct drm_file *filp, u32 handle)
{
    (void)filp;
    if (!handle || handle > HANDLES || !handles[handle - 1]) return NULL;
    drm_gem_object_get(handles[handle - 1]);
    return handles[handle - 1];
}

/* ---- the device ----------------------------------------------------------- */
static struct radeon_device *rdev;
static struct drm_device ddev;
static struct pci_dev pdev;
static struct pci_bus bus;
static struct drm_file filp;
/* radeon_drv.c kms_driver's identity (DRIVER_NAME, DRIVER_DESC, DRIVER_DATE,
 * KMS_DRIVER_MAJOR/MINOR/PATCHLEVEL); radeon_drv.c itself is round 2. */
static const struct drm_driver kms_driver = {.name = "radeon", .desc = "ATI Radeon", .date = "20080528",
                                             .major = 2, .minor = 50, .patchlevel = 0};

int rk_identify(unsigned int device, unsigned int *family, unsigned int *flags)
{
    return radeon_kms_identify(PCI_VENDOR_ID_ATI, device, family, flags);
}

static void status_of(struct rk_status *s)
{
    struct radeon_ring *ring = &rdev->ring[RADEON_RING_TYPE_GFX_INDEX];
    s->accel_working = rdev->accel_working;
    s->ring_ready = ring->ready;
    s->wb_enabled = rdev->wb.enabled;
    s->irq_installed = rdev->irq.installed;
    s->family = rdev->family;
    s->flags = rdev->flags;
    s->num_gb_pipes = rdev->num_gb_pipes;
    s->scratch_reg_fence = rdev->fence_drv[RADEON_RING_TYPE_GFX_INDEX].scratch_reg;
    s->ring_gpu = ring->gpu_addr;
    s->wb_gpu = rdev->wb.gpu_addr;
    s->gtt_start = rdev->mc.gtt_start;
    s->gtt_end = rdev->mc.gtt_end;
    s->vram_start = rdev->mc.vram_start;
    s->vram_end = rdev->mc.vram_end;
    s->gart_table = rdev->gart.table_addr;
    s->last_fence_seq = (unsigned long long)atomic64_read(&rdev->fence_drv[RADEON_RING_TYPE_GFX_INDEX].last_seq);
    s->gart_pcie = (rdev->flags & RADEON_IS_PCIE) != 0;
}

/* r300_init / r420_init failure cleanup (r300.c 1574-1586, r420.c 444-457). */
static void accel_off(void)
{
    r100_cp_fini(rdev);
    radeon_wb_fini(rdev);
    radeon_ib_pool_fini(rdev);
    radeon_irq_kms_fini(rdev);
    if (rdev->flags & RADEON_IS_PCIE) rv370_pcie_gart_fini(rdev);
    if (rdev->flags & RADEON_IS_PCI) r100_pci_gart_fini(rdev);
    rdev->accel_working = false;
}

int rk_init(const struct rk_config *c, struct rk_status *s)
{
    unsigned int family, idflags;
    int r = rk_identify(c->device, &family, &idflags);
    memset(s, 0, sizeof(*s));
    if (r) { s->init = r; return r; }
    rdev = kzalloc(sizeof(*rdev), GFP_KERNEL);
    if (!rdev) return -ENOMEM;
    memset(&ddev, 0, sizeof(ddev)); memset(&pdev, 0, sizeof(pdev)); memset(&filp, 0, sizeof(filp)); memset(handles, 0, sizeof(handles));
    pool.rdev = rdev; pool.vram = c->vram; pool.vram_bytes = c->vram_bytes; pool.vram_next = 0; pool.gtt_next = 0;
    pdev.vendor = PCI_VENDOR_ID_ATI; pdev.device = (unsigned short)c->device; pdev.bus = &bus;
    pdev.resource_start[0] = c->aper_base; pdev.resource_len[0] = c->aper_size;
    pdev.resource_start[1] = 0xd000; pdev.resource_len[1] = 256;
    pdev.resource_start[2] = c->reg_base; pdev.resource_len[2] = c->reg_size;
    ddev.dev = &pdev.dev; ddev.pdev = &pdev; ddev.dev_private = rdev; ddev.driver = &kms_driver;
    INIT_LIST_HEAD(&ddev.mode_config.connector_list); INIT_LIST_HEAD(&ddev.mode_config.crtc_list);
    INIT_LIST_HEAD(&ddev.mode_config.encoder_list);
    /* radeon_driver_load_kms (radeon_kms.c 101-115): the bus flag. */
    u32 flags = family | idflags;
    flags |= c->bus == RK_BUS_AGP ? RADEON_IS_AGP : c->bus == RK_BUS_PCIE ? RADEON_IS_PCIE : RADEON_IS_PCI;

    /* radeon_device_init (radeon_device.c 1290-1420), in order */
    rdev->shutdown = false;
    rdev->dev = &pdev.dev;
    rdev->ddev = &ddev;
    rdev->pdev = &pdev;
    rdev->flags = flags;
    rdev->family = flags & RADEON_FAMILY_MASK;
    rdev->is_atom_bios = false;
    rdev->usec_timeout = RADEON_MAX_USEC_TIMEOUT;
    rdev->mc.gtt_size = 512 * 1024 * 1024;
    rdev->accel_working = false;
    for (int i = 0; i < RADEON_NUM_RINGS; i++) rdev->ring[i].idx = i;
    rdev->fence_context = dma_fence_context_alloc(RADEON_NUM_RINGS);
    mutex_init(&rdev->ring_lock); mutex_init(&rdev->dc_hw_i2c_mutex); atomic_set(&rdev->ih.lock, 0);
    mutex_init(&rdev->gem.mutex); mutex_init(&rdev->pm.mutex); mutex_init(&rdev->gpu_clock_mutex); mutex_init(&rdev->srbm_mutex);
    init_rwsem(&rdev->pm.mclk_lock); init_rwsem(&rdev->exclusive_lock); init_waitqueue_head(&rdev->irq.vblank_queue);
    INIT_LIST_HEAD(&rdev->gem.objects); /* radeon_gem_init's list (not admitted, section 3.2) */
    rdev->vm_manager.max_pfn = radeon_vm_size << 18;
    r = radeon_asic_init(rdev);
    if (r) goto out;
    if (rdev->flags & RADEON_IS_AGP && radeon_agpmode == -1) radeon_agp_disable(rdev);
    rdev->mc.mc_mask = 0xffffffffULL;
    r = dma_set_mask_and_coherent(&rdev->pdev->dev, DMA_BIT_MASK(32));
    if (r) goto out;
    rdev->need_swiotlb = drm_need_swiotlb(32);
    spin_lock_init(&rdev->mmio_idx_lock); spin_lock_init(&rdev->pll_idx_lock); spin_lock_init(&rdev->mc_idx_lock);
    spin_lock_init(&rdev->pcie_idx_lock); spin_lock_init(&rdev->pciep_idx_lock);
    rdev->rmmio_base = pci_resource_start(rdev->pdev, 2);
    rdev->rmmio_size = pci_resource_len(rdev->pdev, 2);
    rdev->rmmio = ioremap(rdev->rmmio_base, rdev->rmmio_size);
    if (!rdev->rmmio) { r = -ENOMEM; goto out; }
    for (int i = 0; i < DEVICE_COUNT_RESOURCE; i++)
        if (pci_resource_flags(rdev->pdev, i) & IORESOURCE_IO) {
            rdev->rio_mem_size = pci_resource_len(rdev->pdev, i);
            rdev->rio_mem = pci_iomap(rdev->pdev, i, rdev->rio_mem_size);
            break;
        }
    vga_client_register(rdev->pdev, NULL);
    vga_switcheroo_register_client(rdev->pdev, NULL, false);

    /* radeon_init: r300_init (r300.c 1502) or r420_init (r420.c 377) */
    bool r4xx = rdev->family >= CHIP_R420;
    if (!r4xx) r100_vga_render_disable(rdev);
    radeon_scratch_init(rdev);
    radeon_surface_init(rdev);
    r100_restore_sanity(rdev);
    /* radeon_get_bios + radeon_combios_init / radeon_atombios_init: not admitted */
    if (radeon_asic_reset(rdev))
        dev_warn(rdev->dev, "GPU reset failed ! (0xE40=0x%08X, 0x7C0=0x%08X)\n", RREG32(R_000E40_RBBM_STATUS),
                 RREG32(R_0007C0_CP_STAT));
    if (radeon_boot_test_post_card(rdev) == false) { r = -EINVAL; goto out; }
    if (!r4xx) r300_errata(rdev);
    /* radeon_get_clock_info: not admitted */
    r300_mc_init(rdev);
    radeon_fence_driver_init(rdev);
    r = radeon_bo_init(rdev);
    if (r) goto out;
    if (r4xx && rdev->family == CHIP_R420) r100_enable_bm(rdev);
    if (rdev->flags & RADEON_IS_PCIE) { r = rv370_pcie_gart_init(rdev); if (r) goto out; }
    if (rdev->flags & RADEON_IS_PCI) { r = r100_pci_gart_init(rdev); if (r) goto out; }
    if (r4xx) r420_set_reg_safe(rdev); else r300_set_reg_safe(rdev);
    /* radeon_pm_init: not admitted */
    rdev->accel_working = true;
    r = r4xx ? r420_startup(rdev) : r300_startup(rdev);
    if (r) {
        dev_err(rdev->dev, "Disabling GPU acceleration\n");
        accel_off();
    }
    r = 0;
    /* radeon_device_init, after radeon_init */
    s->ib_tests = radeon_ib_ring_tests(rdev);
out:
    s->init = r;
    s->asic = rdev->asic == NULL ? "none" : (rdev->family >= CHIP_R420 ? "r420_asic" :
              (rdev->flags & RADEON_IS_PCIE) ? "r300_asic_pcie" : "r300_asic");
    status_of(s);
    return r;
}

int rk_bo_create(unsigned long bytes, unsigned int domain, unsigned int *handle, unsigned long long *gpu)
{
    struct radeon_bo *bo;
    int r = radeon_bo_create(rdev, bytes, 0, false, domain, 0, NULL, NULL, &bo);
    if (r) return r;
    for (unsigned i = 0; i < HANDLES; i++)
        if (!handles[i]) {
            handles[i] = &bo->tbo.base;
            *handle = i + 1;
            *gpu = radeon_bo_gpu_offset(bo);
            return 0;
        }
    radeon_bo_unref(&bo);
    return -ENOSPC;
}

int rk_cs(const unsigned int *ib, unsigned int ib_dw, const struct rk_reloc *relocs, unsigned int nrelocs)
{
    struct drm_radeon_cs_chunk chunks[3];
    u64 chunk_ptrs[3];
    u32 cs_flags[2] = {0, RADEON_CS_RING_GFX};
    unsigned n = 0;
    chunks[n] = (struct drm_radeon_cs_chunk){.chunk_id = RADEON_CHUNK_ID_IB, .length_dw = ib_dw, .chunk_data = (u64)(uintptr_t)ib};
    chunk_ptrs[n] = (u64)(uintptr_t)&chunks[n]; n++;
    if (nrelocs) {
        chunks[n] = (struct drm_radeon_cs_chunk){.chunk_id = RADEON_CHUNK_ID_RELOCS, .length_dw = nrelocs * 4,
                                                 .chunk_data = (u64)(uintptr_t)relocs};
        chunk_ptrs[n] = (u64)(uintptr_t)&chunks[n]; n++;
    }
    chunks[n] = (struct drm_radeon_cs_chunk){.chunk_id = RADEON_CHUNK_ID_FLAGS, .length_dw = 2, .chunk_data = (u64)(uintptr_t)cs_flags};
    chunk_ptrs[n] = (u64)(uintptr_t)&chunks[n]; n++;
    struct drm_radeon_cs cs = {.num_chunks = n, .chunks = (u64)(uintptr_t)chunk_ptrs};
    return radeon_cs_ioctl(&ddev, &cs, &filp);
}

int rk_idle(struct rk_status *s)
{
    int r = radeon_fence_wait_empty(rdev, RADEON_RING_TYPE_GFX_INDEX);
    status_of(s);
    return r;
}

void rk_fini(void)
{
    if (!rdev) return;
    for (unsigned i = 0; i < HANDLES; i++) if (handles[i]) { drm_gem_object_put(handles[i]); handles[i] = NULL; }
    if (rdev->asic) {
        /* r300_fini / r420_fini without radeon_pm_fini, radeon_gem_fini,
         * radeon_agp_fini and the BIOS table teardown (not admitted) */
        r100_cp_fini(rdev);
        radeon_wb_fini(rdev);
        radeon_ib_pool_fini(rdev);
        if (rdev->flags & RADEON_IS_PCIE) rv370_pcie_gart_fini(rdev);
        if (rdev->flags & RADEON_IS_PCI) r100_pci_gart_fini(rdev);
        radeon_irq_kms_fini(rdev);
        radeon_fence_driver_fini(rdev);
        radeon_bo_fini(rdev);
    }
    /* Upstream keeps the CP microcode for the device's lifetime: r100.c
     * releases rdev->me_fw only for a bogus file (1066) and no fini path
     * releases it. The harness destroys the device, so it releases it. */
    release_firmware(rdev->me_fw);
    rdev->me_fw = NULL;
    if (rdev->rmmio) iounmap(rdev->rmmio);
    kfree(rdev);
    rdev = NULL;
}

unsigned int rk_live_objects(void) { return pool.live; }
