/* SPDX-License-Identifier: MIT
 * fx-nv30 round 1: the Linux kernel services of ciuki_nv61_linux.h for the
 * unmodified Linux v6.1.100 nvkm/nvif units, implemented over the owner's
 * callbacks (nv61.h, struct nv61_io). One port instance exists at a time
 * (one NV30/NV40 board per display owner); its environment is set by
 * device.c for the duration of every port operation.
 *
 * Freestanding: memcpy, memset, memmove, memcmp, strlen, strcmp and strncmp
 * come from the kernel (or the host libc in the host test); everything else
 * the units call is here. */
#include <ciuki_nv61_linux.h>
#include "port.h"

struct ciuki_nv61_env *ciuki_nv61_env;
struct workqueue_struct *system_wq;

static struct ciuki_nv61_env *env(void) { return ciuki_nv61_env; }

void ciuki_nv61_log(const char *text)
{
    struct ciuki_nv61_env *e = env();
    if (e && e->io.log)
        e->io.log(e->io.ctx, text);
}

/* ---- allocation: a 16-byte header keeps the size for krealloc ------------ */
void *ciuki_nv61_kmalloc(size_t size, gfp_t flags)
{
    struct ciuki_nv61_env *e = env();
    size_t *p;
    if (!e || size > 0x7fffffffu - 16)
        return NULL;
    p = e->io.alloc(e->io.ctx, size + 16);
    if (!p)
        return NULL;
    p[0] = size;
    e->allocations++;
    if (flags & __GFP_ZERO)
        memset((char *)p + 16, 0, size);
    return (char *)p + 16;
}

void ciuki_nv61_kfree(const void *ptr)
{
    struct ciuki_nv61_env *e = env();
    if (!ptr || IS_ERR(ptr))
        return;
    e->allocations--;
    e->io.free(e->io.ctx, (char *)ptr - 16);
}

void *ciuki_nv61_krealloc(const void *ptr, size_t size, gfp_t flags)
{
    void *n;
    size_t old;
    if (!ptr)
        return ciuki_nv61_kmalloc(size, flags);
    if (!size) {
        ciuki_nv61_kfree(ptr);
        return (void *)16;   /* ZERO_SIZE_PTR */
    }
    old = *(const size_t *)((const char *)ptr - 16);
    n = ciuki_nv61_kmalloc(size, flags & ~__GFP_ZERO);
    if (!n)
        return NULL;
    memcpy(n, ptr, old < size ? old : size);
    if ((flags & __GFP_ZERO) && size > old)
        memset((char *)n + old, 0, size - old);
    ciuki_nv61_kfree(ptr);
    return n;
}

char *ciuki_nv61_kstrndup(const char *s, size_t max, gfp_t gfp)
{
    size_t n;
    char *d;
    if (!s)
        return NULL;
    n = ciuki_nv61_strnlen(s, max);
    d = ciuki_nv61_kmalloc(n + 1, gfp);
    if (d) {
        memcpy(d, s, n);
        d[n] = 0;
    }
    return d;
}

char *ciuki_nv61_kstrdup(const char *s, gfp_t gfp) { return s ? ciuki_nv61_kstrndup(s, strlen(s), gfp) : NULL; }

void *ciuki_nv61_kmemdup(const void *src, size_t len, gfp_t gfp)
{
    void *d = ciuki_nv61_kmalloc(len, gfp);
    if (d)
        memcpy(d, src, len);
    return d;
}

/* ---- strings ------------------------------------------------------------- */
size_t ciuki_nv61_strnlen(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n])
        n++;
    return n;
}

char *ciuki_nv61_strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c)
            return (char *)s;
        if (!*s)
            return NULL;
    }
}

size_t ciuki_nv61_strcspn(const char *s, const char *reject)
{
    size_t n = 0;
    while (s[n] && !ciuki_nv61_strchr(reject, s[n]))
        n++;
    return n;
}

int ciuki_nv61_strncasecmp(const char *a, const char *b, size_t n)
{
    while (n--) {
        int ca = tolower((unsigned char)*a++), cb = tolower((unsigned char)*b++);
        if (ca != cb || !ca)
            return ca - cb;
    }
    return 0;
}

