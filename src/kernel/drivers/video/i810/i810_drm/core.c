/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: the legacy DRM core ioctls of a
 * DRIVER_LEGACY | DRIVER_USE_AGP | DRIVER_HAVE_DMA device without
 * DRIVER_HAVE_IRQ, DRIVER_SG, DRIVER_PCI_DMA, DRIVER_GEM or DRIVER_MODESET
 * (the i810 module's driver_features), restated from Linux v6.1.100:
 * drivers/gpu/drm/drm_ioctl.c (drm_ioctls[] 570-640, drm_getunique 116-134,
 * drm_set_busid 145-168, drm_getclient 182-207, drm_getstats 221-230,
 * drm_getcap 235-300, drm_setclientcap 302-366, drm_setversion 383-424,
 * drm_copy_field 473-496, drm_version 510-529, drm_ioctl_permit 531-553),
 * drm_auth.c (drm_getmagic 94-112, drm_authmagic 114-131,
 * drm_setmaster_ioctl 247-296, drm_dropmaster_ioctl 298-328),
 * drm_context.c (ctxbitmap_next 80-89, getsareactx 178-224, setsareactx
 * 226-262, context_switch 276-302, switch_complete 304-325, resctx 331-357,
 * addctx 366-409, getctx 417-434, switchctx 443-457, newctx 467-484,
 * rmctx 493-523), drm_bufs.c (addmap_ioctl 380-405, getmap_ioctl 420-458,
 * rmmap_ioctl 610-651, addbufs 1273-1298, infobufs, markbufs, freebufs,
 * dma_ioctl), drm_lock.c (drm_legacy_lock 164-247, drm_legacy_unlock
 * 257-274, idlelock 290-326), drm_agpsupport.c (info 59-89, acquire
 * 103-130, release 141-155, enable 167-185, alloc 195-235, unbind 267-290,
 * bind 302-330, free 343-368), drm_irq.c (irq_control 163-204 returns 0
 * without DRIVER_HAVE_IRQ, irq_by_busid -EOPNOTSUPP).
 * Part of module.c's translation unit (its static driver, permit and lock
 * helpers). Contract: docs/design/i810-drm-complete.md section 8. */

#define CI810_CORE_LOCK_BUDGET_US 1000000u   /* DRM_IOCTL_LOCK: the stand-in for a signal (section 8) */

static int c_noop(struct ci810_file *f, void *data) { (void)f; (void)data; return 0; }
static int c_invalid(struct ci810_file *f, void *data) { (void)f; (void)data; return -EINVAL; }
static int c_unsupported(struct ci810_file *f, void *data) { (void)f; (void)data; return -EOPNOTSUPP; }

