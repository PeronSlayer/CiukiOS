/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 2-3: the TTM declarations of the thin adapter ../ttm.c.
 * Round 2 wrote them family-local; round 3 keeps them over the shared
 * layer's headers (struct drm_gem_object, dma_resv, ww_mutex, the VM
 * declarations of <ciuki_linuxdrm.h>) until fx-gpuplat round 3 compiles
 * drivers/gpu/drm/ttm once (gpu-platform-complete.md 4.4), when this header
 * and ../ttm.c are removed in favour of the vendored include/drm/ttm/. */
#ifndef CIUKI_RADEON_KMS_TTM_H
#define CIUKI_RADEON_KMS_TTM_H
#include <drm/drm_gem.h>
#include <drm/drm_vma_manager.h>
#include <linux/dma-resv.h>
#include <linux/iosys-map.h>
/* ---- TTM (include/drm/ttm/ttm_placement.h, ttm_resource.h, ttm_tt.h,
 * ttm_pool.h, ttm_device.h, ttm_bo_api.h, ttm_bo_driver.h,
 * ttm_range_manager.h, ttm_execbuf_util.h of Linux v6.1.100). Structure
 * and member names as upstream, reduced to what radeon and the thin adapter
 * (../ttm.c, fx-r300 round 2) use; the upstream static inlines are kept
 * inline. The function bodies are the thin adapter until fx-gpuplat
 * compiles drivers/gpu/drm/ttm/ once (gpu-platform-complete.md 4.4). ---- */
struct ttm_operation_ctx {
    bool interruptible, no_wait_gpu, gfp_retry_mayfail, allow_res_evict, force_alloc;
    struct dma_resv *resv;
    u64 bytes_moved;
};
#define TTM_PL_SYSTEM 0
#define TTM_PL_TT 1
#define TTM_PL_VRAM 2
#define TTM_PL_PRIV 3
#define TTM_PL_FLAG_CONTIGUOUS (1 << 0)
#define TTM_PL_FLAG_TOPDOWN (1 << 1)
#define TTM_PL_FLAG_TEMPORARY (1 << 2)
#define TTM_NUM_MEM_TYPES 8
#define TTM_MAX_BO_PRIORITY 4U
enum ttm_caching { ttm_uncached, ttm_write_combined, ttm_cached };
#define TTM_NUM_CACHING_TYPES 3
struct ttm_place { unsigned fpfn; unsigned lpfn; u32 mem_type; u32 flags; };
struct ttm_placement { unsigned num_placement; const struct ttm_place *placement; unsigned num_busy_placement; const struct ttm_place *busy_placement; };
struct ttm_bus_placement { void *addr; phys_addr_t offset; bool is_iomem; enum ttm_caching caching; };
struct ttm_buffer_object;
struct ttm_device;
struct ttm_resource {
    unsigned long start;
    unsigned long num_pages;
    u32 mem_type;
    u32 placement;
    struct ttm_bus_placement bus;
    struct ttm_buffer_object *bo;
    struct list_head lru;
};
struct ttm_resource_manager;
struct ttm_resource_manager_func {
    int (*alloc)(struct ttm_resource_manager *man, struct ttm_buffer_object *bo, const struct ttm_place *place,
                 struct ttm_resource **res);
    void (*free)(struct ttm_resource_manager *man, struct ttm_resource *res);
};
struct ttm_resource_manager {
    bool use_type;
    bool use_tt;
    struct ttm_device *bdev;
    u64 size;
    const struct ttm_resource_manager_func *func;
    spinlock_t move_lock;
    struct dma_fence *move;
    struct list_head lru[TTM_MAX_BO_PRIORITY];
    u64 usage;
};
static inline bool ttm_resource_manager_used(struct ttm_resource_manager *man) { return man->use_type; }
static inline void ttm_resource_manager_set_used(struct ttm_resource_manager *man, bool used) { man->use_type = used; }
u64 ttm_resource_manager_usage(struct ttm_resource_manager *man);
int ttm_resource_manager_evict_all(struct ttm_device *bdev, struct ttm_resource_manager *man);
void ttm_resource_manager_init(struct ttm_resource_manager *man, struct ttm_device *bdev, u64 size);
int ttm_resource_alloc(struct ttm_buffer_object *bo, const struct ttm_place *place, struct ttm_resource **res);
void ttm_resource_free(struct ttm_buffer_object *bo, struct ttm_resource **res);
bool ttm_resource_compat(struct ttm_resource *res, struct ttm_placement *placement);
struct drm_printer;
void ttm_resource_manager_debug(struct ttm_resource_manager *man, struct drm_printer *p);
#define TTM_TT_FLAG_SWAPPED (1 << 0)
#define TTM_TT_FLAG_ZERO_ALLOC (1 << 1)
#define TTM_TT_FLAG_EXTERNAL (1 << 2)
#define TTM_TT_FLAG_EXTERNAL_MAPPABLE (1 << 3)
#define TTM_TT_FLAG_PRIV_POPULATED (1U << 31)
struct ttm_tt {
    struct page **pages;
    u32 page_flags;
    u32 num_pages;
    struct sg_table *sg;
    dma_addr_t *dma_address;
    struct file *swap_storage;
    enum ttm_caching caching;
};
static inline bool ttm_tt_is_populated(struct ttm_tt *tt) { return tt->page_flags & TTM_TT_FLAG_PRIV_POPULATED; }
int ttm_tt_create(struct ttm_buffer_object *bo, bool zero_alloc);
int ttm_tt_init(struct ttm_tt *ttm, struct ttm_buffer_object *bo, u32 page_flags, enum ttm_caching caching,
                unsigned long extra_pages);