int ciuki_nv61_strcasecmp(const char *a, const char *b) { return ciuki_nv61_strncasecmp(a, b, (size_t)-1); }

char *ciuki_nv61_strncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++)
        d[i] = s[i];
    for (; i < n; i++)
        d[i] = 0;
    return d;
}

ssize_t ciuki_nv61_strscpy(char *d, const char *s, size_t n)
{
    size_t i;
    if (!n)
        return -E2BIG;
    for (i = 0; i + 1 < n && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
    return s[i] ? -E2BIG : (ssize_t)i;
}

size_t ciuki_nv61_strlcpy(char *d, const char *s, size_t n)
{
    size_t len = strlen(s);
    if (n) {
        size_t c = len >= n ? n - 1 : len;
        memcpy(d, s, c);
        d[c] = 0;
    }
    return len;
}

/* lib/kstrtox.c semantics: optional sign (signed only), base prefix when
 * base is 0 or 16, one trailing newline, nothing else. */
static int parse_ull(const char *s, unsigned int base, unsigned long long *res)
{
    unsigned long long v = 0;
    int digits = 0;
    if (base == 0 || base == 16) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            s += 2;
            base = 16;
        } else if (base == 0) {
            base = s[0] == '0' ? 8 : 10;
        }
    }
    for (; *s && *s != '\n'; s++) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'z') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') d = *s - 'A' + 10;
        else return -EINVAL;
        if (d >= (int)base)
            return -EINVAL;
        if (v > div64_u64(~0ULL - (unsigned)d, base))   /* no __udivdi3 in the kernel */
            return -ERANGE;
        v = v * base + (unsigned)d;
        digits++;
    }
    if (*s == '\n' && s[1])
        return -EINVAL;
    if (!digits)
        return -EINVAL;
    *res = v;
    return 0;
}

int ciuki_nv61_kstrtoul(const char *s, unsigned int base, unsigned long *res)
{
    unsigned long long v;
    int r;
    if (*s == '+')
        s++;
    r = parse_ull(s, base, &v);
    if (r)
        return r;
    if (v > ULONG_MAX)
        return -ERANGE;
    *res = (unsigned long)v;
    return 0;
}

int ciuki_nv61_kstrtol(const char *s, unsigned int base, long *res)
{
    unsigned long long v;
    int neg = 0, r;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    r = parse_ull(s, base, &v);
    if (r)
        return r;
    if (neg ? v > (unsigned long long)LONG_MAX + 1 : v > (unsigned long long)LONG_MAX)
        return -ERANGE;
    *res = neg ? (long)(0 - v) : (long)v;
    return 0;
}

/* ---- vsnprintf: the conversions printk/snprintf callers of these units use */
struct out { char *buf; size_t size, len; };

static void put(struct out *o, char c)
{
    if (o->len + 1 < o->size)
        o->buf[o->len] = c;
    o->len++;
}

static void put_num(struct out *o, unsigned long long v, unsigned base, int upper, int neg, int width, int zero, int left, int prec)
{
    char tmp[24];
    int n = 0, i, pad;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        u64 r;
        v = ciuki_nv61_div64_u64_rem(v, base, &r);
        tmp[n++] = digits[r];
    } while (v && n < (int)sizeof(tmp));
    while (n < prec && n < (int)sizeof(tmp))
        tmp[n++] = '0';
    pad = width - n - neg;
    if (!left && !zero)
        for (i = 0; i < pad; i++) put(o, ' ');
    if (neg)
        put(o, '-');
    if (!left && zero)
        for (i = 0; i < pad; i++) put(o, '0');
    while (n)
        put(o, tmp[--n]);
    if (left)
        for (i = 0; i < pad; i++) put(o, ' ');
}

