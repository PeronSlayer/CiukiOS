/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the CiukiOS side of the private Linux API of the PC Card port
 * (pcmcia_linux.h). Locks, completions, threads and timers run on the
 * port's platform boundary (platform.h); the resource tree keeps the
 * semantics of Linux v6.12 kernel/resource.c (__request_resource,
 * __release_resource, find_resource_space/__find_resource_space,
 * allocate_resource, __request_region) and records every range requested
 * directly below the I/O or memory root in the CiukiOS registry, after the
 * system's own users of that space were checked (pcp_space_busy); the
 * driver core keeps Linux's bus/driver/class rules (drivers/base: bus.c
 * driver_attach/__driver_attach/device_attach, dd.c really_probe/
 * __device_release_driver, core.c device_add/device_del/put_device,
 * class.c class_interface_register). docs/design/pccard-cardbus.md 4. */
#include "pcmcia_linux.h"
#include <pcmcia/ss.h>
void pccard_device_event(struct device *dev, bool added);

/* ---------------------------------------------------------------- strings */
char *pcl_strchr(const char *s, int c)
{
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; }
}
char *pcl_strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
char *pcl_strncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
size_t pcl_strnlen(const char *s, size_t n) { size_t i = 0; while (i < n && s[i]) i++; return i; }
char *pcl_strstr(const char *h, const char *n)
{
    size_t l = strlen(n);
    for (; *h; h++) if (!strncmp(h, n, l)) return (char *)h;
    return l ? 0 : (char *)h;
}
long pcl_strscpy(char *d, const char *s, size_t n)
{
    if (!n) return -E2BIG;
    size_t i = 0;
    for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
    return s[i] ? -E2BIG : (long)i;
}
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int pcl_strcasecmp(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) { a++; b++; }
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}

/* lib/vsprintf.c subset: flags - 0 + space #, width and precision (also
 * '*'), the hh h l ll z t length modifiers, d i u x X o c s p %, and the
 * resource forms %pR / %pr (resource_string: "[io  0x0100-0x010f]",
 * "[mem 0xa0000000-0xa0000fff]"; %pr adds the raw flags). */
struct pcl_out { char *buf; size_t size, len; };
static void out_c(struct pcl_out *o, char c) { if (o->len + 1 < o->size) o->buf[o->len] = c; o->len++; }
static void out_s(struct pcl_out *o, const char *s, int width, int prec, bool left)
{
    if (!s) s = "(null)";
    int n = (int)pcl_strnlen(s, prec >= 0 ? (size_t)prec : (size_t)-1);
    if (!left) for (int i = n; i < width; i++) out_c(o, ' ');
    for (int i = 0; i < n; i++) out_c(o, s[i]);
    if (left) for (int i = n; i < width; i++) out_c(o, ' ');
}
static void out_n(struct pcl_out *o, unsigned long long v, bool neg, unsigned base, bool upper, int width,
                  int prec, bool left, bool zero, char sign, bool alt)
{
    char tmp[24]; int n = 0;
    const char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do { tmp[n++] = dig[v % base]; v /= base; } while (v);
    while (n < prec) tmp[n++] = '0';
    char pre[3]; int np = 0;
    if (neg) pre[np++] = '-'; else if (sign) pre[np++] = sign;
    if (alt && base == 16) { pre[np++] = '0'; pre[np++] = upper ? 'X' : 'x'; }
    int total = n + np;
    if (!left && !(zero && prec < 0)) for (int i = total; i < width; i++) out_c(o, ' ');
    for (int i = 0; i < np; i++) out_c(o, pre[i]);
    if (!left && zero && prec < 0) for (int i = total; i < width; i++) out_c(o, '0');
    while (n) out_c(o, tmp[--n]);
    if (left) for (int i = total; i < width; i++) out_c(o, ' ');
}
int pcl_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct pcl_out o = { buf, size, 0 };
    for (; *fmt; fmt++) {
        if (*fmt != '%') { out_c(&o, *fmt); continue; }
        fmt++;
        bool left = false, zero = false, alt = false; char sign = 0;
        for (;; fmt++) {
            if (*fmt == '-') left = true; else if (*fmt == '0') zero = true;
            else if (*fmt == '+') sign = '+'; else if (*fmt == ' ') { if (!sign) sign = ' '; }
            else if (*fmt == '#') alt = true; else break;
        }
        int width = 0, prec = -1;
        if (*fmt == '*') { width = va_arg(ap, int); if (width < 0) { left = true; width = -width; } fmt++; }
        else while (isdigit(*fmt)) width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            fmt++; prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (isdigit(*fmt)) prec = prec * 10 + (*fmt++ - '0');
        }
        int len = 0;                    /* 1 h, 2 hh, 3 l, 4 ll, 5 z/t */
        for (;; fmt++) {
            if (*fmt == 'h') len = len == 1 ? 2 : 1;
            else if (*fmt == 'l') len = len == 3 ? 4 : 3;
            else if (*fmt == 'z' || *fmt == 't') len = 5;
            else break;
        }
        char c = *fmt;
        if (!c) break;
        if (c == 'd' || c == 'i') {
            long long v = len == 4 ? va_arg(ap, long long) : len == 3 ? va_arg(ap, long) :
                          len == 5 ? (long long)va_arg(ap, ssize_t) : va_arg(ap, int);
            if (len == 1) v = (short)v; else if (len == 2) v = (signed char)v;
            out_n(&o, v < 0 ? 0ULL - (unsigned long long)v : (unsigned long long)v, v < 0, 10, false, width,
                  prec, left, zero, sign, false);
        } else if (c == 'u' || c == 'x' || c == 'X' || c == 'o') {
            unsigned long long v = len == 4 ? va_arg(ap, unsigned long long) : len == 3 ? va_arg(ap, unsigned long) :
                                   len == 5 ? va_arg(ap, size_t) : va_arg(ap, unsigned);
            if (len == 1) v = (unsigned short)v; else if (len == 2) v = (unsigned char)v;
            out_n(&o, v, false, c == 'o' ? 8 : c == 'u' ? 10 : 16, c == 'X', width, prec, left, zero, 0, alt);
        } else if (c == 'c') {
            out_c(&o, (char)va_arg(ap, int));
        } else if (c == 's') {
            out_s(&o, va_arg(ap, const char *), width, prec, left);
        } else if (c == 'p') {
            const void *p = va_arg(ap, const void *);
            if (fmt[1] == 'R' || fmt[1] == 'r') {
                const struct resource *r = p;
                bool raw = fmt[1] == 'r';
                fmt++;
                if (!r) { out_s(&o, "(null)", 0, -1, false); continue; }
                char t[64];
                const char *kind = r->flags & IORESOURCE_IO ? "io  " : r->flags & IORESOURCE_MEM ? "mem " :
                                   r->flags & IORESOURCE_IRQ ? "irq " : "??? ";
                if (r->flags & IORESOURCE_BUS) pcl_snprintf(t, sizeof(t), "[bus %02x-%02x]", r->start, r->end);
                else if (raw) pcl_snprintf(t, sizeof(t), "[%s%#010x-%#010x flags %#lx]", kind, r->start, r->end, r->flags);
                else pcl_snprintf(t, sizeof(t), "[%s%#06x-%#06x]", kind, r->start, r->end);
                out_s(&o, t, 0, -1, false);
            } else {
                out_n(&o, (uintptr_t)p, false, 16, false, width, prec, left, zero, 0, true);
            }
        } else if (c == '%') {
            out_c(&o, '%');
        } else {
            out_c(&o, '%'); out_c(&o, c);
        }
    }
    if (size) buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}
