/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: implementations of the Linux services declared in
 * include/ciuki_vmwgfx_linux.h and of the DRM core entry points the
 * unmodified vmwgfx transport units call outside the compiled set
 * (drm_print.c's __drm_err/___drm_dbg/drm_printf, the dma-buf export
 * refusals). Semantics follow Linux v6.1.100; each difference is stated
 * next to the item and in docs/design/f7-family-vmware-svga3d.md (fx-svga).
 * Freestanding: only memcpy/memset/memmove/memcmp/strlen from the platform. */
#include "port.h"
#include <linux/dma-buf.h>
#include <linux/seq_file.h>

struct ciuki_vmw_port *ciuki_vmw_current;
struct task_struct ciuki_vmw_task = { 1, TASK_RUNNING, "vmwgfx" };

void ciuki_vmw_enter(struct ciuki_vmw_port *p)
{
    ciuki_vmw_current = p;
    ciuki_vmw_task.state = TASK_RUNNING;
}

void ciuki_vmw_leave(void)
{
    if (ciuki_vmw_current) ciuki_vmw_current->bug_armed = 0;
    ciuki_vmw_current = NULL;
}

/* ---- formatting: lib/vsprintf.c subset for log lines -------------------- */
struct fmt_out { char *buf; size_t size, len; };
static void put(struct fmt_out *o, char c)
{
    if (o->len + 1 < o->size) o->buf[o->len] = c;
    o->len++;
}
static void put_num(struct fmt_out *o, u64 v, unsigned base, int upper, int width, int zero, int neg)
{
    char tmp[24];
    int n = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do { u32 r; v = ciuki_vmw_div64(v, base, &r); tmp[n++] = digits[r]; } while (v && n < 22);
    if (neg) tmp[n++] = '-';
    while (n < width && n < 23) tmp[n++] = zero && !neg ? '0' : ' ';
    while (n) put(o, tmp[--n]);
}
int ciuki_vmw_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct fmt_out o = {buf, size, 0};
    for (const char *f = fmt; *f; f++) {
        if (*f != '%') { put(&o, *f); continue; }
        f++;
        int zero = 0, width = 0, lng = 0;
        while (*f == '-' || *f == '+' || *f == ' ' || *f == '#') f++;
        if (*f == '0') { zero = 1; f++; }
        if (*f == '*') { width = va_arg(ap, int); f++; }
        while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') { f++; if (*f == '*') { (void)va_arg(ap, int); f++; } while (*f >= '0' && *f <= '9') f++; }
        for (;; f++) {
            if (*f == 'l') lng++;
            else if (*f == 'z' || *f == 't') lng = sizeof(size_t) == 8 ? 2 : 1;
            else if (*f != 'h') break;
        }
        switch (*f) {
        case 'd': case 'i': {
            s64 v = lng >= 2 ? va_arg(ap, s64) : lng ? (s64)va_arg(ap, long) : (s64)va_arg(ap, int);
            put_num(&o, v < 0 ? (u64)0 - (u64)v : (u64)v, 10, 0, width, zero, v < 0);
            break;
        }
        case 'u': case 'x': case 'X': {
            u64 v = lng >= 2 ? va_arg(ap, u64) : lng ? (u64)va_arg(ap, unsigned long) : (u64)va_arg(ap, unsigned int);
            put_num(&o, v, *f == 'u' ? 10 : 16, *f == 'X', width, zero, 0);
            break;
        }
        case 'p': {
            const void *v = va_arg(ap, const void *);
            if (f[1] == 'a' && v) { f++; put(&o, '0'); put(&o, 'x'); put_num(&o, *(const phys_addr_t *)v, 16, 0, (int)sizeof(phys_addr_t) * 2, 1, 0); }
            else { while (f[1] >= 'a' && f[1] <= 'z') f++; put_num(&o, (uintptr_t)v, 16, 0, (int)sizeof(void *) * 2, 1, 0); }
            break;
        }
        case 'c': put(&o, (char)va_arg(ap, int)); break;
        case 's': { const char *s = va_arg(ap, const char *); if (!s) s = "(null)"; while (*s) put(&o, *s++); break; }
        case '%': put(&o, '%'); break;
        case 0: f--; break;
        default: put(&o, '%'); put(&o, *f); break;
        }
    }
    if (size) buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}

