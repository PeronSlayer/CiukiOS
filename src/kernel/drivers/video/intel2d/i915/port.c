/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 1: the Linux kernel services of include/ciuki_i915_linux.h
 * for the unmodified Linux v6.1.100 i915 and intel-gtt units (build.py).
 * Semantics follow Linux v6.1.100; differences are stated next to each item
 * and in docs/design/f7-family-intel-gen2-gen3.md ("Linux service layer").
 * One port call runs at a time (ciuki_i915_enter/leave), so the services
 * keep no locks. Hardware access goes through the owner's lease. */
#include "port.h"

struct i915_port *ciuki_i915_current;
struct task_struct ciuki_i915_task = { .pid = 1, .comm = "ciuki-i915" };
volatile unsigned long jiffies;
static struct workqueue_struct ciuki_wq;
struct workqueue_struct *system_wq = &ciuki_wq, *system_highpri_wq = &ciuki_wq, *system_long_wq = &ciuki_wq,
    *system_unbound_wq = &ciuki_wq, *system_freezable_wq = &ciuki_wq;
struct resource iomem_resource = { .start = 0, .end = ~(resource_size_t)0, .name = "PCI mem", .flags = IORESOURCE_MEM };
struct ww_class reservation_ww_class;
static LIST_HEAD(work_items);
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
void ciuki_i915_leave(void) { ciuki_i915_current = NULL; }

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
struct alloc_head { size_t bytes; u32 magic, pad; };
#define ALLOC_MAGIC 0x69393135u
void *ciuki_i915_alloc(size_t bytes, gfp_t gfp)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !p->io.alloc || bytes > (64u << 20)) return NULL;
    if (!bytes) return ZERO_SIZE_PTR;
    struct alloc_head *h = p->io.alloc(p->io.ctx, sizeof(*h) + bytes);
    if (!h) return NULL;
    h->bytes = bytes; h->magic = ALLOC_MAGIC; h->pad = 0;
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
    p->io.free(p->io.ctx, h);
}
struct kmem_cache *kmem_cache_create(const char *name, unsigned int size, unsigned int align, slab_flags_t flags, void (*ctor)(void *))
{
    struct kmem_cache *c = kzalloc(sizeof(*c), GFP_KERNEL);
    if (c) { c->size = size; c->name = name; }
    return c;
}
void kmem_cache_destroy(struct kmem_cache *c) { kfree(c); }

/* The window: page i is GTT entry gtt_first + i and backing page i. */
long ciuki_i915_window_alloc(u32 count)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !count || count > p->cfg.gtt_count) return -1;
    for (u32 first = 0; first + count <= p->cfg.gtt_count; first++) {
        u32 n = 0;
        while (n < count && !test_bit(first + n, p->used)) n++;
        if (n == count) {
            for (u32 i = 0; i < count; i++) set_bit(first + i, p->used);
            p->used_pages += count;
            p->stats.pages_used = p->used_pages;
            return (long)first;
        }
        first += n;
    }
    return -1;
}
void ciuki_i915_window_free(u32 first, u32 count)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || first + count > p->cfg.gtt_count) return;
    for (u32 i = 0; i < count; i++) if (test_and_clear_bit(first + i, p->used)) p->used_pages--;
    p->stats.pages_used = p->used_pages;
}
struct page *alloc_pages(gfp_t gfp, unsigned int order)
{
    struct i915_port *p = ciuki_i915_current;
    long first = p ? ciuki_i915_window_alloc(1u << order) : -1;
    if (first < 0) return NULL;
    struct page *pg = &p->pages[first];
    for (u32 i = 0; i < (1u << order); i++) {
        atomic_set(&pg[i]._refcount, 1);
        if (gfp & __GFP_ZERO) memset(pg[i].virtual, 0, PAGE_SIZE);
    }
    return pg;
}
void __free_pages(struct page *pg, unsigned int order)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !pg || pg < p->pages || pg >= p->pages + p->cfg.gtt_count) return;
    ciuki_i915_window_free((u32)(pg - p->pages), 1u << order);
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
    uintptr_t base = p ? (uintptr_t)p->cfg.pages_cpu : 0, v = (uintptr_t)a;
    if (!p || v < base || v - base >= (uintptr_t)p->cfg.gtt_count * PAGE_SIZE) return NULL;
    return &p->pages[(v - base) >> PAGE_SHIFT];
}
phys_addr_t ciuki_i915_virt_to_phys(const volatile void *a)
{
    struct page *pg = ciuki_i915_virt_to_page((const void *)a);
    return pg ? page_to_phys(pg) + offset_in_page(a) : 0;
}
struct page *ciuki_i915_pfn_to_page(unsigned long pfn)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || pfn < (p->cfg.pages_bus >> PAGE_SHIFT) || pfn - (p->cfg.pages_bus >> PAGE_SHIFT) >= p->cfg.gtt_count) return NULL;
    return &p->pages[pfn - (p->cfg.pages_bus >> PAGE_SHIFT)];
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
    if (p->fault && off == 0x2030u && v) { p->stats.refused_writes++; return; }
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
static void run_work(void)
{
    while (!list_empty(&work_items)) {
        struct work_struct *w = list_first_entry(&work_items, struct work_struct, entry);
        list_del_init(&w->entry);
        atomic_long_set(&w->data, 0);
        w->func(w);
    }
}
/* One wait step: due work runs, then the owner relaxes (the host model
 * advances); the clock is read again. */
