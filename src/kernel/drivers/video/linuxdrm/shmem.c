/* SPDX-License-Identifier: GPL-2.0-only
 * Resident file/page service for whole DRM modules. Linux v6.1.100
 * mm/shmem.c: shmem_file_setup, shmem_getpage_gfp, shmem_write_begin/end,
 * shmem_undo_range and shmem_writepage's !total_swap_pages case; and
 * mm/truncate.c invalidate_mapping_pages.
 *
 * CiukiOS supplies pinned, zeroed PMM pages through the existing page
 * service, not a Linux swap filesystem. The file owns one reference per
 * cached page; each reader owns another. Truncation detaches the cache
 * reference, so a held page survives truncation and the file's last put.
 * Every operation runs under the common DRM reservation. No GPU algorithm
 * or second allocator is implemented here.
 */
#include "port.h"
#include <linux/xarray.h>

#define LDRM_SHMEM_MAGIC 0x73686d65u
struct ldrm_shmem_file {
    struct file file;
    struct inode inode;
    struct address_space mapping;
    struct xarray pages;
    loff_t size;
    u32 magic;
};

static struct ldrm_shmem_file *backing(struct address_space *m)
{
    struct ldrm_shmem_file *s = m ? m->shmem_ciuki : NULL;
    return s && s->magic == LDRM_SHMEM_MAGIC && &s->mapping == m ? s : NULL;
}

void ldrm_get_page(struct page *p)
{
    /* Existing internally allocated and FOLL_PIN pages have their own
     * release protocol. Only resident file pages use this pagecache count. */
    if (!p || !p->shmem_refs_ciuki) return;
    if (WARN_ON(p->shmem_refs_ciuki == UINT_MAX)) return;
    p->shmem_refs_ciuki++;
}

void ldrm_put_page(struct page *p)
{
    if (p && p->shmem_refs_ciuki) {
        if (!--p->shmem_refs_ciuki) ldrm_free_pages(p, 0);
    } else if (p && !p->run_ciuki && p->private) {
        ldrm_unpin_user_pages(&p, 1);
    } else {
        WARN_ON(p);
    }
}

void ldrm_pagevec_release(struct pagevec *pv)
{
    if (WARN_ON(pv->nr > PAGEVEC_SIZE)) return;
    for (unsigned int i = 0; i < pv->nr; i++) ldrm_put_page(pv->pages[i]);
    pv->nr = 0;
}

struct page *ldrm_shmem_read_mapping_page_gfp(struct address_space *m, pgoff_t index, gfp_t gfp)
{
    struct ldrm_shmem_file *s = backing(m);
    if (!s) return ERR_PTR(-EINVAL);
    if ((u64)index >= DIV_ROUND_UP((u64)s->size, PAGE_SIZE)) return ERR_PTR(-EINVAL);
    struct page *p = xa_load(&s->pages, index);
    if (!p) {
        p = ldrm_alloc_pages(gfp, 0);
        if (!p) return ERR_PTR(-ENOMEM);
        memset(page_address(p), 0, PAGE_SIZE);
        p->shmem_refs_ciuki = 1;   /* the file's pagecache reference */
        void *old = xa_store(&s->pages, index, p, GFP_KERNEL);
        if (xa_is_err(old)) { ldrm_put_page(p); return ERR_PTR(xa_err(old)); }
        /* There is one serialized caller, so no concurrent insertion. */
    }
    ldrm_get_page(p);
    return p;
}

struct page *ldrm_shmem_read_mapping_page(struct address_space *m, pgoff_t index)
{
    if (!m) return ERR_PTR(-EINVAL);
    return ldrm_shmem_read_mapping_page_gfp(m, index, mapping_gfp_mask(m));
}

struct page *ldrm_find_lock_page(struct address_space *m, pgoff_t index)
{
    struct ldrm_shmem_file *s = backing(m);
    struct page *p = s ? xa_load(&s->pages, index) : NULL;
    if (p) ldrm_get_page(p);
    return p;
}