int ciuki_vmw_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = ciuki_vmw_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

size_t ciuki_vmw_strscpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    if (!n) return 0;
    for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
    return i;
}

void ciuki_vmw_log(const char *line)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (p && p->io.log) p->io.log(p->io.ctx, line);
}

/* printk: the KERN_ level prefix is dropped; debug lines are not logged. */
static void vlog(const char *level, const char *prefix, const char *fmt, va_list ap)
{
    char line[192];
    size_t at = 0;
    if (level && level[0] == KERN_SOH[0] && level[1] == '7') return;
    if (prefix) at = ciuki_vmw_strscpy(line, prefix, sizeof(line));
    ciuki_vmw_vsnprintf(line + at, sizeof(line) - at, fmt, ap);
    char *s = line;
    while (s[0] == KERN_SOH[0] && s[1]) {
        if (s[1] == '7') return;
        s += 2;
    }
    size_t n = strlen(s);
    while (n && s[n - 1] == '\n') s[--n] = 0;
    ciuki_vmw_log(s);
}

int _printk(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog(NULL, NULL, fmt, ap);
    va_end(ap);
    return 0;
}

void ciuki_vmw_dev_printk(const char *level, const struct device *dev, const char *fmt, ...)
{
    va_list ap;
    (void)dev;
    va_start(ap, fmt);
    vlog(level, "vmwgfx: ", fmt, ap);
    va_end(ap);
}

/* drm_print.c (Linux v6.1.100): __drm_err prints "[drm:<caller>] *ERROR* ";
 * the caller name is not available here. ___drm_dbg is off (drm.debug=0). */
void __drm_err(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog(NULL, "[drm] *ERROR* ", fmt, ap);
    va_end(ap);
}

void ___drm_dbg(struct _ddebug *desc, enum drm_debug_category category, const char *fmt, ...)
{
    (void)desc; (void)category; (void)fmt;
}

void drm_printf(struct drm_printer *pr, const char *fmt, ...)
{
    va_list ap;
    (void)pr;
    va_start(ap, fmt);
    vlog(NULL, NULL, fmt, ap);
    va_end(ap);
}

/* No debugfs: nothing ever creates a seq_file. */
void seq_printf(struct seq_file *m, const char *fmt, ...)
{
    (void)m; (void)fmt;
}

/* ---- BUG/WARN ----------------------------------------------------------- */
void ciuki_vmw_mark_lost(const char *why)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p) return;
    if (!p->fault) {
        ciuki_vmw_strscpy(p->fault_text, why, sizeof(p->fault_text));
        p->fault = p->fault_text;
        ciuki_vmw_log(p->fault_text);
    }
    p->lost = true;
}

void ciuki_vmw_bug(const char *file, int line)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    char text[96];
    const char *base = file;
    for (const char *s = file; *s; s++) if (*s == '/') base = s + 1;
    ciuki_vmw_snprintf(text, sizeof(text), "vmwgfx: BUG at %s:%d, port quarantined", base, line);
    ciuki_vmw_mark_lost(text);
    if (p && p->bug_armed) {
        p->bug_armed = 0;
        __builtin_longjmp(p->bug_frame, 1);
    }
    /* Reached only outside every seam entry point, which the port's design
     * excludes (all upstream code runs inside one). Stop here without a
     * kernel panic: spin on wait steps would hide the defect, so trap is the
     * last resort of a broken invariant in the glue itself. */
    __builtin_trap();
}

int ciuki_vmw_warn(const char *file, int line)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    const char *base = file;
    for (const char *s = file; *s; s++) if (*s == '/') base = s + 1;
    if (p) p->warnings++;
    char text[96];
    ciuki_vmw_snprintf(text, sizeof(text), "vmwgfx: WARNING at %s:%d", base, line);
    ciuki_vmw_log(text);
    return 1;
}

