/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: the i810 DRM module's owner platform
 * (docs/design/i810-drm-complete.md section 8). Glue only: the module is
 * Linux v6.1.100 drivers/gpu/drm/i810 whole (i810_drm/). */
#include "drm_owner.h"
#include <stdarg.h>
#ifdef I810_DRM_OWNER_HOST
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Host tests: the allocator, clock and log of the fixture. */
void *i810_drm_host_alloc(size_t);
void i810_drm_host_free(void *, size_t);
void *i810_drm_host_page(uint32_t *bus);
void i810_drm_host_page_free(void *, uint32_t bus);
uint64_t i810_drm_host_now(void);
void i810_drm_host_delay(uint32_t us);
void i810_drm_host_log(const char *);
#define vformat_impl vsnprintf
#else
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/ledger.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>
#include <ciuki/kheap_limits.h>
#define vformat_impl kvsnprintf
#endif

struct i810_drm_owner {
    struct i810_drm_owner_desc desc;
    struct ci810_platform platform;
    struct ci810_device *device;
    struct i810_drm_screen screen;
    bool published, exclusive;
    struct i810_drm_orphan *orphans;
    bool reaping;                       /* round 11: i810_drm_owner_reap is single-entry */
#ifndef I810_DRM_OWNER_HOST
    struct mm_pin status_pin;
#endif
    uint32_t generation;
};
static struct i810_drm_owner *live;
static void p_screen_changed(void *ctx) { i810_drm_owner_withdraw(ctx); }
static uint32_t generations;

/* ---- memory --------------------------------------------------------------------- */
/* A 16-byte header keeps the size: the module frees without one. */
struct block { uint32_t bytes, magic, pad[2]; };
#define BLOCK_MAGIC 0x49383130u          /* "I810" */
static void *p_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > (16u << 20) - sizeof(struct block)) return NULL;
    size_t total = bytes + sizeof(struct block);
#ifdef I810_DRM_OWNER_HOST
    struct block *b = i810_drm_host_alloc(total);
#else
    struct block *b = total <= KHEAP_MAX_REQUEST ? kmalloc(total) : kpages_alloc_owner(total, MM_KERNEL);
#endif
    if (!b) return NULL;
    memset(b, 0, total);
    b->bytes = (uint32_t)total; b->magic = BLOCK_MAGIC;
    return b + 1;
}
static void p_free(void *ctx, void *p)
{
    (void)ctx;
    if (!p) return;
    struct block *b = (struct block *)p - 1;
    if (b->magic != BLOCK_MAGIC) return;               /* not ours: retained */
    b->magic = 0;
#ifdef I810_DRM_OWNER_HOST
    i810_drm_host_free(b, b->bytes);
#else
    if (b->bytes <= KHEAP_MAX_REQUEST) kfree(b);
    else kpages_free_owner(b, b->bytes, MM_KERNEL);
#endif
}
/* dma_alloc_coherent of the hardware status page (i810_dma.c
 * i810_dma_initialize 380-386): pinned for the device's DMA writes. */
static void *p_page(void *ctx, uint32_t *bus)
{
    struct i810_drm_owner *o = ctx;
#ifdef I810_DRM_OWNER_HOST
    (void)o;
    return i810_drm_host_page(bus);
#else
    if (!mm_pin || !mm_unpin || o->status_pin.pages) return NULL;
    void *page = kpages_alloc_owner(PAGE_SIZE, MM_DMA);
    if (!page) return NULL;
    uint32_t phys = V2P(page);
    o->status_pin = (struct mm_pin){ .generation = o->generation, .first_pfn = phys / PAGE_SIZE, .pages = 1,
                                     .address_mask = UINT32_MAX, .alignment = PAGE_SIZE,
                                     .direction = MM_PIN_BIDIRECTIONAL };
    if (mm_pin(&o->status_pin)) {
        memset(&o->status_pin, 0, sizeof(o->status_pin));
        kpages_free_owner(page, PAGE_SIZE, MM_DMA);
        return NULL;
    }
    *bus = phys;
    return page;
#endif
}
static void p_page_free(void *ctx, void *page, uint32_t bus)
{
    struct i810_drm_owner *o = ctx;
#ifdef I810_DRM_OWNER_HOST
    (void)o;
    i810_drm_host_page_free(page, bus);
#else
    if (!page || !o->status_pin.pages || bus != o->status_pin.first_pfn * PAGE_SIZE) return;
    /* The glue drains the ring before cleanup/lastclose; upstream's
     * i810_dma_cleanup neither drains nor restores HWS_PGA. An unproved
     * drain never reaches this callback. Refused unpin retains the page. */
    if (mm_unpin(&o->status_pin, o->status_pin.generation)) { klog("[i810-drm] status page unpin refused, retained"); return; }
    memset(&o->status_pin, 0, sizeof(o->status_pin));
    kpages_free_owner(page, PAGE_SIZE, MM_DMA);
#endif
}
/* drm_legacy_ioremap of a range of the lent aperture: the transaction's own
 * write-combined mapping (no second mapping of the same bus range). */
