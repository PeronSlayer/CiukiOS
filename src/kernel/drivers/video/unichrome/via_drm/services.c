/* SPDX-License-Identifier: MIT
 * fx-viadrm: Linux v6.1.100 kernel and DRM-core services for the whole VIA
 * module (include/ciuki_via_linux.h), over the owner platform of
 * uc_via_drm.h. Only services: every register sequence is upstream's.
 * Contract: docs/design/via-drm-complete.md. */
#include "via_drm_internal.h"

struct uc_via_device *ciuki_via_current;
#define CUR ciuki_via_current
#define P (&CUR->p)

void ciuki_via_enter(struct uc_via_device *d) { d->prev_current = CUR; CUR = d; }
void ciuki_via_leave(struct uc_via_device *d) { CUR = d->prev_current; d->prev_current = NULL; }

/* ---- memory ------------------------------------------------------------- */
void *ciuki_via_alloc(size_t n)
{
    if (!CUR || n == SIZE_MAX) return NULL;
    return P->alloc(P->ctx, n ? n : 1);
}
void ciuki_via_free(void *p) { if (p && CUR) P->free(P->ctx, p); }
unsigned long __get_free_page(unsigned int gfp)
{
    (void)gfp;
    return CUR && P->page_alloc ? (unsigned long)P->page_alloc(P->ctx) : 0;
}
void free_page(unsigned long addr) { if (addr && CUR && P->page_free) P->page_free(P->ctx, (void *)addr); }

/* ---- logging (bounded per device) --------------------------------------- */
void ciuki_via_log(int error, const char *function, const char *fmt, ...)
{
    if (!CUR || !P->log) return;
    if (CUR->log_lines >= UC_VIA_LOG_LINES) { CUR->stats.log_dropped++; return; }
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
    }
    for (const char *s = text; *s && *s != '\n' && n < sizeof(line) - 1; s++) line[n++] = *s;
    line[n] = 0;
    P->log(P->ctx, line);
}

/* ---- MMIO ---------------------------------------------------------------- */
/* After the running request's budget is spent the device is lost, and the
 * two status registers the upstream busy loops poll answer with the value
 * that ends each loop with a failure at once: VIA_REG_STATUS (0x400) 0 ->
 * via_wait_idle returns 0 (not idle), 0x41c bit 31 -> via_hook_segment and
 * via_cmdbuf_start stop waiting for a pause. Other registers stay live (the
 * interrupt handler, acknowledgements). */
static bool mmio_reg(const volatile void *a, uint32_t *reg)
{
    if (!CUR || !P->mmio) return false;
    uintptr_t at = (uintptr_t)a, base = (uintptr_t)P->mmio;
    if (at < base || at - base >= P->mmio_bytes) return false;
    *reg = (uint32_t)(at - base);
    return true;
}
static void budget_check(void)
{
    struct uc_via_request *r = &CUR->req;
    if (!r->active || r->expired) return;
    if ((++r->reads & 1023u) == 0 && P->now_us(P->ctx) - r->start_us >= r->budget_us) {
        r->expired = true;
        CUR->stats.waits_expired++;
    }
}
u32 ciuki_via_readl(const volatile void *a)
{
    uint32_t reg;
    if (!mmio_reg(a, &reg)) { ciuki_via_log(1, __func__, "read outside MMIO"); return 0; }
    budget_check();
    if (CUR->req.active && CUR->req.expired) {
        if (reg == 0x400) return 0;
        if (reg == 0x41c) return 0x80000000u;
    }
    return P->read32(P->ctx, reg);
}
void ciuki_via_writel(u32 v, volatile void *a)
{
    uint32_t reg;
    if (!mmio_reg(a, &reg)) { ciuki_via_log(1, __func__, "write outside MMIO"); return; }
    P->write32(P->ctx, reg, v);
}
u8 ciuki_via_readb(const volatile void *a)
{
    uint32_t reg;
    if (!mmio_reg(a, &reg)) return 0;
    return P->read8(P->ctx, reg);
}
void ciuki_via_writeb(u8 v, volatile void *a)
{
    uint32_t reg;
    if (mmio_reg(a, &reg)) P->write8(P->ctx, reg, v);
}

