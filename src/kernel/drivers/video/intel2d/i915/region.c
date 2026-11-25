/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2: the memory regions of the port (platform glue).
 *
 * Linux v6.1.100 backs gen2/gen3 GEM objects with shmem pages
 * (gem/i915_gem_shmem.c) and binds them anywhere in the GGTT. In CiukiOS
 * the display owner leases one window of the GTT with its pinned backing
 * pages (decision 1 of docs/design/f7-family-intel-gen2-gen3.md: "shmem is
 * the window"), so the system region's objects take their pages from that
 * backing. This file is i915_gem_shmem.c's region with the window in place
 * of the shmem file; the object life (pin, bind, domains, pread/pwrite,
 * relocation, retirement) stays in the upstream units:
 *  - shmem_object_init (i915_gem_shmem.c 560-610): drm_gem_private_object_init
 *    instead of the shmem file, the same i915_gem_object_init, domains and
 *    cache level (LLC never on gen2/gen3: I915_CACHE_NONE);
 *  - shmem_get_pages (i915_gem_shmem.c 200-260): one contiguous run of the
 *    window (the window allocator's first fit) in a one-entry table, mapped
 *    by the upstream i915_gem_gtt_prepare_pages; the pages are cleared, as
 *    a new shmem page is (no client sees another client's data);
 *  - shmem_put_pages: i915_gem_gtt_finish_pages, the run back to the window.
 * There is no shrinker or swap: an object that does not fit fails with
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

struct window_object { u32 first, count; };

static int window_get_pages(struct drm_i915_gem_object *obj)
{
    struct i915_port *p = ciuki_i915_current;
    u32 count = (u32)(obj->base.size >> PAGE_SHIFT);
    if (!p || !count) return -EINVAL;
    long first = ciuki_i915_window_alloc(count);
    if (first < 0) return -ENOMEM;
    struct sg_table *st = kmalloc(sizeof(*st), GFP_KERNEL);
    int err = -ENOMEM;
    if (!st || sg_alloc_table(st, 1, GFP_KERNEL)) goto fail;
    struct page *pg = &p->pages[first];
    memset(pg->virtual, 0, (size_t)count * PAGE_SIZE);
    drm_clflush_virt_range(pg->virtual, (unsigned long)count * PAGE_SIZE);
    sg_set_page(st->sgl, pg, count * PAGE_SIZE, 0);
    err = i915_gem_gtt_prepare_pages(obj, st);
    if (err) { sg_free_table(st); goto fail; }
    __i915_gem_object_set_pages(obj, st, PAGE_SIZE);
    return 0;
fail:
    kfree(st);
    ciuki_i915_window_free((u32)first, count);
    return err;
}
static void window_put_pages(struct drm_i915_gem_object *obj, struct sg_table *pages)
{
    struct i915_port *p = ciuki_i915_current;
    i915_gem_gtt_finish_pages(obj, pages);
    struct page *pg = sg_page(pages->sgl);
    if (p && pg >= p->pages && pg < p->pages + p->cfg.gtt_count)
        ciuki_i915_window_free((u32)(pg - p->pages), (u32)(pages->sgl->length >> PAGE_SHIFT));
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
/* i915_gem_shmem.c i915_gem_shmem_setup: the region spans the window. */
struct intel_memory_region *i915_gem_shmem_setup(struct drm_i915_private *i915, u16 type, u16 instance)
{
    struct i915_port *p = ciuki_i915_current;
    return intel_memory_region_create(i915, 0, (resource_size_t)p->cfg.gtt_count << PAGE_SHIFT, PAGE_SIZE, 0, 0,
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
