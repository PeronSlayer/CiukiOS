/* SPDX-License-Identifier: MIT
 * fx-intelops round 3 item 3: Linux v6.1.100 kernel and legacy DRM-core
 * services for the whole i810 module (include/ciuki_i810_linux.h), over the
 * owner platform of ci810_drm.h. Only services: every register and ring
 * sequence is upstream's. The legacy core (maps, DMA buffers, lock, AGP
 * head) is restated from the v6.1.100 files cited at each function
 * (drivers/gpu/drm/drm_{bufs,dma,lock,legacy_misc,agpsupport,memory}.c).
 * Contract: docs/design/i810-drm-complete.md. */
#include "i810_drm_internal.h"

struct ci810_device *ciuki_i810_current;
#define CUR ciuki_i810_current
#define P (&CUR->p)

struct ci810_device *ciuki_i810_enter(struct ci810_device *d)
{
    struct ci810_device *previous = CUR;
    CUR = d;
    return previous;
}
void ciuki_i810_leave(struct ci810_device *previous) { CUR = previous; }

/* ---- memory ------------------------------------------------------------- */
void *ciuki_i810_alloc(size_t n)
{
    if (!CUR || n == SIZE_MAX) return NULL;
    return P->alloc(P->ctx, n ? n : 1);
}
void ciuki_i810_free(void *p) { if (p && CUR) P->free(P->ctx, p); }
void *ciuki_i810_realloc(void *old, size_t old_bytes, size_t new_bytes)
{
    void *p = ciuki_i810_alloc(new_bytes);
    if (!p) return NULL;     /* krealloc: the old block stays valid */
    if (old) { memcpy(p, old, old_bytes < new_bytes ? old_bytes : new_bytes); ciuki_i810_free(old); }
    return p;
}
void *dma_alloc_coherent(struct device *dev, size_t size, dma_addr_t *handle, gfp_t gfp)
{
    (void)dev; (void)gfp;
    if (!CUR || size != PAGE_SIZE || !handle) return NULL;   /* the module asks for its status page only */
    uint32_t bus = 0;
    void *page = P->page_alloc(P->ctx, &bus);
    if (!page || !bus) { if (page) P->page_free(P->ctx, page, bus); return NULL; }
    memset(page, 0, PAGE_SIZE);
    *handle = bus;
    return page;
}
void dma_free_coherent(struct device *dev, size_t size, void *vaddr, dma_addr_t handle)
{
    (void)dev; (void)size;
    if (CUR && vaddr) P->page_free(P->ctx, vaddr, handle);
}

/* ---- logging (bounded per device) --------------------------------------- */
static bool same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
void ciuki_i810_log(int error, const char *function, const char *fmt, ...)
{
    if (!CUR) return;
    /* i810_wait_ring's "lockup" (3 s without head progress): the ring is
     * not draining; the glue quarantines the device after this entry. */
    if (error && same(function, "i810_wait_ring")) CUR->lockup = true;
    if (!P->log) return;
    if (CUR->log_lines >= CI810_LOG_LINES) { CUR->stats.log_dropped++; return; }
    CUR->log_lines++;
    char line[160], text[128];
    text[0] = 0;
    if (P->vformat) {
        va_list ap;
        va_start(ap, fmt);
        P->vformat(text, sizeof(text), fmt, ap);
        va_end(ap);
    }
    size_t n = 0;
    const char *head = error ? "[drm:" : "[drm] ";
    for (const char *s = head; *s && n < sizeof(line) - 1; s++) line[n++] = *s;
    if (error) {
        for (const char *s = function; *s && n < sizeof(line) - 1; s++) line[n++] = *s;
        for (const char *s = "] *ERROR* "; *s && n < sizeof(line) - 1; s++) line[n++] = *s;
    } else {
        for (const char *s = "i810: "; *s && n < sizeof(line) - 1; s++) line[n++] = *s;
    }
    for (const char *s = text; *s && *s != '\n' && n < sizeof(line) - 1; s++) line[n++] = *s;
    line[n] = 0;
    P->log(P->ctx, line);
}

