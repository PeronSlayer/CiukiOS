/* SPDX-License-Identifier: MIT
 * fx-intelops round 3 item 3: the whole Linux v6.1.100 drivers/gpu/drm/i810
 * (i810_dma.c: DMA buffer freelist in the hardware status page, LP ring
 * dispatch of vertex/clear/swap/flip/XvMC batches, SAREA state verification
 * as emitted, overlay, quiescence and lifecycle; i810_drv.c: the driver,
 * its PCI table and module init) compiled in its Linux branch against the
 * service headers of include/, followed by the registration replacement:
 * device and file lifecycle in Linux order (drm_file.c drm_open_helper /
 * drm_file_free / drm_lastclose), drm_ioctl permission rules, the DRM lock
 * ioctls, the master's legacy-core ioctls (maps, AGP zones, ADD_BUFS) and
 * the D5 admission of every submission (design section 4).
 * Contract: docs/design/i810-drm-complete.md. */
#include "i810_drm_internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wpointer-arith"
#pragma clang diagnostic ignored "-Wint-to-pointer-cast"
#pragma clang diagnostic ignored "-Wpointer-to-int-cast"
#pragma clang diagnostic ignored "-Wpointer-sign"
#include "../../../../../../third_party/linux-dri1-drm/i810/i810_dma.c"
#include "../../../../../../third_party/linux-dri1-drm/i810/i810_drv.c"
#pragma clang diagnostic pop

/* ---- module init, device ---------------------------------------------------- */
static bool module_loaded;
static int storage_free_locked(struct ci810_file *, uint32_t);
static bool in_table(uint16_t device)
{
    const struct pci_driver *pdriver = NULL;
    if (ciuki_i810_registered(&pdriver) != &driver || !pdriver) return false;
    for (const struct pci_device_id *id = pdriver->id_table; id->vendor; id++)
        if (id->vendor == 0x8086 && id->device == device) return true;
    return false;
}
static bool platform_valid(const struct ci810_platform *p)
{
    return p && p->mmio && p->mmio_bytes >= 0x80000u && p->alloc && p->free && p->page_alloc && p->page_free &&
           p->ioremap && p->iounmap && p->now_us && p->delay_us && p->set_master;
}
static drm_i810_private_t *priv(struct ci810_device *d) { return d->dev.dev_private; }
static const struct ci810_file *context_file(const struct ci810_device *, unsigned);
/* Called inside a busy entry. Cleanup frees DMA-visible memory: upstream
 * i810_dma_cleanup does not drain or restore HWS_PGA. A timeout retains
 * the file, status page, maps and AGP backing instead of freeing them. */
static int drain_locked(struct ci810_device *d)
{
    if (d->lost) return -EIO;
    if (d->p.access) { int e = d->p.access(d->p.ctx); if (e) return e; }
    if (!priv(d) || !priv(d)->ring.virtual_start || !priv(d)->hw_status_page) return 0;
    drm_i810_private_t *dev_priv = priv(d);
    /* LeaveVT disables the ring before I810DRICloseScreen's CLEANUP.
     * Do not submit a flush to a disabled ring. The owner's independent
     * INSTDONE/GTT proof, and retired module buffers, must both agree. */
    if (!(I810_READ(LP_RING + RING_LEN) & 1u)) {
        uint32_t done = I810_READ16(0x2090);
        if (done == 0xffffu || (done & 0x7bu) != 0x7bu || I810_READ(0x2024)) return -EBUSY;
        return ci810_engine_idle(d);
    }
    d->lockup = false;
    int e = driver.dma_quiescent(&d->dev);
    if (d->lockup) { d->lost = true; d->stats.lockups++; d->lockup = false; return -EIO; }
    return e ? e : d->p.access ? d->p.access(d->p.ctx) : 0;
}

struct ci810_device *ci810_create(const struct ci810_platform *p, uint16_t pci_device)
{
    if (!platform_valid(p) || (ciuki_i810_current && ciuki_i810_current->busy)) return NULL;
    struct ci810_device *d = p->alloc(p->ctx, sizeof(*d));
    if (!d) return NULL;
    memset(d, 0, sizeof(*d));
    d->p = *p; d->pci_device = pci_device;
    d->pdev.vendor = 0x8086; d->pdev.device = pci_device;
    d->dev.dev = &d->pdev.dev; d->dev.driver = &driver; d->dev.ciuki = d; d->dev.master = &d->master;
    d->minor.dev = &d->dev;
    INIT_LIST_HEAD(&d->dev.maplist);
    struct ci810_device *previous = ciuki_i810_enter(d);
    if (!module_loaded) module_loaded = ciuki_i810_module_init() == 0;   /* i810_init */
    int e = module_loaded && in_table(pci_device) ? driver.load(&d->dev, 0) : -ENODEV;  /* i810_driver_load */
    if (e && d->dev.agp) { kfree(d->dev.agp); d->dev.agp = NULL; }
    ciuki_i810_leave(previous);
    if (e) { p->free(p->ctx, d); return NULL; }
    d->loaded = true;
    return d;
}
int ci810_destroy(struct ci810_device *d)
{
    if (!d) return 0;
    if (d->open_count || ciuki_i810_busy(d) || d->idle_locked) return -EBUSY;
    struct ci810_device *previous = ciuki_i810_enter(d);
    if (d->dev.agp) {                                   /* drm_pci.c drm_legacy_pci_agp_destroy (123-131) */
        ciuki_i810_agp_clear(&d->dev);
        kfree(d->dev.agp);
        d->dev.agp = NULL;
    }
    ciuki_i810_leave(previous);
    d->p.free(d->p.ctx, d);
    return 0;
}