void ciuki_i915_wait_step(void)
{
    struct i915_port *p = ciuki_i915_current;
    run_work();
    if (p && p->io.relax) p->io.relax(p->io.ctx);
    if (p) p->stats.wait_steps++;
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
    list_add_tail(&w->entry, &work_items);
}
bool ciuki_i915_cancel_work(struct work_struct *w)
{
    if (!atomic_long_read(&w->data)) return false;
    list_del_init(&w->entry);
    atomic_long_set(&w->data, 0);
    return true;
}
void ciuki_i915_flush_work(struct work_struct *w) { (void)w; run_work(); }

/* ---- xarray, idr, ida (linear tables of CIUKI_XA_SLOTS) ------------------- */
static int xa_slot(struct xarray *xa, unsigned long index)
{
    for (unsigned i = 0; i < xa->count; i++) if (xa->index[i] == index) return (int)i;
    return -1;
}
void *xa_load(struct xarray *xa, unsigned long index) { int s = xa_slot(xa, index); return s < 0 ? NULL : xa->slots[s]; }
void *xa_store(struct xarray *xa, unsigned long index, void *entry, gfp_t g)
{
    int s = xa_slot(xa, index);
    if (s >= 0) { void *old = xa->slots[s]; if (entry) xa->slots[s] = entry; else { xa->count--; xa->slots[s] = xa->slots[xa->count]; xa->index[s] = xa->index[xa->count]; } return old; }
    if (!entry) return NULL;
    if (xa->count == CIUKI_XA_SLOTS) return NULL;
    xa->index[xa->count] = index; xa->slots[xa->count++] = entry;
    return NULL;
}
void *xa_erase(struct xarray *xa, unsigned long index) { return xa_store(xa, index, NULL, 0); }
void *xa_cmpxchg(struct xarray *xa, unsigned long index, void *old, void *entry, gfp_t g)
{ void *cur = xa_load(xa, index); if (cur == old) xa_store(xa, index, entry, g); return cur; }
int xa_insert(struct xarray *xa, unsigned long index, void *entry, gfp_t g)
{
    if (xa_load(xa, index)) return -EBUSY;
    if (xa->count == CIUKI_XA_SLOTS) return -ENOMEM;
    xa_store(xa, index, entry, g); return 0;
}
int xa_alloc(struct xarray *xa, u32 *id, void *entry, struct xa_limit lim, gfp_t g)
{
    for (u64 i = lim.min; i <= lim.max; i++)
        if (!xa_load(xa, (unsigned long)i)) { if (xa_insert(xa, (unsigned long)i, entry, g)) return -ENOMEM; *id = (u32)i; return 0; }
    return -EBUSY;
}
int xa_alloc_cyclic(struct xarray *xa, u32 *id, void *entry, struct xa_limit lim, u32 *next, gfp_t g)
{ int e = xa_alloc(xa, id, entry, lim, g); if (!e) *next = *id + 1; return e; }
int xa_reserve(struct xarray *xa, unsigned long index, gfp_t g) { return 0; }
void xa_destroy(struct xarray *xa) { xa->count = 0; }
void *xa_find_ciuki(struct xarray *xa, unsigned long *index, unsigned long max)
{
    void *best = NULL; unsigned long bi = 0;
    for (unsigned i = 0; i < xa->count; i++)
        if (xa->index[i] >= *index && xa->index[i] <= max && (!best || xa->index[i] < bi)) { best = xa->slots[i]; bi = xa->index[i]; }
    if (best) *index = bi;
    return best;
}
int idr_alloc(struct idr *idr, void *ptr, int start, int end, gfp_t g)
{
    u32 id; int e = xa_alloc(&idr->idr_rt, &id, ptr, XA_LIMIT((u32)(start > (int)idr->idr_base ? start : (int)idr->idr_base), end > 0 ? (u32)end - 1 : INT_MAX), g);
    return e ? (e == -EBUSY ? -ENOSPC : e) : (int)id;
}
int idr_alloc_cyclic(struct idr *idr, void *ptr, int start, int end, gfp_t g) { return idr_alloc(idr, ptr, start, end, g); }
void *idr_find(const struct idr *idr, unsigned long id) { return xa_load((struct xarray *)&idr->idr_rt, id); }
void *idr_remove(struct idr *idr, unsigned long id) { return xa_erase(&idr->idr_rt, id); }
void *idr_replace(struct idr *idr, void *ptr, unsigned long id) { int s = xa_slot(&idr->idr_rt, id); if (s < 0) return ERR_PTR(-ENOENT); void *o = idr->idr_rt.slots[s]; idr->idr_rt.slots[s] = ptr; return o; }
void idr_destroy(struct idr *idr) { xa_destroy(&idr->idr_rt); }
void *idr_get_next(struct idr *idr, int *id) { unsigned long i = (unsigned long)*id; void *e = xa_find_ciuki(&idr->idr_rt, &i, INT_MAX); if (e) *id = (int)i; return e; }
int idr_for_each(const struct idr *idr, int (*fn)(int, void *, void *), void *data)
{
    for (unsigned i = 0; i < idr->idr_rt.count; i++) { int r = fn((int)idr->idr_rt.index[i], idr->idr_rt.slots[i], data); if (r) return r; }
    return 0;
}
int ida_alloc_range(struct ida *ida, unsigned int min, unsigned int max, gfp_t g)
{ u32 id; int e = xa_alloc(&ida->xa, &id, XA_PRESENT, XA_LIMIT(min, max), g); return e ? (e == -EBUSY ? -ENOSPC : e) : (int)id; }
void ida_free(struct ida *ida, unsigned int id) { xa_erase(&ida->xa, id); }
void ida_destroy(struct ida *ida) { xa_destroy(&ida->xa); }

