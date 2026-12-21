/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the Linux v6.1.100 kernel services of the shared DRM
 * layer (declared in include/ciuki_linuxdrm.h; semantics and the CiukiOS
 * differences are stated there and in docs/design/gpu-platform-complete.md
 * sections 4 and 6). Freestanding: only the platform of linuxdrm.h. */
#include "port.h"
#include <linux/list.h>
#include <linux/dma-fence.h>

struct ldrm_state ldrm;
static struct work_struct *running_work;

/* ---- entry frames, BUG, WARN, hung waits --------------------------------- */
int ldrm_enter(struct ldrm_frame *f, struct linuxdrm_device *dev)
{
    if (!ldrm.initialised) return -ENODEV;
    if (dev && dev->quarantined) return -EIO;
    memset(f, 0, sizeof(*f));
    struct linuxdrm_device *owner = dev ? dev : ldrm.bound;
    if (!ldrm.frame && !ldrm.owner_operation && !ldrm.in_irq && owner && owner->owner.operation_begin) {
        ldrm.owner_operation = 1;
        int e = owner->owner.operation_begin(owner->owner.operation_ctx);
        if (e) { ldrm.owner_operation = 0; return e; }
        f->operation_end = owner->owner.operation_end;
        f->operation_ctx = owner->owner.operation_ctx;
    }
    f->outer = ldrm.frame;
    f->callbacks = ldrm.callbacks;
    f->running_work = running_work;
    f->device = dev;
    f->locks = ldrm.nlocks;
    f->rcu_nesting = ldrm.rcu_nesting;
    f->user = ldrm.user;
    f->arg_user = ldrm.arg_user;
    f->arg_kernel = ldrm.arg_kernel;
    f->arg_bytes = ldrm.arg_bytes;
    ldrm.frame = f;
    ldrm.stats.operations++;
    return 0;
}

static void restore_window(const struct ldrm_frame *f)
{
    ldrm.user = f->user;
    ldrm.arg_user = f->arg_user;
    ldrm.arg_kernel = f->arg_kernel;
    ldrm.arg_bytes = f->arg_bytes;
}

static void run_rcu_callbacks(void);

void ldrm_leave_quiet(struct ldrm_frame *f)
{ restore_window(f); ldrm.frame=f->outer; }

void ldrm_leave(struct ldrm_frame *f)
{
    restore_window(f);
    if (f->irq) {
        /* The end of an interrupt frame: the irq work it queued runs now
         * (kernel/irq_work.c's self-interrupt), in interrupt context;
         * timers, work items and RCU callbacks wait for the thread. */
        if (ldrm.nlocks == f->locks) ldrm_run_irq_work_now();
        ldrm.frame = f->outer;
        return;
    }
    ldrm.frame = f->outer;
    if (!ldrm.frame) {
        /* The operation is over: a grace period, and no lock is held. */
        if (!ldrm.bound || (!ldrm.bound->quarantined && !ldrm.bound->owner_lost)) ldrm_run_deferred();
        run_rcu_callbacks();
    }
    if (f->operation_end) {
        f->operation_end(f->operation_ctx, 0);
        ldrm.owner_operation = 0;
    }
}

/* After an unwind: the locks the unwound code took are released, the RCU
 * nesting and the call window restored; the device stays quarantined and
 * keeps every allocation (doc section 6). */
int ldrm_unwound(struct ldrm_frame *f)
{
    while (ldrm.nlocks > f->locks) {
        struct spinlock *l = ldrm.locks[--ldrm.nlocks];
        if (l) l->held = 0;
    }
    ldrm.rcu_nesting = f->rcu_nesting;
    ldrm.callbacks = f->callbacks;
    running_work = f->running_work;
    int reason = f->reason ? f->reason : -EIO;
    restore_window(f);
    ldrm.frame = f->outer;
    if (f->irq) {
        /* The interrupted thread's own state stays as it was. */
        ldrm.running_deferred = f->saved_running_deferred;
        ldrm.running_irq_work = f->saved_running_irq_work;
        return reason;
    }
    ldrm.running_deferred = 0;
    ldrm.running_irq_work = 0;
    if (!ldrm.frame) run_rcu_callbacks();
    if (f->operation_end) {
        f->operation_end(f->operation_ctx, reason);
        ldrm.owner_operation = 0;
    }
    return reason;
}

static void quarantine(int reason, const char *file, int line, const char *what)
{
    struct ldrm_frame *f = ldrm.frame;
    struct linuxdrm_device *dev = f && f->device ? f->device : ldrm.bound;
    if (dev) dev->held=0; /* permanent quarantine supersedes reversible exclusion */
    if (dev && !dev->quarantined) { dev->quarantined = 1; ldrm.stats.quarantined++; }
    const char *base = file;
    for (const char *p = file; *p; p++) if (*p == '/') base = p + 1;
    ldrm_snprintf(ldrm.stats.last_bug, sizeof(ldrm.stats.last_bug), "%s %s:%d", what, base, line);
    ldrm_record("[linuxdrm] %s at %s:%d: device quarantined (%d)", what, base, line, reason);
}

static void __attribute__((noreturn)) unwind(int reason)
{
    struct ldrm_frame *f = ldrm.frame;
    if (!f) {
        /* Unreachable by construction: every seam function and the
         * layer's own initialisation enter a frame before running Linux
         * code. */
        ldrm_record("[linuxdrm] BUG outside an entry frame");
        __builtin_trap();
    }
    f->reason = reason;
    __builtin_longjmp(f->jmp, 1);
}

void ldrm_bug(const char *file, int line)
{
    ldrm.stats.bugs++;
    quarantine(-EIO, file, line, "BUG");
    unwind(-EIO);
}

void ldrm_hang(const char *file, int line)
{
    ldrm.stats.hangs++;
    quarantine(-ETIMEDOUT, file, line, "hung wait");
    unwind(-ETIMEDOUT);
}

int ldrm_io_fault(const char *reason)
{
    quarantine(-EIO, "device_io", 0, reason ? reason : "I/O fault");
    if (ldrm.frame) unwind(-EIO);
    return -EIO;
}

int ldrm_warn(const char *file, int line, const char *what)
{
    const char *base = file;
    for (const char *p = file; *p; p++) if (*p == '/') base = p + 1;
    ldrm.stats.warns++;
    ldrm_record("[linuxdrm] WARN %s at %s:%d", what, base, line);
    return 1;
}

void ldrm_refcount_warn(refcount_t *r, const char *what)
{
    /* lib/refcount.c refcount_warn_saturate: saturate, warn, never wrap. */
    atomic_set(&r->refs, REFCOUNT_SATURATED);
    ldrm.stats.warns++;
    ldrm_record("[linuxdrm] refcount_t: %s", what);
}

/* ---- records (printk) ---------------------------------------------------- */
static void emit(const char *line)
{
    if (ldrm.stats.records >= LDRM_RECORDS) { ldrm.stats.records_dropped++; return; }
    ldrm.stats.records++;
    if (ldrm.platform && ldrm.platform->log) ldrm.platform->log(ldrm.platform->ctx, line);
}

void ldrm_record(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    ldrm_vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    emit(line);
}

/* One record line: long enough for the longest single-line diagnostics of
 * the ported modules (chrome9's ~420-character engine teardown counters);
 * Linux 6.1.100 keeps LOG_LINE_MAX = CONSOLE_LOG_MAX (1024) - PREFIX_MAX
 * (32 or 48) bytes per record (kernel/printk/printk.c). */
#define LDRM_LINE 512
int ldrm_vprintk(const char *fmt, va_list ap)
{
    char line[LDRM_LINE];
    /* KERN_<LEVEL> prefixes are SOH + one character (linux/kern_levels.h). */
    while (fmt[0] == '\001' && fmt[1]) fmt += 2;
    int n = ldrm_vsnprintf(line, sizeof(line), fmt, ap);
    size_t len = strlen(line);
    while (len && line[len - 1] == '\n') line[--len] = 0;
    if (len) emit(line);
    return n;
}

int ldrm_printk(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = ldrm_vprintk(fmt, ap);
    va_end(ap);
    return n;
}

void ldrm_dev_printk(const struct device *d, const char *level, const char *fmt, ...)
{
    /* "name: body" formatted into the one line buffer (no second frame) */
    char line[LDRM_LINE];
    va_list ap;
    (void)level;
    int n = ldrm_snprintf(line, sizeof(line), "%s: ", dev_name(d));
    if (n < 0 || n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
    va_start(ap, fmt);
    ldrm_vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, ap);
    va_end(ap);
    size_t len = strlen(line);
    while (len && line[len - 1] == '\n') line[--len] = 0;
    if (len) emit(line);
}

