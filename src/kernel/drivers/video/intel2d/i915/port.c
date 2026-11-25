/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 1: the Linux kernel services of include/ciuki_i915_linux.h
 * for the unmodified Linux v6.1.100 i915 and intel-gtt units (build.py).
 * Semantics follow Linux v6.1.100; differences are stated next to each item
 * and in docs/design/f7-family-intel-gen2-gen3.md ("Linux service layer").
 * One port call runs at a time (ciuki_i915_enter/leave), so the services
 * keep no locks. Hardware access goes through the owner's lease. */
#include "port.h"
#include <drm/intel-gtt.h>

struct i915_port *ciuki_i915_current;
struct task_struct ciuki_i915_task = { .pid = 1, .comm = "ciuki-i915" };
volatile unsigned long jiffies;
static struct workqueue_struct ciuki_wq;
struct workqueue_struct *system_wq = &ciuki_wq, *system_highpri_wq = &ciuki_wq, *system_long_wq = &ciuki_wq,
    *system_unbound_wq = &ciuki_wq, *system_freezable_wq = &ciuki_wq;
struct resource iomem_resource = { .start = 0, .end = ~(resource_size_t)0, .name = "PCI mem", .flags = IORESOURCE_MEM };
struct ww_class reservation_ww_class;
static LIST_HEAD(work_items);
static LIST_HEAD(timer_items);
static u64 jiffies_origin_ns;
u64 ciuki_i915_now_ns(void);

/* Every entry refreshes jiffies: upstream code reads it directly (for
 * example intel-gtt.c i830_chipset_flush computes its 1 s deadline from it). */
static bool jiffies_started;
void ciuki_i915_enter(struct i915_port *p)
{
    ciuki_i915_current = p;
    if (p && p->io.now_ns && !jiffies_started) { jiffies_origin_ns = p->io.now_ns(p->io.ctx); jiffies_started = true; }
    if (p) ciuki_i915_now_ns();
}
/* Leaving an entry runs what became due during it (Linux would run it on
 * its own threads soon after): timers, work items, and the polled
 * interrupt service of the engines. */
void ciuki_i915_leave(void)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && !p->abandoned && !p->in_poll) ciuki_i915_run_due();
    ciuki_i915_current = NULL;
}

/* ---- formatting and logging --------------------------------------------- */
struct out { char *buf; size_t size, len; };
static void put(struct out *o, char c) { if (o->len + 1 < o->size) o->buf[o->len] = c; o->len++; }
static void put_num(struct out *o, unsigned long long v, unsigned base, int width, char fill, bool upper)
{
    char tmp[24]; int n = 0;
    do { unsigned d = (unsigned)(v % base); tmp[n++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10); v /= base; } while (v);
    for (int i = n; i < width; i++) put(o, fill);
    while (n) put(o, tmp[--n]);
}
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };
    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(&o, *fmt); continue; }
        char fill = ' '; int width = 0, lng = 0;
        if (*++fmt == '0') { fill = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l' || *fmt == 'z' || *fmt == 'h') { if (*fmt != 'h') lng++; fmt++; }
        switch (*fmt) {
        case 'd': case 'i': {
            long long v = lng >= 2 ? va_arg(ap, long long) : lng ? va_arg(ap, long) : va_arg(ap, int);
            if (v < 0) { put(&o, '-'); v = -v; }
            put_num(&o, (unsigned long long)v, 10, width, fill, false); break; }
        case 'u': case 'x': case 'X': {
            unsigned long long v = lng >= 2 ? va_arg(ap, unsigned long long) : lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int);
            put_num(&o, v, *fmt == 'u' ? 10 : 16, width, fill, *fmt == 'X'); break; }
        case 'p': put_num(&o, (uintptr_t)va_arg(ap, void *), 16, 0, ' ', false); while (fmt[1] >= 'a' && fmt[1] <= 'z') fmt++; break;
        case 's': { const char *s = va_arg(ap, const char *); if (!s) s = "(null)"; while (*s) put(&o, *s++); break; }
        case 'c': put(&o, (char)va_arg(ap, int)); break;
        case '%': put(&o, '%'); break;
        default: put(&o, '?'); break;
        }
    }
    if (size) buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}
int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
void ciuki_i915_log(const char *fmt, ...)
{
    struct i915_port *p = ciuki_i915_current;
    char line[192];
    va_list ap; va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (p && p->io.log) p->io.log(p->io.ctx, line);
}
/* BUG(): Linux would oops. The port never panics: the call is a port fault,
 * the operation returns through its normal error paths and every later MMIO
 * write except the teardown's is refused (ciuki_i915_mmio_write). */
void ciuki_i915_bug(const char *file, int line)
{
    ciuki_i915_log("[i915] BUG at %s:%d\n", file, line);
    ciuki_i915_fault("bug");
}
void ciuki_i915_fault(const char *why)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return;
    if (!p->fault) p->fault = why;
    p->stats.faults++;
    p->stats.fault = p->fault;
}
int sscanf(const char *buf, const char *fmt, ...) { (void)buf; (void)fmt; return 0; }
/* drivers/gpu/drm/drm_print.c: every DRM message goes to the owner's log. */
void drm_printf(struct drm_printer *p, const char *f, ...)
{
    char line[192]; va_list ap; va_start(ap, f);
    vsnprintf(line, sizeof(line), f, ap);
    va_end(ap);
    ciuki_i915_log("%s", line);
}
void __drm_dev_dbg(struct _ddebug *desc, const struct device *dev, enum drm_debug_category category, const char *format, ...) { }
void drm_dev_printk(const struct device *dev, const char *level, const char *format, ...)
{
    char line[192]; va_list ap; va_start(ap, format);
    vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    ciuki_i915_log("%s", line);
}
void __drm_err(const char *format, ...)
{
    char line[192]; va_list ap; va_start(ap, format);
    vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    ciuki_i915_log("%s", line);
}
/* i915_params.c (51-55): the module parameters at their upstream defaults. */
struct i915_params i915_modparams __read_mostly = {
#define MEMBER(T, member, value, ...) .member = (value),
    I915_PARAMS_FOR_EACH(MEMBER)
#undef MEMBER
};

/* ---- strings ------------------------------------------------------------ */
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) { } return r; }
char *strncpy(char *d, const char *s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; } }
size_t strnlen(const char *s, size_t n) { size_t i = 0; while (i < n && s[i]) i++; return i; }
size_t strlcpy(char *d, const char *s, size_t n) { size_t l = strlen(s); if (n) { size_t c = l < n - 1 ? l : n - 1; memcpy(d, s, c); d[c] = 0; } return l; }
size_t strscpy(char *d, const char *s, size_t n) { size_t l = strnlen(s, n); if (!n) return (size_t)-E2BIG; if (l == n) { memcpy(d, s, n - 1); d[n - 1] = 0; return (size_t)-E2BIG; } memcpy(d, s, l + 1); return l; }
char *strsep(char **s, const char *ct)
{
    char *b = *s, *e;
    if (!b) return NULL;
    for (e = b; *e && !strchr(ct, *e); e++) ;
    *s = *e ? e + 1 : NULL;
    *e = 0;
    return b;
}
char *kstrdup(const char *s, gfp_t g) { if (!s) return NULL; size_t n = strlen(s) + 1; char *d = kmalloc(n, g); if (d) memcpy(d, s, n); return d; }
char *kasprintf(gfp_t g, const char *fmt, ...)
{
    char tmp[128]; va_list ap; va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    return kstrdup(tmp, g);
}
static int parse_ull(const char *s, unsigned base, unsigned long long *out)
{
    unsigned long long v = 0; bool any = false;
    if (!base) { base = 10; if (s[0] == '0') { base = (s[1] == 'x' || s[1] == 'X') ? 16 : 8; if (base == 16) s += 2; } }
    for (; *s && *s != '\n'; s++) {
        unsigned d = (*s >= '0' && *s <= '9') ? (unsigned)(*s - '0') : ((*s | 32) >= 'a' && (*s | 32) <= 'f') ? (unsigned)((*s | 32) - 'a' + 10) : 99;
        if (d >= base) return -EINVAL;
        v = v * base + d; any = true;
    }
    if (!any) return -EINVAL;
    *out = v; return 0;
}
int kstrtouint(const char *s, unsigned int base, unsigned int *res) { unsigned long long v; int e = parse_ull(s, base, &v); if (e) return e; if (v > UINT_MAX) return -ERANGE; *res = (unsigned)v; return 0; }
int kstrtou16(const char *s, unsigned int base, u16 *res) { unsigned long long v; int e = parse_ull(s, base, &v); if (e) return e; if (v > 0xffff) return -ERANGE; *res = (u16)v; return 0; }
int kstrtoint(const char *s, unsigned int base, int *res) { bool neg = *s == '-'; unsigned long long v; int e = parse_ull(s + neg, base, &v); if (e) return e; if (v > INT_MAX) return -ERANGE; *res = neg ? -(int)v : (int)v; return 0; }
int kstrtobool(const char *s, bool *res)
{
    if (!s) return -EINVAL;
    switch (s[0]) { case 'y': case 'Y': case '1': *res = true; return 0; case 'n': case 'N': case '0': *res = false; return 0;
    case 'o': case 'O': if (s[1] == 'n' || s[1] == 'N') { *res = true; return 0; } if (s[1] == 'f' || s[1] == 'F') { *res = false; return 0; } }
    return -EINVAL;
}

