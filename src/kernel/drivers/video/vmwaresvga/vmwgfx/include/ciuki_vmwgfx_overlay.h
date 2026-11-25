/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the vmwgfx family overlay on the shared layer's Linux
 * service header (src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h,
 * fx-gpuplat; docs/design/gpu-platform-complete.md sections 4, 5 and 12).
 *
 * Every unit of the module (the unmodified Linux v6.1.100 vmwgfx units,
 * drm_gem_ttm_helper.c and the family glue) is compiled with this header
 * forced first (build.py: -include). It includes the layer's header and
 * adds only what the layer does not provide (yet) and the vmwgfx module
 * needs: the PCI function vocabulary of the SVGA II device (the owner's
 * view: BARs, line, driver registration, power-management refusals), the
 * I/O-port BAR (inl/outl through the owner, vmw_port_io), linux/hashtable.h,
 * mm/dmapool.c, the scatter-gather page iterators (compiled; the
 * coherent-page mode the port selects never builds a table), the
 * wait-queue entries of vmw_fallback_wait, fence file descriptors
 * (refused: no sync_file crosses a CiukiOS process boundary) and a few
 * Linux helpers. Semantics are upstream's unless a comment says otherwise;
 * every difference is listed in third_party/linux-vmwgfx-6.1.100/PATCHES.md
 * ("linuxdrm module overlay"). The implementations are glue.c.
 *
 * Nothing here re-implements a layer service: memory, pages and DMA,
 * TTM, the DRM core, GEM, fences, interrupts, waits, time, user copies,
 * the entry frames and the quarantine are the layer's. When fx-gpuplat
 * adds one of the services below to the layer (dma_pool is planned there,
 * round 5), its definition here goes. */
#ifndef CIUKI_VMWGFX_OVERLAY_H
#define CIUKI_VMWGFX_OVERLAY_H
#include <ciuki_linuxdrm.h>
#include <linux/list.h>

/* Kbuild's -DKBUILD_MODNAME for the objects of vmwgfx.ko. */
#ifndef KBUILD_MODNAME
#define KBUILD_MODNAME "vmwgfx"
#endif

/* ---- module parameters --------------------------------------------------
 * The layer's module_param_named records nothing. vmwgfx_drv.c's
 * parameters (force_coherent, restrict_iommu, restrict_dma_mask,
 * assume_16bpp) get an accessor ciuki_vmw_param_<name>() so the probe glue
 * can set force_coherent as the kernel command line `vmwgfx.force_coherent=1`
 * would (decision S11.1: TTM pages from the coherent DMA service). */
#undef module_param_named
#define module_param_named(name, value, type, perm) \
    int *ciuki_vmw_param_##name(void); int *ciuki_vmw_param_##name(void) { return (int *)&(value); }