/* shmem_writepage with no swap (mm/shmem.c 1362-1367): retain and redirty
 * the page. Reclaim keeps it locked/active; ordinary writeback unlocks it. */
static int resident_writepage(struct page *p, struct writeback_control *wbc)
{
    if (!p || !wbc) return -EINVAL;
    set_page_dirty(p);
    if (wbc->for_reclaim) return AOP_WRITEPAGE_ACTIVATE;
    unlock_page(p);
    return 0;
}

static int resident_write_begin(struct file *file, struct address_space *m, loff_t pos, unsigned int len,
                                struct page **out, void **data)
{
    struct ldrm_shmem_file *s = backing(m);
    if (!s || file != &s->file || pos < 0 || !len || len > PAGE_SIZE - offset_in_page(pos) ||
        (u64)pos > (u64)s->size || len > (u64)s->size - (u64)pos) return -EINVAL;
    struct page *p = ldrm_shmem_read_mapping_page(m, (pgoff_t)((u64)pos >> PAGE_SHIFT));
    if (IS_ERR(p)) return PTR_ERR(p);
    *out = p;
    *data = NULL;
    return 0;
}

static int resident_write_end(struct file *file, struct address_space *m, loff_t pos, unsigned int len,
                              unsigned int copied, struct page *p, void *data)
{
    struct ldrm_shmem_file *s = backing(m);
    (void)data;
    if (!s || file != &s->file || pos < 0 || copied > len ||
        xa_load(&s->pages, (pgoff_t)((u64)pos >> PAGE_SHIFT)) != p) return -EINVAL;
    set_page_dirty(p);
    mark_page_accessed(p);
    ldrm_put_page(p);
    return (int)copied;
}

static const struct address_space_operations resident_aops = {
    .writepage = resident_writepage,
    .write_begin = resident_write_begin,
    .write_end = resident_write_end,
};

/* Linux shmem_fault's cached-page lifetime, through the shared fault
 * collector. The VMA holds the file; truncation revokes its PTEs before
 * detaching any cached page. A failed fault never publishes a frame. */
static vm_fault_t resident_fault(struct vm_fault *vmf)
{
    struct page *p = ldrm_shmem_read_mapping_page(vmf->vma->vm_file->f_mapping, vmf->pgoff);
    if (IS_ERR(p)) return PTR_ERR(p) == -ENOMEM ? VM_FAULT_OOM : VM_FAULT_SIGBUS;
    mark_page_accessed(p);
    if (vmf->flags & FAULT_FLAG_WRITE) set_page_dirty(p);
    vm_fault_t result = vmf_insert_pfn_prot(vmf->vma, vmf->address, page_to_pfn(p), vmf->vma->vm_page_prot);
    ldrm_put_page(p);
    return result;
}
static const struct vm_operations_struct resident_vm_ops = {.fault = resident_fault};
static int resident_mmap(struct file *file, struct vm_area_struct *vma)
{
    if (!backing(file->f_mapping) || !(vma->vm_flags & VM_SHARED)) return -EINVAL;
    vma->vm_ops = &resident_vm_ops;
    return 0;
}
static const struct file_operations resident_fops = {.mmap = resident_mmap};

struct file *ldrm_shmem_file_setup(const char *name, loff_t size, unsigned long flags)
{
    (void)name;
    (void)flags;
    if (size < 0 || (u64)size > (u64)ULONG_MAX - (PAGE_SIZE - 1)) return ERR_PTR(-EINVAL);
    struct ldrm_shmem_file *s = ldrm_kmalloc(sizeof(*s), GFP_KERNEL | __GFP_ZERO);
    if (!s) return ERR_PTR(-ENOMEM);
    s->magic = LDRM_SHMEM_MAGIC;
    s->size = size;
    xa_init(&s->pages);
    s->mapping.host = &s->inode;
    s->mapping.a_ops = &resident_aops;
    s->mapping.gfp_mask = GFP_KERNEL;
    s->mapping.shmem_ciuki = s;
    s->inode.i_mapping = &s->mapping;
    s->file.f_inode = &s->inode;
    s->file.f_mapping = &s->mapping;
    s->file.f_op = &resident_fops;
    s->file.f_mode = FMODE_READ | FMODE_WRITE;
    s->file.kind_ciuki = LDRM_FILE_SHMEM;
    atomic_long_set(&s->file.f_count, 1);
    return &s->file;
}

