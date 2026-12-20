/* SPDX-License-Identifier: GPL-2.0-only
 * fx-agpport: the Linux kernel services that the unmodified Linux v6.1.100
 * agpgart core (drivers/char/agp/{backend,generic,isoch}.c), its chipset
 * backends (intel-agp.c, intel-gtt.c, via-agp.c, nvidia-agp.c) and the DRM
 * AGP layer (drivers/gpu/drm/drm_agpsupport.c) call. Every <linux/...>,
 * <asm/...> and <drm/...> header those files include resolves to a one-line
 * header in this directory that includes this file, except the vendored
 * upstream headers (linux/agp_backend.h, linux/agpgart.h, linux/pci_ids.h,
 * uapi/linux/{agpgart,pci_regs}.h, drm/intel-gtt.h, asm/agp.h).
 *
 * The implementations live in ../linux_port.c and call the CiukiOS
 * platform (include/ciuki/agp.h). Semantics follow the Linux v6.1.100
 * originals named next to each declaration; where CiukiOS differs, the
 * difference is stated here and in docs/validation/fx-agpport.md.
 * Freestanding: only compiler headers; never the host or kernel libc. */
#ifndef CIUKI_AGP_LINUX_H
#define CIUKI_AGP_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1  /* uapi headers: kernel view */
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>

/* ---- linux/types.h, linux/compiler.h ------------------------------------ */
/* asm-generic/int-ll64.h: 64-bit types are long long on every arch. */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef uint32_t __le32;
/* i686 kernel ABI: 32-bit DMA, physical and resource addresses. */
typedef uint32_t dma_addr_t;
typedef uint32_t phys_addr_t;
typedef uint32_t resource_size_t;
typedef long off_t;
typedef long ssize_t;
typedef unsigned long kernel_ulong_t;
typedef unsigned int gfp_t;
typedef unsigned int pci_power_t;
typedef struct { int counter; } atomic_t;
typedef int pid_t;
typedef struct { unsigned long pgprot; } pgprot_t;
struct file;
struct vm_area_struct;
struct vm_operations_struct;
#define __iomem
#define __user
#define __init
#define __exit
#define __initdata
#define __must_check
#define __always_unused __attribute__((unused))
#define __maybe_unused __attribute__((unused))
#define fallthrough __attribute__((fallthrough))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v) (*(volatile __typeof__(x) *)&(x) = (v))
#define barrier() __asm__ volatile("" ::: "memory")
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BIT(n) (1UL << (n))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define upper_32_bits(n) ((u32)(((u64)(n)) >> 32))
#define lower_32_bits(n) ((u32)(n))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define IS_ENABLED(option) __ciuki_is_enabled_##option
#define __ciuki_is_enabled_CONFIG_AGP 1
#define __ciuki_is_enabled_CONFIG_AGP_INTEL 1
#define __ciuki_is_enabled_CONFIG_DRM_LEGACY 0  /* no /dev/agpgart frontend (frontend.c not ported) */
#define CONFIG_X86 1
#define CIUKI_AGP_PORT 1  /* the listed CiukiOS hunks in third_party/linux-agpgart */
#define CONFIG_X86_32 1
/* CONFIG_PM, CONFIG_INTEL_IOMMU, MODULE stay undefined. */

/* ---- errno ------------------------------------------------------------- */
#define EPERM 1
#define ENOENT 2
#define EIO 5
#define ENXIO 6
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define ENODEV 19
#define EINVAL 22
#define ENOSPC 28
#define ENOSYS 38
#define EOPNOTSUPP 95
#define IS_ERR_VALUE(x) ((unsigned long)(x) >= (unsigned long)-4095)

/* ---- string (kernel lib / freestanding libc) --------------------------- */
void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);
int strcmp(const char *, const char *);
size_t strlen(const char *);

