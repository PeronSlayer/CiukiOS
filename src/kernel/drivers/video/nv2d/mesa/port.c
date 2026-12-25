/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: implementations of the Linux services declared in
 * include/ciuki_nouveau_linux.h and of the DRM core entry points that live
 * outside the vendored units (drm_stub.c, drm_pci.c, drm_fops.c, drm_irq.c,
 * drm_sysfs.c, drm_bufs.c in Linux v3.3), for the unmodified nouveau, TTM
 * and DRM core units. Semantics follow the Linux v3.3 originals named next
 * to each item; every difference is stated there. */
#include "port.h"
#include "nouveau_drv.h"
#include "nouveau_reg.h"
#include "nouveau_hw.h"

struct ciuki_nv_port *ciuki_nv_current;
unsigned int drm_debug;
struct cpuinfo_x86 boot_cpu_data;

/* Linux lib/string.c service for the original I2C adapter name copy. The
 * kernel's small libc has no strncpy; keep this within the v3.3 personality. */
char *ciuki_nv_strncpy(char *dest, const char *src, size_t bytes)
{
    size_t i = 0;
    for (; i < bytes && src[i]; i++) dest[i] = src[i];
    for (; i < bytes; i++) dest[i] = 0;
    return dest;
}

/* A real fault ends this boot's use of the device. Stop submission and
 * PCI DMA before any caller can release memory. Allocations are retained
 * by device.c if the hardware cannot be proved idle. CACHE_ERROR alone is
 * deliberately excluded: NV04 fences and software methods use it normally. */
void ciuki_nv_fail(struct ciuki_nv_port *p, const char *reason)
{
    if (!p || p->lost) return;
    p->lost = 1;
    int dma = p->io->bus_master ? p->io->bus_master(p->io->ctx, 0) : -ENODEV;
    if (!p->pci_d3 && !p->pm_sleep) {
        p->io->write(p->io->ctx, NV03_PMC_INTR_EN_0, 0);
        p->io->write(p->io->ctx, NV04_PFIFO_MODE, 0);
        p->io->write(p->io->ctx, NV04_PFIFO_CACHE1_PULL0, 0);
        p->io->write(p->io->ctx, NV04_PGRAPH_FIFO, 0);
    }
    printk(KERN_ERR "nouveau port: quarantine reason=%s dma_disable=%d (resources retained)\n", reason, dma);
}

/* nouveau_card_init unwinds from a failed nouveau_bios_init without
 * calling nouveau_bios_takedown. Release I2C registrations if initialization
 * reached that stage; a missing/invalid ROM has no initialized list. */
int ciuki_nv_linux_bios_init(struct drm_device *);
int nouveau_bios_init(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    /* Original nouveau_bios_posted (nouveau_bios.c:6418-6440), NV04-NV2x.
     * KMS saves the inherited graph only after BIOS initialization. Keep
     * pre-POST evidence so the owner never calls that a firmware restore. */
    unsigned total=NVReadVgaCrtc(dev,0,0x06);
    total|=(NVReadVgaCrtc(dev,0,0x07)&0x01)<<8;
    total|=(NVReadVgaCrtc(dev,0,0x07)&0x20)<<4;
    total|=(NVReadVgaCrtc(dev,0,0x25)&0x01)<<10;
    total|=(NVReadVgaCrtc(dev,0,0x41)&0x01)<<11;
    p->stats.bios_restore_required=!total || nouveau_force_post;
    p->in_bios = 1;
    p->bios_error = 0;
    int ret = ciuki_nv_linux_bios_init(dev);
    p->in_bios = 0;
    pci_disable_rom(&p->pdev);
    if (!ret && p->bios_error) ret = p->bios_error;
    if (p->lost) ret = -EIO;
    if (!ret && !p->cfg.heap) {
        volatile uint8_t *heap = NULL;
        ret = p->io->heap_acquire(p->io->ctx, p->cfg.heap_first, p->cfg.heap_bytes, &heap);
        if (!ret && !heap) ret = -ENOMEM;
        if (!ret) p->cfg.heap = heap;
        if (ret == -EIO) ciuki_nv_fail(p, "post_heap_owner");
    }
    struct drm_nouveau_private *priv = dev->dev_private;
    if (ret && priv->i2c_ports.next) nouveau_bios_takedown(dev);
    return ret;
}

/* Original v3.3 wait, including its three-second deadline. A synchronous
 * fence timeout is a device fault; a nonblocking CPU_PREP -EBUSY is not. */
int ciuki_nv_linux_fence_wait(void *, void *, bool, bool);
int __nouveau_fence_wait(void *sync, void *arg, bool lazy, bool intr)
{
    if (ciuki_nv_current && ciuki_nv_current->lost) return -EIO;
    if (ciuki_nv_current && (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep)) return -EBUSY;
    int ret = ciuki_nv_linux_fence_wait(sync, arg, lazy, intr);
    if (ret == -EBUSY) ciuki_nv_fail(ciuki_nv_current, "fence_timeout");
    return ciuki_nv_current && ciuki_nv_current->lost ? -EIO : ret;
}

void ciuki_nv_enter(struct ciuki_nv_port *p)
{
    ciuki_nv_current = p;
    p->nwindows = 0;
    p->fault = 0;
}

static void user_clear(struct ciuki_nv_port *p)
{
    p->nuser = 0;
    p->reloc_user = 0;
    p->reloc_bytes = p->reloc_buffers = 0;
}

void ciuki_nv_leave(void)
{
    if (ciuki_nv_current) {
        ciuki_nv_display_refresh(ciuki_nv_current);
        ciuki_nv_current->nwindows = 0;
        user_clear(ciuki_nv_current);
        ciuki_nv_current->display_copy = false;
    }
}

void ciuki_nv_user_window(uint64_t base, uint32_t bytes, int writable)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !p->user || !bytes || base > UINT32_MAX || p->nuser >= ARRAY_SIZE(p->user_windows)) return;
    p->user_windows[p->nuser++] = (struct ciuki_nv_window){(const void *)(uintptr_t)base, bytes, writable};
}

void ciuki_nv_window(const void *base, uint32_t bytes, int writable)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->nwindows >= CIUKI_NV_WINDOWS) return;
    p->windows[p->nwindows++] = (struct ciuki_nv_window){base, bytes, writable};
}

void ciuki_nv_windows_clear(void)
{
    if (ciuki_nv_current) { ciuki_nv_current->nwindows = 0; user_clear(ciuki_nv_current); }
}

/* fx-q3cpu round 5: a copy that lies inside a range of the caller's memory
 * registered for this CONTROL_REF goes through the transport (ua_read /
 * ua_write of the calling process); every other address is kernel memory
 * and must lie inside a kernel window as before. */
