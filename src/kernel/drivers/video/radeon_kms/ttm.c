/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 2: thin adapter for the Linux v6.1.100 TTM services the
 * radeon units call (drivers/gpu/drm/ttm/ttm_bo.c, ttm_bo_util.c, ttm_tt.c,
 * ttm_resource.c, ttm_range_manager.c, ttm_sys_manager.c, ttm_device.c,
 * ttm_pool.c, ttm_execbuf_util.c). Each function follows the upstream
 * function of the same name; the deliberate differences (listed in
 * docs/design/f7-family-radeon-r300.md section 10.3) are:
 *  - the range manager is a sorted node list (first fit, last fit for
 *    TTM_PL_FLAG_TOPDOWN) instead of drm_mm, and the VRAM manager only
 *    allocates inside the owner's 3D heap (gpu-platform-complete.md 4.4);
 *  - a ttm_tt is backed by one pinned, physically contiguous DMA block
 *    (the R100/r128 page pools do the same) within a page budget, so a kmap
 *    of any range is the block's kernel address (no vmap) and there is no
 *    swap-out (TTM_TT_FLAG_SWAPPED never set);
 *  - moves that upstream pipelines through a ghost object
 *    (ttm_bo_move_accel_cleanup, ttm_bo_pipeline_gutting on a busy object)
 *    wait for the fence first (bounded) and free the old node;
 *  - eviction skips busy reserved objects instead of waiting for them
 *    (ttm_mem_evict_wait_busy), answering -EBUSY as upstream does when no
 *    busy object exists.
 * fx-gpuplat replaces this file with drivers/gpu/drm/ttm/ compiled once. */
#include "include/ciuki_radeon_kms_ldrm.h"
#include "adapter.h"

struct radeon_kms_adapter_counters ciuki_radeon_kms_adapter;
static struct { unsigned long heap_first, heap_end, tt_pool_max; } limits;

void ciuki_radeon_kms_ttm_limits(unsigned long heap_first_pfn, unsigned long heap_end_pfn, unsigned long tt_pool_pages)
{
    limits.heap_first = heap_first_pfn;
    limits.heap_end = heap_end_pfn;
    limits.tt_pool_max = tt_pool_pages;
}

#define TTM_BO_DELAY ((HZ / 100) < 1 ? 1 : HZ / 100)
#define WAIT_BOUND (15 * HZ) /* ttm_bo_wait's upstream timeout */

/* ---- ttm_resource.c --------------------------------------------------------- */
static void resource_init(struct ttm_buffer_object *bo, const struct ttm_place *place, struct ttm_resource *res)
{
    struct ttm_resource_manager *man;
    res->start = 0;
    res->num_pages = PFN_UP(bo->base.size);
    res->mem_type = place->mem_type;
    res->placement = place->flags;
    res->bus.addr = NULL;
    res->bus.offset = 0;
    res->bus.is_iomem = false;
    res->bus.caching = ttm_cached;
    res->bo = bo;
    INIT_LIST_HEAD(&res->lru);
    man = ttm_manager_type(bo->bdev, place->mem_type);
    spin_lock(&bo->bdev->lru_lock);
    man->usage += (u64)res->num_pages << PAGE_SHIFT;
    if (bo->pin_count) list_move_tail(&res->lru, &bo->bdev->pinned);
    else list_move_tail(&res->lru, &man->lru[bo->priority]);
    spin_unlock(&bo->bdev->lru_lock);
}

static void resource_fini(struct ttm_resource_manager *man, struct ttm_resource *res)
{
    struct ttm_device *bdev = man->bdev;
    spin_lock(&bdev->lru_lock);
    list_del_init(&res->lru);
    man->usage -= (u64)res->num_pages << PAGE_SHIFT;
    spin_unlock(&bdev->lru_lock);
}

int ttm_resource_alloc(struct ttm_buffer_object *bo, const struct ttm_place *place, struct ttm_resource **res_ptr)
{
    struct ttm_resource_manager *man = ttm_manager_type(bo->bdev, place->mem_type);
    return man->func->alloc(man, bo, place, res_ptr);
}

void ttm_resource_free(struct ttm_buffer_object *bo, struct ttm_resource **res)
{
    struct ttm_resource_manager *man;
    if (!*res) return;
    man = ttm_manager_type(bo->bdev, (*res)->mem_type);
    man->func->free(man, *res);
    *res = NULL;
}

static bool places_compat(struct ttm_resource *res, const struct ttm_place *places, unsigned num_placement)
{
    if (res->placement & TTM_PL_FLAG_TEMPORARY) return false;
    for (unsigned i = 0; i < num_placement; i++) {
        const struct ttm_place *heap = &places[i];
        if (res->start < heap->fpfn || (heap->lpfn && (res->start + res->num_pages) > heap->lpfn)) continue;
        if (res->mem_type == heap->mem_type &&
            (!(heap->flags & TTM_PL_FLAG_CONTIGUOUS) || (res->placement & TTM_PL_FLAG_CONTIGUOUS)))
            return true;
    }
    return false;
}

bool ttm_resource_compat(struct ttm_resource *res, struct ttm_placement *placement)
{
    if (places_compat(res, placement->placement, placement->num_placement)) return true;
    if ((placement->busy_placement != placement->placement || placement->num_busy_placement > placement->num_placement) &&
        places_compat(res, placement->busy_placement, placement->num_busy_placement))
        return true;
    return false;
}

void ttm_resource_manager_init(struct ttm_resource_manager *man, struct ttm_device *bdev, u64 size)
{
    spin_lock_init(&man->move_lock);
    man->bdev = bdev;
    man->size = size;
    man->usage = 0;
    for (unsigned i = 0; i < TTM_MAX_BO_PRIORITY; ++i) INIT_LIST_HEAD(&man->lru[i]);
    man->move = NULL;
}

u64 ttm_resource_manager_usage(struct ttm_resource_manager *man)
{
    u64 usage;
    spin_lock(&man->bdev->lru_lock);
    usage = man->usage;
    spin_unlock(&man->bdev->lru_lock);
    return usage;
}

void ttm_resource_manager_debug(struct ttm_resource_manager *man, struct drm_printer *p) { (void)man; (void)p; }

static int mem_evict_first(struct ttm_device *bdev, struct ttm_resource_manager *man, const struct ttm_place *place,
                           struct ttm_operation_ctx *ctx);

