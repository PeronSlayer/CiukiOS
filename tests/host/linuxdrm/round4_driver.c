/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4, host tests only: "ciukimap", a Linux 6.1 TTM module
 * written as radeon/nouveau write their buffer objects, compiled against
 * the shared layer's headers exactly as a whole module is: GEM objects
 * with handles and fake mmap offsets (drm_gem_create_mmap_offset), the
 * GEM mmap path of drm_gem_ttm_helper.c (drm_gem_ttm_mmap: ttm_bo_mmap_obj,
 * the TTM fault handler ttm_bo_vm_fault), vmap through ttm_bo_vmap
 * (drm_gem_ttm_vmap), and a TTM device with VRAM in the owner's 3D heap
 * (BAR 0) and a GART-like TT. Moves are TTM's own (ttm_bo_move_memcpy,
 * ttm_bo_move_null), so every move revokes the object's client mappings
 * through ttm_bo_unmap_virtual -> drm_vma_node_unmap (doc 13.1). */
#include <ciuki_linuxdrm.h>
#include <linux/dma-resv.h>
#include <linux/iosys-map.h>
#include <drm/drm_drv.h>
#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_managed.h>
#include <drm/drm_vma_manager.h>
#include <drm/ttm/ttm_bo_api.h>
#include <drm/ttm/ttm_bo_driver.h>
#include <drm/ttm/ttm_device.h>
#include <drm/ttm/ttm_placement.h>
#include <drm/ttm/ttm_range_manager.h>
#include <drm/ttm/ttm_tt.h>
#include "linuxdrm.h"
#include "ciukimap_drm.h"

#define GART_PAGES 2048u
struct r4_dev {
    struct drm_device drm;
    struct ttm_device bdev;
    const struct linuxdrm_owner *owner;
    dma_addr_t gart[GART_PAGES];
    unsigned objects, destroyed, moves, memcpy_moves;
};
static struct r4_dev *r4;
struct r4_bo { struct ttm_buffer_object tbo; enum ttm_caching caching; bool io_cached; };

static struct ttm_tt *r4_tt_create(struct ttm_buffer_object *bo, uint32_t page_flags)
{
    struct r4_bo *b = container_of(bo, struct r4_bo, tbo);
    struct ttm_tt *tt = kzalloc(sizeof(*tt), GFP_KERNEL);
    if (!tt) return NULL;
    if (ttm_sg_tt_init(tt, bo, page_flags, b->caching)) { kfree(tt); return NULL; }
    return tt;
}
static void r4_tt_destroy(struct ttm_device *bdev, struct ttm_tt *tt) { (void)bdev; ttm_tt_fini(tt); kfree(tt); }

static const struct ttm_place place_vram = { .mem_type = TTM_PL_VRAM };
static const struct ttm_place place_tt = { .mem_type = TTM_PL_TT };
static const struct ttm_place place_sys = { .mem_type = TTM_PL_SYSTEM };
static struct ttm_placement placement_of(const struct ttm_place *p) { struct ttm_placement pl = { 1, p, 1, p }; return pl; }
static void r4_evict_flags(struct ttm_buffer_object *bo, struct ttm_placement *placement)
{
    *placement = placement_of(bo->resource->mem_type == TTM_PL_VRAM ? &place_tt : &place_sys);
}

static int r4_move(struct ttm_buffer_object *bo, bool evict, struct ttm_operation_ctx *ctx,
                   struct ttm_resource *new_mem, struct ttm_place *hop)
{
    struct ttm_resource *old = bo->resource;
    (void)evict; (void)hop;
    r4->moves++;
    if (new_mem->mem_type == TTM_PL_TT) {
        struct ttm_tt *tt = bo->ttm;
        int r = ttm_tt_populate(bo->bdev, tt, ctx);
        if (r) return r;
        if (new_mem->start + tt->num_pages > GART_PAGES) return -EINVAL;
        for (u32 i = 0; i < tt->num_pages; i++) r4->gart[new_mem->start + i] = tt->dma_address[i];
    }
    if (old && old->mem_type == TTM_PL_TT)
        for (u32 i = 0; i < old->num_pages && old->start + i < GART_PAGES; i++) r4->gart[old->start + i] = 0;
    if (!old || (old->mem_type == TTM_PL_SYSTEM && !bo->ttm) ||
        (old->mem_type == TTM_PL_SYSTEM && new_mem->mem_type == TTM_PL_TT) ||
        (old->mem_type == TTM_PL_TT && new_mem->mem_type == TTM_PL_SYSTEM)) {
        ttm_bo_move_null(bo, new_mem);
        return 0;
    }
    r4->memcpy_moves++;
    return ttm_bo_move_memcpy(bo, ctx, new_mem);
}