/* ---- files (drm_file.c drm_open_helper, drm_file_free 245-290, drm_lastclose 451-461) */
/* drm_legacy_ctxbitmap_next (drm_context.c:80-89): the lowest free handle
 * from DRM_RESERVED_CONTEXTS. The glue's per-file contexts (ci810_lock)
 * come from the same space, so a handle never names two contexts. */
static bool context_taken(const struct ci810_device *d, unsigned handle)
{
    for (int i = 0; i < CI810_CONTEXTS; i++)
        if (d->ctx[i].used && d->ctx[i].handle == handle) return true;
    for (const struct ci810_file *f = d->files; f; f = f->next)
        if (f->context == handle) return true;
    return false;
}
static unsigned context_alloc(const struct ci810_device *d)
{
    for (unsigned handle = DRM_RESERVED_CONTEXTS; handle < 0x10000u; handle++)
        if (!context_taken(d, handle)) return handle;
    return 0;
}
static struct ci810_file *file_open(struct ci810_device *d, bool master)
{
    if (!d || !d->loaded || ciuki_i810_busy(d) || d->idle_locked || d->lost || (master && d->master_file)) return NULL;
    if (d->p.access && d->p.access(d->p.ctx)) return NULL;
    struct ci810_file *f = d->p.alloc(d->p.ctx, sizeof(*f));
    if (!f) return NULL;
    memset(f, 0, sizeof(*f));
    f->d = d;
    f->filp.f_op = driver.fops;
    f->filp.private_data = &f->f;
    f->f = (struct drm_file){ .authenticated = true, .is_master = master, .master = &d->master, .minor = &d->minor,
                              .filp = &f->filp, .ciuki = f };
    if (d->open_count == 0) {                           /* drm_legacy_setup (drm_legacy_misc.c:57-73) */
        struct ci810_device *previous = ciuki_i810_enter(d);
        int e = ciuki_i810_dma_setup(&d->dev);
        ciuki_i810_leave(previous);
        if (e) { d->p.free(d->p.ctx, f); return NULL; }
    }
    /* drm_legacy_ctxbitmap_next: handles above DRM_KERNEL_CONTEXT (0). */
    f->context = context_alloc(d);
    if (!f->context) {
        if (d->open_count == 0) { struct ci810_device *previous = ciuki_i810_enter(d); ciuki_i810_dma_takedown(&d->dev); ciuki_i810_leave(previous); }
        d->p.free(d->p.ctx, f);
        return NULL;
    }
    f->next = d->files; d->files = f;
    d->open_count++;
    d->stats.open_files = (uint32_t)d->open_count;
    if (master) d->master_file = f;
    return f;
}
struct ci810_file *ci810_open_master(struct ci810_device *d) { return file_open(d, true); }
struct ci810_file *ci810_open(struct ci810_device *d) { return file_open(d, false); }
unsigned ci810_context(const struct ci810_file *f) { return f ? f->context : 0; }
bool ci810_file_master(const struct ci810_file *f) { return f && f->d->master_file == f; }
bool ci810_has_master(const struct ci810_device *d) { return d && d->master_file; }
int ci810_stop_ready(const struct ci810_device *d)
{ return !d ? 0 : ciuki_i810_busy(d) || d->idle_locked ? -EBUSY : d->lost && !d->retired ? -EIO : 0; }
int ci810_retire_ready(struct ci810_device *d)
{
    if (!d || !d->lost) return 0;
    if (ciuki_i810_busy(d) || d->idle_locked) return -EBUSY;
    if (d->p.access) { int e = d->p.access(d->p.ctx); if (e) return e; }
    volatile uint8_t *m = d->p.mmio;
    uint32_t done = *(volatile uint16_t *)(m + 0x2090);
    if (done == 0xffff || (done & 0x7b) != 0x7b || *(volatile uint32_t *)(m + 0x2024)) return -EIO;
    const unsigned ring[] = {0x2030, 0x2040};
    for (unsigned i = 0; i < 2; i++) {
        uint32_t control = *(volatile uint32_t *)(m + ring[i] + 12);
        if (control == UINT32_MAX || ((control & 1u) &&
            ((*(volatile uint32_t *)(m + ring[i]) & 0x1ffff8u) !=
             (*(volatile uint32_t *)(m + ring[i] + 4) & 0x1ffffcu)))) return -EBUSY;
    }
    d->retired = true;
    return 0;
}
bool ci810_sarea_valid(const struct ci810_device *d, uint64_t token, uint32_t offset)
{
    if (!d || !d->master_file || !d->sarea || offset < sizeof(struct drm_hw_lock) || (offset & 3u) || offset > d->sarea_bytes ||
        sizeof(drm_i810_sarea_t) > d->sarea_bytes - offset) return false;
    for (int i = 0; i < CI810_MAPS; i++)
        if (d->maps[i].map == &d->map[i] && d->map[i].handle == d->sarea && d->maps[i].user_token == token)
            return true;
    return false;
}