/* ---- printk, linux/dev_printk.h ---------------------------------------- */
#define KERN_EMERG ""
#define KERN_ERR ""
#define KERN_WARNING ""
#define KERN_INFO ""
#define KERN_DEBUG ""
#define KERN_CONT ""
int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
struct device;
void ciuki_dev_printk(const struct device *, const char *level, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
#define dev_emerg(d, ...) ciuki_dev_printk((d), "emerg", __VA_ARGS__)
#define dev_err(d, ...) ciuki_dev_printk((d), "err", __VA_ARGS__)
#define dev_warn(d, ...) ciuki_dev_printk((d), "warn", __VA_ARGS__)
#define dev_info(d, ...) ciuki_dev_printk((d), "info", __VA_ARGS__)
#define dev_dbg(d, ...) ((void)(d))
#define pr_info(...) printk(__VA_ARGS__)
#define pr_err(...) printk(__VA_ARGS__)
#define pr_warn(...) printk(__VA_ARGS__)
#define WARN_ON(c) ({ int __w = !!(c); if (__w) printk("agpgart: WARN_ON(%s)\n", #c); __w; })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define BUG_ON(c) do { if (c) ciuki_agp_bug(#c); } while (0)
void ciuki_agp_bug(const char *);
/* fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.5): the
 * intel-gtt.c hunks of an integrated i81x requester. table: the firmware's
 * PGETBL_CTL (enabled, the table kept, S1); owned: the GTT entry range
 * agpgart may clear and bind (S2). */
bool ciuki_agp_i81x_table(u32 pgetbl_ctl);
void ciuki_agp_i81x_owned(int *start, int *end);

/* ---- current task (generic.c prints current->comm) --------------------- */
struct task_struct { char comm[16]; };
extern struct task_struct ciuki_agp_current;
#define current (&ciuki_agp_current)

/* ---- linux/list.h (the original doubly linked list semantics) ---------- */
struct list_head { struct list_head *next, *prev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l; l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; prev->next = n; }
static inline void list_add(struct list_head *n, struct list_head *h) { __list_add(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { __list_add(n, h->prev, h); }
static inline void list_del(struct list_head *e)
{ e->next->prev = e->prev; e->prev->next = e->next; e->next = e; e->prev = e; }
static inline int list_empty(const struct list_head *h) { return h->next == h; }
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_for_each(pos, head) for (pos = (head)->next; pos != (head); pos = pos->next)
#define list_for_each_safe(pos, n, head) \
    for (pos = (head)->next, n = pos->next; pos != (head); pos = n, n = pos->next)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member); &pos->member != (head); \
         pos = list_next_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member), n = list_next_entry(pos, member); \
         &pos->member != (head); pos = n, n = list_next_entry(n, member))

/* ---- atomics, locks (uniprocessor kernel; never called from IRQs) ------ */
static inline int atomic_read(const atomic_t *a) { return READ_ONCE(a->counter); }
static inline void atomic_set(atomic_t *a, int v) { WRITE_ONCE(a->counter, v); }
static inline void atomic_inc(atomic_t *a) { a->counter++; }
static inline void atomic_dec(atomic_t *a) { a->counter--; }
typedef struct { int unused; } spinlock_t;
#define spin_lock_init(l) ((void)(l))
#define spin_lock(l) ((void)(l))
#define spin_unlock(l) ((void)(l))
struct mutex { int unused; };
#define mutex_init(m) ((void)(m))
#define mutex_lock(m) ((void)(m))
#define mutex_unlock(m) ((void)(m))
#define BITS_PER_LONG (8 * (int)sizeof(long))
static inline void set_bit(long nr, unsigned long *a) { a[nr / BITS_PER_LONG] |= 1UL << (nr % BITS_PER_LONG); }
static inline void clear_bit(long nr, unsigned long *a) { a[nr / BITS_PER_LONG] &= ~(1UL << (nr % BITS_PER_LONG)); }
unsigned long find_first_zero_bit(const unsigned long *, unsigned long);
#define on_each_cpu(fn, info, wait) ((fn)(info))  /* one CPU (kernel baseline) */

