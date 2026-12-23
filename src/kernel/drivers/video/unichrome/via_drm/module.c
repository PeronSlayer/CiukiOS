/* SPDX-License-Identifier: MIT
 * fx-viadrm: the whole Linux v6.1.100 drivers/gpu/drm/via/via_dri1.c (AGP
 * command ring, IRQ/vblank/events, PCI DMA blit engines, XvMC futex,
 * lifecycle and its ioctl table) compiled in its Linux branch against the
 * service headers of include/, followed by the registration replacement:
 * device and file lifecycle in Linux order, drm_ioctl permission rules, the
 * i686 UAPI records of the CiukiOS transport, the footprint dry run and state
 * prologue of client ring streams, and client DMA staging.
 * Contract: docs/design/via-drm-complete.md. */
#include "via_drm_internal.h"
#include "../mesa_drm.h"
#define CIUKI_VIA_FIXES 1
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wpointer-arith"
#pragma clang diagnostic ignored "-Wgnu-statement-expression"
#include "../../../../../../third_party/linux-dri1-drm/via/via_dri1.c"
#pragma clang diagnostic pop

/* ---- module init, device ---------------------------------------------------- */
static bool module_loaded;
void uc_via_version_get(struct uc_via_version *v)
{
    if (v) *v = (struct uc_via_version){driver.major, driver.minor, driver.patchlevel,
        driver.name, driver.date, driver.desc};
}
/* viadrv_PCI_IDS (include/drm/drm_pciids.h): the family is driver_data. */
static int family_of(uint16_t device)
{
    for (const struct pci_device_id *id = pciidlist; id->vendor; id++)
        if (id->vendor == 0x1106 && id->device == device) return (int)id->driver_data;
    return -1;
}
static bool platform_valid(const struct uc_via_platform *p)
{
    return p && p->mmio && p->mmio_bytes >= 0x8400u && p->read32 && p->write32 && p->read8 && p->write8 &&
           p->alloc && p->free && p->page_alloc && p->page_free && p->virt_to_bus && p->now_us && p->sleep_us;
}
static drm_via_private_t *priv(struct uc_via_device *d) { return d->dev.dev_private; }
static bool maps_ready(struct uc_via_device *d)
{
    drm_via_private_t *v = priv(d);
    return v && v->mmio && v->sarea_priv;
}
/* The device lock serializes every entry into the module (Linux's DRI lock
 * plus struct_mutex). A holder may sleep in an upstream wait (non-preemptive
 * kernel: other tasks run then), so a contender waits for it within its own
 * budget instead of failing at once (-EBUSY would end a Mesa client). */
static int acquire(struct uc_via_device *d, uint64_t budget_us)
{
    uint64_t start = d->p.now_us(d->p.ctx);
    for (uint32_t steps = 0; d->lock_depth; steps++) {
        if (d->p.now_us(d->p.ctx) - start >= budget_us || steps > budget_us / 1000u * 2u + 16u) return -EBUSY;
        d->p.sleep_us(d->p.ctx, 1000);
    }
    d->lock_depth = 1;
    return 0;
}
static void release(struct uc_via_device *d) { d->lock_depth = 0; }
/* Admission also spans native services that can allocate or yield before
 * taking the engine lock. The context list alone cannot name an OPEN
 * that has not published its file yet. */
static bool client_enter(struct uc_via_device *d)
{
    ciuki_via_enter(d);
    unsigned long flags=ciuki_via_irq_save();
    bool admitted=!d->clients_paused;
    if (admitted) d->client_entries++;
    ciuki_via_irq_restore(flags); ciuki_via_leave(d);
    return admitted;
}
static void client_leave(struct uc_via_device *d)
{
    ciuki_via_enter(d);
    unsigned long flags=ciuki_via_irq_save();
    d->client_entries--;
    ciuki_via_irq_restore(flags); ciuki_via_leave(d);
}

struct uc_via_device *uc_via_create(const struct uc_via_platform *p, uint16_t pci_device)
{
    int family = family_of(pci_device);
    if (!platform_valid(p) || family < 0) return NULL;
    struct uc_via_device *d = p->alloc(p->ctx, sizeof(*d));
    if (!d) return NULL;
    memset(d, 0, sizeof(*d));
    d->p = *p; d->pci_device = pci_device; d->chipset = family;
    d->pdev.vendor = 0x1106; d->pdev.device = pci_device;
    d->dev.dev = &d->pdev.dev; d->dev.driver = &driver; d->dev.ciuki = d; d->dev.master = &d->master;
    INIT_LIST_HEAD(&d->dev.maplist); INIT_LIST_HEAD(&d->dev.ctxlist);
    d->master.lock.hw_lock = &d->kernel_lock;
    d->payload = p->alloc(p->ctx, UC_VIA_PAYLOAD_BYTES);
    if (!d->payload) { p->free(p->ctx, d); return NULL; }
    ciuki_via_enter(d);
    if (!module_loaded) module_loaded = via_init() == 0;   /* module_init: verifier tables, num_ioctls */
    int e = module_loaded ? driver.load(&d->dev, (unsigned long)family) : -ENODEV;
    ciuki_via_leave(d);
    if (e) { p->free(p->ctx, d->payload); p->free(p->ctx, d); return NULL; }
    d->loaded = true;
    return d;
}
int uc_via_chipset(const struct uc_via_device *d) { return d ? d->chipset : -1; }
int uc_via_destroy(struct uc_via_device *d)
{
    if (!d) return 0;
    if (d->open_files || d->staging || (d->lost && priv(d) && priv(d)->ring.map.handle)) return -EBUSY;
    ciuki_via_enter(d);
    ciuki_via_request_begin(d, NULL, UC_VIA_RING_BUDGET_US);
    if (d->dev.irq_enabled) (void)drm_legacy_irq_uninstall(&d->dev);
    (void)via_dma_cleanup(&d->dev);
    ciuki_via_vblank_cleanup(&d->dev);
    driver.unload(&d->dev);
    ciuki_via_request_end(d);
    ciuki_via_leave(d);
    if (d->sarea) d->p.free(d->p.ctx, d->sarea);
    d->p.free(d->p.ctx, d->payload);
    d->p.free(d->p.ctx, d);
    return 0;
}