static int user_inside(const void *at, unsigned long n, int write)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !p->user || !at) return 0;
    uintptr_t a = (uintptr_t)at;
    for (unsigned i = 0; i < p->nuser; i++) {
        uintptr_t b = (uintptr_t)p->user_windows[i].base;
        if ((!write || p->user_windows[i].writable) && a >= b && n <= p->user_windows[i].bytes &&
            a - b <= p->user_windows[i].bytes - n) return 1;
    }
    return 0;
}

static int inside(const void *at, unsigned long n, int write)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !at) return 0;
    uintptr_t a = (uintptr_t)at;
    if (p->display_copy && n <= UINTPTR_MAX - a) return 1;
    for (unsigned i = 0; i < p->nwindows; i++) {
        uintptr_t b = (uintptr_t)p->windows[i].base;
        if ((!write || p->windows[i].writable) && a >= b && n <= p->windows[i].bytes &&
            a - b <= p->windows[i].bytes - n) return 1;
    }
    return 0;
}

/* arch/x86/lib/usercopy_32.c: a fault copies nothing and reports the
 * bytes not copied; the original handlers turn that into -EFAULT. */
unsigned long ciuki_nv_copy_from_user(void *d, const void __user *s, unsigned long n)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!n) return 0;
    if (user_inside(s, n, 0)) {
        if (p->user->read(p->user->ctx, d, (uint32_t)(uintptr_t)s, (uint32_t)n)) { p->fault = 1; return n; }
        /* The relocation list, as u_memcpya copied it: device.c pushbuf's
         * index check (Linux v3.3 tests "> nr_buffers"). */
        if (p->reloc_user && (uintptr_t)s == p->reloc_user && n == p->reloc_bytes) {
            const struct drm_nouveau_gem_pushbuf_reloc *r = d;
            for (uint32_t i = 0; i < n / sizeof(*r); i++)
                if (r[i].bo_index >= p->reloc_buffers || r[i].reloc_bo_index >= p->reloc_buffers) {
                    p->reloc_refused = 1;
                    return n;
                }
        }
        return 0;
    }
    if (!inside(s, n, 0)) { if (p) p->fault = 1; return n; }
    memcpy(d, s, n);
    return 0;
}

unsigned long ciuki_nv_copy_to_user(void __user *d, const void *s, unsigned long n)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!n) return 0;
    if (user_inside(d, n, 1)) {
        if (!p->user->write || p->user->write(p->user->ctx, (uint32_t)(uintptr_t)d, s, (uint32_t)n)) { p->fault = 1; return n; }
        return 0;
    }
    if (!inside(d, n, 1)) { if (p) p->fault = 1; return n; }
    memcpy(d, s, n);
    return 0;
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
    do { u32 r; v = ciuki_nv_div64(v, base, &r); tmp[n++] = digits[r]; } while (v && n < 23);
    if (neg) tmp[n++] = '-';
    while (n < width && n < 23) tmp[n++] = zero && !neg ? '0' : ' ';
    while (n) put(o, tmp[--n]);
}
int ciuki_nv_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct fmt_out o = {buf, size, 0};
    for (const char *f = fmt; *f; f++) {
        if (*f != '%') { put(&o, *f); continue; }
        f++;
        int zero = 0, width = 0, lng = 0;
        if (*f == '-') f++;
        if (*f == '0') { zero = 1; f++; }
        while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        while (*f == 'l' || *f == 'z' || *f == 'h') { if (*f == 'l') lng++; f++; }
        switch (*f) {
        case 'd': case 'i': {
            s64 v = lng >= 2 ? va_arg(ap, s64) : lng ? (s64)va_arg(ap, long) : (s64)va_arg(ap, int);
            put_num(&o, v < 0 ? (u64)-v : (u64)v, 10, 0, width, zero, v < 0);
            break;
        }
        case 'u': case 'x': case 'X': {
            u64 v = lng >= 2 ? va_arg(ap, u64) : lng ? (u64)va_arg(ap, unsigned long) : (u64)va_arg(ap, unsigned int);
            put_num(&o, v, *f == 'u' ? 10 : 16, *f == 'X', width, zero, 0);
            break;
        }
        case 'p': put_num(&o, (uintptr_t)va_arg(ap, void *), 16, 0, 8, 1, 0); break;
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

int ciuki_nv_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = ciuki_nv_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int printk(const char *fmt, ...)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    char line[192];
    va_list ap;
    va_start(ap, fmt);
    int n = ciuki_nv_vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    /* KERN_DEBUG lines only with the owner's debug switch. */
    if (p && p->io->log && (p->cfg.debug || strncmp(line, KERN_DEBUG, 3)))
        p->io->log(p->io->ctx, line);
    return n;
}

/* lib/vsprintf.c simple_strtol semantics: sign, base autodetection, end
 * pointer and unsigned accumulation (defined wrap, including LONG_MIN). */
long simple_strtol(const char *s, char **end, unsigned int base)
{
    const char *p = s;
    int negative = *p == '-';
    unsigned long value = 0;
    if (negative) p++;
    if (!base) {
        base = 10;
        if (*p == '0') {
            base = 8;
            if ((p[1] == 'x' || p[1] == 'X') &&
                ((p[2] >= '0' && p[2] <= '9') || (p[2] >= 'a' && p[2] <= 'f') ||
                 (p[2] >= 'A' && p[2] <= 'F'))) base = 16;
        }
    }
    if (base == 16 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
    if (base >= 2 && base <= 16) for (;;) {
        unsigned digit = *p >= '0' && *p <= '9' ? (unsigned)(*p - '0') :
            *p >= 'a' && *p <= 'f' ? (unsigned)(*p - 'a' + 10) :
            *p >= 'A' && *p <= 'F' ? (unsigned)(*p - 'A' + 10) : 16;
        if (digit >= base) break;
        value = value * base + digit;
        p++;
    }
    if (end) *end = (char *)p;
    return (long)(negative ? 0ul - value : value);
}

int ciuki_nv_sscanf(const char *buf, const char *fmt, ...)
{
    (void)buf; (void)fmt;
    return 0;
}

u64 ciuki_nv_div64(u64 n, u32 d, u32 *rem)
{
    u64 q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1ULL << i; }
    }
    *rem = (u32)r;
    return q;
}

/* ---- memory ---------------------------------------------------------------- */
/* mm/slab: the owner's bounded allocator; allocations fail cleanly instead
 * of sleeping. vmalloc shares it (one virtual space). kmalloc(0) returns
 * ZERO_SIZE_PTR and kfree ignores it, as mm/slab.c (nouveau_gem.c
 * u_memcpya copies zero relocations that way). */