static void lastclose(struct ci810_device *d)
{
    driver.lastclose(&d->dev);                          /* i810_driver_lastclose: i810_dma_cleanup */
    if (d->p.screen_changed) d->p.screen_changed(d->p.ctx);
    /* drm_legacy_dev_reinit (drm_legacy_misc.c:77-99) */
    if (d->dev.irq_enabled) (void)drm_legacy_irq_uninstall(&d->dev);
    ciuki_i810_agp_clear(&d->dev);
    ciuki_i810_dma_takedown(&d->dev);
    ciuki_i810_rmmaps(d);
    d->lost = false;
    d->retired = false;
    d->log_lines = 0;
}
int ci810_close(struct ci810_file *f)
{
    if (!f) return 0;
    if (f->waiters) return -EBUSY;
    struct ci810_device *d = f->d;
    /* preclose/reclaim emit on the ring: not during a borrow (retry). */
    if (ciuki_i810_busy(d) || d->idle_locked) return -EBUSY;
    if (d->lost && !d->retired) return -EIO;
    if (d->p.access) { int e = d->p.access(d->p.ctx); if (e) return e; }
    struct ci810_device *previous = ciuki_i810_enter(d);
    d->busy = true;
    int e = 0;
    for (int i = 0; i < CI810_AGP_ZONES; i++) if (d->zone[i].native_file &&
        (d->zone[i].native_file == f || d->master_file == f)) {
        if (!d->retired || d->zone[i].native_file != f) { e = -EBUSY; break; }
        e = storage_free_locked(f, (uint32_t)d->zone[i].handle);
        if (e) break;
    }
    if (!e && !d->retired) {
        driver.preclose(&d->dev, &f->f);                /* original ring reclaim only when healthy */
        e = d->lockup ? -EIO : drain_locked(d);
    }
    if (e) {
        if (d->lockup) { d->lost = true; d->stats.lockups++; d->lockup = false; }
        d->busy = false;
        ciuki_i810_leave(previous);
        return e;
    }
    /* drm_legacy_lock_master_cleanup: light locks have no file_priv.
     * Resolve their context before flushing this master's context list. */
    struct drm_lock_data *lock = &f->f.master->lock;
    if (f == d->master_file && lock->hw_lock && _DRM_LOCK_IS_HELD(lock->hw_lock->lock) &&
        context_file(d, _DRM_LOCKING_CONTEXT(lock->hw_lock->lock)) == f)
        (void)ciuki_i810_lock_free(lock, _DRM_LOCKING_CONTEXT(lock->hw_lock->lock));
    if (ciuki_i810_i_have_hw_lock(&f->f))               /* drm_legacy_lock_release (drm_lock.c:339-353) */
        (void)ciuki_i810_lock_free(&f->f.master->lock, _DRM_LOCKING_CONTEXT(f->f.master->lock.hw_lock->lock));
    if (!d->retired) ciuki_i810_reclaim_buffers(&d->dev, &f->f); /* no ring emission on retirement */
    else for (int i = 0; d->dev.dma && i < d->dev.dma->buf_count; i++)
        if (d->dev.dma->buflist[i]->file_priv == &f->f)
            d->dev.dma->buflist[i]->file_priv = NULL; /* never retain a freed file tag */
    ciuki_i810_drop_views(d, &f->filp);
    for (int i = 0; i < CI810_CONTEXTS; i++)            /* drm_legacy_ctxbitmap_flush (drm_context.c:150-172) */
        if (d->ctx[i].used && d->ctx[i].tag == f) d->ctx[i] = (struct ci810_ctx){ 0 };
    for (struct ci810_file **link = &d->files; *link; link = &(*link)->next)
        if (*link == f) { *link = f->next; break; }
    if (f->f.master->lock.file_priv == &f->f) f->f.master->lock.file_priv = NULL;
    if (d->master_file == f) {
        d->master_file = NULL;
        if (d->p.screen_changed) d->p.screen_changed(d->p.ctx);
    }
    if (--d->open_count == 0) lastclose(d);
    if (d->lockup) { d->lost = d->open_count != 0; d->stats.lockups++; d->lockup = false; }
    d->stats.open_files = (uint32_t)d->open_count;
    d->busy = false;
    ciuki_i810_leave(previous);
    d->p.free(d->p.ctx, f);
    return 0;
}