/* ---- time: linux/jiffies.h, linux/delay.h ------------------------------ */
#define HZ 1000
unsigned long ciuki_agp_jiffies(void);
#define jiffies ciuki_agp_jiffies()
#define msecs_to_jiffies(ms) ((unsigned long)(ms))
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before_eq(a, b) ((long)((a) - (b)) <= 0)
void udelay(unsigned long);
void msleep(unsigned int);

/* ---- memory: slab, vmalloc, page allocator ----------------------------- */
#define GFP_KERNEL 0x1u
#define GFP_DMA32 0x2u
#define __GFP_ZERO 0x4u
#define __GFP_NORETRY 0x8u
#define __GFP_NOWARN 0x10u
#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL << PAGE_SHIFT)
#define PAGE_MASK (~(PAGE_SIZE - 1))
void *kmalloc(size_t, gfp_t);
void *kzalloc(size_t, gfp_t);
void *kmalloc_array(size_t, size_t, gfp_t);
/* fx-radeonops (ati-agp.c): kcalloc (slab.h, a zeroed kmalloc_array). */
static inline void *kcalloc(size_t n, size_t size, gfp_t flags) { return kmalloc_array(n, size, flags); }
void kfree(const void *);
void *kvmalloc(size_t, gfp_t);
void kvfree(const void *);
void *vzalloc(unsigned long);
void vfree(const void *);
/* struct page: CiukiOS has no mem_map. A page pointer encodes its page
 * frame number (CIUKI_PAGE_BASE + pfn); it is compared and stepped as
 * Linux does (generic.c walks the GATT's pages with page++) but never
 * dereferenced. Page flags and reference counts are no-ops: a CiukiOS
 * page is owned by its allocator from alloc_page() to __free_page(). */
struct page { unsigned char never_dereferenced; };
#define CIUKI_PAGE_BASE ((uintptr_t)0x1000u)
static inline struct page *pfn_to_page(unsigned long pfn) { return (struct page *)(CIUKI_PAGE_BASE + pfn); }
static inline unsigned long page_to_pfn(const struct page *p) { return (unsigned long)((uintptr_t)p - CIUKI_PAGE_BASE); }
static inline phys_addr_t page_to_phys(const struct page *p) { return (phys_addr_t)(page_to_pfn(p) << PAGE_SHIFT); }
void *ciuki_agp_phys_to_virt(phys_addr_t);
phys_addr_t ciuki_agp_virt_to_phys(const volatile void *);
#define phys_to_virt(p) ciuki_agp_phys_to_virt(p)
#define virt_to_phys(v) ciuki_agp_virt_to_phys(v)
#define virt_to_page(v) pfn_to_page(virt_to_phys(v) >> PAGE_SHIFT)
#define page_address(p) phys_to_virt(page_to_phys(p))
#define SetPageReserved(p) ((void)(p))
#define ClearPageReserved(p) ((void)(p))
#define get_page(p) ((void)(p))
#define put_page(p) ((void)(p))
struct page *alloc_page(gfp_t);
struct page *alloc_pages(gfp_t, unsigned int order);
void __free_page(struct page *);
void __free_pages(struct page *, unsigned int order);
unsigned long __get_free_pages(gfp_t, unsigned int order);
void free_pages(unsigned long addr, unsigned int order);
/* fx-radeonops (ati-agp.c): the order-0 forms (gfp.h). */
#define __get_free_page(gfp) __get_free_pages((gfp), 0)
#define free_page(addr) free_pages((addr), 0)
unsigned long totalram_pages(void);