int ciuki_nv61_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };
    for (; *fmt; fmt++) {
        int width = 0, zero = 0, left = 0, prec = -1, lng = 0, size_t_mod = 0;
        if (*fmt != '%') {
            put(&o, *fmt);
            continue;
        }
        fmt++;
        for (;; fmt++) {
            if (*fmt == '0') zero = 1;
            else if (*fmt == '-') left = 1;
            else if (*fmt == '+' || *fmt == ' ' || *fmt == '#') continue;
            else break;
        }
        if (*fmt == '*') { width = va_arg(ap, int); fmt++; }
        else while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            fmt++;
            prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + (*fmt++ - '0');
        }
        while (*fmt == 'l') { lng++; fmt++; }
        if (*fmt == 'h') { fmt++; if (*fmt == 'h') fmt++; }
        if (*fmt == 'z') { size_t_mod = 1; fmt++; }
        switch (*fmt) {
        case 'd': case 'i': {
            long long v = lng >= 2 ? va_arg(ap, long long) : lng == 1 ? va_arg(ap, long) :
                          size_t_mod ? (long long)va_arg(ap, ssize_t) : va_arg(ap, int);
            put_num(&o, v < 0 ? 0 - (unsigned long long)v : (unsigned long long)v, 10, 0, v < 0, width, zero, left, prec);
            break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            unsigned long long v = lng >= 2 ? va_arg(ap, unsigned long long) : lng == 1 ? va_arg(ap, unsigned long) :
                                   size_t_mod ? va_arg(ap, size_t) : va_arg(ap, unsigned int);
            put_num(&o, v, *fmt == 'u' ? 10 : *fmt == 'o' ? 8 : 16, *fmt == 'X', 0, width, zero, left, prec);
            break;
        }
        case 'p': {
            void *p = va_arg(ap, void *);
            while (fmt[1] >= 'a' && fmt[1] <= 'z' && fmt[1] != 'x')   /* %pK, %ps ... print the value */
                fmt++;
            put(&o, '0'); put(&o, 'x');
            put_num(&o, (unsigned long long)(uintptr_t)p, 16, 0, 0, 0, 0, 0, -1);
            break;
        }
        case 'c':
            put(&o, (char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            int n, i;
            if (!s) s = "(null)";
            n = (int)ciuki_nv61_strnlen(s, prec >= 0 ? (size_t)prec : (size_t)-1);
            if (!left) for (i = n; i < width; i++) put(&o, ' ');
            for (i = 0; i < n; i++) put(&o, s[i]);
            if (left) for (i = n; i < width; i++) put(&o, ' ');
            break;
        }
        case '%':
            put(&o, '%');
            break;
        default:
            put(&o, '%');
            if (*fmt) put(&o, *fmt);
            else fmt--;
            break;
        }
    }
    if (size)
        buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}

int ciuki_nv61_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = ciuki_nv61_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

static int vlog(const char *prefix, const char *fmt, va_list ap)
{
    char line[256];
    size_t p = 0;
    int n;
    if (fmt[0] == KERN_SOH[0] && fmt[1]) {
        fmt += 2;   /* the level is part of the owner's log record, not the text */
    }
    if (prefix) {
        n = ciuki_nv61_snprintf(line, sizeof(line), "%s", prefix);
        p = n < (int)sizeof(line) ? (size_t)n : sizeof(line) - 1;
    }
    n = ciuki_nv61_vsnprintf(line + p, sizeof(line) - p, fmt, ap);
    ciuki_nv61_log(line);
    return n;
}

int ciuki_nv61_printk(const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vlog(NULL, fmt, ap);
    va_end(ap);
    return n;
}

int ciuki_nv61_dev_printk(const char *level, const struct device *dev, const char *fmt, ...)
{
    char prefix[48];
    va_list ap;
    int n;
    (void)level;
    ciuki_nv61_snprintf(prefix, sizeof(prefix), "nouveau %s: ", dev_name(dev));
    va_start(ap, fmt);
    n = vlog(prefix, fmt, ap);
    va_end(ap);
    return n;
}

void ciuki_nv61_warn(const char *file, int line)
{
    char text[160];
    if (env())
        env()->stats.warnings++;
    ciuki_nv61_snprintf(text, sizeof(text), "nouveau61: WARNING at %s:%d", file, line);
    ciuki_nv61_log(text);
}