/* ---- vsnprintf (lib/vsprintf.c subset: the conversions DRM code uses) ---- */
struct out { char *buf; size_t size, len; };
static void put(struct out *o, char c) { if (o->len + 1 < o->size) o->buf[o->len] = c; o->len++; }
static void put_str(struct out *o, const char *s, int width, int precision, int left)
{
    size_t n = 0;
    if (!s) s = "(null)";
    while (s[n] && (precision < 0 || (int)n < precision)) n++;
    if (!left) for (int i = (int)n; i < width; i++) put(o, ' ');
    for (size_t i = 0; i < n; i++) put(o, s[i]);
    if (left) for (int i = (int)n; i < width; i++) put(o, ' ');
}
static void put_num(struct out *o, unsigned long long v, int negative, unsigned base, int upper,
                    int width, int precision, int left, int zero, int plus, int space, int alt)
{
    char tmp[24];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    do {
        unsigned long long q = 0, r = 0;
        /* Shift-subtract division: no 64-bit runtime helper in the layer. */
        for (int i = 63; i >= 0; i--) {
            r = (r << 1) | ((v >> i) & 1);
            if (r >= base) { r -= base; q |= 1ULL << i; }
        }
        tmp[n++] = digits[r];
        v = q;
    } while (v && n < (int)sizeof(tmp));
    int prefix = (negative || plus || space) ? 1 : 0;
    int alt_len = alt && base == 16 ? 2 : alt && base == 8 ? 1 : 0;
    int digits_len = n < precision ? precision : n;
    int total = prefix + alt_len + digits_len;
    if (!left && !(zero && precision < 0)) for (int i = total; i < width; i++) put(o, ' ');
    if (negative) put(o, '-'); else if (plus) put(o, '+'); else if (space) put(o, ' ');
    if (alt_len) { put(o, '0'); if (base == 16) put(o, upper ? 'X' : 'x'); }
    if (!left && zero && precision < 0) for (int i = total; i < width; i++) put(o, '0');
    for (int i = n; i < digits_len; i++) put(o, '0');
    while (n) put(o, tmp[--n]);
    if (left) for (int i = total; i < width; i++) put(o, ' ');
}
static void format(struct out *o, const char *fmt, va_list ap);
static void format(struct out *o, const char *fmt, va_list ap)
{
    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(o, *fmt); continue; }
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0, width = -1, precision = -1, lng = 0;
        for (;; fmt++) {
            char c = fmt[1];
            if (c == '-') left = 1; else if (c == '0') zero = 1; else if (c == '+') plus = 1;
            else if (c == ' ') space = 1; else if (c == '#') alt = 1; else break;
        }
        fmt++;
        if (*fmt == '*') { width = va_arg(ap, int); if (width < 0) { left = 1; width = -width; } fmt++; }
        else { while (*fmt >= '0' && *fmt <= '9') { width = (width < 0 ? 0 : width) * 10 + (*fmt - '0'); fmt++; } }
        if (*fmt == '.') {
            fmt++; precision = 0;
            if (*fmt == '*') { precision = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') { precision = precision * 10 + (*fmt - '0'); fmt++; }
        }
        for (;; fmt++) {
            if (*fmt == 'l') lng++;
            else if (*fmt == 'z' || *fmt == 't') lng = (sizeof(size_t) == sizeof(long long)) ? 2 : 1;
            else if (*fmt == 'h') { }
            else if (*fmt == 'L' || *fmt == 'q') lng = 2;
            else break;
        }
        char c = *fmt;
        if (!c) break;
        switch (c) {
        case '%': put(o, '%'); break;
        case 'c': put(o, (char)va_arg(ap, int)); break;
        case 's': put_str(o, va_arg(ap, const char *), width, precision, left); break;
        case 'd': case 'i': {
            long long v = lng >= 2 ? va_arg(ap, long long) : lng ? va_arg(ap, long) : va_arg(ap, int);
            put_num(o, v < 0 ? 0ULL - (unsigned long long)v : (unsigned long long)v, v < 0, 10, 0,
                    width, precision, left, zero, plus, space, 0);
            break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            unsigned long long v = lng >= 2 ? va_arg(ap, unsigned long long) : lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int);
            put_num(o, v, 0, c == 'u' ? 10 : c == 'o' ? 8 : 16, c == 'X', width, precision, left, zero, 0, 0, alt);
            break;
        }
        case 'p': {
            void *p = va_arg(ap, void *);
            if (fmt[1] == 'V') {            /* struct va_format, as vsprintf.c va_format() */
                const struct va_format *vf = p;
                va_list inner;
                va_copy(inner, *vf->va);
                format(o, vf->fmt, inner);
                va_end(inner);
                fmt++;
                break;
            }
            if (fmt[1] == 'e') {             /* %pe: an ERR_PTR as -errno */
                long e = (long)(intptr_t)p;
                put_num(o, e < 0 ? 0ULL - (unsigned long long)e : (unsigned long long)e, e < 0, 10, 0, -1, -1, 0, 0, 0, 0, 0);
                fmt++;
                break;
            }
            if (fmt[1] == 'a') {             /* %pa, %pap, %pad: vsprintf.c address_val */
                unsigned long long v;
                int digits;
                fmt++;
                if (fmt[1] == 'd') {
                    v = *(const dma_addr_t *)p;
                    digits = (int)(2 * sizeof(dma_addr_t));
                    fmt++;
                } else {
                    if (fmt[1] == 'p') fmt++;
                    v = *(const phys_addr_t *)p;
                    digits = (int)(2 * sizeof(phys_addr_t));
                }
                put(o, '0');
                put(o, 'x');
                put_num(o, v, 0, 16, 0, digits, -1, 0, 1, 0, 0, 0);
                break;
            }
            if (fmt[1] == 'h') {             /* %*ph[CDN]: vsprintf.c hex_string */
                const unsigned char *b = p;
                char sep = fmt[2] == 'C' ? ':' : fmt[2] == 'D' ? '-' : fmt[2] == 'N' ? 0 : ' ';
                int len = width > 0 ? (width < 64 ? width : 64) : 1;
                fmt += (fmt[2] == 'C' || fmt[2] == 'D' || fmt[2] == 'N') ? 2 : 1;
                if (width == 0) break;
                if (!b) { put_str(o, "(null)", -1, -1, 0); break; }
                for (int i = 0; i < len; i++) {
                    put(o, "0123456789abcdef"[b[i] >> 4]);
                    put(o, "0123456789abcdef"[b[i] & 15]);
                    if (sep && i != len - 1) put(o, sep);
                }
                break;
            }
            /* %p, %px and the symbolic extensions (%ps, %pS, ...): the
             * value in hex; the extension letters are consumed. */
            while (fmt[1] && ((fmt[1] >= 'a' && fmt[1] <= 'z') || (fmt[1] >= 'A' && fmt[1] <= 'Z'))) fmt++;
            put_num(o, (uintptr_t)p, 0, 16, 0, (int)(2 * sizeof(void *)), -1, 0, 1, 0, 0, 0);
            break;
        }
        default: put(o, '%'); put(o, c); break;
        }
    }
}

int ldrm_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };
    va_list copy;
    va_copy(copy, ap);
    format(&o, fmt, copy);
    va_end(copy);
    if (size) buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}

int ldrm_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = ldrm_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int ldrm_scnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = ldrm_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    if (!size) return 0;
    return n < (int)size ? n : (int)size - 1;
}

char *ldrm_kasprintf(gfp_t gfp, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = ldrm_vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    char *p = ldrm_kmalloc((size_t)n + 1, gfp);
    if (!p) return NULL;
    va_start(ap, fmt);
    ldrm_vsnprintf(p, (size_t)n + 1, fmt, ap);
    va_end(ap);
    return p;
}

size_t ldrm_strnlen(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n]) n++;
    return n;
}

/* lib/string.c semantics. */
char *ldrm_strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return NULL;
    }
}

char *ldrm_strrchr(const char *s, int c)
{
    const char *last = NULL;
    for (;; s++) {
        if (*s == (char)c) last = s;
        if (!*s) return (char *)last;
    }
}

char *ldrm_strsep(char **s, const char *ct)
{
    char *sbegin = *s;
    if (!sbegin) return NULL;
    for (char *end = sbegin; *end; end++) {
        if (ldrm_strchr(ct, *end)) { *end = 0; *s = end + 1; return sbegin; }
    }
    *s = NULL;
    return sbegin;
}

char *ldrm_strstr(const char *s1, const char *s2)
{
    size_t l2 = strlen(s2);
    if (!l2) return (char *)s1;
    for (size_t l1 = strlen(s1); l1 >= l2; l1--, s1++)
        if (!memcmp(s1, s2, l2)) return (char *)s1;
    return NULL;
}

char *ldrm_strncpy(char *dest, const char *src, size_t count)
{
    char *tmp = dest;
    while (count) {
        if ((*tmp = *src) != 0) src++;
        tmp++;
        count--;
    }
    return dest;
}

/* lib/string.c strscpy: copies, always terminates, -E2BIG on truncation. */
size_t ldrm_strscpy(char *d, const char *s, size_t n)
{
    size_t i;
    if (!n) return (size_t)-E2BIG;
    for (i = 0; i < n; i++) {
        d[i] = s[i];
        if (!s[i]) return i;
    }
    d[n - 1] = 0;
    return (size_t)-E2BIG;
}

/* ---- memory (header-tracked sizes; kmalloc(0) is ZERO_SIZE_PTR) ---------- */
struct ldrm_alloc { size_t bytes; size_t magic; uint64_t pad; };
#define LDRM_MAGIC ((size_t)0x6c64726dUL)   /* "ldrm" */

void *ldrm_kmalloc(size_t n, gfp_t flags)
{
    if (!n) return ZERO_SIZE_PTR;
    if (!ldrm.platform || n > (size_t)-1 - sizeof(struct ldrm_alloc)) return NULL;
    struct ldrm_alloc *h = ldrm.platform->alloc(ldrm.platform->ctx, sizeof(*h) + n);
    if (!h) {
        ldrm.stats.allocation_failures++;
        return NULL;
    }
    h->bytes = n;
    h->magic = LDRM_MAGIC;
    h->pad = 0;
    ldrm.stats.allocations_live++;
    ldrm.stats.bytes_live += n;
    if (flags & __GFP_ZERO) memset(h + 1, 0, n);
    return h + 1;
}

/* vmalloc/vzalloc/vmalloc_array/vcalloc (mm/vmalloc.c
 * __vmalloc_node_range): page-aligned memory, as Linux maps whole pages;
 * callers rely on it (fx-chromeh6: chrome9_engine.c aligns its command
 * headers to 16 bytes of the vzalloc'd run staging buffer it copies into
 * the 128-byte aligned ring). The ldrm_alloc header sits right below the
 * aligned address and its pad holds the distance back to the platform
 * allocation, so kfree/vfree/kvfree, ksize and krealloc treat the block as
 * any layer allocation. vmalloc(0) is NULL, as in Linux. */
void *ldrm_vmalloc(size_t n, gfp_t flags)
{
    if (!n || !ldrm.platform || n > (size_t)-1 - sizeof(struct ldrm_alloc) - PAGE_SIZE) return NULL;
    char *base = ldrm.platform->alloc(ldrm.platform->ctx, sizeof(struct ldrm_alloc) + n + PAGE_SIZE - 1);
    if (!base) {
        ldrm.stats.allocation_failures++;
        return NULL;
    }
    char *aligned = (char *)(((uintptr_t)base + sizeof(struct ldrm_alloc) + PAGE_SIZE - 1) & ~(uintptr_t)(PAGE_SIZE - 1));
    struct ldrm_alloc *h = (struct ldrm_alloc *)aligned - 1;
    h->bytes = n;
    h->magic = LDRM_MAGIC;
    h->pad = (uint64_t)((char *)h - base);
    ldrm.stats.allocations_live++;
    ldrm.stats.bytes_live += n;
    if (flags & __GFP_ZERO) memset(aligned, 0, n);
    return aligned;
}

static struct ldrm_alloc *header(const void *p)
{
    struct ldrm_alloc *h = (struct ldrm_alloc *)p - 1;
    if (h->magic != LDRM_MAGIC) BUG();     /* not a layer allocation, or freed twice */
    return h;
}

void ldrm_kfree(const void *p)
{
    if (ZERO_OR_NULL_PTR(p)) return;
    struct ldrm_alloc *h = header(p);
    ldrm.stats.allocations_live--;
    ldrm.stats.bytes_live -= h->bytes;
    h->magic = 0;
    ldrm.platform->free(ldrm.platform->ctx, (char *)h - (size_t)h->pad);   /* pad: ldrm_vmalloc */
}

