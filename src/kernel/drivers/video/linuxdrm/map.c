/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: client mappings of GEM objects and object views
 * (docs/design/gpu-platform-complete.md 4.3, 12.7, 13.1).
 *
 * linuxdrm_map is mmap(2) of the DRM file as Linux v6.1.100 runs it
 * (mm/mmap.c do_mmap 1253-1420 and mmap_region 2753-2763): the length is
 * page-rounded, MAP_SHARED of a file opened read/write gives
 * VM_SHARED | VM_MAYSHARE | VM_MAYREAD | VM_MAYWRITE, the page protection
 * comes from the flags, vm_pgoff is the offset's page and the driver's own
 * file_operations.mmap runs (call_mmap: drm_gem_mmap, or a module's
 * wrapper such as vmw_mmap), which looks the object up in the vma offset
 * manager, checks drm_vma_node_is_allowed and installs the object's vm_ops
 * (ttm_bo_vm_ops: ttm_bo_mmap_obj). VM_MAYEXEC is never set: CiukiOS maps
 * no buffer object executable (lead decision D6; do_mmap drops it the same
 * way for a noexec mount, 1374-1377).
 *
 * The page frames are what the module's own fault handler inserts
 * (ttm_bo_vm_fault -> vmf_insert_pfn_prot, mem.c's collector), page by page
 * as a client's accesses would fault them, so moves, waits and the
 * module's caching rules are upstream's. Each frame is reported with
 * whether it is one of the layer's own pages and the caching the page
 * service actually applied to it (doc 13.1: never a mixed alias); the
 * kernel side maps the layer's pages (lead decision D2) and, since round 6
 * (D2 amended), a VRAM object's frames in the owner's 3D VRAM through the
 * BAR window, write-combined (vram_frame; an owner may narrow it to the
 * BARs it names in client_bars: fx-nv30 listed layer change 19).
 * linuxdrm_unmap is the vma's close (ttm_bo_vm_close: the object
 * reference of the mapping), as munmap runs it.
 *
 * linuxdrm_bo_vmap is a kernel view of a handle's object for PRESENT
 * (drm_gem_object_lookup + drm_gem_vmap, whose v6.1.100 callbacks take the
 * object's reservation themselves: amendment request 20);
 * linuxdrm_bo_vmap_object the same of an object a caller holds
 * (linuxdrm_bo_hold, fx-gpuhist round 25: the reference a framebuffer holds,
 * drm_gem_framebuffer_helper.c). */
#include "port.h"
#include <linux/list.h>
#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_vma_manager.h>
#include <linux/iosys-map.h>
#include <linux/dma-resv.h>
#include "drm_internal.h"   /* drm_gem_vmap/drm_gem_vunmap (drm_internal.h:178-179) */

struct linuxdrm_mapping {
    struct linuxdrm_mapping *next;
    struct linuxdrm_file *file;
    struct vm_area_struct vma;
    uint32_t pages;
    int writable;
    struct linuxdrm_file_mapper mapper;
};
static struct linuxdrm_mapping *mappings;

/* The service reservation and hold admission exclude changes to this list.
 * Keep the VMAs and object references; only installed CPU PTEs go away. */
int ldrm_revoke_mappings(struct linuxdrm_device *dev)
{
    for (struct linuxdrm_mapping *m=mappings; m; m=m->next) {
        if (m->file->device!=dev) continue;
        if (m->mapper.map) m->mapper.revoke(m->mapper.ctx, m, 0, m->pages);
        else {
            if (!ldrm.platform->unmap) return -EOPNOTSUPP;
            ldrm.platform->unmap(ldrm.platform->ctx,m->vma.vm_file->f_mapping,
                (linuxdrm_u64)m->vma.vm_pgoff<<PAGE_SHIFT,(linuxdrm_u64)m->pages<<PAGE_SHIFT);
        }
    }
    /* Drain stores before firmware writes the GGTT. The layer's wmb is
     * a compiler barrier; mb supplies the hardware ordering required here. */
    mb();
    return 0;
}

void ldrm_revoke_file_mappings(struct address_space *space, u64 offset, u64 bytes)
{
    u64 end = !bytes || bytes > U64_MAX - offset ? U64_MAX : offset + bytes;
    for (struct linuxdrm_mapping *m = mappings; m; m = m->next) {
        if (!m->mapper.map || m->vma.vm_file->f_mapping != space) continue;
        u64 first = (u64)m->vma.vm_pgoff << PAGE_SHIFT, last = first + ((u64)m->pages << PAGE_SHIFT);
        u64 a = max(first, offset), b = min(last, end);
        if (a < b) {
            uint32_t lo = (uint32_t)((a - first) >> PAGE_SHIFT);
            uint32_t hi = (uint32_t)DIV_ROUND_UP(b - first, PAGE_SIZE);
            m->mapper.revoke(m->mapper.ctx, m, lo, hi - lo);
        }
    }
}

/* Whether a VMA of the file covers any byte of [offset, offset + bytes):
 * the "mapped" test of shmem.c's invalidate_mapping_pages. The layer keeps
 * no per-page mapcount, so a covering VMA counts whether or not its PTE
 * has been faulted in (never fewer pages kept than upstream keeps). */
bool ldrm_file_range_mapped(const struct address_space *space, u64 offset, u64 bytes)
{
    u64 end = !bytes || bytes > U64_MAX - offset ? U64_MAX : offset + bytes;
    for (const struct linuxdrm_mapping *m = mappings; m; m = m->next) {
        if (m->vma.vm_file->f_mapping != space) continue;
        u64 first = (u64)m->vma.vm_pgoff << PAGE_SHIFT, last = first + ((u64)m->pages << PAGE_SHIFT);
        if (max(first, offset) < min(last, end)) return true;
    }
    return false;
}

static void mapping_unlink(struct linuxdrm_mapping *m)
{
    for (struct linuxdrm_mapping **at=&mappings; *at; at=&(*at)->next)
        if (*at==m) { *at=m->next; break; }
}

/* The fake addresses of the vma: the layer never dereferences them; they
 * only name the pages the collector reports (index = (addr - start) >> 12). */
#define LDRM_MAP_BASE 0x10000000UL

struct map_collect {
    struct ldrm_fault_sink base;
    struct linuxdrm_mapping *m;
    uint32_t first, count;
    struct linuxdrm_map_page *out;
    uint32_t seen;
};

static int collect_insert(struct ldrm_fault_sink *s, unsigned long addr, unsigned long pfn, int caching)
{
    struct map_collect *c = container_of(s, struct map_collect, base);
    unsigned long index = (addr - c->m->vma.vm_start) >> PAGE_SHIFT;
    if (addr < c->m->vma.vm_start || addr >= c->m->vma.vm_end) return -EFAULT;
    /* ttm_bo_vm_fault_reserved prefaults up to TTM_BO_VM_NUM_PREFAULT
     * pages after the faulting one: keep those inside the request. */
    if (index < c->first || index - c->first >= c->count) return 0;
    struct linuxdrm_map_page *p = &c->out[index - c->first];
    int applied = LINUXDRM_CACHING_CACHED;
    p->frame = (linuxdrm_u64)pfn << PAGE_SHIFT;
    /* A resident shmem page is one run. Its first WC/UC fault changes
     * that run's direct-map type; revoke any older native WB aliases
     * before the change, then all aliases refault with the applied type.
     * Merely changing the direct map would leave an installed WB PTE.
     * The copied transport callback only removes CPU PTEs and cannot
     * re-enter the module or destroy this VMA during the fault. */
    if (c->m->mapper.map && caching != LINUXDRM_CACHING_CACHED && linuxdrm_pat_enabled() &&
        ldrm_pfn_caching(pfn, &applied) && applied == LINUXDRM_CACHING_CACHED)
        ldrm_revoke_file_mappings(c->m->vma.vm_file->f_mapping,
            ((u64)c->m->vma.vm_pgoff + index) << PAGE_SHIFT, PAGE_SIZE);
    /* fx-i915 round 9: a WC/UC request for a write-back RAM page changes its
     * run first (mem.c ldrm_pfn_request_caching), so the client's alias and
     * every other one keep one type. */
    p->ram = ldrm_pfn_request_caching(pfn, caching, &applied);
    p->caching = p->ram ? applied : caching;
    p->valid = 1;
    c->seen++;
    return 0;
}

/* Lead decision D2, amended in round 6 (decision 5; doc 16.5): besides the
 * layer's own pages, a client may map a VRAM object through the BAR
 * window, as upstream nouveau and radeon fault it in (ttm_bo_vm.c 223-245:
 * an is_iomem resource's frames are ttm_bo_io_mem_pfn with ttm_io_prot;
 * radeon_ttm.c 288-295 and nouveau_bo.c 1129-1139: TTM_PL_VRAM at the
 * aperture's bus address plus the object's offset, ttm_write_combined).
 * The frame must lie in the VRAM the owner lent for 3D (vram_first ..
 * vram_first + vram_bytes of one of its BARs: never its scanout, cursor,
 * 2D reservations or registers) and be write-combined or uncached, never
 * cached (an I/O frame is never write-back).
 * fx-nv30 listed layer change 19 (gpu-platform-complete.md 21): an owner
 * that names its VRAM BARs in client_bars narrows the rule to them, so a
 * frame at vram_first of another BAR (nouveau: the BAR0 registers, the
 * NV40 RAMIN BAR) is never taken for VRAM; 0 keeps this rule for every BAR. */
static bool vram_frame(const struct linuxdrm_owner *o, const struct linuxdrm_map_page *pg)
{
    if (pg->caching == LINUXDRM_CACHING_CACHED || !o->vram_bytes) return false;
    for (unsigned b = 0; b < 6; b++) {
        linuxdrm_u64 base = o->bar[b], end = base + o->bar_bytes[b];
        linuxdrm_u64 first = base + o->vram_first, last = first + o->vram_bytes;
        if (o->client_bars && !(o->client_bars & (1u << b))) continue;
        if (!o->bar_bytes[b] || first >= end) continue;
        if (last > end) last = end;
        if (pg->frame >= first && pg->frame + PAGE_SIZE <= last) return true;
    }
    return false;
}

static int map_file(struct linuxdrm_file *file, struct file *backing,
                     linuxdrm_u64 offset, linuxdrm_u64 bytes, int writable,
                     struct linuxdrm_mapping **out, const void **space)
{
    struct ldrm_frame f;
    *out = NULL;
    if (space) *space = NULL;
    if (!file || !backing) return -EINVAL;
    /* x86 sys_mmap: the offset must be page-aligned; do_mmap: a zero
     * length is -EINVAL, the length is page-rounded, pgoff + pages must
     * not wrap. The CiukiOS bound: one mapping is at most 64 MiB (a revoke
     * walks one with interrupts off, uaddr.c ua_revoke_shared). */
    if (offset & (PAGE_SIZE - 1) || !bytes) return -EINVAL;
    linuxdrm_u64 rounded = (bytes + PAGE_SIZE - 1) & ~(linuxdrm_u64)(PAGE_SIZE - 1);
    if (rounded < bytes || rounded > (64ull << 20)) return -ENOMEM;
    linuxdrm_u64 pgoff = offset >> PAGE_SHIFT;
    if (pgoff + (rounded >> PAGE_SHIFT) < pgoff || pgoff > ULONG_MAX - (rounded >> PAGE_SHIFT)) return -EOVERFLOW;
    struct linuxdrm_device *dev = file->device;
    if (dev->held) return -EBUSY;
    if (dev->owner_lost) { ldrm.stats.owner_lost_refusals++; return -EIO; }   /* round 6, D20 */
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    struct linuxdrm_mapping *m = ldrm_kmalloc(sizeof(*m), GFP_KERNEL | __GFP_ZERO);
    if (!m) { ldrm_leave(&f); return -ENOMEM; }
    m->file = file;
    m->pages = (uint32_t)(rounded >> PAGE_SHIFT);
    m->writable = !!writable;
    struct vm_area_struct *vma = &m->vma;
    vma->vm_start = LDRM_MAP_BASE;
    vma->vm_end = LDRM_MAP_BASE + (unsigned long)rounded;
    /* do_mmap 1320-1321 and MAP_SHARED 1340-1370 for an O_RDWR file. */
    vma->vm_flags = VM_READ | (writable ? VM_WRITE : 0) | VM_MAYREAD | VM_MAYWRITE | VM_SHARED | VM_MAYSHARE;
    if (!(backing->f_mode & FMODE_WRITE)) {
        if (writable) { ldrm_kfree(m); ldrm_leave(&f); return -EACCES; }
        vma->vm_flags &= ~(VM_MAYWRITE | VM_SHARED);
    }
    vma->vm_page_prot = vm_get_page_prot(vma->vm_flags);
    vma->vm_pgoff = (unsigned long)pgoff;
    /* mmap_region 2732: the vma holds a reference of its file; a driver's
     * mmap may give it another (vma_set_file: i915_gem_mmap's anonymous
     * file, fx-i915 round 8), which remove_vma drops (linuxdrm_unmap). */
    vma->vm_file = get_file(backing);
    ret = backing->f_op && backing->f_op->mmap ? backing->f_op->mmap(backing, vma) : -ENODEV;
    if (!ret && !(vma->vm_ops && vma->vm_ops->fault)) {
        /* A mapping without a fault handler (a driver's own remap_pfn_range
         * of its registers) is not a buffer object: refused (D2). */
        if (vma->vm_ops && vma->vm_ops->close) vma->vm_ops->close(vma);
        ret = -EOPNOTSUPP;
    }
    if (ret) { fput(vma->vm_file); ldrm_kfree(m); ldrm_leave(&f); return ret; }
    file->mappings++;
    m->next=mappings;
    mappings=m;
    *out = m;
    /* vma_link: the vma joins its file's address space (i_mmap), the one
     * unmap_mapping_range revokes (round 8: the vm_file the driver set). */
    if (space) *space = vma->vm_file->f_mapping;
    ldrm_leave(&f);
    return 0;
}

int linuxdrm_map(struct linuxdrm_file *file, linuxdrm_u64 offset, linuxdrm_u64 bytes, int writable,
                 struct linuxdrm_mapping **out, const void **space)
{ return map_file(file, file ? &file->file : NULL, offset, bytes, writable, out, space); }

static unsigned long map_alias(struct linuxdrm_file *file, struct file *backing,
                                linuxdrm_u64 offset, linuxdrm_u64 bytes, int writable,
                                const struct linuxdrm_file_mapper *mapper)
{
    struct linuxdrm_mapping *m = NULL;
    const void *space;
    int e = map_file(file, backing, offset, bytes, writable, &m, &space);
    if (e) return (unsigned long)e;
    unsigned long result = 0;
    e = mapper->map(mapper->ctx, m, space, offset, m->pages, m->writable, &result);
    if (!e && (!result || (result & (PAGE_SIZE - 1)) || IS_ERR_VALUE(result) ||
               result > ULONG_MAX - ((unsigned long)m->pages << PAGE_SHIFT))) {
        /* A transport success owns its alias even if its address is bad.
         * Install its release hook before the checked unwind. */
        m->mapper = *mapper;
        e = -EFAULT;
    }
    if (e) {
        int close_error = linuxdrm_unmap(m);
        return (unsigned long)(close_error ? close_error : e);
    }
    m->mapper = *mapper;
    m->vma.vm_start = result;
    m->vma.vm_end = result + ((unsigned long)m->pages << PAGE_SHIFT);
    return result;
}

int linuxdrm_map_mapped(struct linuxdrm_file *file, linuxdrm_u64 offset, linuxdrm_u64 bytes, int writable,
                        const struct linuxdrm_file_mapper *mapper, unsigned long *address)
{
    if (!file || !address || !mapper || !mapper->map || !mapper->release || !mapper->revoke) return -EINVAL;
    if (ldrm.in_irq) return -EBUSY;
    if (file->device->held) return -EBUSY;
    if (file->device->owner_lost) { ldrm.stats.owner_lost_refusals++; return -EIO; }
    struct ldrm_frame frame;
    int e = ldrm_enter(&frame, file->device);
    if (e) return e;
    if (__builtin_setjmp(frame.jmp)) return ldrm_unwound(&frame);
    unsigned long result = map_alias(file, &file->file, offset, bytes, writable, mapper);
    ldrm_leave(&frame);
    if (IS_ERR_VALUE(result)) return (int)(long)result;
    *address = result;
    return 0;
}

unsigned long ldrm_vm_mmap(struct file *backing, unsigned long address, unsigned long bytes,
                           unsigned long prot, unsigned long flags, unsigned long offset)
{
    struct linuxdrm_file *file = ldrm.implicit_file;
    const struct linuxdrm_file_mapper *mapper = ldrm.file_mapper;
    if (!file || !mapper) return (unsigned long)-ENODEV;
    if (ldrm.in_irq) return (unsigned long)-EBUSY;
    /* Only shared, non-executable shmem aliases. The native caller is
     * serialized under the display reservation. */
    if (!backing || backing->kind_ciuki != LDRM_FILE_SHMEM || address || flags != 1 ||
        (prot != 1 && prot != 3)) return (unsigned long)-EINVAL;
    return map_alias(file, backing, offset, bytes, !!(prot & 2), mapper);
}

int ldrm_mmap_write_lock_killable(struct mm_struct *mm)
{
    (void)mm;
    return ldrm.implicit_file && ldrm.file_mapper && ldrm.frame && !ldrm.in_irq ? 0 : -EINTR;
}
struct vm_area_struct *ldrm_find_vma(struct mm_struct *mm, unsigned long address)
{
    (void)mm;
    struct vm_area_struct *next = NULL;
    for (struct linuxdrm_mapping *m = mappings; m; m = m->next)
        if (m->file == ldrm.implicit_file && m->mapper.map && m->vma.vm_end > address &&
            (!next || next->vm_start > m->vma.vm_start)) next = &m->vma;
    return next;
}

int linuxdrm_unmap_address(struct linuxdrm_file *file, unsigned long address, linuxdrm_u64 bytes)
{
    if (!file || !bytes || bytes > U64_MAX - (PAGE_SIZE - 1)) return -EINVAL;
    u64 rounded = (bytes + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
    for (struct linuxdrm_mapping *m = mappings; m; m = m->next)
        if (m->file == file && m->mapper.map && m->vma.vm_start == address &&
            ((u64)m->pages << PAGE_SHIFT) == rounded) return linuxdrm_unmap(m);
    return -EINVAL;
}

int linuxdrm_map_pages(struct linuxdrm_mapping *m, uint32_t first, uint32_t count, struct linuxdrm_map_page *out)
{
    struct ldrm_frame f;
    if (!m || !out || !count || first >= m->pages || count > m->pages - first) return -EINVAL;
    struct linuxdrm_file *file = m->file;
    if (file->device->held) return -EBUSY;
    if (file->device->owner_lost) { ldrm.stats.owner_lost_refusals++; return -EIO; }   /* round 6, D20 */
    int ret = ldrm_enter(&f, file->device);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    for (uint32_t i = 0; i < count; i++) out[i].valid = 0;
    struct map_collect c = { .base.insert = collect_insert, .m = m, .first = first, .count = count, .out = out };
    ldrm_set_fault_sink(&c.base);
    for (uint32_t i = 0; i < count && !ret; i++) {
        if (out[i].valid) continue;                 /* prefaulted by an earlier fault */
        struct vm_fault vmf = { .vma = &m->vma, .address = m->vma.vm_start + ((unsigned long)(first + i) << PAGE_SHIFT),
                                .pgoff = m->vma.vm_pgoff + first + i,
                                .flags = FAULT_FLAG_ALLOW_RETRY | FAULT_FLAG_KILLABLE |
                                         (m->writable ? FAULT_FLAG_WRITE : 0) };
        vm_fault_t r = m->vma.vm_ops->fault(&vmf);
        /* mm/memory.c: VM_FAULT_RETRY means the handler dropped the locks
         * and waited (ttm_bo_vm_reserve, ttm_bo_vm_fault_idle): fault again
         * once (FAULT_FLAG_TRIED), as handle_mm_fault's caller does. */
        if (r & VM_FAULT_RETRY) {
            vmf.flags = (vmf.flags & ~FAULT_FLAG_ALLOW_RETRY) | FAULT_FLAG_TRIED;
            r = m->vma.vm_ops->fault(&vmf);
        }
        if (r & VM_FAULT_OOM) ret = -ENOMEM;
        else if (r & (VM_FAULT_SIGBUS | VM_FAULT_SIGSEGV | VM_FAULT_HWPOISON | VM_FAULT_HWPOISON_LARGE |
                      VM_FAULT_RETRY)) ret = -EFAULT;
        else if (!out[i].valid) ret = -EFAULT;      /* NOPAGE without an insert */
    }
    ldrm_set_fault_sink(NULL);
    for (uint32_t i = 0; i < count && !ret; i++)
        if (!out[i].ram && !vram_frame(&file->device->owner, &out[i])) ret = -EOPNOTSUPP;
    ldrm_leave(&f);
    return ret;
}

int linuxdrm_unmap(struct linuxdrm_mapping *m)
{
    struct ldrm_frame f;
    if (!m) return 0;
    struct linuxdrm_file *file = m->file;
    if (file->device->held) return -EBUSY;
    int ret = ldrm_enter(&f, file->device);
    if (ret == -EIO) {
        /* A quarantined device: the module is not entered again; the
         * mapping is forgotten (its object reference stays with the
         * quarantined module, as every other retained resource). */
        if (m->mapper.map) {
            int release = m->mapper.release(m->mapper.ctx, m);
            if (release) return release;
        }
        file->mappings--;
        mapping_unlink(m);
        ldrm_kfree(m);
        return 0;
    }
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    if (m->mapper.map) {
        ret = m->mapper.release(m->mapper.ctx, m);
        if (ret) { ldrm_leave(&f); return ret; }
    }
    /* The final file put may truncate its pagecache and revoke mappings.
     * This alias has already been released and must no longer be visited. */
    mapping_unlink(m);
    if (m->vma.vm_ops && m->vma.vm_ops->close) m->vma.vm_ops->close(&m->vma);
    fput(m->vma.vm_file);                       /* remove_vma (round 8) */
    file->mappings--;
    ldrm_kfree(m);
    ldrm_leave(&f);
    return 0;
}

uint32_t linuxdrm_map_size(const struct linuxdrm_mapping *m) { return m ? m->pages : 0; }

/* ---- object views (PRESENT) ---------------------------------------------- */
struct ldrm_view {
    struct drm_gem_object *obj;
    struct iosys_map map;
};
_Static_assert(sizeof(struct ldrm_view) <= sizeof(((struct linuxdrm_bo_view *)0)->priv), "view state");

/* The view of `held` (round 25: a reference the caller holds, the view
 * takes its own) or of the file's `handle` (the lookup's reference). */
static int bo_vmap(struct linuxdrm_file *file, struct drm_gem_object *held, uint32_t handle,
                   struct linuxdrm_bo_view *view)
{
    struct ldrm_frame f;
    if (!file || !view) return -EINVAL;
    if (file->device->held) return -EBUSY;
    memset(view, 0, sizeof(*view));
    if (file->device->owner_lost) { ldrm.stats.owner_lost_refusals++; return -EIO; }   /* round 6, D20 */
    int ret = ldrm_enter(&f, file->device);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    struct drm_file *priv = file->file.private_data;
    struct drm_gem_object *obj = NULL;
    if (held) { drm_gem_object_get(held); obj = held; }
    else if (priv) obj = drm_gem_object_lookup(priv, handle);
    if (!obj) { ldrm_leave(&f); return -ENOENT; }
    struct ldrm_view *v = (struct ldrm_view *)view->priv;
    v->obj = obj;
    /* fx-nv30 amendment request 20 (doc section 21): in v6.1.100 the caller
     * of drm_gem_vmap does not hold the object's reservation
     * (drm_client.c:347 drm_client_buffer_vmap); the TTM helper every TTM
     * module uses takes it itself (drm_gem_ttm_helper.c:69 drm_gem_ttm_vmap:
     * dma_resv_lock(gem->resv, NULL)). Holding it here made that second lock
     * a BUG of the layer's wait-die check (port.c ldrm_ww_mutex_lock) for
     * nouveau's and vmwgfx's objects. drm_gem_vmap_unlocked arrived only in
     * v6.2. */
    ret = drm_gem_vmap(obj, &v->map);
    if (ret) { drm_gem_object_put(obj); memset(view, 0, sizeof(*view)); ldrm_leave(&f); return ret; }
    view->pixels = v->map.is_iomem ? (const void *)v->map.vaddr_iomem : v->map.vaddr;
    view->bytes = obj->size;
    view->iomem = v->map.is_iomem;
    file->device->views++;
    ldrm_leave(&f);
    return 0;
}

int linuxdrm_bo_vmap(struct linuxdrm_file *file, uint32_t handle, struct linuxdrm_bo_view *view)
{
    return bo_vmap(file, NULL, handle, view);
}

int linuxdrm_bo_vmap_object(struct linuxdrm_file *file, struct drm_gem_object *obj, struct linuxdrm_bo_view *view)
{
    if (!obj) { if (view) memset(view, 0, sizeof(*view)); return -EINVAL; }
    return bo_vmap(file, obj, 0, view);
}

int linuxdrm_bo_vunmap_checked(struct linuxdrm_file *file, struct linuxdrm_bo_view *view)
{
    struct ldrm_frame f;
    struct ldrm_view *v = view ? (struct ldrm_view *)view->priv : NULL;
    if (!file || !v || !v->obj) return -EINVAL;
    if (file->device->held) return -EBUSY;
    int ret = ldrm_enter(&f, file->device);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    drm_gem_vunmap(v->obj, &v->map);   /* amendment request 20: drm_client.c:369, the helper locks */
    drm_gem_object_put(v->obj);
    file->device->views--;
    memset(view, 0, sizeof(*view));
    ldrm_leave(&f);
    return 0;
}

int linuxdrm_bo_vunmap(struct linuxdrm_file *file, struct linuxdrm_bo_view *view)
{
    return linuxdrm_bo_vunmap_checked(file, view);
}

/* ---- held objects (fx-gpuhist round 25, lead decision 2) -------------------
 * linuxdrm.h: the reference a framebuffer holds (drm_gem_framebuffer_helper.c
 * v6.1.100 drm_gem_fb_init_with_funcs: drm_gem_object_lookup at creation,
 * -ENOENT for an unknown handle; drm_gem_fb_destroy: drm_gem_object_put).
 * The lookup and the put run as layer operations of the file's device: the
 * handle table's lock, and the module's free when the put is the last. */
int linuxdrm_bo_hold(struct linuxdrm_file *file, uint32_t handle, struct drm_gem_object **out)
{
    struct ldrm_frame f;
    if (!out) return -EINVAL;
    *out = NULL;
    if (!file) return -EINVAL;
    if (file->device->held) return -EBUSY;   /* the firmware hand-over, as linuxdrm_bo_vmap */
    if (file->device->owner_lost) { ldrm.stats.owner_lost_refusals++; return -EIO; }   /* round 6, D20 */
    int ret = ldrm_enter(&f, file->device);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    struct drm_file *priv = file->file.private_data;
    struct drm_gem_object *obj = priv ? drm_gem_object_lookup(priv, handle) : NULL;
    if (obj) ldrm.stats.bo_holds_ciuki++;
    ldrm_leave(&f);
    if (!obj) return -ENOENT;
    *out = obj;
    return 0;
}

void linuxdrm_bo_put(struct linuxdrm_file *file, struct drm_gem_object *obj)
{
    struct ldrm_frame f;
    if (!file || !obj) return;
    /* A quarantined device enters nothing: the reference stays with the
     * retained module (linuxdrm.h). A lost owner still releases. */
    if (ldrm_enter(&f, file->device)) return;
    if (__builtin_setjmp(f.jmp)) { (void)ldrm_unwound(&f); return; }
    ldrm_set_pid(file->pid);
    ldrm.stats.bo_holds_ciuki--;
    drm_gem_object_put(obj);
    ldrm_leave(&f);
}

linuxdrm_u64 linuxdrm_bo_size(const struct drm_gem_object *obj) { return obj ? obj->size : 0; }