/* ---- caching: asm/set_memory.h, asm/cacheflush.h, wbinvd --------------
 * Linux makes AGP pages and the GATT uncached in its direct map. CiukiOS
 * refuses mixed cache aliases of RAM (vmm_cache_alias_ok) and keeps its
 * permanent direct map write-back, so these calls record the pages as
 * device-visible and coherence is kept by writing the CPU caches back
 * before the device may read them: wbinvd() is asm/agp.h flush_agp_cache(),
 * and ciuki_agp_publish() runs it before every chipset configuration
 * cycle that follows a GATT write (linux_port.c). fx-radeonops (row 4):
 * ati-agp.c hands its table to the bridge through the bridge's BAR1
 * registers (ATI_GART_BASE, the ATI_GART_CACHE_CNTRL TLB flush), so a
 * write into a mapped register window publishes first as well: the write
 * helpers below report the target before the store. */
int set_memory_uc(unsigned long addr, int numpages);
int set_memory_wb(unsigned long addr, int numpages);
int set_memory_wc(unsigned long addr, int numpages);
int set_pages_uc(struct page *, int numpages);
int set_pages_wb(struct page *, int numpages);
int set_pages_array_uc(struct page **, int addrinarray);
int set_pages_array_wb(struct page **, int addrinarray);
void wbinvd(void);
void wbinvd_on_all_cpus(void);
#define clflush_cache_range(a, n) wbinvd()

/* ---- MMIO: asm/io.h ---------------------------------------------------- */
void __iomem *ioremap(phys_addr_t, unsigned long);
void __iomem *ioremap_wc(phys_addr_t, unsigned long);
void iounmap(volatile void __iomem *);
/* Review r2 finding 7: a register write (a mapped device window) publishes
 * pending GATT writes before the store; a GATT write marks them pending
 * after the store, so a publish between the two cannot leave it unflushed. */
int ciuki_agp_is_window(const volatile void *);
void ciuki_agp_note_write(const volatile void *);
static inline u32 readl(const volatile void __iomem *a) { return *(const volatile u32 *)a; }
static inline u16 readw(const volatile void __iomem *a) { return *(const volatile u16 *)a; }
static inline u8 readb(const volatile void __iomem *a) { return *(const volatile u8 *)a; }
static inline void writel(u32 v, volatile void __iomem *a)
{ int w = ciuki_agp_is_window(a); *(volatile u32 *)a = v; if (!w) ciuki_agp_note_write(a); }
static inline void writew(u16 v, volatile void __iomem *a)
{ int w = ciuki_agp_is_window(a); *(volatile u16 *)a = v; if (!w) ciuki_agp_note_write(a); }
static inline void writeb(u8 v, volatile void __iomem *a)
{ int w = ciuki_agp_is_window(a); *(volatile u8 *)a = v; if (!w) ciuki_agp_note_write(a); }
#define writel_relaxed writel
#define wmb() barrier()
#define mb() barrier()
#define rmb() barrier()

/* ---- MSRs (nvidia-agp.c programs the K7 IORRs) ------------------------- */
void ciuki_agp_rdmsr(u32 msr, u32 *lo, u32 *hi);
void ciuki_agp_wrmsr(u32 msr, u32 lo, u32 hi);
#define rdmsr(msr, lo, hi) ciuki_agp_rdmsr((msr), &(lo), &(hi))
#define wrmsr(msr, lo, hi) ciuki_agp_wrmsr((msr), (lo), (hi))
#define MSR_K7_HWCR 0xc0010015

/* ---- linux/module.h, linux/init.h -------------------------------------- */
struct module { int unused; };
#define THIS_MODULE ((struct module *)0)
#define EXPORT_SYMBOL(s)
#define EXPORT_SYMBOL_GPL(s)
#define MODULE_AUTHOR(s)
#define MODULE_DESCRIPTION(s)
#define MODULE_LICENSE(s)
#define MODULE_ALIAS_MISCDEV(m)
#define MODULE_DEVICE_TABLE(type, name)
#define module_param(n, t, p)
#define MODULE_PARM_DESC(n, d)
static inline bool try_module_get(struct module *m) { (void)m; return true; }
static inline void module_put(struct module *m) { (void)m; }
/* Each upstream module_init/module_exit names one entry of the CiukiOS
 * start/stop table (linux_port.c ciuki_agp_modules), in Makefile order. */