/* ---- memory: the owner's allocator, the window's pages -------------------- */
/* mm/slab: allocations fail cleanly (NULL) instead of sleeping; the size is
 * kept in a header so ZERO and kfree work for every allocation. */
/* Every allocation is also linked into the port's arena, so that abandon
 * (the lease is gone) can release all of them without running any upstream
 * teardown, and a clean destroy can prove nothing was left behind. */
struct alloc_head { struct ciuki_arena link; const void *site; size_t bytes; u32 magic, pad; };
#define ALLOC_MAGIC 0x69393135u
void *ciuki_i915_alloc(size_t bytes, gfp_t gfp)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !p->io.alloc || bytes > (64u << 20)) return NULL;
    if (!bytes) return ZERO_SIZE_PTR;
    struct alloc_head *h = p->io.alloc(p->io.ctx, sizeof(*h) + bytes);
    if (!h) return NULL;
    h->bytes = bytes; h->magic = ALLOC_MAGIC; h->pad = 0;
    h->site = __builtin_return_address(0);
    h->link.next = p->arena.next; h->link.prev = &p->arena;
    p->arena.next->prev = &h->link; p->arena.next = &h->link;
    p->arena_live++;
    if (gfp & __GFP_ZERO) memset(h + 1, 0, bytes);
    return h + 1;
}
void ciuki_i915_free(const void *ptr)
{
    struct i915_port *p = ciuki_i915_current;
    if (ZERO_OR_NULL_PTR(ptr) || !p) return;
    struct alloc_head *h = (struct alloc_head *)ptr - 1;
    if (h->magic != ALLOC_MAGIC) { ciuki_i915_log("[i915] kfree of a foreign pointer refused\n"); ciuki_i915_fault("kfree"); return; }
    h->magic = 0;
    h->link.prev->next = h->link.next; h->link.next->prev = h->link.prev;
    p->arena_live--;
    p->io.free(p->io.ctx, h);
}
void ciuki_i915_arena_release(struct i915_port *p)
{
    if (!p->arena.next) { p->arena.next = p->arena.prev = &p->arena; return; }
    p->arena_leftovers = 0;
    while (p->arena.next != &p->arena) {
        struct alloc_head *h = container_of(p->arena.next, struct alloc_head, link);
        p->arena.next = h->link.next;
        h->magic = 0;
        if (p->arena_leftovers < 8 && p->io.log && p->log_leftovers) {
            char line[96];
            snprintf(line, sizeof(line), "[i915] left: %u bytes allocated at arena_release %ld\n", (unsigned)h->bytes, (long)((const char *)h->site - (const char *)ciuki_i915_arena_release));
            p->io.log(p->io.ctx, line);
        }
        p->arena_leftovers++;
        p->io.free(p->io.ctx, h);
    }
    p->arena.prev = &p->arena;
    p->arena_live = 0;
}
/* mm/slab_common.c: the constructor runs on every allocation (each one is
 * a fresh object; i915_request.c relies on __i915_request_ctor's state). */
struct kmem_cache *kmem_cache_create(const char *name, unsigned int size, unsigned int align, slab_flags_t flags, void (*ctor)(void *))
{
    struct kmem_cache *c = kzalloc(sizeof(*c), GFP_KERNEL);
    if (c) { c->size = size; c->name = name; c->ctor = ctor; }
    return c;
}
void *kmem_cache_alloc(struct kmem_cache *c, gfp_t g)
{
    void *o = kmalloc(c->size, g & ~__GFP_ZERO);
    if (o) ((struct alloc_head *)o - 1)->site = __builtin_return_address(0);
    if (o && c->ctor) c->ctor(o);
    else if (o && (g & __GFP_ZERO)) memset(o, 0, c->size);
    return o;
}
void kmem_cache_destroy(struct kmem_cache *c) { kfree(c); }

/* ---- pages (lead decision 2, round 3) ----------------------------------
 * Linux gives a gen2/gen3 object shmem pages when it first needs them
 * (gem/i915_gem_shmem.c shmem_get_pages) and internal objects pages from
 * alloc_pages (gem/i915_gem_internal.c 70-90, which falls back to smaller
 * orders). Here every request is one run of the owner's run_alloc
 * (i915_port.h): physically contiguous and linearly mapped, so the run's
 * descriptors are consecutive (nth_page) and vmap of an object is its run.
 * cfg.ram_pages bounds the pages held at once; beyond it -ENOMEM, the
 * upstream answer when the shrinker frees nothing (no shrinker here). */
struct ciuki_i915_run { struct list_head link; void *cpu; u32 bus, count; struct page pages[]; };
struct page *ciuki_i915_run_alloc(u32 count)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !count || count > p->cfg.ram_pages || p->used_pages > p->cfg.ram_pages - count) return NULL;
    struct ciuki_i915_run *r = kzalloc(sizeof(*r) + (size_t)count * sizeof(struct page), GFP_KERNEL);
    if (!r) return NULL;
    u32 bus = 0;
    void *cpu = p->io.run_alloc(p->io.ctx, count, &bus);
    if (!cpu || (bus & 4095u) || ((uintptr_t)cpu & 4095u) || (u64)bus + (u64)count * PAGE_SIZE > 0x100000000ull) {
        if (cpu) p->io.run_free(p->io.ctx, cpu, bus, count);
        kfree(r);
        return NULL;
    }
    r->cpu = cpu; r->bus = bus; r->count = count;
    for (u32 i = 0; i < count; i++) {
        r->pages[i].virtual = (char *)cpu + (size_t)i * PAGE_SIZE;
        r->pages[i].dma = bus + i * PAGE_SIZE;
        atomic_set(&r->pages[i]._refcount, 1);
        INIT_LIST_HEAD(&r->pages[i].lru);
    }
    list_add_tail(&r->link, &p->runs);
    p->used_pages += count;
    p->stats.pages_used = p->used_pages;
    if (p->used_pages > p->stats.pages_peak) p->stats.pages_peak = p->used_pages;
    p->stats.runs++;
    return r->pages;
}
static struct ciuki_i915_run *run_of(const struct page *pg)
{
    struct i915_port *p = ciuki_i915_current;
    struct ciuki_i915_run *r;
    if (!p || !pg || !p->runs.next) return NULL;
    list_for_each_entry(r, &p->runs, link)
        if (pg >= r->pages && pg < r->pages + r->count) return r;
    return NULL;
}
/* A page that does not start one of this port's runs is not freed (nothing
 * is given back) and recorded. Upstream reaches this on one known path:
 * intel-gtt.c intel_gtt_init's error teardown frees
 * intel_private.scratch_page after intel_gtt_setup_scratch_page failed,
 * and that static still names the previous port's page (intel_gmch_remove
 * does not clear it). */