size_t ldrm_ksize(const void *p)
{
    return ZERO_OR_NULL_PTR(p) ? 0 : header(p)->bytes;
}

void *ldrm_krealloc(const void *p, size_t n, gfp_t flags)
{
    if (!n) { ldrm_kfree(p); return ZERO_SIZE_PTR; }
    size_t old = ldrm_ksize(p);
    if (old >= n && !ZERO_OR_NULL_PTR(p)) return (void *)p;
    void *q = ldrm_kmalloc(n, flags & ~__GFP_ZERO);
    if (!q) return NULL;
    if (old) memcpy(q, p, old);
    if (flags & __GFP_ZERO) memset((char *)q + old, 0, n - old);
    ldrm_kfree(p);
    return q;
}

char *ldrm_kstrdup(const char *s, gfp_t gfp)
{
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *d = ldrm_kmalloc(n, gfp);
    if (d) memcpy(d, s, n);
    return d;
}

void *ldrm_kmemdup(const void *s, size_t n, gfp_t gfp)
{
    void *d = ldrm_kmalloc(n, gfp);
    if (d && n) memcpy(d, s, n);
    return d;
}

/* kmem caches: each object comes from kmalloc and is constructed on every
 * allocation, which leaves it in the constructed state Linux promises. */
struct kmem_cache { const char *name; unsigned int size; void (*ctor)(void *); unsigned long live; slab_flags_t flags; };

/* fx-i915 round 4: SLAB_TYPESAFE_BY_RCU (include/linux/slab.h, v6.1.100
 * 90-131): a freed object's memory stays an object of the cache until an
 * RCU grace period has passed, so a reader inside rcu_read_lock may still
 * dereference an object freed under it (it then revalidates it). The i915
 * request and execute-callback caches rely on it (i915_request.c 2266-2279:
 * gt/intel_breadcrumbs.c signal_irq_work walks ce->signals with
 * list_for_each_entry_rcu while a signalled request is put; dma_fence_get_rcu
 * _safe on rq->fence). Here the memory of such an object is released by an
 * RCU callback (the trailer after the object), i.e. at the layer's next
 * grace point (the end of the outermost operation), never before; Linux
 * may reuse it earlier for another object of the same cache, which the
 * readers handle, so the deferred release is within its semantics. */
struct ldrm_slab_rcu { struct rcu_head head; void *object; };

static size_t slab_rcu_offset(const struct kmem_cache *c)
{
    return ((size_t)c->size + __alignof__(struct ldrm_slab_rcu) - 1) & ~(__alignof__(struct ldrm_slab_rcu) - 1);
}

static void slab_rcu_free(struct rcu_head *head)
{
    ldrm_kfree(container_of(head, struct ldrm_slab_rcu, head)->object);
}

struct kmem_cache *ldrm_kmem_cache_create(const char *name, unsigned int size, unsigned int align,
                                          slab_flags_t flags, void (*ctor)(void *))
{
    (void)align;
    struct kmem_cache *c = ldrm_kmalloc(sizeof(*c), GFP_KERNEL | __GFP_ZERO);
    if (!c) return NULL;
    c->name = name;
    c->size = size;
    c->ctor = ctor;
    c->flags = flags;
    return c;
}

void ldrm_kmem_cache_destroy(struct kmem_cache *c)
{
    if (!c) return;
    /* mm/slab_common.c kmem_cache_destroy: rcu_barrier() first for a
     * SLAB_TYPESAFE_BY_RCU cache, so the deferred releases complete. */
    if ((c->flags & SLAB_TYPESAFE_BY_RCU) && !ldrm.rcu_nesting) ldrm_synchronize_rcu();
    WARN_ON(c->live);
    ldrm_kfree(c);
}

void *ldrm_kmem_cache_alloc(struct kmem_cache *c, gfp_t flags)
{
    size_t bytes = c->flags & SLAB_TYPESAFE_BY_RCU ? slab_rcu_offset(c) + sizeof(struct ldrm_slab_rcu) : c->size;
    void *p = ldrm_kmalloc(bytes, flags);
    if (!p) return NULL;
    if (c->ctor) c->ctor(p);
    c->live++;
    return p;
}

void ldrm_kmem_cache_free(struct kmem_cache *c, void *p)
{
    if (!p) return;
    c->live--;
    if (c->flags & SLAB_TYPESAFE_BY_RCU) {
        struct ldrm_slab_rcu *t = (struct ldrm_slab_rcu *)((char *)p + slab_rcu_offset(c));
        t->object = p;
        ldrm_call_rcu(&t->head, slab_rcu_free);
        return;
    }
    ldrm_kfree(p);
}

unsigned long *ldrm_bitmap_alloc(unsigned int nbits, gfp_t flags)
{
    return ldrm_kmalloc(BITS_TO_LONGS(nbits) * sizeof(unsigned long), flags);
}

/* ---- bit search (lib/find_bit.c semantics) ------------------------------- */
unsigned long ldrm_find_next_bit(const unsigned long *addr, unsigned long size, unsigned long offset, bool invert)
{
    while (offset < size) {
        unsigned long word = addr[offset / BITS_PER_LONG];
        if (invert) word = ~word;
        word &= ~0UL << (offset % BITS_PER_LONG);
        if (word) {
            unsigned long bit = (offset & ~(unsigned long)(BITS_PER_LONG - 1)) + __ffs(word);
            return bit < size ? bit : size;
        }
        offset = (offset | (BITS_PER_LONG - 1)) + 1;
    }
    return size;
}

/* lib/find_bit.c _find_last_bit: the last set bit, or size if none. */
unsigned long ldrm_find_last_bit(const unsigned long *addr, unsigned long size)
{
    unsigned long left = size;
    while (left) {
        unsigned long i = left - 1, word = addr[i / BITS_PER_LONG];
        word &= ~0UL >> (BITS_PER_LONG - 1 - (i % BITS_PER_LONG));
        if (word) return (i & ~(unsigned long)(BITS_PER_LONG - 1)) + __fls(word);
        left = i & ~(unsigned long)(BITS_PER_LONG - 1);
    }
    return size;
}

void ldrm_bitmap_set(unsigned long *map, unsigned int start, unsigned int len)
{
    for (unsigned int i = 0; i < len; i++) __set_bit(start + i, map);
}

void ldrm_bitmap_clear(unsigned long *map, unsigned int start, unsigned int len)
{
    for (unsigned int i = 0; i < len; i++) __clear_bit(start + i, map);
}

/* ---- locks: ownership checks on the one layer thread --------------------- */
static void push_lock(struct spinlock *l, int sleeping)
{
    if (ldrm.nlocks >= LDRM_LOCK_DEPTH) BUG();
    ldrm.lock_sleeping[ldrm.nlocks] = (unsigned char)sleeping;
    ldrm.locks[ldrm.nlocks++] = l;
}

static void pop_lock(struct spinlock *l)
{
    for (unsigned i = ldrm.nlocks; i-- > 0;) {
        if (ldrm.locks[i] == l) {
            for (unsigned j = i; j + 1 < ldrm.nlocks; j++) {
                ldrm.locks[j] = ldrm.locks[j + 1];
                ldrm.lock_sleeping[j] = ldrm.lock_sleeping[j + 1];
            }
            ldrm.nlocks--;
            return;
        }
    }
    BUG();    /* released a lock this thread does not hold */
}

static void acquire(struct spinlock *l, int sleeping)
{
    if (l->held) BUG();      /* self-deadlock: Linux would spin (or sleep) forever */
    l->held = 1;
    push_lock(l, sleeping);
}

/* fx-nv30 round 4 (amendment 13): true when every held lock is a sleeping
 * lock. A thread sleeping on a wait queue under a mutex lets Linux's other
 * threads run (system_wq workers, timers in softirq), so a work item the
 * waiter waits for runs even though the waiter holds the mutex
 * (nvkm/subdev/clk/base.c:336-342 nvkm_pstate_calc waits for its work under
 * nvkm_udevice_init's device->mutex, engine/device/user.c:292). A spinlock
 * or an RCU read section makes the wait itself a bug. */
static bool only_sleeping_locks(void)
{
    for (unsigned i = 0; i < ldrm.nlocks; i++)
        if (!ldrm.lock_sleeping[i]) return false;
    return true;
}

void ldrm_lock_acquire(struct spinlock *l)
{
    acquire(l, 0);
}

static void run_irq_works(void);

void ldrm_lock_release(struct spinlock *l)
{
    if (!l->held) BUG();
    l->held = 0;
    pop_lock(l);
    if (!ldrm.nlocks) run_irq_works();
}

bool ldrm_lock_try(struct spinlock *l)
{
    if (l->held) return false;
    ldrm_lock_acquire(l);
    return true;
}

void ldrm_mutex_lock(struct mutex *m)
{
    acquire((struct spinlock *)m, 1);
}

bool ldrm_mutex_trylock(struct mutex *m)
{
    if (m->held) return false;
    acquire((struct spinlock *)m, 1);
    return true;
}

void ldrm_mutex_unlock(struct mutex *m)
{
    ldrm_lock_release((struct spinlock *)m);
}

void ldrm_rw_acquire(unsigned int *readers, unsigned int *writer, bool write)
{
    if (*writer || (write && *readers)) BUG();
    if (write) *writer = 1; else (*readers)++;
}

void ldrm_rw_release(unsigned int *readers, unsigned int *writer, bool write)
{
    if (write) { if (!*writer) BUG(); *writer = 0; }
    else { if (!*readers) BUG(); (*readers)--; }
}

/* ww_mutex (kernel/locking/ww_mutex.h wait-die): a lock held by another
 * acquire context on the one thread is a context that cannot proceed; the
 * younger context backs off with -EDEADLK, as Linux's wait-die makes it;
 * an older context would wait forever, which is a BUG. */
int ldrm_ww_mutex_lock(struct ww_mutex *l, struct ww_acquire_ctx *ctx)
{
    if (l->base.held) {
        if (ctx && l->ctx == ctx) return -EALREADY;
        if (ctx && l->ctx && ctx->stamp > l->ctx->stamp) return -EDEADLK;
        BUG();
    }
    acquire((struct spinlock *)&l->base, 1);
    l->ctx = ctx;
    if (ctx) ctx->acquired++;
    return 0;
}

void ldrm_ww_mutex_lock_slow(struct ww_mutex *l, struct ww_acquire_ctx *ctx)
{
    int r = ldrm_ww_mutex_lock(l, ctx);
    if (r) BUG();
}