/* ---- time ---------------------------------------------------------------- */
#define US_PER_JIFFY (1000000u / HZ)
unsigned long ciuki_i810_jiffies(void) { return CUR ? (unsigned long)(P->now_us(P->ctx) / US_PER_JIFFY) : 0; }
void udelay(unsigned long us) { if (CUR) P->delay_us(P->ctx, (uint32_t)us); }

/* ---- PCI and registration (drm_pci.c) -------------------------------------- */
static const struct drm_driver *registered;
static struct pci_driver *registered_pci;
/* drm_legacy_pci_init binds the driver to every matching PCI device; in
 * CiukiOS the owner of a matching device binds it with ci810_create, which
 * matches against this registration's id_table (module.c). */
int drm_legacy_pci_init(const struct drm_driver *driver, struct pci_driver *pdriver)
{
    if (!driver || !pdriver || !pdriver->id_table) return -EINVAL;
    registered = driver; registered_pci = pdriver;
    return 0;
}
void drm_legacy_pci_exit(const struct drm_driver *driver, struct pci_driver *pdriver)
{
    if (registered == driver && registered_pci == pdriver) { registered = NULL; registered_pci = NULL; }
}
const struct drm_driver *ciuki_i810_registered(const struct pci_driver **pdriver)
{
    *pdriver = registered_pci;
    return registered;
}
void pci_set_master(struct pci_dev *pdev) { (void)pdev; if (CUR) (void)P->set_master(P->ctx); }
/* No DRM device node exists: the char-device entries refuse if reached. */
int drm_open(struct inode *i, struct file *f) { (void)i; (void)f; return -ENODEV; }
int drm_release(struct inode *i, struct file *f) { (void)i; (void)f; return -ENODEV; }
long drm_ioctl(struct file *f, unsigned int c, unsigned long a) { (void)f; (void)c; (void)a; return -ENODEV; }
int drm_legacy_mmap(struct file *f, struct vm_area_struct *v) { (void)f; (void)v; return -ENODEV; }
__poll_t drm_poll(struct file *f, struct poll_table_struct *w) { (void)f; (void)w; return 0; }
long drm_compat_ioctl(struct file *f, unsigned int c, unsigned long a) { (void)f; (void)c; (void)a; return -ENODEV; }
long long noop_llseek(struct file *f, long long o, int w) { (void)f; (void)o; (void)w; return -ENODEV; }

/* drm_irq.c drm_legacy_irq_uninstall: the i810 module has no IRQ handler
 * (no DRIVER_HAVE_IRQ), so the line is never installed. */
int drm_legacy_irq_uninstall(struct drm_device *dev)
{
    if (!dev->irq_enabled) return -EINVAL;
    dev->irq_enabled = false;
    return 0;
}

/* ---- AGP head (drm_agpsupport.c:384-412, drm_legacy_agp_clear 427-449) ---- */
/* The bridge is the owner's i810 GTT (intel-gtt's i810 path in Linux):
 * aper_base/aper_size come from the platform; no aperture = NOT_SUPPORTED. */
struct drm_agp_head *drm_legacy_agp_init(struct drm_device *dev)
{
    (void)dev;
    if (!CUR || !P->aperture_bus || P->aperture_bytes < (1u << 20)) return NULL;
    struct drm_agp_head *head = kzalloc(sizeof(*head), GFP_KERNEL);
    if (!head) return NULL;
    head->agp_info.aper_base = P->aperture_bus;
    head->agp_info.aper_size = P->aperture_bytes >> 20;     /* MiB, as agp_kern_info */
    head->agp_info.cant_use_aperture = 0;
    INIT_LIST_HEAD(&head->memory);
    head->cant_use_aperture = head->agp_info.cant_use_aperture;
    head->page_mask = ~0ul;
    head->base = head->agp_info.aper_base;
    return head;
}
void ciuki_i810_agp_clear(struct drm_device *dev)
{
    struct drm_agp_mem *entry, *tempe;
    if (!dev->agp || !drm_core_check_feature(dev, DRIVER_LEGACY)) return;
    list_for_each_entry_safe(entry, tempe, &dev->agp->memory, head) {
        if (entry->owned) {
            /* An entry of DRM_IOCTL_AGP_ALLOC (fx-intelops round 4):
             * agp_unbind_memory when bound, then agp_free_memory, through
             * the owner's bridge. */
            if (entry->bound) (void)P->agp->unbind(P->ctx, entry->key);
            (void)P->agp->free(P->ctx, entry->key);
        } else if (P->agp_free) {
            /* agp_unbind_memory + agp_free_memory of the owner's GTT zone */
            P->agp_free(P->ctx, (uint32_t)(entry->bound - dev->agp->base), (uint32_t)entry->pages * PAGE_SIZE);
        }
        list_del(&entry->head);
        entry->pages = 0; entry->owned = 0; entry->handle = 0; entry->bound = 0;
    }
    INIT_LIST_HEAD(&dev->agp->memory);
    CUR->nzones = 0;
    /* drm_legacy_agp_release of an acquired bridge (drm_agpsupport.c:445-446) */
    if (dev->agp->acquired && P->agp) (void)P->agp->release(P->ctx);
    dev->agp->acquired = 0;
    dev->agp->enabled = 0;
}