int ttm_resource_manager_evict_all(struct ttm_device *bdev, struct ttm_resource_manager *man)
{
    struct ttm_operation_ctx ctx = {.interruptible = false, .no_wait_gpu = false, .force_alloc = true};
    for (unsigned i = 0; i < TTM_MAX_BO_PRIORITY; ++i) {
        while (!list_empty(&man->lru[i])) {
            int ret = mem_evict_first(bdev, man, NULL, &ctx);
            if (ret) return ret;
        }
    }
    if (man->move) {
        int ret = dma_fence_wait(man->move, false);
        if (ret) return ret;
    }
    return 0;
}

/* ---- ttm_range_manager.c: sorted node list over [0, size) pages; the VRAM
 * manager additionally confined to the owner's 3D heap. ---------------------- */
struct range_node { struct ttm_resource base; struct list_head link; };
struct range_manager { struct ttm_resource_manager manager; struct list_head nodes; unsigned type; };

static int range_alloc(struct ttm_resource_manager *man, struct ttm_buffer_object *bo, const struct ttm_place *place,
                       struct ttm_resource **res)
{
    struct range_manager *rman = container_of(man, struct range_manager, manager);
    unsigned long lpfn = place->lpfn ? place->lpfn : (unsigned long)man->size;
    unsigned long fpfn = place->fpfn, align = bo->page_alignment ? bo->page_alignment : 1;
    unsigned long pages, prev_end = 0, at = 0;
    bool topdown = place->flags & TTM_PL_FLAG_TOPDOWN, found = false;
    struct list_head *prev_link = &rman->nodes, *insert_after = NULL;
    struct range_node *node, *n;
    if (rman->type == TTM_PL_VRAM && limits.heap_end) {
        fpfn = max(fpfn, limits.heap_first);
        lpfn = min(lpfn, limits.heap_end);
    }
    lpfn = min(lpfn, (unsigned long)man->size);
    node = kzalloc(sizeof(*node), GFP_KERNEL);
    if (!node) return -ENOMEM;
    resource_init(bo, place, &node->base);
    pages = node->base.num_pages;
    /* Walk the holes between the sorted nodes (and after the last one):
     * the first fitting hole bottom-up, the last one top-down (drm_mm's
     * DRM_MM_INSERT_BEST/HIGH reduced to a list). */
    for (struct list_head *pos = rman->nodes.next;; pos = pos->next) {
        bool sentinel = pos == &rman->nodes;
        unsigned long next_start = sentinel ? lpfn : container_of(pos, struct range_node, link)->base.start;
        unsigned long hole_start = max(prev_end, fpfn), hole_end = min(next_start, lpfn);
        if (hole_end > hole_start && hole_end - hole_start >= pages) {
            if (!topdown) {
                unsigned long cand = roundup(hole_start, align);
                if (cand + pages <= hole_end) { at = cand; insert_after = prev_link; found = true; break; }
            } else {
                unsigned long cand = rounddown(hole_end - pages, align);
                if (cand >= hole_start) { at = cand; insert_after = prev_link; found = true; }
            }
        }
        if (sentinel) break;
        n = container_of(pos, struct range_node, link);
        prev_end = max(prev_end, n->base.start + n->base.num_pages);
        prev_link = pos;
        if (!topdown && prev_end >= lpfn) break;
    }
    if (!found) {
        resource_fini(man, &node->base);
        kfree(node);
        return -ENOSPC;
    }
    node->base.start = at;
    list_add(&node->link, insert_after);
    *res = &node->base;
    return 0;
}

static void range_free(struct ttm_resource_manager *man, struct ttm_resource *res)
{
    struct range_node *node = container_of(res, struct range_node, base);
    list_del(&node->link);
    resource_fini(man, res);
    kfree(node);
}

static const struct ttm_resource_manager_func range_func = {.alloc = range_alloc, .free = range_free};

int ttm_range_man_init_nocheck(struct ttm_device *bdev, unsigned type, bool use_tt, unsigned long p_size)
{
    struct range_manager *rman = kzalloc(sizeof(*rman), GFP_KERNEL);
    if (!rman) return -ENOMEM;
    rman->type = type;
    INIT_LIST_HEAD(&rman->nodes);
    rman->manager.use_tt = use_tt;
    rman->manager.func = &range_func;
    ttm_resource_manager_init(&rman->manager, bdev, p_size);
    ttm_set_driver_manager(bdev, type, &rman->manager);
    ttm_resource_manager_set_used(&rman->manager, true);
    return 0;
}

int ttm_range_man_fini_nocheck(struct ttm_device *bdev, unsigned type)
{
    struct ttm_resource_manager *man = ttm_manager_type(bdev, type);
    struct range_manager *rman;
    int ret;
    if (!man) return 0;
    rman = container_of(man, struct range_manager, manager);
    ttm_resource_manager_set_used(man, false);
    ret = ttm_resource_manager_evict_all(bdev, man);
    if (ret) return ret;
    /* Pinned objects still holding nodes (upstream: drm_mm_takedown WARNs). */
    if (WARN_ON(!list_empty(&rman->nodes))) return -EBUSY;
    dma_fence_put(man->move);
    man->move = NULL;
    ttm_set_driver_manager(bdev, type, NULL);
    kfree(rman);
    return 0;
}

/* ---- ttm_sys_manager.c --------------------------------------------------------- */
static int sys_alloc(struct ttm_resource_manager *man, struct ttm_buffer_object *bo, const struct ttm_place *place,
                     struct ttm_resource **res)
{
    (void)man;
    *res = kzalloc(sizeof(**res), GFP_KERNEL);
    if (!*res) return -ENOMEM;
    resource_init(bo, place, *res);
    return 0;
}

static void sys_free(struct ttm_resource_manager *man, struct ttm_resource *res)
{
    resource_fini(man, res);
    kfree(res);
}

static const struct ttm_resource_manager_func sys_func = {.alloc = sys_alloc, .free = sys_free};

/* ---- ttm_pool.c: one contiguous pinned block per ttm_tt ----------------------- */
struct pool_block { void *cpu; dma_addr_t bus; size_t bytes; u32 num_pages; struct page pages[]; };