/* drm_copy_field: the exact length is reported; at most the buffer is copied. */
static int copy_field(char *buf, size_t *len, const char *value)
{
    size_t n = 0;
    while (value[n]) n++;
    size_t copy = n > *len ? *len : n;
    *len = n;
    if (copy && buf) memcpy(buf, value, copy);
    else if (copy) return -EFAULT;
    return 0;
}
static int c_version(struct ci810_file *f, void *data)
{
    struct drm_version *v = data;
    const struct drm_driver *drv = f->d->dev.driver;
    v->version_major = drv->major;
    v->version_minor = drv->minor;
    v->version_patchlevel = drv->patchlevel;
    int e = copy_field(v->name, &v->name_len, drv->name);
    if (!e) e = copy_field(v->date, &v->date_len, drv->date);
    if (!e) e = copy_field(v->desc, &v->desc_len, drv->desc);
    return e;
}
static int c_getunique(struct ci810_file *f, void *data)
{
    struct drm_unique *u = data;
    struct ci810_device *d = f->d;
    if (u->unique_len >= d->unique_len && d->unique_len) {
        if (!u->unique) return -EFAULT;
        memcpy(u->unique, d->unique, d->unique_len);
    }
    u->unique_len = d->unique_len;
    return 0;
}
static int c_getmagic(struct ci810_file *f, void *data)
{
    struct drm_auth *auth = data;
    if (!f->magic) {
        uint32_t magic = ++f->d->next_magic;           /* idr_alloc(&magic_map, file, 1, 0) */
        if (!magic) return -ENOSPC;
        f->magic = magic;
    }
    auth->magic = f->magic;
    return 0;
}
static int c_authmagic(struct ci810_file *f, void *data)
{
    struct drm_auth *auth = data;
    for (struct ci810_file *o = f->d->files; o; o = o->next)
        if (auth->magic && o->magic == auth->magic && !o->magic_used) {
            o->f.authenticated = true;
            o->magic_used = true;                       /* idr_replace(..., NULL, magic) */
            return 0;
        }
    return -EINVAL;
}
/* drm_irq.c drm_legacy_irq_by_busid: a device without DRIVER_HAVE_IRQ. */
static int c_irq_busid(struct ci810_file *f, void *data) { (void)f; (void)data; return -EOPNOTSUPP; }
/* drm_irq.c:170-175: "if we haven't irq we fallback for compatibility reasons" */
static int c_control(struct ci810_file *f, void *data) { (void)f; (void)data; return 0; }
static int c_getmap(struct ci810_file *f, void *data)
{
    struct drm_map *map = data;
    long idx = (long)map->offset;
    if (idx < 0) return -EINVAL;
    struct drm_map_list *e;
    long i = 0;
    list_for_each_entry(e, &f->d->dev.maplist, head) {
        if (i++ != idx) continue;
        if (!e->map) return -EINVAL;
        map->offset = e->map->offset;
        map->size = e->map->size;
        map->type = e->map->type;
        map->flags = e->map->flags;
        map->handle = (void *)(unsigned long)e->user_token;
        map->mtrr = -1;                                 /* arch_phys_wc_index without an MTRR */
        return 0;
    }
    return -EINVAL;
}
static int c_getclient(struct ci810_file *f, void *data)
{
    struct drm_client *client = data;
    if (client->idx != 0) return -EINVAL;
    client->auth = f->f.authenticated;
    client->pid = 0;                                    /* task_pid_vnr: the kernel's own server */
    client->uid = 65534;                                /* overflowuid */
    client->magic = 0;
    client->iocs = 0;
    return 0;
}
static int c_getstats(struct ci810_file *f, void *data)
{
    (void)f;
    memset(data, 0, sizeof(struct drm_stats));
    return 0;
}
static int c_getcap(struct ci810_file *f, void *data)
{
    (void)f;
    struct drm_get_cap *req = data;
    req->value = 0;
    switch (req->capability) {
    case DRM_CAP_TIMESTAMP_MONOTONIC: req->value = 1; return 0;
    case DRM_CAP_PRIME: return 0;                       /* no prime_fd_to_handle / prime_handle_to_fd */
    case DRM_CAP_SYNCOBJ: case DRM_CAP_SYNCOBJ_TIMELINE: return 0;
    }
    return -EOPNOTSUPP;                                 /* other caps only work with KMS drivers */
}
static int c_setversion(struct ci810_file *f, void *data)
{
    struct drm_set_version *sv = data;
    struct ci810_device *d = f->d;
    const struct drm_driver *drv = d->dev.driver;
    int ret = 0;
    if (sv->drm_di_major != -1) {
        if (sv->drm_di_major != DRM_IF_MAJOR || sv->drm_di_minor < 0 || sv->drm_di_minor > DRM_IF_MINOR) {
            ret = -EINVAL;
            goto done;
        }
        int if_version = DRM_IF_VERSION(sv->drm_di_major, sv->drm_di_minor);
        if (if_version > d->if_version) d->if_version = if_version;
        if (sv->drm_di_minor >= 1) {
            /* drm_set_busid -> drm_pci_set_busid: "pci:%04x:%02x:%02x.%d" */
            static const char hex[] = "0123456789abcdef";
            char *u = d->unique;
            const char *head = "pci:0000:";
            unsigned n = 0;
            while (head[n]) { u[n] = head[n]; n++; }
            u[n++] = hex[(d->p.pci_bus >> 4) & 15]; u[n++] = hex[d->p.pci_bus & 15]; u[n++] = ':';
            u[n++] = hex[(d->p.pci_slot >> 4) & 1]; u[n++] = hex[d->p.pci_slot & 15]; u[n++] = '.';
            u[n++] = (char)('0' + (d->p.pci_function & 7));
            u[n] = 0;
            d->unique_len = n;
        }
    }
    if (sv->drm_dd_major != -1) {
        if (sv->drm_dd_major != drv->major || sv->drm_dd_minor < 0 || sv->drm_dd_minor > drv->minor) ret = -EINVAL;
    }
done:
    sv->drm_di_major = DRM_IF_MAJOR;
    sv->drm_di_minor = DRM_IF_MINOR;
    sv->drm_dd_major = drv->major;
    sv->drm_dd_minor = drv->minor;
    return ret;
}
/* drm_setmaster_ioctl / drm_dropmaster_ioctl for the device's one primary
 * master file: drm_master_check_perm refuses a file that never was master
 * and is not CAP_SYS_ADMIN (every client of this device). */
static int c_setmaster(struct ci810_file *f, void *data)
{
    (void)data;
    struct ci810_device *d = f->d;
    if (d->master_file != f) return -EACCES;
    f->dropped = false;
    return 0;
}
static int c_dropmaster(struct ci810_file *f, void *data)
{
    (void)data;
    struct ci810_device *d = f->d;
    if (d->master_file != f) return -EACCES;
    if (f->dropped) return -EINVAL;
    f->dropped = true;
    return 0;
}