int pcl_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); int n = pcl_vsnprintf(buf, size, fmt, ap); va_end(ap); return n;
}
int pcl_scnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); int n = pcl_vsnprintf(buf, size, fmt, ap); va_end(ap);
    return !size ? 0 : n < (int)size ? n : (int)size - 1;
}
int pcl_sprintf(char *buf, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); int n = pcl_vsnprintf(buf, 4096, fmt, ap); va_end(ap); return n;
}
/* lib/vsprintf.c vsscanf subset: literal text, whitespace, and %[hh|h|l]
 * d i u x with an optional 0x prefix for x/i, as the units' store
 * functions use it ("0x%lx - 0x%lx", "%hx %hx ... %x"). Returns the
 * number of conversions. */
int pcl_sscanf(const char *s, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = 0;
    while (*fmt) {
        if (isspace(*fmt)) { while (isspace(*s)) s++; fmt++; continue; }
        if (*fmt != '%') { if (*s != *fmt) break; s++; fmt++; continue; }
        fmt++;
        int len = 0;
        for (;; fmt++) { if (*fmt == 'h') len = len == 1 ? 2 : 1; else if (*fmt == 'l') len = 3; else break; }
        char c = *fmt++;
        while (isspace(*s)) s++;
        unsigned base = c == 'x' ? 16 : 10;
        bool neg = false;
        if ((c == 'd' || c == 'i') && *s == '-') { neg = true; s++; }
        if ((c == 'x' || c == 'i') && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; base = 16; }
        unsigned long long v = 0; int digits = 0;
        for (;; s++, digits++) {
            int d = isdigit(*s) ? *s - '0' : (lower(*s) >= 'a' && lower(*s) <= 'f') ? lower(*s) - 'a' + 10 : 99;
            if (d >= (int)base) break;
            v = v * base + (unsigned)d;
        }
        if (!digits) break;
        if (neg) v = 0ULL - v;
        if (len == 3) *va_arg(ap, unsigned long *) = (unsigned long)v;
        else if (len == 2) *va_arg(ap, unsigned char *) = (unsigned char)v;
        else if (len == 1) *va_arg(ap, unsigned short *) = (unsigned short)v;
        else *va_arg(ap, unsigned *) = (unsigned)v;
        n++;
    }
    va_end(ap);
    return n;
}

/* ----------------------------------------------------------------- memory */
struct pcl_block { size_t size; size_t pad; };
void *pcl_kmalloc(size_t n, gfp_t f)
{
    (void)f;
    struct pcl_block *b = pcp_zalloc(sizeof(*b) + n);
    if (!b) return 0;
    b->size = n;
    return b + 1;
}
void pcl_kfree(const void *p)
{
    if (!p) return;
    pcp_free((struct pcl_block *)p - 1);
}
void *pcl_krealloc(const void *p, size_t n, gfp_t f)
{
    if (!p) return pcl_kmalloc(n, f);
    size_t old = ((const struct pcl_block *)p - 1)->size;
    void *q = pcl_kmalloc(n, f);
    if (!q) return 0;
    memcpy(q, p, old < n ? old : n);
    pcl_kfree(p);
    return q;
}
char *pcl_kstrdup(const char *s, gfp_t f)
{
    if (!s) return 0;
    size_t n = strlen(s) + 1;
    char *d = pcl_kmalloc(n, f);
    if (d) memcpy(d, s, n);
    return d;
}
void *pcl_kmemdup(const void *s, size_t n, gfp_t f)
{
    void *d = pcl_kmalloc(n, f);
    if (d) memcpy(d, s, n);
    return d;
}
char *pcl_kasprintf(gfp_t f, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    va_list aq; va_copy(aq, ap);
    int n = pcl_vsnprintf(0, 0, fmt, ap);
    va_end(ap);
    char *d = pcl_kmalloc((size_t)n + 1, f);
    if (d) pcl_vsnprintf(d, (size_t)n + 1, fmt, aq);
    va_end(aq);
    return d;
}

/* ---------------------------------------------------------------- logging */
bool pcl_debug;
static void log_text(const char *fmt, va_list ap, const char *prefix, int level)
{
    char line[192];
    if (fmt[0] == '\001' && fmt[1]) { level = fmt[1] == 'c' ? level : fmt[1] - '0'; fmt += 2; }
    int n = prefix ? pcl_snprintf(line, sizeof(line), "%s: ", prefix) : 0;
    if (n < 0 || n >= (int)sizeof(line)) n = 0;
    pcl_vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, ap);
    size_t l = strlen(line);
    while (l && (line[l - 1] == '\n' || line[l - 1] == ' ')) line[--l] = 0;
    pcp_log(level, line);
}
void pcl_printk(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); log_text(fmt, ap, 0, 6); va_end(ap);
}
void pcl_dev_printk(int level, const struct device *dev, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    log_text(fmt, ap, dev ? pcl_dev_name(dev) : 0, level);
    va_end(ap);
}
bool pcl_warn(bool cond, const char *where)
{
    if (cond) { char line[96]; pcl_snprintf(line, sizeof(line), "WARNING at %s", where); pcp_log(4, line); }
    return cond;
}