bool ldrm_ww_mutex_trylock(struct ww_mutex *l, struct ww_acquire_ctx *ctx)
{
    if (l->base.held) return false;
    return ldrm_ww_mutex_lock(l, ctx) == 0;
}

void ldrm_ww_mutex_unlock(struct ww_mutex *l)
{
    if (l->ctx) { WARN_ON(!l->ctx->acquired); l->ctx->acquired--; }
    l->ctx = NULL;
    ldrm_lock_release((struct spinlock *)&l->base);
}

int ldrm_srcu_read_lock(struct srcu_struct *s)
{
    s->readers++;
    ldrm.srcu_nesting++;
    return 0;
}

void ldrm_srcu_read_unlock(struct srcu_struct *s, int idx)
{
    (void)idx;
    if (!s->readers) BUG();
    s->readers--;
    ldrm.srcu_nesting--;
}

void ldrm_synchronize_srcu(struct srcu_struct *s)
{
    if (s->readers) BUG();   /* inside its own read section: never returns in Linux */
}

/* ---- RCU: grace period at the end of the outermost operation ------------- */
void ldrm_rcu_read_lock(void) { ldrm.rcu_nesting++; }

void ldrm_rcu_read_unlock(void)
{
    if (!ldrm.rcu_nesting) BUG();
    ldrm.rcu_nesting--;
}

void ldrm_kfree_rcu_cb(struct rcu_head *head) { (void)head; }

void ldrm_call_rcu(struct rcu_head *head, rcu_callback_t func)
{
    head->func = func;
    head->next = NULL;
    if (!ldrm.rcu_last) ldrm.rcu_last = &ldrm.rcu_first;
    *ldrm.rcu_last = head;
    ldrm.rcu_last = &head->next;
}

static void run_rcu_callbacks(void)
{
    if (ldrm.rcu_nesting || ldrm.frame) return;
    while (ldrm.rcu_first) {
        struct rcu_head *head = ldrm.rcu_first;
        ldrm.rcu_first = head->next;
        if (!ldrm.rcu_first) ldrm.rcu_last = &ldrm.rcu_first;
        uintptr_t func = (uintptr_t)head->func;
        /* kfree_rcu passes the head's offset in the object, as
         * __kvfree_rcu (include/linux/rcupdate.h) does. */
        if (func < 4096) ldrm_kfree((char *)head - func);
        else { struct ldrm_callback cb; ldrm_callback_begin(&cb,head,func); head->func(head); ldrm_callback_end(&cb); }
    }
}

void ldrm_synchronize_rcu(void)
{
    if (ldrm.rcu_nesting) BUG();   /* inside a read-side section: deadlock in Linux */
    struct ldrm_frame *saved = ldrm.frame;
    /* Callbacks queued before this call complete before it returns. The
     * caller holds no RCU reader (checked); its frame stays. */
    ldrm.frame = NULL;
    run_rcu_callbacks();
    ldrm.frame = saved;
}

/* ---- time, current task, waits ------------------------------------------- */
u64 ldrm_now_ns(void)
{
    return ldrm.platform && ldrm.platform->now_ns ? ldrm.platform->now_ns(ldrm.platform->ctx) : 0;
}

unsigned long ldrm_jiffies(void)
{
    u64 ns = ldrm_now_ns(), ms = 0, rem = 0;
    for (int i = 63; i >= 0; i--) {         /* ns / NSEC_PER_MSEC without a runtime helper */
        rem = (rem << 1) | ((ns >> i) & 1);
        if (rem >= (u64)NSEC_PER_MSEC) { rem -= NSEC_PER_MSEC; ms |= 1ULL << i; }
    }
    return (unsigned long)ms;    /* HZ = 1000 */
}

void ldrm_udelay(unsigned long us)
{
    if (ldrm.platform && ldrm.platform->delay_us) {
        while (us > 1000000UL) { ldrm.platform->delay_us(ldrm.platform->ctx, 1000000u); us -= 1000000UL; }
        ldrm.platform->delay_us(ldrm.platform->ctx, (unsigned)us);
    }
}

struct task_struct *ldrm_current(void) { return &ldrm.task; }
/* A weak list of live identities: drm_auth compares struct pid pointers
 * (Linux drm_master_check_perm), including after a different client ran.
 * References belong to files and current, never to this list, so the last
 * put removes the entry. */
static struct pid *pid_identities;

struct pid *ldrm_get_pid(struct pid *p)
{
    if (p) refcount_inc(&p->count);
    return p;
}

void ldrm_put_pid(struct pid *p)
{
    if (p && refcount_dec_and_test(&p->count)) {
        struct pid **link = &pid_identities;
        while (*link && *link != p) link = &(*link)->next_ciuki;
        if (*link) *link = p->next_ciuki;
        ldrm_kfree(p);
    }
}

/* The calling client's pid for this operation (drm_file.pid takes a
 * reference on it, as get_pid(task_tgid(current)) does in Linux). */
int ldrm_set_pid(uint32_t pid)
{
    struct task_struct *t = &ldrm.task;
    if (t->thread_pid && t->thread_pid->nr == (int)pid) {
        t->mm = ldrm_mm_of(pid);
        return 0;
    }
    struct pid *p;
    for (p = pid_identities; p && p->nr != (int)pid; p = p->next_ciuki) {}
    if (p) ldrm_get_pid(p);
    else {
        p = ldrm_kmalloc(sizeof(*p), GFP_KERNEL);
        /* Every caller is inside an entry frame. Fail the operation on
         * OOM; using the preceding client's identity would grant its DRM
         * master permissions to the wrong process. No quarantine/reset.
         * (The callers that test the result never see an error: the
         * operation unwinds here.) */
        if (!p) unwind(-ENOMEM);
        refcount_set(&p->count, 1);
        p->nr = (int)pid;
        p->next_ciuki = pid_identities; pid_identities = p;
    }
    ldrm_put_pid(t->thread_pid);
    t->thread_pid = p;
    t->pid = t->tgid = (int)pid;
    t->mm = ldrm_mm_of(pid);             /* fx-i915: current->mm (mem.c) */
    return 0;
}

static void run_deferred(int at_wait);

/* One wait step: the owner's interrupt service; deferred work only while
 * the waiting thread holds no lock but sleeping ones (header comment of
 * ciuki_linuxdrm.h; amendment 13). */
void ldrm_wait_step(void)
{
    if (ldrm.in_irq) BUG();      /* "scheduling while atomic": a handler never waits */
    struct linuxdrm_device *dev = ldrm.frame ? ldrm.frame->device : ldrm.bound;
    if (dev && dev->owner.step) dev->owner.step(dev->owner.step_ctx);
    else if (ldrm.platform && ldrm.platform->step) ldrm.platform->step(ldrm.platform->ctx);
    ldrm_irq_poll();             /* round 3: polled handlers, retried detaches (irq.c) */
    if (!ldrm.rcu_nesting && only_sleeping_locks()) run_deferred(1);
}

bool ldrm_wake_up_process(struct task_struct *t, unsigned int state)
{
    if (!(t->state & (int)state)) return false;
    t->state = TASK_RUNNING;
    /* From the interrupt callback: end the thread's current wait step. */
    if (ldrm.in_irq && ldrm.platform && ldrm.platform->wake) ldrm.platform->wake(ldrm.platform->ctx);
    return true;
}

/* kernel/time/timer.c schedule_timeout: sleeps until woken (state back to
 * TASK_RUNNING) or the timeout; returns the jiffies left (0: timed out). */
long ldrm_schedule_timeout(long timeout)
{
    struct task_struct *t = &ldrm.task;
    bool untimed = timeout >= MAX_SCHEDULE_TIMEOUT;
    if (timeout < 0) { t->state = TASK_RUNNING; return 0; }
    unsigned long start = ldrm_jiffies();
    unsigned long limit = untimed ? LINUXDRM_UNBOUNDED_WAIT_MS : (unsigned long)timeout;
    if (t->state == TASK_RUNNING) {          /* already woken: schedule() returns */
        ldrm_wait_step();
        return untimed ? timeout : max_t(long, 0, timeout - (long)(ldrm_jiffies() - start));
    }
    while (t->state != TASK_RUNNING) {
        unsigned long now = ldrm_jiffies();
        if (now - start >= limit) {
            t->state = TASK_RUNNING;
            if (untimed) ldrm_hang(__FILE__, __LINE__);
            return 0;
        }
        ldrm_wait_step();
    }
    if (untimed) return timeout;
    long left = timeout - (long)(ldrm_jiffies() - start);
    return left > 0 ? left : 0;
}

void ldrm_wake_up(struct wait_queue_head *wq, unsigned int mode, int nr, void *key)
{
    struct wait_queue_entry *e, *next;
    list_for_each_entry_safe(e, next, &wq->head, entry) {
        if (e->func && e->func(e, mode, 0, key) && nr && !--nr) break;
    }
}

/* ---- round 5: the verifier sync service (linuxdrm.h, doc 14.2) ---------- */
int linuxdrm_vsync(const struct linuxdrm_vsync *v, uint32_t range, uint32_t word, unsigned timeout_ms)
{
    struct ldrm_frame *f = ldrm.frame;
    struct linuxdrm_device *dev;
    struct dma_fence *fence;
    unsigned long deadline;
    u64 start;
    if (!v || !v->queue_prefix || !timeout_ms || timeout_ms > LINUXDRM_UNBOUNDED_WAIT_MS || !f || ldrm.in_irq) {
        ldrm.stats.sync_refused++;
        return -EINVAL;
    }
    dev = f->device ? f->device : ldrm.bound;
    if (dev && dev->quarantined) {
        ldrm.stats.sync_refused++;
        return -EIO;
    }
    start = ldrm_now_ns();
    deadline = ldrm_jiffies() + msecs_to_jiffies(timeout_ms);
    fence = v->queue_prefix(v->ctx, range, word);
    if (IS_ERR(fence)) return (int)PTR_ERR(fence);
    if (fence) {
        long r = dma_fence_wait_timeout(fence, false, msecs_to_jiffies(timeout_ms));
        dma_fence_put(fence);
        if (r < 0) return (int)r;
        if (!r) {
            ldrm.stats.sync_wait_ns += ldrm_now_ns() - start;
            ldrm_hang(__FILE__, __LINE__);     /* the prefix never completed */
        }
    }
    while (v->engines_idle) {
        int e = v->engines_idle(v->ctx);
        if (!e) break;
        if (e != -EBUSY) return e;
        if (time_after_eq(ldrm_jiffies(), deadline)) {
            ldrm.stats.sync_wait_ns += ldrm_now_ns() - start;
            ldrm_hang(__FILE__, __LINE__);     /* the engines never went idle */
        }
        ldrm_wait_step();
    }
    ldrm.stats.syncs++;
    ldrm.stats.sync_wait_ns += ldrm_now_ns() - start;
    return 0;
}