/* ---- rbtree: ordered, unbalanced (the callers' order, never a different
 * result; depth is bounded by the port's few objects) ------------------------ */
static void rb_set_parent(struct rb_node *n, struct rb_node *parent) { n->__rb_parent_color = (unsigned long)parent; }
void rb_insert_color(struct rb_node *node, struct rb_root *root) { (void)node; (void)root; }
static void rb_replace_child(struct rb_node *parent, struct rb_node *old, struct rb_node *n, struct rb_root *root)
{
    if (!parent) root->rb_node = n;
    else if (parent->rb_left == old) parent->rb_left = n;
    else parent->rb_right = n;
    if (n) rb_set_parent(n, parent);
}
void rb_erase(struct rb_node *node, struct rb_root *root)
{
    struct rb_node *parent = rb_parent(node);
    if (!node->rb_left) rb_replace_child(parent, node, node->rb_right, root);
    else if (!node->rb_right) rb_replace_child(parent, node, node->rb_left, root);
    else {
        struct rb_node *s = node->rb_right;
        while (s->rb_left) s = s->rb_left;
        if (rb_parent(s) != node) {
            rb_replace_child(rb_parent(s), s, s->rb_right, root);
            s->rb_right = node->rb_right; rb_set_parent(s->rb_right, s);
        }
        rb_replace_child(parent, node, s, root);
        s->rb_left = node->rb_left; rb_set_parent(s->rb_left, s);
    }
    RB_CLEAR_NODE(node);
}
struct rb_node *rb_first(const struct rb_root *root) { struct rb_node *n = root->rb_node; if (!n) return NULL; while (n->rb_left) n = n->rb_left; return n; }
struct rb_node *rb_last(const struct rb_root *root) { struct rb_node *n = root->rb_node; if (!n) return NULL; while (n->rb_right) n = n->rb_right; return n; }
struct rb_node *rb_next(const struct rb_node *node)
{
    struct rb_node *parent;
    if (RB_EMPTY_NODE(node)) return NULL;
    if (node->rb_right) { node = node->rb_right; while (node->rb_left) node = node->rb_left; return (struct rb_node *)node; }
    while ((parent = rb_parent(node)) && node == parent->rb_right) node = parent;
    return parent;
}
struct rb_node *rb_prev(const struct rb_node *node)
{
    struct rb_node *parent;
    if (RB_EMPTY_NODE(node)) return NULL;
    if (node->rb_left) { node = node->rb_left; while (node->rb_right) node = node->rb_right; return (struct rb_node *)node; }
    while ((parent = rb_parent(node)) && node == parent->rb_left) node = parent;
    return parent;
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