int ttm_sg_tt_init(struct ttm_tt *ttm_dma, struct ttm_buffer_object *bo, u32 page_flags, enum ttm_caching caching);
void ttm_tt_fini(struct ttm_tt *ttm);
void ttm_tt_destroy(struct ttm_device *bdev, struct ttm_tt *ttm);
int ttm_tt_populate(struct ttm_device *bdev, struct ttm_tt *ttm, struct ttm_operation_ctx *ctx);
void ttm_tt_unpopulate(struct ttm_device *bdev, struct ttm_tt *ttm);
/* ttm_pool.h: one pool per device. The adapter backs a ttm_tt with one
 * pinned, physically contiguous DMA block (the r128/R100 ports' page pools
 * do the same); pages counts the pages it handed out. */
struct ttm_pool { struct device *dev; bool use_dma_alloc; bool use_dma32; unsigned long pages; };
int ttm_pool_alloc(struct ttm_pool *pool, struct ttm_tt *tt, struct ttm_operation_ctx *ctx);
void ttm_pool_free(struct ttm_pool *pool, struct ttm_tt *tt);
int ttm_pool_debugfs(struct ttm_pool *pool, struct seq_file *m);
struct ttm_device_funcs {
    struct ttm_tt *(*ttm_tt_create)(struct ttm_buffer_object *bo, u32 page_flags);
    int (*ttm_tt_populate)(struct ttm_device *bdev, struct ttm_tt *ttm, struct ttm_operation_ctx *ctx);
    void (*ttm_tt_unpopulate)(struct ttm_device *bdev, struct ttm_tt *ttm);
    void (*ttm_tt_destroy)(struct ttm_device *bdev, struct ttm_tt *ttm);
    bool (*eviction_valuable)(struct ttm_buffer_object *bo, const struct ttm_place *place);
    void (*evict_flags)(struct ttm_buffer_object *bo, struct ttm_placement *placement);
    int (*move)(struct ttm_buffer_object *bo, bool evict, struct ttm_operation_ctx *ctx, struct ttm_resource *new_mem,
                struct ttm_place *hop);
    void (*delete_mem_notify)(struct ttm_buffer_object *bo);
    void (*swap_notify)(struct ttm_buffer_object *bo);
    int (*io_mem_reserve)(struct ttm_device *bdev, struct ttm_resource *mem);
    void (*io_mem_free)(struct ttm_device *bdev, struct ttm_resource *mem);
    unsigned long (*io_mem_pfn)(struct ttm_buffer_object *bo, unsigned long page_offset);
    int (*access_memory)(struct ttm_buffer_object *bo, unsigned long offset, void *buf, int len, int write);
    void (*release_notify)(struct ttm_buffer_object *bo);
};
struct ttm_device {
    struct list_head device_list;
    struct ttm_device_funcs *funcs;
    struct ttm_resource_manager sysman;
    struct ttm_resource_manager *man_drv[TTM_NUM_MEM_TYPES];
    struct drm_vma_offset_manager *vma_manager;
    struct ttm_pool pool;
    spinlock_t lru_lock;
    struct list_head ddestroy;
    struct list_head pinned;
    struct address_space *dev_mapping;
    struct delayed_work wq;
};
static inline struct ttm_resource_manager *ttm_manager_type(struct ttm_device *bdev, int mem_type)
{ return bdev->man_drv[mem_type]; }
static inline void ttm_set_driver_manager(struct ttm_device *bdev, int type, struct ttm_resource_manager *manager)
{ bdev->man_drv[type] = manager; }
int ttm_device_init(struct ttm_device *bdev, struct ttm_device_funcs *funcs, struct device *dev,
                    struct address_space *mapping, struct drm_vma_offset_manager *vma_manager, bool use_dma_alloc,
                    bool use_dma32);