#define module_init(fn) int (*const ciuki_agp_init_##fn)(void) = fn;
#define module_exit(fn) void (*const ciuki_agp_exit_##fn)(void) = fn;
#define __setup(str, fn) static int (*const ciuki_agp_setup_##fn)(char *) __attribute__((unused)) = fn;

/* ---- linux/device.h ---------------------------------------------------- */
struct device { const char *name; void *driver_data; struct device *parent; };
static inline void *dev_get_drvdata(const struct device *d) { return d->driver_data; }
static inline void dev_set_drvdata(struct device *d, void *p) { d->driver_data = p; }

/* ---- linux/ioport.h ---------------------------------------------------- */
#define IORESOURCE_MEM 0x00000200
#define IORESOURCE_PREFETCH 0x00002000
struct resource { resource_size_t start, end; const char *name; unsigned long flags; };
extern struct resource iomem_resource;
int request_resource(struct resource *root, struct resource *n);
int release_resource(struct resource *);
static inline resource_size_t resource_size(const struct resource *r) { return r->end - r->start + 1; }

/* ---- linux/pci.h ------------------------------------------------------- */
#include <linux/pci_ids.h>
#include <uapi/linux/pci_regs.h>
#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_ANY_ID (~0)
#define DEVICE_COUNT_RESOURCE 6
#define PCI_D0 ((pci_power_t)0)
#define PCI_D3hot ((pci_power_t)3)
/* self: the bridge whose secondary bus this is (NULL for bus 0), as
 * probe.c pci_add_new_bus sets child->self; pci_upstream_bridge reads it. */
struct pci_dev;
struct pci_bus { unsigned char number; int domain; struct pci_dev *self; };
struct pci_dev {
    struct pci_bus *bus;
    unsigned int devfn;
    unsigned short vendor, device, subsystem_vendor, subsystem_device;
    unsigned int class;  /* 24 bits: base class, subclass, programming interface */
    u8 revision, hdr_type;
    struct device dev;
    struct resource resource[DEVICE_COUNT_RESOURCE];
    struct pci_driver *driver;
    char name[16];
    int ciuki_index;      /* CiukiOS inventory position */
    int enable_cnt;       /* pci.c pci_enable_device_flags / pci_is_enabled */
    bool is_busmaster;    /* pci.c __pci_set_master */
};
#define to_pci_dev(d) container_of(d, struct pci_dev, dev)
struct pci_device_id {
    u32 vendor, device, subvendor, subdevice, class, class_mask;
    kernel_ulong_t driver_data;
};
#define PCI_DEVICE(vend, dev) .vendor = (vend), .device = (dev), \
    .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
#define PCI_VDEVICE(vend, dev) .vendor = PCI_VENDOR_ID_##vend, .device = (dev), \
    .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID, 0, 0