/* ---- maps (drm_bufs.c drm_addmap_core 147-378, findmap 393-402,
 *      rmmap_locked 506-580; drm_memory.c ioremap 110-138) ---------------- */
static bool in_aperture(uint32_t bus, unsigned long bytes)
{
    uint64_t lo = P->aperture_bus, hi = lo + P->aperture_bytes;
    return bytes && bus >= lo && (uint64_t)bus + bytes <= hi;
}
void drm_legacy_ioremap(struct drm_local_map *map, struct drm_device *dev)
{
    (void)dev;
    /* ioremap of an AGP map: only the device's aperture is mapped (Linux
     * maps any bus range); NULL makes the caller fail as upstream does. */
    map->handle = CUR && map->type == _DRM_AGP && in_aperture(map->offset, map->size)
                      ? P->ioremap(P->ctx, map->offset, (uint32_t)map->size) : NULL;
}
void drm_legacy_ioremapfree(struct drm_local_map *map, struct drm_device *dev)
{
    (void)dev;
    if (!map->handle || !map->size || !CUR) return;
    P->iounmap(P->ctx, map->handle, (uint32_t)map->size);
}
struct drm_local_map *drm_legacy_findmap(struct drm_device *dev, unsigned int token)
{
    struct drm_map_list *entry;
    list_for_each_entry(entry, &dev->maplist, head)
        if (entry->user_token == token) return entry->map;
    return NULL;
}
static struct drm_map_list *find_matching(struct ci810_device *d, struct drm_master *master, enum drm_map_type type,
                                          uint32_t offset, enum drm_map_flags flags)
{
    struct drm_map_list *e;
    list_for_each_entry(e, &d->dev.maplist, head)
        if (e->map && e->master == master && e->map->type == type &&
            (e->map->offset == offset || (type == _DRM_SHM && (flags & _DRM_CONTAINS_LOCK))))
            return e;
    return NULL;
}
static bool token_used(struct ci810_device *d, uint64_t token)
{
    struct drm_map_list *e;
    list_for_each_entry(e, &d->dev.maplist, head)
        if (e->user_token == token) return true;
    return false;
}
int ciuki_i810_addmap(struct ci810_device *d, struct drm_master *master, enum drm_map_type type, uint32_t offset,
                      uint32_t bytes, enum drm_map_flags flags, void *handle, uint32_t *token)
{
    if (!token) return -EINVAL;
    if ((flags & _DRM_REMOVABLE) && type != _DRM_SHM) return -EINVAL;
    unsigned long size = type == _DRM_SHM ? PAGE_ALIGN((unsigned long)bytes) : bytes;
    if (type != _DRM_SHM && ((offset & ~PAGE_MASK) || (size & ~PAGE_MASK))) return -EINVAL;
    if (!size) return -EINVAL;
    struct drm_map_list *dup = NULL;
    switch (type) {
    case _DRM_FRAME_BUFFER:
        /* drm_addmap_core 211-247: a record of the frame buffer range (a
         * write-combining MTRR on x86, no kernel mapping). Inside the
         * device's aperture only (Linux: any non-RAM range). */
        if (!in_aperture(offset, size)) return -EINVAL;
        dup = find_matching(d, master, type, offset, flags);
        if (dup) { dup->map->size = size; *token = (uint32_t)dup->user_token; return 0; }
        handle = NULL;
        break;
    case _DRM_REGISTERS:
        /* The register BAR of the bound device only (Linux: any non-RAM). */
        if (offset < P->mmio_bus || (uint64_t)offset + size > (uint64_t)P->mmio_bus + P->mmio_bytes) return -EINVAL;
        dup = find_matching(d, master, type, offset, flags);
        if (dup) { dup->map->size = size; *token = (uint32_t)dup->user_token; return 0; }
        handle = (void *)(P->mmio + (offset - P->mmio_bus));     /* ioremap of the owner's mapping */
        break;
    case _DRM_SHM:
        /* drm_addmap_core 248-291: an existing lock SAREA of this master is
         * returned (find_matching); a second lock SAREA is -EBUSY. */
        dup = find_matching(d, master, type, offset, flags);
        if (dup) { dup->map->size = size; *token = (uint32_t)dup->user_token; return 0; }
        if (!handle) return -ENOMEM;
        if ((flags & _DRM_CONTAINS_LOCK) && master->lock.hw_lock) return -EBUSY;
        offset = (uint32_t)(uintptr_t)handle;
        break;
    case _DRM_AGP: {
        if (!d->dev.agp) return -EINVAL;
        struct drm_agp_head *agp = d->dev.agp;
        if (offset < agp->base || offset > agp->base + agp->agp_info.aper_size * 1024ul * 1024ul - 1)
            offset += (uint32_t)agp->base;
        struct drm_agp_mem *z;
        bool valid = false;
        list_for_each_entry(z, &agp->memory, head)
            if (offset >= z->bound && (uint64_t)offset + size <= (uint64_t)z->bound + (uint64_t)z->pages * PAGE_SIZE) {
                valid = true;
                break;
            }
        if (!list_empty(&agp->memory) && !valid) return -EPERM;
        handle = NULL;
        break;
    }
    default:
        return -EINVAL;
    }
    /* A free slot (drm_legacy_rmmap_locked leaves holes). */
    int slot = 0;
    while (slot < CI810_MAPS && d->maps[slot].map) slot++;
    if (slot >= CI810_MAPS) return -ENOMEM;
    struct drm_local_map *m = &d->map[slot];
    struct drm_map_list *e = &d->maps[slot];
    *m = (struct drm_local_map){ .offset = offset, .size = size, .type = type, .flags = flags, .handle = handle, .mtrr = -1 };
    if (type == _DRM_AGP) m->mtrr = d->dev.agp->agp_mtrr;
    /* drm_map_handle (drm_bufs.c:90-140): key is the offset's page (the SHM
     * handle's page); a token with bits above 32 (BITS_PER_LONG 64, host
     * models) or a taken key gets a hashed one above DRM_MAP_HASH_OFFSET
     * (0x10000000). */
    uint64_t key = ((uint64_t)(type == _DRM_SHM ? (uintptr_t)handle : offset) >> PAGE_SHIFT) << PAGE_SHIFT;
    for (uint32_t n = 0; key > UINT32_MAX || token_used(d, key); n++) key = 0x10000000u + ((uint64_t)n << PAGE_SHIFT);
    e->map = m; e->user_token = key; e->master = master;
    list_add(&e->head, &d->dev.maplist);
    d->nmaps++;
    if (type == _DRM_SHM && (flags & _DRM_CONTAINS_LOCK)) master->lock.hw_lock = handle;
    *token = (uint32_t)key;
    return 0;
}
/* drm_legacy_rmmaps of every map (deviation: at lastclose, not at master
 * destroy, so no remaining file sees a freed SAREA; design section 3). */