void ciuki_i915_run_free(struct page *first)
{
    struct i915_port *p = ciuki_i915_current;
    struct ciuki_i915_run *r = run_of(first);
    if (!r || first != r->pages) { ciuki_i915_log("[i915] free of a page that does not start a run: ignored\n"); return; }
    list_del(&r->link);
    p->used_pages -= r->count;
    p->stats.pages_used = p->used_pages;
    p->stats.runs--;
    p->io.run_free(p->io.ctx, r->cpu, r->bus, r->count);
    kfree(r);
}
void ciuki_i915_runs_release(struct i915_port *p, bool give_back)
{
    if (!p->runs.next) return;
    while (!list_empty(&p->runs)) {
        struct ciuki_i915_run *r = list_first_entry(&p->runs, struct ciuki_i915_run, link);
        list_del(&r->link);
        if (give_back) p->io.run_free(p->io.ctx, r->cpu, r->bus, r->count);
        p->used_pages -= r->count;
        p->stats.runs--;
        kfree(r);
    }
    p->stats.pages_used = p->used_pages;
}
struct page *alloc_pages(gfp_t gfp, unsigned int order)
{
    /* The run is zeroed (run_alloc's contract), which covers __GFP_ZERO. */
    return order < 16 ? ciuki_i915_run_alloc(1u << order) : NULL;
}
void __free_pages(struct page *pg, unsigned int order)
{
    struct ciuki_i915_run *r = run_of(pg);
    if (!pg) return;
    if (!r || pg != r->pages || r->count != (1u << order)) { ciuki_i915_log("[i915] __free_pages of a foreign run: ignored\n"); return; }
    ciuki_i915_run_free(pg);
}
unsigned long __get_free_pages(gfp_t gfp, unsigned int order)
{
    struct page *pg = alloc_pages(gfp, order);
    return pg ? (unsigned long)pg->virtual : 0;
}
void free_pages(unsigned long addr, unsigned int order)
{
    if (addr) __free_pages(ciuki_i915_virt_to_page((void *)addr), order);
}
struct page *ciuki_i915_virt_to_page(const void *a)
{
    struct i915_port *p = ciuki_i915_current;
    struct ciuki_i915_run *r;
    uintptr_t v = (uintptr_t)a;
    if (!p || !p->runs.next) return NULL;
    list_for_each_entry(r, &p->runs, link)
        if (v >= (uintptr_t)r->cpu && v - (uintptr_t)r->cpu < (uintptr_t)r->count * PAGE_SIZE)
            return &r->pages[(v - (uintptr_t)r->cpu) >> PAGE_SHIFT];
    return NULL;
}
phys_addr_t ciuki_i915_virt_to_phys(const volatile void *a)
{
    struct page *pg = ciuki_i915_virt_to_page((const void *)a);
    return pg ? page_to_phys(pg) + offset_in_page(a) : 0;
}
struct page *ciuki_i915_pfn_to_page(unsigned long pfn)
{
    struct i915_port *p = ciuki_i915_current;
    struct ciuki_i915_run *r;
    if (!p || !p->runs.next) return NULL;
    list_for_each_entry(r, &p->runs, link)
        if (pfn >= (r->bus >> PAGE_SHIFT) && pfn - (r->bus >> PAGE_SHIFT) < r->count) return &r->pages[pfn - (r->bus >> PAGE_SHIFT)];
    return NULL;
}
void drm_clflush_virt_range(void *addr, unsigned long length)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && p->io.clflush) p->io.clflush(p->io.ctx, addr, length);
}
void ciuki_i915_clflush_range(void *addr, unsigned long length) { drm_clflush_virt_range(addr, length); }
void ciuki_i915_wbinvd(void)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && p->io.wbinvd) p->io.wbinvd(p->io.ctx);
    if (p) p->stats.flushes++;
}

/* ---- scatterlists (lib/scatterlist.c, one chunk) ------------------------- */
void sg_init_table(struct scatterlist *sgl, unsigned int nents)
{
    memset(sgl, 0, sizeof(*sgl) * nents);
    if (nents) sg_mark_end(&sgl[nents - 1]);
}
int sg_alloc_table(struct sg_table *t, unsigned int nents, gfp_t g)
{
    memset(t, 0, sizeof(*t));
    if (!nents) return -EINVAL;
    t->sgl = kmalloc_array(nents, sizeof(struct scatterlist), g);
    if (!t->sgl) return -ENOMEM;
    sg_init_table(t->sgl, nents);
    t->nents = t->orig_nents = nents;
    return 0;
}
int ciuki_i915_dma_map_sg(struct scatterlist *sgl, int nents)
{
    struct scatterlist *sg;
    int i;
    for_each_sg(sgl, sg, nents, i) { sg->dma_address = page_to_phys(sg_page(sg)) + sg->offset; sg->dma_length = sg->length; }
    return nents;
}
void sg_free_table(struct sg_table *t) { kfree(t->sgl); t->sgl = NULL; t->nents = t->orig_nents = 0; }

/* ---- MMIO through the lease ------------------------------------------------ */
void __iomem *ciuki_i915_map(u32 bus, u32 bytes, enum ciuki_i915_map_kind kind)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return NULL;
    for (unsigned i = 0; i < p->nmaps; i++)
        if (p->maps[i].bus == bus && p->maps[i].kind == kind && p->maps[i].bytes >= bytes) return (void __iomem *)p->maps[i].cookie;
    if (p->nmaps == CIUKI_I915_MAPS) return NULL;
    struct ciuki_i915_map *m = &p->maps[p->nmaps];
    m->cookie = CIUKI_I915_MMIO_COOKIE + (uintptr_t)p->nmaps * 0x01000000u;
    m->bus = bus; m->bytes = bytes; m->kind = kind;
    p->nmaps++;
    return (void __iomem *)m->cookie;
}
/* ioremap of a BAR the lease names: the GPU register BAR (and on gen2 the
 * GTT inside it at I810_PTE_BASE), or gen3's GTTADR. Any other physical
 * range is refused (NULL), as an unmapped BAR would fail in Linux. */
void __iomem *ciuki_i915_ioremap(resource_size_t bus, unsigned long bytes)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return NULL;
    if (bus == p->cfg.mmio_bus && bytes <= CIUKI_I915_MMIO_BYTES) return ciuki_i915_map((u32)bus, (u32)bytes, CIUKI_MAP_REGS);
    if (!p->cfg.gtt_bus && bus == p->cfg.mmio_bus + 0x10000u) return ciuki_i915_map((u32)bus, (u32)bytes, CIUKI_MAP_GTT);
    if (p->cfg.gtt_bus && bus == p->cfg.gtt_bus) return ciuki_i915_map((u32)bus, (u32)bytes, CIUKI_MAP_GTT);
    ciuki_i915_log("[i915] ioremap of %x+%x outside the lease refused\n", (unsigned)bus, (unsigned)bytes);
    return NULL;
}
static struct ciuki_i915_map *find_map(const volatile void __iomem *a, u32 *offset)
{
    struct i915_port *p = ciuki_i915_current;
    uintptr_t v = (uintptr_t)a;
    if (!p) return NULL;
    for (unsigned i = 0; i < p->nmaps; i++) {
        struct ciuki_i915_map *m = &p->maps[i];
        if (v >= m->cookie && v - m->cookie < m->bytes) { *offset = (u32)(v - m->cookie); return m; }
    }
    return NULL;
}
u32 ciuki_i915_mmio_read(const volatile void __iomem *a, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    u32 off;
    struct ciuki_i915_map *m = find_map(a, &off);
    if (!m) { ciuki_i915_log("[i915] read of an unmapped address %p\n", (const void *)a); ciuki_i915_fault("mmio_unmapped"); return 0; }
    if (m->kind == CIUKI_MAP_GTT) return (off & 3) || bytes != 4 ? 0 : p->io.pte_read(p->io.ctx, off / 4);
    if (!p->cfg.gtt_bus && off >= 0x10000u && off < 0x20000u) { ciuki_i915_fault("register_read_refused"); return 0; }
    return p->io.mmio_read(p->io.ctx, off, bytes);
}
/* After a port fault only the teardown may write (CiukiOS rule: nothing
 * reaches the hardware once a proof failed); GTT writes outside the leased
 * window are refused always. */