/* ------------------------------------------- threads, locks, completions */
#define PCL_THREADS 8
static struct task_struct *threads[PCL_THREADS];
static struct task_struct anonymous;     /* `current` outside the port's threads */
struct task_struct *pcl_current(void)
{
    void *self = pcp_self();
    for (unsigned i = 0; i < PCL_THREADS; i++)
        if (threads[i] && threads[i]->native == self && self) return threads[i];
    return &anonymous;
}
void pcl_set_current_state(int s) { pcl_current()->state = s; }
static bool woken_cond(void *arg)
{
    struct task_struct *t = arg;
    return t->woken || t->should_stop;
}
void pcl_schedule(void)
{
    struct task_struct *t = pcl_current();
    if (t == &anonymous || t->state == TASK_RUNNING) { t->state = TASK_RUNNING; return; }
    pcp_wait(woken_cond, t, UINT64_MAX);
    uint32_t f = pcp_irq_save();
    t->woken = false;
    t->state = TASK_RUNNING;
    pcp_irq_restore(f);
}
long pcl_schedule_timeout(long timeout)
{
    struct task_struct *t = pcl_current();
    uint64_t end = pcp_jiffies() + (uint64_t)(timeout < 0 ? 0 : timeout);
    if (t == &anonymous) { pcp_msleep((unsigned)timeout); t->state = TASK_RUNNING; return 0; }
    if (t->state != TASK_RUNNING) pcp_wait(woken_cond, t, end);
    uint32_t f = pcp_irq_save();
    t->woken = false; t->state = TASK_RUNNING;
    pcp_irq_restore(f);
    uint64_t now = pcp_jiffies();
    return now >= end ? 0 : (long)(end - now);
}
/* A wake also counts when the thread is running (it is kept until the
 * thread next sleeps): one CPU, no preemption, and the only producers are
 * interrupts and other threads, so no event is lost between the thread's
 * last look at its events and its schedule(). */
int pcl_wake_up_process(struct task_struct *t)
{
    if (!t) return 0;
    uint32_t f = pcp_irq_save();
    t->woken = true;
    pcp_irq_restore(f);
    pcp_wake();
    return 1;
}
static void thread_main(void *arg)
{
    struct task_struct *t = arg;
    t->native = pcp_self();
    t->result = t->fn(t->arg);
    uint32_t f = pcp_irq_save();
    t->exited = true;
    pcp_irq_restore(f);
    pcp_wake();
}
struct task_struct *pcl_kthread_run(int (*fn)(void *), void *arg, const char *name)
{
    unsigned slot = 0;
    while (slot < PCL_THREADS && threads[slot]) slot++;
    if (slot == PCL_THREADS) return ERR_PTR(-ENOMEM);
    struct task_struct *t = pcl_kmalloc(sizeof(*t), GFP_KERNEL);
    if (!t) return ERR_PTR(-ENOMEM);
    t->fn = fn; t->arg = arg; t->name = name; t->state = TASK_RUNNING;
    threads[slot] = t;
    if (!pcp_thread_start(name, thread_main, t)) { threads[slot] = 0; pcl_kfree(t); return ERR_PTR(-ENOMEM); }
    return t;
}
static bool exited_cond(void *arg) { return ((struct task_struct *)arg)->exited; }
int pcl_kthread_stop(struct task_struct *t)
{
    t->should_stop = true;
    pcl_wake_up_process(t);
    pcp_wait(exited_cond, t, UINT64_MAX);
    int r = t->result;
    for (unsigned i = 0; i < PCL_THREADS; i++) if (threads[i] == t) threads[i] = 0;
    pcl_kfree(t);
    return r;
}
bool pcl_kthread_should_stop(void) { return pcl_current()->should_stop; }

struct mutex_wait { struct mutex *m; void *self; };
static bool mutex_free(void *arg)
{
    struct mutex_wait *w = arg;
    return !w->m->owner || w->m->owner == w->self;
}
void pcl_mutex_init(struct mutex *m) { m->owner = 0; m->depth = 0; }
void pcl_mutex_lock(struct mutex *m)
{
    void *self = pcp_self();
    if (!self) self = &anonymous;
    struct mutex_wait w = { m, self };
    for (;;) {
        uint32_t f = pcp_irq_save();
        if (!m->owner) { m->owner = self; m->depth = 1; pcp_irq_restore(f); return; }
        bool mine = m->owner == self;
        pcp_irq_restore(f);
        if (mine) { pcl_warn(true, "mutex recursion"); m->depth++; return; }
        pcp_wait(mutex_free, &w, UINT64_MAX);
    }
}
void pcl_mutex_unlock(struct mutex *m)
{
    uint32_t f = pcp_irq_save();
    if (m->depth > 1) { m->depth--; pcp_irq_restore(f); return; }
    m->owner = 0; m->depth = 0;
    pcp_irq_restore(f);
    pcp_wake();
}
bool pcl_mutex_is_locked(struct mutex *m) { return m->owner != 0; }
/* include/linux/mutex.h mutex_trylock: 1 when taken, never sleeps. */
bool pcl_mutex_trylock(struct mutex *m)
{
    void *self = pcp_self();
    if (!self) self = &anonymous;
    uint32_t f = pcp_irq_save();
    bool taken = !m->owner;
    if (taken) { m->owner = self; m->depth = 1; }
    pcp_irq_restore(f);
    return taken;
}
static bool rw_read_ok(void *arg) { return !((struct rw_semaphore *)arg)->writer; }
static bool rw_write_ok(void *arg) { struct rw_semaphore *s = arg; return !s->writer && !s->readers; }
void pcl_down_read(struct rw_semaphore *s)
{
    for (;;) {
        uint32_t f = pcp_irq_save();
        if (!s->writer) { s->readers++; pcp_irq_restore(f); return; }
        pcp_irq_restore(f);
        pcp_wait(rw_read_ok, s, UINT64_MAX);
    }
}
void pcl_up_read(struct rw_semaphore *s) { uint32_t f = pcp_irq_save(); s->readers--; pcp_irq_restore(f); pcp_wake(); }
void pcl_down_write(struct rw_semaphore *s)
{
    void *self = pcp_self();
    if (!self) self = &anonymous;
    for (;;) {
        uint32_t f = pcp_irq_save();
        if (!s->writer && !s->readers) { s->writer = self; pcp_irq_restore(f); return; }
        pcp_irq_restore(f);
        pcp_wait(rw_write_ok, s, UINT64_MAX);
    }
}
void pcl_up_write(struct rw_semaphore *s) { uint32_t f = pcp_irq_save(); s->writer = 0; pcp_irq_restore(f); pcp_wake(); }
#define COMPLETION_ALL 0x40000000u
void pcl_complete(struct completion *c)
{
    uint32_t f = pcp_irq_save();
    if (c->done != COMPLETION_ALL) c->done++;
    pcp_irq_restore(f);
    pcp_wake();
}
void pcl_complete_all(struct completion *c)
{
    uint32_t f = pcp_irq_save(); c->done = COMPLETION_ALL; pcp_irq_restore(f); pcp_wake();
}
static bool completion_cond(void *arg) { return ((struct completion *)arg)->done != 0; }
static bool take_completion(struct completion *c)
{
    uint32_t f = pcp_irq_save();
    bool got = c->done != 0;
    if (got && c->done != COMPLETION_ALL) c->done--;
    pcp_irq_restore(f);
    return got;
}
void pcl_wait_for_completion(struct completion *c)
{
    while (!take_completion(c)) pcp_wait(completion_cond, c, UINT64_MAX);
}
unsigned long pcl_wait_for_completion_timeout(struct completion *c, unsigned long timeout)
{
    uint64_t end = pcp_jiffies() + timeout;
    while (!take_completion(c)) {
        if (pcp_jiffies() >= end) return 0;
        pcp_wait(completion_cond, c, end);
    }
    uint64_t now = pcp_jiffies();
    return now >= end ? 1 : (unsigned long)(end - now);
}