/* ---- 64-bit division (no libgcc in the kernel) ------------------------- */
u64 ciuki_vmw_div64_64(u64 n, u64 d, u64 *rem)
{
    u64 q = 0, r = 0;
    if (!d) { *rem = 0; return ~0ULL; }
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1ULL << i; }
    }
    *rem = r;
    return q;
}

u64 ciuki_vmw_div64(u64 n, u32 d, u32 *rem)
{
    u64 r;
    u64 q = ciuki_vmw_div64_64(n, d, &r);
    *rem = (u32)r;
    return q;
}

/* ---- kernel heap ---------------------------------------------------------
 * kmalloc and vmalloc both come from the owner's allocator with a size
 * header (ksize/krealloc). __GFP_ZERO zeroes; GFP flags otherwise do not
 * change the result (the owner never sleeps in alloc). */
#define HEAP_MAGIC 0x76776d6bu
/* 16 bytes on i686 and on the host, so a 16-byte aligned owner block keeps
 * kmalloc's alignment guarantee (ARCH_KMALLOC_MINALIGN is 8 on x86). */
struct heap_head { size_t size; u32 magic; u32 pad[sizeof(size_t) == 8 ? 1 : 2]; };
_Static_assert(sizeof(struct heap_head) == 16, "kmalloc header keeps 16-byte alignment");

void *ciuki_vmw_kmalloc(size_t n, gfp_t flags)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p || !p->io.alloc || n > (size_t)INT_MAX) return NULL;
    struct heap_head *h = p->io.alloc(p->io.ctx, sizeof(*h) + (n ? n : 1));
    if (!h) return NULL;
    h->magic = HEAP_MAGIC; h->size = n;
    p->heap_bytes += n;
    if (flags & __GFP_ZERO) memset(h + 1, 0, n);
    return h + 1;
}

void ciuki_vmw_kfree(const void *ptr)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (ZERO_OR_NULL_PTR(ptr) || !p) return;
    struct heap_head *h = (struct heap_head *)ptr - 1;
    if (h->magic != HEAP_MAGIC) { ciuki_vmw_warn(__FILE__, __LINE__); return; }
    h->magic = 0;
    p->heap_bytes -= h->size;
    p->io.free(p->io.ctx, h);
}

size_t ciuki_vmw_ksize(const void *ptr)
{
    if (ZERO_OR_NULL_PTR(ptr)) return 0;
    return ((const struct heap_head *)ptr - 1)->size;
}

void *ciuki_vmw_krealloc(const void *ptr, size_t n, gfp_t flags)
{
    size_t old = ciuki_vmw_ksize(ptr);
    if (ptr && n <= old) return (void *)ptr;
    void *d = ciuki_vmw_kmalloc(n, flags);
    if (d && ptr) { memcpy(d, ptr, old); ciuki_vmw_kfree(ptr); }
    return d;
}

struct kmem_cache *ciuki_vmw_kmem_cache_create(const char *name, size_t size)
{
    struct kmem_cache *c = ciuki_vmw_kmalloc(sizeof(*c), GFP_KERNEL);
    if (c) { c->size = size; c->name = name; }
    return c;
}

/* ---- coherent DMA memory -------------------------------------------------
 * dma_alloc_coherent: pinned, contiguous, zeroed (as Linux since v5.0),
 * charged against the owner's ram_budget. The bus address is what the SVGA
 * device is given (SVGA_REG_COMMAND_HIGH/LOW, SVGACBHeader.ptr.pa). */