#define CIUKI_NV_ZERO_SIZE_PTR ((void *)16)
/* A private prefix keeps all allocations rooted while a faulting Linux
 * handler unwinds. After a fault kfree/page-free retain their backing, even
 * if upstream drops the last pointer before returning to the seam. */
union ciuki_nv_allocation {
    struct { union ciuki_nv_allocation *prev, *next; size_t bytes; } link;
    u64 alignment[4]; /* 32-byte prefix on host and i686 */
};
void *ciuki_nv_kmalloc(size_t n, gfp_t flags)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->lost || n > SIZE_MAX - sizeof(union ciuki_nv_allocation)) return NULL;
    if (!n) return CIUKI_NV_ZERO_SIZE_PTR;
    union ciuki_nv_allocation *a = p->io->alloc(p->io->ctx, n + sizeof(*a));
    if (!a) return NULL;
    a->link.prev = NULL; a->link.next = p->allocations;
    a->link.bytes = n;
    if (p->allocations) p->allocations->link.prev = a;
    p->allocations = a;
    void *out = a + 1;
    if (flags & __GFP_ZERO) memset(out, 0, n);
    return out;
}

void *ciuki_nv_krealloc(const void *ptr, size_t bytes)
{
    if (!bytes) { ciuki_nv_kfree(ptr); return CIUKI_NV_ZERO_SIZE_PTR; }
    if ((uintptr_t)ptr <= (uintptr_t)CIUKI_NV_ZERO_SIZE_PTR) return ciuki_nv_kmalloc(bytes, GFP_KERNEL);
    const union ciuki_nv_allocation *a = (const union ciuki_nv_allocation *)ptr - 1;
    if (bytes <= a->link.bytes) return (void *)ptr;
    void *out = ciuki_nv_kmalloc(bytes, GFP_KERNEL);
    if (out) { memcpy(out, ptr, a->link.bytes); ciuki_nv_kfree(ptr); }
    return out;
}

size_t ciuki_nv_allocation_bytes(const void *ptr)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (p) for (union ciuki_nv_allocation *a = p->allocations; a; a = a->link.next)
        if ((const void *)(a + 1) == ptr) return a->link.bytes;
    return 0;
}

void ciuki_nv_kfree(const void *ptr)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->lost || (uintptr_t)ptr <= (uintptr_t)CIUKI_NV_ZERO_SIZE_PTR) return;
    union ciuki_nv_allocation *a = (union ciuki_nv_allocation *)ptr - 1;
    if (a->link.prev) a->link.prev->link.next = a->link.next;
    else p->allocations = a->link.next;
    if (a->link.next) a->link.next->link.prev = a->link.prev;
    if (ptr == p->apertures) p->apertures = NULL;
    p->io->free(p->io->ctx, a);
}

/* mm/page_alloc: one pinned coherent page from the owner (DMA32 always). */
struct page *ciuki_nv_alloc_page(gfp_t flags)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    struct page *page = ciuki_nv_kmalloc(sizeof(*page), __GFP_ZERO);
    if (!page) return NULL;
    uint32_t bus = 0;
    page->virtual = p->io->dma_alloc(p->io->ctx, &bus);
    if (!page->virtual || !bus || (bus & (PAGE_SIZE - 1))) {
        if (page->virtual) p->io->dma_free(p->io->ctx, page->virtual, bus);
        ciuki_nv_kfree(page);
        return NULL;
    }
    page->bus = bus;
    INIT_LIST_HEAD(&page->lru);
    atomic_set(&page->_count, 1);
    if (flags & __GFP_ZERO) memset(page->virtual, 0, PAGE_SIZE);
    return page;
}

void ciuki_nv_free_page(struct page *page)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!page || p->lost) return;
    p->io->dma_free(p->io->ctx, page->virtual, page->bus);
    ciuki_nv_kfree(page);
}

/* arch/x86 set_pages_array_{wb,wc,uc}. TTM asks for write-combined TT pages
 * when it evicts a write-combined VRAM object (ttm_bo_select_caching keeps
 * the current caching). nouveau's PCI GART (NOUVEAU_GART_PDMA) is snooped
 * by the x86 host bridge, so cached pages stay coherent with the GPU: the
 * request succeeds and only TTM's bookkeeping changes. The owner's pages
 * keep the attributes its allocator gave them. */
int ciuki_nv_set_pages_caching(struct page **pages, int n, int caching)
{
    (void)pages; (void)n; (void)caching;
    return 0;
}

struct ciuki_nv_vmap {
    struct ciuki_nv_vmap *next;
    void *address;
    uint32_t count;
};
void *ciuki_nv_vmap(struct page **pages, unsigned int n)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !pages || !n || n > UINT32_MAX / PAGE_SIZE || p->lost) return NULL;
    if (p->io->cpu_reserve && p->io->cpu_bind && p->io->cpu_release) {
        struct ciuki_nv_vmap *v = kzalloc(sizeof(*v), GFP_KERNEL);
        uint32_t *frames = kmalloc((size_t)n * sizeof(*frames), GFP_KERNEL);
        if (!v || !frames) { kfree(v); kfree(frames); return NULL; }
        for (unsigned i = 0; i < n; i++) {
            if (!pages[i]) { kfree(v); kfree(frames); return NULL; }
            frames[i] = pages[i]->bus;
        }
        v->count = n;
        v->address = p->io->cpu_reserve(p->io->ctx, n * PAGE_SIZE);
        int ret = v->address ? p->io->cpu_bind(p->io->ctx, v->address, frames, n, 0) : -ENOMEM;
        kfree(frames);
        if (ret) {
            if (v->address) p->io->cpu_release(p->io->ctx, v->address, n * PAGE_SIZE);
            kfree(v);
            return NULL;
        }
        v->next = p->vmaps; p->vmaps = v;
        return v->address;
    }
    if (!pages[0]) return NULL;
    for (unsigned int i = 1; i < n; i++)
        if (!pages[i] || (char *)pages[i]->virtual != (char *)pages[0]->virtual + i * PAGE_SIZE) return NULL;
    return pages[0]->virtual;
}
void ciuki_nv_vunmap(void *address)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->lost) return;
    for (struct ciuki_nv_vmap **link = &p->vmaps; *link; link = &(*link)->next) {
        struct ciuki_nv_vmap *v = *link;
        if (v->address != address) continue;
        p->io->cpu_release(p->io->ctx, address, v->count * PAGE_SIZE);
        *link = v->next;
        kfree(v);
        return;
    }
}

void ciuki_nv_si_meminfo(struct sysinfo *si)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    *si = (struct sysinfo){.totalram = p->cfg.ram_budget / PAGE_SIZE, .totalhigh = 0,
                           .freeram = p->cfg.ram_budget / PAGE_SIZE, .mem_unit = PAGE_SIZE};
}