/* ----------------------------------------------------------------- timers */
static void timer_fire(void *arg)
{
    struct timer_list *t = arg;
    if (t->function) t->function(t);
}
void pcl_timer_setup(struct timer_list *t, void (*fn)(struct timer_list *), unsigned flags)
{
    memset(&t->t, 0, sizeof(t->t));
    t->function = fn; t->flags = flags; t->t.fn = timer_fire; t->t.arg = t;
}
int pcl_mod_timer(struct timer_list *t, unsigned long expires)
{
    bool was = pcp_timer_cancel(&t->t);
    t->expires = expires;
    pcp_timer_arm(&t->t, expires);
    return was;
}
void pcl_add_timer(struct timer_list *t) { pcp_timer_arm(&t->t, t->expires); }
int pcl_del_timer(struct timer_list *t) { return pcp_timer_cancel(&t->t); }
int pcl_timer_shutdown_sync(struct timer_list *t) { pcp_timer_shutdown_sync(&t->t); return 0; }

/* -------------------------------------------------------------- resources */
struct resource ioport_resource = { .start = 0, .end = IO_SPACE_LIMIT, .name = "PCI IO", .flags = IORESOURCE_IO };
struct resource iomem_resource = { .start = 0, .end = 0xffffffffu, .name = "PCI mem", .flags = IORESOURCE_MEM };
static bool root_level(const struct resource *root)
{ return root == &ioport_resource || root == &iomem_resource || root->pcl_scope; }
static unsigned root_type(const struct resource *root)
{ return root->flags & IORESOURCE_IO ? PCP_SPACE_IO : PCP_SPACE_MEM; }
/* The system holds [start, end] outside the port's own tree. */
static bool system_busy(const struct resource *root, resource_size_t start, resource_size_t end, uint64_t *next)
{
    if (!root_level(root)) return false;
    return pcp_space_busy(root_type(root), start, end, next);
}
/* kernel/resource.c __request_resource, with the system check below a root. */
static struct resource *request_checked(struct resource *root, struct resource *n, bool check);
static struct resource *request_locked(struct resource *root, struct resource *n)
{ return request_checked(root, n, true); }
/* A PCI-PCI bridge window the firmware programmed enters the tree as the
 * hardware decodes it, without the system check its own range would fail. */
int pcl_insert_scope(struct resource *root, struct resource *window)
{ return request_checked(root, window, false) ? -EBUSY : 0; }
static struct resource *request_checked(struct resource *root, struct resource *n, bool check)
{
    resource_size_t start = n->start, end = n->end;
    if (end < start || start < root->start || end > root->end) return root;
    struct resource **p = &root->child;
    for (;;) {
        struct resource *tmp = *p;
        if (!tmp || tmp->start > end) {
            uint64_t next;
            if (check && system_busy(root, start, end, &next)) return root;
            n->sibling = tmp; *p = n; n->parent = root;
            return 0;
        }
        p = &tmp->sibling;
        if (tmp->end < start) continue;
        return tmp;
    }
}
static void claim_root(struct resource *root, struct resource *n)
{
    n->pcl_claimed = false;
    if (!root_level(root) || n->pcl_window) return;
    int h = pcp_space_claim(root_type(root), n->start, n->end, n->name ? n->name : "pcmcia");
    if (h >= 0) { n->pcl_claim = h; n->pcl_claimed = true; }
}
int pcl_request_resource(struct resource *root, struct resource *n)
{
    struct resource *conflict = request_locked(root, n);
    if (conflict) return -EBUSY;
    claim_root(root, n);
    return 0;
}
/* kernel/resource.c __release_resource(old, true): children move up. */
int pcl_release_resource(struct resource *old)
{
    struct resource *parent = old->parent;
    if (!parent) return -EINVAL;
    struct resource **p = &parent->child;
    for (;;) {
        struct resource *tmp = *p;
        if (!tmp) break;
        if (tmp == old) {
            *p = tmp->sibling;
            old->parent = 0;
            if (old->pcl_claimed) { pcp_space_release(old->pcl_claim); old->pcl_claimed = false; }
            return 0;
        }
        p = &tmp->sibling;
    }
    return -EINVAL;
}
/* kernel/resource.c __find_resource_space (v6.12 l. 640-700), old = NULL:
 * each gap between root's children, clipped to [min, max]
 * (resource_clip), the start ALIGNed, then alignf; the first allocation
 * the gap contains wins. Below a root, x86's arch_remove_reservations
 * (arch/x86/kernel/resource.c: the e820 regions and the BIOS ROM are
 * removed from the gap) is the system check: a candidate the system holds
 * moves the gap's start past the holder and the gap is tried again. */