struct dma_head { u32 magic; size_t bytes; dma_addr_t bus; };
void *ciuki_vmw_dma_alloc_coherent(struct device *dev, size_t n, dma_addr_t *handle, gfp_t flags)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    (void)dev; (void)flags;
    if (!p || !p->io.dma_alloc || !n) return NULL;
    size_t bytes = PAGE_ALIGN(n);
    if (bytes < n || p->dma_bytes + bytes > p->cfg.ram_budget) return NULL;
    uint64_t bus = 0;
    void *v = p->io.dma_alloc(p->io.ctx, bytes, &bus);
    if (!v) return NULL;
    if (bus > (uint64_t)(dma_addr_t)~0ULL || (bus & (PAGE_SIZE - 1))) {
        p->io.dma_free(p->io.ctx, v, bytes, bus);
        return NULL;
    }
    memset(v, 0, bytes);
    p->dma_bytes += bytes;
    *handle = (dma_addr_t)bus;
    return v;
}

/* After a lost device no DMA memory goes back to the owner: the device may
 * still read or write it (vmw_cmdbuf_remove_pool frees the pool even when
 * vmw_cmdbuf_idle failed). The pages stay charged and are reported. */
void ciuki_vmw_dma_free_coherent(struct device *dev, size_t n, void *v, dma_addr_t handle)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    (void)dev;
    if (!p || !v) return;
    if (p->lost) { p->dma_retained += PAGE_ALIGN(n); return; }
    size_t bytes = PAGE_ALIGN(n);
    p->dma_bytes -= bytes;
    p->io.dma_free(p->io.ctx, v, bytes, handle);
}

/* dma_pool (mm/dmapool.c of Linux v6.1.100): blocks of `size` rounded up to
 * `align`, carved from `allocation`-byte coherent chunks, never crossing
 * `boundary`; a free block keeps the offset of the next free block in its
 * first word. chunk_init is pool_initialise_page (dmapool.c:203-217),
 * including its `>=` test that leaves the block ending exactly on a
 * boundary unused. */
struct dma_chunk { struct dma_chunk *next; u8 *vaddr; dma_addr_t dma; unsigned in_use, offset; };
struct dma_pool { size_t size, allocation, boundary; const char *name; struct dma_chunk *chunks; };

struct dma_pool *ciuki_vmw_dma_pool_create(const char *name, struct device *dev, size_t size, size_t align, size_t boundary)
{
    (void)dev;
    if (!align) align = 1;
    if (!is_power_of_2(align) || !size) return NULL;
    if (size < 4) size = 4;
    size = ALIGN(size, align);
    size_t allocation = max_t(size_t, size, PAGE_SIZE);
    if (!boundary) boundary = allocation;
    else if (boundary < size || !is_power_of_2(boundary)) return NULL;
    struct dma_pool *pool = ciuki_vmw_kmalloc(sizeof(*pool), GFP_KERNEL | __GFP_ZERO);
    if (!pool) return NULL;
    pool->size = size; pool->allocation = allocation; pool->boundary = boundary; pool->name = name;
    return pool;
}

static void chunk_init(struct dma_pool *pool, struct dma_chunk *c)
{
    unsigned offset = 0, next_boundary = (unsigned)pool->boundary;
    do {
        unsigned next = offset + (unsigned)pool->size;
        if (next + pool->size >= next_boundary) {
            next = next_boundary;
            next_boundary += (unsigned)pool->boundary;
        }
        *(unsigned *)(c->vaddr + offset) = next;
        offset = next;
    } while (offset < pool->allocation);
}

void *ciuki_vmw_dma_pool_alloc(struct dma_pool *pool, gfp_t flags, dma_addr_t *handle)
{
    struct dma_chunk *c;
    for (c = pool->chunks; c; c = c->next)
        if (c->offset < pool->allocation) break;
    if (!c) {
        c = ciuki_vmw_kmalloc(sizeof(*c), GFP_KERNEL | __GFP_ZERO);
        if (!c) return NULL;
        c->vaddr = ciuki_vmw_dma_alloc_coherent(NULL, pool->allocation, &c->dma, flags);
        if (!c->vaddr) { ciuki_vmw_kfree(c); return NULL; }
        chunk_init(pool, c);
        c->next = pool->chunks; pool->chunks = c;
    }
    unsigned offset = c->offset;
    u8 *block = c->vaddr + offset;
    c->offset = *(unsigned *)block;
    c->in_use++;
    *handle = c->dma + offset;
    if (flags & __GFP_ZERO) memset(block, 0, pool->size);
    return block;
}