/* ---- time, sleeping, budget ------------------------------------------------ */
#define US_PER_JIFFY (1000000u / HZ)
unsigned long ciuki_via_jiffies(void) { return CUR ? (unsigned long)(P->now_us(P->ctx) / US_PER_JIFFY) : 0; }
ktime_t ktime_get(void) { return CUR ? (ktime_t)P->now_us(P->ctx) * 1000 : 0; }
void ktime_get_ts64(struct timespec64 *ts)
{
    ktime_t ns = ktime_get();
    ts->tv_sec = ns / NSEC_PER_SEC;
    ts->tv_nsec = (long)(ns % NSEC_PER_SEC);
}
void ciuki_via_request_begin(struct uc_via_device *d, struct uc_via_file *f, uint64_t budget_us)
{
    d->req = (struct uc_via_request){ .start_us = d->p.now_us(d->p.ctx), .budget_us = budget_us,
        .max_steps = (uint32_t)(budget_us / 1000u) * 2u + 16u, .file = f, .active = true };
}
void ciuki_via_request_end(struct uc_via_device *d) { d->req.active = false; }
int ciuki_via_signal_pending(void)
{
    if (!CUR || !CUR->req.active) return 0;
    if (P->caller_ending && P->caller_ending(P->ctx)) return 1;
    return CUR->req.expired;
}
/* One sleep of a wait: charged to the request (time and a frozen-clock step
 * cap), then the polled interrupt handler, expired timers and work run, as
 * an interrupt, softirq and worker would have meanwhile. */
static void charge(uint32_t us)
{
    struct uc_via_device *d = CUR;
    if (!d) return;
    struct uc_via_request *r = &d->req;
    if (r->active) {
        if (r->expired) return;
        if (++r->steps > r->max_steps || P->now_us(P->ctx) - r->start_us >= r->budget_us) {
            r->expired = true;
            d->stats.waits_expired++;
            return;
        }
    }
    if (P->sleep_us) P->sleep_us(P->ctx, us);
    r->slept_us += us;
    d->stats.sleeps_us += us;
    ciuki_via_run_deferred(d, true);
}
long schedule_timeout(long t) { charge((uint32_t)(t > 0 ? t : 1) * US_PER_JIFFY); return 0; }
void msleep(unsigned int ms) { charge(ms * 1000u); }
void udelay(unsigned long us) { if (CUR && P->sleep_us) P->sleep_us(P->ctx, (uint32_t)us); }
void ciuki_via_wake_up(wait_queue_head_t *q) { q->wakeups++; }

unsigned long ciuki_via_irq_save(void) { return CUR && P->irq_save ? P->irq_save(P->ctx) : 0; }
void ciuki_via_irq_restore(unsigned long f) { if (CUR && P->irq_restore) P->irq_restore(P->ctx, f); }

/* ---- timers and work -------------------------------------------------------- */
/* Timers and work items live in zeroed upstream records (kzalloc'd private,
 * vblank array). A record set up again while on the device's run list (a
 * second VIA_INIT_MAP re-runs via_init_dmablit) keeps its place in the list. */
void timer_setup(struct timer_list *t, void (*fn)(struct timer_list *), unsigned int flags)
{
    (void)flags;
    t->function = fn; t->expires = 0; t->pending = false;
    if (!t->linked) t->ciuki_next = NULL;
}
static void timer_link(struct timer_list *t)
{
    if (t->linked || !CUR) return;
    t->linked = true; t->ciuki_next = CUR->timers; CUR->timers = t;
}
int mod_timer(struct timer_list *t, unsigned long expires)
{
    int was = t->pending;
    t->expires = expires; t->pending = true;
    timer_link(t);
    return was;
}
int del_timer(struct timer_list *t) { int was = t->pending; t->pending = false; return was; }
void ciuki_via_init_work(struct work_struct *w, void (*fn)(struct work_struct *))
{
    w->func = fn; w->pending = false;
    if (!w->linked) w->ciuki_next = NULL;
}
bool schedule_work(struct work_struct *w)
{
    if (w->pending) return false;
    w->pending = true;
    if (!w->linked && CUR) { w->linked = true; w->ciuki_next = CUR->works; CUR->works = w; }
    return true;
}
/* Polled handler (when no line is attached and the IRQ is installed), then
 * expired timers (softirq) and pending work (worker), in process context. */