static int find_space(struct resource *root, struct resource *n, resource_size_t size, resource_size_t min,
                      resource_size_t max, resource_size_t align, resource_alignf alignf, void *data)
{
    struct resource *this = root->child;
    struct resource tmp = *n, avail, alloc;
    uint64_t t_start = root->start, t_end;
    if (this && this->start == root->start) { t_start = (uint64_t)this->end + 1; this = this->sibling; }
    for (;;) {
        t_end = this ? (uint64_t)this->start - 1 : root->end;
        uint64_t lo = t_start < min ? min : t_start, hi = t_end > max ? max : t_end;
        while (t_end >= t_start && lo <= hi) {
            uint64_t a = align > 1 ? (lo + align - 1) & ~((uint64_t)align - 1) : lo;
            if (a < lo || a > hi) break;
            avail = tmp; avail.start = (resource_size_t)a; avail.end = (resource_size_t)hi;
            avail.flags = n->flags & ~IORESOURCE_UNSET;
            alloc = avail;
            alloc.start = alignf ? alignf(data, &avail, size, align) : avail.start;
            uint64_t alloc_end = (uint64_t)alloc.start + size - 1;
            if (alloc.start < avail.start || alloc_end > avail.end) break;
            uint64_t next = 0;
            if (system_busy(root, alloc.start, (resource_size_t)alloc_end, &next)) {
                if (next <= lo) break;
                lo = next;
                continue;
            }
            n->start = alloc.start; n->end = (resource_size_t)alloc_end;
            return 0;
        }
        if (!this || this->end == root->end) break;
        t_start = (uint64_t)this->end + 1;
        this = this->sibling;
    }
    return -EBUSY;
}
/* kernel/resource.c find_resource_space (v6.12): the space a new resource
 * of `size` would get in root under the constraint, without taking it
 * (setup-bus.c pbus_upstream_space_available asks it). */
int pcl_find_resource_space(struct resource *root, struct resource *n, resource_size_t size,
                            struct resource_constraint *c)
{
    return find_space(root, n, size, c->min, c->max, c->align, c->alignf, c->alignf_data);
}
int pcl_allocate_resource(struct resource *root, struct resource *n, resource_size_t size, resource_size_t min,
                          resource_size_t max, resource_size_t align, resource_alignf alignf, void *data)
{
    if (!size) return -EINVAL;
    if (n->parent) {                    /* kernel/resource.c reallocate_resource is not used by the port */
        return -EBUSY;
    }
    int e = find_space(root, n, size, min, max, align, alignf, data);
    if (e) return e;
    return request_locked(root, n) ? -EBUSY : (claim_root(root, n), 0);
}
/* kernel/resource.c __adjust_resource (v6.12): the new extent must stay in
 * the parent, clear of the neighbours, and keep every child. A range taken
 * below a system scope is checked against the system for what it adds and
 * its registry claim is replaced by one of the new extent (registry claims
 * are exclusive, so the old one goes first; it is taken again if the new
 * one is refused; nothing else runs in between on this non-preemptive
 * kernel). */
int pcl_adjust_resource(struct resource *res, resource_size_t start, resource_size_t size)
{
    struct resource *tmp, *parent = res->parent;
    resource_size_t end = start + size - 1;
    if (!size || end < start) return -EINVAL;
    if (parent) {
        if (start < parent->start || end > parent->end) return -EBUSY;
        if (res->sibling && res->sibling->start <= end) return -EBUSY;
        tmp = parent->child;
        if (tmp != res) {
            while (tmp->sibling != res) tmp = tmp->sibling;
            if (start <= tmp->end) return -EBUSY;
        }
    }
    for (tmp = res->child; tmp; tmp = tmp->sibling)
        if (tmp->start < start || tmp->end > end) return -EBUSY;
    if (parent && root_level(parent)) {
        uint64_t next;
        if (start < res->start && system_busy(parent, start, res->start - 1, &next)) return -EBUSY;
        if (end > res->end && system_busy(parent, res->end + 1, end, &next)) return -EBUSY;
    }
    if (res->pcl_claimed) {
        int old = res->pcl_claim;
        pcp_space_release(old);
        int h = pcp_space_claim(root_type(parent), start, end, res->name ? res->name : "pcmcia");
        if (h < 0) {
            res->pcl_claim = pcp_space_claim(root_type(parent), res->start, res->end, res->name ? res->name : "pcmcia");
            res->pcl_claimed = res->pcl_claim >= 0;
            return -EBUSY;
        }
        res->pcl_claim = h;
    }
    res->start = start;
    res->end = end;
    return 0;
}
/* kernel/resource.c __request_region: a BUSY child of parent; a range a
 * non-busy child already covers nests inside it, as Linux does. */
struct resource *pcl_request_region(struct resource *parent, resource_size_t start, resource_size_t n,
                                    const char *name, int flags)
{
    struct resource *res = pcl_kmalloc(sizeof(*res), GFP_KERNEL);
    if (!res) return 0;
    res->name = name; res->start = start; res->end = start + n - 1;
    res->flags = (parent->flags & IORESOURCE_TYPE_BITS) | IORESOURCE_BUSY | (unsigned long)flags;
    for (;;) {
        struct resource *conflict = request_locked(parent, res);
        if (!conflict) { claim_root(parent, res); return res; }
        if (conflict != parent && !(conflict->flags & IORESOURCE_BUSY) &&
            conflict->start <= res->start && conflict->end >= res->end) {
            parent = conflict;
            continue;
        }
        pcl_kfree(res);
        return 0;
    }
}
void pcl_release_region(struct resource *parent, resource_size_t start, resource_size_t n)
{
    resource_size_t end = start + n - 1;
    for (;;) {
        struct resource *res = parent->child;
        while (res && !(res->start <= start && res->end >= end)) res = res->sibling;
        if (!res) { pcl_warn(true, "release_region: no region"); return; }
        if (!(res->flags & IORESOURCE_BUSY) || res->start != start || res->end != end) { parent = res; continue; }
        pcl_release_resource(res);
        pcl_kfree(res);
        return;
    }
}

/* ---------------------------------------------------------- the interrupt */
struct pcl_irq_action { irq_handler_t handler; void *dev; unsigned irq; char owner[24]; bool used; };
#define PCL_IRQ_ACTIONS 12
static struct pcl_irq_action actions[PCL_IRQ_ACTIONS];
static unsigned action_serial;
/* kernel/irq/pm.c: between suspend_device_irqs and resume_device_irqs the
 * actions of the port (none is IRQF_NO_SUSPEND) do not run. The port's
 * lines may be shared with the system's drivers, so the line itself stays
 * as it is; the sockets' own events are masked by yenta_sock_suspend. */
