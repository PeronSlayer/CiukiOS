/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2: the memory regions of the port (platform glue).
 *
 * Linux v6.1.100 backs gen2/gen3 GEM objects with shmem pages
 * (gem/i915_gem_shmem.c) and binds them anywhere in the GGTT. Round 3 (lead
 * decision 2): the display owner leases the free part of the aperture (the
 * GTT window) and the system region's objects get their pages from the
 * owner when they first need them, as shmem does, one contiguous run per
 * object (port.c ciuki_i915_run_alloc). This file is i915_gem_shmem.c's
 * region with that allocator in place of the shmem file; the object life
 * (pin, bind, domains, pread/pwrite, relocation, retirement) stays in the
 * upstream units:
 *  - shmem_object_init (i915_gem_shmem.c 560-610): drm_gem_private_object_init
 *    instead of the shmem file, the same i915_gem_object_init, domains and
 *    cache level (LLC never on gen2/gen3: I915_CACHE_NONE);
 *  - shmem_get_pages (i915_gem_shmem.c 200-260): one run in a one-entry
 *    table, mapped by the upstream i915_gem_gtt_prepare_pages; the run is
 *    zeroed (no client sees another client's data) and flushed;
 *  - shmem_put_pages: i915_gem_gtt_finish_pages, the run back to the owner.
 * There is no shrinker or swap: an object beyond cfg.ram_pages fails with
 * -ENOMEM (the upstream result when shrinking frees nothing).
 *
 * Stolen memory (INTEL_MEMORY_STOLEN_SYSTEM) belongs to the firmware and
 * the display owner (intel-ring-gtt-reservation.md): its region is created
 * empty, as upstream creates it when DMAR or a zero-sized stolen range
 * disables it (i915_gem_stolen.c i915_gem_init_stolen), so every stolen
 * object request fails and callers fall back (intel_ring.c create_ring_vma
 * takes an internal object). */
#include "port.h"
#include "gem/i915_gem_region.h"
#include "gem/i915_gem_stolen.h"
#include "intel_memory_region.h"
#include "i915_gem_gtt.h"

static int window_get_pages(struct drm_i915_gem_object *obj)
{
    u32 count = (u32)(obj->base.size >> PAGE_SHIFT);
    if (!ciuki_i915_current || !count) return -EINVAL;
    struct page *pg = ciuki_i915_run_alloc(count);
    if (!pg) return -ENOMEM;
    struct sg_table *st = kmalloc(sizeof(*st), GFP_KERNEL);
    int err = -ENOMEM;
    if (!st || sg_alloc_table(st, 1, GFP_KERNEL)) goto fail;
    /* The run is zeroed (run_alloc): no client sees another one's data;
     * the CPU's zeroes reach memory before the GPU reads the pages. */
    drm_clflush_virt_range(pg->virtual, (unsigned long)count * PAGE_SIZE);
    sg_set_page(st->sgl, pg, count * PAGE_SIZE, 0);
    err = i915_gem_gtt_prepare_pages(obj, st);
    if (err) { sg_free_table(st); goto fail; }
    __i915_gem_object_set_pages(obj, st, PAGE_SIZE);
    return 0;
fail:
    kfree(st);
    ciuki_i915_run_free(pg);
    return err;
}
static void window_put_pages(struct drm_i915_gem_object *obj, struct sg_table *pages)
{
    i915_gem_gtt_finish_pages(obj, pages);
    ciuki_i915_run_free(sg_page(pages->sgl));
    sg_free_table(pages);
    kfree(pages);
    obj->mm.dirty = false;
}
static void window_release(struct drm_i915_gem_object *obj)
{
    i915_gem_object_release_memory_region(obj);
}
static const struct drm_i915_gem_object_ops window_ops = {
    .name = "ciuki_window_object",
    .get_pages = window_get_pages,
    .put_pages = window_put_pages,
    .release = window_release,
};
static int window_object_init(struct intel_memory_region *mem, struct drm_i915_gem_object *obj,
                              resource_size_t offset, resource_size_t size, resource_size_t page_size, unsigned int flags)
{
    static struct lock_class_key lock_class;
    struct drm_i915_private *i915 = mem->i915;
    drm_gem_private_object_init(&i915->drm, &obj->base, size);
    i915_gem_object_init(obj, &window_ops, &lock_class, flags);
    obj->mem_flags |= I915_BO_FLAG_STRUCT_PAGE;
    obj->write_domain = I915_GEM_DOMAIN_CPU;
    obj->read_domains = I915_GEM_DOMAIN_CPU;
    i915_gem_object_set_cache_coherency(obj, HAS_LLC(i915) ? I915_CACHE_LLC : I915_CACHE_NONE);
    i915_gem_object_init_memory_region(obj, mem);
    return 0;
}
static int window_region_init(struct intel_memory_region *mem)
{
    intel_memory_region_set_name(mem, "system");
    return 0;
}
static const struct intel_memory_region_ops window_region_ops = {
    .init = window_region_init,
    .init_object = window_object_init,
};
/* i915_gem_shmem.c i915_gem_shmem_setup: the region's size is the pages the
 * port may hold at once (shmem's is totalram_pages()). */
struct intel_memory_region *i915_gem_shmem_setup(struct drm_i915_private *i915, u16 type, u16 instance)
{
    struct i915_port *p = ciuki_i915_current;
    return intel_memory_region_create(i915, 0, (resource_size_t)p->cfg.ram_pages << PAGE_SHIFT, PAGE_SIZE, 0, 0,
                                      type, instance, &window_region_ops);
}
/* i915_gem_shmem.c i915_gem_object_create_shmem. */
struct drm_i915_gem_object *i915_gem_object_create_shmem(struct drm_i915_private *i915, resource_size_t size)
{
    return i915_gem_object_create_region(i915->mm.regions[INTEL_REGION_SMEM], size, 0, 0);
}

static int stolen_object_init(struct intel_memory_region *mem, struct drm_i915_gem_object *obj,
                              resource_size_t offset, resource_size_t size, resource_size_t page_size, unsigned int flags)
{
    return -ENODEV;
}
static int stolen_region_init(struct intel_memory_region *mem)
{
    intel_memory_region_set_name(mem, "stolen-system");
    return 0;
}
static const struct intel_memory_region_ops stolen_region_ops = {
    .init = stolen_region_init,
    .init_object = stolen_object_init,
};
struct intel_memory_region *i915_gem_stolen_smem_setup(struct drm_i915_private *i915, u16 type, u16 instance)
{
    return intel_memory_region_create(i915, 0, 0, PAGE_SIZE, 0, 0, type, instance, &stolen_region_ops);
}
/* i915_gem_stolen.c: every stolen request fails (empty region). */
struct drm_i915_gem_object *i915_gem_object_create_stolen(struct drm_i915_private *i915, resource_size_t size)
{
    return i915_gem_object_create_region(i915->mm.stolen_region, size, 0, 0);
}
bool i915_gem_object_is_stolen(const struct drm_i915_gem_object *obj) { return false; }