void ciuki_via_run_deferred(struct uc_via_device *d, bool timers_and_work)
{
    if (d->dev.irq_enabled && !d->irq_line) { d->stats.polls++; (void)ciuki_via_irq_entry(d); }
    if (!timers_and_work) return;
    unsigned long now = ciuki_via_jiffies();
    for (struct timer_list *t = d->timers; t; t = t->ciuki_next)
        if (t->pending && time_after_eq(now, t->expires)) { t->pending = false; t->function(t); }
    for (struct work_struct *w = d->works; w; w = w->ciuki_next)
        if (w->pending) { w->pending = false; w->func(w); }
}

/* ---- user pages and DMA ------------------------------------------------------ */
static struct uc_via_staging *staging_of(const void *page)
{
    for (struct uc_via_staging *s = CUR ? CUR->staging : NULL; s; s = s->next)
        if ((const uint8_t *)page >= s->base && (const uint8_t *)page < s->base + (size_t)s->pages * PAGE_SIZE)
            return s;
    return NULL;
}
int pin_user_pages_fast(unsigned long start, int nr, unsigned int flags, struct page **pages)
{
    (void)flags;
    if (!CUR || nr < 0) return -EFAULT;
    unsigned long first = start & PAGE_MASK;
    for (int i = 0; i < nr; i++) {
        void *page = (void *)(first + (unsigned long)i * PAGE_SIZE);
        if (!P->virt_to_bus(P->ctx, page) || (P->pin && P->pin(P->ctx, page))) return i;
        struct uc_via_staging *s = staging_of(page);
        if (s) s->refs++;
        CUR->stats.pinned_pages++;
        pages[i] = (struct page *)page;
    }
    return nr;
}
void unpin_user_pages_dirty_lock(struct page **pages, unsigned long n, bool dirty)
{
    (void)dirty;   /* the CPU reads staging only after completion; caches are snooped */
    for (unsigned long i = 0; i < n && CUR; i++) {
        /* via_free_sg_info unpins all num_pages entries even after a partial
         * pin (dr_via_pages_locked with ret < num_pages); the entries never
         * pinned are still NULL from vzalloc and are skipped here. */
        if (!pages[i]) continue;
        if (P->unpin) P->unpin(P->ctx, pages[i]);
        CUR->stats.pinned_pages--;
        struct uc_via_staging *s = staging_of(pages[i]);
        if (s) ciuki_via_staging_put(CUR, s);
    }
}
dma_addr_t dma_map_page(struct device *dev, struct page *page, size_t offset, size_t size, enum dma_data_direction dir)
{
    (void)dev; (void)size; (void)dir;
    return CUR ? P->virt_to_bus(P->ctx, page) + (dma_addr_t)offset : 0;
}
void dma_unmap_page(struct device *dev, dma_addr_t a, size_t size, enum dma_data_direction dir)
{ (void)dev; (void)a; (void)size; (void)dir; }
dma_addr_t dma_map_single(struct device *dev, void *ptr, size_t size, enum dma_data_direction dir)
{
    (void)dev; (void)size; (void)dir;
    return CUR ? P->virt_to_bus(P->ctx, ptr) : 0;
}
void dma_unmap_single(struct device *dev, dma_addr_t a, size_t size, enum dma_data_direction dir)
{ (void)dev; (void)a; (void)size; (void)dir; }
struct uc_via_staging *ciuki_via_staging_alloc(struct uc_via_device *d, uint32_t bytes)
{
    uint32_t pages = (bytes + 4095u) / 4096u;
    struct uc_via_staging *s = d->p.alloc(d->p.ctx, sizeof(*s));
    if (!s) return NULL;
    /* Contiguous kernel virtual run of whole pages, page aligned (the
     * descriptor builder walks it by address; each page is mapped alone). */
    s->raw = d->p.alloc(d->p.ctx, (size_t)pages * 4096u + 4096u);
    if (!s->raw) { d->p.free(d->p.ctx, s); return NULL; }
    s->base = (uint8_t *)(((uintptr_t)s->raw + 4095u) & ~(uintptr_t)4095u);
    s->pages = pages; s->refs = 1;
    s->next = d->staging; d->staging = s;
    d->stats.staging_buffers++;
    return s;
}
void ciuki_via_staging_put(struct uc_via_device *d, struct uc_via_staging *s)
{
    if (--s->refs > 0) return;
    for (struct uc_via_staging **p = &d->staging; *p; p = &(*p)->next)
        if (*p == s) { *p = s->next; break; }
    d->p.free(d->p.ctx, s->raw);
    d->p.free(d->p.ctx, s);
    d->stats.staging_buffers--;
}