/* No panic path: a BUG() quarantines the port; the owner then refuses
 * every further request and recovers through the display fallback. */
void ciuki_nv61_bug(const char *file, int line)
{
    char text[160];
    if (env()) {
        env()->stats.bugs++;
        env()->quarantined = 1;
    }
    ciuki_nv61_snprintf(text, sizeof(text), "nouveau61: BUG at %s:%d (port quarantined)", file, line);
    ciuki_nv61_log(text);
}

void ciuki_nv61_lock_fault(const char *what, const void *lock)
{
    char text[128];
    if (env())
        env()->stats.lock_faults++;
    ciuki_nv61_snprintf(text, sizeof(text), "nouveau61: lock fault: %s (%p)", what, lock);
    ciuki_nv61_log(text);
}

/* ---- arithmetic and bitmaps ---------------------------------------------- */
u64 ciuki_nv61_div64_u64_rem(u64 n, u64 d, u64 *rem)
{
    u64 q = 0, r = 0;
    int i;
    if (!d) {
        ciuki_nv61_bug(__FILE__, __LINE__);
        *rem = 0;
        return ~0ULL;
    }
    if (!(n >> 32) && !(d >> 32)) {
        /* 32-bit operands: the compiler's native 32-bit division */
        u32 n32 = (u32)n, d32 = (u32)d;
        *rem = n32 % d32;
        return n32 / d32;
    }
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) {
            r -= d;
            q |= 1ULL << i;
        }
    }
    *rem = r;
    return q;
}

unsigned long ciuki_nv61_find_next_bit(const unsigned long *addr, unsigned long size, unsigned long offset, bool zero)
{
    for (; offset < size; offset++) {
        bool set = (addr[BIT_WORD(offset)] & BIT_MASK(offset)) != 0;
        if (set != zero)
            return offset;
    }
    return size;
}

/* ---- time ---------------------------------------------------------------- */
u64 ciuki_nv61_now_ns(void)
{
    struct ciuki_nv61_env *e = env();
    return e && e->io.now_ns ? e->io.now_ns(e->io.ctx) : 0;
}

void ciuki_nv61_udelay(unsigned long usecs)
{
    struct ciuki_nv61_env *e = env();
    if (e && e->io.delay_us)
        e->io.delay_us(e->io.ctx, (unsigned)usecs);
}

void ciuki_nv61_schedule(void)
{
    struct ciuki_nv61_env *e = env();
    if (!e)
        return;
    if (e->io.step)
        e->io.step(e->io.ctx);
    ciuki_nv61_deliver();
}

/* ---- ioremap cookies ----------------------------------------------------- */
/* A read-only window over RAM (a VBIOS image the owner copied): reads come
 * from the bytes, writes are refused with a warning. */
void __iomem *ciuki_nv61_map_ram(const void *data, u32 size)
{
    struct ciuki_nv61_env *e = env();
    int w;
    if (!data || !size)
        return NULL;
    for (w = 0; w < CIUKI_NV61_WINDOWS; w++)
        if (!e->windows[w].size)
            break;
    if (w == CIUKI_NV61_WINDOWS || e->cookie_next + size > e->cfg.cookie_bytes)
        return NULL;
    e->windows[w].cookie = e->cfg.cookie_base + e->cookie_next;
    e->windows[w].size = size;
    e->windows[w].bar = -1;
    e->windows[w].offset = 0;
    e->windows[w].ram = data;
    e->cookie_next += (u32)round_up(size, PAGE_SIZE);
    return (void __iomem *)e->windows[w].cookie;
}