void ldrm_shmem_truncate_range(struct inode *inode, loff_t start, loff_t end)
{
    struct ldrm_shmem_file *s = inode ? backing(inode->i_mapping) : NULL;
    if (!s || start < 0 || (end != -1 && end < start)) return;
    u64 last = end == -1 ? (u64)s->size : min_t(u64, (u64)end + 1, (u64)s->size);
    if ((u64)start >= last) return;
    /* Revoke PTEs before detaching or zeroing cached pages. The i915 GTT
     * mappings are revoked by its unbind before shmem_truncate runs. */
    unmap_mapping_range(&s->mapping, (loff_t)start, last - (u64)start, 1);
    unsigned long index;
    struct page *p;
    xa_for_each(&s->pages, index, p) {
        u64 first = (u64)index << PAGE_SHIFT, stop = first + PAGE_SIZE;
        if (stop <= (u64)start || first >= last) continue;
        u64 a = max_t(u64, first, (u64)start), b = min_t(u64, stop, last);
        if (a == first && (b == stop || b == (u64)s->size)) {
            xa_erase(&s->pages, index);
            ldrm_put_page(p);
        } else {
            memset((char *)page_address(p) + (size_t)(a - first), 0, (size_t)(b - a));
            set_page_dirty(p);
        }
    }
}

/* mm/truncate.c invalidate_mapping_pages (v6.1.100 lines 563-568, through
 * invalidate_mapping_pagevec 501-547 and mapping_evict_folio 269-282):
 * drop the clean, unused, unmapped pages of [start, end] (end inclusive)
 * from the cache and return how many left it. Here a page is dirty with
 * LDRM_PAGE_DIRTY, in use while anyone holds a reference besides the
 * cache's (folio_ref_count above nr_pages + 1), and mapped while a VMA of
 * its file covers it (map.c ldrm_file_range_mapped). There is no
 * writeback, no private data and no shadow entry; the page lock is free
 * (doc 4.1). fx-chromeh6: drm_gem_shmem_purge_locked (6.1.100
 * drm_gem_shmem_helper.c:483-485) calls it after shmem_truncate_range
 * emptied the file, so it finds nothing and answers 0. */
unsigned long ldrm_invalidate_mapping_pages(struct address_space *m, pgoff_t start, pgoff_t end)
{
    struct ldrm_shmem_file *s = backing(m);
    unsigned long index, count = 0;
    struct page *p;
    if (!s || start > end) return 0;
    xa_for_each_range(&s->pages, index, p, start, end) {
        if ((p->flags & LDRM_PAGE_DIRTY) || p->shmem_refs_ciuki != 1 ||
            ldrm_file_range_mapped(m, (u64)index << PAGE_SHIFT, PAGE_SIZE)) continue;
        xa_erase(&s->pages, index);
        ldrm_put_page(p);
        count++;
    }
    return count;
}

void ldrm_shmem_fput(struct file *file)
{
    struct ldrm_shmem_file *s = backing(file->f_mapping);
    if (WARN_ON(!s || file != &s->file || atomic_long_read(&file->f_count) <= 0)) return;
    if (__atomic_sub_fetch(&file->f_count.counter, 1, __ATOMIC_SEQ_CST)) return;
    ldrm_shmem_truncate_range(&s->inode, 0, -1);
    xa_destroy(&s->pages);
    s->magic = 0;
    ldrm_kfree(s);
}