/* ---- PCI, capabilities, registration ------------------------------------------- */
void pci_set_master(struct pci_dev *pdev) { (void)pdev; if (CUR && P->set_master) (void)P->set_master(P->ctx); }
bool capable(int cap)
{
    return cap == CAP_SYS_ADMIN && CUR && CUR->req.active && CUR->req.file && CUR->req.file->f.is_master;
}
static const struct drm_driver *registered;
int drm_legacy_pci_init(const struct drm_driver *driver, struct pci_driver *pdriver)
{ (void)pdriver; registered = driver; return 0; }
void drm_legacy_pci_exit(const struct drm_driver *driver, struct pci_driver *pdriver)
{ (void)pdriver; if (registered == driver) registered = NULL; }
/* File operations: the CiukiOS transport replaces the character device. */
int drm_open(struct inode *i, struct file *f) { (void)i; (void)f; return -ENODEV; }
int drm_release(struct inode *i, struct file *f) { (void)i; (void)f; return -ENODEV; }
long drm_ioctl(struct file *f, unsigned int c, unsigned long a) { (void)f; (void)c; (void)a; return -ENODEV; }
int drm_legacy_mmap(struct file *f, struct vm_area_struct *v) { (void)f; (void)v; return -ENODEV; }
__poll_t drm_poll(struct file *f, struct poll_table_struct *w) { (void)f; (void)w; return 0; }
long drm_compat_ioctl(struct file *f, unsigned int c, unsigned long a) { (void)f; (void)c; (void)a; return -ENODEV; }
long long noop_llseek(struct file *f, long long o, int w) { (void)f; (void)w; return o; }
void drm_legacy_idlelock_take(struct drm_lock_data *l) { l->idle_has_lock = 1; }
void drm_legacy_idlelock_release(struct drm_lock_data *l) { l->idle_has_lock = 0; }

/* ---- idr (lib/idr.c semantics: lowest free id >= base) --------------------------- */
struct ciuki_idr_entry { struct ciuki_idr_entry *next; unsigned long id; void *ptr; };
void idr_init_base(struct idr *idr, int base) { idr->first = NULL; idr->base = base > 0 ? (unsigned)base : 0u; }
int idr_alloc(struct idr *idr, void *ptr, int start, int end, unsigned int gfp)
{
    (void)gfp;
    unsigned long id = (unsigned long)(start > (int)idr->base ? start : (int)idr->base);
    unsigned long limit = end > 0 ? (unsigned long)end : 0x80000000ul;
    struct ciuki_idr_entry **p = &idr->first;
    while (*p && (*p)->id <= id) { if ((*p)->id == id) id++; p = &(*p)->next; }
    if (id >= limit) return -ENOSPC;
    struct ciuki_idr_entry *e = ciuki_via_alloc(sizeof(*e));
    if (!e) return -ENOMEM;
    e->id = id; e->ptr = ptr; e->next = *p; *p = e;
    return (int)id;
}
void *idr_find(const struct idr *idr, unsigned long id)
{
    for (struct ciuki_idr_entry *e = idr->first; e; e = e->next) if (e->id == id) return e->ptr;
    return NULL;
}
void *idr_remove(struct idr *idr, unsigned long id)
{
    for (struct ciuki_idr_entry **p = &idr->first; *p; p = &(*p)->next)
        if ((*p)->id == id) {
            struct ciuki_idr_entry *e = *p; void *ptr = e->ptr;
            *p = e->next; ciuki_via_free(e);
            return ptr;
        }
    return NULL;
}
void idr_destroy(struct idr *idr)
{
    while (idr->first) { struct ciuki_idr_entry *e = idr->first; idr->first = e->next; ciuki_via_free(e); }
}