void ciuki_i915_mmio_write(volatile void __iomem *a, u32 v, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    u32 off;
    struct ciuki_i915_map *m = find_map(a, &off);
    if (!m) { ciuki_i915_log("[i915] write to an unmapped address %p\n", (void *)a); ciuki_i915_fault("mmio_unmapped"); return; }
    if (p->io.valid && !p->io.valid(p->io.ctx)) { p->stats.refused_writes++; ciuki_i915_fault("lease_lost"); return; }
    /* Gen2's GTT is inside the register BAR (0x10000-0x1ffff): register
     * accesses there would bypass the window check; only the GTT map may
     * reach it. GEN2_IER (0x20a0) is never written: polled mode, no
     * interrupt is delivered to the CPU (probe.c). */
    if (m->kind == CIUKI_MAP_REGS && ((!p->cfg.gtt_bus && off >= 0x10000u && off < 0x20000u) || off == 0x20a0u)) {
        p->stats.refused_writes++;
        ciuki_i915_log("[i915] register write %x refused\n", off);
        if (off != 0x20a0u) ciuki_i915_fault("register_write_refused");
        return;
    }
    if (m->kind == CIUKI_MAP_GTT) {
        u32 index = off / 4;
        if ((off & 3) || bytes != 4 || index < p->cfg.gtt_first || index - p->cfg.gtt_first >= p->cfg.gtt_count) {
            p->stats.refused_writes++;
            ciuki_i915_log("[i915] GTT write to entry %u outside the window refused\n", index);
            ciuki_i915_fault("gtt_outside_window");
            return;
        }
        p->io.pte_write(p->io.ctx, index, v);
        return;
    }
    /* RING_TAIL of the render ring (Linux v6.1.100 intel_engine_regs.h
     * RING_TAIL(0x2000) = 0x2030): after a fault no request is started; the
     * teardown's stop_ring writes only 0 there. */
    if (off == 0x2030u && v) {
        if (p->fault) { p->stats.refused_writes++; return; }
        /* The publication rule (round 1, kept at the TAIL write itself now
         * that i915_request.c is upstream): every CPU store the GPU will
         * read (ring, batches, objects, GTT entries) is published before a
         * TAIL that starts work, by the upstream intel_gmch_gtt_flush
         * (i830_chipset_flush: WBINVD, then the I830_HIC write-buffer
         * flush), and on gen2 the flush is proven complete (HIC bit 31
         * clear; upstream gives up silently after 1 s). Gen3's flush is the
         * IFP page, which the lease does not name (decision 5): no gen3
         * TAIL is started. Without the proof the port faults and refuses. */
        intel_gmch_gtt_flush();
        p->stats.flushes++;
        bool proven = p->i915 && GRAPHICS_VER(p->i915) == 2 && !(p->io.mmio_read(p->io.ctx, 0x70u, 4) & (1u << 31));
        if (!proven) {
            p->stats.refused_writes++;
            ciuki_i915_log("[i915] RING_TAIL refused: chipset flush not proven\n");
            ciuki_i915_fault("chipset_flush_unproven");
            return;
        }
        p->stats.requests++;
    }
    p->io.mmio_write(p->io.ctx, off, v, bytes);
}
int ciuki_i915_pci_read(struct pci_dev *d, int where, u32 *v, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !p->io.pci_read || where < 0 || where > 0xff) { *v = ~0u; return -ENODEV; }
    return p->io.pci_read(p->io.ctx, d == &p->bridge ? 1u : 0u, (unsigned)where, v, bytes);
}
/* Configuration writes are refused in round 1: the port does not enable
 * the GTT or change the GMCH (intel_gmch_enable_gtt is never called; the
 * firmware's enabled table stays, as the display owner verified it). */
int ciuki_i915_pci_write(struct pci_dev *d, int where, u32 v, unsigned bytes)
{
    struct i915_port *p = ciuki_i915_current;
    if (p) p->stats.refused_writes++;
    ciuki_i915_log("[i915] PCI config write %x refused\n", (unsigned)where);
    return -EPERM;
}
int ciuki_i915_pci_register_driver(struct pci_driver *d)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return -ENODEV;
    p->pci_driver = d;
    return 0;
}
void ciuki_i915_pci_unregister_driver(struct pci_driver *d)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && p->pci_driver == d) p->pci_driver = NULL;
}

/* ---- time and waits -------------------------------------------------------- */
u64 ciuki_i915_now_ns(void)
{
    struct i915_port *p = ciuki_i915_current;
    u64 now = p && p->io.now_ns ? p->io.now_ns(p->io.ctx) : 0;
    jiffies = (unsigned long)((now - jiffies_origin_ns) / NSEC_PER_MSEC);
    return now;
}
/* kernel/workqueue.c and kernel/time/timer.c, run inline: only the items
 * queued (and due) when the run starts, so an item that queues itself again
 * (gt/intel_gt_requests.c retire_work_handler) runs once per run. */
static void run_work(void)
{
    LIST_HEAD(batch);
    struct work_struct *w, *n;
    list_for_each_entry_safe(w, n, &work_items, entry)
        if (!w->due || time_after_eq(jiffies, w->due)) list_move_tail(&w->entry, &batch);
    while (!list_empty(&batch)) {
        w = list_first_entry(&batch, struct work_struct, entry);
        list_del_init(&w->entry);
        atomic_long_set(&w->data, 0);
        w->due = 0;
        w->func(w);
    }
}
/* Armed timers, in arming order; due ones fire in that order. */
struct ciuki_timer { struct list_head link; struct timer_list *t; };
static void run_timers(void)
{
    for (;;) {
        struct ciuki_timer *ct, *due = NULL;
        list_for_each_entry(ct, &timer_items, link) if (time_after_eq(jiffies, ct->t->expires)) { due = ct; break; }
        if (!due) return;
        struct timer_list *t = due->t;
        list_del(&due->link);
        kfree(due);
        t->entry.pprev = NULL;
        t->function(t);
    }
}
static struct hrtimer *hrtimers;
void ciuki_i915_hrtimer_start(struct hrtimer *t, ktime_t e, int mode)
{
    hrtimer_try_to_cancel(t);
    t->expires = (mode & HRTIMER_MODE_REL) ? ktime_get() + e : e;
    t->armed = true;
    t->next = hrtimers;
    hrtimers = t;
}
int hrtimer_try_to_cancel(struct hrtimer *t)
{
    for (struct hrtimer **at = &hrtimers; *at; at = &(*at)->next)
        if (*at == t) { *at = t->next; t->next = NULL; t->armed = false; return 1; }
    return 0;
}
static void run_hrtimers(void)
{
    for (;;) {
        ktime_t now = ktime_get();
        struct hrtimer *t = hrtimers;
        while (t && t->expires > now) t = t->next;
        if (!t) return;
        hrtimer_try_to_cancel(t);
        if (t->function && t->function(t) == HRTIMER_RESTART) ciuki_i915_hrtimer_start(t, t->expires, HRTIMER_MODE_ABS);
    }
}
/* RCU callbacks (ciuki_i915_linux.h): queued in order, run outside every
 * read-side section. A callback value below 4096 is kfree_rcu's offset of
 * the head in the object to free. */