static int r4_io_mem_reserve(struct ttm_device *bdev, struct ttm_resource *mem)
{
    (void)bdev;
    if (mem->mem_type != TTM_PL_VRAM) return 0;
    mem->bus.offset = (u64)r4->owner->bar[0] + r4->owner->vram_first + ((u64)mem->start << PAGE_SHIFT);
    mem->bus.is_iomem = true;
    /* As radeon_ttm.c 288-295 and nouveau_bo.c 1129-1139: VRAM write-combined
     * (round 6, test only: CIUKIMAP_IOCACHED asks for a cached I/O mapping,
     * which the layer must refuse). */
    struct r4_bo *b = mem->bo ? container_of(mem->bo, struct r4_bo, tbo) : NULL;
    mem->bus.caching = b && b->io_cached ? ttm_cached : ttm_write_combined;
    return 0;
}

static struct ttm_device_funcs r4_ttm_funcs = {
    .ttm_tt_create = r4_tt_create, .ttm_tt_destroy = r4_tt_destroy, .eviction_valuable = ttm_bo_eviction_valuable,
    .evict_flags = r4_evict_flags, .move = r4_move, .io_mem_reserve = r4_io_mem_reserve,
};

/* ---- GEM objects (drm_gem_ttm_helper.c v6.1.100, as a module carries it) */
static void r4_gem_free(struct drm_gem_object *obj) { ttm_bo_put(container_of(obj, struct ttm_buffer_object, base)); }
static int r4_gem_mmap(struct drm_gem_object *obj, struct vm_area_struct *vma)
{
    struct ttm_buffer_object *bo = container_of(obj, struct ttm_buffer_object, base);
    int ret = ttm_bo_mmap_obj(vma, bo);
    if (ret < 0) return ret;
    /* ttm has its own object refcounting: drop the GEM reference
     * (drm_gem_ttm_mmap). */
    drm_gem_object_put(obj);
    return 0;
}
static int r4_gem_vmap(struct drm_gem_object *obj, struct iosys_map *map)
{ return ttm_bo_vmap(container_of(obj, struct ttm_buffer_object, base), map); }
static void r4_gem_vunmap(struct drm_gem_object *obj, struct iosys_map *map)
{ ttm_bo_vunmap(container_of(obj, struct ttm_buffer_object, base), map); }
static const struct drm_gem_object_funcs r4_gem_funcs = {
    .free = r4_gem_free, .mmap = r4_gem_mmap, .vmap = r4_gem_vmap, .vunmap = r4_gem_vunmap,
};

static void r4_bo_destroy(struct ttm_buffer_object *tbo)
{
    struct r4_bo *bo = container_of(tbo, struct r4_bo, tbo);
    drm_gem_object_release(&tbo->base);
    kfree(bo);
    r4->destroyed++;
}

static const struct ttm_place *place_of(u32 domain)
{
    return domain == CIUKIMAP_VRAM ? &place_vram : domain == CIUKIMAP_TT ? &place_tt : &place_sys;
}

static int create_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukimap_create *a = data;
    u32 domain = a->domain & 0xffu;
    if (!a->size || a->size > (64u << 20) || domain > CIUKIMAP_VRAM || (a->domain & ~0x3ffu)) return -EINVAL;
    struct r4_bo *bo = kzalloc(sizeof(*bo), GFP_KERNEL);
    if (!bo) return -ENOMEM;
    bo->caching = (a->domain & CIUKIMAP_WC) ? ttm_write_combined : ttm_cached;
    bo->io_cached = (a->domain & CIUKIMAP_IOCACHED) != 0;
    bo->tbo.base.funcs = &r4_gem_funcs;
    drm_gem_private_object_init(dev, &bo->tbo.base, PAGE_ALIGN(a->size));
    struct ttm_placement pl = placement_of(place_of(domain));
    int ret = ttm_bo_init_validate(&r4->bdev, &bo->tbo, ttm_bo_type_device, &pl, 0, true, NULL, NULL, r4_bo_destroy);
    if (ret) return ret;                          /* destroy freed it */
    r4->objects++;
    ret = drm_gem_create_mmap_offset(&bo->tbo.base);
    if (!ret) ret = drm_gem_handle_create(file, &bo->tbo.base, &a->handle);
    if (!ret) a->offset = drm_vma_node_offset_addr(&bo->tbo.base.vma_node);
    drm_gem_object_put(&bo->tbo.base);           /* the handle holds it */
    return ret;
}