/* ---- timers, work, irq work ---------------------------------------------- */
static void lists_ready(void)
{
    if (!ldrm.timers.next) INIT_LIST_HEAD(&ldrm.timers);
    if (!ldrm.works.next) INIT_LIST_HEAD(&ldrm.works);
    if (!ldrm.irq_works.next) INIT_LIST_HEAD(&ldrm.irq_works);
}

void ldrm_timer_setup(struct timer_list *t, void (*fn)(struct timer_list *), unsigned int flags)
{
    INIT_LIST_HEAD(&t->entry);
    t->function = fn;
    t->flags = flags;
    t->pending = 0;
    t->shutdown = 0;
    t->expires = 0;
}

/* The timer, work and irq-work lists are shared with the interrupt
 * callback (a handler may queue work or arm a timer): every list update
 * runs with interrupts masked (round 3). */
int ldrm_mod_timer(struct timer_list *t, unsigned long expires)
{
    unsigned long fl = ldrm_irq_save();
    int was = t->pending;
    if (t->shutdown) { ldrm_irq_restore(fl); return was; }
    lists_ready();
    if (was) list_del(&t->entry);
    t->expires = expires;
    t->pending = 1;
    list_add_tail(&t->entry, &ldrm.timers);
    ldrm_irq_restore(fl);
    return was;
}

int ldrm_del_timer(struct timer_list *t)
{
    unsigned long fl = ldrm_irq_save();
    int was = t->pending;
    if (was) { list_del_init(&t->entry); t->pending = 0; }
    ldrm_irq_restore(fl);
    return was;
}

static struct workqueue_struct system_wq_storage = { "events" };
static struct workqueue_struct system_unbound_storage = { "events_unbound" };
static struct workqueue_struct system_long_storage = { "events_long" };
static struct workqueue_struct system_highpri_storage = { "events_highpri" };
static unsigned long work_sequence;
struct workqueue_struct *system_wq = &system_wq_storage;
struct workqueue_struct *system_unbound_wq = &system_unbound_storage;
struct workqueue_struct *system_long_wq = &system_long_storage;
struct workqueue_struct *system_highpri_wq = &system_highpri_storage;

void ldrm_init_work(struct work_struct *w, work_func_t fn)
{
    INIT_LIST_HEAD(&w->entry);
    w->func = fn;
    w->pending = 0;
    w->wq_ciuki = NULL;
    w->after_locks_ciuki = 0;
}

static void delayed_work_timer(struct timer_list *t)
{
    struct delayed_work *dw = from_timer(dw, t, timer);
    ldrm_queue_work(dw->wq ? dw->wq : system_wq, &dw->work);
}

void ldrm_init_delayed_work(struct delayed_work *dw, work_func_t fn)
{
    ldrm_init_work(&dw->work, fn);
    ldrm_timer_setup(&dw->timer, delayed_work_timer, 0);
    dw->wq = NULL;
}

bool ldrm_queue_work(struct workqueue_struct *wq, struct work_struct *w)
{
    unsigned long fl = ldrm_irq_save();
    bool queued = !w->pending;
    if (queued) {
        lists_ready();
        w->wq_ciuki = wq;
        w->sequence_ciuki = ++work_sequence;
        w->pending = 1;
        list_add_tail(&w->entry, &ldrm.works);
    }
    ldrm_irq_restore(fl);
    return queued;
}

bool ldrm_queue_delayed_work(struct workqueue_struct *wq, struct delayed_work *dw, unsigned long delay)
{
    if (dw->work.pending || dw->timer.pending) return false;
    if (!delay) return ldrm_queue_work(wq, &dw->work);
    dw->wq = wq;
    ldrm_mod_timer(&dw->timer, ldrm_jiffies() + delay);
    return true;
}

bool ldrm_cancel_work(struct work_struct *w)
{
    unsigned long fl = ldrm_irq_save();
    bool was = w->pending;
    if (was) { list_del_init(&w->entry); w->pending = 0; }
    ldrm_irq_restore(fl);
    return was;
}

bool ldrm_cancel_delayed_work(struct delayed_work *dw)
{
    bool timer = ldrm_del_timer(&dw->timer);
    return ldrm_cancel_work(&dw->work) || timer;
}

/* Round 4: kernel/workqueue.c current_work (drm_probe_helper.c asks
 * whether it runs inside its own output-poll work). */
struct work_struct *ldrm_current_work(void) { return running_work; }
static void run_work(struct work_struct *w)
{
    struct work_struct *outer = running_work;
    running_work = w;
    struct ldrm_callback cb; ldrm_callback_begin(&cb,w,(uintptr_t)w->func);
    w->func(w);
    ldrm_callback_end(&cb);
    running_work = outer;
}
/* flush_work: a queued item runs now, in the caller's thread. */
bool ldrm_flush_work(struct work_struct *w)
{
    if (!ldrm_cancel_work(w)) return false;
    run_work(w);
    return true;
}

/* kernel/workqueue.c flush_workqueue: the items of this queue, not every
 * pending item of the layer (fx-i915 round 11, listed for fx-gpuplat: a
 * blocking atomic commit flushes its driver's modeset queue under the
 * mode-setting locks, intel_display.c intel_atomic_commit 7799; a hotplug
 * work pending on system_wq, which takes those locks itself, is not that
 * queue's and must not run there). */
void ldrm_flush_workqueue(struct workqueue_struct *wq)
{
    lists_ready();
    unsigned long before=work_sequence;
    for (unsigned n = 0; n < 4096; n++) {
        struct work_struct *w, *found = NULL;
        unsigned long fl = ldrm_irq_save();
        list_for_each_entry(w, &ldrm.works, entry)
            if (w->wq_ciuki == wq && (long)(w->sequence_ciuki-before)<=0) { found = w; break; }
        ldrm_irq_restore(fl);
        if (!found) break;
        ldrm_flush_work(found);
    }
}

struct workqueue_struct *ldrm_alloc_workqueue(const char *name)
{
    struct workqueue_struct *wq = ldrm_kmalloc(sizeof(*wq), GFP_KERNEL);
    if (wq) wq->name = name;
    return wq;
}

void ldrm_destroy_workqueue(struct workqueue_struct *wq)
{
    for (unsigned n=0;n<4096;n++) {
        bool pending=false;
        struct work_struct *w;
        list_for_each_entry(w,&ldrm.works,entry) if (w->wq_ciuki==wq) { pending=true;break; }
        if (!pending) break;
        if (n==4095) { ldrm_record("[linuxdrm] workqueue still pending at destroy: retained");return; }
        ldrm_flush_workqueue(wq);
    }
    if (wq != system_wq && wq != system_unbound_wq && wq != system_long_wq && wq != system_highpri_wq) ldrm_kfree(wq);
}

void ldrm_init_irq_work(struct irq_work *w, void (*fn)(struct irq_work *))
{
    INIT_LIST_HEAD(&w->entry);
    w->func = fn;
    w->pending = 0;
}

bool ldrm_irq_work_queue(struct irq_work *w)
{
    unsigned long fl = ldrm_irq_save();
    bool queued = !w->pending;
    if (queued) {
        lists_ready();
        w->pending = 1;
        list_add_tail(&w->entry, &ldrm.irq_works);
    }
    ldrm_irq_restore(fl);
    if (queued) run_irq_works();
    return queued;
}

/* Takes the first queued irq work off its list (interrupts masked). */
static struct irq_work *take_irq_work(void)
{
    struct irq_work *w = NULL;
    unsigned long fl = ldrm_irq_save();
    if (ldrm.irq_works.next && !list_empty(&ldrm.irq_works)) {
        w = list_first_entry(&ldrm.irq_works, struct irq_work, entry);
        list_del_init(&w->entry);
        w->pending = 0;
    }
    ldrm_irq_restore(fl);
    return w;
}

/* kernel/irq_work.c: irq_work_queue raises a self-interrupt
 * (arch_irq_work_raise, the x86 IRQ_WORK_VECTOR) and the work runs as soon
 * as the queueing CPU has interrupts enabled again, i.e. at once, or at the
 * spin_unlock_irqrestore of the lock the queueing code held (fence
 * callbacks run under the fence lock). The layer's equivalent point is the
 * release of the thread's last lock: queued irq work runs there (and at
 * once when queued without a lock), never nested in another irq work. */
static void irq_works_now(void)
{
    if (ldrm.running_irq_work || !ldrm.frame || !ldrm.irq_works.next) return;
    ldrm.running_irq_work = 1;
    for (unsigned n = 0; n < 4096; n++) {
        struct irq_work *w = take_irq_work();
        if (!w) break;
        struct ldrm_callback cb; ldrm_callback_begin(&cb,w,(uintptr_t)w->func);
        w->func(w); ldrm_callback_end(&cb);
    }
    ldrm.running_irq_work = 0;
}

static void run_irq_works(void)
{
    if (ldrm.nlocks) return;
    irq_works_now();
}

/* The end of an interrupt frame whose handler holds no lock: the queued
 * irq work runs even while the interrupted thread holds locks, as Linux
 * runs it in the interrupt that queued it (an irq work never takes a lock
 * the interrupted code may hold without masking: such locks are taken
 * with interrupts disabled, which no interrupt frame can interrupt). */
void ldrm_run_irq_work_now(void) { irq_works_now(); }

void ldrm_irq_work_sync(struct irq_work *w)
{
    unsigned long fl = ldrm_irq_save();
    bool was = w->pending;
    if (was) { list_del_init(&w->entry); w->pending = 0; }
    ldrm_irq_restore(fl);
    ldrm_callback_wait(w);
    if (was) { struct ldrm_callback cb; ldrm_callback_begin(&cb,w,(uintptr_t)w->func); w->func(w); ldrm_callback_end(&cb); }
}

/* Due timers, then irq work, then work items; each list is re-read after
 * every callback (a callback may arm or cancel others), bounded per run. */
static struct kthread_work *take_kthread_work(void);

void ldrm_run_deferred(void)
{
    run_deferred(0);
}