int ciuki_i915_rcu_depth;
static struct rcu_head *rcu_first, **rcu_last = &rcu_first;
void ciuki_i915_call_rcu(struct rcu_head *h, void (*func)(struct rcu_head *))
{
    h->func = func; h->next = NULL;
    *rcu_last = h; rcu_last = &h->next;
}
void ciuki_i915_rcu_quiesce(void)
{
    if (ciuki_i915_rcu_depth) return;
    while (rcu_first) {
        struct rcu_head *h = rcu_first;
        rcu_first = h->next;
        if (!rcu_first) rcu_last = &rcu_first;
        if ((uintptr_t)h->func < 4096) kfree((char *)h - (uintptr_t)h->func);
        else h->func(h);
    }
}
static void rcu_drop(void) { rcu_first = NULL; rcu_last = &rcu_first; ciuki_i915_rcu_depth = 0; }
void ciuki_i915_run_due(void)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || p->in_poll) return;
    p->in_poll = true;
    ciuki_i915_now_ns();
    run_timers();
    run_hrtimers();
    ciuki_i915_poll_engines();
    run_work();
    ciuki_i915_rcu_quiesce();
    p->in_poll = false;
}
/* One wait step: due work runs, then the owner relaxes (the host model
 * advances); the clock is read again. */
void ciuki_i915_wait_step(void)
{
    struct i915_port *p = ciuki_i915_current;
    ciuki_i915_run_due();
    if (p && p->io.relax) p->io.relax(p->io.ctx);
    if (p) p->stats.wait_steps++;
    ciuki_i915_now_ns();
}
void ciuki_i915_cpu_relax(void)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && p->io.relax && !p->abandoned) p->io.relax(p->io.ctx);
    ciuki_i915_now_ns();
}
void ciuki_i915_udelay(unsigned long us)
{
    u64 end = ciuki_i915_now_ns() + (u64)us * NSEC_PER_USEC;
    while (ciuki_i915_now_ns() < end) {
        struct i915_port *p = ciuki_i915_current;
        if (!p || !p->io.relax) break;
        p->io.relax(p->io.ctx);
    }
}
long schedule_timeout(long timeout)
{
    unsigned long start = jiffies;
    ciuki_i915_wait_step();
    long left = timeout == MAX_SCHEDULE_TIMEOUT ? timeout : timeout - (long)(jiffies - start);
    return left > 0 ? left : 0;
}
long ciuki_i915_wait_deadline(long timeout) { return schedule_timeout(timeout); }
void wait_for_completion(struct completion *x) { while (!try_wait_for_completion(x)) ciuki_i915_wait_step(); }
unsigned long wait_for_completion_timeout(struct completion *x, unsigned long t)
{
    long left = (long)t;
    while (!try_wait_for_completion(x)) { left = schedule_timeout(left); if (!left) return 0; }
    return left ? (unsigned long)left : 1;
}
void ciuki_i915_queue_work(struct work_struct *w)
{
    if (atomic_long_read(&w->data)) return;
    atomic_long_set(&w->data, 1);
    w->due = 0;
    list_add_tail(&w->entry, &work_items);
}
/* queue_delayed_work (modify false: a pending item keeps its time) and
 * mod_delayed_work (modify true: the new delay replaces it). */
void ciuki_i915_queue_delayed(struct work_struct *w, unsigned long delay, bool modify)
{
    unsigned long due = jiffies + delay;
    if (!due) due = 1;
    if (atomic_long_read(&w->data)) { if (modify) w->due = delay ? due : 0; return; }
    atomic_long_set(&w->data, 1);
    w->due = delay ? due : 0;
    list_add_tail(&w->entry, &work_items);
}
int del_timer(struct timer_list *t)
{
    struct ciuki_timer *ct;
    list_for_each_entry(ct, &timer_items, link)
        if (ct->t == t) { list_del(&ct->link); kfree(ct); t->entry.pprev = NULL; return 1; }
    return 0;
}
int mod_timer(struct timer_list *t, unsigned long expires)
{
    int was = del_timer(t);
    struct ciuki_timer *ct = kzalloc(sizeof(*ct), GFP_KERNEL);
    t->expires = expires;
    if (!ct) { ciuki_i915_fault("timer_alloc"); return was; }
    ct->t = t;
    t->entry.pprev = (struct hlist_node **)&ct->link;   /* timer_pending */
    list_add_tail(&ct->link, &timer_items);
    return was;
}
/* Every queued item and armed timer is dropped (teardown after the
 * upstream code cancelled its own; abandon). */
void ciuki_i915_drop_due(void)
{
    struct work_struct *w, *n;
    list_for_each_entry_safe(w, n, &work_items, entry) { list_del_init(&w->entry); atomic_long_set(&w->data, 0); }
    while (!list_empty(&timer_items)) {
        struct ciuki_timer *ct = list_first_entry(&timer_items, struct ciuki_timer, link);
        ct->t->entry.pprev = NULL;
        list_del(&ct->link);
        kfree(ct);
    }
    while (hrtimers) hrtimer_try_to_cancel(hrtimers);
    rcu_drop();
}
bool ciuki_i915_due_pending(void) { return !list_empty(&work_items) || !list_empty(&timer_items) || hrtimers; }
bool ciuki_i915_cancel_work(struct work_struct *w)
{
    if (!atomic_long_read(&w->data)) return false;
    list_del_init(&w->entry);
    atomic_long_set(&w->data, 0);
    return true;
}
/* flush_work: run the item now if it is queued (whatever its delay). */
void ciuki_i915_flush_work(struct work_struct *w)
{
    if (!w) { run_work(); return; }
    if (!atomic_long_read(&w->data)) return;
    list_del_init(&w->entry);
    atomic_long_set(&w->data, 0);
    w->due = 0;
    w->func(w);
}

/* ---- xarray, idr, ida, radix tree: one sorted map (ciuki_i915_struct.h) -- */
/* Position of index: the slot holding it, or where it would go. */
static unsigned xa_pos(const struct xarray *xa, unsigned long index, bool *found)
{
    unsigned lo = 0, hi = xa->count;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (xa->index[mid] < index) lo = mid + 1; else hi = mid;
    }
    *found = lo < xa->count && xa->index[lo] == index;
    return lo;
}
static int xa_grow(struct xarray *xa)
{
    if (xa->count < xa->cap) return 0;
    unsigned cap = xa->cap ? xa->cap * 2 : 8;
    unsigned long *index = kmalloc_array(cap, sizeof(*index), GFP_KERNEL);
    void **slots = kmalloc_array(cap, sizeof(*slots), GFP_KERNEL);
    if (!index || !slots) { kfree(index); kfree(slots); return -ENOMEM; }
    if (xa->count) { memcpy(index, xa->index, xa->count * sizeof(*index)); memcpy(slots, xa->slots, xa->count * sizeof(*slots)); }
    kfree(xa->index); kfree(xa->slots);
    xa->index = index; xa->slots = slots; xa->cap = cap;
    return 0;
}
/* The arrays are released when the map empties, so an object whose map is
 * emptied by its upstream owner (radix_tree_delete of every entry) leaks
 * nothing, as with the upstream node allocator. */