static void release_shm(struct ci810_device *d, struct drm_map_list *e)
{
    struct drm_local_map *m = e->map;
    if (e->master && e->master->lock.hw_lock == (void *)m->handle) {
        e->master->lock.hw_lock = NULL;
        e->master->lock.file_priv = NULL;
        wake_up_interruptible(&e->master->lock.lock_queue);
    }
    /* A context's SAREA association dies with its map (drm_legacy_ctxbitmap). */
    for (int i = 0; i < CI810_CONTEXTS; i++)
        if (d->ctx[i].sarea == m) d->ctx[i].sarea = NULL;
    if (m->handle == d->sarea) { d->sarea = NULL; d->sarea_bytes = 0; }
    P->free(P->ctx, m->handle);                 /* vfree of the vmalloc_user pages */
    m->handle = NULL;
}
void ciuki_i810_rmmaps(struct ci810_device *d)
{
    struct drm_map_list *e, *t;
    list_for_each_entry_safe(e, t, &d->dev.maplist, head) {
        if (e->map->type == _DRM_SHM) release_shm(d, e);
        list_del(&e->head);
        e->map = NULL;
    }
    INIT_LIST_HEAD(&d->dev.maplist);
    d->nmaps = 0;
}
struct drm_map_list *ciuki_i810_maplist_of(struct ci810_device *d, const struct drm_local_map *m)
{
    struct drm_map_list *e;
    list_for_each_entry(e, &d->dev.maplist, head)
        if (e->map == m) return e;
    return NULL;
}
/* drm_legacy_rmmap_locked (drm_bufs.c 506-580) for the map types this
 * device creates: registers and frame buffer drop their record (the owner
 * keeps its mapping), SHM frees its pages and a lock it contains, AGP
 * drops its record. */