int ttm_pool_alloc(struct ttm_pool *pool, struct ttm_tt *tt, struct ttm_operation_ctx *ctx)
{
    struct pool_block *b;
    (void)ctx;
    WARN_ON(!tt->num_pages || ttm_tt_is_populated(tt));
    if (limits.tt_pool_max && pool->pages + tt->num_pages > limits.tt_pool_max) return -ENOMEM;
    b = kzalloc(sizeof(*b) + tt->num_pages * sizeof(b->pages[0]), GFP_KERNEL);
    if (!b) return -ENOMEM;
    b->bytes = (size_t)tt->num_pages << PAGE_SHIFT;
    b->num_pages = tt->num_pages;
    b->cpu = ciuki_radeon_kms_dma_alloc(b->bytes, &b->bus); /* zeroed: TTM_TT_FLAG_ZERO_ALLOC holds for every tt */
    if (!b->cpu) { kfree(b); return -ENOMEM; }
    for (u32 i = 0; i < tt->num_pages; i++) {
        b->pages[i].virtual_ciuki = (u8 *)b->cpu + ((size_t)i << PAGE_SHIFT);
        b->pages[i].bus_ciuki = b->bus + ((dma_addr_t)i << PAGE_SHIFT);
        tt->pages[i] = &b->pages[i];
        if (tt->dma_address) tt->dma_address[i] = b->pages[i].bus_ciuki;
    }
    pool->pages += tt->num_pages;
    ciuki_radeon_kms_adapter.tt_pages = pool->pages;
    return 0;
}

void ttm_pool_free(struct ttm_pool *pool, struct ttm_tt *tt)
{
    struct pool_block *b;
    if (!tt->pages || !tt->pages[0]) return;
    b = container_of(tt->pages[0], struct pool_block, pages[0]);
    pool->pages -= b->num_pages;
    ciuki_radeon_kms_adapter.tt_pages = pool->pages;
    ciuki_radeon_kms_dma_free(b->cpu, b->bytes, b->bus);
    for (u32 i = 0; i < tt->num_pages; i++) {
        tt->pages[i] = NULL;
        if (tt->dma_address) tt->dma_address[i] = 0;
    }
    kfree(b);
}

int ttm_pool_debugfs(struct ttm_pool *pool, struct seq_file *m) { (void)pool; (void)m; return 0; }

/* ---- ttm_tt.c ----------------------------------------------------------------- */
static void tt_init_fields(struct ttm_tt *ttm, struct ttm_buffer_object *bo, u32 page_flags, enum ttm_caching caching,
                           unsigned long extra_pages)
{
    ttm->num_pages = (u32)((PAGE_ALIGN(bo->base.size) >> PAGE_SHIFT) + extra_pages);
    ttm->page_flags = page_flags;
    ttm->dma_address = NULL;
    ttm->swap_storage = NULL;
    ttm->sg = bo->sg;
    ttm->caching = caching;
}

int ttm_tt_init(struct ttm_tt *ttm, struct ttm_buffer_object *bo, u32 page_flags, enum ttm_caching caching,
                unsigned long extra_pages)
{
    tt_init_fields(ttm, bo, page_flags, caching, extra_pages);
    ttm->pages = kvcalloc(ttm->num_pages, sizeof(void *), GFP_KERNEL);
    if (!ttm->pages) { pr_err("Failed allocating page table\n"); return -ENOMEM; }
    return 0;
}

int ttm_sg_tt_init(struct ttm_tt *ttm, struct ttm_buffer_object *bo, u32 page_flags, enum ttm_caching caching)
{
    tt_init_fields(ttm, bo, page_flags, caching, 0);
    if (page_flags & TTM_TT_FLAG_EXTERNAL) {
        ttm->dma_address = kvcalloc(ttm->num_pages, sizeof(*ttm->dma_address), GFP_KERNEL);
        if (!ttm->dma_address) return -ENOMEM;
    } else {
        /* ttm_dma_tt_alloc_page_directory: pages and dma addresses in one block */
        ttm->pages = kvcalloc(ttm->num_pages, sizeof(*ttm->pages) + sizeof(*ttm->dma_address), GFP_KERNEL);
        if (!ttm->pages) { pr_err("Failed allocating page table\n"); return -ENOMEM; }
        ttm->dma_address = (void *)(ttm->pages + ttm->num_pages);
    }
    return 0;
}

void ttm_tt_fini(struct ttm_tt *ttm)
{
    WARN_ON(ttm->page_flags & TTM_TT_FLAG_PRIV_POPULATED);
    ttm->swap_storage = NULL;
    if (ttm->pages) kvfree(ttm->pages);
    else kvfree(ttm->dma_address);
    ttm->pages = NULL;
    ttm->dma_address = NULL;
}

int ttm_tt_create(struct ttm_buffer_object *bo, bool zero_alloc)
{
    struct ttm_device *bdev = bo->bdev;
    u32 page_flags = 0;
    dma_resv_assert_held(bo->base.resv);
    if (bo->ttm) return 0;
    switch (bo->type) {
    case ttm_bo_type_device: if (zero_alloc) page_flags |= TTM_TT_FLAG_ZERO_ALLOC; break;
    case ttm_bo_type_kernel: break;
    case ttm_bo_type_sg: page_flags |= TTM_TT_FLAG_EXTERNAL; break;
    default: pr_err("Illegal buffer object type\n"); return -EINVAL;
    }
    bo->ttm = bdev->funcs->ttm_tt_create(bo, page_flags);
    if (unlikely(bo->ttm == NULL)) return -ENOMEM;
    WARN_ON(bo->ttm->page_flags & TTM_TT_FLAG_EXTERNAL_MAPPABLE && !(bo->ttm->page_flags & TTM_TT_FLAG_EXTERNAL));
    return 0;
}

int ttm_tt_populate(struct ttm_device *bdev, struct ttm_tt *ttm, struct ttm_operation_ctx *ctx)
{
    int ret;
    if (!ttm) return -EINVAL;
    if (ttm_tt_is_populated(ttm)) return 0;
    if (bdev->funcs->ttm_tt_populate) ret = bdev->funcs->ttm_tt_populate(bdev, ttm, ctx);
    else ret = ttm_pool_alloc(&bdev->pool, ttm, ctx);
    if (ret) return ret;
    ttm->page_flags |= TTM_TT_FLAG_PRIV_POPULATED;
    return 0;
}

void ttm_tt_unpopulate(struct ttm_device *bdev, struct ttm_tt *ttm)
{
    if (!ttm_tt_is_populated(ttm)) return;
    if (bdev->funcs->ttm_tt_unpopulate) bdev->funcs->ttm_tt_unpopulate(bdev, ttm);
    else ttm_pool_free(&bdev->pool, ttm);
    ttm->page_flags &= ~TTM_TT_FLAG_PRIV_POPULATED;
}