void __iomem *ciuki_nv61_ioremap(resource_size_t offset, resource_size_t size)
{
    struct ciuki_nv61_env *e = env();
    int bar, w;
    /* Round 2: the PLATFORM ROM address of pdev->rom (device.c). */
    if (e->platform_rom && offset == CIUKI_NV61_PLATFORM_ROM && size && size <= e->platform_rom_bytes)
        return ciuki_nv61_map_ram(e->platform_rom, (u32)size);
    for (bar = 0; bar < 6; bar++) {
        resource_size_t base = e->cfg.bar_bus[bar], len = e->cfg.bar_bytes[bar];
        if (len && offset >= base && offset + size <= base + len)
            break;
    }
    if (bar == 6 || !size)
        return NULL;
    for (w = 0; w < CIUKI_NV61_WINDOWS; w++)
        if (!e->windows[w].size)
            break;
    if (w == CIUKI_NV61_WINDOWS || e->cookie_next + size > e->cfg.cookie_bytes)
        return NULL;
    e->windows[w].cookie = e->cfg.cookie_base + e->cookie_next;
    e->windows[w].size = (u32)size;
    e->windows[w].bar = bar;
    e->windows[w].ram = NULL;
    e->windows[w].offset = (u32)(offset - e->cfg.bar_bus[bar]);
    e->cookie_next += (u32)round_up(size, PAGE_SIZE);
    return (void __iomem *)e->windows[w].cookie;
}

void ciuki_nv61_iounmap(volatile void __iomem *addr)
{
    struct ciuki_nv61_env *e = env();
    int w;
    for (w = 0; w < CIUKI_NV61_WINDOWS; w++)
        if (e->windows[w].size && e->windows[w].cookie == (uintptr_t)addr) {
            e->windows[w].size = 0;   /* cookie space is not reused: stale cookies stay invalid */
            return;
        }
    ciuki_nv61_warn(__FILE__, __LINE__);
}

static const u8 *resolved_ram;  /* set by resolve() for a RAM window */

static int resolve(const volatile void __iomem *addr, unsigned bytes, int *bar, u32 *off)
{
    struct ciuki_nv61_env *e = env();
    uintptr_t a = (uintptr_t)addr;
    int w;
    for (w = 0; w < CIUKI_NV61_WINDOWS; w++) {
        const struct ciuki_nv61_window *win = &e->windows[w];
        if (win->size && a >= win->cookie && a + bytes <= win->cookie + win->size) {
            *bar = win->bar;
            *off = win->offset + (u32)(a - win->cookie);
            resolved_ram = win->ram ? win->ram + *off : NULL;
            return 0;
        }
    }
    ciuki_nv61_bug(__FILE__, __LINE__);   /* an access outside every mapping */
    return -EFAULT;
}

/* A write into a read-only RAM window: refused, recorded. */
static int ram_write(int bar)
{
    if (bar >= 0)
        return 0;
    ciuki_nv61_warn(__FILE__, __LINE__);
    return 1;
}

u32 ciuki_nv61_ioread32(const volatile void __iomem *addr)
{
    int bar; u32 off;
    if (resolve(addr, 4, &bar, &off))
        return ~0u;
    env()->stats.reads++;
    if (bar < 0)
        return (u32)resolved_ram[0] | (u32)resolved_ram[1] << 8 | (u32)resolved_ram[2] << 16 |
               (u32)resolved_ram[3] << 24;
    return env()->io.read(env()->io.ctx, bar, off);
}

void ciuki_nv61_iowrite32(u32 v, volatile void __iomem *addr)
{
    int bar; u32 off;
    if (resolve(addr, 4, &bar, &off) || ram_write(bar))
        return;
    env()->stats.writes++;
    env()->io.write(env()->io.ctx, bar, off, v);
}

u16 ciuki_nv61_ioread16(const volatile void __iomem *addr)
{
    int bar; u32 off;
    if (resolve(addr, 2, &bar, &off))
        return 0xffff;
    env()->stats.reads++;
    if (bar < 0)
        return (u16)(resolved_ram[0] | resolved_ram[1] << 8);
    return env()->io.read16(env()->io.ctx, bar, off);
}

void ciuki_nv61_iowrite16(u16 v, volatile void __iomem *addr)
{
    int bar; u32 off;
    if (resolve(addr, 2, &bar, &off) || ram_write(bar))
        return;
    env()->stats.writes++;
    env()->io.write16(env()->io.ctx, bar, off, v);
}