static void *p_ioremap(void *ctx, uint32_t bus, uint32_t bytes)
{
    struct i810_drm_owner *o = ctx;
    const struct i810_drm_owner_desc *d = &o->desc;
    if (!bytes || bus < d->aperture_bus || (uint64_t)bus + bytes > (uint64_t)d->aperture_bus + d->aperture_bytes ||
        d->access(d->ctx)) return NULL;
    return (void *)(d->aperture + (bus - d->aperture_bus));
}
static void p_iounmap(void *ctx, void *p, uint32_t bytes) { (void)ctx; (void)p; (void)bytes; }

/* ---- time, log -------------------------------------------------------------------- */
static uint64_t p_now(void *ctx)
{
    (void)ctx;
#ifdef I810_DRM_OWNER_HOST
    return i810_drm_host_now();
#else
    uint32_t rate = ktime_tsc_per_ms();
    if (!cpu_tsc_available() || !rate) return ktime_ticks() * 1000;
    uint64_t c = ktime_cycles();
    return c / rate * 1000 + c % rate * 1000 / rate;
#endif
}
static void p_delay(void *ctx, uint32_t us)
{
    (void)ctx;
#ifdef I810_DRM_OWNER_HOST
    i810_drm_host_delay(us);
#else
    (void)hw_delay_us(us, HW_DELAY_STEP_US, 0);
#endif
}
static void p_sleep(void *ctx, uint32_t us)
{
    (void)ctx;
#ifdef I810_DRM_OWNER_HOST
    i810_drm_host_delay(us);
#else
    task_sleep_ms(us < 1000 ? 1 : us / 1000);
#endif
}
static int p_master(void *ctx)
{
    struct i810_drm_owner *o = ctx;
    return o->desc.set_master ? o->desc.set_master(o->desc.ctx) : 0;
}
static int p_vformat(char *out, size_t bytes, const char *format, va_list ap) { return vformat_impl(out, bytes, format, ap); }
static void p_log(void *ctx, const char *line)
{
    (void)ctx;
#ifdef I810_DRM_OWNER_HOST
    i810_drm_host_log(line);
#else
    klog("[i810-drm] %s", line);
#endif
}

/* ---- AGP: the transaction's agpgart services, called with its ctx -------------- */
#define FORWARD(o) const struct ci810_agp_ops *a = (o)->desc.agp; int e = (o)->desc.access((o)->desc.ctx); if (e) return e
static int a_acquire(void *ctx) { struct i810_drm_owner *o = ctx; FORWARD(o); return a->acquire(o->desc.ctx); }
static int a_release(void *ctx) { struct i810_drm_owner *o = ctx; FORWARD(o); return a->release(o->desc.ctx); }
static int a_enable(void *ctx, uint32_t mode) { struct i810_drm_owner *o = ctx; FORWARD(o); return a->enable(o->desc.ctx, mode); }
static int a_info(void *ctx, int *major, int *minor, uint32_t *mode, uint32_t *max_pages, uint32_t *used_pages)
{ struct i810_drm_owner *o = ctx; FORWARD(o); return a->info(o->desc.ctx, major, minor, mode, max_pages, used_pages); }
static int a_alloc(void *ctx, uint32_t pages, uint32_t type, uint32_t *key, uint32_t *physical)
{ struct i810_drm_owner *o = ctx; FORWARD(o); return a->alloc(o->desc.ctx, pages, type, key, physical); }
#ifdef I810_DRM_OWNER_HOST
/* CPU aperture translations follow GTT writes in hardware. The mmap-based
 * model refreshes its aliases after a completed translation change. */