static int move_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukimap_move *a = data;
    (void)dev;
    if (a->domain > CIUKIMAP_VRAM) return -EINVAL;
    struct drm_gem_object *obj = drm_gem_object_lookup(file, a->handle);
    if (!obj) return -ENOENT;
    struct ttm_buffer_object *tbo = container_of(obj, struct ttm_buffer_object, base);
    struct ttm_operation_ctx ctx = { .interruptible = true, .no_wait_gpu = false };
    struct ttm_placement pl = placement_of(place_of(a->domain));
    int ret = ttm_bo_reserve(tbo, true, false, NULL);
    if (!ret) {
        ret = ttm_bo_validate(tbo, &pl, &ctx);
        ttm_bo_unreserve(tbo);
    }
    drm_gem_object_put(obj);
    return ret;
}

static int peek_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukimap_peek *a = data;
    (void)dev;
    struct drm_gem_object *obj = drm_gem_object_lookup(file, a->handle);
    if (!obj) return -ENOENT;
    struct ttm_buffer_object *tbo = container_of(obj, struct ttm_buffer_object, base);
    int ret = (a->offset & 3) || a->offset >= obj->size ? -EINVAL : ttm_bo_reserve(tbo, true, false, NULL);
    if (!ret) {
        struct ttm_bo_kmap_obj map;
        bool iomem;
        ret = ttm_bo_kmap(tbo, a->offset >> PAGE_SHIFT, 1, &map);
        if (!ret) {
            u32 *w = (u32 *)((char *)ttm_kmap_obj_virtual(&map, &iomem) + (a->offset & (PAGE_SIZE - 1)));
            if (a->write) *w = a->value; else a->value = *w;
            ttm_bo_kunmap(&map);
        }
        ttm_bo_unreserve(tbo);
    }
    drm_gem_object_put(obj);
    return ret;
}

static int info_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukimap_info *a = data;
    (void)dev; (void)file;
    a->objects = r4->objects; a->destroyed = r4->destroyed; a->moves = r4->moves; a->memcpy_moves = r4->memcpy_moves;
    return 0;
}

static const struct drm_ioctl_desc ciukimap_ioctls[] = {
    DRM_IOCTL_DEF_DRV(CIUKIMAP_CREATE, create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKIMAP_MOVE, move_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKIMAP_PEEK, peek_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKIMAP_INFO, info_ioctl, DRM_RENDER_ALLOW),
};
DEFINE_DRM_GEM_FOPS(ciukimap_fops);

static const struct drm_driver ciukimap_driver = {
    .driver_features = DRIVER_GEM | DRIVER_RENDER,
    .ioctls = ciukimap_ioctls, .num_ioctls = ARRAY_SIZE(ciukimap_ioctls), .fops = &ciukimap_fops,
    .name = "ciukimap", .desc = "round 4 mapping test", .date = "20261125", .major = 1, .minor = 0,
};

static int r4_probe(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner)
{
    struct device *parent = linuxdrm_parent_device(ldev);
    struct r4_dev *d = devm_drm_dev_alloc(parent, &ciukimap_driver, struct r4_dev, drm);
    if (IS_ERR(d)) return (int)PTR_ERR(d);
    r4 = d;
    d->owner = owner;
    int ret = dma_set_mask_and_coherent(parent, DMA_BIT_MASK(32));
    if (!ret) ret = ttm_device_init(&d->bdev, &r4_ttm_funcs, parent, d->drm.anon_inode->i_mapping,
                                    d->drm.vma_offset_manager, false, true);
    if (ret) return ret;
    ret = ttm_range_man_init(&d->bdev, TTM_PL_VRAM, false, owner->vram_bytes >> PAGE_SHIFT);
    if (!ret) ret = ttm_range_man_init(&d->bdev, TTM_PL_TT, true, GART_PAGES);
    if (!ret) ret = drm_dev_register(&d->drm, 0);
    return ret;
}

static void r4_remove(struct linuxdrm_device *ldev)
{
    drm_dev_unregister(linuxdrm_drm_device(ldev));
    ttm_range_man_fini(&r4->bdev, TTM_PL_TT);
    ttm_range_man_fini(&r4->bdev, TTM_PL_VRAM);
    ttm_device_fini(&r4->bdev);
}

const struct linuxdrm_module ciuki_map_module = {
    .name = "ciukimap", .family = 0x8004u, .driver = &ciukimap_driver,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM, .probe = r4_probe, .remove = r4_remove,
};