/* ---- maps and AGP head (drm_legacy_addmap for kernel maps) -------------------- */
static int add_map(struct uc_via_device *d, enum drm_map_type type, uint32_t offset, uint32_t bytes, void *handle,
                   enum drm_map_flags flags, uint32_t *token)
{
    if (d->nmaps >= UC_VIA_MAPS || !bytes || !token) return -ENOSPC;
    struct drm_local_map *m = &d->map[d->nmaps];
    struct drm_map_list *e = &d->maps[d->nmaps];
    *m = (struct drm_local_map){ .offset = offset, .size = bytes, .type = type, .flags = flags, .handle = handle };
    /* drm_bufs.c drm_legacy_addmap_core hands out page-granular user tokens
     * for non-SHM maps from a 32-bit hash; any unique value is equivalent. */
    e->map = m; e->user_token = 0x10000000u + (d->nmaps << 16);
    list_add_tail(&e->head, &d->dev.maplist);
    d->nmaps++;
    if (type == _DRM_SHM && (flags & _DRM_CONTAINS_LOCK)) d->master.lock.hw_lock = handle;
    *token = (uint32_t)e->user_token;
    return 0;
}
int uc_via_add_map(struct uc_via_device *d, enum uc_via_map kind, uint32_t offset, uint32_t bytes, void *handle,
                   uint32_t *token)
{
    if (!d || kind > UC_VIA_MAP_AGP || kind == UC_VIA_MAP_SHM) return -EINVAL;
    static const enum drm_map_type types[] = { _DRM_FRAME_BUFFER, _DRM_REGISTERS, _DRM_SHM, _DRM_AGP };
    /* No client mapping exists: an AGP map is registered restricted, so the
     * verifier's via_drm_lookup_agp_map never admits AGP textures. */
    enum drm_map_flags flags = kind == UC_VIA_MAP_AGP ? _DRM_RESTRICTED : (enum drm_map_flags)0;
    if (kind == UC_VIA_MAP_REGISTERS) handle = (void *)d->p.mmio;
    return add_map(d, types[kind], offset, bytes, handle, flags, token);
}
int uc_via_add_sarea(struct uc_via_device *d, uint32_t bytes, uint32_t *token)
{
    if (!d || d->sarea || bytes < sizeof(struct drm_hw_lock) + sizeof(drm_via_sarea_t)) return -EINVAL;
    d->sarea = d->p.alloc(d->p.ctx, bytes);
    if (!d->sarea) return -ENOMEM;
    d->sarea_bytes = bytes;
    int e = add_map(d, _DRM_SHM, 0, bytes, d->sarea, (enum drm_map_flags)_DRM_CONTAINS_LOCK, token);
    if (e) { d->p.free(d->p.ctx, d->sarea); d->sarea = NULL; }
    return e;
}
void *uc_via_sarea(struct uc_via_device *d) { return d ? d->sarea : NULL; }
void uc_via_set_agp(struct uc_via_device *d, uint32_t base)
{
    if (!d) return;
    d->agp.base = base; d->agp.acquired = d->agp.enabled = base != 0;
    d->dev.agp = base ? &d->agp : NULL;
}