struct dev_pm_ops { int unused; };
#define SIMPLE_DEV_PM_OPS(name, s, r) const struct dev_pm_ops name __attribute__((unused)) = {0}
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    int (*suspend)(struct pci_dev *, int);
    int (*resume)(struct pci_dev *);
    struct { const struct dev_pm_ops *pm; } driver;
    struct list_head ciuki_link;
};
int pci_register_driver(struct pci_driver *);
void pci_unregister_driver(struct pci_driver *);
int pci_read_config_byte(const struct pci_dev *, int where, u8 *);
int pci_read_config_word(const struct pci_dev *, int where, u16 *);
int pci_read_config_dword(const struct pci_dev *, int where, u32 *);
int pci_write_config_byte(const struct pci_dev *, int where, u8);
int pci_write_config_word(const struct pci_dev *, int where, u16);
int pci_write_config_dword(const struct pci_dev *, int where, u32);
u8 pci_find_capability(struct pci_dev *, int cap);
int pci_enable_device(struct pci_dev *);
void pci_set_master(struct pci_dev *);
int pci_assign_resource(struct pci_dev *, int);
struct pci_dev *pci_get_class(unsigned int class, struct pci_dev *from);
struct pci_dev *pci_get_device(unsigned int vendor, unsigned int device, struct pci_dev *from);
struct pci_dev *pci_get_domain_bus_and_slot(int domain, unsigned int bus, unsigned int devfn);
struct pci_dev *ciuki_pci_next(struct pci_dev *from);
#define for_each_pci_dev(d) while ((d = ciuki_pci_next(d)) != NULL)
static inline struct pci_dev *pci_dev_get(struct pci_dev *d) { return d; }
static inline void pci_dev_put(struct pci_dev *d) { (void)d; }
static inline int pci_domain_nr(struct pci_bus *b) { return b->domain; }
static inline void pci_set_drvdata(struct pci_dev *d, void *p) { d->dev.driver_data = p; }
static inline void *pci_get_drvdata(struct pci_dev *d) { return d->dev.driver_data; }
static inline const char *pci_name(const struct pci_dev *d) { return d->name; }
static inline resource_size_t pci_resource_start(const struct pci_dev *d, int bar) { return d->resource[bar].start; }
static inline resource_size_t pci_resource_len(const struct pci_dev *d, int bar)
{ return d->resource[bar].end ? d->resource[bar].end - d->resource[bar].start + 1 : 0; }
static inline resource_size_t pci_bus_address(const struct pci_dev *d, int bar) { return d->resource[bar].start; }
static inline int pci_save_state(struct pci_dev *d) { (void)d; return 0; }
static inline void pci_restore_state(struct pci_dev *d) { (void)d; }
static inline int pci_set_power_state(struct pci_dev *d, pci_power_t s) { (void)d; (void)s; return 0; }
struct pci_bus;
int pci_bus_alloc_resource(struct pci_bus *, struct resource *, resource_size_t size, resource_size_t align,
                           resource_size_t min, unsigned long type_mask,
                           resource_size_t (*alignf)(void *, const struct resource *, resource_size_t, resource_size_t),
                           void *alignf_data);
resource_size_t pcibios_align_resource(void *, const struct resource *, resource_size_t, resource_size_t);
#define PCIBIOS_MIN_MEM 0x10000000u

/* ---- DMA mapping, scatterlists (only intel-gtt.c; USE_PCI_DMA_API=0) --- */
#define DMA_BIDIRECTIONAL 0
#define DMA_BIT_MASK(n) (((n) == 64) ? ~0ULL : ((1ULL << (n)) - 1))
struct scatterlist { struct page *page; unsigned int length, offset; dma_addr_t dma_address; unsigned int dma_length; };
struct sg_table { struct scatterlist *sgl; unsigned int nents, orig_nents; };
int sg_alloc_table(struct sg_table *, unsigned int nents, gfp_t);
void sg_free_table(struct sg_table *);
static inline void sg_set_page(struct scatterlist *sg, struct page *p, unsigned int len, unsigned int off)
{ sg->page = p; sg->length = len; sg->offset = off; }
static inline struct scatterlist *sg_next(struct scatterlist *sg) { return sg + 1; }
#define for_each_sg(sglist, sg, nr, __i) for (__i = 0, sg = (sglist); __i < (nr); __i++, sg = sg_next(sg))
#define sg_dma_address(sg) ((sg)->dma_address)
#define sg_dma_len(sg) ((sg)->dma_length)
int dma_map_sg(struct device *, struct scatterlist *, int nents, int dir);
void dma_unmap_sg(struct device *, struct scatterlist *, int nents, int dir);
dma_addr_t dma_map_page(struct device *, struct page *, unsigned long off, size_t size, int dir);
void dma_unmap_page(struct device *, dma_addr_t, size_t size, int dir);
static inline int dma_mapping_error(struct device *d, dma_addr_t a) { (void)d; (void)a; return 0; }
static inline int dma_set_mask(struct device *d, u64 m) { (void)d; return m < 0xffffffffULL ? -EIO : 0; }
static inline int dma_set_coherent_mask(struct device *d, u64 m) { return dma_set_mask(d, m); }
static inline bool device_iommu_mapped(struct device *d) { (void)d; return false; }
#define intel_iommu_gfx_mapped 0