/* ---- drm_mm best fit (drm_mm_insert_node = DRM_MM_INSERT_BEST, no colour) ----------- */
void drm_mm_init(struct drm_mm *mm, u64 start, u64 size) { mm->start = start; mm->size = size; mm->first = NULL; }
int drm_mm_insert_node(struct drm_mm *mm, struct drm_mm_node *node, u64 size)
{
    if (!size) return -EINVAL;
    u64 at = mm->start, best_size = UINT64_MAX, best_at = 0;
    struct drm_mm_node **p = &mm->first, **best = NULL;
    for (;;) {
        u64 end = *p ? (*p)->start : mm->start + mm->size, hole = end - at;
        if (hole >= size && hole < best_size) { best = p; best_at = at; best_size = hole; }
        if (!*p) break;
        at = (*p)->start + (*p)->size; p = &(*p)->ciuki_next;
    }
    if (!best) return -ENOSPC;
    node->start = best_at; node->size = size; node->mm = mm; node->allocated = true;
    node->ciuki_next = *best; *best = node;
    return 0;
}
void drm_mm_remove_node(struct drm_mm_node *node)
{
    if (!node->allocated) return;
    for (struct drm_mm_node **p = &node->mm->first; *p; p = &(*p)->ciuki_next)
        if (*p == node) { *p = node->ciuki_next; break; }
    node->allocated = false;
}
/* drm_mm.c drm_mm_takedown: a manager that still has nodes is reported, its
 * nodes are left to their owners (Linux WARNs and leaks likewise). */
void drm_mm_takedown(struct drm_mm *mm)
{
    if (mm->first) ciuki_via_log(1, __func__, "Memory manager not clean during takedown.");
}

/* ---- legacy maps (drm_bufs.c drm_legacy_getsarea/findmap, drm_memory.c) ------------ */
struct drm_local_map *drm_legacy_getsarea(struct drm_device *dev)
{
    struct drm_map_list *e;
    list_for_each_entry(e, &dev->maplist, head)
        if (e->map && e->map->type == _DRM_SHM && (e->map->flags & _DRM_CONTAINS_LOCK)) return e->map;
    return NULL;
}
struct drm_local_map *drm_legacy_findmap(struct drm_device *dev, unsigned int token)
{
    struct drm_map_list *e;
    list_for_each_entry(e, &dev->maplist, head)
        if (e->user_token == token) return e->map;
    return NULL;
}
void drm_legacy_ioremap(struct drm_local_map *map, struct drm_device *dev)
{
    (void)dev;
    map->handle = CUR && P->ioremap && map->size <= 0xffffffffu ? P->ioremap(P->ctx, map->offset, (uint32_t)map->size) : NULL;
}
void drm_legacy_ioremapfree(struct drm_local_map *map, struct drm_device *dev)
{
    (void)dev;
    /* Ordinary failed teardown retains its mapping. The explicit recovery
     * STOP may unmap this CPU alias exactly as Linux does: it retains the
     * independent AGP allocation/binding that the device can still fetch. */
    if (CUR && (CUR->req.expired || CUR->lost) && !CUR->recovering) return;
    if (map->handle && CUR && P->iounmap) P->iounmap(P->ctx, map->handle, (uint32_t)map->size);
    map->handle = NULL;
}