static void run_deferred(int at_wait)
{
    if (ldrm.running_deferred || ldrm.in_irq || (at_wait ? !only_sleeping_locks() : ldrm.nlocks != 0)) return;
    lists_ready();
    ldrm.running_deferred = 1;
    for (unsigned n = 0; n < 4096; n++) {
        struct timer_list *due = NULL, *t;
        unsigned long now = ldrm_jiffies();
        unsigned long fl = ldrm_irq_save();
        list_for_each_entry(t, &ldrm.timers, entry)
            if (time_after_eq(now, t->expires)) { due = t; break; }
        if (due) { list_del_init(&due->entry); due->pending = 0; }
        ldrm_irq_restore(fl);
        if (due) { struct ldrm_callback cb; ldrm_callback_begin(&cb,due,(uintptr_t)due->function);
            due->function(due); ldrm_callback_end(&cb); continue; }
        struct irq_work *iw = take_irq_work();
        if (iw) { struct ldrm_callback cb; ldrm_callback_begin(&cb,iw,(uintptr_t)iw->func);
            iw->func(iw); ldrm_callback_end(&cb); continue; }
        struct work_struct *w = NULL, *q;
        fl = ldrm_irq_save();
        list_for_each_entry(q, &ldrm.works, entry) {
            /* Round 11: an item marked ldrm_work_after_locks waits for a
             * step without the waiter's mutexes (ciuki_linuxdrm.h). */
            if (at_wait && ldrm.nlocks && q->after_locks_ciuki) continue;
            w = q;
            break;
        }
        if (w) {
            list_del_init(&w->entry);
            w->pending = 0;
        }
        ldrm_irq_restore(fl);
        if (w) {
            run_work(w);
            continue;
        }
        struct kthread_work *kw = take_kthread_work();
        if (kw) {
            struct kthread_worker *worker = kw->worker;
            worker->current_work = kw;
            struct ldrm_callback cb; ldrm_callback_begin(&cb,kw,(uintptr_t)kw->func);
            kw->func(kw); ldrm_callback_end(&cb);
            if (worker->current_work == kw) worker->current_work = NULL;
            continue;
        }
        break;
    }
    ldrm.running_deferred = 0;
}

/* ---- kthread workers (round 3: drm_vblank_work.c) ------------------------ */
struct kthread_worker *ldrm_kthread_create_worker(const char *name)
{
    struct kthread_worker *w = ldrm_kmalloc(sizeof(*w), GFP_KERNEL | __GFP_ZERO);
    if (!w) return ERR_PTR(-ENOMEM);
    INIT_LIST_HEAD(&w->work_list);
    INIT_LIST_HEAD(&w->node_ciuki);
    w->task = &ldrm.task;
    w->name = name;
    return w;
}

void ldrm_kthread_init_work(struct kthread_work *work, kthread_work_func_t fn)
{
    INIT_LIST_HEAD(&work->node);
    work->func = fn;
    work->worker = NULL;
    work->canceling = 0;
}

bool ldrm_kthread_queue_work(struct kthread_worker *worker, struct kthread_work *work)
{
    unsigned long fl = ldrm_irq_save();
    bool queued = list_empty(&work->node) && !work->canceling;
    if (queued) {
        if (!ldrm.kworkers.next) INIT_LIST_HEAD(&ldrm.kworkers);
        work->worker = worker;
        list_add_tail(&work->node, &worker->work_list);
        if (list_empty(&worker->node_ciuki)) list_add_tail(&worker->node_ciuki, &ldrm.kworkers);
    }
    ldrm_irq_restore(fl);
    return queued;
}

static struct kthread_work *take_kthread_work(void)
{
    struct kthread_work *work = NULL;
    unsigned long fl = ldrm_irq_save();
    while (ldrm.kworkers.next && !list_empty(&ldrm.kworkers)) {
        struct kthread_worker *worker = list_first_entry(&ldrm.kworkers, struct kthread_worker, node_ciuki);
        if (list_empty(&worker->work_list)) { list_del_init(&worker->node_ciuki); continue; }
        work = list_first_entry(&worker->work_list, struct kthread_work, node);
        list_del_init(&work->node);
        if (list_empty(&worker->work_list)) list_del_init(&worker->node_ciuki);
        break;
    }
    ldrm_irq_restore(fl);
    return work;
}

/* kernel/kthread.c kthread_cancel_work_sync: dequeue; true if it was queued. */
bool ldrm_kthread_cancel_work_sync(struct kthread_work *work)
{
    work->canceling++;
    unsigned long fl = ldrm_irq_save();
    bool was = !list_empty(&work->node);
    if (was) {
        list_del_init(&work->node);
        if (work->worker && list_empty(&work->worker->work_list) && !list_empty(&work->worker->node_ciuki))
            list_del_init(&work->worker->node_ciuki);
    }
    ldrm_irq_restore(fl);
    ldrm_callback_wait(work);
    work->canceling--;
    return was;
}

/* kthread_flush_work: a queued item runs now, in the caller. */
void ldrm_kthread_flush_work(struct kthread_work *work)
{
    if (ldrm_kthread_cancel_work_sync(work)) {
        struct ldrm_callback cb; ldrm_callback_begin(&cb,work,(uintptr_t)work->func);
        work->func(work); ldrm_callback_end(&cb);
    }
}

void ldrm_kthread_flush_worker(struct kthread_worker *worker)
{
    for (unsigned n = 0; n < 4096; n++) {
        struct kthread_work *work = NULL;
        unsigned long fl = ldrm_irq_save();
        if (!list_empty(&worker->work_list)) work = list_first_entry(&worker->work_list, struct kthread_work, node);
        ldrm_irq_restore(fl);
        if (!work) break;
        ldrm_kthread_flush_work(work);
    }
}

void ldrm_kthread_destroy_worker(struct kthread_worker *worker)
{
    if (!worker) return;
    ldrm_kthread_flush_worker(worker);
    if (!list_empty(&worker->node_ciuki)) list_del_init(&worker->node_ciuki);
    ldrm_kfree(worker);
}

/* ---- user memory (doc 4.2) ------------------------------------------------ */
void ldrm_set_window(const struct linuxdrm_user *user, uintptr_t arg_user, void *arg_kernel, uint32_t arg_bytes)
{
    ldrm.user = user;
    ldrm.arg_user = arg_user;
    ldrm.arg_kernel = arg_kernel;
    ldrm.arg_bytes = arg_kernel ? arg_bytes : 0;
}

static void *in_window(uintptr_t a, unsigned long n)
{
    if (!ldrm.arg_kernel || a < ldrm.arg_user || n > ldrm.arg_bytes || a - ldrm.arg_user > ldrm.arg_bytes - n)
        return NULL;
    return (char *)ldrm.arg_kernel + (a - ldrm.arg_user);
}

/* Linux copy_from_user: bytes not copied; the uncopied tail is zeroed. */
unsigned long ldrm_copy_from_user(void *to, const void __user *from, unsigned long n)
{
    uintptr_t a = (uintptr_t)from;
    if (!n) return 0;
    void *k = in_window(a, n);
    if (k) { memcpy(to, k, n); return 0; }
    if (!ldrm.user || !ldrm.user->read || n > UINT32_MAX || (linuxdrm_u64)a + n < (linuxdrm_u64)a ||
        ldrm.user->read(ldrm.user->ctx, to, (linuxdrm_u64)a, (uint32_t)n)) {
        memset(to, 0, n);
        return n;
    }
    return 0;
}

unsigned long ldrm_copy_to_user(void __user *to, const void *from, unsigned long n)
{
    uintptr_t a = (uintptr_t)to;
    if (!n) return 0;
    void *k = in_window(a, n);
    if (k) {
        uint32_t end = (uint32_t)(a - ldrm.arg_user + n);
        memcpy(k, from, n);
        if (end > ldrm.reply_bytes) ldrm.reply_bytes = end;
        return 0;
    }
    if (!ldrm.user || !ldrm.user->write || n > UINT32_MAX || (linuxdrm_u64)a + n < (linuxdrm_u64)a ||
        ldrm.user->write(ldrm.user->ctx, (linuxdrm_u64)a, from, (uint32_t)n)) return n;
    return 0;
}

unsigned long ldrm_clear_user(void __user *to, unsigned long n)
{
    static const char zeros[64];
    unsigned long done = 0;
    while (done < n) {
        unsigned long chunk = n - done < sizeof(zeros) ? n - done : sizeof(zeros);
        if (ldrm_copy_to_user((char __user *)to + done, zeros, chunk)) return n - done;
        done += chunk;
    }
    return 0;
}

long ldrm_strncpy_from_user(char *dst, const char __user *src, long count)
{
    for (long i = 0; i < count; i++) {
        if (ldrm_copy_from_user(&dst[i], src + i, 1)) return -EFAULT;
        if (!dst[i]) return i;
    }
    return count;
}

void ldrm_unmap_mapping_range(struct address_space *m, loff_t begin, loff_t len, int even_cows)
{
    (void)even_cows;
    if (ldrm.platform && ldrm.platform->unmap)
        ldrm.platform->unmap(ldrm.platform->ctx, m, (uint64_t)begin, (uint64_t)len);
}

/* ---- shmem backing files ---------------------------------------------------
 * fx-nv30 round 4 (amendment 14 of gpu-platform-complete.md): TTM modules
 * that create their GEM objects with drm_gem_object_init (nouveau_gem.c
 * nouveau_gem_new; drm_gem.c drm_gem_object_init calls shmem_file_setup)
 * get a backing file; their memory is TTM's, the file is only obj->filp
 * until drm_gem_object_release's fput. TTM's swap-out to shmem stays
 * refused (doc 12.2). Each file is one allocation of the layer, counted by
 * its allocation statistics.
 *
 * fx-chromeh6 part 2 (listed layer change; docs/validation/fx-chromeh6.md):
 * a shmem-helper module (chrome9: drm_gem_shmem_helper.c ->
 * drm_gem.c drm_gem_get_pages) reads the file's pages. The file is then
 * the page cache of mm/shmem.c for its object: shmem_read_mapping_page
 * gives page `i` of the file, allocated zeroed from the layer's page
 * service on first use (shmem_get_folio_gfp, SGP_CACHE; an index at or
 * beyond i_size is -EINVAL), the same page on every later read until the
 * range is truncated (shmem_truncate_range) or the file is released.
 * Each read takes a reference (the page cache's get), put_page drops it;
 * a page leaves the cache at truncate/release and returns to the page
 * service at its last reference, as a truncated page does in Linux. There
 * is no swap (doc 12.2): pages are pinned until truncated. The pages count
 * against the owner's RAM budget like every page of the layer. */