int ciuki_i810_rmmap(struct ci810_device *d, struct drm_local_map *m)
{
    struct drm_map_list *e = ciuki_i810_maplist_of(d, m);
    if (!e) return -EINVAL;
    if (m->type == _DRM_SHM) release_shm(d, e);
    list_del(&e->head);
    e->map = NULL;
    d->nmaps--;
    return 0;
}

/* ---- DMA buffers (drm_dma.c 44-160, drm_bufs.c drm_legacy_addbufs_agp 718-878) */
int ciuki_i810_dma_setup(struct drm_device *dev)
{
    if (!drm_core_check_feature(dev, DRIVER_HAVE_DMA) || !drm_core_check_feature(dev, DRIVER_LEGACY)) return 0;
    dev->buf_use = 0;
    atomic_set(&dev->buf_alloc, 0);
    dev->dma = kzalloc(sizeof(*dev->dma), GFP_KERNEL);
    return dev->dma ? 0 : -ENOMEM;
}
void ciuki_i810_dma_takedown(struct drm_device *dev)
{
    struct drm_device_dma *dma = dev->dma;
    if (!drm_core_check_feature(dev, DRIVER_HAVE_DMA) || !drm_core_check_feature(dev, DRIVER_LEGACY) || !dma) return;
    for (int i = 0; i <= DRM_MAX_ORDER; i++) {
        /* seg_count stays 0: AGP buffers have no PCI segments */
        if (dma->bufs[i].buf_count) {
            for (int j = 0; j < dma->bufs[i].buf_count; j++) kfree(dma->bufs[i].buflist[j].dev_private);
            kfree(dma->bufs[i].buflist);
        }
    }
    kfree(dma->buflist);
    kfree(dma->pagelist);
    kfree(dev->dma);
    dev->dma = NULL;
}
static void free_buffer(struct drm_buf *buf)     /* drm_legacy_free_buffer */
{
    buf->waiting = 0; buf->pending = 0; buf->file_priv = NULL; buf->used = 0;
}
void ciuki_i810_free_buffer(struct drm_buf *buf) { free_buffer(buf); }
void ciuki_i810_reclaim_buffers(struct drm_device *dev, struct drm_file *file_priv)
{
    struct drm_device_dma *dma = dev->dma;
    if (!dma) return;
    for (int i = 0; i < dma->buf_count; i++)
        if (dma->buflist[i]->file_priv == file_priv) {
            switch (dma->buflist[i]->list) {
            case DRM_LIST_NONE: free_buffer(dma->buflist[i]); break;
            case DRM_LIST_WAIT: dma->buflist[i]->list = DRM_LIST_RECLAIM; break;
            default: break;   /* already on hardware */
            }
        }
}
static void cleanup_buf_error(struct drm_buf_entry *entry)   /* drm_cleanup_buf_error, AGP entry */
{
    if (entry->buf_count) {
        for (int i = 0; i < entry->buf_count; i++) kfree(entry->buflist[i].dev_private);
        kfree(entry->buflist);
        entry->buflist = NULL;
        entry->buf_count = 0;
    }
}
int ciuki_i810_addbufs_agp(struct drm_device *dev, struct drm_buf_desc *request)
{
    struct drm_device_dma *dma = dev->dma;
    if (!dma || !dev->agp) return -EINVAL;
    int count = request->count;
    int order = order_base_2((unsigned long)(unsigned)request->size);
    int size = 1 << order;
    int alignment = (request->flags & _DRM_PAGE_ALIGN) ? (int)PAGE_ALIGN((unsigned long)size) : size;
    int page_order = order - PAGE_SHIFT > 0 ? order - PAGE_SHIFT : 0;
    int total = (int)(PAGE_SIZE << page_order);
    int byte_count = 0;
    unsigned long agp_offset = dev->agp->base + request->agp_start;
    if (order < DRM_MIN_ORDER || order > DRM_MAX_ORDER) return -EINVAL;
    /* Make sure buffers are located in AGP memory that we own */
    struct drm_agp_mem *agp_entry;
    int valid = 0;
    list_for_each_entry(agp_entry, &dev->agp->memory, head)
        if (agp_offset >= agp_entry->bound &&
            (uint64_t)agp_offset + (uint64_t)total * (uint64_t)(unsigned)count <=
                (uint64_t)agp_entry->bound + (uint64_t)agp_entry->pages * PAGE_SIZE) {
            valid = 1;
            break;
        }
    if (!list_empty(&dev->agp->memory) && !valid) return -EINVAL;
    if (dev->buf_use) return -EBUSY;
    atomic_inc(&dev->buf_alloc);
    struct drm_buf_entry *entry = &dma->bufs[order];
    if (entry->buf_count) { atomic_dec(&dev->buf_alloc); return -ENOMEM; }   /* May only call once for each order */
    if (count < 0 || count > 4096) { atomic_dec(&dev->buf_alloc); return -EINVAL; }
    entry->buflist = kcalloc((size_t)count, sizeof(*entry->buflist), GFP_KERNEL);
    if (!entry->buflist) { atomic_dec(&dev->buf_alloc); return -ENOMEM; }
    entry->buf_size = size;
    entry->page_order = page_order;
    unsigned long offset = 0;
    while (entry->buf_count < count) {
        struct drm_buf *buf = &entry->buflist[entry->buf_count];
        buf->idx = dma->buf_count + entry->buf_count;
        buf->total = alignment;
        buf->order = order;
        buf->used = 0;
        buf->offset = dma->byte_count + offset;
        buf->bus_address = agp_offset + offset;
        buf->address = (void *)(agp_offset + offset);
        buf->next = NULL;
        buf->waiting = 0;
        buf->pending = 0;
        buf->file_priv = NULL;
        buf->dev_priv_size = dev->driver->dev_priv_size;
        buf->dev_private = kzalloc((size_t)buf->dev_priv_size, GFP_KERNEL);
        if (!buf->dev_private) {
            entry->buf_count = count;     /* Set count correctly so we free the proper amount. */
            cleanup_buf_error(entry);
            atomic_dec(&dev->buf_alloc);
            return -ENOMEM;
        }
        offset += (unsigned long)alignment;
        entry->buf_count++;
        byte_count += (int)(PAGE_SIZE << page_order);
    }
    struct drm_buf **temp = ciuki_i810_realloc(dma->buflist, (size_t)dma->buf_count * sizeof(*dma->buflist),
                                               (size_t)(dma->buf_count + entry->buf_count) * sizeof(*dma->buflist));
    if (!temp) { cleanup_buf_error(entry); atomic_dec(&dev->buf_alloc); return -ENOMEM; }
    dma->buflist = temp;
    for (int i = 0; i < entry->buf_count; i++) dma->buflist[i + dma->buf_count] = &entry->buflist[i];
    dma->buf_count += entry->buf_count;
    dma->seg_count += entry->seg_count;
    dma->page_count += byte_count >> PAGE_SHIFT;
    dma->byte_count += (unsigned long)byte_count;
    request->count = entry->buf_count;
    request->size = size;
    dma->flags = _DRM_DMA_USE_AGP;
    atomic_dec(&dev->buf_alloc);
    return 0;
}