/* ---- drm_vblank.c (v6.1.100) legacy subset ------------------------------------------ */
/* drm_vblank_offdelay (drm_vblank.c:162): 5000 ms. */
#define VBLANK_OFFDELAY_MS 5000
static void store_vblank(struct drm_device *dev, unsigned int pipe, u32 diff, ktime_t t, u32 last)
{
    struct drm_vblank_crtc *v = &dev->vblank[pipe];
    v->last = last; v->count += diff; v->time = t;
}
/* drm_update_vblank_count (drm_vblank.c:278): VIA has no max_vblank_count and
 * no timestamp query, so diff = in_vblank_irq ? 1 : 0. */
static void update_vblank_count(struct drm_device *dev, unsigned int pipe, bool in_irq)
{
    u32 cur = dev->driver->get_vblank_counter ? dev->driver->get_vblank_counter(dev, pipe) : 0;
    store_vblank(dev, pipe, in_irq ? 1u : 0u, ktime_get(), cur);
}
static void disable_and_save(struct drm_device *dev, unsigned int pipe)
{
    struct drm_vblank_crtc *v = &dev->vblank[pipe];
    if (!v->enabled) return;                         /* drm_vblank.c:449 */
    update_vblank_count(dev, pipe, false);
    if (dev->driver->disable_vblank) dev->driver->disable_vblank(dev, pipe);
    v->enabled = false;
}
static void vblank_disable_fn(struct timer_list *t)    /* drm_vblank.c:485 */
{
    struct drm_vblank_crtc *v = from_timer(v, t, disable_timer);
    if (atomic_read(&v->refcount) == 0 && v->enabled) disable_and_save(v->dev, v->pipe);
}
int drm_vblank_init(struct drm_device *dev, unsigned int num)   /* drm_vblank.c:523 */
{
    dev->vblank = ciuki_via_alloc(sizeof(*dev->vblank) * (num ? num : 1));
    if (!dev->vblank) return -ENOMEM;
    dev->num_crtcs = num;
    for (unsigned i = 0; i < num; i++) {
        struct drm_vblank_crtc *v = &dev->vblank[i];
        v->dev = dev; v->pipe = i;
        init_waitqueue_head(&v->queue);
        timer_setup(&v->disable_timer, vblank_disable_fn, 0);
    }
    return 0;
}
void ciuki_via_vblank_cleanup(struct drm_device *dev)
{
    for (unsigned i = 0; dev->vblank && i < dev->num_crtcs; i++) (void)del_timer(&dev->vblank[i].disable_timer);
    /* Unlink the disable timers from the device list before freeing them. */
    if (CUR) for (struct timer_list **p = &CUR->timers; *p;) {
        bool mine = false;
        for (unsigned i = 0; dev->vblank && i < dev->num_crtcs; i++) if (*p == &dev->vblank[i].disable_timer) mine = true;
        if (mine) { (*p)->linked = false; *p = (*p)->ciuki_next; } else p = &(*p)->ciuki_next;
    }
    ciuki_via_free(dev->vblank); dev->vblank = NULL; dev->num_crtcs = 0;
}
u64 ciuki_via_vblank_count(struct drm_device *dev, unsigned int pipe) { return dev->vblank[pipe].count; }
static int vblank_enable(struct drm_device *dev, unsigned int pipe)  /* drm_vblank.c:1122 */
{
    struct drm_vblank_crtc *v = &dev->vblank[pipe];
    int ret = 0;
    if (!v->enabled) {
        ret = dev->driver->enable_vblank ? dev->driver->enable_vblank(dev, pipe) : -EINVAL;
        if (ret) atomic_dec(&v->refcount);
        else { update_vblank_count(dev, pipe, false); v->enabled = true; }
    }
    return ret;
}
int ciuki_via_vblank_get(struct drm_device *dev, unsigned int pipe)  /* drm_vblank.c:1160 */
{
    if (!dev->vblank || pipe >= dev->num_crtcs) return -EINVAL;
    struct drm_vblank_crtc *v = &dev->vblank[pipe];
    unsigned long f = ciuki_via_irq_save();
    int ret = 0;
    if (atomic_add_return(1, &v->refcount) == 1) ret = vblank_enable(dev, pipe);
    else if (!v->enabled) { atomic_dec(&v->refcount); ret = -EINVAL; }
    ciuki_via_irq_restore(f);
    return ret;
}
void ciuki_via_vblank_put(struct drm_device *dev, unsigned int pipe)  /* drm_vblank.c:1203 */
{
    if (!dev->vblank || pipe >= dev->num_crtcs) return;
    struct drm_vblank_crtc *v = &dev->vblank[pipe];
    if (atomic_read(&v->refcount) == 0) return;
    if (atomic_dec_and_test(&v->refcount) && !dev->vblank_disable_immediate)
        (void)mod_timer(&v->disable_timer, ciuki_via_jiffies() + (VBLANK_OFFDELAY_MS * HZ) / 1000);
}
bool drm_handle_vblank(struct drm_device *dev, unsigned int pipe)  /* drm_vblank.c:1933 */
{
    if (!dev->vblank || pipe >= dev->num_crtcs) return false;
    struct drm_vblank_crtc *v = &dev->vblank[pipe];
    if (!v->enabled) return false;
    update_vblank_count(dev, pipe, true);
    wake_up(&v->queue);
    if (CUR) CUR->stats.vblanks++;
    return true;
}
static bool vblank_passed(u64 seq, u64 ref) { return (seq - ref) <= (1u << 23); }
static u64 widen_32_to_64(u32 narrow, u64 near) { return near + (s32)(narrow - (u32)near); }  /* :1718 */
static void wait_vblank_reply(struct drm_device *dev, unsigned int pipe, struct drm_wait_vblank_reply *reply)
{
    struct timespec64 ts;
    reply->sequence = (unsigned int)dev->vblank[pipe].count;    /* drm_vblank_count_and_time */
    ktime_t t = dev->vblank[pipe].time;
    ts.tv_sec = t / NSEC_PER_SEC; ts.tv_nsec = (long)(t % NSEC_PER_SEC);
    reply->tval_sec = (long)(u32)ts.tv_sec;
    reply->tval_usec = ts.tv_nsec / 1000;
}
/* drm_wait_vblank_ioctl (drm_vblank.c:1749) for a DRIVER_LEGACY device.
 * _DRM_VBLANK_EVENT needs a DRM event file, which the CiukiOS transport has
 * not: refused with -EINVAL (documented). The wait polls in VIA_WAIT_ON's
 * steps; its 3000 ms timeout is upstream's. */