void ciuki_vmw_dma_pool_free(struct dma_pool *pool, void *vaddr, dma_addr_t dma)
{
    for (struct dma_chunk *c = pool->chunks; c; c = c->next) {
        u8 *b = vaddr;
        if (b < c->vaddr || b >= c->vaddr + pool->allocation) continue;
        unsigned offset = (unsigned)(b - c->vaddr);
        if (c->dma + offset != dma || !c->in_use) { ciuki_vmw_warn(__FILE__, __LINE__); return; }
        *(unsigned *)b = c->offset;
        c->offset = offset;
        c->in_use--;
        return;
    }
    ciuki_vmw_warn(__FILE__, __LINE__);
}

/* Chunks still in use stay allocated (the device may still read them), as
 * Linux's dma_pool_destroy leaks a busy page after its warning. */
void ciuki_vmw_dma_pool_destroy(struct dma_pool *pool)
{
    if (!pool) return;
    struct dma_chunk *c = pool->chunks;
    while (c) {
        struct dma_chunk *next = c->next;
        if (c->in_use) ciuki_vmw_warn(__FILE__, __LINE__);
        else { ciuki_vmw_dma_free_coherent(NULL, pool->allocation, c->vaddr, c->dma); ciuki_vmw_kfree(c); }
        c = next;
    }
    ciuki_vmw_kfree(pool);
}

/* ---- idr (lib/idr.c semantics: lowest free id in [start, end)) ---------- */
void ciuki_vmw_idr_init_base(struct idr *idr, unsigned int base)
{
    idr->slots = NULL; idr->size = 0; idr->base = base; idr->next = 0;
}

int ciuki_vmw_idr_alloc(struct idr *idr, void *ptr, int start, int end, gfp_t flags)
{
    unsigned lo = (unsigned)max_t(int, start, (int)idr->base);
    unsigned hi = end <= 0 ? (unsigned)INT_MAX : (unsigned)end;
    if (start < 0 || lo >= hi) return -ENOSPC;
    unsigned i = lo - idr->base;
    for (; i < idr->size && idr->slots[i]; i++) ;
    if (i + idr->base >= hi) return -ENOSPC;
    if (i >= idr->size) {
        unsigned size = idr->size ? idr->size * 2 : 16;
        while (size <= i) size *= 2;
        void **slots = ciuki_vmw_kmalloc(size * sizeof(void *), flags | __GFP_ZERO);
        if (!slots) return -ENOMEM;
        if (idr->slots) { memcpy(slots, idr->slots, idr->size * sizeof(void *)); ciuki_vmw_kfree(idr->slots); }
        idr->slots = slots; idr->size = size;
    }
    idr->slots[i] = ptr;
    return (int)(i + idr->base);
}

void *ciuki_vmw_idr_find(const struct idr *idr, unsigned long id)
{
    if (id < idr->base || id - idr->base >= idr->size) return NULL;
    return idr->slots[id - idr->base];
}

void *ciuki_vmw_idr_remove(struct idr *idr, unsigned long id)
{
    void *p = ciuki_vmw_idr_find(idr, id);
    if (p) idr->slots[id - idr->base] = NULL;
    return p;
}

void *ciuki_vmw_idr_replace(struct idr *idr, void *ptr, unsigned long id)
{
    void *p = ciuki_vmw_idr_find(idr, id);
    if (!p) return ERR_PTR(-ENOENT);
    idr->slots[id - idr->base] = ptr;
    return p;
}

bool ciuki_vmw_idr_empty(const struct idr *idr)
{
    for (unsigned i = 0; i < idr->size; i++) if (idr->slots[i]) return false;
    return true;
}

void ciuki_vmw_idr_destroy(struct idr *idr)
{
    ciuki_vmw_kfree(idr->slots);
    idr->slots = NULL; idr->size = 0;
}