/* ---- master services (drm_bufs.c, drm_agpsupport.c ioctls) -------------------- */
/* DRM_IOCTL_ADD_MAP / ADD_BUFS / AGP_BIND are DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY. */
/* A free drm_agp_mem record (freed entries leave holes). */
static struct drm_agp_mem *zone_slot(struct ci810_device *d)
{
    for (int i = 0; i < CI810_AGP_ZONES; i++)
        if (!d->zone[i].handle) return &d->zone[i];
    return NULL;
}
static bool is_master(const struct ci810_file *f)
{ return f && f->f.is_master && f->d->master_file == f && !f->dropped; }    /* drm_is_current_master */
int ci810_add_map(struct ci810_file *f, enum ci810_map kind, uint32_t offset, uint32_t bytes, uint32_t *token)
{
    if (!is_master(f)) return -EACCES;
    if (kind != CI810_MAP_REGISTERS && kind != CI810_MAP_AGP) return -EINVAL;
    struct ci810_device *previous = ciuki_i810_enter(f->d);
    int e = ciuki_i810_addmap(f->d, &f->d->master, kind == CI810_MAP_REGISTERS ? _DRM_REGISTERS : _DRM_AGP, offset,
                              bytes, (enum drm_map_flags)0, NULL, token);
    ciuki_i810_leave(previous);
    return e;
}
int ci810_add_sarea(struct ci810_file *f, uint32_t bytes, uint32_t *token)
{
    if (!is_master(f)) return -EACCES;
    struct ci810_device *d = f->d;
    /* DRISAREA (XF86DRISAREARec) then drm_i810_sarea_t: the lock is the
     * first word; I810_INIT's sarea_priv_offset is checked against it. */
    if (d->sarea || bytes < sizeof(struct drm_hw_lock) + sizeof(drm_i810_sarea_t) || bytes > (1u << 20)) return -EINVAL;
    uint32_t size = (uint32_t)PAGE_ALIGN((unsigned long)bytes);
    void *sarea = d->p.alloc(d->p.ctx, size);         /* vmalloc_user: zeroed */
    if (!sarea) return -ENOMEM;
    struct ci810_device *previous = ciuki_i810_enter(d);
    int e = ciuki_i810_addmap(d, &d->master, _DRM_SHM, 0, size, (enum drm_map_flags)_DRM_CONTAINS_LOCK, sarea, token);
    ciuki_i810_leave(previous);
    if (e) { d->p.free(d->p.ctx, sarea); return e; }
    d->sarea = sarea; d->sarea_bytes = size;
    return 0;
}
void *ci810_sarea(struct ci810_device *d) { return d ? d->sarea : NULL; }
int ci810_agp_bind(struct ci810_file *f, uint32_t offset, uint32_t bytes)
{
    if (!is_master(f)) return -EACCES;
    struct ci810_device *d = f->d;
    struct drm_agp_head *agp = d->dev.agp;
    if (!agp || !bytes || (offset & ~PAGE_MASK) || (bytes & ~PAGE_MASK) || (uint64_t)offset + bytes > d->p.aperture_bytes)
        return -EINVAL;
    struct drm_agp_mem *z = zone_slot(d);
    if (!z) return -ENOMEM;
    d->nzones++;
    /* Not an AGP_ALLOC handle (those are key + 1): never named by an ioctl. */
    *z = (struct drm_agp_mem){ .handle = 0x80000000ul | (unsigned long)(z - d->zone), .bound = agp->base + offset,
                               .pages = (int)(bytes >> PAGE_SHIFT) };
    list_add(&z->head, &agp->memory);
    agp->acquired = agp->enabled = 1;                   /* drmAgpAcquire / drmAgpEnable of the master */
    return 0;
}
int ci810_add_bufs(struct ci810_file *f, int *count, int *size, uint32_t agp_start)
{
    if (!is_master(f)) return -EACCES;
    if (!count || !size) return -EINVAL;
    struct ci810_device *d = f->d;
    /* The buffers must lie in the aperture: drm_legacy_ioremap maps only it,
     * and a buffer without its kernel mapping cannot be dispatched. */
    if (*count <= 0 || *size <= 0 || *size > (1 << DRM_MAX_ORDER) ||
        (uint64_t)agp_start + (uint64_t)*count * (uint64_t)(1u << order_base_2((unsigned)*size)) > d->p.aperture_bytes)
        return -EINVAL;
    struct drm_buf_desc r = { .count = *count, .size = *size, .flags = _DRM_AGP_BUFFER, .agp_start = agp_start };
    struct ci810_device *previous = ciuki_i810_enter(d);
    int e = ciuki_i810_addbufs_agp(&d->dev, &r);
    ciuki_i810_leave(previous);
    if (!e) { *count = r.count; *size = r.size; d->stats.buffers = (uint32_t)d->dev.dma->buf_count; }
    return e;
}