int ciuki_via_wait_vblank_ioctl(struct drm_device *dev, union drm_wait_vblank *vbl)
{
    if (!dev->irq_enabled) return -EOPNOTSUPP;
    if (vbl->request.type & _DRM_VBLANK_SIGNAL) return -EINVAL;
    if (vbl->request.type & ~(_DRM_VBLANK_TYPES_MASK | _DRM_VBLANK_FLAGS_MASK | _DRM_VBLANK_HIGH_CRTC_MASK))
        return -EINVAL;
    unsigned flags = vbl->request.type & _DRM_VBLANK_FLAGS_MASK;
    unsigned high = vbl->request.type & _DRM_VBLANK_HIGH_CRTC_MASK;
    unsigned pipe = high ? high >> _DRM_VBLANK_HIGH_CRTC_SHIFT : (flags & _DRM_VBLANK_SECONDARY ? 1u : 0u);
    if (pipe >= dev->num_crtcs || (flags & _DRM_VBLANK_EVENT)) return -EINVAL;
    struct uc_via_device *d=dev->ciuki;
    ciuki_via_enter(d);
    int ret = ciuki_via_vblank_get(dev, pipe);
    if (ret) { ciuki_via_leave(d);return ret; }
    unsigned long irq=ciuki_via_irq_save();
    u64 seq = ciuki_via_vblank_count(dev, pipe), req;
    ciuki_via_irq_restore(irq);
    switch (vbl->request.type & _DRM_VBLANK_TYPES_MASK) {
    case _DRM_VBLANK_RELATIVE:
        req = seq + vbl->request.sequence;
        vbl->request.sequence = (unsigned int)req;
        vbl->request.type &= ~_DRM_VBLANK_RELATIVE;
        break;
    case _DRM_VBLANK_ABSOLUTE:
        req = widen_32_to_64(vbl->request.sequence, seq);
        break;
    default:
        ciuki_via_vblank_put(dev, pipe);ciuki_via_leave(d);return -EINVAL;
    }
    if ((flags & _DRM_VBLANK_NEXTONMISS) && vblank_passed(seq, req)) {
        req = seq + 1;
        vbl->request.type &= ~_DRM_VBLANK_NEXTONMISS;
        vbl->request.sequence = (unsigned int)req;
    }
    uint64_t start=d->p.now_us(d->p.ctx);
    unsigned steps=0;
    if (req != seq) for (;;) {
        irq=ciuki_via_irq_save();
        bool passed=vblank_passed(ciuki_via_vblank_count(dev,pipe),req) || !dev->vblank[pipe].enabled;
        ciuki_via_irq_restore(irq);
        if(passed || !dev->irq_enabled) break;
        if(d->p.now_us(d->p.ctx)-start>=3000000u || ++steps>3000000u/US_PER_JIFFY+1u) {
            d->stats.waits_expired++;ret=-EBUSY;break;
        }
        if(d->p.caller_ending && d->p.caller_ending(d->p.ctx)) { ret=-EINTR;break; }
        /* A task may submit or draw while this thread sleeps. Keep no
         * request state or module-current frame across the scheduler. */
        ciuki_via_leave(d);
        d->p.sleep_us(d->p.ctx,US_PER_JIFFY);
        d->stats.sleeps_us+=US_PER_JIFFY;
        uc_via_poll(d);
        ciuki_via_enter(d);
    }
    irq=ciuki_via_irq_save();
    if(ret!=-EINTR) wait_vblank_reply(dev,pipe,&vbl->reply);
    ciuki_via_irq_restore(irq);
    ciuki_via_vblank_put(dev,pipe);ciuki_via_leave(d);return ret;
}