void ttm_tt_destroy(struct ttm_device *bdev, struct ttm_tt *ttm) { bdev->funcs->ttm_tt_destroy(bdev, ttm); }

void ttm_bo_tt_destroy(struct ttm_buffer_object *bo)
{
    if (bo->ttm == NULL) return;
    ttm_tt_unpopulate(bo->bdev, bo->ttm);
    ttm_tt_destroy(bo->bdev, bo->ttm);
    bo->ttm = NULL;
}

/* ---- ttm_bo_util.c --------------------------------------------------------- */
int ttm_mem_io_reserve(struct ttm_device *bdev, struct ttm_resource *mem)
{
    if (mem->bus.offset || mem->bus.addr) return 0;
    mem->bus.is_iomem = false;
    if (!bdev->funcs->io_mem_reserve) return 0;
    return bdev->funcs->io_mem_reserve(bdev, mem);
}

void ttm_mem_io_free(struct ttm_device *bdev, struct ttm_resource *mem)
{
    if (!mem) return;
    if (!mem->bus.offset && !mem->bus.addr) return;
    if (bdev->funcs->io_mem_free) bdev->funcs->io_mem_free(bdev, mem);
    mem->bus.offset = 0;
    mem->bus.addr = NULL;
}

/* The CPU view of page i of a resource: the aperture window for I/O memory
 * (ioremap of bus.offset), the tt page otherwise. NULL when not mappable. */
static void *resource_page(struct ttm_buffer_object *bo, struct ttm_resource *res, struct ttm_tt *ttm, unsigned long i,
                           void __iomem **io, unsigned long *io_pages)
{
    if (res->bus.is_iomem) {
        if (!*io) {
            *io = ioremap(res->bus.offset, res->num_pages << PAGE_SHIFT);
            *io_pages = res->num_pages;
        }
        return *io ? (u8 *)*io + (i << PAGE_SHIFT) : NULL;
    }
    (void)bo;
    return ttm && ttm->pages && ttm->pages[i] ? page_address(ttm->pages[i]) : NULL;
}

static int bo_wait_free_node(struct ttm_buffer_object *bo, bool dst_use_tt)
{
    int ret = ttm_bo_wait(bo, false, false);
    if (ret) return ret;
    if (!dst_use_tt) ttm_bo_tt_destroy(bo);
    ttm_resource_free(bo, &bo->resource);
    return 0;
}

void ttm_bo_move_sync_cleanup(struct ttm_buffer_object *bo, struct ttm_resource *new_mem)
{
    struct ttm_resource_manager *man = ttm_manager_type(bo->bdev, new_mem->mem_type);
    int ret = bo_wait_free_node(bo, man->use_tt);
    if (WARN_ON(ret)) return;
    ttm_bo_assign_mem(bo, new_mem);
}

int ttm_bo_move_memcpy(struct ttm_buffer_object *bo, struct ttm_operation_ctx *ctx, struct ttm_resource *dst_mem)
{
    struct ttm_device *bdev = bo->bdev;
    struct ttm_resource_manager *dst_man = ttm_manager_type(bo->bdev, dst_mem->mem_type);
    struct ttm_tt *ttm = bo->ttm;
    struct ttm_resource *src_mem = bo->resource;
    void __iomem *src_io = NULL, *dst_io = NULL;
    unsigned long src_io_pages = 0, dst_io_pages = 0;
    bool clear;
    int ret;
    if (WARN_ON(!src_mem)) return -EINVAL;
    if (ttm && ((ttm->page_flags & TTM_TT_FLAG_SWAPPED) || dst_man->use_tt)) {
        ret = ttm_tt_populate(bdev, ttm, ctx);
        if (ret) return ret;
    }
    ret = ttm_mem_io_reserve(bdev, dst_mem);
    if (ret) return ret;
    ret = ttm_mem_io_reserve(bdev, src_mem);
    if (ret) { ttm_mem_io_free(bdev, dst_mem); return ret; }
    /* An unpopulated source has no content: the destination is cleared
     * (unless the tt is zero-allocated anyway). */
    clear = !src_mem->bus.is_iomem && (!ttm || !ttm_tt_is_populated(ttm));
    if (!(clear && ttm && !(ttm->page_flags & TTM_TT_FLAG_ZERO_ALLOC))) {
        for (unsigned long i = 0; i < dst_mem->num_pages; i++) {
            void *d = resource_page(bo, dst_mem, ttm, i, &dst_io, &dst_io_pages);
            void *s = clear ? NULL : resource_page(bo, src_mem, ttm, i, &src_io, &src_io_pages);
            if (!d || (!clear && !s)) { ret = -EFAULT; break; }
            if (clear) memset(d, 0, PAGE_SIZE);
            else if (d != s) memcpy(d, s, PAGE_SIZE);
        }
    }
    if (src_io) iounmap(src_io);
    if (dst_io) iounmap(dst_io);
    ttm_mem_io_free(bdev, src_mem);
    ttm_mem_io_free(bdev, dst_mem);
    if (ret) return ret;
    ciuki_radeon_kms_adapter.memcpy_moves++;
    ttm_bo_move_sync_cleanup(bo, dst_mem);
    return 0;
}

int ttm_bo_move_accel_cleanup(struct ttm_buffer_object *bo, struct dma_fence *fence, bool evict, bool pipeline,
                              struct ttm_resource *new_mem)
{
    struct ttm_resource_manager *man = ttm_manager_type(bo->bdev, new_mem->mem_type);
    int ret;
    (void)evict; (void)pipeline;
    dma_resv_add_fence(bo->base.resv, fence, DMA_RESV_USAGE_KERNEL);
    /* Upstream hands the old node to a ghost object released when the fence
     * signals; the adapter waits for the copy (bounded) and frees it. */
    ret = bo_wait_free_node(bo, man->use_tt);
    if (ret) return ret;
    ttm_bo_assign_mem(bo, new_mem);
    return 0;
}

int ttm_bo_pipeline_gutting(struct ttm_buffer_object *bo)
{
    static const struct ttm_place sys_mem = {.mem_type = TTM_PL_SYSTEM};
    struct ttm_resource *sys_res;
    int ret = ttm_resource_alloc(bo, &sys_mem, &sys_res);
    if (ret) return ret;
    ret = ttm_bo_wait(bo, false, false); /* upstream: a ghost object when busy */
    if (ret) { ttm_resource_free(bo, &sys_res); return ret; }
    if (!bo->ttm) {
        ret = ttm_tt_create(bo, true);
        if (ret) { ttm_resource_free(bo, &sys_res); return ret; }
    } else {
        ttm_tt_unpopulate(bo->bdev, bo->ttm);
    }
    ttm_resource_free(bo, &bo->resource);
    ttm_bo_assign_mem(bo, sys_res);
    return 0;
}