/* ---- buffer mappings (mm/util.c vm_mmap, mm/mmap.c do_mmap, vm_munmap) ------ */
/* The mapping a GETBUF grants is a kernel staging view of the buffer's
 * pages; the f_op->mmap of the file (i810_mmap_buffers) runs on it as in
 * Linux, and its io_remap_pfn_range records which device range the view
 * stands for. The device range itself is never mapped for the caller
 * (D5); module.c copies the view into the DMA buffer when the buffer is
 * dispatched. */
struct ci810_view *ciuki_i810_view_of(struct ci810_device *d, const void *pages)
{
    for (int i = 0; pages && i < CI810_VIEWS; i++)
        if (d->view[i].used && d->view[i].pages == pages) return &d->view[i];
    return NULL;
}
unsigned long vm_mmap(struct file *filp, unsigned long addr, unsigned long len, unsigned long prot,
                      unsigned long flag, unsigned long offset)
{
    (void)addr;
    if (!CUR || !filp || !filp->f_op || !filp->f_op->mmap) return (unsigned long)-ENODEV;
    if (offset & ~PAGE_MASK) return (unsigned long)-EINVAL;          /* vm_mmap: offset_in_page */
    if (!len || PAGE_ALIGN(len) < len) return (unsigned long)(len ? -ENOMEM : -EINVAL);
    if (!(flag & MAP_SHARED)) return (unsigned long)-EINVAL;          /* the only mapping the module makes */
    struct ci810_view *v = NULL;
    for (int i = 0; i < CI810_VIEWS && !v; i++) if (!CUR->view[i].used) v = &CUR->view[i];
    if (!v) return (unsigned long)-ENOMEM;
    void *pages = ciuki_i810_alloc(PAGE_ALIGN(len));
    if (!pages) return (unsigned long)-ENOMEM;
    *v = (struct ci810_view){ .pages = pages, .bytes = PAGE_ALIGN(len), .owner = filp, .used = true };
    struct vm_area_struct vma = {
        .vm_start = (unsigned long)pages, .vm_end = (unsigned long)pages + PAGE_ALIGN(len),
        .vm_pgoff = offset >> PAGE_SHIFT,
        .vm_flags = VM_SHARED | ((prot & PROT_READ) ? VM_READ : 0) | ((prot & PROT_WRITE) ? VM_WRITE : 0),
        .vm_file = filp,
    };
    int e = filp->f_op->mmap(filp, &vma);
    if (e || !v->remapped) {
        ciuki_i810_free(pages);
        *v = (struct ci810_view){ 0 };
        return (unsigned long)(long)(e ? e : -EINVAL);
    }
    return vma.vm_start;
}
int io_remap_pfn_range(struct vm_area_struct *vma, unsigned long addr, unsigned long pfn, unsigned long size,
                       pgprot_t prot)
{
    (void)prot;
    struct ci810_view *v = CUR ? ciuki_i810_view_of(CUR, (void *)vma->vm_start) : NULL;
    if (!v || addr != vma->vm_start || size > vma->vm_end - vma->vm_start) return -EINVAL;
    uint64_t bus = (uint64_t)pfn << PAGE_SHIFT;
    if (bus > UINT32_MAX || !in_aperture((uint32_t)bus, size)) return -EINVAL;   /* DMA buffers live in the aperture */
    v->bus = (uint32_t)bus;
    v->remapped = true;
    return 0;
}
/* Linux tears a process's mappings down with its mm; a CiukiOS file's views
 * go when the file closes (after the reclaim has marked them unmapped). */