/* ---- files (drm_file.c drm_open_helper / drm_file_free order) ------------------- */
static struct uc_via_file *file_open(struct uc_via_device *d, bool master, struct uc_mesa_drm *pio)
{
    if (!d || (master && d->master_file) || !client_enter(d)) return NULL;
    struct uc_via_file *f = d->p.alloc(d->p.ctx, sizeof(*f));
    if (!f) { client_leave(d); return NULL; }
    memset(f, 0, sizeof(*f));
    f->d = d; f->pio = pio;
    f->f = (struct drm_file){ .authenticated = true, .is_master = master, .master = &d->master, .ciuki = f };
    ciuki_via_enter(d);
    int e = driver.open(&d->dev, &f->f);
    ciuki_via_leave(d);
    if (e) { d->p.free(d->p.ctx, f); client_leave(d); return NULL; }
    /* drm_legacy_addctx: one context per CiukiOS client (DRM_KERNEL_CONTEXT
     * 0 is never handed out), on dev->ctxlist as Linux keeps them. */
    f->ctx.handle = ++d->next_context; f->ctx.file = f;
    list_add_tail(&f->ctx.head, &d->dev.ctxlist);
    d->open_files++;
    if (master) d->master_file = f;
    client_leave(d);
    return f;
}
struct uc_via_file *uc_via_open_master(struct uc_via_device *d) { return file_open(d, true, NULL); }
struct uc_via_file *uc_via_open(struct uc_via_device *d, struct uc_mesa_drm *pio) { return pio ? file_open(d, false, pio) : NULL; }
uint32_t uc_via_native_context(struct uc_via_file *f)
{ return f ? f->ctx.handle : 0; }
int uc_via_native_lock(struct uc_via_file *f, uint32_t context, unsigned flags)
{
    if (!f || context != (uint32_t)f->ctx.handle ||
        (flags & ~0x3fu) || !maps_ready(f->d)) return -EINVAL;
    struct uc_via_device *d=f->d;
    if (!f->f.is_master && d->lost && !d->recovering) return -EIO;
    if (!f->f.is_master && d->clients_paused) return -EAGAIN;
    volatile unsigned *word=&d->master.lock.hw_lock->lock;
    /* fx-chromerec Part 7 (review r4 finding 2): a caller that cannot sleep
     * (panic, interrupts off) never waits for the lock or the device: it is
     * refused before CONT is published (no release depends on it). */
    bool sleepable=!d->p.may_sleep || d->p.may_sleep(d->p.ctx);
    if (!sleepable && ((__atomic_load_n(word,__ATOMIC_ACQUIRE)&_DRM_LOCK_HELD) || d->lock_depth))
        return -EAGAIN;
    uint64_t start=d->p.now_us(d->p.ctx);
    unsigned steps=0;
    /* Linux v6.1.100 drm_lock.c: drm_lock_take sets CONT; drm_legacy_lock
     * schedules without the device mutex. The native provider supplies that
     * sleep, bounded for the server by the existing ring wait budget. */
    while (__atomic_load_n(word,__ATOMIC_ACQUIRE)&_DRM_LOCK_HELD) {
        __atomic_fetch_or(word,_DRM_LOCK_CONT,__ATOMIC_ACQ_REL);
        if (!f->f.is_master || d->p.now_us(d->p.ctx)-start>=UC_VIA_RING_BUDGET_US ||
            steps++>=UC_VIA_RING_BUDGET_US/1000u+16u) return -EAGAIN;
        d->p.sleep_us(d->p.ctx,1000);
    }
    /* drmGetLock owns the shared lock, not the command engine. In
     * particular the server must acquire it before recovering a hung ring. */
    int e=(flags&0x02u) ? uc_via_engine_claim(d) : acquire(d,UC_VIA_RING_BUDGET_US); /* _DRM_LOCK_QUIESCENT */
    if (e) return e;
    unsigned old=__atomic_load_n(word,__ATOMIC_ACQUIRE);
    /* drm_lock_take: contention cannot steal another context's lock. */
    if ((old & _DRM_LOCK_HELD) || !__atomic_compare_exchange_n(word,&old,
        _DRM_LOCK_HELD|context,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) e=-EAGAIN;
    uc_via_engine_release(d);
    return e;
}
int uc_via_native_unlock(struct uc_via_file *f, uint32_t context)
{
    if (!f || context!=(uint32_t)f->ctx.handle || !maps_ready(f->d)) return -EINVAL;
    volatile unsigned *word=&f->d->master.lock.hw_lock->lock;
    unsigned old=__atomic_load_n(word,__ATOMIC_ACQUIRE);
    /* drm_legacy_lock_free retries a racing CONT publication. A legitimate
     * waiter can add that bit once; it must not strand the dying holder. */
    for (unsigned attempt=0;attempt<2;attempt++) {
        if ((old & ~_DRM_LOCK_CONT)!=(_DRM_LOCK_HELD|context)) return -EINVAL;
        if (__atomic_compare_exchange_n(word,&old,context,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return 0;
    }
    return -EAGAIN;
}
static bool stopped_for_close(struct uc_via_device *d)
{
    return d->lost && !d->recovering && priv(d) &&
        !priv(d)->ring.virtual_start && !priv(d)->ring.map.handle &&
        !d->stats.pinned_pages && !d->staging;
}
static bool failed_close(struct uc_via_file *f)
{ return !f->f.is_master && stopped_for_close(f->d); }
int uc_via_close(struct uc_via_file *f)
{
    if (!f) return 0;
    if (f->d->clients_paused && !failed_close(f)) return -EBUSY;
    if (__atomic_load_n(&f->waiters,__ATOMIC_ACQUIRE)) return -EBUSY;
    struct uc_via_device *d = f->d;
    if (d->client_entries) return -EBUSY;
    if(f->f.is_master && d->lost && priv(d) && priv(d)->ring.map.handle) return -EBUSY;
    if (acquire(d, UC_VIA_WAIT_BUDGET_US)) return -EBUSY;
    if ((d->clients_paused && !failed_close(f)) || d->client_entries) { release(d); return -EBUSY; }
    /* drm_legacy_lock_release: release only this dying file's own context,
     * including a lock obtained by the userspace CAS fast path. */
    if (d->master.lock.hw_lock) {
        volatile unsigned *word=&d->master.lock.hw_lock->lock;
        unsigned old=__atomic_load_n(word,__ATOMIC_ACQUIRE);
        if ((old&~(_DRM_LOCK_HELD|_DRM_LOCK_CONT))==(unsigned)f->ctx.handle)
            (void)__atomic_compare_exchange_n(word,&old,(unsigned)f->ctx.handle,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        if (d->master.lock.file_priv==&f->f) d->master.lock.file_priv=NULL;
    }
    ciuki_via_enter(d);
    ciuki_via_request_begin(d, f, UC_VIA_WAIT_BUDGET_US);
    driver.preclose(&d->dev, &f->f);                 /* via_reclaim_buffers_locked */
    /* drm_legacy_ctxbitmap_flush (Linux v6.1.100 drm_context.c 135-157):
     * every context tagged to the file, in dev->ctxlist order, context_dtor
     * before it leaves the list, so the last context (the master's) runs
     * via_final_context's IRQ uninstall and map cleanup, as on X server
     * exit. Further contexts (uc_via_context_add) are freed here. */
    struct uc_via_ctx *pos, *next;
    list_for_each_entry_safe(pos, next, &d->dev.ctxlist, head) {
        if (pos->file != f) continue;
        (void)driver.context_dtor(&d->dev, pos->handle);
        list_del(&pos->head);
        if (pos != &f->ctx) d->p.free(d->p.ctx, pos);
    }
    driver.postclose(&d->dev, &f->f);
    if (f->f.is_master) d->master_file = NULL;
    if (--d->open_files == 0) {                      /* drm_lastclose */
        driver.lastclose(&d->dev);
        if (d->dev.irq_enabled) (void)drm_legacy_irq_uninstall(&d->dev);   /* drm_legacy_dev_reinit */
    }
    ciuki_via_request_end(d);
    ciuki_via_leave(d);
    release(d);
    d->p.free(d->p.ctx, f);
    return 0;
}

/* drm_legacy_addctx (Linux v6.1.100 drm_context.c 366-401): a further
 * context tagged to the master file, added at the head of dev->ctxlist.
 * Its name continues the module's monotonic context names (file_open
 * above); -ENOSPC is idr_alloc's exhaustion. */
int uc_via_context_add(struct uc_via_file *f, uint32_t *handle)
{
    if (handle) *handle = 0;
    if (!f || !handle || !f->f.is_master) return -EACCES;
    struct uc_via_device *d = f->d;
    if (d->next_context == INT32_MAX) return -ENOSPC;
    struct uc_via_ctx *c = d->p.alloc(d->p.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    if (acquire(d, UC_VIA_WAIT_BUDGET_US)) { d->p.free(d->p.ctx, c); return -EBUSY; }
    c->handle = ++d->next_context; c->file = f;
    list_add(&c->head, &d->dev.ctxlist);
    release(d);
    *handle = (uint32_t)c->handle;
    return 0;
}
/* drm_legacy_rmctx (drm_context.c 493-519): context_dtor (via_final_context
 * releases the XvMC decoder futexes held by this context; the master's own
 * context is still listed, so this is never the last-context cleanup), then
 * the entry leaves dev->ctxlist. Only a further context of this file: the
 * file's own context leaves with uc_via_close. */
int uc_via_context_remove(struct uc_via_file *f, uint32_t handle)
{
    if (!f || !f->f.is_master || !handle || handle == (uint32_t)f->ctx.handle) return -EINVAL;
    struct uc_via_device *d = f->d;
    struct uc_via_ctx *c = NULL, *pos;
    list_for_each_entry(pos, &d->dev.ctxlist, head)
        if (pos->file == f && pos != &f->ctx && (uint32_t)pos->handle == handle) { c = pos; break; }
    if (!c) return -EINVAL;
    if (acquire(d, UC_VIA_WAIT_BUDGET_US)) return -EBUSY;
    ciuki_via_enter(d);
    ciuki_via_request_begin(d, f, UC_VIA_WAIT_BUDGET_US);
    (void)driver.context_dtor(&d->dev, c->handle);
    list_del(&c->head);
    ciuki_via_request_end(d);
    ciuki_via_leave(d);
    release(d);
    d->p.free(d->p.ctx, c);
    return 0;
}

/* ---- ioctls (drm_ioctl.c drm_ioctl, drm_ioctl_permit) ----------------------------- */
static int permit_state(enum drm_ioctl_flags flags, bool authenticated, bool master)
{
    if ((flags & DRM_ROOT_ONLY) && !master) return -EACCES;
    if ((flags & DRM_AUTH) && !authenticated) return -EACCES;
    if ((flags & DRM_MASTER) && !master) return -EACCES;
    return 0;
}
static int permit(enum drm_ioctl_flags flags, struct uc_via_file *f)
{ return permit_state(flags, f->f.authenticated, f->f.is_master); }
int uc_via_ioctl_permit(uint32_t encoded, bool authenticated, bool master)
{
    unsigned nr = DRM_IOCTL_NR(encoded);
    if (nr < DRM_COMMAND_BASE || nr - DRM_COMMAND_BASE >= (unsigned)driver.num_ioctls ||
        !via_ioctls[nr - DRM_COMMAND_BASE].func) return -EINVAL;
    return permit_state(via_ioctls[nr - DRM_COMMAND_BASE].flags, authenticated, master);
}
/* Preconditions where Linux would dereference state the master has not set
 * up yet (an oops there, a refusal here; docs/design/via-drm-complete.md 3). */
static bool admitted(struct uc_via_device *d, unsigned nr, const void *data)
{
    switch (nr) {
    case DRM_VIA_PCICMD: case DRM_VIA_FLUSH: case DRM_VIA_DEC_FUTEX:
    case DRM_VIA_DMA_BLIT: case DRM_VIA_BLIT_SYNC:
        return maps_ready(d);
    case DRM_VIA_ALLOCMEM:
        return maps_ready(d) || ((const drm_via_mem_t *)data)->type > VIA_MEM_AGP;
    case DRM_VIA_DMA_INIT: {
        /* via_cmdbuf_wait keeps 512 KiB of slack ahead of the reader and
         * via_hook_segment masks with dma_high - 1: a ring that is not a
         * power of two of at least 1 MiB wedges every submission (OpenChrome
         * uses 2 MiB, AGP_CMDBUF_SIZE). */
        const drm_via_dma_init_t *i = data;
        return i->func != VIA_INIT_DMA || (i->size >= (1ul << 20) && !(i->size & (i->size - 1)) &&
                                           i->size <= 0x10000000ul && !(i->offset & 4095ul));
    }
    default:
        return true;
    }
}
static uint64_t budget_of(unsigned nr)
{
    switch (nr) {
    case DRM_VIA_WAIT_IRQ: case DRM_VIA_DMA_BLIT: case DRM_VIA_BLIT_SYNC: case DRM_VIA_DEC_FUTEX:
        return UC_VIA_WAIT_BUDGET_US;
    default:
        return UC_VIA_RING_BUDGET_US;
    }
}
/* The DRI hardware lock is held for the calling file for the duration of the
 * call (LOCK_TEST_WITH_RETURN); the SAREA lock word shows it as Linux would. */
static void lock_hw(struct uc_via_device *d, struct uc_via_file *f)
{
    /* The authenticated client's userspace DRI lock spans several ioctls.
     * The copied transport uses its own kernel exclusion per call; preserve
     * the visible lock across calls, as drmGetLock/drmUnlock require. */
    d->saved_hw_lock = d->master.lock.hw_lock->lock;
    d->master.lock.hw_lock->lock = _DRM_LOCK_HELD | (unsigned)f->ctx.handle;
    d->master.lock.file_priv = &f->f;
}
static void unlock_hw(struct uc_via_device *d)
{
    d->master.lock.hw_lock->lock = d->saved_hw_lock;
    d->master.lock.file_priv = NULL;
}
static bool ring_path(unsigned nr)
{
    return nr == DRM_VIA_CMDBUFFER || nr == DRM_VIA_FLUSH || nr == DRM_VIA_CMDBUF_SIZE || nr == DRM_VIA_DMA_INIT ||
           nr == DRM_VIA_PCICMD;
}
/* One upstream ioctl with the device lock held by the caller. */
static int call_locked(struct uc_via_file *f, unsigned nr, void *data)
{
    struct uc_via_device *d = f->d;
    if (nr >= (unsigned)driver.num_ioctls || !via_ioctls[nr].func) return -EINVAL;
    int e = permit(via_ioctls[nr].flags, f);
    if (e) return e;
    if (!admitted(d, nr, data)) return -EINVAL;
    ciuki_via_enter(d);
    ciuki_via_request_begin(d, f, budget_of(nr));
    lock_hw(d, f);
    e = via_ioctls[nr].func(&d->dev, data, &f->f);
    if (!e && nr==DRM_VIA_DMA_INIT && ((drm_via_dma_init_t *)data)->func==VIA_INIT_DMA) {
        const drm_via_dma_init_t *init=data;
        d->ring_configured=true;
        d->recovery_offset=init->offset; d->recovery_bytes=init->size; d->recovery_pause=init->reg_pause_addr;
    }
    unlock_hw(d);
    /* A ring wait that spent its budget, or a flush that cannot reach idle,
     * leaves the regulator in an unknown state: the device is lost (ring
     * refused, PIO kept for the owner's quarantine decision). -EAGAIN would
     * make Mesa's fire_buffer reissue forever; -EIO ends the client. */
    if ((d->req.expired && ring_path(nr)) || (nr == DRM_VIA_FLUSH && e == -EBUSY)) {
        d->lost = true;
        if (d->req.expired && (e == -EAGAIN || !e)) e = -EIO;
    }
    ciuki_via_request_end(d);
    ciuki_via_leave(d);
    return e;
}
static int call(struct uc_via_file *f, unsigned nr, void *data)
{
    if (acquire(f->d, budget_of(nr))) return -EBUSY;
    /* A permanently lost parked screen still owns allocator records.
     * Only the master's original CPU-only FREEMEM destructor may cross
     * this pause; commands and ordinary client admission remain closed. */
    bool retiring=f->f.is_master && nr==DRM_VIA_FREEMEM && stopped_for_close(f->d);
    int e = !f->f.is_master && f->d->clients_paused && f->d->lost && !f->d->recovering ? -EIO :
        f->d->clients_paused && !f->f.is_master ? -EAGAIN :
        f->d->parked && !retiring ? -EAGAIN : call_locked(f, nr, data);
    release(f->d);
    return e;
}
int uc_via_ioctl(struct uc_via_file *f, unsigned command, void *data)
{
    if (!f || (!data && command != DRM_VIA_FLUSH)) return -EINVAL;
    return call(f, command, data);
}
int uc_via_native_ioctl(struct uc_via_file *f, uint32_t encoded, void *data, uint32_t bytes)
{
    unsigned nr = DRM_IOCTL_NR(encoded);
    if (!f || !f->f.is_master || nr < DRM_COMMAND_BASE) return -EACCES;
    nr -= DRM_COMMAND_BASE;
    if (nr >= (unsigned)driver.num_ioctls || !via_ioctls[nr].func) return -EINVAL;
    unsigned expected = via_ioctls[nr].cmd;
    /* OpenChrome uses CommandWrite for IOWR initializers and WriteRead for
     * the IOW DMA_BLIT (its native caller needs the returned sync handle).
     * Preserve those upstream calls, but never let a missing input direction,
     * wrong type/size or another ioctl number reach a handler. */
    if ((encoded & 0x3fffffffu) != (expected & 0x3fffffffu) ||
        bytes != ((expected >> _IOC_SIZESHIFT) & 0x3fffu) ||
        ((_IOC_DIR(expected) & _IOC_WRITE) && !(_IOC_DIR(encoded) & _IOC_WRITE)) ||
        (!_IOC_DIR(expected) && _IOC_DIR(encoded)) || (bytes && !data)) return -EINVAL;
    return uc_via_ioctl(f, nr, data);
}
int uc_via_irq_install(struct uc_via_file *f, int irq)
{
    if (!f || !f->f.is_master) return -EACCES;
    struct uc_via_device *d = f->d;
    if (d->parked) return -EAGAIN;
    if (!maps_ready(d)) return -EINVAL;  /* irq_preinstall reads VIA_REG_INTERRUPT */
    if (acquire(d, UC_VIA_RING_BUDGET_US)) return -EBUSY;
    ciuki_via_enter(d);
    ciuki_via_request_begin(d, f, UC_VIA_RING_BUDGET_US);
    int e = ciuki_via_irq_install(&d->dev, irq);
    ciuki_via_request_end(d);
    ciuki_via_leave(d); release(d);
    return e;
}
int uc_via_irq_uninstall(struct uc_via_file *f)
{
    if (!f || !f->f.is_master) return -EACCES;
    struct uc_via_device *d = f->d;
    if (d->parked) return -EAGAIN;
    if (acquire(d, UC_VIA_RING_BUDGET_US)) return -EBUSY;
    ciuki_via_enter(d);
    ciuki_via_request_begin(d, f, UC_VIA_RING_BUDGET_US);
    int e = drm_legacy_irq_uninstall(&d->dev);
    ciuki_via_request_end(d);
    ciuki_via_leave(d); release(d);
    return e;
}
int uc_via_wait_vblank(struct uc_via_file *f, uint32_t w[4])
{
    if (!f || !w) return -EINVAL;
    struct uc_via_device *d = f->d;
    if (!f->f.is_master && d->clients_paused && d->lost && !d->recovering) return -EIO;
    if (d->clients_paused) return -EAGAIN;
    union drm_wait_vblank v = { .request = { .type = (enum drm_vblank_seq_type)w[0], .sequence = w[1], .signal = w[2] } };
    /* DRM_IOCTL_WAIT_VBLANK is DRM_UNLOCKED: the shared transport holds a
     * client reference while the wait runs, not the device/engine lock. */
    __atomic_add_fetch(&f->waiters,1,__ATOMIC_ACQ_REL);
    int e = ciuki_via_wait_vblank_ioctl(&d->dev, &v);
    __atomic_sub_fetch(&f->waiters,1,__ATOMIC_ACQ_REL);
    if (e != -EINTR) { w[0] = (uint32_t)v.reply.type; w[1] = v.reply.sequence; w[2] = (uint32_t)v.reply.tval_sec; w[3] = (uint32_t)v.reply.tval_usec; }
    return e;
}

/* ---- interrupt, poll, engine handover ----------------------------------------------- */
irqreturn_t ciuki_via_irq_entry(struct uc_via_device *d)
{
    irqreturn_t r = driver.irq_handler(d->dev.irq, &d->dev);   /* via_driver_irq_handler */
    if (r == IRQ_HANDLED) d->stats.irqs++; else d->stats.irqs_unclaimed++;
    return r;
}
int uc_via_irq_handler(struct uc_via_device *d)
{
    if (!d || d->parked || !d->dev.irq_enabled || !d->dev.dev_private) return IRQ_NONE;
    ciuki_via_enter(d);
    irqreturn_t r = ciuki_via_irq_entry(d);
    ciuki_via_leave(d);
    return r;
}
void uc_via_poll(struct uc_via_device *d)
{
    if (!d || !d->loaded || d->parked) return;
    ciuki_via_enter(d);
    if (d->lock_depth) ciuki_via_run_deferred(d, false);   /* the holder runs timers/work in its waits */
    else {
        d->lock_depth = 1;
        ciuki_via_request_begin(d, NULL, UC_VIA_RING_BUDGET_US);
        ciuki_via_run_deferred(d, true);
        ciuki_via_request_end(d);
        release(d);
    }
    ciuki_via_leave(d);
}
int uc_via_engine_claim(struct uc_via_device *d)
{
    if (!d) return 0;
    if (d->parked) return -EAGAIN;
    if (acquire(d, UC_VIA_RING_BUDGET_US)) return -EBUSY;
    int e = 0;
    drm_via_private_t *v = priv(d);
    if (v && v->ring.virtual_start && (!d->lost || d->recovering)) {
        ciuki_via_enter(d);
        ciuki_via_request_begin(d, NULL, UC_VIA_RING_BUDGET_US);
        e = driver.dma_quiescent(&d->dev);               /* via_driver_dma_quiescent */
        if (e || d->req.expired) { d->lost = true; e = -EBUSY; }
        ciuki_via_request_end(d);
        ciuki_via_leave(d);
    } else if (d->lost && !d->recovering) e = -EBUSY;
    if (e) release(d);       /* a refused claim holds nothing */
    return e;
}
void uc_via_engine_release(struct uc_via_device *d) { if (d && d->lock_depth) release(d); }
bool uc_via_ring_ready(const struct uc_via_device *d)
{
    const drm_via_private_t *v = d ? d->dev.dev_private : NULL;
    return v && v->ring.virtual_start && (!d->lost || d->recovering) && !d->parked;
}

int uc_via_recovery(struct uc_via_file *f, enum uc_via_recovery_event event)
{
    if (!f || !f->f.is_master) return -EACCES;
    struct uc_via_device *d=f->d;
    drm_via_private_t *v=priv(d);
    if (!maps_ready(d) || d->parked) return -EAGAIN;
    if (d->lock_depth || d->client_entries) return -EBUSY;
    if (event==UC_VIA_RECOVERY_BEGIN) {
        if (d->recovering) return -EBUSY;
        unsigned lock=__atomic_load_n(&d->master.lock.hw_lock->lock,__ATOMIC_ACQUIRE);
        if ((lock&_DRM_LOCK_HELD) && (lock&~(_DRM_LOCK_HELD|_DRM_LOCK_CONT))!=(unsigned)f->ctx.handle)
            return -EBUSY;
        ciuki_via_enter(d);
        unsigned long flags=ciuki_via_irq_save();
        struct uc_via_ctx *ctx;
        list_for_each_entry(ctx,&d->dev.ctxlist,head) {
            if (__atomic_load_n(&ctx->file->waiters,__ATOMIC_ACQUIRE)) {
                ciuki_via_irq_restore(flags); ciuki_via_leave(d); return -EBUSY;
            }
        }
        /* VIALeaveVT's lost-context protocol, under the server lock. */
        v->sarea_priv->ctxOwner=~0u;
        d->clients_paused=true;
        if (!d->recovery_pending) {
            d->recovery_ring=d->ring_configured || v->ring.virtual_start!=NULL;
            if (v->ring.virtual_start) {
                d->recovery_offset=v->dma_offset;
                d->recovery_bytes=v->ring.map.size;
                d->recovery_pause=(uint32_t)((volatile char *)v->hw_addr_ptr-(volatile char *)d->p.mmio);
            }
        }
        d->recovery_pending=true;
        d->recovering=true;
        d->recovery_stage=1;
        ciuki_via_irq_restore(flags); ciuki_via_leave(d);
        return 0;
    }
    if (!d->recovering || !d->clients_paused) return -EINVAL;
    if (event==UC_VIA_RECOVERY_ABORT) {
        /* Keep AGP backing, but run the original STOP/CPU-alias cleanup
         * before allowing lost clients' CPU-only preclose to reclaim BOs. */
        ciuki_via_enter(d);
        ciuki_via_request_begin(d,f,UC_VIA_RING_BUDGET_US);
        (void)via_dma_cleanup(&d->dev);
        ciuki_via_request_end(d);ciuki_via_leave(d);
        d->lost=true; d->recovering=false; d->recovery_stage=0;
        return 0;
    }
    if (event==UC_VIA_RECOVERY_COMMIT) {
        if (d->recovery_stage!=4) return -EINVAL;
        /* Lost-context protocol, not file destruction or allocator reset. */
        v->sarea_priv->ctxOwner=~0u;
        d->lost=false;
        d->recovering=d->recovery_pending=false;
        d->session_returning=d->session_captured=false;
        d->clients_paused=false;
        d->recovery_stage=0;
        return 0;
    }
    int e=0;
    ciuki_via_enter(d);
    ciuki_via_request_begin(d,f,UC_VIA_WAIT_BUDGET_US);
    d->lock_depth=1;
    switch (event) {
    case UC_VIA_RECOVERY_STOP:
        if (d->recovery_stage!=1) { e=-EINVAL; break; }
        /* Linux's original STOP cleanup ignores a failed quiescent wait.
         * Unmapping its CPU alias does not free/unbind the AGP allocation.
         * Neither return is the positive hardware certificate. */
        if (v->ring.virtual_start) {
            (void)driver.dma_quiescent(&d->dev);
            ciuki_via_request_end(d);
            ciuki_via_request_begin(d,f,UC_VIA_RING_BUDGET_US);
            e=via_dma_cleanup(&d->dev);
        }
        if (!e) d->recovery_stage=2;
        break;
    case UC_VIA_RECOVERY_START: {
        if (d->recovery_stage!=2) { e=-EINVAL; break; }
        if (d->recovery_ring) {
            drm_via_dma_init_t init={.func=VIA_INIT_DMA,.offset=d->recovery_offset,
                .size=d->recovery_bytes,.reg_pause_addr=d->recovery_pause};
            e=via_initialize(&d->dev,v,&init);
        }
        if (d->req.expired) e=-ETIMEDOUT;
        if (!e) d->recovery_stage=3;
        break;
    }
    case UC_VIA_RECOVERY_VERIFY:
        if (d->recovery_stage!=3) { e=-EINVAL; break; }
        /* Complete original per-engine timeout/abort and workqueue paths;
         * never free a descriptor or staged page based on a flag reset. */
        for (unsigned i=0;i<VIA_NUM_BLIT_ENGINES && !e;i++) {
            drm_via_blitq_t *q=&v->blit_queues[i];
            e=via_dmablit_sync(&d->dev,q->cur_blit_handle,i);
        }
        ciuki_via_run_deferred(d,true);
        if (!e && (d->stats.pinned_pages || d->staging)) e=-EBUSY;
        if (!e) e=driver.dma_quiescent(&d->dev);
        if (d->req.expired) e=-ETIMEDOUT;
        if (!e) d->recovery_stage=4;
        break;
    default: e=-EINVAL; break;
    }
    release(d);
    ciuki_via_request_end(d); ciuki_via_leave(d);
    return e;
}
bool uc_via_cpu_idle(struct uc_via_device *d)
{
    if (!d || d->recovering || d->lock_depth || d->client_entries || !maps_ready(d)) return false;
    ciuki_via_enter(d);
    ciuki_via_request_begin(d,NULL,UC_VIA_RING_BUDGET_US);
    bool idle=!priv(d)->ring.virtual_start || via_wait_idle(priv(d));
    idle=idle && !d->req.expired && !d->stats.pinned_pages && !d->staging;
    ciuki_via_request_end(d);ciuki_via_leave(d);
    return idle;
}
int uc_via_abandon(struct uc_via_file *f)
{
    if (!f || !f->f.is_master) return -EACCES;
    struct uc_via_device *d=f->d;
    if (d->open_files!=1 || !uc_via_cpu_idle(d)) return -EBUSY;
    if (priv(d)->ring.virtual_start || priv(d)->ring.map.handle) return -EBUSY;
    d->clients_paused=d->parked=d->recovering=d->recovery_pending=false;
    d->session_captured=d->session_returning=false;
    return 0; /* lost remains latched; only CPU teardown is admitted */
}
int uc_via_session_lost(struct uc_via_device *d)
{
    if (!d || d->recovering || d->lock_depth || !d->clients_paused ||
        !priv(d) || priv(d)->ring.virtual_start || priv(d)->ring.map.handle ||
        d->stats.pinned_pages || d->staging) return -EBUSY;
    d->lost=true;
    return 0;
}
/* Retained DRI1 VT transaction. The original OpenChrome callbacks own the
 * register/ring/offscreen sequences; this layer owns client admission and
 * IRQ/deferred-work lifetime only. No lost-device state is ever cleared. */
static int session_master(struct uc_via_file *f)
{
    return !f || !f->f.is_master ? -EACCES : f->d->lost ? -EIO : !maps_ready(f->d) ? -EINVAL : 0;
}
int uc_via_session_begin(struct uc_via_file *f)
{
    int e=session_master(f);
    if (e) return e;
    struct uc_via_device *d=f->d;
    /* A waiter may have dropped the device lock while retaining its file
     * and vblank reference. Never invalidate that reference under it. */
    if (d->lock_depth || d->clients_paused || d->client_entries) return -EBUSY;
    ciuki_via_enter(d);
    unsigned long flags=ciuki_via_irq_save();
    struct uc_via_ctx *ctx;
    list_for_each_entry(ctx,&d->dev.ctxlist,head) {
        if (__atomic_load_n(&ctx->file->waiters,__ATOMIC_ACQUIRE)) {
            ciuki_via_irq_restore(flags); ciuki_via_leave(d); return -EBUSY;
        }
    }
    d->clients_paused=true;
    ciuki_via_irq_restore(flags);
    ciuki_via_leave(d);
    return 0;
}
int uc_via_session_park(struct uc_via_file *f)
{
    int e=session_master(f);
    if (e) return e;
    struct uc_via_device *d=f->d;
    if (!d->clients_paused || d->lock_depth) return -EBUSY;
    if (d->parked) return 0;
    /* STOP/cleanup and the offscreen snapshot must already have completed
     * through the actual upstream DDX. A paused ring is still a live ring. */
    if (priv(d)->ring.virtual_start || priv(d)->ring.map.handle) return -EBUSY;
    uc_via_poll(d);
    if (d->lost || d->stats.pinned_pages || d->staging) return -EBUSY;
    if (!d->session_captured) {
        d->session_irq=d->dev.irq_enabled;
        d->session_line=d->irq_line;
        d->session_irq_number=d->dev.irq;
        d->session_captured=true;
    }
    if (d->session_line && !d->p.irq_detached) return -EOPNOTSUPP;
    if (d->dev.irq_enabled) {
        e=uc_via_irq_uninstall(f);
        if (e) return e;
    }
    if (d->session_line && (e=d->p.irq_detached(d->p.ctx))) return e;
    d->session_returning=false;
    d->parked=true;
    return 0;
}
int uc_via_session_return(struct uc_via_file *f)
{
    int e=session_master(f);
    if (e) return e;
    struct uc_via_device *d=f->d;
    if (!d->clients_paused || !d->parked || d->lock_depth) return -EBUSY;
    /* The owner has reacquired hardware authority. Leave client admission
     * closed through the original EnterVT ring/BO/lock restoration. */
    d->parked=false;
    d->session_returning=true;
    if (d->session_irq) e=uc_via_irq_install(f,d->session_irq_number);
    if (e) { d->parked=true; d->session_returning=false; }
    return e;
}
int uc_via_session_commit(struct uc_via_file *f)
{
    int e=session_master(f);
    if (e) return e;
    struct uc_via_device *d=f->d;
    if (!d->clients_paused || d->parked || !d->session_returning || d->lock_depth) return -EBUSY;
    d->session_returning=false;
    d->clients_paused=false;
    d->session_captured=false;
    return 0;
}
int uc_via_session_abort(struct uc_via_file *f)
{
    int e=session_master(f);
    if (e) return e;
    struct uc_via_device *d=f->d;
    if (!d->clients_paused || d->parked || d->session_returning || d->lock_depth) return -EBUSY;
    d->clients_paused=false;
    d->session_captured=false;
    return 0;
}
void uc_via_stats_get(const struct uc_via_device *d, struct uc_via_stats *s)
{
    *s = d->stats;
    s->open_files = d->open_files;
    s->contexts = 0;
    const struct uc_via_ctx *c;
    list_for_each_entry(c, &d->dev.ctxlist, head) s->contexts++;
    s->lost = d->lost; s->ring_up = uc_via_ring_ready(d);
    s->irq_installed = d->dev.irq_enabled; s->irq_line = d->irq_line;
    const drm_via_private_t *v = d->dev.dev_private;
    s->maps_ready = v && v->mmio && v->sarea_priv;
    s->clients_paused=d->clients_paused; s->parked=d->parked;
    s->recovering=d->recovering;
}

/* ---- client commands over the CiukiOS transport (i686 UAPI records) ----------------- */
static int pio_wire(struct uc_via_file *f, unsigned command, void *record, uint32_t bytes, uint32_t data_address,
                    uint32_t data_bytes, const struct uc_mesa_user *user)
{
    return f->pio ? uc_mesa_wire_ref(f->pio, command, record, bytes, data_address, data_bytes, user) : -EOPNOTSUPP;
}
/* CMDBUFFER: copy once, footprint dry run on the PIO port, state prologue,
 * then upstream via_cmdbuffer verifies the whole payload with its AGP rules
 * and copies it into the ring (docs/design/via-drm-complete.md section 5). */
static int ring_submit(struct uc_via_file *f, uint32_t data_address, uint32_t data_bytes, const struct uc_mesa_user *user)
{
    struct uc_via_device *d = f->d;
    if (!data_address || !data_bytes || (data_bytes & 3u)) return -EINVAL;
    if (data_bytes > VIA_PCI_BUF_SIZE) return -ENOMEM;
    /* The ring is fetched in quadwords; Mesa pads AGP streams to 32 bytes
     * (via_ioctl.c viaFlushDma). Anything else runs on the PCI path. */
    if (!uc_via_ring_ready(d) || !f->pio || (data_bytes & 7u)) {
        d->stats.ring_fallbacks++;
        return pio_wire(f, DRM_VIA_PCICMD, NULL, 0, data_address, data_bytes, user);
    }
    /* The payload buffer is the device's and the copy may sleep: the lock
     * is held from the prologue to the settle of the dry run. */
    if (acquire(d, UC_VIA_RING_BUDGET_US)) return -EBUSY;
    int words = uc_mesa_prologue(f->pio, d->payload, UC_VIA_PAYLOAD_BYTES / 4u);
    if (words < 0 || (uint64_t)words * 4u + data_bytes > VIA_PCI_BUF_SIZE) {
        release(d);
        d->stats.ring_fallbacks++;     /* Mesa's own fire_buffer fallback: same stream on PCI */
        return pio_wire(f, DRM_VIA_PCICMD, NULL, 0, data_address, data_bytes, user);
    }
    int e = 0;
    if (!user || !user->read || user->read(user->ctx, d->payload + words, data_address, data_bytes)) e = -EFAULT;
    if (!e && (e = uc_mesa_check(f->pio, d->payload + words, data_bytes))) d->stats.ring_refused++;
    if (!e) {
        drm_via_cmdbuffer_t cmd = { .buf = (char *)d->payload, .size = (unsigned long)words * 4u + data_bytes };
        e = call_locked(f, DRM_VIA_CMDBUFFER, &cmd);
        uc_mesa_settle(f->pio, e == 0);
        if (e) d->stats.ring_refused++;
        else { d->stats.ring_submissions++; d->stats.ring_bytes += cmd.size; d->stats.ring_prologue_words += (unsigned)words; }
    }
    release(d);
    return e;
}
static int64_t s32_of(uint32_t v) { return (int64_t)(int32_t)v; }
/* DMA_BLIT of a client: limits as via_build_sg_info, fb footprint inside the
 * client's private surfaces, staging copy, upstream blit, upstream sync, copy
 * back. Synchronous: Linux 6.1 copies nothing of this _IOW record back. */
static int client_blit(struct uc_via_file *f, uint32_t *w, const struct uc_mesa_user *user)
{
    struct uc_via_device *d = f->d;
    uint32_t lines = w[0], length = w[1], fb = w[2], fb_stride = w[3], mem = w[4], mem_stride = w[5];
    bool to_fb = w[7] != 0;
    if (!maps_ready(d) || !f->pio) return -EINVAL;
    if (!lines || !length || lines > 2048u || mem_stride < length || mem_stride - length > 2u * 4096u ||
        (uint64_t)lines * mem_stride > 2048u * 2048u * 4u || fb_stride == 0x80000000u) return -EINVAL;
    int64_t first = fb, last = fb + s32_of(fb_stride) * (int64_t)(lines - 1);
    int64_t lo = first < last ? first : last, hi = (first < last ? last : first) + length;
    if (lo < 0 || !uc_mesa_owns(f->pio, (uint64_t)lo, (uint64_t)(hi - lo))) return -EINVAL;
    /* The user range is the lines' span; via_lock_all_dma_pages pins
     * num_lines * mem_stride bytes (the last stride gap included), so the
     * staging copy covers that whole extent. */
    uint32_t span = (lines - 1u) * mem_stride + length, offset = mem & 15u;
    if (!user || !user->read || (!to_fb && !user->write)) return -EFAULT;
    ciuki_via_enter(d);
    struct uc_via_staging *s = ciuki_via_staging_alloc(d, lines * mem_stride + offset);
    ciuki_via_leave(d);
    if (!s) return -ENOMEM;
    int e = 0;
    if (to_fb && user->read(user->ctx, s->base + offset, mem, span)) e = -EFAULT;
    drm_via_dmablit_t x = { .num_lines = lines, .line_length = length, .fb_addr = fb, .fb_stride = fb_stride,
                            .mem_addr = s->base + offset, .mem_stride = mem_stride, .flags = w[6], .to_fb = (int)to_fb };
    if (!e) e = call(f, DRM_VIA_DMA_BLIT, &x);
    if (!e) {
        drm_via_blitsync_t sync = x.sync;
        e = call(f, DRM_VIA_BLIT_SYNC, &sync);
        if (e) d->lost = true;     /* neither completed nor aborted within the bound */
        else if (!to_fb && user->write(user->ctx, mem, s->base + offset, span)) e = -EFAULT;
        if (!e) { d->stats.blits++; d->stats.blit_bytes += (uint64_t)lines * length; }
    }
    ciuki_via_enter(d);
    ciuki_via_staging_put(d, s);   /* pinned pages keep it until the work item unpins them */
    ciuki_via_leave(d);
    return e;
}
#define WIRE_DMA_INIT 16u
#define WIRE_CMDBUF_SIZE 12u
#define WIRE_IRQWAIT 16u
#define WIRE_DMABLIT 40u
#define WIRE_BLITSYNC 8u
#define WIRE_FUTEX 16u
#define WIRE_AGP 8u
#define WIRE_MAP_INIT 20u
#define WIRE_VBLANK 16u
#define CORE_WAIT_VBLANK 0x3au     /* DRM_IOCTL_NR(DRM_IOCTL_WAIT_VBLANK) */
/* Fixed-width original DRM UAPI, copied through the existing control wire.
 * One context is allocated at file open; ADD_CTX returns that same identity. */
#define CORE_ADD_CTX 0xc0086420u
#define CORE_LOCK 0x4008642au
#define CORE_UNLOCK UC_VIA_CORE_UNLOCK
uint32_t uc_via_reply_bytes(unsigned command, uint32_t bytes)
{
    switch (command) {   /* descriptors with IOC_OUT in via_drm.h / drm.h */
    case CORE_ADD_CTX: return bytes==8u ? bytes : 0u;
    case DRM_VIA_ALLOCMEM: return bytes == 16u ? 16u : 0u;
    case DRM_VIA_DMA_INIT: return bytes == WIRE_DMA_INIT ? bytes : 0u;
    case DRM_VIA_CMDBUF_SIZE: return bytes == WIRE_CMDBUF_SIZE ? bytes : 0u;
    case DRM_VIA_WAIT_IRQ: return bytes == WIRE_IRQWAIT ? bytes : 0u;
    case DRM_VIA_AGP_INIT: case DRM_VIA_FB_INIT: return bytes == WIRE_AGP ? bytes : 0u;
    case DRM_VIA_MAP_INIT: return bytes == WIRE_MAP_INIT ? bytes : 0u;
    case CORE_WAIT_VBLANK: return bytes == WIRE_VBLANK ? bytes : 0u;
    default: return 0u;
    }
}
static int wire_entry(struct uc_via_file *f, unsigned command, void *record, uint32_t bytes, uint32_t data_address,
                uint32_t data_bytes, const struct uc_mesa_user *user)
{
    if (!f || (bytes && !record)) return -EINVAL;
    struct uc_via_device *d = f->d;
    if (!f->f.is_master && d->clients_paused && d->lost && !d->recovering) return -EIO;
    if (d->clients_paused) return -EAGAIN;
    uint32_t *w = record;
    switch (command) {
    case DRM_VIA_ALLOCMEM: case DRM_VIA_FREEMEM: case DRM_VIA_PCICMD:
        return pio_wire(f, command, record, bytes, data_address, data_bytes, user);
    case DRM_VIA_CMDBUFFER:
        if (bytes) return -EINVAL;
        return ring_submit(f, data_address, data_bytes, user);
    case DRM_VIA_FLUSH:
        if (bytes || data_bytes) return -EINVAL;
        if (!uc_via_ring_ready(d)) return pio_wire(f, command, NULL, 0, 0, 0, user);
        return call(f, DRM_VIA_FLUSH, NULL);
    case DRM_VIA_DMA_INIT: {
        if (bytes != WIRE_DMA_INIT || data_bytes) return -EINVAL;
        drm_via_dma_init_t x = { .func = w[0], .offset = w[1], .size = w[2], .reg_pause_addr = w[3] };
        if (x.func == VIA_DMA_INITIALIZED && d->lost) return -EFAULT;   /* lost ring: PCI for new contexts */
        return call(f, DRM_VIA_DMA_INIT, &x);
    }
    case DRM_VIA_CMDBUF_SIZE: {
        if (bytes != WIRE_CMDBUF_SIZE || data_bytes) return -EINVAL;
        drm_via_cmdbuf_size_t x = { .func = w[0], .wait = (int)w[1], .size = w[2] };
        int e = call(f, DRM_VIA_CMDBUF_SIZE, &x);
        w[2] = x.size;
        return e;
    }
    case DRM_VIA_WAIT_IRQ: {
        if (bytes != WIRE_IRQWAIT || data_bytes) return -EINVAL;
        drm_via_irqwait_t x = { .request = { .irq = w[0], .type = (via_irq_seq_type_t)w[1], .sequence = w[2], .signal = w[3] } };
        int e = call(f, DRM_VIA_WAIT_IRQ, &x);
        w[0] = (uint32_t)x.reply.type; w[1] = x.reply.sequence;
        w[2] = (uint32_t)x.reply.tval_sec; w[3] = (uint32_t)x.reply.tval_usec;
        return e;
    }
    case DRM_VIA_DMA_BLIT:
        if (bytes != WIRE_DMABLIT || data_bytes) return -EINVAL;
        if (f->f.is_master) return -EINVAL;     /* the master passes native records */
        return client_blit(f, w, user);
    case DRM_VIA_BLIT_SYNC: {
        if (bytes != WIRE_BLITSYNC || data_bytes) return -EINVAL;
        drm_via_blitsync_t x = { .sync_handle = w[0], .engine = w[1] };
        return call(f, DRM_VIA_BLIT_SYNC, &x);
    }
    case DRM_VIA_DEC_FUTEX: {
        if (bytes != WIRE_FUTEX || data_bytes) return -EINVAL;
        drm_via_futex_t x = { .func = w[0], .ms = w[1], .lock = w[2], .val = w[3] };
        return call(f, DRM_VIA_DEC_FUTEX, &x);
    }
    case DRM_VIA_AGP_INIT: {
        if (bytes != WIRE_AGP || data_bytes) return -EINVAL;
        drm_via_agp_t x = { .offset = w[0], .size = w[1] };
        return call(f, command, &x);     /* DRM_MASTER: clients get -EACCES */
    }
    case DRM_VIA_FB_INIT: {
        if (bytes != WIRE_AGP || data_bytes) return -EINVAL;
        drm_via_fb_t x = { .offset = w[0], .size = w[1] };
        return call(f, command, &x);
    }
    case DRM_VIA_MAP_INIT: {
        if (bytes != WIRE_MAP_INIT || data_bytes) return -EINVAL;
        drm_via_init_t x = { .func = w[0], .sarea_priv_offset = w[1], .fb_offset = w[2], .mmio_offset = w[3], .agpAddr = w[4] };
        return call(f, command, &x);
    }
    case CORE_WAIT_VBLANK:
        if (bytes != WIRE_VBLANK || data_bytes) return -EINVAL;
        return uc_via_wait_vblank(f, w);
    default:
        return -EINVAL;
    }
}
int uc_via_wire(struct uc_via_file *f, unsigned command, void *record, uint32_t bytes, uint32_t data_address,
                uint32_t data_bytes, const struct uc_mesa_user *user)
{
    if (!f) return -EINVAL;
    struct uc_via_device *d=f->d;
    if (command==CORE_ADD_CTX || command==CORE_LOCK || command==CORE_UNLOCK) {
        if (!record || bytes!=8 || data_bytes || data_address) return -EINVAL;
        uint32_t *w=record;
        if (command==CORE_ADD_CTX) {
            if (w[1]) return -EINVAL;
            w[0]=uc_via_native_context(f);return 0;
        }
        return command==CORE_LOCK ? uc_via_native_lock(f,w[0],w[1]) :
            w[1] ? -EINVAL : uc_via_native_unlock(f,w[0]);
    }
    /* A copied payload/provider may yield before it takes the hardware
     * lock. Keep the whole entry visible to VT preparation, including PIO
     * allocations and final copy-out, not just its individual ioctls. */
    if (!client_enter(d)) return d->lost && !d->recovering ? -EIO : -EAGAIN;
    int e=wire_entry(f,command,record,bytes,data_address,data_bytes,user);
    client_leave(d);
    return e;
}
