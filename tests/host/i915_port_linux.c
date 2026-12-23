/* SPDX-License-Identifier: GPL-2.0-only
 * fx-h6vma: Linux-side helper of the i915 host test
 * (tests/host/i915_port_test.c, scenario native-mmap), compiled against
 * the shared layer's service headers as a whole module is and linked as
 * its own module object exporting i915t_* (tests/host/test_i915_port.py
 * linux_helper, as tests/host/test_linuxdrm.py links round3_driver.c).
 *
 * It runs the layer's mm/truncate.c invalidate_mapping_pages
 * (linuxdrm/shmem.c) on the resident shmem file behind a live GEM_MMAP
 * alias. That alias is a VMA of the shmem file itself (i915_gem_mmap_ioctl
 * vm_mmap of obj->base.filp; linuxdrm/map.c ldrm_vm_mmap), the only kind
 * of VMA map.c ldrm_file_range_mapped reports. Nothing here changes the
 * layer or the module. */
#include <ciuki_linuxdrm.h>
#include "port.h"
#include "i915_port_linux.h"

#define FAIL(t) do { (t)->line = __LINE__; return -EINVAL; } while (0)

int i915t_shmem_invalidate_op(void *arg)
{
    struct i915t_shmem_invalidate *t = arg;
    struct address_space *m = (struct address_space *)t->space;
    struct page *cleaned[I915T_SHMEM_PAGES];
    t->evicted = 0;
    t->mapped = t->kept = t->same = 0;
    t->line = 0;
    /* The space must be a resident shmem file's (shmem.c sets
     * shmem_ciuki), not the DRM file's. */
    if (!m || !m->shmem_ciuki || t->last < t->first || t->last - t->first >= I915T_SHMEM_PAGES) FAIL(t);
    unsigned int n = (unsigned int)(t->last - t->first) + 1;
    for (unsigned int i = 0; i < n; i++) {
        pgoff_t index = t->first + i;
        struct page *p = find_lock_page(m, index);
        if (!p) FAIL(t);
        /* The cache's reference and this lookup's: no GEM object pins the
         * page and no reader holds it, so only "mapped" can keep it. */
        bool held = p->shmem_refs_ciuki != 2;
        clear_page_dirty_for_io(p);
        unlock_page(p);
        put_page(p);
        if (held || (p->flags & LDRM_PAGE_DIRTY) || p->shmem_refs_ciuki != 1) FAIL(t);
        cleaned[i] = p;
        if (ldrm_file_range_mapped(m, (u64)index << PAGE_SHIFT, PAGE_SIZE)) t->mapped |= 1u << i;
    }
    t->evicted = invalidate_mapping_pages(m, t->first, t->last);
    for (unsigned int i = 0; i < n; i++) {
        struct page *p = find_lock_page(m, t->first + i);
        if (!p) continue;
        t->kept |= 1u << i;
        if (p == cleaned[i]) t->same |= 1u << i;
        unlock_page(p);
        put_page(p);
    }
    return 0;
}