extern void i810_drm_host_aperture_changed(void) __attribute__((weak));
#endif
static int a_bind(void *ctx, uint32_t key, uint32_t page)
{
    struct i810_drm_owner *o = ctx; FORWARD(o);
    e = a->bind(o->desc.ctx, key, page);
#ifdef I810_DRM_OWNER_HOST
    if (!e && i810_drm_host_aperture_changed) i810_drm_host_aperture_changed();
#endif
    return e;
}
/* Unbind and free also run at lastclose (drm_legacy_agp_clear): the
 * bridge keeps its own checks; a lost transaction refuses them and the
 * handover end reclaims the whole aperture. */
static int a_unbind(void *ctx, uint32_t key)
{
    struct i810_drm_owner *o = ctx; FORWARD(o);
    e = a->unbind(o->desc.ctx, key);
#ifdef I810_DRM_OWNER_HOST
    if (!e && i810_drm_host_aperture_changed) i810_drm_host_aperture_changed();
#endif
    return e;
}
static int a_free(void *ctx, uint32_t key) { struct i810_drm_owner *o = ctx; FORWARD(o); return a->free(o->desc.ctx, key); }
#undef FORWARD
static const struct ci810_agp_ops agp_ops = { a_acquire, a_release, a_enable, a_info, a_alloc, a_bind, a_unbind, a_free };
static int p_access(void *ctx)
{
    struct i810_drm_owner *o = ctx;
    return o->desc.access(o->desc.ctx);
}

/* ---- owner ------------------------------------------------------------------------ */
int i810_drm_owner_create(const struct i810_drm_owner_desc *d, struct i810_drm_owner **out)
{
    if (!d || !out || !d->mmio || !d->aperture || !d->access || !d->agp || d->mmio_bytes < 0x80000u ||
        !d->aperture_bytes || (d->aperture_bytes & 0xfffffu) || (d->aperture_bus & (d->aperture_bytes - 1)))
        return -EINVAL;
    *out = NULL;
    if (live) return -EBUSY;
    int e = d->access(d->ctx);
    if (e) return e;
    struct i810_drm_owner *o = p_alloc(NULL, sizeof(*o));
    if (!o) return -ENOMEM;
    o->desc = *d;
    o->generation = ++generations ? generations : ++generations;
    o->platform = (struct ci810_platform){
        .ctx = o, .mmio = d->mmio, .mmio_bus = d->mmio_bus, .mmio_bytes = d->mmio_bytes,
        .aperture_bus = d->aperture_bus, .aperture_bytes = d->aperture_bytes,
        .alloc = p_alloc, .free = p_free, .page_alloc = p_page, .page_free = p_page_free,
        .ioremap = p_ioremap, .iounmap = p_iounmap, .agp_free = NULL, .now_us = p_now,
        .delay_us = p_delay, .sleep_us = p_sleep, .set_master = p_master, .vformat = p_vformat, .log = p_log,
        .agp = &agp_ops, .pci_bus = d->pci_bus, .pci_slot = d->pci_slot, .pci_function = d->pci_function,
        .access = p_access, .screen_changed = p_screen_changed};
    o->device = ci810_create(&o->platform, d->pci_device);
    if (!o->device) { p_free(NULL, o); return -ENODEV; }
    live = o;
    *out = o;
    return 0;
}
int i810_drm_owner_destroy(struct i810_drm_owner *o)
{
    if (!o || o != live) return -EINVAL;
    if (o->exclusive) return -EBUSY;
    int pending = i810_drm_owner_reap(o);
    if (pending) return pending;
    int e = ci810_destroy(o->device);                   /* -EBUSY while files are open */
    if (e) return e;
    live = NULL;
    p_free(NULL, o);
    return 0;
}
struct ci810_device *i810_drm_owner_device(struct i810_drm_owner *o) { return o == live && o ? o->device : NULL; }
int i810_drm_owner_access(struct i810_drm_owner *o)
{
    if (!o || o != live) return -ENODEV;
    return o->desc.access(o->desc.ctx);
}
struct i810_drm_owner *i810_drm_owner_live(void) { return live; }
int i810_drm_owner_close_file(struct i810_drm_owner *o, struct ci810_file *f)
{
    int e = -EBUSY;
    for (unsigned n = 0; n < 2000u && e == -EBUSY; n++) {
        e = ci810_close(f);
        if (e == -EBUSY) i810_drm_owner_sleep(o, 1000);
    }
    return e;
}
void i810_drm_owner_orphan(struct i810_drm_owner *o, struct i810_drm_orphan *p)
{ p->next = o->orphans; o->orphans = p; }
/* fx-intelops round 11 (review r4 finding 1): an orphan's close yields (the
 * QUIESCENT lock's bounded wait, the bounded file close), so the reap is
 * single-entry: a second reaper on another task (or a nested one) answers
 * -EBUSY instead of closing and freeing the same orphan again. The list is
 * taken whole before the first close: an orphan parked meanwhile (an open's
 * refused rollback, a discarded client on another task) goes on the empty
 * list and is reaped by the next call, never unlinked by a stale link. A
 * close that fails keeps its orphan for the next reap. */