/* ---- drm_irq.c (v6.1.100) legacy install/uninstall -------------------------------- */
int ciuki_via_irq_install(struct drm_device *dev, int irq)   /* drm_irq.c:69 */
{
    struct uc_via_device *d = dev->ciuki;
    if (irq <= 0) return -EINVAL;
    if (dev->irq_enabled) return -EBUSY;
    dev->irq_enabled = true;
    if (dev->driver->irq_preinstall) dev->driver->irq_preinstall(dev);
    /* request_irq: a qualified shared PCI line, or the polled mode. */
    int ret = d->p.request_irq ? d->p.request_irq(d->p.ctx, d, irq) : -ENODEV;
    d->irq_line = ret == 0;
    if (ret < 0 && ret != -ENODEV) { dev->irq_enabled = false; return ret; }
    ret = dev->driver->irq_postinstall ? dev->driver->irq_postinstall(dev) : 0;
    if (ret < 0) {
        dev->irq_enabled = false;
        if (d->irq_line && d->p.free_irq) d->p.free_irq(d->p.ctx, irq);
        d->irq_line = false;
    } else dev->irq = irq;
    return ret;
}
int drm_legacy_irq_uninstall(struct drm_device *dev)        /* drm_irq.c:115 */
{
    struct uc_via_device *d = dev->ciuki;
    bool enabled = dev->irq_enabled;
    dev->irq_enabled = false;
    unsigned long f = ciuki_via_irq_save();
    for (unsigned i = 0; dev->vblank && i < dev->num_crtcs; i++) {
        struct drm_vblank_crtc *v = &dev->vblank[i];
        if (!v->enabled) continue;
        disable_and_save(dev, i);
        wake_up(&v->queue);
    }
    ciuki_via_irq_restore(f);
    if (!enabled) return -EINVAL;
    if (dev->driver->irq_uninstall) dev->driver->irq_uninstall(dev);
    if (d->irq_line && d->p.free_irq) d->p.free_irq(d->p.ctx, dev->irq);
    d->irq_line = false;
    return 0;
}