/* ---- the DRM lock (drm_lock.c drm_legacy_lock 164-247, drm_legacy_unlock 257-274) */
int ci810_lock(struct ci810_file *f, unsigned flags, uint32_t budget_us)
{
    if (!f) return -EINVAL;
    struct ci810_device *d = f->d;
    if (ciuki_i810_busy(d) || d->idle_locked) return -EBUSY;
    if (d->lost) return -EIO;
    struct drm_master *master = f->f.master;
    f->waiters++;
    struct ci810_device *previous = ciuki_i810_enter(d);
    ++f->f.lock_count;
    master->lock.user_waiters++;
    uint64_t start = d->p.now_us(d->p.ctx);
    int ret = 0;
    for (uint32_t steps = 0;; steps++) {
        if (!master->lock.hw_lock) { ret = -EINTR; break; }    /* Device has been unregistered (no SAREA) */
        if (ciuki_i810_lock_take(&master->lock, f->context)) {
            master->lock.file_priv = &f->f;
            master->lock.lock_time = jiffies;
            break;
        }
        /* Contention: Linux sleeps until the holder unlocks or a signal
         * arrives; the caller's budget stands for the signal. */
        if (d->p.now_us(d->p.ctx) - start >= budget_us || steps > budget_us / 1000u + 16u) { ret = -EBUSY; break; }
        ciuki_i810_leave(previous);
        if (d->p.sleep_us) d->p.sleep_us(d->p.ctx, 1000); else d->p.delay_us(d->p.ctx, 1000);
        previous = ciuki_i810_enter(d);
    }
    master->lock.user_waiters--;
    if (!ret && (flags & _DRM_LOCK_QUIESCENT) && driver.dma_quiescent && priv(d) && !d->lost) {
        d->busy = true;
        d->lockup = false;
        if (driver.dma_quiescent(&d->dev) || d->lockup) ret = -EBUSY;
        if (d->lockup) { d->lost = true; d->stats.lockups++; d->lockup = false; }
        d->busy = false;
    }
    ciuki_i810_leave(previous);
    f->waiters--;
    return ret;
}
int ci810_unlock(struct ci810_file *f)
{
    if (!f) return -EINVAL;
    struct drm_master *master = f->f.master;
    /* Linux frees the lock for any caller (and logs when another context
     * held it); a file may free only the lock it holds here (section 4). */
    if (!master->lock.hw_lock || !_DRM_LOCK_IS_HELD(master->lock.hw_lock->lock) || master->lock.file_priv != &f->f ||
        _DRM_LOCKING_CONTEXT(master->lock.hw_lock->lock) != f->context)
        return -EINVAL;
    struct ci810_device *previous = ciuki_i810_enter(f->d);
    (void)ciuki_i810_lock_free(&master->lock, f->context);
    master->lock.file_priv = NULL;
    ciuki_i810_leave(previous);
    return 0;
}

/* ---- ioctls (drm_ioctl.c drm_ioctl_permit 531-553, drm_ioctl) ----------------- */
static int permit(enum drm_ioctl_flags flags, const struct ci810_file *f)
{
    if ((flags & DRM_ROOT_ONLY) && !f->f.is_master) return -EACCES;   /* only the owner is CAP_SYS_ADMIN */
    if ((flags & DRM_AUTH) && !f->f.authenticated) return -EACCES;
    if ((flags & DRM_MASTER) && !is_master(f)) return -EACCES;      /* drm_is_current_master */
    return 0;
}
static bool ring_path(unsigned nr)
{
    return nr == DRM_I810_VERTEX || nr == DRM_I810_CLEAR || nr == DRM_I810_FLUSH || nr == DRM_I810_SWAP ||
           nr == DRM_I810_MC || nr == DRM_I810_FLIP || nr == DRM_I810_GETBUF;
}
/* A buffer the caller dispatches with content: its own, mapped, with a
 * live staging view of exactly that buffer, and a whole-dword length. */
static int dispatchable(struct ci810_file *f, struct drm_buf *buf, int used)
{
    drm_i810_buf_priv_t *bp = buf->dev_private;
    if (bp->currently_mapped != I810_BUF_MAPPED || !bp->kernel_virtual) return -EINVAL;
    if ((used & 3) || used < 8 || used > buf->total) return -EINVAL;
    struct ci810_view *v = ciuki_i810_view_of(f->d, bp->virtual);
    if (!v || v->bus != (uint32_t)buf->bus_address || v->bytes < (unsigned long)buf->total) return -EINVAL;
    return 0;
}
/* Preconditions where Linux would dereference state the master has not set
 * up (an oops there, a refusal here), and the D5 admission of submissions
 * (docs/design/i810-drm-complete.md section 4). Copies the staging view
 * into the DMA buffer of an admitted VERTEX/MC. */