static volatile bool irqs_suspended;
void pcl_suspend_device_irqs(void) { uint32_t f = pcp_irq_save(); irqs_suspended = true; pcp_irq_restore(f); }
void pcl_resume_device_irqs(void) { uint32_t f = pcp_irq_save(); irqs_suspended = false; pcp_irq_restore(f); }
static bool irq_trampoline(unsigned irq, void *cookie)
{
    struct pcl_irq_action *a = cookie;
    if (irqs_suspended) return false;
    return a->used && a->irq == irq && a->handler((int)irq, a->dev) != IRQ_NONE;
}
int pcl_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev)
{
    if (!irq || irq >= NR_IRQS || !handler) return -EINVAL;
    unsigned slot = 0;
    while (slot < PCL_IRQ_ACTIONS && actions[slot].used) slot++;
    if (slot == PCL_IRQ_ACTIONS) return -ENOMEM;
    struct pcl_irq_action *a = &actions[slot];
    a->handler = handler; a->dev = dev; a->irq = irq; a->used = true;
    pcl_snprintf(a->owner, sizeof(a->owner), "%.12s.%u", name ? name : "pcmcia", ++action_serial);
    int e = pcp_irq_attach(irq, irq_trampoline, a, a->owner, (flags & IRQF_SHARED) != 0);
    if (e) { a->used = false; return e < 0 ? e : -EBUSY; }
    return 0;
}
const void *pcl_free_irq(unsigned int irq, void *dev)
{
    for (unsigned i = 0; i < PCL_IRQ_ACTIONS; i++) {
        struct pcl_irq_action *a = &actions[i];
        if (!a->used || a->irq != irq || a->dev != dev) continue;
        pcp_irq_detach(irq, a);
        a->used = false;
        return a->owner;
    }
    pcl_warn(true, "free_irq: no action");
    return 0;
}
/* kernel/irq/autoprobe.c (v6.12) probe_irq_on and probe_irq_mask, step by
 * step on the platform's per-line states (platform.h; the kernel keeps
 * them in arch/irq_autoprobe.c). Round 2, lead decision 1: yenta's ISA
 * probe (yenta_probe_irq, isa_probe=1, isa_interrupts 0x0ef8) and
 * pcmcia_setup_irq's choice (an exclusive ISA line, else a shared one, else
 * the PCI line) run as upstream. probing_active is the mutex Linux takes in
 * probe_irq_on and drops in probe_irq_mask. */
static DEFINE_MUTEX(probing_active);
unsigned long pcl_probe_irq_on(void)
{
    unsigned long mask = 0;
    mutex_lock(&probing_active);
    /* "something may have generated an irq long ago and we want to flush
     * such a longstanding irq before considering it as spurious." */
    pcp_irq_probe_startup(pcp_irq_probe_lines(), false);
    /* Wait for longstanding interrupts to trigger. */
    msleep(20);
    /* "enable any unassigned irqs (we must startup again here because if a
     * longstanding irq happened in the previous stage, it may have masked
     * itself)" */
    pcp_irq_probe_startup(pcp_irq_probe_lines(), true);
    /* Wait for spurious interrupts to trigger */
    msleep(100);
    /* Now filter out any obviously spurious interrupts */
    u32 autodetect = pcp_irq_probe_autodetect(), waiting = pcp_irq_probe_waiting();
    for (unsigned i = 0; i < 32 && i < NR_IRQS; i++) {
        if (!(autodetect & (1u << i))) continue;
        /* It triggered already - consider it spurious. */
        if (!(waiting & (1u << i))) pcp_irq_probe_shutdown(1u << i);
        else mask |= 1ul << i;
    }
    return mask;
}
unsigned int pcl_probe_irq_mask(unsigned long val)
{
    unsigned int mask = 0;
    u32 autodetect = pcp_irq_probe_autodetect(), waiting = pcp_irq_probe_waiting();
    for (unsigned i = 0; i < NR_IRQS; i++) {
        if (!(autodetect & (1u << i))) continue;
        if (i < 16 && !(waiting & (1u << i))) mask |= 1u << i;
        pcp_irq_probe_shutdown(1u << i);
    }
    mutex_unlock(&probing_active);
    return mask & val;
}

/* -------------------------------------------------------------- ioremap */
struct pcl_map { void *virt; size_t bytes; };
#define PCL_MAPS 24
static struct pcl_map maps[PCL_MAPS];
void *pcl_ioremap(phys_addr_t phys, size_t bytes)
{
    void *v = pcp_ioremap(phys, bytes);
    if (!v) return 0;
    for (unsigned i = 0; i < PCL_MAPS; i++) if (!maps[i].virt) { maps[i].virt = v; maps[i].bytes = bytes; return v; }
    pcp_iounmap(v, bytes);
    return 0;
}
void pcl_iounmap(volatile void *v)
{
    if (!v) return;
    for (unsigned i = 0; i < PCL_MAPS; i++)
        if (maps[i].virt == (void *)v) { pcp_iounmap(maps[i].virt, maps[i].bytes); maps[i].virt = 0; return; }
    pcl_warn(true, "iounmap: unknown mapping");
}

/* ----------------------------------------------------------- driver core */
static LIST_HEAD(device_list);
static LIST_HEAD(driver_list);
static LIST_HEAD(interface_list);
#define PCL_CLASSES 4
static const struct class *classes[PCL_CLASSES];
int pcl_dev_set_name(struct device *d, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    pcl_vsnprintf(d->pcl_name, sizeof(d->pcl_name), fmt, ap);
    va_end(ap);
    d->kobj.name = d->pcl_name;
    return 0;
}
/* drivers/base/core.c dev_name: init_name, else the kobject's name (NULL
 * before dev_set_name, as ds.c pcmcia_device_add's devname shows). */