int ttm_bo_kmap(struct ttm_buffer_object *bo, unsigned long start_page, unsigned long num_pages, struct ttm_bo_kmap_obj *map)
{
    unsigned long offset, size;
    int ret;
    map->virtual = NULL;
    map->bo = bo;
    if (num_pages > bo->resource->num_pages) return -EINVAL;
    if ((start_page + num_pages) > bo->resource->num_pages) return -EINVAL;
    ret = ttm_mem_io_reserve(bo->bdev, bo->resource);
    if (ret) return ret;
    if (!bo->resource->bus.is_iomem) {
        struct ttm_operation_ctx ctx = {.interruptible = false, .no_wait_gpu = false};
        struct ttm_tt *ttm = bo->ttm;
        if (!ttm) return -EINVAL;
        ret = ttm_tt_populate(bo->bdev, ttm, &ctx);
        if (ret) return ret;
        /* the tt is one contiguous block: no vmap needed */
        map->bo_kmap_type = num_pages == 1 ? ttm_bo_map_kmap : ttm_bo_map_vmap;
        map->page = ttm->pages[start_page];
        map->virtual = page_address(ttm->pages[start_page]);
    } else {
        offset = start_page << PAGE_SHIFT;
        size = num_pages << PAGE_SHIFT;
        if (bo->resource->bus.addr) {
            map->bo_kmap_type = ttm_bo_map_premapped;
            map->virtual = (u8 *)bo->resource->bus.addr + offset;
        } else {
            map->bo_kmap_type = ttm_bo_map_iomap;
            map->virtual = ioremap_wc(bo->resource->bus.offset + offset, size);
        }
    }
    return !map->virtual ? -ENOMEM : 0;
}

void ttm_bo_kunmap(struct ttm_bo_kmap_obj *map)
{
    if (!map->virtual) return;
    if (map->bo_kmap_type == ttm_bo_map_iomap) iounmap(map->virtual);
    ttm_mem_io_free(map->bo->bdev, map->bo->resource);
    map->virtual = NULL;
    map->page = NULL;
}

/* ---- ttm_bo.c ----------------------------------------------------------------- */
void ttm_bo_move_to_lru_tail(struct ttm_buffer_object *bo)
{
    struct ttm_resource *res = bo->resource;
    if (!res) return;
    if (bo->pin_count) list_move_tail(&res->lru, &bo->bdev->pinned);
    else list_move_tail(&res->lru, &ttm_manager_type(bo->bdev, res->mem_type)->lru[bo->priority]);
}

void ttm_bo_pin(struct ttm_buffer_object *bo)
{
    dma_resv_assert_held(bo->base.resv);
    WARN_ON_ONCE(!kref_read(&bo->kref));
    ++bo->pin_count;
}

void ttm_bo_unpin(struct ttm_buffer_object *bo)
{
    dma_resv_assert_held(bo->base.resv);
    WARN_ON_ONCE(!kref_read(&bo->kref));
    if (WARN_ON_ONCE(!bo->pin_count)) return;
    --bo->pin_count;
}

int ttm_bo_wait(struct ttm_buffer_object *bo, bool interruptible, bool no_wait)
{
    long timeout = WAIT_BOUND;
    if (no_wait) return dma_resv_test_signaled(bo->base.resv, DMA_RESV_USAGE_BOOKKEEP) ? 0 : -EBUSY;
    timeout = dma_resv_wait_timeout(bo->base.resv, DMA_RESV_USAGE_BOOKKEEP, interruptible, timeout);
    if (timeout < 0) return timeout;
    if (timeout == 0) return -EBUSY;
    return 0;
}

void ttm_bo_unmap_virtual(struct ttm_buffer_object *bo)
{
    /* drm_vma_node_unmap: the D3 client mappings of this object go away. */
    ciuki_radeon_kms_revoke(&bo->base, NULL);
    ttm_mem_io_free(bo->bdev, bo->resource);
}

static int bo_handle_move_mem(struct ttm_buffer_object *bo, struct ttm_resource *mem, bool evict,
                              struct ttm_operation_ctx *ctx, struct ttm_place *hop)
{
    struct ttm_device *bdev = bo->bdev;
    bool old_use_tt = !bo->resource || ttm_manager_type(bdev, bo->resource->mem_type)->use_tt;
    bool new_use_tt = ttm_manager_type(bdev, mem->mem_type)->use_tt;
    int ret;
    ttm_bo_unmap_virtual(bo);
    if (new_use_tt) {
        ret = ttm_tt_create(bo, old_use_tt);
        if (ret) goto out_err;
        if (mem->mem_type != TTM_PL_SYSTEM) {
            ret = ttm_tt_populate(bo->bdev, bo->ttm, ctx);
            if (ret) goto out_err;
        }
    }
    ret = dma_resv_reserve_fences(bo->base.resv, 1);
    if (ret) goto out_err;
    ret = bdev->funcs->move(bo, evict, ctx, mem, hop);
    if (ret) {
        if (ret == -EMULTIHOP) return ret;
        goto out_err;
    }
    ctx->bytes_moved += bo->base.size;
    ciuki_radeon_kms_adapter.moves++;
    return 0;
out_err:
    if (!old_use_tt) ttm_bo_tt_destroy(bo);
    return ret;
}

static int bo_bounce_temp_buffer(struct ttm_buffer_object *bo, struct ttm_resource **mem, struct ttm_operation_ctx *ctx,
                                 struct ttm_place *hop)
{
    struct ttm_placement hop_placement = {.num_placement = 1, .placement = hop, .num_busy_placement = 1, .busy_placement = hop};
    struct ttm_resource *hop_mem;
    int ret;
    (void)mem;
    ciuki_radeon_kms_adapter.multihops++;
    ret = ttm_bo_mem_space(bo, &hop_placement, &hop_mem, ctx);
    if (ret) return ret;
    ret = bo_handle_move_mem(bo, hop_mem, false, ctx, NULL);
    if (ret) { ttm_resource_free(bo, &hop_mem); return ret; }
    return 0;
}