/* lib/kobject.c: reference counting and the ktype release; no sysfs. */
int ciuki_nv_kobject_init_and_add(struct kobject *k, struct kobj_type *t, struct kobject *parent, const char *fmt, ...)
{
    k->ktype = t;
    k->parent = parent;
    k->name = fmt;
    kref_init(&k->kref);
    return 0;
}

static void kobject_release(struct kref *kref)
{
    struct kobject *k = container_of(kref, struct kobject, kref);
    if (k->ktype && k->ktype->release) k->ktype->release(k);
}

void ciuki_nv_kobject_put(struct kobject *k)
{
    if (k) kref_put(&k->kref, kobject_release);
}

struct kobject *ciuki_nv_kobject_create(const char *name)
{
    struct kobject *k = ciuki_nv_kmalloc(sizeof(*k), __GFP_ZERO);
    if (k) ciuki_nv_kobject_init_and_add(k, NULL, NULL, name);
    return k;
}

/* fs/file_table.c + mm/shmem.c: a token file for drm_gem_object_init and
 * TTM's swap storage. It has the dentry/inode/mapping chain ttm_tt_swapout
 * walks; shmem_read_mapping_page fails (-ENOMEM: CiukiOS has no swap), so a
 * swap-out stops cleanly and the object stays resident. */
struct ciuki_nv_shmem { struct file file; struct dentry dentry; struct inode inode; struct address_space mapping; };
struct file *ciuki_nv_shmem_file_setup(const char *name, loff_t size, unsigned long flags)
{
    (void)size; (void)flags;
    if (name && !strncmp(name, "ttm swap", 8)) return ERR_PTR(-ENOMEM);
    struct ciuki_nv_shmem *f = ciuki_nv_kmalloc(sizeof(*f), __GFP_ZERO);
    if (!f) return ERR_PTR(-ENOMEM);
    f->inode.i_mapping = &f->mapping;
    f->dentry.d_inode = &f->inode;
    f->file.f_path.dentry = &f->dentry;
    f->file.f_mapping = &f->mapping;
    return &f->file;
}

void ciuki_nv_fput(struct file *f)
{
    ciuki_nv_kfree(f);
}

struct apertures_struct *ciuki_nv_alloc_apertures(unsigned int n)
{
    struct apertures_struct *a = ciuki_nv_kmalloc(sizeof(*a) + n * sizeof(a->ranges[0]), __GFP_ZERO);
    if (a) { a->count = n; ciuki_nv_current->apertures = a; }
    return a;
}

/* ---- io --------------------------------------------------------------------- */
static int bar0_cookie(const volatile void *a, u32 *offset)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    uintptr_t at = (uintptr_t)a;
    if (!p || at < p->cfg.mmio_cookie || at - p->cfg.mmio_cookie >= CIUKI_NV_BAR0_BYTES) return 0;
    *offset = (u32)(at - p->cfg.mmio_cookie);
    return 1;
}

/* BAR0 (registers and the PRAMIN window) becomes a cookie the accessors
 * dispatch to the owner; BAR1 maps only inside the exclusive heap (the
 * owner's mapping); any other VRAM range fails like an exhausted ioremap. */
void __iomem *ciuki_nv_ioremap(resource_size_t addr, unsigned long size)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !size) return NULL;
    if (addr >= p->cfg.bar0 && addr - p->cfg.bar0 < CIUKI_NV_BAR0_BYTES &&
        size <= CIUKI_NV_BAR0_BYTES - (addr - p->cfg.bar0))
        return (void __iomem *)(p->cfg.mmio_cookie + (uintptr_t)(addr - p->cfg.bar0));
    u64 first = (u64)p->cfg.bar1 + p->cfg.heap_first;
    if (addr >= first && addr - first < p->cfg.heap_bytes && size <= p->cfg.heap_bytes - (addr - first))
        return (void __iomem *)(p->cfg.heap + (uintptr_t)(addr - first));
    void *agp = ciuki_nv_agp_map(addr, size);
    if (agp) return agp;
    printk(KERN_ERR "nouveau port: ioremap outside the heap/aperture refused\n");
    return NULL;
}

void ciuki_nv_iounmap(void __iomem *a)
{
    ciuki_nv_agp_unmap(a);
}

/* Without a routed IRQ, NV03_PMC_INTR_EN_0 stays 0, so the adapter
 * must never assert INTA; NV03_PMC_INTR_0 still latches the sources the
 * port polls. */
#define CIUKI_NV_PMC_INTR_EN_0 0x00000140u
bool ciuki_nv_io_blocked(void)
{
    return ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep));
}
u64 ciuki_nv_linux_timer_read(struct drm_device *);
u64 nv04_timer_read(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!ciuki_nv_io_blocked()) return ciuki_nv_linux_timer_read(dev);
    /* Some original DMA/display loops use timer.read directly rather than
     * nouveau_wait_*. Once I/O is revoked, a fixed all-ones PTIMER would
     * never reach their deadline. These are cancellation ticks, not GPU
     * time or qualification evidence. No device access/delay is allowed. */
    p->cancellation_time += 1000000u;
    return p->cancellation_time;
}
u32 ciuki_nv_ioread32(const void __iomem *a)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) return ~0u;
    u32 off;
    if (bar0_cookie(a, &off)) return ciuki_nv_current->io->read(ciuki_nv_current->io->ctx, off);
    return *(const volatile u32 *)a;
}

void ciuki_nv_iowrite32(u32 v, void __iomem *a)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) return;
    u32 off;
    if (bar0_cookie(a, &off)) {
        if (ciuki_nv_current->lost) return;
        if (off == CIUKI_NV_PMC_INTR_EN_0 && !ciuki_nv_current->irq_routed) v = 0;
        ciuki_nv_current->io->write(ciuki_nv_current->io->ctx, off, v);
        return;
    }
    *(volatile u32 *)a = v;
}

u16 ciuki_nv_ioread16(const void __iomem *a)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) return 0xffffu;
    u32 off;
    if (bar0_cookie(a, &off)) return (u16)(ciuki_nv_ioread32((const char __iomem *)a - (off & 3)) >> ((off & 2) * 8));
    return *(const volatile u16 *)a;
}

void ciuki_nv_iowrite16(u16 v, void __iomem *a)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) return;
    u32 off;
    if (bar0_cookie(a, &off)) {
        if (ciuki_nv_current->lost) return;
        ciuki_nv_current->io->write8(ciuki_nv_current->io->ctx, off, (u8)v);
        ciuki_nv_current->io->write8(ciuki_nv_current->io->ctx, off + 1, (u8)(v >> 8));
        return;
    }
    *(volatile u16 *)a = v;
}