#define LDRM_SHMEM_MAGIC 0x73686d65u
#define LDRM_PAGE_SHMEM 0x1UL           /* struct page flags: a page of a shmem file */
#define LDRM_PAGE_CACHED 0x2UL          /* ... still in its file's cache */
struct ldrm_shmem_file {
    struct file file;
    struct inode inode;
    struct address_space mapping;
    u32 magic;
    pgoff_t npages;                     /* i_size in pages (shmem_file_setup's size) */
    struct page **pages;                /* the cache, npages slots, allocated at the first read */
};

struct file *ldrm_shmem_file_setup(const char *name, loff_t size, unsigned long flags)
{
    struct ldrm_shmem_file *s;
    (void)name; (void)flags;
    if (size < 0) return ERR_PTR(-EINVAL);
    s = ldrm_kmalloc(sizeof(*s), GFP_KERNEL);
    if (!s) return ERR_PTR(-ENOMEM);
    memset(s, 0, sizeof(*s));
    s->magic = LDRM_SHMEM_MAGIC;
    s->npages = (pgoff_t)(((u64)size + PAGE_SIZE - 1) >> PAGE_SHIFT);
    s->mapping.host = &s->inode;
    s->inode.i_mapping = &s->mapping;
    s->file.f_inode = &s->inode;
    s->file.f_mapping = &s->mapping;
    s->file.f_mode = FMODE_READ | FMODE_WRITE;
    s->file.kind_ciuki = LDRM_FILE_SHMEM;
    return &s->file;
}

static struct ldrm_shmem_file *shmem_of_inode(struct inode *inode)
{
    struct ldrm_shmem_file *s = container_of(inode, struct ldrm_shmem_file, inode);
    return WARN_ON(s->magic != LDRM_SHMEM_MAGIC) ? NULL : s;
}

struct page *ldrm_shmem_read_mapping_page(struct address_space *m, pgoff_t i)
{
    struct ldrm_shmem_file *s = m && m->host ? shmem_of_inode(m->host) : NULL;
    struct page *p;
    if (!s) return ERR_PTR(-EINVAL);
    if (i >= s->npages) return ERR_PTR(-EINVAL);
    if (!s->pages) {
        if (s->npages > SIZE_MAX_CIUKI / sizeof(*s->pages)) return ERR_PTR(-ENOMEM);
        s->pages = ldrm_kmalloc(s->npages * sizeof(*s->pages), GFP_KERNEL | __GFP_ZERO);
        if (!s->pages) return ERR_PTR(-ENOMEM);
    }
    p = s->pages[i];
    if (!p) {
        p = ldrm_alloc_pages(GFP_KERNEL | __GFP_ZERO, 0);
        if (!p) return ERR_PTR(-ENOMEM);
        memset(page_address(p), 0, PAGE_SIZE);     /* shmem_alloc_and_add_folio + clear_highpage */
        p->flags = LDRM_PAGE_SHMEM | LDRM_PAGE_CACHED;
        p->private = 0;
        s->pages[i] = p;
    }
    p->private++;                                  /* the reader's reference */
    return p;
}

static void shmem_page_drop(struct page *p)
{
    p->flags = 0;
    p->private = 0;
    ldrm_free_pages(p, 0);
}

/* mm/shmem.c shmem_truncate_range: pages [lstart, lend] leave the cache
 * (lend -1: to the end); a page still referenced is freed at its last
 * put_page. */
void ldrm_shmem_truncate_range(struct inode *inode, loff_t lstart, loff_t lend)
{
    struct ldrm_shmem_file *s = inode ? shmem_of_inode(inode) : NULL;
    if (!s || !s->pages || lstart < 0) return;
    pgoff_t first = (pgoff_t)(((u64)lstart + PAGE_SIZE - 1) >> PAGE_SHIFT);
    pgoff_t last = lend < 0 ? s->npages : (pgoff_t)min_t(u64, ((u64)lend + 1) >> PAGE_SHIFT, s->npages);
    for (pgoff_t i = first; i < last; i++) {
        struct page *p = s->pages[i];
        if (!p) continue;
        s->pages[i] = NULL;
        p->flags &= ~LDRM_PAGE_CACHED;
        if (!p->private) shmem_page_drop(p);
    }
}

/* mm/truncate.c invalidate_mapping_pages: the clean, unmapped pages of the
 * range. A shmem page is never clean (it has no backing store), so after
 * shmem_truncate_range (drm_gem_shmem_purge_locked's order) nothing is
 * left; the count of pages invalidated is 0. */
unsigned long ldrm_invalidate_mapping_pages(struct address_space *m, pgoff_t start, pgoff_t end)
{
    (void)m; (void)start; (void)end;
    return 0;
}

static void shmem_release_pages(struct ldrm_shmem_file *s)
{
    if (!s->pages) return;
    ldrm_shmem_truncate_range(&s->inode, 0, -1);
    ldrm_kfree(s->pages);
    s->pages = NULL;
}

void ldrm_pagevec_release(struct pagevec *pv)
{
    /* mm/swap.c __pagevec_release: put each page of the vector. */
    for (unsigned i = 0; i < pv->nr; i++) ldrm_put_page(pv->pages[i]);
    pv->nr = 0;
}
void ldrm_put_page(struct page *p)
{
    if (p && (p->flags & LDRM_PAGE_SHMEM)) {
        if (WARN_ON(!p->private)) return;
        if (!--p->private && !(p->flags & LDRM_PAGE_CACHED)) shmem_page_drop(p);
        return;
    }
    if (p && !p->run_ciuki && p->private) ldrm_unpin_user_pages(&p, 1);
    else WARN_ON(p);
}

/* fx-i915 round 8: anonymous files (fs/anon_inodes.c anon_inode_getfile,
 * i915_gem_mman.c mmap_singleton): one allocation with its own inode and
 * address space (Linux shares one anonymous inode; the module replaces
 * f_mapping anyway), released at the last fput as fs/file_table.c __fput
 * does (f_op->release, then the file). */
#define LDRM_ANON_MAGIC 0x616e6f6eu
struct ldrm_anon_file {
    struct file file;
    struct inode inode;
    struct address_space mapping;
    u32 magic;
};

struct file *ldrm_anon_inode_getfile(const char *name, const struct file_operations *fops, void *priv, int flags)
{
    (void)name;
    struct ldrm_anon_file *a = ldrm_kmalloc(sizeof(*a), GFP_KERNEL | __GFP_ZERO);
    if (!a) return ERR_PTR(-ENOMEM);
    a->magic = LDRM_ANON_MAGIC;
    a->mapping.host = &a->inode;
    a->inode.i_mapping = &a->mapping;
    a->file.f_inode = &a->inode;
    a->file.f_mapping = &a->mapping;
    a->file.f_op = fops;
    a->file.private_data = priv;
    a->file.f_flags = (unsigned int)flags;
    /* fs/anon_inodes.c -> alloc_file_pseudo -> alloc_file: OPEN_FMODE(flags). */
    a->file.f_mode = ((flags & 3) == O_RDWR ? FMODE_READ | FMODE_WRITE : (flags & 3) == 1 ? FMODE_WRITE : FMODE_READ);
    atomic_long_set(&a->file.f_count, 1);
    a->file.kind_ciuki = LDRM_FILE_ANON;
    return &a->file;
}

/* fput (fs/file_table.c): a reference of any of the layer's files. A shmem
 * backing file (amendment 14) has its one reference, freed here; an
 * anonymous file is released at its last reference; a client file
 * (linuxdrm_open) only counts the vmas that name it (its release is
 * linuxdrm_close's). Anything else is a module bug. */
void ldrm_fput(struct file *f)
{
    if (!f) return;
    switch (f->kind_ciuki) {
    case LDRM_FILE_SHMEM: {
        struct ldrm_shmem_file *s = container_of(f, struct ldrm_shmem_file, file);
        if (WARN_ON(s->magic != LDRM_SHMEM_MAGIC)) return;
        shmem_release_pages(s);                 /* shmem_evict_inode: the cache goes with the file */
        s->magic = 0;
        ldrm_kfree(s);
        return;
    }
    case LDRM_FILE_ANON: {
        struct ldrm_anon_file *a = container_of(f, struct ldrm_anon_file, file);
        if (WARN_ON(a->magic != LDRM_ANON_MAGIC) || WARN_ON(atomic_long_read(&f->f_count) <= 0)) return;
        if (__atomic_sub_fetch(&f->f_count.counter, 1, __ATOMIC_SEQ_CST)) return;
        if (f->f_op && f->f_op->release) f->f_op->release(f->f_inode, f);
        a->magic = 0;
        ldrm_kfree(a);
        return;
    }
    case LDRM_FILE_CLIENT:
        WARN_ON(__atomic_sub_fetch(&f->f_count.counter, 1, __ATOMIC_SEQ_CST) < 0);
        return;
    default:
        WARN_ON(1);
        return;
    }
}

/* ---- registration replacements (doc section 3) ---------------------------- */
int ldrm_simple_pin_fs(struct file_system_type *type, struct vfsmount **mount, int *count)
{
    static struct super_block sb;
    static struct vfsmount mnt = { &sb };
    (void)type;
    *mount = &mnt;
    ++*count;
    return 0;
}

void ldrm_simple_release_fs(struct vfsmount **mount, int *count)
{
    if (!--*count) *mount = NULL;
}

struct ldrm_anon_inode { struct inode inode; struct address_space mapping; };

struct inode *ldrm_alloc_anon_inode(struct super_block *sb)
{
    (void)sb;
    struct ldrm_anon_inode *a = ldrm_kmalloc(sizeof(*a), GFP_KERNEL | __GFP_ZERO);
    if (!a) return ERR_PTR(-ENOMEM);
    a->inode.i_mapping = &a->mapping;
    a->mapping.host = &a->inode;
    return &a->inode;
}

void ldrm_iput(struct inode *inode)
{
    ldrm_kfree(container_of(inode, struct ldrm_anon_inode, inode));
}

void ldrm_device_initialize(struct device *d)
{
    d->refs_ciuki = 1;
    if (!ldrm.devices.next) INIT_LIST_HEAD(&ldrm.devices);
    INIT_LIST_HEAD(&d->registry_ciuki);
    list_add_tail(&d->registry_ciuki,&ldrm.devices);
    if (!d->devres_ciuki.next) INIT_LIST_HEAD(&d->devres_ciuki);
    if (!d->dma_pools.next) INIT_LIST_HEAD(&d->dma_pools);   /* round 5: core.c:3152 */
}

struct device *ldrm_get_device(struct device *d)
{
    if (d) d->refs_ciuki++;
    return d;
}