static int bo_evict(struct ttm_buffer_object *bo, struct ttm_operation_ctx *ctx)
{
    struct ttm_device *bdev = bo->bdev;
    struct ttm_resource *evict_mem;
    struct ttm_placement placement = {0};
    struct ttm_place hop;
    int ret;
    memset(&hop, 0, sizeof(hop));
    bdev->funcs->evict_flags(bo, &placement);
    if (!placement.num_placement && !placement.num_busy_placement) {
        ret = ttm_bo_wait(bo, true, false);
        if (ret) return ret;
        return ttm_bo_pipeline_gutting(bo);
    }
    ret = ttm_bo_mem_space(bo, &placement, &evict_mem, ctx);
    if (ret) {
        if (ret != -ERESTARTSYS) pr_err("Failed to find memory space for buffer 0x%p eviction\n", (void *)bo);
        return ret;
    }
    for (;;) {
        ret = bo_handle_move_mem(bo, evict_mem, true, ctx, &hop);
        if (ret != -EMULTIHOP) break;
        ret = bo_bounce_temp_buffer(bo, &evict_mem, ctx, &hop);
        if (ret) break;
    }
    if (ret) {
        if (ret != -ERESTARTSYS) pr_err("Buffer eviction failed\n");
        ttm_resource_free(bo, &evict_mem);
    } else {
        ciuki_radeon_kms_adapter.evictions++;
    }
    return ret;
}

bool ttm_bo_eviction_valuable(struct ttm_buffer_object *bo, const struct ttm_place *place)
{
    struct ttm_resource *res = bo->resource;
    dma_resv_assert_held(bo->base.resv);
    if (res->mem_type == TTM_PL_SYSTEM) return true;
    /* ttm_resource_intersects of the range manager */
    if (place->fpfn >= res->start + res->num_pages || (place->lpfn && place->lpfn <= res->start)) return false;
    return true;
}

static bool evict_allowable(struct ttm_buffer_object *bo, struct ttm_operation_ctx *ctx, const struct ttm_place *place,
                            bool *locked)
{
    bool ret = false;
    *locked = false;
    if (bo->pin_count || bo->deleted) return false;
    if (ctx->resv && bo->base.resv == ctx->resv) {
        ret = ctx->allow_res_evict;
    } else {
        ret = dma_resv_trylock(bo->base.resv);
        *locked = ret;
    }
    if (ret && place && (bo->resource->mem_type != place->mem_type || !bo->bdev->funcs->eviction_valuable(bo, place))) {
        ret = false;
        if (*locked) { dma_resv_unlock(bo->base.resv); *locked = false; }
    }
    return ret;
}

static int mem_evict_first(struct ttm_device *bdev, struct ttm_resource_manager *man, const struct ttm_place *place,
                           struct ttm_operation_ctx *ctx)
{
    struct ttm_buffer_object *bo = NULL;
    struct ttm_resource *res;
    bool locked = false;
    int ret;
    for (unsigned i = 0; i < TTM_MAX_BO_PRIORITY && !bo; ++i) {
        list_for_each_entry(res, &man->lru[i], lru) {
            if (!evict_allowable(res->bo, ctx, place, &locked)) continue;
            if (ttm_bo_get_unless_zero(res->bo)) { bo = res->bo; break; }
            if (locked) dma_resv_unlock(res->bo->base.resv);
        }
    }
    if (!bo) return -EBUSY; /* upstream ttm_mem_evict_wait_busy without a busy object */
    ret = bo_evict(bo, ctx);
    if (locked) ttm_bo_unreserve(bo);
    else ttm_bo_move_to_lru_tail_unlocked(bo);
    ttm_bo_put(bo);
    return ret;
}

static int bo_mem_force_space(struct ttm_buffer_object *bo, const struct ttm_place *place, struct ttm_resource **mem,
                              struct ttm_operation_ctx *ctx)
{
    struct ttm_resource_manager *man = ttm_manager_type(bo->bdev, place->mem_type);
    for (;;) {
        int ret = ttm_resource_alloc(bo, place, mem);
        if (likely(!ret)) return 0;
        if (unlikely(ret != -ENOSPC)) return ret;
        ret = mem_evict_first(bo->bdev, man, place, ctx);
        if (unlikely(ret != 0)) return ret;
    }
}

int ttm_bo_mem_space(struct ttm_buffer_object *bo, struct ttm_placement *placement, struct ttm_resource **mem,
                     struct ttm_operation_ctx *ctx)
{
    struct ttm_device *bdev = bo->bdev;
    bool type_found = false;
    unsigned i;
    int ret = dma_resv_reserve_fences(bo->base.resv, 1);
    if (unlikely(ret)) return ret;
    for (i = 0; i < placement->num_placement; ++i) {
        const struct ttm_place *place = &placement->placement[i];
        struct ttm_resource_manager *man = ttm_manager_type(bdev, place->mem_type);
        if (!man || !ttm_resource_manager_used(man)) continue;
        type_found = true;
        ret = ttm_resource_alloc(bo, place, mem);
        if (ret == -ENOSPC) continue;
        if (unlikely(ret)) return ret;
        return 0; /* ttm_bo_add_move_fence: no pipelined manager moves here */
    }
    for (i = 0; i < placement->num_busy_placement; ++i) {
        const struct ttm_place *place = &placement->busy_placement[i];
        struct ttm_resource_manager *man = ttm_manager_type(bdev, place->mem_type);
        if (!man || !ttm_resource_manager_used(man)) continue;
        type_found = true;
        ret = bo_mem_force_space(bo, place, mem, ctx);
        if (likely(!ret)) return 0;
        if (ret && ret != -EBUSY) return ret;
    }
    if (!type_found) { pr_err("[TTM] No compatible memory type found\n"); return -EINVAL; }
    return -ENOMEM;
}

static int bo_move_buffer(struct ttm_buffer_object *bo, struct ttm_placement *placement, struct ttm_operation_ctx *ctx)
{
    struct ttm_resource *mem;
    struct ttm_place hop;
    int ret;
    memset(&hop, 0, sizeof(hop));
    ret = ttm_bo_mem_space(bo, placement, &mem, ctx);
    if (ret) return ret;
    for (;;) {
        ret = bo_handle_move_mem(bo, mem, false, ctx, &hop);
        if (ret != -EMULTIHOP) break;
        ret = bo_bounce_temp_buffer(bo, &mem, ctx, &hop);
        if (ret) break;
    }
    if (ret) ttm_resource_free(bo, &mem);
    return ret;
}