void ttm_device_fini(struct ttm_device *bdev);
int ttm_range_man_init_nocheck(struct ttm_device *bdev, unsigned type, bool use_tt, unsigned long p_size);
int ttm_range_man_fini_nocheck(struct ttm_device *bdev, unsigned type);
static inline int ttm_range_man_init(struct ttm_device *bdev, unsigned int type, bool use_tt, unsigned long p_size)
{ return ttm_range_man_init_nocheck(bdev, type, use_tt, p_size); }
static inline int ttm_range_man_fini(struct ttm_device *bdev, unsigned int type)
{ return ttm_range_man_fini_nocheck(bdev, type); }
enum ttm_bo_type { ttm_bo_type_device, ttm_bo_type_kernel, ttm_bo_type_sg };
struct ttm_lru_bulk_move;
struct ttm_buffer_object {
    struct drm_gem_object base;
    struct ttm_device *bdev;
    enum ttm_bo_type type;
    u32 page_alignment;
    void (*destroy)(struct ttm_buffer_object *);
    struct kref kref;
    struct ttm_resource *resource;
    struct ttm_tt *ttm;
    bool deleted;
    struct ttm_lru_bulk_move *bulk_move;
    unsigned priority;
    unsigned pin_count;
    struct list_head ddestroy;
    struct sg_table *sg;
};
struct ttm_bo_kmap_obj {
    void *virtual;
    struct page *page;
    enum { ttm_bo_map_iomap = 1 | 0x80, ttm_bo_map_vmap = 2, ttm_bo_map_kmap = 3, ttm_bo_map_premapped = 4 | 0x80 } bo_kmap_type;
    struct ttm_buffer_object *bo;
};
static inline void *ttm_kmap_obj_virtual(struct ttm_bo_kmap_obj *map, bool *is_iomem)
{ *is_iomem = !!(map->bo_kmap_type & 0x80); return map->virtual; }
static inline void ttm_bo_get(struct ttm_buffer_object *bo) { kref_get(&bo->kref); }
static inline struct ttm_buffer_object *ttm_bo_get_unless_zero(struct ttm_buffer_object *bo)
{ return kref_get_unless_zero(&bo->kref) ? bo : NULL; }
int ttm_bo_wait(struct ttm_buffer_object *bo, bool interruptible, bool no_wait);
static inline int ttm_bo_wait_ctx(struct ttm_buffer_object *bo, struct ttm_operation_ctx *ctx)
{ return ttm_bo_wait(bo, ctx->interruptible, ctx->no_wait_gpu); }
int ttm_bo_validate(struct ttm_buffer_object *bo, struct ttm_placement *placement, struct ttm_operation_ctx *ctx);
void ttm_bo_put(struct ttm_buffer_object *bo);
void ttm_bo_move_to_lru_tail(struct ttm_buffer_object *bo);
int ttm_bo_lock_delayed_workqueue(struct ttm_device *bdev);
void ttm_bo_unlock_delayed_workqueue(struct ttm_device *bdev, int resched);
bool ttm_bo_eviction_valuable(struct ttm_buffer_object *bo, const struct ttm_place *place);
int ttm_bo_init_reserved(struct ttm_device *bdev, struct ttm_buffer_object *bo, enum ttm_bo_type type,
                         struct ttm_placement *placement, u32 alignment, struct ttm_operation_ctx *ctx,
                         struct sg_table *sg, struct dma_resv *resv, void (*destroy)(struct ttm_buffer_object *));
int ttm_bo_init_validate(struct ttm_device *bdev, struct ttm_buffer_object *bo, enum ttm_bo_type type,
                         struct ttm_placement *placement, u32 alignment, bool interruptible, struct sg_table *sg,
                         struct dma_resv *resv, void (*destroy)(struct ttm_buffer_object *));
int ttm_bo_kmap(struct ttm_buffer_object *bo, unsigned long start_page, unsigned long num_pages, struct ttm_bo_kmap_obj *map);
void ttm_bo_kunmap(struct ttm_bo_kmap_obj *map);
void ttm_bo_pin(struct ttm_buffer_object *bo);
void ttm_bo_unpin(struct ttm_buffer_object *bo);
int ttm_bo_mem_space(struct ttm_buffer_object *bo, struct ttm_placement *placement, struct ttm_resource **mem,
                     struct ttm_operation_ctx *ctx);