static int admit(struct ci810_file *f, unsigned nr, void *data)
{
    struct ci810_device *d = f->d;
    drm_i810_private_t *dp = priv(d);
    struct drm_device_dma *dma = d->dev.dma;
    if (nr != DRM_I810_INIT && nr != DRM_I810_COPY && nr != DRM_I810_DOCOPY && (!dp || !d->master.lock.hw_lock))
        return -EINVAL;
    if (d->lost && ring_path(nr)) return -EIO;
    switch (nr) {
    case DRM_I810_INIT: {
        for (int i = 0; i < CI810_AGP_ZONES; i++) if (d->zone[i].native_file) return -EBUSY;
        const drm_i810_init_t *init = data;
        if (init->func != I810_INIT_DMA_1_4) return 0;            /* CLEANUP, and upstream's -EINVAL for others */
        if (dp) return -EBUSY;                                    /* upstream would leak the first initialization */
        if (!d->master.lock.hw_lock || !dma || !dma->buf_count) return -EINVAL;
        if (init->sarea_priv_offset < (int)sizeof(struct drm_hw_lock) ||
            (uint64_t)(unsigned)init->sarea_priv_offset + sizeof(drm_i810_sarea_t) > d->sarea_bytes)
            return -EINVAL;
        if (!init->ring_size || (init->ring_size & (init->ring_size - 1)) || init->ring_size < PAGE_SIZE ||
            dma->buf_count > 1018)
            return -EINVAL;   /* tail_mask is Size - 1; the freelist ends inside the status page */
        return 0;
    }
    case DRM_I810_VERTEX: {
        drm_i810_vertex_t *v = data;
        if (!dma || v->idx < 0 || v->idx >= dma->buf_count) return 0;   /* upstream answers -EINVAL */
        struct drm_buf *buf = dma->buflist[v->idx];
        drm_i810_buf_priv_t *bp = buf->dev_private;
        if (buf->file_priv != &f->f) return -EINVAL;              /* another file's buffer */
        if (bp->currently_mapped == I810_BUF_MAPPED && !bp->kernel_virtual) return -EINVAL;
        if (v->used <= 0 || v->used > 4 * 1024) return 0;         /* upstream dispatches nothing */
        int e = dispatchable(f, buf, v->used);
        if (e) return e;
        /* The batch is the kernel-written GFX_OP_PRIMITIVE header (word
         * 0), vertex data inside that packet, and the optional zero pad:
         * no other opcode can reach the ring. */
        memcpy(bp->kernel_virtual, bp->virtual, (size_t)v->used);
        d->stats.vertex_bytes += (unsigned)v->used;
        d->stats.batches++;
        return 0;
    }
    case DRM_I810_MC: {
        drm_i810_mc_t *mc = data;
        if (!dma || mc->idx < 0 || mc->idx >= dma->buf_count) return 0;
        struct drm_buf *buf = dma->buflist[mc->idx];
        drm_i810_buf_priv_t *bp = buf->dev_private;
        if (buf->file_priv != &f->f) return -EINVAL;
        if (mc->used <= 0 || mc->used > 4 * 1024) return 0;
        int e = dispatchable(f, buf, mc->used);
        if (e) return e;
        /* The master's (in-kernel DDX) XvMC batch: copied whole; the pad
         * upstream writes through the mapping lands in the buffer too. */
        memcpy(bp->kernel_virtual, bp->virtual, (size_t)mc->used);
        if (mc->used & 4) *(u32 *)((char *)bp->kernel_virtual + mc->used) = 0;
        d->stats.batches++;
        return 0;
    }
    default:
        return 0;
    }
}
/* i810_dma_cleanup unmaps every buffer's kernel mapping but leaves
 * kernel_virtual (and in_use, into the freed status page) set; a later
 * failed I810_INIT would run the cleanup again and unmap them twice. The
 * glue forgets them once the DMA state is gone (design section 4). */
static void forget_buffer_maps(struct ci810_device *d)
{
    struct drm_device_dma *dma = d->dev.dma;
    for (int i = 0; dma && i < dma->buf_count; i++) {
        drm_i810_buf_priv_t *bp = dma->buflist[i]->dev_private;
        bp->kernel_virtual = NULL; bp->map.handle = NULL; bp->in_use = NULL;
    }
}
int ci810_ioctl(struct ci810_file *f, unsigned nr, void *data)
{
    if (!f) return -EINVAL;
    struct ci810_device *d = f->d;
    if (nr >= (unsigned)driver.num_ioctls || !i810_ioctls[nr].func) return -EINVAL;
    if (_IOC_SIZE(i810_ioctls[nr].cmd) && !data) return -EFAULT;
    /* An i8103d low-ring borrow (ci810_idle_lock) owns the ring: no
     * ioctl, including the master's INIT/CLEANUP (design section 8). */
    if (ciuki_i810_busy(d) || d->idle_locked) return -EBUSY;
    int e = permit(i810_ioctls[nr].flags, f);
    if (e) { d->stats.refused++; return e; }
    if (d->p.access && (e = d->p.access(d->p.ctx))) return e;
    struct ci810_device *previous = ciuki_i810_enter(d);
    d->busy = true;
    d->stats.ioctls++;
    e = admit(f, nr, data);
    if (!e && nr == DRM_I810_INIT && ((drm_i810_init_t *)data)->func == I810_CLEANUP_DMA)
        e = drain_locked(d);
    if (e) d->stats.refused++;
    else {
        d->lockup = false;
        e = i810_ioctls[nr].func(&d->dev, data, &f->f);
        if (nr == DRM_I810_INIT) {
            if (!priv(d)) forget_buffer_maps(d);
            if ((!e || !priv(d)) && d->p.screen_changed) d->p.screen_changed(d->p.ctx);
        }
        if (d->lockup) {                    /* i810_wait_ring: the ring stopped draining */
            d->lost = true;
            d->stats.lockups++;
            d->lockup = false;
            if (!e) e = -EIO;
        }
    }
    d->busy = false;
    ciuki_i810_leave(previous);
    return e;
}
/* The record size of ioctl nr (_IOC_SIZE of i810_drm.h DRM_IOCTL_I810_*):
 * drm_ioctl copies in max(in_size, out_size) bytes; a transport checks the
 * caller's record against it. 0 for an ioctl without a record or a number
 * outside the table. */
uint32_t ci810_record_bytes(unsigned nr)
{
    if (nr >= (unsigned)driver.num_ioctls || !i810_ioctls[nr].func) return 0;
    return _IOC_SIZE(i810_ioctls[nr].cmd);
}
uint32_t ci810_reply_bytes(unsigned nr)
{
    if (nr >= (unsigned)driver.num_ioctls || !i810_ioctls[nr].func) return 0;
    unsigned cmd = i810_ioctls[nr].cmd;
    return (_IOC_DIR(cmd) & _IOC_READ) ? _IOC_SIZE(cmd) : 0u;
}