int ttm_bo_validate(struct ttm_buffer_object *bo, struct ttm_placement *placement, struct ttm_operation_ctx *ctx)
{
    int ret;
    dma_resv_assert_held(bo->base.resv);
    if (!placement->num_placement && !placement->num_busy_placement) return ttm_bo_pipeline_gutting(bo);
    if (!ttm_resource_compat(bo->resource, placement)) {
        ret = bo_move_buffer(bo, placement, ctx);
        if (ret) return ret;
    }
    if (bo->resource->mem_type == TTM_PL_SYSTEM) {
        ret = ttm_tt_create(bo, true);
        if (ret) return ret;
    }
    return 0;
}

int ttm_bo_init_reserved(struct ttm_device *bdev, struct ttm_buffer_object *bo, enum ttm_bo_type type,
                         struct ttm_placement *placement, u32 alignment, struct ttm_operation_ctx *ctx,
                         struct sg_table *sg, struct dma_resv *resv, void (*destroy)(struct ttm_buffer_object *))
{
    static const struct ttm_place sys_mem = {.mem_type = TTM_PL_SYSTEM};
    int ret;
    kref_init(&bo->kref);
    INIT_LIST_HEAD(&bo->ddestroy);
    bo->bdev = bdev;
    bo->type = type;
    bo->page_alignment = alignment;
    bo->destroy = destroy;
    bo->pin_count = 0;
    bo->sg = sg;
    bo->bulk_move = NULL;
    if (resv) bo->base.resv = resv;
    else bo->base.resv = &bo->base._resv;
    ciuki_radeon_kms_adapter.bo_live++;
    ret = ttm_resource_alloc(bo, &sys_mem, &bo->resource);
    if (unlikely(ret)) { ttm_bo_put(bo); return ret; }
    if (bo->type == ttm_bo_type_device || bo->type == ttm_bo_type_sg) {
        ret = drm_vma_offset_add(bdev->vma_manager, &bo->base.vma_node, bo->resource->num_pages);
        if (ret) goto err_put;
    }
    /* passed reservation objects should already be locked */
    if (!resv) WARN_ON(!dma_resv_trylock(bo->base.resv));
    else dma_resv_assert_held(resv);
    ret = ttm_bo_validate(bo, placement, ctx);
    if (unlikely(ret)) goto err_unlock;
    return 0;
err_unlock:
    if (!resv) dma_resv_unlock(bo->base.resv);
err_put:
    ttm_bo_put(bo);
    return ret;
}

int ttm_bo_init_validate(struct ttm_device *bdev, struct ttm_buffer_object *bo, enum ttm_bo_type type,
                         struct ttm_placement *placement, u32 alignment, bool interruptible, struct sg_table *sg,
                         struct dma_resv *resv, void (*destroy)(struct ttm_buffer_object *))
{
    struct ttm_operation_ctx ctx = {.interruptible = interruptible, .no_wait_gpu = false};
    int ret = ttm_bo_init_reserved(bdev, bo, type, placement, alignment, &ctx, sg, resv, destroy);
    if (ret) return ret;
    if (!resv) ttm_bo_unreserve(bo);
    return 0;
}

static void bo_cleanup_memtype_use(struct ttm_buffer_object *bo)
{
    if (bo->bdev->funcs->delete_mem_notify) bo->bdev->funcs->delete_mem_notify(bo);
    ttm_bo_tt_destroy(bo);
    ttm_resource_free(bo, &bo->resource);
}

static void bo_release(struct kref *kref)
{
    struct ttm_buffer_object *bo = container_of(kref, struct ttm_buffer_object, kref);
    struct ttm_device *bdev = bo->bdev;
    WARN_ON_ONCE(bo->pin_count);
    if (!bo->deleted) {
        if (bdev->funcs->release_notify) bdev->funcs->release_notify(bo);
        ciuki_radeon_kms_revoke(&bo->base, NULL);
        drm_vma_offset_remove(bdev->vma_manager, &bo->base.vma_node);
        ttm_mem_io_free(bdev, bo->resource);
        if (!dma_resv_test_signaled(bo->base.resv, DMA_RESV_USAGE_BOOKKEEP) || !dma_resv_trylock(bo->base.resv)) {
            /* The object is not idle: resurrect it for delayed destroy. */
            bo->deleted = true;
            if (bo->pin_count) { bo->pin_count = 0; ttm_bo_move_to_lru_tail(bo); }
            kref_init(&bo->kref);
            list_add_tail(&bo->ddestroy, &bdev->ddestroy);
            ciuki_radeon_kms_adapter.bo_delayed++;
            schedule_delayed_work(&bdev->wq, TTM_BO_DELAY);
            return;
        }
        bo_cleanup_memtype_use(bo);
        dma_resv_unlock(bo->base.resv);
    }
    ciuki_radeon_kms_adapter.bo_live--;
    bo->destroy(bo);
}

void ttm_bo_put(struct ttm_buffer_object *bo) { kref_put(&bo->kref, bo_release); }

/* ttm_bo_delayed_delete: objects whose fences signalled are destroyed;
 * remove_all waits for each (bounded) and keeps a still-busy one (a failed
 * idle proof retains the memory). Returns true when the list is empty. */
bool ciuki_radeon_kms_ttm_flush(struct ttm_device *bdev, bool remove_all)
{
    struct ttm_buffer_object *bo, *tmp;
    list_for_each_entry_safe(bo, tmp, &bdev->ddestroy, ddestroy) {
        if (remove_all && ttm_bo_wait(bo, false, false)) continue;
        if (!dma_resv_test_signaled(bo->base.resv, DMA_RESV_USAGE_BOOKKEEP)) continue;
        if (!dma_resv_trylock(bo->base.resv)) continue;
        list_del_init(&bo->ddestroy);
        ciuki_radeon_kms_adapter.bo_delayed--;
        bo_cleanup_memtype_use(bo);
        dma_resv_unlock(bo->base.resv);
        kref_put(&bo->kref, bo_release);
    }
    return list_empty(&bdev->ddestroy);
}

static void device_delayed_workqueue(struct work_struct *work)
{
    struct ttm_device *bdev = container_of(to_delayed_work(work), struct ttm_device, wq);
    if (!ciuki_radeon_kms_ttm_flush(bdev, false)) schedule_delayed_work(&bdev->wq, TTM_BO_DELAY);
}

int ttm_bo_lock_delayed_workqueue(struct ttm_device *bdev) { return cancel_delayed_work_sync(&bdev->wq); }