const char *pcl_dev_name(const struct device *d)
{
    if (d->init_name) return d->init_name;
    return d->pcl_name[0] ? d->pcl_name : 0;
}
void pcl_dev_init_name(struct device *d)
{
    if (!d->pcl_name[0] && d->init_name) pcl_dev_set_name(d, "%s", d->init_name);
}
void pcl_device_initialize(struct device *d)
{
    if (d->pcl_initialized) return;
    kref_init(&d->pcl_ref);
    INIT_LIST_HEAD(&d->pcl_node);
    pcl_mutex_init(&d->pcl_lock);
    d->pcl_initialized = true;
}
struct device *pcl_get_device(struct device *d)
{
    if (d) kref_get(&d->pcl_ref);
    return d;
}
static void device_release(struct kref *k)
{
    struct device *d = container_of(k, struct device, pcl_ref);
    if (d->release) d->release(d);
    else if (d->class && d->class->dev_release) d->class->dev_release(d);
}
void pcl_put_device(struct device *d)
{
    if (d) kref_put(&d->pcl_ref, device_release);
}
/* drivers/base/dd.c really_probe: bus probe, else driver probe. */
static int really_probe(struct device *d, struct device_driver *drv)
{
    d->driver = drv;
    int e = d->bus && d->bus->probe ? d->bus->probe(d) : drv->probe ? drv->probe(d) : 0;
    if (e) d->driver = 0;
    return e;
}
static int try_attach(struct device *d, struct device_driver *drv)
{
    if (d->driver || !d->bus || d->bus != drv->bus) return 0;
    if (d->bus->match && d->bus->match(d, drv) <= 0) return 0;
    device_lock(d);
    int e = d->driver ? 0 : really_probe(d, drv);
    device_unlock(d);
    return e ? 0 : 1;
}
int pcl_device_attach(struct device *d)
{
    struct device_driver *drv;
    list_for_each_entry(drv, &driver_list, pcl_node)
        if (try_attach(d, drv) && d->driver) return 1;
    return 0;
}
void pcl_device_release_driver(struct device *d)
{
    device_lock(d);
    if (d->driver) {
        if (d->bus && d->bus->remove) d->bus->remove(d);
        else if (d->driver->remove) d->driver->remove(d);
        d->driver = 0;
    }
    device_unlock(d);
}
int pcl_device_add(struct device *d)
{
    pcl_device_initialize(d);
    pcl_dev_init_name(d);
    pcl_get_device(d);
    list_add_tail(&d->pcl_node, &device_list);
    d->pcl_registered = true;
    if (d->bus && d->bus->dev_groups) pcl_sysfs_create_groups(&d->kobj, d->bus->dev_groups);
    if (d->groups) pcl_sysfs_create_groups(&d->kobj, d->groups);
    if (d->class) {
        struct class_interface *ci;
        list_for_each_entry(ci, &interface_list, node)
            if (ci->class == d->class && ci->add_dev) ci->add_dev(d);
    }
    if (d->bus) pcl_device_attach(d);
    pccard_device_event(d, true);
    return 0;
}
void pcl_device_del(struct device *d)
{
    if (!d->pcl_registered) return;
    if (d->class) {
        struct class_interface *ci;
        list_for_each_entry(ci, &interface_list, node)
            if (ci->class == d->class && ci->remove_dev) ci->remove_dev(d);
    }
    pccard_device_event(d, false);
    if (d->bus) pcl_device_release_driver(d);
    d->pcl_registered = false;
    list_del_init(&d->pcl_node);
    for (unsigned i = 0; i < PCL_DEV_GROUPS; i++) d->pcl_attrs[i] = (struct pcl_groups_ref){ 0 };
    pcl_put_device(d);
}
int pcl_device_register(struct device *d) { pcl_device_initialize(d); return pcl_device_add(d); }
void pcl_device_unregister(struct device *d) { pcl_device_del(d); pcl_put_device(d); }
int pcl_driver_register(struct device_driver *drv)
{
    list_add_tail(&drv->pcl_node, &driver_list);
    drv->pcl_registered = true;
    return pcl_driver_attach(drv);
}
void pcl_driver_unregister(struct device_driver *drv)
{
    if (!drv->pcl_registered) return;
    struct device *d, *n;
    list_for_each_entry_safe(d, n, &device_list, pcl_node)
        if (d->driver == drv) pcl_device_release_driver(d);
    list_del(&drv->pcl_node);
    drv->pcl_registered = false;
}
int pcl_driver_attach(struct device_driver *drv)
{
    struct device *d, *n;
    list_for_each_entry_safe(d, n, &device_list, pcl_node) try_attach(d, drv);
    return 0;
}
int pcl_bus_for_each_dev(const struct bus_type *bus, struct device *start, void *data,
                         int (*fn)(struct device *, void *))
{
    struct device *d, *n;
    bool started = !start;
    list_for_each_entry_safe(d, n, &device_list, pcl_node) {
        if (!started) { if (d == start) started = true; continue; }
        if (d->bus != bus) continue;
        int e = fn(d, data);
        if (e) return e;
    }
    return 0;
}
int pcl_bus_rescan_devices(const struct bus_type *bus)
{
    struct device *d, *n;
    list_for_each_entry_safe(d, n, &device_list, pcl_node)
        if (d->bus == bus && !d->driver) pcl_device_attach(d);
    return 0;
}
int pcl_bus_register(const struct bus_type *bus) { (void)bus; return 0; }
void pcl_bus_unregister(const struct bus_type *bus) { (void)bus; }
int pcl_class_register(const struct class *c)
{
    for (unsigned i = 0; i < PCL_CLASSES; i++) if (!classes[i]) { classes[i] = c; return 0; }
    return -ENOMEM;
}
void pcl_class_unregister(const struct class *c)
{
    for (unsigned i = 0; i < PCL_CLASSES; i++) if (classes[i] == c) classes[i] = 0;
    if (c->class_release) c->class_release(c);
}
/* drivers/base/class.c class_interface_register: add_dev for every device
 * of the class already registered. */
int pcl_class_interface_register(struct class_interface *ci)
{
    list_add_tail(&ci->node, &interface_list);
    struct device *d, *n;
    list_for_each_entry_safe(d, n, &device_list, pcl_node)
        if (d->class == ci->class && ci->add_dev) ci->add_dev(d);
    return 0;
}
void pcl_class_interface_unregister(struct class_interface *ci)
{
    struct device *d, *n;
    list_for_each_entry_safe(d, n, &device_list, pcl_node)
        if (d->class == ci->class && ci->remove_dev) ci->remove_dev(d);
    list_del(&ci->node);
}
int pcl_kobject_uevent(struct kobject *k, enum kobject_action a) { (void)k; (void)a; return 0; }
int pcl_add_uevent_var(struct kobj_uevent_env *env, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = pcl_vsnprintf(env->buf + env->buflen, sizeof(env->buf) - (size_t)env->buflen, fmt, ap);
    va_end(ap);
    if (n < 0 || env->buflen + n + 1 > (int)sizeof(env->buf)) return -ENOMEM;
    env->buflen += n + 1; env->envp_idx++;
    return 0;
}