/* ---- engine handover, state ----------------------------------------------------- */
int ci810_quiescent(struct ci810_device *d)
{
    if (!d || !priv(d)) return 0;
    if (d->lost) return -EIO;
    if (ciuki_i810_busy(d)) return -EBUSY;
    struct ci810_device *previous = ciuki_i810_enter(d);
    d->busy = true;
    d->lockup = false;
    (void)driver.dma_quiescent(&d->dev);                /* i810_driver_dma_quiescent */
    int e = 0;
    if (d->lockup) { d->lost = true; d->stats.lockups++; d->lockup = false; e = -EIO; }
    d->busy = false;
    ciuki_i810_leave(previous);
    return e;
}
bool ci810_dma_ready(const struct ci810_device *d)
{
    const drm_i810_private_t *dp = d ? d->dev.dev_private : NULL;
    return dp && dp->ring.virtual_start && !d->lost;
}
void ci810_stats_get(const struct ci810_device *d, struct ci810_stats *s)
{
    *s = d->stats;
    s->open_files = (uint32_t)d->open_count;
    s->lost = d->lost;
    s->dma_ready = ci810_dma_ready(d);
    const drm_i810_private_t *dp = d->dev.dev_private;
    s->flipping = dp && dp->page_flipping;
    s->buffers = d->dev.dma ? (uint32_t)d->dev.dma->buf_count : 0;
    uint32_t mapped = 0;
    for (int i = 0; d->dev.dma && i < d->dev.dma->buf_count; i++) {
        const drm_i810_buf_priv_t *bp = d->dev.dma->buflist[i]->dev_private;
        if (bp && bp->currently_mapped == I810_BUF_MAPPED) mapped++;
    }
    s->mapped_buffers = mapped;
}

/* The file a context handle belongs to: a file's own context
 * (context_alloc) or one it created with DRM_IOCTL_ADD_CTX (ctx[].tag). */
static const struct ci810_file *context_file(const struct ci810_device *d, unsigned handle)
{
    for (const struct ci810_file *f = d->files; f; f = f->next)
        if (f->context == handle) return f;
    for (int i = 0; i < CI810_CONTEXTS; i++)
        if (d->ctx[i].used && d->ctx[i].handle == handle) return d->ctx[i].tag;
    return NULL;
}
/* fx-intelops round 4 item 3: the display owner's stop proof covers the
 * module's use of the shared LP ring. Busy while a client context (not the
 * kernel's, not the X server's own) holds the DRM lock, or while a DMA
 * buffer is still I810_BUF_HARDWARE in the status page (dispatched, not yet
 * retired by its STORE_DWORD_IDX, i810_dma.c i810_dma_dispatch_vertex).
 * fx-intelops round 6: the X server's own contexts are every context of its
 * master file, including the one DRIScreenInit creates with
 * drmCreateContext and locks with DRILock (dri.c 1.7.7 503-526); a held
 * lock whose context no file owns is a client's only when a client file
 * took it through DRM_IOCTL_LOCK (lock.file_priv; the X server's
 * DRM_LIGHT_LOCK leaves file_priv as it was). */
int ci810_engine_idle(const struct ci810_device *d)
{
    if (!d) return 0;
    if (d->lost) return d->retired ? 0 : -EIO;
    const struct drm_hw_lock *lock = d->master.lock.hw_lock;
    if (lock && _DRM_LOCK_IS_HELD(lock->lock)) {
        unsigned holder = _DRM_LOCKING_CONTEXT(lock->lock);
        const struct ci810_file *owner = context_file(d, holder);
        const struct drm_file *by = d->master.lock.file_priv;
        bool client_took = by && (!d->master_file || by != &d->master_file->f);
        if (holder != DRM_KERNEL_CONTEXT &&
            (owner ? owner != d->master_file : client_took)) return -EBUSY;
    }
    for (int i = 0; d->dev.dma && i < d->dev.dma->buf_count; i++) {
        const drm_i810_buf_priv_t *bp = d->dev.dma->buflist[i]->dev_private;
        if (bp && bp->in_use && *bp->in_use == I810_BUF_HARDWARE) return -EBUSY;
    }
    return 0;
}

/* fx-intelops round 4 item 3: the legacy DRM core ioctls and the i8103d
 * exclusion (core.c, part of this translation unit). */
#include "core.c"

/* Native drawable backing over the existing master's AGP allocator. No GTT
 * publication or DMA algorithm lives here. The master's zone list contains
 * its system/ring/buffer/dcache allocations and every native client extent. */