void ldrm_put_device(struct device *d)
{
    if (!d) return;
    if (d->refs_ciuki <= 0) { WARN_ON(1); return; }
    if (!--d->refs_ciuki) {
        if (d->registry_ciuki.next && d->registry_ciuki.prev) list_del_init(&d->registry_ciuki);
        if (d->release) { struct ldrm_callback cb; ldrm_callback_begin(&cb,d,(uintptr_t)d->release);
            d->release(d); ldrm_callback_end(&cb); }
    }
}


struct ldrm_devres { struct list_head node; void (*action)(void *); void *data; };

int ldrm_devm_add_action(struct device *d, void (*action)(void *), void *data)
{
    struct ldrm_devres *r = ldrm_kmalloc(sizeof(*r), GFP_KERNEL);
    if (!r) return -ENOMEM;
    if (!d->devres_ciuki.next) INIT_LIST_HEAD(&d->devres_ciuki);
    r->action = action;
    r->data = data;
    list_add(&r->node, &d->devres_ciuki);    /* released in reverse order */
    return 0;
}

/* ---- round 5: devres nodes (drivers/base/devres.c semantics) ------------
 * A resource is one allocation: the layer's managed-action node (released
 * by ldrm_devres_release_all with every devm action, in reverse order),
 * the release function and the caller's data. */
struct ldrm_devres_node {
    struct ldrm_devres base;
    struct device *dev;
    dr_release_t release;
    unsigned long long data[];          /* ARCH_KMALLOC_MINALIGN: 8 */
};

static void devres_run(void *p)
{
    struct ldrm_devres_node *n = p;
    n->release(n->dev, n->data);
}

void *ldrm_devres_alloc(dr_release_t release, size_t size, gfp_t gfp)
{
    struct ldrm_devres_node *n;
    if (!release || size > (size_t)INT_MAX) return NULL;
    n = ldrm_kmalloc(sizeof(*n) + size, gfp | __GFP_ZERO);
    if (!n) return NULL;
    INIT_LIST_HEAD(&n->base.node);
    n->base.action = devres_run;
    n->base.data = n;
    n->release = release;
    return n->data;
}

void ldrm_devres_add(struct device *d, void *res)
{
    struct ldrm_devres_node *n = container_of(res, struct ldrm_devres_node, data);
    if (!d->devres_ciuki.next) INIT_LIST_HEAD(&d->devres_ciuki);
    n->dev = d;
    list_add(&n->base.node, &d->devres_ciuki);
}

void ldrm_devres_free(void *res)
{
    struct ldrm_devres_node *n;
    if (!res) return;
    n = container_of(res, struct ldrm_devres_node, data);
    BUG_ON(!list_empty(&n->base.node));      /* devres.c:225: still registered */
    ldrm_kfree(n);
}

int ldrm_devres_release(struct device *d, dr_release_t release, dr_match_t match, void *match_data)
{
    struct ldrm_devres *r;
    if (!d->devres_ciuki.next) return -ENOENT;
    list_for_each_entry(r, &d->devres_ciuki, node) {      /* the newest first, as find_dr */
        struct ldrm_devres_node *n = r->data;
        if (r->action != devres_run || n->release != release) continue;
        if (match && !match(d, n->data, match_data)) continue;
        list_del_init(&r->node);
        release(d, n->data);
        ldrm_kfree(n);
        return 0;
    }
    return -ENOENT;
}

void ldrm_devres_release_all(struct device *d)
{
    if (!d->devres_ciuki.next) return;
    while (!list_empty(&d->devres_ciuki)) {
        struct ldrm_devres *r = list_first_entry(&d->devres_ciuki, struct ldrm_devres, node);
        list_del(&r->node);
        r->action(r->data);
        ldrm_kfree(r);
    }
}

u32 ldrm_get_random_u32(void)
{
    /* Not a cryptographic source: xorshift seeded from the clock. Nothing
     * in the layer uses it for security. */
    static u32 x;
    if (!x) x = (u32)ldrm_now_ns() | 1;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

/* The adapter calls this scanner at both unload scans; no module code runs.
 * IRQ masking excludes list mutation on the UP kernel. */
void ldrm_callback_begin(struct ldrm_callback *cb,const void *object,uintptr_t function)
{ *cb=(struct ldrm_callback){ldrm.callbacks,object,function};ldrm.callbacks=cb; }
void ldrm_callback_end(struct ldrm_callback *cb) { ldrm.callbacks=cb->outer; }
static bool callback_active(const void *object)
{
    for (const struct ldrm_callback *cb=ldrm.callbacks;cb;cb=cb->outer)
        if (cb->object==object) return true;
    return false;
}
void ldrm_callback_wait(const void *object)
{ (void)ldrm_wait_cond(!callback_active(object),LINUXDRM_UNBOUNDED_WAIT_MS,true); }
int ldrm_del_timer_sync(struct timer_list *t)
{ int was=ldrm_del_timer(t);ldrm_callback_wait(t);return ldrm_del_timer(t)||was; }
int ldrm_timer_shutdown_sync(struct timer_list *t)
{ t->shutdown=1;return ldrm_del_timer_sync(t); }
bool ldrm_cancel_work_sync(struct work_struct *w)
{ bool was=ldrm_cancel_work(w);ldrm_callback_wait(w);return ldrm_cancel_work(w)||was; }
bool ldrm_cancel_delayed_work_sync(struct delayed_work *dw)
{ bool was=ldrm_del_timer_sync(&dw->timer);return ldrm_cancel_work_sync(&dw->work)||was; }
unsigned linuxdrm_deferred_references(uint32_t lo,uint32_t hi)
{
    unsigned n=0;unsigned long fl=ldrm_irq_save();
    lists_ready();
    struct timer_list *t;struct work_struct *w;struct irq_work *iw;
    list_for_each_entry(t,&ldrm.timers,entry) {
        n+=ldrm_reference(t,lo,hi)+ldrm_reference((const void *)t->function,lo,hi);
        if(t->function==delayed_work_timer) {
            const struct delayed_work *dw=container_of(t,struct delayed_work,timer);
            n+=ldrm_reference((const void *)dw->work.func,lo,hi);
        }
    }
    list_for_each_entry(w,&ldrm.works,entry)
        n+=ldrm_reference(w,lo,hi)+ldrm_reference((const void *)w->func,lo,hi);
    list_for_each_entry(iw,&ldrm.irq_works,entry)
        n+=ldrm_reference(iw,lo,hi)+ldrm_reference((const void *)iw->func,lo,hi);
    if(ldrm.kworkers.next) {
        struct kthread_worker *worker;
        list_for_each_entry(worker,&ldrm.kworkers,node_ciuki) {
            struct kthread_work *kw;
            n+=ldrm_reference(worker,lo,hi)+ldrm_reference(worker->name,lo,hi);
            list_for_each_entry(kw,&worker->work_list,node)
                n+=ldrm_reference(kw,lo,hi)+ldrm_reference((const void *)kw->func,lo,hi);
        }
    }
    for(const struct rcu_head *r=ldrm.rcu_first;r;r=r->next)
        n+=ldrm_reference(r,lo,hi)+ldrm_reference((const void *)r->func,lo,hi);
    for(const struct ldrm_callback *cb=ldrm.callbacks;cb;cb=cb->outer)
        n+=ldrm_reference(cb->object,lo,hi)+ldrm_reference((const void *)cb->function,lo,hi);
    for(unsigned i=0;i<ldrm.nlocks;i++) n+=ldrm_reference(ldrm.locks[i],lo,hi);
    ldrm_irq_restore(fl);return n;
}
unsigned linuxdrm_layer_references(uint32_t lo,uint32_t hi)
{
    return linuxdrm_deferred_references(lo,hi)+linuxdrm_memory_references(lo,hi)+
        linuxdrm_device_references(lo,hi)+linuxdrm_irq_references(lo,hi)+ldrm_i2c_references(lo,hi);
}

bool ldrm_callbacks_pending(void)
{
    lists_ready();
    return !list_empty(&ldrm.timers) || !list_empty(&ldrm.works) || !list_empty(&ldrm.irq_works) ||
        (ldrm.kworkers.next && !list_empty(&ldrm.kworkers)) || ldrm.rcu_first || ldrm.callbacks ||
        ldrm_memory_callbacks_pending() || ldrm_i2c_callbacks_pending();
}
/* Devices whose final put has not run can retain release/devres callbacks
 * even after unregister. Compare pointers only; never invoke them here. */
static unsigned device_slots(const struct device *d,uint32_t lo,uint32_t hi)
{
    unsigned n=ldrm_reference(d,lo,hi)+ldrm_reference(d->init_name,lo,hi)+
        ldrm_reference(d->driver_data,lo,hi)+ldrm_reference(d->platform_data,lo,hi)+ldrm_reference(d->driver,lo,hi)+
        ldrm_reference((const void *)d->release,lo,hi);
    if(d->devres_ciuki.next) {
        const struct ldrm_devres *r;
        list_for_each_entry(r,&d->devres_ciuki,node) {
            n+=ldrm_reference(r->data,lo,hi)+ldrm_reference((const void *)r->action,lo,hi);
            if(r->action==devres_run) {
                const struct ldrm_devres_node *node=r->data;
                n+=ldrm_reference((const void *)node->release,lo,hi);
            }
        }
    }
    return n;
}
unsigned linuxdrm_device_references(uint32_t lo,uint32_t hi)
{
    unsigned n=0;unsigned long fl=ldrm_irq_save();
    const struct linuxdrm_device *d;
    if(ldrm.native_devices.next) list_for_each_entry(d,&ldrm.native_devices,retained_ciuki) {
        const struct linuxdrm_module *m=d->module;
        n+=ldrm_reference(m,lo,hi)+ldrm_reference(d->owner.name,lo,hi)+
            ldrm_reference(d->owner.io_ctx,lo,hi)+ldrm_reference((const void *)d->owner.io_map,lo,hi)+
            ldrm_reference((const void *)d->owner.io_unmap,lo,hi)+ldrm_reference((const void *)d->owner.step,lo,hi)+
            ldrm_reference(d->owner.step_ctx,lo,hi);
        if(m) n+=ldrm_reference(m->name,lo,hi)+ldrm_reference(m->driver,lo,hi)+
            ldrm_reference(m->firmware,lo,hi)+ldrm_reference((const void *)m->probe,lo,hi)+
            ldrm_reference((const void *)m->remove,lo,hi)+ldrm_reference((const void *)m->name_open,lo,hi);
    }
    if(ldrm.devices.next) {
        const struct device *d;
        list_for_each_entry(d,&ldrm.devices,registry_ciuki) n+=device_slots(d,lo,hi);
    }
    ldrm_irq_restore(fl);return n;
}