/* sysfs: the attribute groups and files a device carries, so the glue can
 * read and write them by name as Linux's user space does (pcmciautils
 * pcmcia-socket-startup writes available_resources_*; pccardctl eject
 * writes card_eject). */
static struct device *kobj_device(struct kobject *k) { return container_of(k, struct device, kobj); }
static int attach_ref(struct device *d, struct pcl_groups_ref r)
{
    for (unsigned i = 0; i < PCL_DEV_GROUPS; i++) {
        struct pcl_groups_ref *s = &d->pcl_attrs[i];
        if (!s->groups && !s->group && !s->attr) { *s = r; return 0; }
    }
    return -ENOMEM;
}
static void detach_ref(struct device *d, const void *p)
{
    for (unsigned i = 0; i < PCL_DEV_GROUPS; i++) {
        struct pcl_groups_ref *s = &d->pcl_attrs[i];
        if ((const void *)s->groups == p || (const void *)s->group == p || (const void *)s->attr == p)
            *s = (struct pcl_groups_ref){ 0 };
    }
}
int pcl_sysfs_create_group(struct kobject *k, const struct attribute_group *g)
{ return attach_ref(kobj_device(k), (struct pcl_groups_ref){ .group = g }); }
void pcl_sysfs_remove_group(struct kobject *k, const struct attribute_group *g) { detach_ref(kobj_device(k), g); }
int pcl_sysfs_create_groups(struct kobject *k, const struct attribute_group **g)
{ return attach_ref(kobj_device(k), (struct pcl_groups_ref){ .groups = g }); }
void pcl_sysfs_remove_groups(struct kobject *k, const struct attribute_group **g) { detach_ref(kobj_device(k), g); }
int pcl_device_create_file(struct device *d, const struct device_attribute *a)
{ return attach_ref(d, (struct pcl_groups_ref){ .attr = (struct device_attribute *)a }); }
void pcl_device_remove_file(struct device *d, const struct device_attribute *a) { detach_ref(d, a); }
int pcl_driver_create_file(struct device_driver *drv, const struct driver_attribute *a) { (void)drv; (void)a; return 0; }
void pcl_driver_remove_file(struct device_driver *drv, const struct driver_attribute *a) { (void)drv; (void)a; }
static struct device_attribute *group_find(const struct attribute_group *g, const char *name)
{
    if (!g || !g->attrs) return 0;
    for (struct attribute **a = g->attrs; *a; a++)
        if (!strcmp((*a)->name, name)) return container_of(*a, struct device_attribute, attr);
    return 0;
}
struct device_attribute *pcl_sysfs_find(struct device *d, const char *name)
{
    for (unsigned i = 0; i < PCL_DEV_GROUPS; i++) {
        struct pcl_groups_ref *s = &d->pcl_attrs[i];
        if (s->attr && !strcmp(s->attr->attr.name, name)) return s->attr;
        struct device_attribute *a = group_find(s->group, name);
        if (a) return a;
        for (const struct attribute_group *const *g = s->groups; g && *g; g++)
            if ((a = group_find(*g, name))) return a;
    }
    return 0;
}
int pcl_sysfs_emit(char *buf, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); int n = pcl_vsnprintf(buf, PAGE_SIZE, fmt, ap); va_end(ap);
    return n < PAGE_SIZE ? n : PAGE_SIZE - 1;
}
int pcl_sysfs_emit_at(char *buf, int at, const char *fmt, ...)
{
    if (at < 0 || at >= PAGE_SIZE) return 0;
    va_list ap; va_start(ap, fmt); int n = pcl_vsnprintf(buf + at, (size_t)(PAGE_SIZE - at), fmt, ap); va_end(ap);
    return n < PAGE_SIZE - at ? n : PAGE_SIZE - at - 1;
}

/* --------------------------------------------------------------- crc32 */
/* lib/crc32.c crc32_le: the reflected IEEE 802.3 polynomial 0xedb88320,
 * no pre- or post-inversion (callers seed it; ds.c seeds 0). */
u32 pcl_crc32_le(u32 crc, const void *p, size_t len)
{
    const u8 *b = p;
    while (len--) {
        crc ^= *b++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return crc;
}

/* ------------------------------------------------------------- firmware */
struct pcl_firmware_file { const char *name; const u8 *data; size_t size; };
extern const struct pcl_firmware_file pcl_firmware_files[];
extern const unsigned pcl_firmware_count;
int pcl_request_firmware(const struct firmware **out, const char *name, struct device *d)
{
    (void)d;
    *out = 0;
    for (unsigned i = 0; i < pcl_firmware_count; i++) {
        if (strcmp(pcl_firmware_files[i].name, name)) continue;
        struct firmware *fw = pcl_kmalloc(sizeof(*fw), GFP_KERNEL);
        if (!fw) return -ENOMEM;
        fw->data = pcl_firmware_files[i].data; fw->size = pcl_firmware_files[i].size;
        *out = fw;
        return 0;
    }
    return -ENOENT;
}
void pcl_release_firmware(const struct firmware *fw) { pcl_kfree(fw); }

/* ------------------------------------------------------- start the core */
/* drivers/pcmcia/Makefile link order and initcall levels: cs.c
 * (subsys_initcall init_pcmcia_cs), rsrc_nonstatic.c (module_init
 * nonstatic_sysfs_init), ds.c (fs_initcall init_pcmcia_bus), then the
 * socket driver yenta_socket.c (module_pci_driver) and the 16-bit card
 * drivers. */
int pcl_initcall_cs(void);
int pcl_initcall_rsrc_nonstatic(void);
int pcl_initcall_ds(void);
int pcl_initcall_yenta_socket(void);
int pcmcia_core_start(void)
{
    int e = pcl_initcall_cs();
    if (!e) e = pcl_initcall_rsrc_nonstatic();
    if (!e) e = pcl_initcall_ds();
    return e;
}