void ttm_bo_unmap_virtual(struct ttm_buffer_object *bo);
int ttm_mem_io_reserve(struct ttm_device *bdev, struct ttm_resource *mem);
void ttm_mem_io_free(struct ttm_device *bdev, struct ttm_resource *mem);
int ttm_bo_move_memcpy(struct ttm_buffer_object *bo, struct ttm_operation_ctx *ctx, struct ttm_resource *new_mem);
int ttm_bo_move_accel_cleanup(struct ttm_buffer_object *bo, struct dma_fence *fence, bool evict, bool pipeline,
                              struct ttm_resource *new_mem);
void ttm_bo_move_sync_cleanup(struct ttm_buffer_object *bo, struct ttm_resource *new_mem);
int ttm_bo_pipeline_gutting(struct ttm_buffer_object *bo);
void ttm_bo_tt_destroy(struct ttm_buffer_object *bo);
/* ttm_bo_driver.h static inlines, as upstream */
static inline int ttm_bo_reserve(struct ttm_buffer_object *bo, bool interruptible, bool no_wait, struct ww_acquire_ctx *ticket)
{
    int ret;
    if (no_wait) {
        if (WARN_ON(ticket)) return -EBUSY;
        return dma_resv_trylock(bo->base.resv) ? 0 : -EBUSY;
    }
    ret = interruptible ? dma_resv_lock_interruptible(bo->base.resv, ticket) : dma_resv_lock(bo->base.resv, ticket);
    return ret == -EINTR ? -ERESTARTSYS : ret;
}
static inline void ttm_bo_move_to_lru_tail_unlocked(struct ttm_buffer_object *bo)
{ spin_lock(&bo->bdev->lru_lock); ttm_bo_move_to_lru_tail(bo); spin_unlock(&bo->bdev->lru_lock); }
static inline void ttm_bo_assign_mem(struct ttm_buffer_object *bo, struct ttm_resource *new_mem)
{ WARN_ON(bo->resource); bo->resource = new_mem; }
static inline void ttm_bo_move_null(struct ttm_buffer_object *bo, struct ttm_resource *new_mem)
{ ttm_resource_free(bo, &bo->resource); ttm_bo_assign_mem(bo, new_mem); }
static inline void ttm_bo_unreserve(struct ttm_buffer_object *bo)
{ ttm_bo_move_to_lru_tail_unlocked(bo); dma_resv_unlock(bo->base.resv); }
/* Linux VM fault paths (ttm_bo_vm.c, drm_gem_ttm_helper.c): CiukiOS maps
 * buffer objects through ../gem.c (decision D3), never through a Linux vma. */
#ifndef VM_FAULT_OOM
#define VM_FAULT_OOM 0x000001
#define VM_FAULT_SIGBUS 0x000002
#define VM_FAULT_NOPAGE 0x000100
#define VM_FAULT_RETRY 0x000400
#endif
#define TTM_BO_VM_NUM_PREFAULT 16
vm_fault_t ttm_bo_vm_reserve(struct ttm_buffer_object *bo, struct vm_fault *vmf);
vm_fault_t ttm_bo_vm_fault_reserved(struct vm_fault *vmf, pgprot_t prot, pgoff_t num_prefault);
vm_fault_t ttm_bo_vm_fault(struct vm_fault *vmf);
void ttm_bo_vm_open(struct vm_area_struct *vma);
void ttm_bo_vm_close(struct vm_area_struct *vma);
int ttm_bo_vm_access(struct vm_area_struct *vma, unsigned long addr, void *buf, int len, int write);
int drm_gem_ttm_mmap(struct drm_gem_object *gem, struct vm_area_struct *vma);
int drm_gem_ttm_vmap(struct drm_gem_object *gem, struct iosys_map *map);
void drm_gem_ttm_vunmap(struct drm_gem_object *gem, struct iosys_map *map);
/* ttm_execbuf_util.h */
struct ttm_validate_buffer { struct list_head head; struct ttm_buffer_object *bo; unsigned int num_shared; };
int ttm_eu_reserve_buffers(struct ww_acquire_ctx *ticket, struct list_head *list, bool intr, struct list_head *dups);
void ttm_eu_backoff_reservation(struct ww_acquire_ctx *ticket, struct list_head *list);
void ttm_eu_fence_buffer_objects(struct ww_acquire_ctx *ticket, struct list_head *list, struct dma_fence *fence);
/* ttm_tt.h AGP backend: CONFIG_AGP is not set (radeon.agpmode=-1). */
#endif