u8 ciuki_nv_ioread8(const void __iomem *a)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) return 0xffu;
    u32 off;
    if (bar0_cookie(a, &off)) return ciuki_nv_current->io->read8(ciuki_nv_current->io->ctx, off);
    return *(const volatile u8 *)a;
}

void ciuki_nv_iowrite8(u8 v, void __iomem *a)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) return;
    u32 off;
    if (bar0_cookie(a, &off)) {
        if (!ciuki_nv_current->lost) ciuki_nv_current->io->write8(ciuki_nv_current->io->ctx, off, v);
        return;
    }
    *(volatile u8 *)a = v;
}

void ciuki_nv_memcpy_fromio(void *d, const void __iomem *s, size_t n)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) { memset(d, 0xff, n); return; }
    u32 off;
    if (bar0_cookie(s, &off)) {
        for (size_t i = 0; i < n; i++) ((u8 *)d)[i] = ciuki_nv_ioread8((const char __iomem *)s + i);
        return;
    }
    for (size_t i = 0; i < n; i++) ((u8 *)d)[i] = ((const volatile u8 *)s)[i];
}

void ciuki_nv_memcpy_toio(void __iomem *d, const void *s, size_t n)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) return;
    u32 off;
    if (bar0_cookie(d, &off)) {
        for (size_t i = 0; i < n; i++) ciuki_nv_iowrite8(((const u8 *)s)[i], (char __iomem *)d + i);
        return;
    }
    for (size_t i = 0; i < n; i++) ((volatile u8 *)d)[i] = ((const u8 *)s)[i];
}

void ciuki_nv_memset_io(void __iomem *d, int v, size_t n)
{
    if (ciuki_nv_current && (ciuki_nv_current->lost || (ciuki_nv_current->pci_d3 || ciuki_nv_current->pm_sleep))) return;
    u32 off;
    if (bar0_cookie(d, &off)) {
        for (size_t i = 0; i < n; i++) ciuki_nv_iowrite8((u8)v, (char __iomem *)d + i);
        return;
    }
    for (size_t i = 0; i < n; i++) ((volatile u8 *)d)[i] = (u8)v;
}

/* ---- PCI ---------------------------------------------------------------------- */
void ciuki_nv_pci_set_master(struct pci_dev *pdev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || pdev != &p->pdev || p->pci_d3) return;
    if (p && !p->lost && p->io->bus_master && p->io->bus_master(p->io->ctx, 1))
        ciuki_nv_fail(p, "pci_master");
}

/* ---- time, waits, interrupts, work --------------------------------------------- */
u64 ciuki_nv_now_ns(void)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    return p ? p->io->now_ns(p->io->ctx) : 0;
}

/* A jiffies read is a wait point too: Linux's busy-wait loops (the non-lazy
 * __nouveau_fence_wait, ttm waits) poll jiffies while the interrupt line
 * ends them asynchronously; without a line the poll delivers it. */
unsigned long ciuki_nv_jiffies(void)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p) return 0;
    if (!p->in_step) ciuki_nv_wait_step();
    u32 rem;
    return (unsigned long)ciuki_nv_div64(ciuki_nv_now_ns() - p->start_ns, 1000000u, &rem) + 1;
}

/* One wait step: the owner advances, a pending NV03_PMC_INTR_0 reaches the
 * original nouveau_irq_handler (what the interrupt line would deliver), and
 * due work runs. Nested steps (from inside the handler or a work item) only
 * advance the owner. */
static int service_irq(struct ciuki_nv_port *p)
{
    int handled = 0;
    if (p->lost) return -EIO;
    if (p->pci_d3 || p->pm_sleep || p->pm_transition) return 0;
    if (p->irq_installed && p->dev && p->driver->irq_handler && !p->in_irq) {
        u32 stat = p->io->read(p->io->ctx, NV03_PMC_INTR_0);
        if (stat == ~0u) ciuki_nv_fail(p, "bus_fault");
        else if (p->io->read(p->io->ctx, NV03_PFIFO_INTR_0) & NV_PFIFO_INTR_DMA_PUSHER)
            ciuki_nv_fail(p, "dma_pusher");
        else if (stat) {
            p->in_irq = 1;
            p->stats.interrupts++;
            handled = p->driver->irq_handler(p->pdev.irq, p->dev) == IRQ_HANDLED;
            p->in_irq = 0;
        }
    }
    return p->lost ? -EIO : handled;
}
static int routed_irq(void *ctx)
{
    struct ciuki_nv_port *p = ctx;
    if (p->pci_d3 || p->pm_sleep || p->pm_transition) return -EBUSY;
    ciuki_nv_enter(p);
    if (!p->lost && p->irq_routed) {
        u32 stat = p->io->read(p->io->ctx, NV03_PMC_INTR_0), registered = 0;
        struct drm_nouveau_private *priv = p->dev ? p->dev->dev_private : NULL;
        if (priv) for (unsigned i = 0; i < ARRAY_SIZE(priv->irq_handler); i++)
            if (priv->irq_handler[i]) registered |= 1u << i;
        /* Original nouveau logs an unregistered PMC bit without clearing
         * it. Never rearm such a source into an endless deferred IRQ loop.
         * This runs after initialization/operation serialization, not while
         * the original engine setup is installing its handlers. */
        if (stat != ~0u && (stat & ~registered)) ciuki_nv_fail(p, "irq_unhandled");
    }
    int was_step = p->in_step;
    p->in_step = 1; /* nested IRQ delays advance hardware, never dispatch work inside its locks */
    int e = service_irq(p);
    p->in_step = was_step;
    if (!p->lost) ciuki_nv_run_work(0);
    ciuki_nv_leave();
    return e;
}
void ciuki_nv_wait_step(void)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p) return;
    if (p->lost || p->pci_d3 || p->pm_sleep) {
        /* An original fence wait may have entered before a wait-point
         * discovers the fault. Its jiffies deadline still needs a running
         * CPU clock. Delay advances no GPU/work/IRQ and never calls step. */
        if (p->io->delay_us) p->io->delay_us(p->io->ctx, 1000);
        return;
    }
    p->stats.wait_steps++;
    if (p->io->step) p->io->step(p->io->ctx);
    if (p->lost || p->in_step) return;
    p->in_step = 1;
    if (p->irq_routed && p->io->irq_status(p->io->ctx)) ciuki_nv_fail(p, "irq_route");
    (void)service_irq(p); /* Linux busy waits still progress while the worker waits for this reservation. */
    if (!p->lost) ciuki_nv_run_work(0);
    p->in_step = 0;
}