u8 ciuki_nv61_ioread8(const volatile void __iomem *addr)
{
    int bar; u32 off;
    if (resolve(addr, 1, &bar, &off))
        return 0xff;
    env()->stats.reads++;
    if (bar < 0)
        return resolved_ram[0];
    return env()->io.read8(env()->io.ctx, bar, off);
}

void ciuki_nv61_iowrite8(u8 v, volatile void __iomem *addr)
{
    int bar; u32 off;
    if (resolve(addr, 1, &bar, &off) || ram_write(bar))
        return;
    env()->stats.writes++;
    env()->io.write8(env()->io.ctx, bar, off, v);
}

u8 ciuki_nv61_inb(unsigned long port)
{
    struct ciuki_nv61_env *e = env();
    return e->io.port_in ? e->io.port_in(e->io.ctx, (u16)port) : 0xff;
}

void ciuki_nv61_outb(u8 v, unsigned long port)
{
    struct ciuki_nv61_env *e = env();
    if (e->io.port_out)
        e->io.port_out(e->io.ctx, (u16)port, v);
}

/* ---- PCI function -------------------------------------------------------- */
int ciuki_nv61_pci_read_config(const struct pci_dev *p, int where, u32 *val, int bytes)
{
    struct ciuki_nv61_env *e = env();
    (void)p;
    if (!e->io.config_read) {
        *val = ~0u;
        return -ENODEV;
    }
    return e->io.config_read(e->io.ctx, where, val, bytes);
}

int ciuki_nv61_pci_write_config(const struct pci_dev *p, int where, u32 val, int bytes)
{
    struct ciuki_nv61_env *e = env();
    (void)p;
    return e->io.config_write ? e->io.config_write(e->io.ctx, where, val, bytes) : -ENODEV;
}

/* drivers/pci/pci.c __pci_find_next_cap: the capability list from 0x34. */
int ciuki_nv61_pci_find_capability(struct pci_dev *p, int cap)
{
    u32 status = 0, pos = 0, id = 0;
    int ttl = 48;
    if (pci_read_config_dword(p, 0x04, &status) || !(status & 0x00100000))
        return 0;
    pci_read_config_dword(p, 0x34, &pos);
    pos &= 0xfc;
    while (pos >= 0x40 && ttl--) {
        pci_read_config_dword(p, (int)pos, &id);
        if ((id & 0xff) == 0xff)
            break;
        if ((int)(id & 0xff) == cap)
            return (int)pos;
        pos = (id >> 8) & 0xfc;
    }
    return 0;
}

int ciuki_nv61_pci_enable_device(struct pci_dev *p)
{
    /* The owner enabled memory decoding when it claimed the function. */
    p->enabled = 1;
    return 0;
}

void ciuki_nv61_pci_disable_device(struct pci_dev *p) { p->enabled = 0; }

void ciuki_nv61_pci_set_master(struct pci_dev *p)
{
    struct ciuki_nv61_env *e = env();
    if (e->io.bus_master && e->io.bus_master(e->io.ctx, 1) == 0)
        p->master = 1;
}

/* ---- pages and coherent DMA (one 4 KiB page per allocation) -------------- */
struct page *ciuki_nv61_alloc_page(gfp_t gfp)
{
    struct ciuki_nv61_env *e = env();
    struct page *pg;
    if (!e->io.dma_alloc)
        return NULL;
    pg = ciuki_nv61_kmalloc(sizeof(*pg), GFP_KERNEL);
    if (!pg)
        return NULL;
    pg->virt = e->io.dma_alloc(e->io.ctx, &pg->bus);
    if (!pg->virt) {
        ciuki_nv61_kfree(pg);
        return NULL;
    }
    if (gfp & __GFP_ZERO)
        memset(pg->virt, 0, PAGE_SIZE);
    e->pages++;
    return pg;
}

void ciuki_nv61_free_page(struct page *pg)
{
    struct ciuki_nv61_env *e = env();
    if (!pg)
        return;
    e->io.dma_free(e->io.ctx, pg->virt, pg->bus);
    e->pages--;
    ciuki_nv61_kfree(pg);
}