/* linux/device/driver.h module_driver (drm_module_pci_driver uses it). */
#define module_driver(__driver, __register, __unregister, ...) \
    static int __init __driver##_init(void) { return __register(&(__driver), ##__VA_ARGS__); } \
    module_init(__driver##_init); \
    static void __exit __driver##_exit(void) { __unregister(&(__driver), ##__VA_ARGS__); } \
    module_exit(__driver##_exit);

/* ---- small Linux helpers the layer has no use for ------------------------ */
#define __KERNEL_DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))   /* uapi/linux/const.h */
#define PFN_ALIGN(x) (((unsigned long)(x) + (PAGE_SIZE - 1)) & PAGE_MASK)   /* linux/pfn.h */
static inline int get_count_order(unsigned int count)   /* linux/bitops.h */
{
    if (count == 0) return -1;
    return fls(--count);
}
static inline long atomic_long_inc_not_zero(atomic_long_t *v)
{
    long c = __atomic_load_n(&v->counter, __ATOMIC_SEQ_CST);
    while (c && !__atomic_compare_exchange_n(&v->counter, &c, c + 1, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {}
    return c != 0;
}
static inline void ktime_get_ts64(struct timespec64 *ts)   /* timekeeping.h */
{
    u64 ns = ktime_get_ns();
    ts->tv_sec = (time64_t)(ns / NSEC_PER_SEC);
    ts->tv_nsec = (long)(ns % NSEC_PER_SEC);
}
/* linux/string.h memdup_array_user (backported into 6.1.y with its users). */
static inline void *memdup_array_user(const void __user *src, size_t n, size_t size)
{
    size_t bytes;
    if (__builtin_mul_overflow(n, size, &bytes)) return ERR_PTR(-EOVERFLOW);
    return memdup_user(src, bytes);
}
/* include/generated/uapi/linux/version.h of the release. */
#define LINUX_VERSION_MAJOR 6
#define LINUX_VERSION_PATCHLEVEL 1
#define LINUX_VERSION_SUBLEVEL 100
#define KERNEL_VERSION(a, b, c) (((a) << 16) + ((b) << 8) + ((c) > 255 ? 255 : (c)))
#define LINUX_VERSION_CODE KERNEL_VERSION(6, 1, 100)
/* kernel/power/main.c: no suspend/hibernation notifications until the
 * power lane (fx-gpuplat section 3); the PM callbacks stay compiled. */
#define register_pm_notifier(nb) ((void)(nb), 0)
#define unregister_pm_notifier(nb) ((void)(nb), 0)
/* dma-mapping.h: the device has no dma_parms, so Linux answers -EIO and
 * keeps the 64 KiB default; vmwgfx ignores the result. */
#define dma_set_max_seg_size(d, size) ((void)(d), (void)(size), -EIO)
/* include/linux/cc_platform.h: no memory encryption on the baseline. */
enum cc_attr { CC_ATTR_MEM_ENCRYPT, CC_ATTR_HOST_MEM_ENCRYPT, CC_ATTR_GUEST_MEM_ENCRYPT };
#define cc_platform_has(attr) ((void)(attr), false)

/* ---- linux/hash.h, linux/hashtable.h (v6.1.100 semantics) ---------------- */
#define GOLDEN_RATIO_32 0x61C88647
#define GOLDEN_RATIO_64 0x61C8864680B583EBull
static inline u32 hash_32(u32 val, unsigned int bits) { return (val * GOLDEN_RATIO_32) >> (32 - bits); }
static inline u32 hash_64(u64 val, unsigned int bits) { return (u32)((val * GOLDEN_RATIO_64) >> (64 - bits)); }
#if BITS_PER_LONG == 32
#define hash_long(val, bits) hash_32((u32)(val), bits)
#else
#define hash_long(val, bits) hash_64((u64)(val), bits)
#endif
#define DEFINE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)] = { [0 ... ((1 << (bits)) - 1)] = HLIST_HEAD_INIT }
#define DECLARE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)]
#define HASH_SIZE(name) (ARRAY_SIZE(name))
#define HASH_BITS(name) ilog2(HASH_SIZE(name))
#define hash_min(val, bits) (sizeof(val) <= 4 ? hash_32((u32)(val), bits) : hash_long(val, bits))
static inline void __hash_init(struct hlist_head *ht, unsigned int sz) { for (unsigned int i = 0; i < sz; i++) INIT_HLIST_HEAD(&ht[i]); }
#define hash_init(hashtable) __hash_init(hashtable, HASH_SIZE(hashtable))
#define hash_add(hashtable, node, key) hlist_add_head(node, &hashtable[hash_min(key, HASH_BITS(hashtable))])
/* RCU variants (linux/rculist.h is not in the layer): the layer runs one
 * operation at a time and defers RCU callbacks to its grace points, so a
 * reader never runs concurrently with a writer and the plain list
 * operations are the RCU ones' effect. */
#define hash_add_rcu(hashtable, node, key) hash_add(hashtable, node, key)
static inline bool hash_hashed(struct hlist_node *node) { return !hlist_unhashed(node); }
#define hash_del(node) hlist_del_init(node)
#define hash_del_rcu(node) hlist_del_init(node)
#define hash_for_each_possible(name, obj, member, key) \
    hlist_for_each_entry(obj, &name[hash_min(key, HASH_BITS(name))], member)
#define hash_for_each_possible_rcu(name, obj, member, key, ...) hash_for_each_possible(name, obj, member, key)
#define hash_for_each_possible_safe(name, obj, tmp, member, key) \
    hlist_for_each_entry_safe(obj, tmp, &name[hash_min(key, HASH_BITS(name))], member)
#define hash_for_each(name, bkt, obj, member) \
    for ((bkt) = 0, obj = NULL; obj == NULL && (bkt) < HASH_SIZE(name); (bkt)++) hlist_for_each_entry(obj, &name[bkt], member)
#define hash_for_each_safe(name, bkt, tmp, obj, member) \
    for ((bkt) = 0, obj = NULL; obj == NULL && (bkt) < HASH_SIZE(name); (bkt)++) \
        hlist_for_each_entry_safe(obj, tmp, &name[bkt], member)
static inline bool __hash_empty(struct hlist_head *ht, unsigned int sz)
{ for (unsigned int i = 0; i < sz; i++) if (!hlist_empty(&ht[i])) return false; return true; }
#define hash_empty(hashtable) __hash_empty(hashtable, HASH_SIZE(hashtable))

/* ---- wait-queue entries (kernel/sched/wait.c), for vmw_fallback_wait ------
 * prepare_to_wait queues the entry and sets the task state; a wake_up of
 * the queue runs autoremove_wake_function, which sets the task running
 * (the layer's schedule_timeout then returns) and dequeues it. */
int ciuki_vmw_autoremove_wake_function(struct wait_queue_entry *, unsigned mode, int sync, void *key);
#define autoremove_wake_function ciuki_vmw_autoremove_wake_function
#define DEFINE_WAIT_FUNC(name, function) \
    struct wait_queue_entry name = { .private = current, .func = function, .entry = LIST_HEAD_INIT((name).entry) }
#define DEFINE_WAIT(name) DEFINE_WAIT_FUNC(name, autoremove_wake_function)
void ciuki_vmw_prepare_to_wait(struct wait_queue_head *, struct wait_queue_entry *, int state);
void ciuki_vmw_finish_wait(struct wait_queue_head *, struct wait_queue_entry *);
#define prepare_to_wait(wq, e, s) ciuki_vmw_prepare_to_wait((wq), (e), (s))
#define finish_wait(wq, e) ciuki_vmw_finish_wait((wq), (e))

/* ---- the SVGA II I/O-port BAR (vmw_read/vmw_write, vmwgfx_drv.h) ----------
 * Through the owner's port accessors (vmw_port_io). SVGA_REG_BUSY spins
 * (vmw_device_fini, vmwgfx_drv.c:466-467, unbounded upstream) take one
 * layer wait step per read; BUSY still set after the layer's untimed-wait
 * bound (LINUXDRM_UNBOUNDED_WAIT_MS) is a hung device (ldrm_hang:
 * quarantine and unwind, as every unbounded wait of the layer). */
u32 ciuki_vmw_inl(unsigned long port);
void ciuki_vmw_outl(u32 value, unsigned long port);
#define inl(port) ciuki_vmw_inl(port)
#define outl(value, port) ciuki_vmw_outl((value), (port))

/* ---- mm/dmapool.c (v6.1.100 semantics, glue.c) over the layer's coherent
 * DMA (dma_alloc_coherent): the command-buffer headers of vmwgfx_cmdbuf.c. */
struct dma_pool;
struct dma_pool *ciuki_vmw_dma_pool_create(const char *, struct device *, size_t, size_t, size_t);
void ciuki_vmw_dma_pool_destroy(struct dma_pool *);
void *ciuki_vmw_dma_pool_alloc(struct dma_pool *, gfp_t, dma_addr_t *);
void ciuki_vmw_dma_pool_free(struct dma_pool *, void *, dma_addr_t);
#define dma_pool_create(n, d, s, a, b) ciuki_vmw_dma_pool_create((n), (d), (s), (a), (b))
#define dma_pool_destroy(p) ciuki_vmw_dma_pool_destroy(p)
#define dma_pool_alloc(p, f, h) ciuki_vmw_dma_pool_alloc((p), (f), (h))
#define dma_pool_zalloc(p, f, h) ciuki_vmw_dma_pool_alloc((p), (f) | __GFP_ZERO, (h))
#define dma_pool_free(p, v, h) ciuki_vmw_dma_pool_free((p), (v), (h))
/* dma_get_max_seg_size: no dma_parms, Linux's default (dma-mapping.h). */
#define dma_get_max_seg_size(d) ((void)(d), (unsigned int)SZ_64K)

/* ---- scatterlist page iterators (lib/scatterlist.c) -----------------------
 * The struct layouts and iterators are upstream's; building a table from
 * pages (vmw_dma_map_bind/populate) is refused with a record: the port
 * selects vmw_dma_alloc_coherent (force_coherent), which uses the TTM
 * pages' own DMA addresses and never builds a table. */
struct sg_page_iter { struct scatterlist *sg; unsigned int sg_pgoffset, __nents; int __pg_advance; };
struct sg_dma_page_iter { struct sg_page_iter base; };
int ciuki_vmw_sg_refused(void);
#define sg_alloc_table_from_pages_segment(t, p, n, o, s, m, g) ((void)(t), ciuki_vmw_sg_refused())
#define sg_free_table(t) do { (void)(t); } while (0)
static inline void __sg_page_iter_start(struct sg_page_iter *piter, struct scatterlist *sglist,
                                        unsigned int nents, unsigned long pgoffset)
{
    piter->__pg_advance = 0;
    piter->__nents = nents;
    piter->sg = sglist;
    piter->sg_pgoffset = (unsigned int)pgoffset;
}
static inline int ciuki_sg_dma_page_count(struct scatterlist *sg)
{ return (int)(PAGE_ALIGN(sg->offset + sg->dma_length) >> PAGE_SHIFT); }
static inline bool __sg_page_iter_dma_next(struct sg_dma_page_iter *dma_iter)
{
    struct sg_page_iter *piter = &dma_iter->base;
    if (!piter->__nents || !piter->sg) return false;
    piter->sg_pgoffset += (unsigned int)piter->__pg_advance;
    piter->__pg_advance = 1;
    while (piter->sg_pgoffset >= (unsigned int)ciuki_sg_dma_page_count(piter->sg)) {
        piter->sg_pgoffset -= (unsigned int)ciuki_sg_dma_page_count(piter->sg);
        piter->sg = sg_next(piter->sg);
        if (!--piter->__nents || !piter->sg) return false;
    }
    return true;
}
static inline dma_addr_t sg_page_iter_dma_address(struct sg_dma_page_iter *dma_iter)
{ return dma_iter->base.sg->dma_address + ((dma_addr_t)dma_iter->base.sg_pgoffset << PAGE_SHIFT); }

/* ---- fence file descriptors (sync_file, fd table): refused -----------------
 * DRM_VMW_EXECBUF_FLAG_EXPORT_FENCE_FD and the import of a fence fd cross a
 * process boundary CiukiOS clients do not have: get_unused_fd_flags answers
 * -EMFILE before anything is created (execbuf fails before submitting),
 * sync_file_get_fence finds no file. */
struct sync_file { struct file *file; char user_name[32]; struct dma_fence *fence; };
#define get_unused_fd_flags(fl) ((void)(fl), -EMFILE)
#define put_unused_fd(fd) do { (void)(fd); } while (0)
#define fd_install(fd, f) do { (void)(fd); (void)(f); } while (0)
#define sync_file_create(fence) ((void)(fence), (struct sync_file *)NULL)
#define sync_file_get_fence(fd) ((void)(fd), (struct dma_fence *)NULL)

/* ---- the PCI function (the owner's view; the module never scans PCI) ------
 * Registration is CiukiOS's (fx-gpuplat section 3): pci_register_driver
 * records the module's pci_driver for the probe glue (device.c), which
 * calls its probe once with the owner's pci_dev and the matching id_table
 * entry, as drivers/pci/pci-driver.c pci_device_probe would. Regions are
 * the owner's (claimed before the bind); bus mastering is the owner's
 * (vmw_port_io.bus_master; the device reads command buffers, GMR and MOB
 * pages from guest memory, decision S11.1). One legacy INTx vector, the
 * owner's line (the SVGA II function has no MSI capability; Linux falls
 * back to INTx the same way); line 0 is the layer's polled mode (N9). */
#define PCI_ANY_ID (~0U)
#define PCI_VENDOR_ID_VMWARE 0x15ad          /* include/linux/pci_ids.h */
struct resource { resource_size_t start, end; unsigned long flags; };
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class_, class_mask; unsigned long driver_data; };
#define PCI_DEVICE(vend, dev) .vendor = (vend), .device = (dev), .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
typedef struct pm_message { int event; } pm_message_t;
struct dev_pm_ops {
    int (*prepare)(struct device *); void (*complete)(struct device *);
    int (*suspend)(struct device *); int (*resume)(struct device *);
    int (*freeze)(struct device *); int (*thaw)(struct device *);
    int (*poweroff)(struct device *); int (*restore)(struct device *);
};
struct device_driver { const char *name; const struct dev_pm_ops *pm; };
struct pci_dev {
    struct device dev;
    unsigned short vendor, device, subsystem_vendor, subsystem_device;
    unsigned int irq;
    u8 revision;
    struct resource resource[6];
    bool is_busmaster;
};
#define to_pci_dev(d) container_of((d), struct pci_dev, dev)
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    struct device_driver driver;
};
int ciuki_vmw_pci_register_driver(struct pci_driver *);
void ciuki_vmw_pci_unregister_driver(struct pci_driver *);
#define pci_register_driver(d) ciuki_vmw_pci_register_driver(d)
#define pci_unregister_driver(d) ciuki_vmw_pci_unregister_driver(d)
#define pci_resource_start(d, b) ((d)->resource[(b)].start)
#define pci_resource_len(d, b) ((d)->resource[(b)].end ? (d)->resource[(b)].end - (d)->resource[(b)].start + 1 : 0)
#define pci_request_regions(d, n) ((void)(d), 0)
#define pci_release_regions(d) do { (void)(d); } while (0)
void ciuki_vmw_pci_set_master(struct pci_dev *);
#define pci_set_master(d) ciuki_vmw_pci_set_master(d)
#define pcim_enable_device(d) ((void)(d), 0)
#define pci_set_drvdata(d, p) dev_set_drvdata(&(d)->dev, (p))
#define pci_get_drvdata(d) dev_get_drvdata(&(d)->dev)
#define PCI_IRQ_LEGACY (1 << 0)
#define PCI_IRQ_MSI (1 << 1)
#define PCI_IRQ_MSIX (1 << 2)
#define PCI_IRQ_ALL_TYPES (PCI_IRQ_LEGACY | PCI_IRQ_MSI | PCI_IRQ_MSIX)
int ciuki_vmw_pci_alloc_irq_vectors(struct pci_dev *, unsigned int, unsigned int, unsigned int);
#define pci_alloc_irq_vectors(d, mn, mx, f) ciuki_vmw_pci_alloc_irq_vectors((d), (mn), (mx), (f))
#define pci_free_irq_vectors(d) do { (void)(d); } while (0)
#define pci_irq_vector(d, n) ((n) == 0 ? (int)(d)->irq : -EINVAL)
/* Power management arrives with the power lane (fx-gpuplat section 3):
 * the PM entry points are compiled, never called; the PCI PM services
 * refuse. */
#define PCI_D0 0
#define PCI_D3hot 3
#define pci_save_state(d) ((void)(d), -ENOSYS)
#define pci_restore_state(d) do { (void)(d); } while (0)
#define pci_disable_device(d) do { (void)(d); } while (0)
#define pci_enable_device(d) ((void)(d), -ENOSYS)
#define pci_set_power_state(d, s) ((void)(d), -ENOSYS)
#define PM_HIBERNATION_PREPARE 0x0001
#define PM_POST_HIBERNATION 0x0002
#define PM_SUSPEND_PREPARE 0x0003
#define PM_POST_SUSPEND 0x0004
#define PM_RESTORE_PREPARE 0x0005
#define PM_POST_RESTORE 0x0006
#define pm_runtime_get_sync(d) ((void)(d), 0)
#define pm_runtime_put(d) ((void)(d), 0)
/* devm_memremap of the FIFO BAR (vmw_setup_pci_resources): the layer's
 * memremap, which maps only inside the owner's BARs; devm_ioremap (the
 * SVGA3 MMIO BAR, refused by the preflight) maps nothing. Neither mapping
 * is released at remove: the owner's mappings outlive the module. */
#define devm_memremap(dev, a, n, f) ({ void *_m = memremap((a), (n), (f)); _m ? _m : ERR_PTR(-ENXIO); })
#define devm_ioremap(dev, a, n) ((void)(dev), (void __iomem *)NULL)
/* drivers/gpu/drm/drm_nomodeset.c: no `nomodeset` on CiukiOS. */
bool drm_firmware_drivers_only(void);
#endif