void ciuki_nv_udelay(unsigned long us)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p) return;
    if (p->io->delay_us) p->io->delay_us(p->io->ctx, (unsigned)us);
    ciuki_nv_wait_step();
}

long ciuki_nv_schedule_timeout(long t)
{
    ciuki_nv_udelay(1000);
    return t > 1 ? t - 1 : 0;
}

int ciuki_nv_schedule_hrtimeout(ktime_t *t, enum hrtimer_mode mode)
{
    (void)mode;
    u64 ns = t ? (u64)t->tv64 : 0;
    u32 rem;
    u64 us = ciuki_nv_div64(ns, 1000u, &rem);
    ciuki_nv_udelay(us > 1000 ? 1000 : us ? (unsigned long)us : 1);
    return 0;
}

int ciuki_nv_queue_work(struct work_struct *w, unsigned long delay)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || w->pending) return 0;
    w->pending = 1;
    w->due = jiffies + delay;
    list_add_tail(&w->entry, &p->works);
    return 1;
}

int ciuki_nv_cancel_work(struct work_struct *w)
{
    if (!w->pending) return 0;
    list_del_init(&w->entry);
    w->pending = 0;
    return 1;
}

void ciuki_nv_run_work(int force)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->in_work || p->lost || p->pci_d3 || p->pm_sleep || p->pm_transition) return;
    p->in_work = 1;
    /* Each item queued now runs at most once in this pass. */
    LIST_HEAD(ready);
    struct work_struct *w, *n;
    list_for_each_entry_safe(w, n, &p->works, entry)
        if (force || time_after_eq(jiffies, w->due)) list_move_tail(&w->entry, &ready);
    while (!list_empty(&ready)) {
        w = list_first_entry(&ready, struct work_struct, entry);
        list_del_init(&w->entry);
        w->pending = 0;
        p->stats.works++;
        w->func(w);
    }
    p->in_work = 0;
}

void ciuki_nv_flush_work(void)
{
    ciuki_nv_run_work(1);
}

/* ---- idr (lib/idr.c semantics: lowest free id >= start) ------------------------ */
void ciuki_nv_idr_init(struct idr *idr)
{
    idr->slot = NULL;
    idr->size = 0;
    idr->last = 0;
}

int ciuki_nv_idr_get_new_above(struct idr *idr, void *ptr, int start, int *id)
{
    if (start < 0) return -EINVAL;
    int i = start;
    while (i < idr->size && idr->slot[i]) i++;
    if (i >= idr->size) {
        int size = idr->size ? idr->size * 2 : 64;
        while (size <= i) size *= 2;
        void **slot = ciuki_nv_kmalloc((size_t)size * sizeof(void *), __GFP_ZERO);
        /* Linux's -EAGAIN requests another idr_pre_get allocation. This
         * private serialized allocator allocates here instead: an actual
         * allocation refusal is -ENOMEM, never an endless retry. */
        if (!slot) return -ENOMEM;
        if (idr->slot) { memcpy(slot, idr->slot, (size_t)idr->size * sizeof(void *)); ciuki_nv_kfree(idr->slot); }
        idr->slot = slot;
        idr->size = size;
    }
    idr->slot[i] = ptr;
    *id = i;
    return 0;
}

void *ciuki_nv_idr_find(struct idr *idr, int id)
{
    return id >= 0 && id < idr->size ? idr->slot[id] : NULL;
}

/* lib/idr.c frees the layers of an idr that becomes empty. */
void ciuki_nv_idr_remove(struct idr *idr, int id)
{
    if (id < 0 || id >= idr->size) return;
    idr->slot[id] = NULL;
    for (int i = 0; i < idr->size; i++) if (idr->slot[i]) return;
    ciuki_nv_kfree(idr->slot);
    idr->slot = NULL;
    idr->size = 0;
}

void *ciuki_nv_idr_replace(struct idr *idr, void *ptr, int id)
{
    if (id < 0 || id >= idr->size || !idr->slot[id]) return ERR_PTR(-ENOENT);
    void *old = idr->slot[id];
    idr->slot[id] = ptr;
    return old;
}

int ciuki_nv_idr_for_each(struct idr *idr, int (*fn)(int, void *, void *), void *data)
{
    for (int i = 0; i < idr->size; i++)
        if (idr->slot[i]) { int e = fn(i, idr->slot[i], data); if (e) return e; }
    return 0;
}

void ciuki_nv_idr_destroy(struct idr *idr)
{
    ciuki_nv_kfree(idr->slot);
    idr->slot = NULL;
    idr->size = 0;
}

/* ---- DRM core (Linux v3.3 drm_pci.c, drm_stub.c, drm_irq.c, drm_bufs.c) ---------- */
/* drm_pci.c drm_pci_init for a modesetting driver: pci_register_driver,
 * whose probe runs for the one function the owner bound (vendor/class
 * matched against the driver's id_table like pci_match_id). */
int drm_pci_init(struct drm_driver *driver, struct pci_driver *pdriver)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    INIT_LIST_HEAD(&driver->device_list);
    p->driver = driver;
    p->pci_driver = pdriver;
    for (const struct pci_device_id *id = pdriver->id_table; id->vendor || id->class_mask; id++) {
        if ((id->vendor != PCI_ANY_ID && id->vendor != p->pdev.vendor) ||
            (id->device != PCI_ANY_ID && id->device != p->pdev.device) ||
            ((id->class ^ p->pdev.class) & id->class_mask)) continue;
        return pdriver->probe(&p->pdev, id);
    }
    return -ENODEV;
}

void drm_pci_exit(struct drm_driver *driver, struct pci_driver *pdriver)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    (void)driver;
    if (p->dev && pdriver->remove) pdriver->remove(&p->pdev);
}

/* drm_stub.c drm_get_pci_dev + drm_fill_in_dev (GEM, optional AGP, no legacy
 * contexts); the minor is the primary node record only. */