void *ciuki_nv61_dma_alloc_coherent(struct device *dev, size_t size, dma_addr_t *handle, gfp_t gfp)
{
    struct ciuki_nv61_env *e = env();
    u32 bus;
    void *v;
    (void)dev;
    if (size > PAGE_SIZE || !e->io.dma_alloc)
        return NULL;   /* larger coherent buffers belong to the platform allocator (round 3) */
    v = e->io.dma_alloc(e->io.ctx, &bus);
    if (!v)
        return NULL;
    memset(v, 0, PAGE_SIZE);
    (void)gfp;
    *handle = bus;
    e->pages++;
    return v;
}

void ciuki_nv61_dma_free_coherent(struct device *dev, size_t size, void *cpu, dma_addr_t handle)
{
    struct ciuki_nv61_env *e = env();
    (void)dev; (void)size;
    if (!cpu)
        return;
    e->io.dma_free(e->io.ctx, cpu, handle);
    e->pages--;
}

void *ciuki_nv61_vmap(struct page **pages, unsigned int count)
{
    struct ciuki_nv61_env *e = env();
    void *virt[64];
    unsigned i;
    if (!e->io.vmap || count > 64)
        return NULL;
    for (i = 0; i < count; i++)
        virt[i] = pages[i]->virt;
    return (e->io.vmap)(e->io.ctx, virt, count);   /* parenthesised: vmap is a macro */
}

void ciuki_nv61_vunmap(const void *addr)
{
    struct ciuki_nv61_env *e = env();
    if (addr && e->io.vunmap)
        (e->io.vunmap)(e->io.ctx, (void *)addr);
}

/* ---- interrupts and work: delivered at the owner's poll and wait points --- */
int ciuki_nv61_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev)
{
    struct ciuki_nv61_env *e = env();
    (void)flags; (void)name;
    if (e->irq_handler)
        return -EBUSY;
    e->irq = irq;
    e->irq_handler = handler;
    e->irq_dev = dev;
    return 0;
}

void ciuki_nv61_free_irq(unsigned int irq, void *dev)
{
    struct ciuki_nv61_env *e = env();
    if (e->irq_handler && e->irq == irq && e->irq_dev == dev)
        e->irq_handler = NULL;
}

bool ciuki_nv61_queue_work(struct work_struct *w)
{
    struct ciuki_nv61_env *e = env();
    if (w->pending)
        return false;
    w->pending = 1;
    list_add_tail(&w->entry, &e->works);
    return true;
}

static void run_work(struct work_struct *w)
{
    list_del_init(&w->entry);
    w->pending = 0;
    env()->stats.works++;
    w->func(w);
}

void ciuki_nv61_flush_work(struct work_struct *w)
{
    if (w->pending)
        run_work(w);
}

bool ciuki_nv61_cancel_work(struct work_struct *w)
{
    if (!w->pending)
        return false;
    list_del_init(&w->entry);
    w->pending = 0;
    return true;
}

void ciuki_nv61_deliver(void)
{
    struct ciuki_nv61_env *e = env();
    int guard = 64;
    if (!e || e->delivering)
        return;
    e->delivering = 1;
    if (e->irq_handler && e->irq_handler((int)e->irq, e->irq_dev) == IRQ_HANDLED)
        e->stats.irqs++;
    while (!list_empty(&e->works) && guard--)
        run_work(list_first_entry(&e->works, struct work_struct, entry));
    e->delivering = 0;
}

int ciuki_nv61_i2c_transfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num)
{
    /* drivers/i2c/i2c-core-base.c __i2c_transfer without the bus lock (one
     * executor) and without retries on -EAGAIN beyond adap->retries. */
    int ret = -EOPNOTSUPP, tries;
    if (!adap->algo || !adap->algo->master_xfer)
        return -EOPNOTSUPP;
    for (tries = 0; tries <= adap->retries; tries++) {
        ret = adap->algo->master_xfer(adap, msgs, num);
        if (ret != -EAGAIN)
            break;
    }
    return ret;
}

/* ---- round 2: io_mapping, PCI ROM, I2C core, thermal power-off ----------- */