/* ---- maps ---------------------------------------------------------------------- */
static int c_addmap(struct ci810_file *f, void *data)
{
    struct drm_map *map = data;
    struct ci810_device *d = f->d;
    if (map->type != _DRM_FRAME_BUFFER && map->type != _DRM_REGISTERS && map->type != _DRM_SHM &&
        map->type != _DRM_AGP)
        return -EINVAL;                                 /* _DRM_SCATTER_GATHER needs dev->sg; _DRM_CONSISTENT is PCI DMA */
    if (map->offset > UINT32_MAX || map->size > (1u << 30)) return -EINVAL;
    if (map->type == _DRM_SHM && (map->size > (1u << 20) || !map->size)) return -EINVAL;
    uint32_t token = 0;
    void *shm = NULL;
    uint32_t size = (uint32_t)map->size;
    if (map->type == _DRM_SHM) {
        size = (uint32_t)PAGE_ALIGN((unsigned long)size);
        /* An existing lock SAREA is returned whole, as find_matching does;
         * a new SHM map gets zeroed pages (vmalloc_user). */
        if (!((map->flags & _DRM_CONTAINS_LOCK) && d->master.lock.hw_lock)) {
            shm = d->p.alloc(d->p.ctx, size);
            if (!shm) return -ENOMEM;
        }
    }
    struct ci810_device *previous = ciuki_i810_enter(d);
    int e = ciuki_i810_addmap(d, &d->master, map->type, (uint32_t)map->offset, size, map->flags, shm, &token);
    ciuki_i810_leave(previous);
    if (e) { if (shm) d->p.free(d->p.ctx, shm); return e; }
    if (shm && (map->flags & _DRM_CONTAINS_LOCK) && !d->sarea) { d->sarea = shm; d->sarea_bytes = size; }
    map->handle = (void *)(unsigned long)token;
    map->mtrr = -1;
    return 0;
}
static struct drm_map_list *map_by_token(struct ci810_device *d, uint64_t token)
{
    struct drm_map_list *e;
    list_for_each_entry(e, &d->dev.maplist, head)
        if (e->map && e->user_token == token) return e;
    return NULL;
}
static int c_rmmap(struct ci810_file *f, void *data)
{
    struct drm_map *request = data;
    struct ci810_device *d = f->d;
    struct drm_map_list *e = map_by_token(d, (unsigned long)request->handle);
    if (!e || !(e->map->flags & _DRM_REMOVABLE)) return -EINVAL;
    if (e->map->type == _DRM_REGISTERS || e->map->type == _DRM_FRAME_BUFFER) return 0;   /* permanent */
    struct ci810_device *previous = ciuki_i810_enter(d);
    int r = ciuki_i810_rmmap(d, e->map);
    ciuki_i810_leave(previous);
    return r;
}
void *ci810_map_address(struct ci810_file *f, uint64_t token, uint32_t bytes)
{
    if (!f || !bytes) return NULL;
    struct drm_map_list *e = map_by_token(f->d, token);
    if (!e || e->map->type != _DRM_SHM || bytes > e->map->size) return NULL;
    return e->map->handle;
}

/* ---- buffers -------------------------------------------------------------------- */
static int c_addbufs(struct ci810_file *f, void *data)
{
    struct drm_buf_desc *request = data;
    struct ci810_device *d = f->d;
    if (request->flags & _DRM_AGP_BUFFER) {
        /* drm_legacy_addbufs_agp, with ci810_add_bufs's admission: buffers
         * inside the aperture (a buffer without its kernel mapping cannot
         * be dispatched). */
        if (request->count <= 0 || request->size <= 0 || request->size > (1 << DRM_MAX_ORDER) ||
            (uint64_t)request->agp_start + (uint64_t)request->count *
                (uint64_t)(1u << order_base_2((unsigned)request->size)) > d->p.aperture_bytes)
            return -EINVAL;
        struct ci810_device *previous = ciuki_i810_enter(d);
        int e = ciuki_i810_addbufs_agp(&d->dev, request);
        ciuki_i810_leave(previous);
        if (!e) d->stats.buffers = (uint32_t)d->dev.dma->buf_count;
        return e;
    }
    if (request->flags & _DRM_SG_BUFFER) return -EOPNOTSUPP;     /* drm_legacy_addbufs_sg: no DRIVER_SG */
    if (request->flags & _DRM_FB_BUFFER) return -EINVAL;
    return -EOPNOTSUPP;                                          /* drm_legacy_addbufs_pci: no DRIVER_PCI_DMA */
}
static int c_infobufs(struct ci810_file *f, void *data)
{
    struct drm_buf_info *request = data;
    struct drm_device *dev = &f->d->dev;
    struct drm_device_dma *dma = dev->dma;
    if (!dma) return -EINVAL;
    if (atomic_read(&dev->buf_alloc)) return -EBUSY;
    ++dev->buf_use;                                     /* Can't allocate more after this call */
    int count = 0;
    for (int i = 0; i < DRM_MAX_ORDER + 1; i++) if (dma->bufs[i].buf_count) ++count;
    if (request->count >= count) {
        if (count && !request->list) return -EFAULT;
        for (int i = 0, n = 0; i < DRM_MAX_ORDER + 1; i++) {
            struct drm_buf_entry *from = &dma->bufs[i];
            if (!from->buf_count) continue;
            struct drm_buf_desc *to = &request->list[n++];  /* copy_one_buf */
            to->count = from->buf_count;
            to->size = from->buf_size;
            to->low_mark = from->low_mark;
            to->high_mark = from->high_mark;
        }
    }
    request->count = count;
    return 0;
}
static int c_markbufs(struct ci810_file *f, void *data)
{
    struct drm_buf_desc *request = data;
    struct drm_device_dma *dma = f->d->dev.dma;
    if (!dma) return -EINVAL;
    int order = order_base_2((unsigned long)(unsigned)request->size);
    if (request->size <= 0 || order < DRM_MIN_ORDER || order > DRM_MAX_ORDER) return -EINVAL;
    struct drm_buf_entry *entry = &dma->bufs[order];
    if (request->low_mark < 0 || request->low_mark > entry->buf_count) return -EINVAL;
    if (request->high_mark < 0 || request->high_mark > entry->buf_count) return -EINVAL;
    entry->low_mark = request->low_mark;
    entry->high_mark = request->high_mark;
    return 0;
}
static int c_freebufs(struct ci810_file *f, void *data)
{
    struct drm_buf_free *request = data;
    struct drm_device_dma *dma = f->d->dev.dma;
    if (!dma) return -EINVAL;
    if (request->count > 0 && !request->list) return -EFAULT;
    for (int i = 0; i < request->count; i++) {
        int idx = request->list[i];
        if (idx < 0 || idx >= dma->buf_count) return -EINVAL;
        struct drm_buf *buf = dma->buflist[idx];
        if (buf->file_priv != &f->f) return -EINVAL;    /* "freeing buffer not owned" */
        ciuki_i810_free_buffer(buf);
    }
    return 0;
}
/* drm_legacy_mapbufs would vm_mmap the whole AGP buffer region into the
 * caller. Under D5 no client mapping of memory the GPU executes is
 * admitted (section 4); the per-buffer GETBUF staging view is the path. */