/* ---- SVGA I/O ports ------------------------------------------------------ */
u32 ciuki_vmw_inl(unsigned long port)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p || port < p->cfg.io_base || port - p->cfg.io_base >= 16) { ciuki_vmw_warn(__FILE__, __LINE__); return 0; }
    return p->io.port_read(p->io.ctx, (u32)port);
}

void ciuki_vmw_outl(u32 value, unsigned long port)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p || port < p->cfg.io_base || port - p->cfg.io_base >= 16) { ciuki_vmw_warn(__FILE__, __LINE__); return; }
    p->io.port_write(p->io.ctx, (u32)port, value);
}

/* ---- time and waiting ---------------------------------------------------- */
u64 ciuki_vmw_now_ns(void)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    return p && p->io.now_ns ? p->io.now_ns(p->io.ctx) : 0;
}

unsigned long ciuki_vmw_jiffies(void)
{
    u32 rem;
    return (unsigned long)ciuki_vmw_div64(ciuki_vmw_now_ns(), 1000000u, &rem);
}

void ciuki_vmw_udelay(unsigned long us)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (p && p->io.delay_us) p->io.delay_us(p->io.ctx, (unsigned)us);
}

bool ciuki_vmw_is_lost(void) { return ciuki_vmw_current && ciuki_vmw_current->lost; }

/* The device-lockup bound of untimed waits: vmw_cmdbuf_idle's 10 s. */
long ciuki_vmw_wait_limit(void) { return 10 * HZ; }

/* One wait step: the owner lets the device progress (host: the model runs
 * and its clock advances), then a pending interrupt reaches the upstream
 * handler pair and due work runs. Nested steps (a wait inside the IRQ
 * thread or a work item) only let the device progress. */
void ciuki_vmw_wait_step(void)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p) return;
    p->wait_steps++;
    if (p->io.step) p->io.step(p->io.ctx);
    if (p->in_step) return;
    p->in_step++;
    (void)ciuki_vmw_deliver_irq();
    ciuki_vmw_run_works();
    p->in_step--;
}

long ciuki_vmw_schedule_timeout(long t)
{
    if (t == MAX_SCHEDULE_TIMEOUT) t = ciuki_vmw_wait_limit();
    if (t <= 0) { ciuki_vmw_wait_step(); current->state = TASK_RUNNING; return 0; }
    unsigned long end = jiffies + (unsigned long)t;
    if (current->state == TASK_RUNNING) {
        ciuki_vmw_wait_step();
        long left = (long)(end - jiffies);
        return left > 0 ? left : 1;
    }
    for (;;) {
        ciuki_vmw_wait_step();
        if (current->state == TASK_RUNNING) {
            long left = (long)(end - jiffies);
            return left > 0 ? left : 1;
        }
        if (time_after_eq(jiffies, end)) break;
        if (ciuki_vmw_current && ciuki_vmw_current->lost) break;
    }
    current->state = TASK_RUNNING;
    return 0;
}

/* ---- deferred work ---------------------------------------------------------- */
bool ciuki_vmw_queue_work(struct work_struct *w, unsigned long delay)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p || w->pending) return false;
    if (p->nworks >= CIUKI_VMW_WORKS) { ciuki_vmw_warn(__FILE__, __LINE__); return false; }
    w->pending = 1;
    p->work_due[p->nworks] = jiffies + delay;
    p->works[p->nworks++] = w;
    return true;
}

bool ciuki_vmw_cancel_work(struct work_struct *w)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p || !w->pending) return false;
    for (unsigned i = 0; i < p->nworks; i++) if (p->works[i] == w) {
        for (unsigned j = i + 1; j < p->nworks; j++) { p->works[j - 1] = p->works[j]; p->work_due[j - 1] = p->work_due[j]; }
        p->nworks--;
        break;
    }
    w->pending = 0;
    return true;
}

void ciuki_vmw_run_works(void)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p) return;
    for (unsigned i = 0; i < p->nworks; ) {
        if (time_before(jiffies, p->work_due[i])) { i++; continue; }
        struct work_struct *w = p->works[i];
        for (unsigned j = i + 1; j < p->nworks; j++) { p->works[j - 1] = p->works[j]; p->work_due[j - 1] = p->work_due[j]; }
        p->nworks--;
        w->pending = 0;
        p->work_runs++;
        w->func(w);
        i = 0;
    }
}