/* linux/io-mapping.h over the cookie windows (devinit/fbmem.h maps BAR1). */
struct io_mapping *ciuki_nv61_io_mapping_create_wc(resource_size_t base, unsigned long size)
{
    struct io_mapping *m = kzalloc(sizeof(*m), GFP_KERNEL);
    if (!m)
        return NULL;
    m->base = base;
    m->size = size;
    m->iomem = ciuki_nv61_ioremap(base, size);
    if (!m->iomem) {
        kfree(m);
        return NULL;
    }
    return m;
}

void ciuki_nv61_io_mapping_free(struct io_mapping *m)
{
    if (!m)
        return;
    ciuki_nv61_iounmap(m->iomem);
    kfree(m);
}

/* drivers/pci/rom.c: the owner copies the expansion ROM (it enables and
 * disables the decoder itself); the port reads the copy through a
 * read-only window, so the VBIOS code path is the upstream one. */
int ciuki_nv61_pci_enable_rom(struct pci_dev *p)
{
    struct ciuki_nv61_env *e = env();
    (void)p;
    return e->io.rom ? 0 : -ENODEV;
}

void ciuki_nv61_pci_disable_rom(struct pci_dev *p)
{
    (void)p;
}

void __iomem *ciuki_nv61_pci_map_rom(struct pci_dev *p, size_t *size)
{
    struct ciuki_nv61_env *e = env();
    size_t bytes = 0;
    const void *rom = e->io.rom ? e->io.rom(e->io.ctx, 0, &bytes) : NULL;
    void __iomem *m;
    (void)p;
    *size = 0;
    if (!rom || !bytes || bytes > 0x1000000)
        return NULL;
    m = ciuki_nv61_map_ram(rom, (u32)bytes);
    if (m)
        *size = bytes;
    return m;
}

void ciuki_nv61_pci_unmap_rom(struct pci_dev *p, void __iomem *rom)
{
    (void)p;
    ciuki_nv61_iounmap(rom);
}

/* drivers/i2c/i2c-core-base.c i2c_register_adapter: a default timeout of
 * one second (HZ jiffies) and a bus number; no device scan, no sysfs. */
int i2c_add_adapter(struct i2c_adapter *adap)
{
    struct ciuki_nv61_env *e = env();
    if (!adap->algo)
        return -EINVAL;
    if (!adap->timeout)
        adap->timeout = HZ;
    adap->nr = e->i2c_adapters++;
    return 0;
}

int i2c_add_numbered_adapter(struct i2c_adapter *adap)
{
    return i2c_add_adapter(adap);
}

void i2c_del_adapter(struct i2c_adapter *adap)
{
    struct ciuki_nv61_env *e = env();
    if (e->i2c_adapters)
        e->i2c_adapters--;
    adap->algo = NULL;
}

/* i2c_new_client_device without a driver match: CiukiOS has none of the
 * Linux I2C hwmon client drivers therm/ic.c looks for (lm90, adt7473...),
 * so the client is created unbound and nvkm keeps its internal sensor. */
struct i2c_client *ciuki_nv61_i2c_new_client_device(struct i2c_adapter *adap, struct i2c_board_info const *info)
{
    struct i2c_client *c = kzalloc(sizeof(*c), GFP_KERNEL);
    if (!c)
        return ERR_PTR(-ENOMEM);
    c->flags = info->flags;
    c->addr = info->addr;
    strscpy(c->name, info->type, sizeof(c->name));
    c->adapter = adap;
    c->dev.parent = &adap->dev;
    return c;
}

void ciuki_nv61_i2c_unregister_device(struct i2c_client *client)
{
    kfree(client);
}

/* therm/temp.c: the GPU passed its critical temperature. The owner powers
 * the machine off; without that service the port records the event and
 * quarantines itself (no silent success). */
void ciuki_nv61_orderly_poweroff(bool force)
{
    struct ciuki_nv61_env *e = env();
    (void)force;
    ciuki_nv61_log("nouveau61: critical GPU temperature, power-off requested");
    if (e->io.thermal_shutdown)
        e->io.thermal_shutdown(e->io.ctx);
    else
        ciuki_nv61_bug(__FILE__, __LINE__);
}