static int c_mapbufs(struct ci810_file *f, void *data) { (void)f; (void)data; return -EPERM; }
static int c_dma(struct ci810_file *f, void *data)      /* no driver dma_ioctl */
{ (void)f; (void)data; return -EINVAL; }

/* ---- contexts --------------------------------------------------------------------- */
static struct ci810_ctx *ctx_of(struct ci810_device *d, unsigned handle)
{
    for (int i = 0; i < CI810_CONTEXTS; i++)
        if (d->ctx[i].used && d->ctx[i].handle == handle) return &d->ctx[i];
    return NULL;
}
static int c_resctx(struct ci810_file *f, void *data)
{
    (void)f;
    struct drm_ctx_res *res = data;
    if (res->count >= DRM_RESERVED_CONTEXTS) {
        if (!res->contexts) return -EFAULT;
        for (int i = 0; i < DRM_RESERVED_CONTEXTS; i++) res->contexts[i] = (struct drm_ctx){ .handle = (drm_context_t)i };
    }
    res->count = DRM_RESERVED_CONTEXTS;
    return 0;
}
static int c_addctx(struct ci810_file *f, void *data)
{
    struct drm_ctx *ctx = data;
    struct ci810_device *d = f->d;
    unsigned handle = context_alloc(d);
    if (!handle) return -ENOSPC;
    for (int i = 0; i < CI810_CONTEXTS; i++)
        if (!d->ctx[i].used) {
            d->ctx[i] = (struct ci810_ctx){ .handle = handle, .tag = f, .used = true };
            ctx->handle = handle;
            return 0;
        }
    return -ENOSPC;                                     /* idr_alloc: "Not enough free contexts" */
}
static int c_rmctx(struct ci810_file *f, void *data)
{
    struct drm_ctx *ctx = data;
    struct ci810_device *d = f->d;
    if (ctx->handle != DRM_KERNEL_CONTEXT)              /* no context_dtor; ctxbitmap_free and the list entry */
        for (int i = 0; i < CI810_CONTEXTS; i++)
            if (d->ctx[i].used && d->ctx[i].handle == ctx->handle) d->ctx[i] = (struct ci810_ctx){ 0 };
    return 0;
}
static int c_getctx(struct ci810_file *f, void *data) { (void)f; ((struct drm_ctx *)data)->flags = 0; return 0; }
static int c_switchctx(struct ci810_file *f, void *data)
{
    struct drm_ctx *ctx = data;
    struct ci810_device *d = f->d;
    if (d->context_flag) return -EBUSY;                 /* "Reentering -- FIXME" */
    d->context_flag = true;
    if ((int)ctx->handle == d->last_context) d->context_flag = false;
    return 0;
}
static int c_newctx(struct ci810_file *f, void *data)
{
    struct drm_ctx *ctx = data;
    struct ci810_device *d = f->d;
    if (!d->master.lock.hw_lock) return -EINVAL;        /* Linux dereferences the absent lock */
    d->last_context = (int)ctx->handle;
    if (!_DRM_LOCK_IS_HELD(d->master.lock.hw_lock->lock)) DRM_ERROR("Lock isn't held after context switch\n");
    d->context_flag = false;
    return 0;
}
static int c_setsareactx(struct ci810_file *f, void *data)
{
    struct drm_ctx_priv_map *request = data;
    struct ci810_device *d = f->d;
    struct drm_map_list *e = map_by_token(d, (unsigned long)request->handle);
    struct ci810_ctx *c = ctx_of(d, request->ctx_id);
    if (!e || !c) return -EINVAL;                       /* no map / idr_replace of an absent id */
    c->sarea = e->map;
    return 0;
}
static int c_getsareactx(struct ci810_file *f, void *data)
{
    struct drm_ctx_priv_map *request = data;
    struct ci810_device *d = f->d;
    struct ci810_ctx *c = ctx_of(d, request->ctx_id);
    if (!c || !c->sarea) return -EINVAL;
    struct drm_map_list *e = ciuki_i810_maplist_of(d, c->sarea);
    if (!e) return -EINVAL;
    request->handle = (void *)(unsigned long)e->user_token;
    return 0;
}