void ciuki_vmw_flush_work(struct work_struct *w)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p || !w->pending) return;
    ciuki_vmw_cancel_work(w);
    p->work_runs++;
    w->func(w);
}

/* ---- interrupts --------------------------------------------------------------
 * pci_alloc_irq_vectors: one legacy INTx vector, the owner's PCI line (the
 * SVGA II device has no MSI capability in the hosts the port targets; Linux
 * falls back to INTx the same way). request_threaded_irq records the
 * original vmw_irq_handler/vmw_thread_fn pair and asks the owner to wire the
 * line when it can (vmw_port_io.irq_attach); without that the pair is
 * polled at wait points. */
int ciuki_vmw_pci_alloc_irq_vectors(struct pci_dev *dev, unsigned int min_vecs, unsigned int max_vecs, unsigned int flags)
{
    (void)max_vecs;
    if (!(flags & PCI_IRQ_LEGACY) || min_vecs > 1 || !dev->irq || dev->irq > 255) return -ENOSPC;
    return 1;
}

void ciuki_vmw_pci_free_irq_vectors(struct pci_dev *dev) { (void)dev; }

int ciuki_vmw_pci_irq_vector(struct pci_dev *dev, unsigned int nr)
{
    return nr == 0 && dev->irq ? (int)dev->irq : -EINVAL;
}

int ciuki_vmw_request_threaded_irq(unsigned int irq, irq_handler_t handler, irq_handler_t thread, unsigned long flags, const char *name, void *cookie)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    (void)flags; (void)name;
    if (!p || p->irq_registered || !handler) return -EBUSY;
    p->irq_handler = handler; p->irq_thread = thread; p->irq_cookie = cookie; p->irq_line = irq;
    p->irq_registered = true;
    p->irq_attached = false;
    if (p->io.irq_attach) {
        int e = p->io.irq_attach(p->io.ctx, irq);
        if (e) { p->irq_registered = false; return e; }
        p->irq_attached = true;
    }
    return 0;
}

void ciuki_vmw_free_irq(unsigned int irq, void *cookie)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p || !p->irq_registered || irq != p->irq_line || cookie != p->irq_cookie) { ciuki_vmw_warn(__FILE__, __LINE__); return; }
    if (p->irq_attached && p->io.irq_detach) p->io.irq_detach(p->io.ctx, irq);
    p->irq_registered = p->irq_attached = false;
    p->irq_handler = p->irq_thread = NULL;
}

int ciuki_vmw_deliver_irq(void)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    if (!p || !p->irq_registered) return 0;
    irqreturn_t r = IRQ_NONE;
    if (!p->irq_attached) {
        r = p->irq_handler((int)p->irq_line, p->irq_cookie);
        if (r != IRQ_NONE) p->irqs++;
    }
    bool raised = __atomic_exchange_n(&p->irq_raised, 0, __ATOMIC_SEQ_CST) != 0;
    if ((raised || r == IRQ_WAKE_THREAD) && p->irq_thread) {
        p->irq_threads++;
        (void)p->irq_thread((int)p->irq_line, p->irq_cookie);
        return 1;
    }
    return r != IRQ_NONE;
}

/* ---- dma-buf: no cross-process buffer sharing in CiukiOS ------------------- */
struct dma_buf *dma_buf_export(const struct dma_buf_export_info *info)
{
    (void)info;
    return ERR_PTR(-ENOSYS);
}

int dma_buf_fd(struct dma_buf *buf, int flags)
{
    (void)buf; (void)flags;
    return -ENOSYS;
}

struct dma_buf *dma_buf_get(int fd)
{
    (void)fd;
    return ERR_PTR(-EBADF);
}

void dma_buf_put(struct dma_buf *buf)
{
    (void)buf;
    ciuki_vmw_warn(__FILE__, __LINE__);
}