/* ---- CPU feature checks (intel-gtt.c) ---------------------------------- */
#define boot_cpu_has(f) 0
#define static_cpu_has(f) 0
#define X86_FEATURE_CLFLUSH 0

/* ---- DRM legacy (drivers/gpu/drm/drm_legacy.h and the include/drm headers) --------
 * Only the members drm_agpsupport.c touches, with Linux v6.1.100 names. */
#include <uapi/linux/agpgart.h>
#include <linux/agp_backend.h>
struct drm_agp_head {
    struct agp_kern_info agp_info;
    struct list_head memory;
    unsigned long mode;
    struct agp_bridge_data *bridge;
    int enabled;
    int acquired;
    unsigned long base;
    int agp_mtrr;
    int cant_use_aperture;
    unsigned long page_mask;
};
struct drm_agp_mem {
    unsigned long handle;
    struct agp_memory *memory;
    unsigned long bound;
    int pages;
    struct list_head head;
};
struct drm_device { struct device *dev; struct drm_agp_head *agp; u32 driver_features; };
struct drm_minor { struct drm_device *dev; };
struct drm_file { struct drm_minor *minor; };
/* include/uapi/drm/drm.h (v6.1.100), the AGP ioctl arguments. */
struct drm_agp_mode { unsigned long mode; };
struct drm_agp_buffer { unsigned long size, handle, type, physical; };
struct drm_agp_binding { unsigned long handle, offset; };
struct drm_agp_info {
    int agp_version_major, agp_version_minor;
    unsigned long mode, aperture_base, aperture_size, memory_allowed, memory_used;
    unsigned short id_vendor, id_device;
};
#define DRIVER_LEGACY 0x4000000u
static inline bool drm_core_check_feature(const struct drm_device *d, u32 f) { return (d->driver_features & f) != 0; }
#define DRM_DEBUG(...) ((void)0)
#define DRM_ERROR(...) printk(__VA_ARGS__)
int drm_legacy_agp_info(struct drm_device *, struct drm_agp_info *);
int drm_legacy_agp_acquire(struct drm_device *);
int drm_legacy_agp_release(struct drm_device *);
int drm_legacy_agp_enable(struct drm_device *, struct drm_agp_mode);
int drm_legacy_agp_alloc(struct drm_device *, struct drm_agp_buffer *);
int drm_legacy_agp_free(struct drm_device *, struct drm_agp_buffer *);
int drm_legacy_agp_unbind(struct drm_device *, struct drm_agp_binding *);
int drm_legacy_agp_bind(struct drm_device *, struct drm_agp_binding *);
struct drm_agp_head *drm_legacy_agp_init(struct drm_device *);
void drm_legacy_agp_clear(struct drm_device *);
int drm_legacy_agp_info_ioctl(struct drm_device *, void *, struct drm_file *);
int drm_legacy_agp_acquire_ioctl(struct drm_device *, void *, struct drm_file *);
int drm_legacy_agp_release_ioctl(struct drm_device *, void *, struct drm_file *);
int drm_legacy_agp_enable_ioctl(struct drm_device *, void *, struct drm_file *);
int drm_legacy_agp_alloc_ioctl(struct drm_device *, void *, struct drm_file *);
int drm_legacy_agp_free_ioctl(struct drm_device *, void *, struct drm_file *);
int drm_legacy_agp_unbind_ioctl(struct drm_device *, void *, struct drm_file *);
int drm_legacy_agp_bind_ioctl(struct drm_device *, void *, struct drm_file *);
#endif