static void xa_remove_at(struct xarray *xa, unsigned pos)
{
    memmove(&xa->index[pos], &xa->index[pos + 1], (xa->count - pos - 1) * sizeof(*xa->index));
    memmove(&xa->slots[pos], &xa->slots[pos + 1], (xa->count - pos - 1) * sizeof(*xa->slots));
    if (!--xa->count) { kfree(xa->index); kfree(xa->slots); xa->index = NULL; xa->slots = NULL; xa->cap = 0; }
}
void *xa_load(struct xarray *xa, unsigned long index)
{
    bool found; unsigned pos = xa_pos(xa, index, &found);
    void *e = found ? xa->slots[pos] : NULL;
    return e == XA_PRESENT || xa_is_internal(e) ? NULL : e;   /* reserved entries read as NULL */
}
void **ciuki_xa_slot(struct xarray *xa, unsigned long index)
{
    bool found; unsigned pos = xa_pos(xa, index, &found);
    return found ? &xa->slots[pos] : NULL;
}
void *xa_store(struct xarray *xa, unsigned long index, void *entry, gfp_t g)
{
    bool found; unsigned pos = xa_pos(xa, index, &found);
    if (found) {
        void *old = xa->slots[pos];
        if (entry) xa->slots[pos] = entry; else xa_remove_at(xa, pos);
        return old == XA_PRESENT ? NULL : old;
    }
    if (!entry) return NULL;
    if (xa_grow(xa)) return xa_mk_internal(-ENOMEM);
    memmove(&xa->index[pos + 1], &xa->index[pos], (xa->count - pos) * sizeof(*xa->index));
    memmove(&xa->slots[pos + 1], &xa->slots[pos], (xa->count - pos) * sizeof(*xa->slots));
    xa->index[pos] = index; xa->slots[pos] = entry; xa->count++;
    return NULL;
}
void *xa_erase(struct xarray *xa, unsigned long index) { return xa_store(xa, index, NULL, 0); }
void *xa_cmpxchg(struct xarray *xa, unsigned long index, void *old, void *entry, gfp_t g)
{
    void *cur = xa_load(xa, index);
    if (cur == old) { void *r = xa_store(xa, index, entry, g); if (xa_is_err(r)) return r; }
    return cur;
}
int xa_insert(struct xarray *xa, unsigned long index, void *entry, gfp_t g)
{
    bool found; xa_pos(xa, index, &found);
    if (found) return -EBUSY;
    return xa_err(xa_store(xa, index, entry ? entry : XA_PRESENT, g));
}
/* lib/xarray.c __xa_alloc: the lowest free index in [min, max] (index 0 is
 * skipped by XA_FLAGS_ZERO_BUSY arrays, DEFINE_XARRAY_ALLOC1). */
int xa_alloc(struct xarray *xa, u32 *id, void *entry, struct xa_limit lim, gfp_t g)
{
    u64 want = lim.min;
    if ((xa->flags & XA_FLAGS_ZERO_BUSY) && want == 0) want = 1;
    for (unsigned i = 0; i < xa->count && want <= lim.max; i++) {
        if (xa->index[i] < want) continue;
        if (xa->index[i] > want) break;
        want++;
    }
    if (want > lim.max) return -EBUSY;
    int e = xa_err(xa_store(xa, (unsigned long)want, entry ? entry : XA_PRESENT, g));
    if (!e) *id = (u32)want;
    return e;
}
int xa_alloc_cyclic(struct xarray *xa, u32 *id, void *entry, struct xa_limit lim, u32 *next, gfp_t g)
{
    struct xa_limit from = lim;
    if (*next > lim.min && *next <= lim.max) from.min = *next;
    int e = xa_alloc(xa, id, entry, from, g);
    if (e == -EBUSY && from.min != lim.min) e = xa_alloc(xa, id, entry, lim, g);
    if (!e) *next = *id + 1;
    return e < 0 ? e : 0;
}
int xa_reserve(struct xarray *xa, unsigned long index, gfp_t g)
{
    bool found; xa_pos(xa, index, &found);
    return found ? 0 : xa_err(xa_store(xa, index, XA_PRESENT, g));
}
void xa_destroy(struct xarray *xa) { kfree(xa->index); kfree(xa->slots); xa->index = NULL; xa->slots = NULL; xa->count = xa->cap = 0; }
void *xa_find(struct xarray *xa, unsigned long *index, unsigned long max, unsigned int filter)
{
    bool found; unsigned pos = xa_pos(xa, *index, &found);
    for (; pos < xa->count && xa->index[pos] <= max; pos++) {
        void *e = xa->slots[pos];
        if (e == XA_PRESENT || xa_is_internal(e)) continue;
        *index = xa->index[pos];
        return e;
    }
    return NULL;
}
void *xa_find_after(struct xarray *xa, unsigned long *index, unsigned long max, unsigned int filter)
{
    if (*index == ULONG_MAX) return NULL;
    unsigned long next = *index + 1;
    void *e = xa_find(xa, &next, max, filter);
    if (e) *index = next;
    return e;
}
int idr_alloc(struct idr *idr, void *ptr, int start, int end, gfp_t g)
{
    u32 id;
    if (start < 0) return -EINVAL;
    u32 min = (u32)start > idr->idr_base ? (u32)start : idr->idr_base;
    int e = xa_alloc(&idr->idr_rt, &id, ptr, XA_LIMIT(min, end > 0 ? (u32)end - 1 : INT_MAX), g);
    return e ? (e == -EBUSY ? -ENOSPC : e) : (int)id;
}
int idr_alloc_cyclic(struct idr *idr, void *ptr, int start, int end, gfp_t g)
{
    u32 id, next = idr->idr_next;
    u32 min = (u32)(start > (int)idr->idr_base ? start : (int)idr->idr_base);
    int e = xa_alloc_cyclic(&idr->idr_rt, &id, ptr, XA_LIMIT(min, end > 0 ? (u32)end - 1 : INT_MAX), &next, g);
    if (e) return e == -EBUSY ? -ENOSPC : e;
    idr->idr_next = next;
    return (int)id;
}
void *idr_find(const struct idr *idr, unsigned long id) { return xa_load((struct xarray *)&idr->idr_rt, id); }
void *idr_remove(struct idr *idr, unsigned long id) { return xa_erase(&idr->idr_rt, id); }
void *idr_replace(struct idr *idr, void *ptr, unsigned long id)
{
    void **slot = ciuki_xa_slot(&idr->idr_rt, id);
    if (!slot) return ERR_PTR(-ENOENT);
    void *o = *slot; *slot = ptr ? ptr : XA_PRESENT;
    return o == XA_PRESENT ? NULL : o;
}
void idr_destroy(struct idr *idr) { xa_destroy(&idr->idr_rt); }
void *idr_get_next(struct idr *idr, int *id) { unsigned long i = (unsigned long)*id; void *e = xa_find(&idr->idr_rt, &i, INT_MAX, 0); if (e) *id = (int)i; return e; }
int idr_for_each(const struct idr *idr, int (*fn)(int, void *, void *), void *data)
{
    unsigned long i = 0; void *e;
    while ((e = xa_find((struct xarray *)&idr->idr_rt, &i, INT_MAX, 0))) {
        int r = fn((int)i, e, data);
        if (r) return r;
        if (i == INT_MAX) break;
        i++;
    }
    return 0;
}
int ida_alloc_range(struct ida *ida, unsigned int min, unsigned int max, gfp_t g)
{ u32 id; int e = xa_alloc(&ida->xa, &id, XA_PRESENT, XA_LIMIT(min, max), g); return e ? (e == -EBUSY ? -ENOSPC : e) : (int)id; }
void ida_free(struct ida *ida, unsigned int id) { xa_erase(&ida->xa, id); }
void ida_destroy(struct ida *ida) { xa_destroy(&ida->xa); }
int radix_tree_insert(struct radix_tree_root *r, unsigned long index, void *item)
{
    bool found; xa_pos(&r->xa, index, &found);
    if (found) return -EEXIST;
    return xa_err(xa_store(&r->xa, index, item, 0));
}
/* radix_tree_for_each_slot: the next entry at or after iter->next_index. */
void **ciuki_radix_next(struct radix_tree_root *r, struct radix_tree_iter *iter)
{
    bool found; unsigned pos = xa_pos(&r->xa, iter->next_index, &found);
    if (pos >= r->xa.count) return NULL;
    iter->index = r->xa.index[pos];
    iter->next_index = iter->index + 1;
    return &r->xa.slots[pos];
}