int drm_get_pci_dev(struct pci_dev *pdev, const struct pci_device_id *ent, struct drm_driver *driver)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    struct drm_device *dev = kzalloc(sizeof(*dev), GFP_KERNEL);
    int ret;
    if (!dev) return -ENOMEM;
    dev->pdev = pdev;
    dev->dev = &pdev->dev;
    dev->pci_device = p->cfg.engine_device ? p->cfg.engine_device : pdev->device;
    dev->pci_vendor = pdev->vendor;
    INIT_LIST_HEAD(&dev->filelist);
    INIT_LIST_HEAD(&dev->maplist);
    INIT_LIST_HEAD(&dev->mode_config.crtc_list);
    INIT_LIST_HEAD(&dev->mode_config.connector_list);
    INIT_LIST_HEAD(&dev->mode_config.encoder_list);
    INIT_LIST_HEAD(&dev->mode_config.fb_list);
    INIT_LIST_HEAD(&dev->vblank_event_list); /* fx-gpunv A9: drm_events_release walks it before any vblank init */
    spin_lock_init(&dev->count_lock);
    mutex_init(&dev->struct_mutex);
    dev->driver = driver;
    ret = drm_ht_create(&dev->map_hash, 12);
    if (ret) goto out;
    if (driver->driver_features & DRIVER_GEM) {
        ret = drm_gem_init(dev);
        if (ret) goto out_hash;
    }
    pci_set_drvdata(pdev, dev);
    p->primary = (struct drm_minor){.index = 0, .type = 0, .dev = dev};
    dev->primary = &p->primary;
    p->dev = dev;
    ciuki_nv_agp_init(p, dev);
    ret = ciuki_nv_i2c_init(p);
    if (ret) goto out_gem;
    if (driver->load) {
        ret = driver->load(dev, ent->driver_data);
        if (ret) goto out_gem;
    }
    list_add_tail(&dev->driver_item, &driver->device_list);
    return 0;
out_gem:
    (void)ciuki_nv_irq_detach(p);
    ciuki_nv_i2c_fini(p);
    ciuki_nv_agp_fini(dev);
    p->dev = NULL;
    pci_set_drvdata(pdev, NULL);
    if (driver->driver_features & DRIVER_GEM) drm_gem_destroy(dev);
out_hash:
    drm_ht_remove(&dev->map_hash);
out:
    kfree(dev);
    return ret;
}

/* drm_stub.c drm_put_dev. */
void drm_put_dev(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!dev) return;
    if (ciuki_nv_irq_detach(p)) return;
    if (dev->driver->unload) dev->driver->unload(dev);
    ciuki_nv_i2c_fini(p);
    ciuki_nv_agp_fini(dev);
    drm_ht_remove(&dev->map_hash);
    if (dev->driver->driver_features & DRIVER_GEM) drm_gem_destroy(dev);
    list_del(&dev->driver_item);
    pci_set_drvdata(dev->pdev, NULL);
    p->dev = NULL;
    kfree(dev);
}

int ciuki_nv_irq_detach(struct ciuki_nv_port *p)
{
    if (!p || !p->irq_routed) return 0;
    p->io->write(p->io->ctx, NV03_PMC_INTR_EN_0, 0);
    int e = p->io->irq_detach(p->io->ctx);
    if (e) { ciuki_nv_fail(p, "irq_detach"); return e; }
    p->irq_routed = 0;
    return 0;
}

/* drm_irq.c ordering: preinstall masks sources, attach binds the requester,
 * postinstall enables them. An absent route keeps master-masked polling. */
int drm_irq_install(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    int ret = 0;
    if (!drm_core_check_feature(dev, DRIVER_HAVE_IRQ)) return -EINVAL;
    if (drm_dev_to_irq(dev) == 0) return -EINVAL;
    if (dev->irq_enabled) return -EBUSY;
    dev->irq_enabled = 1;
    if (dev->driver->irq_preinstall) dev->driver->irq_preinstall(dev);
    if (p->io->irq_attach && p->io->irq_detach && p->io->irq_status) {
        ret = p->io->irq_attach(p->io->ctx, routed_irq, p);
        if (ret && ret != -ENODEV) { dev->irq_enabled = 0; return ret; }
        p->irq_routed = !ret;
        ret = 0;
    }
    p->irq_installed = 1;
    if (dev->driver->irq_postinstall) ret = dev->driver->irq_postinstall(dev);
    if (ret < 0) {
        if (dev->driver->irq_uninstall) dev->driver->irq_uninstall(dev);
        (void)ciuki_nv_irq_detach(p);
        p->irq_installed = 0; dev->irq_enabled = 0;
    }
    return ret;
}

int drm_irq_uninstall(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!dev->irq_enabled) return -EINVAL;
    dev->irq_enabled = 0;
    if (dev->driver->irq_uninstall) dev->driver->irq_uninstall(dev);
    p->irq_installed = 0;
    return ciuki_nv_irq_detach(p);
}

/* Character-device entry points the fops record names; the CiukiOS DRM
 * dispatcher replaces the device node, so none of them is reachable. */
int drm_open(struct inode *inode, struct file *filp) { (void)inode; (void)filp; return -ENODEV; }
int drm_release(struct inode *inode, struct file *filp) { (void)inode; (void)filp; return 0; }
long drm_ioctl(struct file *filp, unsigned int cmd, unsigned long arg) { (void)filp; (void)cmd; (void)arg; return -EINVAL; }
unsigned int drm_poll(struct file *filp, struct poll_table_struct *wait)
{ struct drm_file *file = filp ? filp->private_data : NULL; (void)wait;
  return file && !list_empty(&file->event_list) ? 0x41u /* POLLIN | POLLRDNORM */ : 0; }
int drm_fasync(int fd, struct file *filp, int on) { (void)fd; (void)filp; (void)on; return 0; }
ssize_t drm_read(struct file *filp, char __user *buf, size_t n, loff_t *off)
{
    struct drm_file *file = filp ? filp->private_data : NULL;
    size_t copied = 0;
    (void)off;
    if (!file) return -EINVAL;
    while (!list_empty(&file->event_list)) {
        struct drm_pending_event *event = list_first_entry(&file->event_list, struct drm_pending_event, link);
        size_t bytes = event->event->length;
        if (bytes > n - copied) break;
        if (copy_to_user(buf + copied, event->event, bytes)) return copied ? (ssize_t)copied : -EFAULT;
        file->event_space += bytes;
        copied += bytes;
        list_del(&event->link);
        ciuki_nv_event_destroy(event);
    }
    /* The private dispatcher is nonblocking; wait points service IRQs under
     * its reservation, never sleep while holding a KMS record lock. */
    return copied ? (ssize_t)copied : -EAGAIN;
}
int drm_mmap(struct file *filp, struct vm_area_struct *vma) { (void)filp; (void)vma; return -ENODEV; }
int ttm_bo_mmap(struct file *filp, struct vm_area_struct *vma, struct ttm_bo_device *bdev)
{ (void)filp; (void)vma; (void)bdev; return -ENODEV; }
void drm_vm_open_locked(struct vm_area_struct *vma) { (void)vma; }
void drm_vm_close_locked(struct vm_area_struct *vma) { (void)vma; }
void drm_core_reclaim_buffers(struct drm_device *dev, struct drm_file *file) { (void)dev; (void)file; }