int i810_drm_owner_reap(struct i810_drm_owner *o)
{
    if (o->reaping) return -EBUSY;
    o->reaping = true;
    int result = 0;
    struct i810_drm_orphan *pending = o->orphans;
    o->orphans = NULL;
    while (pending) {
        struct i810_drm_orphan *p = pending;
        pending = p->next;
        int e = p->close(p);                  /* success consumes p */
        if (e) { result = e; i810_drm_owner_orphan(o, p); }
    }
    o->reaping = false;
    return result;
}
int i810_drm_owner_engine_idle(struct i810_drm_owner *o) { return o && o == live ? ci810_engine_idle(o->device) : 0; }
int i810_drm_owner_pci(struct i810_drm_owner *o, unsigned *bus, unsigned *slot, unsigned *function)
{
    if (!o || o != live) return -ENODEV;
    *bus = o->desc.pci_bus; *slot = o->desc.pci_slot; *function = o->desc.pci_function;
    return 0;
}
void i810_drm_owner_sleep(struct i810_drm_owner *o, uint32_t us) { p_sleep(o, us); }
void *i810_drm_owner_alloc(struct i810_drm_owner *o, size_t bytes) { return o == live && o ? p_alloc(o, bytes) : NULL; }
void i810_drm_owner_free(struct i810_drm_owner *o, void *p) { p_free(o, p); }
int i810_drm_owner_publish(struct i810_drm_owner *o, const struct i810_drm_screen *s)
{
    if (!o || o != live || !s) return -EINVAL;
    if (!ci810_dma_ready(o->device)) return -ENODEV;     /* after I810_INIT only */
    if (!ci810_sarea_valid(o->device, s->sarea_token, s->sarea_priv_offset)) return -EINVAL;
    if (!s->width || !s->height || s->cpp != 2 || !s->pitch || (uint64_t)s->texture_offset + s->texture_bytes > o->desc.aperture_bytes)
        return -EINVAL;
    o->screen = *s;
    o->published = true;
    return 0;
}
bool i810_drm_owner_screen(struct i810_drm_owner *o, struct i810_drm_screen *s)
{
    if (!o || o != live || !o->published || !ci810_dma_ready(o->device) || o->desc.access(o->desc.ctx)) return false;
    if (s) *s = o->screen;
    return true;
}
void i810_drm_owner_withdraw(struct i810_drm_owner *o)
{
    if (o && o == live) { o->published = false; memset(&o->screen, 0, sizeof(o->screen)); }
}
volatile uint8_t *i810_drm_owner_aperture(struct i810_drm_owner *o, uint32_t offset, uint32_t bytes)
{
    if (!o || o != live || !bytes || (uint64_t)offset + bytes > o->desc.aperture_bytes || o->desc.access(o->desc.ctx))
        return NULL;
    return o->desc.aperture + offset;
}

/* ---- i8103d exclusion ------------------------------------------------------------- */
int i810_drm_exclusive_begin(uint32_t budget_us)
{
    struct i810_drm_owner *o = live;
    if (!o) return 0;
    if (o->exclusive) return -EBUSY;
    o->exclusive = true;          /* the idle-lock wait can yield */
    int e = ci810_idle_lock(o->device, budget_us);
    if (e) { o->exclusive = false; return e; }
    return 0;
}
bool i810_drm_exclusive_ring(void)
{
    return live && live->exclusive && ci810_dma_ready(live->device);
}
void i810_drm_exclusive_end(void)
{
    struct i810_drm_owner *o = live;
    if (!o || !o->exclusive) return;
    ci810_idle_unlock(o->device);
    o->exclusive = false;
}

int i810_drm_owner_glx(struct i810_drm_owner *o, const void *identity, void *wire, uint32_t bytes)
{
    int e = i810_drm_owner_access(o);
    if (e) return e;
    return o->desc.glx_request ? o->desc.glx_request(o->desc.ctx, identity, wire, bytes) : -EOPNOTSUPP;
}
