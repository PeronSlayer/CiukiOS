/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: the memory regions of the port (platform glue; round 2, round 4
 * on the shared layer's page service).
 *
 * Linux v6.1.100 backs gen2/gen3 GEM objects with shmem pages
 * (gem/i915_gem_shmem.c) and binds them anywhere in the GGTT. Round 3 (lead
 * decision 2): the display owner leases the free part of the aperture (the
 * GTT window) and the system region's objects get their pages when they
 * first need them, as shmem does. Round 4: the pages are the layer's
 * (linuxdrm/mem.c: zeroed, pinned runs of 2^order pages below 4 GiB from
 * the platform's dma_alloc_run, bounded by the owner's RAM budget,
 * linuxdrm_owner.ram_budget = cfg.ram_pages), taken as
 * gem/i915_gem_internal.c i915_gem_object_get_pages_internal (v6.1.100
 * 35-120) takes them: the largest order that fits the remaining pages,
 * lower orders when a run is refused, one scatterlist entry per run. A
 * shmem object is a list of pages too; no CPU path of these objects needs
 * one linear mapping (pread/pwrite and relocation map page by page:
 * i915_gem.c shmem_pread/shmem_pwrite, i915_gem_execbuffer.c reloc_kmap;
 * the verifier copies batches page by page through the GTT, verifier.c
 * gtt_copy), so round 3's one-run-per-object rule is retired. This file is
 * i915_gem_shmem.c's region with that allocator in place of the shmem
 * file; the object life (pin, bind, domains, pread/pwrite, relocation,
 * retirement) stays in the upstream units:
 *  - shmem_object_init (i915_gem_shmem.c 560-610): drm_gem_private_object_init
 *    instead of the shmem file, the same i915_gem_object_init, domains and
 *    cache level (LLC never on gen2/gen3: I915_CACHE_NONE);
 *  - shmem_get_pages (i915_gem_shmem.c 200-260): the runs in a table,
 *    mapped by the upstream i915_gem_gtt_prepare_pages; the pages are
 *    zeroed by the page service (no client sees another client's data) and
 *    flushed from the CPU caches before the GPU reads them;
 *  - shmem_put_pages: i915_gem_gtt_finish_pages, the runs back to the layer.
 * There is no shrinker or swap: an object beyond the budget fails with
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

static void window_free_runs(struct sg_table *st)
{
    struct scatterlist *sg;
    unsigned int i;
    for_each_sg(st->sgl, sg, st->nents, i)
        if (sg_page(sg)) __free_pages(sg_page(sg), get_order(sg->length));
    sg_free_table(st);
    kfree(st);
}
static int window_get_pages(struct drm_i915_gem_object *obj)
{
    unsigned int npages = (unsigned int)(obj->base.size >> PAGE_SHIFT);
    int max_order = MAX_ORDER - 1;
    if (!ciuki_i915_current || !npages) return -EINVAL;
    struct sg_table *st = kmalloc(sizeof(*st), GFP_KERNEL);
    if (!st) return -ENOMEM;
    /* One entry per run: at most one per page (i915_gem_internal.c 61). */
    if (sg_alloc_table(st, npages, GFP_KERNEL)) { kfree(st); return -ENOMEM; }
    struct scatterlist *sg = st->sgl;
    unsigned int sizes = 0;
    st->nents = 0;
    for (;;) {
        int order = min(fls(npages) - 1, max_order);
        struct page *page;
        for (;;) {
            page = alloc_pages(GFP_KERNEL, (unsigned int)order);
            if (page) break;
            if (!order--) goto fail;
            max_order = order;                           /* limit later runs as well */
        }
        /* The page service zeroes its runs; the CPU's zeroes reach memory
         * before the GPU reads the pages (no snooping on gen2/gen3). */
        drm_clflush_virt_range(page_address(page), PAGE_SIZE << order);
        sg_set_page(sg, page, PAGE_SIZE << order, 0);
        sizes |= PAGE_SIZE << order;
        st->nents++;
        npages -= 1u << order;
        if (!npages) { sg_mark_end(sg); break; }
        sg = sg_next(sg);
    }
    int err = i915_gem_gtt_prepare_pages(obj, st);
    if (err) { window_free_runs(st); return err; }
    __i915_gem_object_set_pages(obj, st, sizes);
    return 0;
fail:
    sg_set_page(sg, NULL, 0, 0);
    sg_mark_end(sg);
    window_free_runs(st);
    return -ENOMEM;
}
static void window_put_pages(struct drm_i915_gem_object *obj, struct sg_table *pages)
{
    i915_gem_gtt_finish_pages(obj, pages);
    window_free_runs(pages);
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