/* ---- dma-fence (drivers/dma-buf/dma-fence.c v6.1.100 rules) ---------------- */
static u64 fence_context_next = 1;
u64 dma_fence_context_alloc(unsigned num) { u64 c = fence_context_next; fence_context_next += num; return c; }
void dma_fence_init(struct dma_fence *f, const struct dma_fence_ops *ops, spinlock_t *lock, u64 context, u64 seqno)
{
    kref_init(&f->refcount);
    f->ops = ops; INIT_LIST_HEAD(&f->cb_list); f->lock = lock;
    f->context = context; f->seqno = seqno; f->flags = 0; f->error = 0;
}
void dma_fence_free(struct dma_fence *f) { kfree(f); }
struct dma_fence *dma_fence_get(struct dma_fence *f) { if (f) kref_get(&f->refcount); return f; }
void dma_fence_put(struct dma_fence *f) { if (f) kref_put(&f->refcount, dma_fence_release); }
void dma_fence_release(struct kref *kref)
{
    struct dma_fence *f = container_of(kref, struct dma_fence, refcount);
    if (f->ops && f->ops->release) f->ops->release(f); else dma_fence_free(f);
}
int dma_fence_signal_timestamp_locked(struct dma_fence *f, ktime_t ts)
{
    struct dma_fence_cb *cur, *tmp;
    struct list_head cb_list;
    if (test_and_set_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &f->flags)) return -EINVAL;
    list_replace(&f->cb_list, &cb_list);
    f->timestamp = ts;
    set_bit(DMA_FENCE_FLAG_TIMESTAMP_BIT, &f->flags);
    list_for_each_entry_safe(cur, tmp, &cb_list, node) { INIT_LIST_HEAD(&cur->node); cur->func(f, cur); }
    return 0;
}
int dma_fence_signal_timestamp(struct dma_fence *f, ktime_t ts) { return f ? dma_fence_signal_timestamp_locked(f, ts) : -EINVAL; }
int dma_fence_signal_locked(struct dma_fence *f) { return dma_fence_signal_timestamp_locked(f, ktime_get()); }
int dma_fence_signal(struct dma_fence *f) { return f ? dma_fence_signal_locked(f) : -EINVAL; }
void dma_fence_enable_sw_signaling(struct dma_fence *f)
{
    if (!test_and_set_bit(DMA_FENCE_FLAG_ENABLE_SIGNAL_BIT, &f->flags) && !test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &f->flags) &&
        f->ops->enable_signaling && !f->ops->enable_signaling(f)) dma_fence_signal_locked(f);
}
int dma_fence_add_callback(struct dma_fence *f, struct dma_fence_cb *cb, dma_fence_func_t func)
{
    if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &f->flags)) { INIT_LIST_HEAD(&cb->node); return -ENOENT; }
    dma_fence_enable_sw_signaling(f);
    if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &f->flags)) { INIT_LIST_HEAD(&cb->node); return -ENOENT; }
    cb->func = func; list_add_tail(&cb->node, &f->cb_list);
    return 0;
}
bool dma_fence_remove_callback(struct dma_fence *f, struct dma_fence_cb *cb)
{ bool r = !list_empty(&cb->node); if (r) list_del_init(&cb->node); return r; }
signed long dma_fence_default_wait(struct dma_fence *f, bool intr, signed long timeout)
{
    while (!dma_fence_is_signaled(f)) { if (!timeout) return 0; timeout = schedule_timeout(timeout); }
    return timeout ? timeout : 1;
}
signed long dma_fence_wait_timeout(struct dma_fence *f, bool intr, signed long timeout)
{ return f->ops->wait ? f->ops->wait(f, intr, timeout) : dma_fence_default_wait(f, intr, timeout); }
static const char *stub_name(struct dma_fence *f) { return "stub"; }
static const struct dma_fence_ops stub_ops = { .get_driver_name = stub_name, .get_timeline_name = stub_name };
static struct dma_fence stub_fence;
struct dma_fence *dma_fence_get_stub(void)
{
    if (!stub_fence.ops) { dma_fence_init(&stub_fence, &stub_ops, NULL, 0, 0); kref_get(&stub_fence.refcount); dma_fence_signal_locked(&stub_fence); }
    return dma_fence_get(&stub_fence);
}

/* ---- dma-resv (one owner; fences kept in a short array) --------------------- */
void dma_resv_init(struct dma_resv *obj) { memset(obj, 0, sizeof(*obj)); ww_mutex_init(&obj->lock, &reservation_ww_class); }
void dma_resv_fini(struct dma_resv *obj) { for (unsigned i = 0; i < obj->count; i++) dma_fence_put(obj->fences[i]); obj->count = 0; }
int dma_resv_reserve_fences(struct dma_resv *obj, unsigned int n)
{
    for (unsigned i = 0; i < obj->count;) {          /* drop signalled fences first */
        if (dma_fence_is_signaled(obj->fences[i])) { dma_fence_put(obj->fences[i]); obj->count--; obj->fences[i] = obj->fences[obj->count]; obj->usage[i] = obj->usage[obj->count]; }
        else i++;
    }
    return obj->count + n <= CIUKI_RESV_FENCES ? 0 : -ENOMEM;
}
void dma_resv_add_fence(struct dma_resv *obj, struct dma_fence *f, enum dma_resv_usage u)
{
    for (unsigned i = 0; i < obj->count; i++)
        if (obj->fences[i]->context == f->context) { dma_fence_put(obj->fences[i]); obj->fences[i] = dma_fence_get(f); obj->usage[i] = u; return; }
    if (obj->count == CIUKI_RESV_FENCES) { ciuki_i915_fault("resv_full"); return; }
    obj->fences[obj->count] = dma_fence_get(f); obj->usage[obj->count++] = u;
}
bool dma_resv_test_signaled(struct dma_resv *obj, enum dma_resv_usage u)
{
    for (unsigned i = 0; i < obj->count; i++) if (obj->usage[i] <= u && !dma_fence_is_signaled(obj->fences[i])) return false;
    return true;
}
long dma_resv_wait_timeout(struct dma_resv *obj, enum dma_resv_usage u, bool intr, unsigned long timeout)
{
    long left = timeout ? (long)timeout : 0;
    for (unsigned i = 0; i < obj->count; i++) {
        if (obj->usage[i] > u) continue;
        left = dma_fence_wait_timeout(obj->fences[i], intr, left);
        if (left <= 0) return left;
    }
    return left ? left : 1;
}
struct dma_fence *dma_resv_iter_first(struct dma_resv_iter *c) { c->index = 0; c->is_restarted = true; return dma_resv_iter_next(c); }
struct dma_fence *dma_resv_iter_next(struct dma_resv_iter *c)
{
    while (c->index < c->obj->count) {
        unsigned i = c->index++;
        if (c->obj->usage[i] <= c->usage) { c->fence = c->obj->fences[i]; c->fence_usage = c->obj->usage[i]; if (i) c->is_restarted = false; return c->fence; }
    }
    return NULL;
}
struct dma_fence *dma_resv_iter_first_unlocked(struct dma_resv_iter *c) { return dma_resv_iter_first(c); }
struct dma_fence *dma_resv_iter_next_unlocked(struct dma_resv_iter *c) { return dma_resv_iter_next(c); }

/* ==== fx-i915 round 2: services of the P2 units ========================== */
/* kernel/sched/core.c schedule(): one wait step (a function: upstream also
 * names ->schedule(rq, attr) members). */
void schedule(void) { ciuki_i915_wait_step(); }

/* kernel/sched/wait_bit.c __var_waitqueue/wake_up_var: hashed queues. */
#define CIUKI_VAR_WQ 16u
static struct wait_queue_head var_wq[CIUKI_VAR_WQ];
static bool var_wq_ready;
struct wait_queue_head *__var_waitqueue(void *p)
{
    if (!var_wq_ready) { for (unsigned i = 0; i < CIUKI_VAR_WQ; i++) init_waitqueue_head(&var_wq[i]); var_wq_ready = true; }
    return &var_wq[((uintptr_t)p >> 4) % CIUKI_VAR_WQ];
}
struct wait_bit_key_ciuki { void *flags; int bit_nr; unsigned long timeout; };
void wake_up_var(void *var)
{
    struct wait_queue_head *wq = __var_waitqueue(var);
    struct wait_queue_entry *e, *n;
    struct wait_bit_key_ciuki key = { var, -1, 0 };
    list_for_each_entry_safe(e, n, &wq->head, entry) if (e->func) e->func(e, TASK_NORMAL, 0, &key);
}