static int storage_access(struct ci810_file *f)
{
    if (!f || !f->d->master_file) return -ENODEV;
    struct ci810_device *d = f->d;
    if (!d->dev.agp || !d->dev.agp->acquired || !d->p.agp) return -ENODEV;
    if (ciuki_i810_busy(d) || d->idle_locked) return -EBUSY;
    if (!d->master.lock.hw_lock || d->master.lock.file_priv != &f->f ||
        !_DRM_LOCK_IS_HELD(d->master.lock.hw_lock->lock)) return -EACCES;
    if (d->p.access) return d->p.access(d->p.ctx);
    return 0;
}
static int storage_free_locked(struct ci810_file *, uint32_t);
static int storage_alloc_locked(struct ci810_file *f, uint32_t bytes, uint32_t *token, uint32_t *offset)
{
    int e;
    struct ci810_device *d = f->d;
    if (d->lost) return -EIO;
    if (!token || !offset || !bytes || (bytes & (PAGE_SIZE - 1)) || bytes > d->p.aperture_bytes) return -EINVAL;
    *token = *offset = 0;
    uint32_t start = 0;
    for (;;) {
        uint32_t next = start;
        struct drm_agp_mem *z;
        list_for_each_entry(z, &d->dev.agp->memory, head) {
            if (!z->bound) continue;
            uint64_t lo = z->bound - d->dev.agp->base, hi = lo + (uint64_t)z->pages * PAGE_SIZE;
            if ((uint64_t)start < hi && (uint64_t)start + bytes > lo && hi > next) next = (uint32_t)hi;
        }
        if (next == start) break;
        /* i810 PRM 11.2.7/11.2.9 require 4*pitch alignment. A full
         * 16-scanline tile row at the largest original pitch (4096) also
         * prevents neighboring private surfaces sharing tiled pages. */
        start = (next + 65535u) & ~65535u;
        if (start > d->p.aperture_bytes - bytes) return -ENOSPC;
    }
    struct drm_agp_buffer a = { .size = bytes };
    e = c_agp_alloc(d->master_file, &a);
    if (e) return e;
    /* Publish the token even on rollback refusal; its caller retains it. */
    *token = (uint32_t)a.handle; *offset = start;
    struct drm_agp_binding b = { .handle = a.handle, .offset = start };
    e = c_agp_bind(d->master_file, &b);
    if (!e) agp_entry(d, a.handle)->native_file = f;
    if (e) {
        int cleanup = storage_free_locked(f, *token);
        if (!cleanup) *token = *offset = 0;
    }
    return e;
}
static int storage_free_locked(struct ci810_file *f, uint32_t token)
{
    int e;
    struct ci810_device *d = f->d;
    struct drm_agp_mem *z = agp_entry(d, token);
    if (!z || !z->owned || (z->native_file && z->native_file != f)) return -EINVAL;
    if (z->bound) {
        e = d->p.agp->unbind(d->p.ctx, z->key);
        if (e) return e;
        z->bound = 0;
    }
    e = d->p.agp->free(d->p.ctx, z->key);
    if (e) return e;
    list_del(&z->head); *z = (struct drm_agp_mem){0}; d->nzones--;
    return 0;
}
/* AGP allocation/free may yield. Keep the same native entry exclusion and
 * current-device stack as ioctl/close, including allocation rollback. */
int ci810_storage_alloc(struct ci810_file *f, uint32_t bytes, uint32_t *token, uint32_t *offset)
{
    int e = storage_access(f); if (e) return e;
    struct ci810_device *d = f->d, *previous = ciuki_i810_enter(d);
    d->busy = true;
    e = storage_alloc_locked(f, bytes, token, offset);
    d->busy = false; ciuki_i810_leave(previous); return e;
}
int ci810_storage_free(struct ci810_file *f, uint32_t token)
{
    int e = storage_access(f); if (e) return e;
    struct ci810_device *d = f->d, *previous = ciuki_i810_enter(d);
    d->busy = true;
    e = storage_free_locked(f, token);
    d->busy = false; ciuki_i810_leave(previous); return e;
}
void ci810_target_restore(struct ci810_file *f, const struct ci810_target *t)
{
    drm_i810_private_t *p = priv(f->d);
    p->front_offset = t->front; p->back_offset = t->back; p->depth_offset = t->depth;
    p->w = t->width; p->h = t->height; p->pitch = t->pitch;
    p->front_di1 = t->front | t->pitch_bits; p->back_di1 = t->back | t->pitch_bits;
    p->zi1 = t->depth | t->pitch_bits; p->current_page = t->page;
}
static bool target_owned(struct ci810_file *f, uint32_t offset, uint64_t bytes)
{
    for (unsigned i = 0; i < CI810_AGP_ZONES; i++) {
        const struct drm_agp_mem *z = &f->d->zone[i];
        uint64_t base = z->bound - f->d->dev.agp->base;
        if (z->native_file == f && z->bound && offset >= base &&
            (uint64_t)offset + bytes <= base + (uint64_t)z->pages * PAGE_SIZE) return true;
    }
    return false;
}
int ci810_target_exchange(struct ci810_file *f, struct ci810_target *t)
{
    int e = storage_access(f);
    if (e) return e;
    drm_i810_private_t *p = priv(f->d);
    if (!p || !t || !t->width || !t->height || t->width > 2048 || t->height > 2048 ||
        t->page > 1 || t->pitch_bits > 3 || t->pitch != (512u << t->pitch_bits) || t->width * 2 > t->pitch ||
        ((t->front | t->back | t->depth) & 4095u)) return -EINVAL;
    uint64_t bytes = (uint64_t)t->pitch * t->height;
    if (t->front + bytes > f->d->p.aperture_bytes || t->back + bytes > f->d->p.aperture_bytes ||
        t->depth + bytes > f->d->p.aperture_bytes) return -EINVAL;
    if (!target_owned(f,t->front,bytes) || !target_owned(f,t->back,bytes) || !target_owned(f,t->depth,bytes))
        return -EACCES;
    struct ci810_target saved = {p->front_offset, p->back_offset, p->depth_offset,
        p->w, p->h, p->pitch, p->front_di1 & 3u, p->current_page};
    ci810_target_restore(f, t);
    *t = saved;
    return 0;
}