/* ---- the DRM lock for a context (drm_legacy_lock / drm_legacy_unlock) ---------------- */
static int lock_context(struct ci810_file *f, unsigned context, unsigned flags, uint32_t budget_us)
{
    struct ci810_device *d = f->d;
    struct drm_master *master = f->f.master;
    f->waiters++;
    struct ci810_device *previous = ciuki_i810_enter(d);
    ++f->f.lock_count;
    master->lock.user_waiters++;
    uint64_t start = d->p.now_us(d->p.ctx);
    int ret = 0;
    for (uint32_t steps = 0;; steps++) {
        if (!master->lock.hw_lock) { ret = -EINTR; break; }
        if (ciuki_i810_lock_take(&master->lock, context)) {
            master->lock.file_priv = &f->f;
            master->lock.lock_time = jiffies;
            break;
        }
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
static int c_lock(struct ci810_file *f, void *data)
{
    struct drm_lock *lock = data;
    if (lock->context == DRM_KERNEL_CONTEXT) { ++f->f.lock_count; return -EINVAL; }
    return lock_context(f, (unsigned)lock->context, lock->flags, CI810_CORE_LOCK_BUDGET_US);
}
/* Deviation (section 4): a file frees the lock only when the named context
 * holds it and no other file owns that context (Linux frees it for any
 * caller). The X server's lightweight DRM_LIGHT_LOCK leaves file_priv as it
 * was; its contended drmUnlock names its own context and is admitted by
 * that context. fx-intelops round 6: a context no file owns any more is
 * admitted too: 1.7.7 DRICloseScreen destroys the server's context
 * (DRIDestroyContextPriv) before its drmUnlock (dri.c DRICloseScreen), and
 * refusing it left the lock held by a dead context. */
static int c_unlock(struct ci810_file *f, void *data)
{
    struct drm_lock *lock = data;
    struct drm_master *master = f->f.master;
    if (lock->context == DRM_KERNEL_CONTEXT) return -EINVAL;
    const struct ci810_file *owner = context_file(f->d, (unsigned)lock->context);
    if (!master->lock.hw_lock || !_DRM_LOCK_IS_HELD(master->lock.hw_lock->lock) ||
        _DRM_LOCKING_CONTEXT(master->lock.hw_lock->lock) != (unsigned)lock->context ||
        (owner && owner != f))
        return -EINVAL;
    struct ci810_device *previous = ciuki_i810_enter(f->d);
    (void)ciuki_i810_lock_free(&master->lock, (unsigned)lock->context);
    master->lock.file_priv = NULL;
    ciuki_i810_leave(previous);
    return 0;
}

/* ---- AGP through the owner's bridge ---------------------------------------------- */
static struct drm_agp_mem *agp_entry(struct ci810_device *d, unsigned long handle)
{
    struct drm_agp_mem *e;
    list_for_each_entry(e, &d->dev.agp->memory, head)
        if (e->handle == handle) return e;
    return NULL;
}
static int c_agp_acquire(struct ci810_file *f, void *data)
{
    (void)data;
    struct ci810_device *d = f->d;
    if (!d->dev.agp) return -ENODEV;
    if (d->dev.agp->acquired) return -EBUSY;
    if (!d->p.agp || d->p.agp->acquire(d->p.ctx)) return -ENODEV;   /* agp_backend_acquire */
    d->dev.agp->acquired = 1;
    return 0;
}
static int c_agp_release(struct ci810_file *f, void *data)
{
    for (int i = 0; i < CI810_AGP_ZONES; i++) if (f->d->zone[i].native_file) return -EBUSY;
    (void)data;
    struct ci810_device *d = f->d;
    if (!d->dev.agp || !d->dev.agp->acquired) return -EINVAL;
    if (d->p.agp) (void)d->p.agp->release(d->p.ctx);
    d->dev.agp->acquired = 0;
    return 0;
}
static int c_agp_enable(struct ci810_file *f, void *data)
{
    struct drm_agp_mode *mode = data;
    struct ci810_device *d = f->d;
    if (!d->dev.agp || !d->dev.agp->acquired || !d->p.agp) return -EINVAL;
    d->dev.agp->mode = mode->mode;
    int e = d->p.agp->enable(d->p.ctx, (uint32_t)mode->mode);   /* agp_enable (void in Linux) */
    if (e) return e;
    d->dev.agp->enabled = 1;
    return 0;
}
static int c_agp_info(struct ci810_file *f, void *data)
{
    struct drm_agp_info *info = data;
    struct ci810_device *d = f->d;
    if (!d->dev.agp || !d->dev.agp->acquired || !d->p.agp) return -EINVAL;
    int major = 0, minor = 0;
    uint32_t mode = 0, max_pages = 0, used_pages = 0;
    int e = d->p.agp->info(d->p.ctx, &major, &minor, &mode, &max_pages, &used_pages);
    if (e) return e;
    info->agp_version_major = major;
    info->agp_version_minor = minor;
    info->mode = mode;
    info->aperture_base = d->dev.agp->agp_info.aper_base;
    info->aperture_size = d->dev.agp->agp_info.aper_size * 1024ul * 1024ul;
    info->memory_allowed = (unsigned long)max_pages << PAGE_SHIFT;
    info->memory_used = (unsigned long)used_pages << PAGE_SHIFT;
    info->id_vendor = 0x8086;
    info->id_device = d->pci_device;
    return 0;
}
static int c_agp_alloc(struct ci810_file *f, void *data)
{
    struct drm_agp_buffer *request = data;
    struct ci810_device *d = f->d;
    if (!d->dev.agp || !d->dev.agp->acquired || !d->p.agp) return -EINVAL;
    unsigned long pages = (request->size + PAGE_SIZE - 1) / PAGE_SIZE;
    if (!pages || pages > d->p.aperture_bytes / PAGE_SIZE) return -ENOMEM;   /* agp_allocate_memory refuses */
    struct drm_agp_mem *entry = zone_slot(d);
    if (!entry) return -ENOMEM;                          /* kzalloc of the entry */
    uint32_t key = 0, physical = 0;
    int e = d->p.agp->alloc(d->p.ctx, (uint32_t)pages, (uint32_t)request->type, &key, &physical);
    if (e) return -ENOMEM;
    *entry = (struct drm_agp_mem){ .handle = (unsigned long)key + 1, .bound = 0, .pages = (int)pages,
                                   .key = key, .owned = 1 };
    list_add(&entry->head, &d->dev.agp->memory);
    d->nzones++;
    request->handle = entry->handle;
    request->physical = physical;
    return 0;
}
static int c_agp_unbind(struct ci810_file *f, void *data)
{
    struct drm_agp_binding *request = data;
    struct ci810_device *d = f->d;
    if (!d->dev.agp || !d->dev.agp->acquired) return -EINVAL;
    struct drm_agp_mem *entry = agp_entry(d, request->handle);
    if (!entry || !entry->bound || !entry->owned) return -EINVAL;
    if (entry->native_file) return -EBUSY;
    int e = d->p.agp->unbind(d->p.ctx, entry->key);
    if (!e) entry->bound = 0;
    return e;
}
static int c_agp_bind(struct ci810_file *f, void *data)
{
    struct drm_agp_binding *request = data;
    struct ci810_device *d = f->d;
    if (!d->dev.agp || !d->dev.agp->acquired) return -EINVAL;
    struct drm_agp_mem *entry = agp_entry(d, request->handle);
    if (!entry || entry->bound || !entry->owned) return -EINVAL;
    unsigned long page = (request->offset + PAGE_SIZE - 1) / PAGE_SIZE;
    if (page > d->p.aperture_bytes / PAGE_SIZE) return -EINVAL;
    int e = d->p.agp->bind(d->p.ctx, entry->key, (uint32_t)page);
    if (e) return e;
    entry->bound = d->dev.agp->base + (page << PAGE_SHIFT);
    return 0;
}
static int c_agp_free(struct ci810_file *f, void *data)
{
    struct drm_agp_buffer *request = data;
    struct ci810_device *d = f->d;
    if (!d->dev.agp || !d->dev.agp->acquired) return -EINVAL;
    struct drm_agp_mem *entry = agp_entry(d, request->handle);
    if (!entry || !entry->owned) return -EINVAL;
    if (entry->native_file) return -EBUSY;
    if (entry->bound) (void)d->p.agp->unbind(d->p.ctx, entry->key);
    list_del(&entry->head);
    (void)d->p.agp->free(d->p.ctx, entry->key);
    *entry = (struct drm_agp_mem){ 0 };
    d->nzones--;
    return 0;
}
int ci810_agp_unbind(struct ci810_file *f, uint32_t offset)
{
    if (!is_master(f)) return -EACCES;
    struct ci810_device *d = f->d;
    if (!d->dev.agp) return -EINVAL;
    struct drm_agp_mem *e;
    list_for_each_entry(e, &d->dev.agp->memory, head)
        if (!e->owned && e->bound == d->dev.agp->base + offset) {
            list_del(&e->head);
            *e = (struct drm_agp_mem){ 0 };
            d->nzones--;
            return 0;
        }
    return -EINVAL;
}

/* ---- the table (drm_ioctls[] of drm_ioctl.c 570-640, legacy entries) ----------------- */
struct core_desc { uint8_t flags; uint16_t bytes; int (*func)(struct ci810_file *, void *); };
#define AMR (DRM_AUTH | DRM_MASTER | DRM_ROOT_ONLY)
#define CORE(nr, rec, fl, fn) [nr] = { (fl), (uint16_t)(rec), (fn) }
static const struct core_desc core_ioctls[0x40] = {
    CORE(0x00, sizeof(struct drm_version), DRM_RENDER_ALLOW, c_version),
    CORE(0x01, sizeof(struct drm_unique), 0, c_getunique),
    CORE(0x02, sizeof(struct drm_auth), 0, c_getmagic),
    CORE(0x03, sizeof(struct drm_irq_busid), DRM_MASTER | DRM_ROOT_ONLY, c_irq_busid),
    CORE(0x04, sizeof(struct drm_map), 0, c_getmap),
    CORE(0x05, sizeof(struct drm_client), 0, c_getclient),
    CORE(0x06, sizeof(struct drm_stats), 0, c_getstats),
    CORE(0x07, sizeof(struct drm_set_version), DRM_MASTER, c_setversion),
    CORE(0x08, sizeof(struct drm_modeset_ctl), 0, c_noop),         /* no vblank: "just no-op" */
    CORE(0x09, 0, DRM_RENDER_ALLOW, c_unsupported),                  /* GEM_CLOSE: no DRIVER_GEM */
    CORE(0x0a, 0, DRM_AUTH, c_unsupported),                          /* GEM_FLINK */
    CORE(0x0b, 0, DRM_AUTH, c_unsupported),                          /* GEM_OPEN */
    CORE(0x0c, sizeof(struct drm_get_cap), DRM_RENDER_ALLOW, c_getcap),
    CORE(0x0d, sizeof(struct drm_set_client_cap), 0, c_unsupported), /* only KMS client caps */
    CORE(0x10, sizeof(struct drm_unique), AMR, c_invalid),           /* SET_UNIQUE: drm_invalid_op */
    CORE(0x11, sizeof(struct drm_auth), DRM_MASTER, c_authmagic),
    CORE(0x12, sizeof(struct drm_block), AMR, c_noop),
    CORE(0x13, sizeof(struct drm_block), AMR, c_noop),
    CORE(0x14, sizeof(struct drm_control), AMR, c_control),
    CORE(0x15, sizeof(struct drm_map), AMR, c_addmap),
    CORE(0x16, sizeof(struct drm_buf_desc), AMR, c_addbufs),
    CORE(0x17, sizeof(struct drm_buf_desc), AMR, c_markbufs),
    CORE(0x18, sizeof(struct drm_buf_info), DRM_AUTH, c_infobufs),
    CORE(0x19, sizeof(struct drm_buf_map), DRM_AUTH, c_mapbufs),
    CORE(0x1a, sizeof(struct drm_buf_free), DRM_AUTH, c_freebufs),
    CORE(0x1b, sizeof(struct drm_map), DRM_AUTH, c_rmmap),
    CORE(0x1c, sizeof(struct drm_ctx_priv_map), AMR, c_setsareactx),
    CORE(0x1d, sizeof(struct drm_ctx_priv_map), DRM_AUTH, c_getsareactx),
    CORE(0x1e, 0, 0, c_setmaster),
    CORE(0x1f, 0, 0, c_dropmaster),
    CORE(0x20, sizeof(struct drm_ctx), DRM_AUTH | DRM_ROOT_ONLY, c_addctx),
    CORE(0x21, sizeof(struct drm_ctx), AMR, c_rmctx),
    CORE(0x22, sizeof(struct drm_ctx), AMR, c_noop),                 /* MOD_CTX */
    CORE(0x23, sizeof(struct drm_ctx), DRM_AUTH, c_getctx),
    CORE(0x24, sizeof(struct drm_ctx), AMR, c_switchctx),
    CORE(0x25, sizeof(struct drm_ctx), AMR, c_newctx),
    CORE(0x26, sizeof(struct drm_ctx_res), DRM_AUTH, c_resctx),
    CORE(0x27, sizeof(struct drm_draw), AMR, c_noop),                /* ADD_DRAW */
    CORE(0x28, sizeof(struct drm_draw), AMR, c_noop),                /* RM_DRAW */
    CORE(0x29, sizeof(struct drm_dma), DRM_AUTH, c_dma),
    CORE(0x2a, sizeof(struct drm_lock), DRM_AUTH, c_lock),
    CORE(0x2b, sizeof(struct drm_lock), DRM_AUTH, c_unlock),
    CORE(0x2c, sizeof(struct drm_lock), DRM_AUTH, c_noop),           /* FINISH */
    CORE(0x2d, 0, DRM_RENDER_ALLOW, c_unsupported),                  /* PRIME: no prime functions */
    CORE(0x2e, 0, DRM_RENDER_ALLOW, c_unsupported),
    CORE(0x30, 0, AMR, c_agp_acquire),
    CORE(0x31, 0, AMR, c_agp_release),
    CORE(0x32, sizeof(struct drm_agp_mode), AMR, c_agp_enable),
    CORE(0x33, sizeof(struct drm_agp_info), DRM_AUTH, c_agp_info),
    CORE(0x34, sizeof(struct drm_agp_buffer), AMR, c_agp_alloc),
    CORE(0x35, sizeof(struct drm_agp_buffer), AMR, c_agp_free),
    CORE(0x36, sizeof(struct drm_agp_binding), AMR, c_agp_bind),
    CORE(0x37, sizeof(struct drm_agp_binding), AMR, c_agp_unbind),
    CORE(0x38, sizeof(struct drm_scatter_gather), AMR, c_unsupported),  /* SG_ALLOC: no DRIVER_SG */
    CORE(0x39, sizeof(struct drm_scatter_gather), AMR, c_unsupported),
    CORE(0x3a, 0, DRM_UNLOCKED, c_unsupported),                      /* WAIT_VBLANK: no vblank */
    CORE(0x3b, 0, 0, c_unsupported),                                 /* CRTC sequence: KMS only */
    CORE(0x3c, 0, 0, c_unsupported),
    CORE(0x3f, sizeof(struct drm_update_draw), AMR, c_noop),         /* UPDATE_DRAW */
};
#undef CORE
#undef AMR

int ci810_core_ioctl(struct ci810_file *f, unsigned nr, void *data, uint32_t bytes)
{
    if (!f) return -EINVAL;
    struct ci810_device *d = f->d;
    if (nr >= 0xa0 && nr < 0xd0) return -EOPNOTSUPP;   /* MODE_* and syncobj: no DRIVER_MODESET/SYNCOBJ */
    if (nr >= 0x40 || !core_ioctls[nr].func) return -EINVAL;
    const struct core_desc *c = &core_ioctls[nr];
    /* drm_ioctl copies the record in (the table's size), then permits. */
    if (c->func != c_unsupported && (bytes != c->bytes || (c->bytes && !data))) return -EINVAL;
    if (ciuki_i810_busy(d) || (d->idle_locked && c->func != c_unlock)) return -EBUSY;
    int e = permit((enum drm_ioctl_flags)c->flags, f);
    if (e) { d->stats.refused++; return e; }
    d->stats.ioctls++;
    return c->func(f, data);
}

/* ---- the i8103d low-ring borrow (section 8) ---------------------------------------- */
int ci810_idle_lock(struct ci810_device *d, uint32_t budget_us)
{
    if (!d) return -EINVAL;
    if (d->idle_locked || ciuki_i810_busy(d)) return -EBUSY;
    if (d->lost) return -EIO;
    /* Reserve before the contended wait yields; close/destroy must retain
     * the SAREA while a kernel waiter still references its lock. */
    d->idle_locked = true;
    struct drm_lock_data *lock = &d->master.lock;
    if (!lock->hw_lock) { d->idle_locked = true; return 0; }   /* no SAREA: no client can hold the ring */
    struct ci810_device *previous = ciuki_i810_enter(d);
    drm_legacy_idlelock_take(lock);
    uint64_t start = d->p.now_us(d->p.ctx);
    for (uint32_t steps = 0; !lock->idle_has_lock; steps++) {
        /* A holder's unlock transfers the lock to the kernel waiter
         * (drm_legacy_lock_free with kernel_waiters). */
        if (!lock->hw_lock || d->p.now_us(d->p.ctx) - start >= budget_us || steps > budget_us / 1000u + 16u) {
            drm_legacy_idlelock_release(lock);
            ciuki_i810_leave(previous);
            d->idle_locked = false;
            return -EBUSY;
        }
        ciuki_i810_leave(previous);
        if (d->p.sleep_us) d->p.sleep_us(d->p.ctx, 1000); else d->p.delay_us(d->p.ctx, 1000);
        previous = ciuki_i810_enter(d);
        if (!lock->idle_has_lock && ciuki_i810_lock_take(lock, DRM_KERNEL_CONTEXT)) lock->idle_has_lock = 1;
    }
    d->idle_locked = true;
    int e = 0;
    if (priv(d) && !d->lost) {
        d->busy = true;
        d->lockup = false;
        (void)driver.dma_quiescent(&d->dev);
        if (d->lockup) { d->lost = true; d->stats.lockups++; d->lockup = false; e = -EIO; }
        d->busy = false;
    } else if (d->lost) {
        e = -EIO;
    }
    if (e) { drm_legacy_idlelock_release(lock); d->idle_locked = false; }
    ciuki_i810_leave(previous);
    return e;
}
void ci810_idle_unlock(struct ci810_device *d)
{
    if (!d || !d->idle_locked) return;
    struct drm_lock_data *lock = &d->master.lock;
    struct ci810_device *previous = ciuki_i810_enter(d);
    /* The borrow programmed the engine's 3D state on its own ring: the
     * next client must upload its whole context. Mesa 7.11.2 i810context.c
     * i810GetLock 526-533 re-emits CTX/BUFFERS/TEX when ctxOwner is not its
     * own context (CiukiOS glue, design section 8). */
    if (lock->hw_lock && priv(d) && priv(d)->sarea_priv) priv(d)->sarea_priv->ctxOwner = DRM_KERNEL_CONTEXT;
    if (lock->hw_lock) drm_legacy_idlelock_release(lock);
    else { lock->kernel_waiters = 0; lock->idle_has_lock = 0; }   /* the SAREA went at lastclose */
    d->idle_locked = false;
    ciuki_i810_leave(previous);
}