/* arch/x86: the boot CPU's cache line (CLFLUSH granularity, 64 bytes on
 * the Pentium 4/M class; 32 on the P6, where drm_clflush falls back to
 * WBINVD through the owner's callback). */
struct cpuinfo_x86 boot_cpu_data = { .x86_clflush_size = 64 };
/* arch/x86/kernel/early-quirks.c: no stolen memory is adopted (the
 * display owner's; intel-ring-gtt-reservation.md): an empty resource. */
struct resource intel_graphics_stolen_res = { .start = 0, .end = (resource_size_t)-1, .name = "Graphics Stolen Memory", .flags = IORESOURCE_MEM };
/* i915_utils.c i915_vtd_active: no IOMMU, not a guest. */
bool i915_vtd_active(struct drm_i915_private *i915) { return false; }

/* The aperture through the GTT (io_mapping, ciuki_i915_mm.h): the entry of
 * each page is read back and must map a page of the leased backing; a range
 * must map consecutive backing pages. */
static u8 aperture_sink[PAGE_SIZE] __attribute__((aligned(PAGE_SIZE)));
void __iomem *ciuki_i915_aperture_map(struct io_mapping *m, unsigned long offset, unsigned long size, bool atomic)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !size || offset + size > p->cfg.aperture_bytes) goto refuse;
    char *first = NULL;
    for (unsigned long at = offset & PAGE_MASK; at < offset + size; at += PAGE_SIZE) {
        u32 pte = p->io.pte_read(p->io.ctx, (unsigned)(at >> PAGE_SHIFT));
        struct page *pg = (pte & 1u) ? ciuki_i915_pfn_to_page(pte >> PAGE_SHIFT) : NULL;
        if (!pg) goto refuse;
        char *v = (char *)pg->virtual;
        if (!first) first = v;
        else if (v != first + (at - (offset & PAGE_MASK))) goto refuse;
    }
    return (void __iomem *)(first + offset_in_page(offset));
refuse:
    if (!atomic) return NULL;
    /* The atomic forms are not checked upstream: the write goes nowhere and
     * the port faults (no request is started afterwards). */
    ciuki_i915_log("[i915] aperture map of %lx+%lx maps no leased page\n", offset, size);
    ciuki_i915_fault("aperture_unmapped");
    return (void __iomem *)aperture_sink;
}
/* mm/vmalloc.c vmap: one range for consecutive backing pages only. */
void *vmap(struct page **pages, unsigned int count, unsigned long flags, pgprot_t prot)
{
    if (!count || !pages[0]) return NULL;
    for (unsigned int i = 1; i < count; i++)
        if (!pages[i] || pages[i]->virtual != (char *)pages[0]->virtual + (size_t)i * PAGE_SIZE) return NULL;
    return pages[0]->virtual;
}

/* User copies: through the current ioctl's caller (i915_port_user); 0 or
 * the number of bytes not copied, as Linux's copy_{from,to}_user. */
int ciuki_i915_copy_from_user(void *dst, const void __user *src, unsigned long n)
{
    struct i915_port *p = ciuki_i915_current;
    if (!n) return 0;
    if (!p || !p->user || !p->user->read || n > UINT_MAX ||
        p->user->read(p->user->ctx, dst, (uint64_t)(uintptr_t)src, (uint32_t)n)) return (int)n;
    return 0;
}
int ciuki_i915_copy_to_user(void __user *dst, const void *src, unsigned long n)
{
    struct i915_port *p = ciuki_i915_current;
    if (!n) return 0;
    if (!p || !p->user || !p->user->write || n > UINT_MAX ||
        p->user->write(p->user->ctx, (uint64_t)(uintptr_t)dst, src, (uint32_t)n)) return (int)n;
    return 0;
}
static struct pid ciuki_pid = { 1 };
struct pid *ciuki_i915_task_pid(void) { return &ciuki_pid; }

/* lib/random32.c: an xorshift stream (only GGTT placement randomisation
 * of eviction scans and test helpers consume it). */
static u64 random_state = 0x9e3779b97f4a7c15ull;
u64 get_random_u64(void) { random_state ^= random_state << 13; random_state ^= random_state >> 7; random_state ^= random_state << 17; return random_state; }
void *krealloc(const void *ptr, size_t bytes, gfp_t g)
{
    if (!ptr || ZERO_OR_NULL_PTR(ptr)) return kmalloc(bytes, g);
    const struct alloc_head *h = (const struct alloc_head *)ptr - 1;
    if (h->magic != ALLOC_MAGIC) { ciuki_i915_fault("krealloc"); return NULL; }
    if (bytes <= h->bytes) return (void *)ptr;
    void *n = kmalloc(bytes, g);
    if (!n) return NULL;
    memcpy(n, ptr, h->bytes);
    kfree(ptr);
    return n;
}
void *memchr_inv(const void *start, int c, size_t bytes)
{
    const u8 *s = start;
    for (size_t i = 0; i < bytes; i++) if (s[i] != (u8)c) return (void *)(s + i);
    return NULL;
}
char *strrchr(const char *s, int c) { const char *r = NULL; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
int vscnprintf(char *buf, size_t size, const char *fmt, va_list args)
{
    int n = vsnprintf(buf, size, fmt, args);
    if (!size) return 0;
    return n < (int)size ? n : (int)size - 1;
}
/* lib/list_sort.c: stable (insertion sort; the lists sorted are the few
 * engines of intel_engine_user.c). */
void list_sort(void *priv, struct list_head *head, int (*cmp)(void *, const struct list_head *, const struct list_head *))
{
    LIST_HEAD(sorted);
    while (!list_empty(head)) {
        struct list_head *e = head->next, *pos;
        list_del(e);
        for (pos = sorted.prev; pos != &sorted && cmp(priv, pos, e) > 0; pos = pos->prev) ;
        list_add(e, pos);
    }
    list_splice(&sorted, head);
}
/* drivers/dma-buf/dma-resv.c dma_resv_get_singleton: one fence for the
 * usage, here the only or latest unsignalled one (no fence arrays exist,
 * excluded.c); i915 calls it for the implicit-sync of a GEM wait. */
int dma_resv_get_singleton(struct dma_resv *obj, enum dma_resv_usage usage, struct dma_fence **fence)
{
    struct dma_fence *found = NULL;
    unsigned pending = 0;
    for (unsigned i = 0; i < obj->count; i++)
        if (obj->usage[i] <= usage && !dma_fence_is_signaled(obj->fences[i])) { found = obj->fences[i]; pending++; }
    if (pending > 1) {
        /* Several fences: on the one engine they are one timeline, so the
         * latest covers the earlier ones (requests complete in order). */
        for (unsigned i = 0; i < obj->count; i++)
            if (obj->usage[i] <= usage && !dma_fence_is_signaled(obj->fences[i]) &&
                obj->fences[i]->context == found->context && dma_fence_is_later(obj->fences[i], found)) found = obj->fences[i];
    }
    *fence = dma_fence_get(found);
    return 0;
}
/* drm_cache.c drm_clflush_sg: every page of the table. */
void drm_clflush_sg(struct sg_table *st)
{
    struct scatterlist *sg;
    unsigned i;
    for_each_sg(st->sgl, sg, st->nents, i) drm_clflush_virt_range(sg_virt(sg), sg->length);
}
/* drm_print.c: debug categories off; errors go to the owner's log. */
unsigned long __drm_debug;
void ___drm_dbg(struct _ddebug *desc, enum drm_debug_category category, const char *format, ...) { }
void __drm_printfn_debug(struct drm_printer *p, struct va_format *vaf) { }
void __i915_printk(struct drm_i915_private *dev_priv, const char *level, const char *fmt, ...)
{
    char line[192]; va_list ap; va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    ciuki_i915_log("[i915] %s", line);
}