void ttm_bo_unlock_delayed_workqueue(struct ttm_device *bdev, int resched)
{
    if (resched) schedule_delayed_work(&bdev->wq, TTM_BO_DELAY);
}

/* ---- ttm_device.c ----------------------------------------------------------- */
int ttm_device_init(struct ttm_device *bdev, struct ttm_device_funcs *funcs, struct device *dev,
                    struct address_space *mapping, struct drm_vma_offset_manager *vma_manager, bool use_dma_alloc,
                    bool use_dma32)
{
    struct ttm_resource_manager *man = &bdev->sysman;
    if (WARN_ON(vma_manager == NULL)) return -EINVAL;
    bdev->funcs = funcs;
    /* ttm_sys_man_init */
    man->use_tt = true;
    man->func = &sys_func;
    ttm_resource_manager_init(man, bdev, 0);
    ttm_set_driver_manager(bdev, TTM_PL_SYSTEM, man);
    ttm_resource_manager_set_used(man, true);
    /* ttm_pool_init */
    bdev->pool.dev = dev;
    bdev->pool.use_dma_alloc = use_dma_alloc;
    bdev->pool.use_dma32 = use_dma32;
    bdev->pool.pages = 0;
    bdev->vma_manager = vma_manager;
    INIT_DELAYED_WORK(&bdev->wq, device_delayed_workqueue);
    spin_lock_init(&bdev->lru_lock);
    INIT_LIST_HEAD(&bdev->ddestroy);
    INIT_LIST_HEAD(&bdev->pinned);
    INIT_LIST_HEAD(&bdev->device_list);
    bdev->dev_mapping = mapping;
    return 0;
}

void ttm_device_fini(struct ttm_device *bdev)
{
    struct ttm_resource_manager *man = ttm_manager_type(bdev, TTM_PL_SYSTEM);
    ttm_resource_manager_set_used(man, false);
    ttm_set_driver_manager(bdev, TTM_PL_SYSTEM, NULL);
    cancel_delayed_work_sync(&bdev->wq);
    if (!ciuki_radeon_kms_ttm_flush(bdev, true)) pr_err("[TTM] delayed destroy list not idle at device fini\n");
    WARN_ON(bdev->pool.pages);
}

/* ---- ttm_execbuf_util.c ------------------------------------------------------- */
static void eu_backoff_reverse(struct list_head *list, struct ttm_validate_buffer *entry)
{
    list_for_each_entry_continue_reverse(entry, list, head) dma_resv_unlock(entry->bo->base.resv);
}

void ttm_eu_backoff_reservation(struct ww_acquire_ctx *ticket, struct list_head *list)
{
    struct ttm_validate_buffer *entry;
    if (list_empty(list)) return;
    list_for_each_entry(entry, list, head) {
        ttm_bo_move_to_lru_tail_unlocked(entry->bo);
        dma_resv_unlock(entry->bo->base.resv);
    }
    if (ticket) ww_acquire_fini(ticket);
}

int ttm_eu_reserve_buffers(struct ww_acquire_ctx *ticket, struct list_head *list, bool intr, struct list_head *dups)
{
    struct ttm_validate_buffer *entry;
    int ret;
    if (list_empty(list)) return 0;
    if (ticket) ww_acquire_init(ticket, &reservation_ww_class);
    list_for_each_entry(entry, list, head) {
        struct ttm_buffer_object *bo = entry->bo;
        unsigned int num_fences;
        ret = ttm_bo_reserve(bo, intr, (ticket == NULL), ticket);
        if (ret == -EALREADY && dups) {
            struct ttm_validate_buffer *safe = entry;
            entry = list_prev_entry(entry, head);
            list_del(&safe->head);
            list_add(&safe->head, dups);
            continue;
        }
        num_fences = max(entry->num_shared, 1u);
        if (!ret) {
            ret = dma_resv_reserve_fences(bo->base.resv, num_fences);
            if (!ret) continue;
        }
        /* One kernel thread holds the module: a reservation can only fail
         * here on a lock this request already holds or on memory. */
        eu_backoff_reverse(list, entry);
        if (ticket) { ww_acquire_done(ticket); ww_acquire_fini(ticket); }
        return ret;
    }
    return 0;
}

void ttm_eu_fence_buffer_objects(struct ww_acquire_ctx *ticket, struct list_head *list, struct dma_fence *fence)
{
    struct ttm_validate_buffer *entry;
    if (list_empty(list)) return;
    list_for_each_entry(entry, list, head) {
        struct ttm_buffer_object *bo = entry->bo;
        dma_resv_add_fence(bo->base.resv, fence, entry->num_shared ? DMA_RESV_USAGE_READ : DMA_RESV_USAGE_WRITE);
        ttm_bo_move_to_lru_tail_unlocked(bo);
        dma_resv_unlock(bo->base.resv);
    }
    if (ticket) ww_acquire_fini(ticket);
}

/* ---- ttm_bo_vm.c, drm_gem_ttm_helper.c: Linux VM fault paths. CiukiOS maps
 * objects through radeon_kms_map (decision D3); a Linux vma never exists. -- */
vm_fault_t ttm_bo_vm_reserve(struct ttm_buffer_object *bo, struct vm_fault *vmf) { (void)bo; (void)vmf; return VM_FAULT_SIGBUS; }
vm_fault_t ttm_bo_vm_fault_reserved(struct vm_fault *vmf, pgprot_t prot, pgoff_t num_prefault)
{ (void)vmf; (void)prot; (void)num_prefault; return VM_FAULT_SIGBUS; }
vm_fault_t ttm_bo_vm_fault(struct vm_fault *vmf) { (void)vmf; return VM_FAULT_SIGBUS; }
void ttm_bo_vm_open(struct vm_area_struct *vma) { (void)vma; }
void ttm_bo_vm_close(struct vm_area_struct *vma) { (void)vma; }
int ttm_bo_vm_access(struct vm_area_struct *vma, unsigned long addr, void *buf, int len, int write)
{ (void)vma; (void)addr; (void)buf; (void)len; (void)write; return -EIO; }
int drm_gem_ttm_mmap(struct drm_gem_object *gem, struct vm_area_struct *vma) { (void)gem; (void)vma; return -EOPNOTSUPP; }
int drm_gem_ttm_vmap(struct drm_gem_object *gem, struct iosys_map *map) { (void)gem; (void)map; return -EOPNOTSUPP; }
void drm_gem_ttm_vunmap(struct drm_gem_object *gem, struct iosys_map *map) { (void)gem; (void)map; }