void ciuki_i810_drop_views(struct ci810_device *d, const struct file *owner)
{
    for (int i = 0; i < CI810_VIEWS; i++)
        if (d->view[i].used && d->view[i].owner == owner) {
            ciuki_i810_free(d->view[i].pages);
            d->view[i] = (struct ci810_view){ 0 };
        }
}
int vm_munmap(unsigned long start, size_t len)
{
    struct ci810_view *v = CUR ? ciuki_i810_view_of(CUR, (void *)start) : NULL;
    if (!v || PAGE_ALIGN(len) != v->bytes) return -EINVAL;
    ciuki_i810_free(v->pages);
    *v = (struct ci810_view){ 0 };
    return 0;
}

/* ---- the hardware lock (drm_lock.c 59-353) ---------------------------------- */
int ciuki_i810_lock_take(struct drm_lock_data *lock_data, unsigned int context)
{
    unsigned int old, new, prev;
    volatile unsigned int *lock = &lock_data->hw_lock->lock;
    spin_lock_bh(&lock_data->spinlock);
    do {
        old = *lock;
        if (old & _DRM_LOCK_HELD) new = old | _DRM_LOCK_CONT;
        else new = context | _DRM_LOCK_HELD |
                   ((lock_data->user_waiters + lock_data->kernel_waiters > 1) ? _DRM_LOCK_CONT : 0);
        prev = cmpxchg(lock, old, new);
    } while (prev != old);
    spin_unlock_bh(&lock_data->spinlock);
    if (_DRM_LOCKING_CONTEXT(old) == context && (old & _DRM_LOCK_HELD)) {
        if (context != DRM_KERNEL_CONTEXT) DRM_ERROR("%u holds heavyweight lock\n", context);
        return 0;
    }
    if (_DRM_LOCKING_CONTEXT(new) == context && (new & _DRM_LOCK_HELD)) return 1;   /* Have lock */
    return 0;
}
static int lock_transfer(struct drm_lock_data *lock_data, unsigned int context)
{
    unsigned int old, new, prev;
    volatile unsigned int *lock = &lock_data->hw_lock->lock;
    lock_data->file_priv = NULL;
    do {
        old = *lock;
        new = context | _DRM_LOCK_HELD;
        prev = cmpxchg(lock, old, new);
    } while (prev != old);
    return 1;
}
int ciuki_i810_lock_free(struct drm_lock_data *lock_data, unsigned int context)
{
    unsigned int old, new, prev;
    volatile unsigned int *lock = &lock_data->hw_lock->lock;
    spin_lock_bh(&lock_data->spinlock);
    if (lock_data->kernel_waiters != 0) {
        lock_transfer(lock_data, 0);
        lock_data->idle_has_lock = 1;
        spin_unlock_bh(&lock_data->spinlock);
        return 1;
    }
    spin_unlock_bh(&lock_data->spinlock);
    do {
        old = *lock;
        new = _DRM_LOCKING_CONTEXT(old);
        prev = cmpxchg(lock, old, new);
    } while (prev != old);
    if (_DRM_LOCK_IS_HELD(old) && _DRM_LOCKING_CONTEXT(old) != context) {
        DRM_ERROR("%u freed heavyweight lock held by %u\n", context, _DRM_LOCKING_CONTEXT(old));
        return 1;
    }
    wake_up_interruptible(&lock_data->lock_queue);
    return 0;
}
void drm_legacy_idlelock_take(struct drm_lock_data *lock_data)
{
    spin_lock_bh(&lock_data->spinlock);
    lock_data->kernel_waiters++;
    if (!lock_data->idle_has_lock) {
        spin_unlock_bh(&lock_data->spinlock);
        int ret = ciuki_i810_lock_take(lock_data, DRM_KERNEL_CONTEXT);
        spin_lock_bh(&lock_data->spinlock);
        if (ret == 1) lock_data->idle_has_lock = 1;
    }
    spin_unlock_bh(&lock_data->spinlock);
}
void drm_legacy_idlelock_release(struct drm_lock_data *lock_data)
{
    unsigned int old, prev;
    volatile unsigned int *lock = &lock_data->hw_lock->lock;
    spin_lock_bh(&lock_data->spinlock);
    if (--lock_data->kernel_waiters == 0 && lock_data->idle_has_lock) {
        do {
            old = *lock;
            prev = cmpxchg(lock, old, DRM_KERNEL_CONTEXT);
        } while (prev != old);
        wake_up_interruptible(&lock_data->lock_queue);
        lock_data->idle_has_lock = 0;
    }
    spin_unlock_bh(&lock_data->spinlock);
}
int ciuki_i810_i_have_hw_lock(struct drm_file *file_priv)
{
    struct drm_master *master = file_priv->master;
    return file_priv->lock_count && master->lock.hw_lock && _DRM_LOCK_IS_HELD(master->lock.hw_lock->lock) &&
           master->lock.file_priv == file_priv;
}