/* drm_bufs.c drm_order. */
int drm_order(unsigned long size)
{
    int order;
    unsigned long tmp;
    for (order = 0, tmp = size >> 1; tmp; tmp >>= 1, order++)
        ;
    if (size & (size - 1)) ++order;
    return order;
}

/* drm_sysfs.c: no class device node; the device core's final put calls the
 * release callback (ttm_module.c waits for it). */
int drm_class_device_register(struct device *dev)
{
    (void)dev;
    return 0;
}

void drm_class_device_unregister(struct device *dev)
{
    if (dev && dev->release) dev->release(dev);
}

/* v3.3 i2c-core.c: adapters are serialized by the display-owner section;
 * nouveau supplies the full bit-banging master_xfer implementation. */
int i2c_transfer(struct i2c_adapter *a, struct i2c_msg *msgs, int count)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    int ret;
    if (!p || p->lost) return -EIO;
    if (p->pci_d3 || p->pm_sleep) return -EBUSY;
    if (!a || !a->registered || !a->algo || !a->algo->master_xfer || !msgs || count <= 0) return -EINVAL;
    for (int i = 0; i < count; i++)
        if (msgs[i].addr > 0x7f || (msgs[i].flags & ~I2C_M_RD) || (!msgs[i].buf && msgs[i].len)) return -EINVAL;
    ret = a->algo->master_xfer(a, msgs, count);
    if (ret != count) p->i2c_error = ret < 0 ? ret : -EIO;
    return ret;
}
static u8 pec(u8 crc, const u8 *bytes, unsigned count)
{
    while (count--) {
        crc ^= *bytes++;
        for (unsigned i = 0; i < 8; i++) crc = (u8)((crc << 1) ^ ((crc & 0x80) ? 7 : 0));
    }
    return crc;
}
s32 i2c_smbus_xfer(struct i2c_adapter *a, u16 address, unsigned short flags,
                   char rw, u8 command, int size, union i2c_smbus_data *data)
{
    if ((rw != I2C_SMBUS_READ && rw != I2C_SMBUS_WRITE) || address > 0x7f ||
        (flags & ~I2C_CLIENT_PEC) || (size != I2C_SMBUS_BYTE && size != I2C_SMBUS_BYTE_DATA && size != I2C_SMBUS_WORD_DATA) ||
        (!data && (size != I2C_SMBUS_BYTE || rw == I2C_SMBUS_READ))) return -EOPNOTSUPP;
    u8 tx[4] = {command, 0, 0, 0}, rx[3] = {0};
    unsigned n = size == I2C_SMBUS_WORD_DATA ? 2 : 1;
    struct i2c_msg msgs[2] = {{address, 0, 1, tx}, {address, I2C_M_RD, n, rx}};
    int count = rw == I2C_SMBUS_READ && size != I2C_SMBUS_BYTE ? 2 : 1;
    if (rw == I2C_SMBUS_READ && count == 1) msgs[0] = msgs[1];
    if (rw == I2C_SMBUS_WRITE && size != I2C_SMBUS_BYTE) {
        tx[1] = size == I2C_SMBUS_WORD_DATA ? data->word & 255 : data->byte;
        if (n == 2) tx[2] = data->word >> 8;
        msgs[0].len += n;
    }
    u8 crc = 0;
    if (flags & I2C_CLIENT_PEC) {
        u8 addr = address << 1;
        if (!(msgs[0].flags & I2C_M_RD)) { crc = pec(crc, &addr, 1); crc = pec(crc, tx, msgs[0].len); }
        if (rw == I2C_SMBUS_WRITE) tx[msgs[0].len++] = crc;
        else msgs[count - 1].len++;
    }
    int ret = i2c_transfer(a, msgs, count);
    if (ret != count) return ret < 0 ? ret : -EIO;
    if (rw == I2C_SMBUS_READ) {
        if (flags & I2C_CLIENT_PEC) {
            u8 addr = (address << 1) | 1;
            crc = pec(pec(crc, &addr, 1), rx, n);
            if (crc != rx[n]) { ciuki_nv_current->i2c_error = -EBADMSG; return -EBADMSG; }
        }
        if (n == 2) data->word = rx[0] | (u16)rx[1] << 8;
        else data->byte = rx[0];
    }
    return 0;
}
static s32 smbus(const struct i2c_client *c, char rw, u8 command, int size, union i2c_smbus_data *data)
{
    if (!c) return -EINVAL;
    s32 ret = i2c_smbus_xfer(c->adapter, c->addr, c->flags, rw, command, size, data);
    if (ret) return ret;
    if (rw == I2C_SMBUS_WRITE) return 0;
    return size == I2C_SMBUS_WORD_DATA ? data->word : data->byte;
}
s32 i2c_smbus_read_byte(const struct i2c_client *c)
{ union i2c_smbus_data d = {0}; return smbus(c, I2C_SMBUS_READ, 0, I2C_SMBUS_BYTE, &d); }
s32 i2c_smbus_write_byte(const struct i2c_client *c, u8 v)
{ return smbus(c, I2C_SMBUS_WRITE, v, I2C_SMBUS_BYTE, NULL); }
s32 i2c_smbus_read_byte_data(const struct i2c_client *c, u8 reg)
{ union i2c_smbus_data d = {0}; return smbus(c, I2C_SMBUS_READ, reg, I2C_SMBUS_BYTE_DATA, &d); }
s32 i2c_smbus_write_byte_data(const struct i2c_client *c, u8 reg, u8 v)
{ union i2c_smbus_data d = {.byte = v}; return smbus(c, I2C_SMBUS_WRITE, reg, I2C_SMBUS_BYTE_DATA, &d); }
s32 i2c_smbus_read_word_data(const struct i2c_client *c, u8 reg)
{ union i2c_smbus_data d = {0}; return smbus(c, I2C_SMBUS_READ, reg, I2C_SMBUS_WORD_DATA, &d); }
s32 i2c_smbus_write_word_data(const struct i2c_client *c, u8 reg, u16 v)
{ union i2c_smbus_data d = {.word = v}; return smbus(c, I2C_SMBUS_WRITE, reg, I2C_SMBUS_WORD_DATA, &d); }
int strcasecmp(const char *a, const char *b)
{
    unsigned char x, y;
    do {
        x = (unsigned char)*a++; y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return (int)x - (int)y;
    } while (x);
    return 0;
}

int ciuki_nv_irq_reattach(struct ciuki_nv_port *p)
{
    if (!p || p->lost || p->pci_d3 || p->pm_sleep || p->irq_routed || !p->io->irq_attach) return -EINVAL;
    int ret = p->io->irq_attach(p->io->ctx, routed_irq, p);
    if (ret == -ENODEV) return 0; /* same polled fallback as initial install */
    if (!ret) p->irq_routed = true;
    return ret;
}
