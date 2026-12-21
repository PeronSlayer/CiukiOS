/* SPDX-License-Identifier: MIT
 * fx-intelops round 3 item 3: the Linux v6.1.100 kernel and legacy DRM-core
 * services the whole drivers/gpu/drm/i810 module (i810_dma.c, i810_drv.c)
 * calls (docs/design/i810-drm-complete.md section 2). The angle includes of
 * the upstream files (<linux/delay.h>, <drm/drm_legacy.h>, ...) resolve to
 * one-line headers in this directory that include this file. Declarations
 * follow the 6.1.100 headers they replace (include/linux/{types,list,
 * jiffies,mm,mman,pci,err,dma-mapping}.h, include/drm/{drm_device,drm_drv,
 * drm_file,drm_ioctl,drm_legacy,drm_print}.h, drivers/gpu/drm/drm_legacy.h,
 * include/uapi/drm/drm.h); implementations live in ../services.c over the
 * owner platform of ../ci810_drm.h. Differences from Linux are stated next
 * to each item. Freestanding: only compiler headers. */
#ifndef CIUKI_I810_LINUX_H
#define CIUKI_I810_LINUX_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ---- linux/types.h, compiler.h, err.h --------------------------------- */
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef uint32_t __u32; typedef uint64_t __u64; typedef int32_t __s32;
typedef uint32_t dma_addr_t;          /* i686, no IOMMU: bus = physical */
typedef unsigned int __poll_t;
typedef struct { int counter; } atomic_t;
typedef unsigned int gfp_t;
#define __iomem
#ifndef __user
#define __user
#endif
#define __init
#define __exit
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) unlikely((unsigned long)(void *)(x) >= (unsigned long)-MAX_ERRNO)
static inline bool IS_ERR(const void *p) { return IS_ERR_VALUE((unsigned long)p); }
static inline long PTR_ERR(const void *p) { return (long)p; }

/* ---- errno ------------------------------------------------------------ */
#define EPERM 1
#define EINTR 4
#define EIO 5
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define ENODEV 19
#define EINVAL 22
#define ENOSPC 28
#define EOPNOTSUPP 95

/* ---- string, atomics ---------------------------------------------------- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
/* arch/x86 cmpxchg: a locked compare-exchange returning the old value. */
#define cmpxchg(ptr, old, new) __sync_val_compare_and_swap((ptr), (old), (new))
#define atomic_read(a) __atomic_load_n(&(a)->counter, __ATOMIC_SEQ_CST)
#define atomic_set(a, v) __atomic_store_n(&(a)->counter, (v), __ATOMIC_SEQ_CST)
#define atomic_inc(a) ((void)__atomic_add_fetch(&(a)->counter, 1, __ATOMIC_SEQ_CST))
#define atomic_dec(a) ((void)__atomic_sub_fetch(&(a)->counter, 1, __ATOMIC_SEQ_CST))

/* ---- linux/list.h ------------------------------------------------------- */
struct list_head { struct list_head *next, *prev; };
static inline void INIT_LIST_HEAD(struct list_head *h) { h->next = h; h->prev = h; }
static inline void ciuki_list_insert(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; prev->next = n; }
static inline void list_add(struct list_head *n, struct list_head *h) { ciuki_list_insert(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { ciuki_list_insert(n, h->prev, h); }
static inline void list_del(struct list_head *e)
{ e->next->prev = e->prev; e->prev->next = e->next; e->next = e->prev = e; }
static inline int list_empty(const struct list_head *h) { return h->next == h; }
#define list_entry(p, type, member) container_of(p, type, member)
#define list_first_entry(h, type, member) list_entry((h)->next, type, member)
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member); &pos->member != (head); \
         pos = list_next_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member), n = list_next_entry(pos, member); \
         &pos->member != (head); pos = n, n = list_next_entry(n, member))

/* ---- time: jiffies, delay ------------------------------------------------ */
/* CONFIG_HZ: the 6.1 x86 default (250); i810_wait_ring's lockup bound is
 * HZ * 3 jiffies (3 s without head progress), as upstream. jiffies is the
 * owner's monotonic clock in ticks; udelay busy-waits through the owner. */
#define HZ 250
unsigned long ciuki_i810_jiffies(void);
#define jiffies ciuki_i810_jiffies()
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
void udelay(unsigned long);

/* ---- wait queues, scheduling, locks ---------------------------------------- */
/* UP kernel, but the platform delay can yield. Module entry scopes save
 * and restore the current device; busy excludes same-device DMA entry
 * while quiescence waits. Contended DRM locks sleep through the owner.
 * struct_mutex and the lock spinlock record upstream nesting only. */
typedef struct { int waiters; unsigned int wakeups; } wait_queue_head_t;
#define init_waitqueue_head(q) ((void)((q)->waiters = 0, (q)->wakeups = 0))
#define wake_up_interruptible(q) ((void)((q)->wakeups++))
typedef struct { int depth; } spinlock_t;
#define spin_lock_init(l) ((void)((l)->depth = 0))
#define spin_lock(l) ((void)((l)->depth++))
#define spin_unlock(l) ((void)((l)->depth--))
#define spin_lock_bh(l) spin_lock(l)
#define spin_unlock_bh(l) spin_unlock(l)
struct mutex { int depth; };
#define mutex_lock(m) ((void)((m)->depth++))
#define mutex_unlock(m) ((void)((m)->depth--))
#define current ((void *)0)
#define task_pid_nr(t) ((void)(t), 0)
/* linux/cpumask.h: CiukiOS schedules the display owner on one CPU. */
#define num_possible_cpus() 1u

/* ---- memory ---------------------------------------------------------------- */
#define GFP_KERNEL 0u
#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL << PAGE_SHIFT)
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PAGE_ALIGN(x) (((x) + PAGE_SIZE - 1) & PAGE_MASK)
void *ciuki_i810_alloc(size_t);     /* zeroed */
void ciuki_i810_free(void *);
void *ciuki_i810_realloc(void *, size_t old_bytes, size_t new_bytes);
#define kmalloc(n, f) ciuki_i810_alloc(n)
#define kzalloc(n, f) ciuki_i810_alloc(n)
#define kfree(p) ciuki_i810_free(p)
static inline size_t array_size(size_t a, size_t b)
{ return b && a > SIZE_MAX / b ? SIZE_MAX : a * b; }
#define kcalloc(n, s, f) ciuki_i810_alloc(array_size((n), (s)))
/* include/linux/log2.h order_base_2: ceil(log2(n)), 0 for n <= 1. */
static inline int order_base_2(unsigned long n)
{ int o = 0; while (o < 31 && (1ul << o) < n) o++; return o; }

/* ---- dma-mapping.h: one coherent page per call (the status page). --------- */
struct device { int ciuki_unused; };
void *dma_alloc_coherent(struct device *, size_t, dma_addr_t *, gfp_t);
void dma_free_coherent(struct device *, size_t, void *, dma_addr_t);

/* ---- linux/mm.h, mman.h, fs.h: the buffer mapping of i810_map_buffer ------- */
/* vm_mmap runs the file's f_op->mmap (i810_mmap_buffers) on a vma whose
 * pages are a kernel staging view owned by ../services.c; the
 * io_remap_pfn_range of that mmap records the device range the view stands
 * for instead of mapping device pages into the caller (D5: no client
 * mapping of memory the GPU executes; docs/design/i810-drm-complete.md 4). */
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define MAP_SHARED 0x01
#define VM_READ 0x00000001ul
#define VM_WRITE 0x00000002ul
#define VM_SHARED 0x00000008ul
#define VM_DONTCOPY 0x00020000ul
typedef struct { unsigned long pgprot; } pgprot_t;
struct file;
struct inode;
struct vm_area_struct {
    unsigned long vm_start, vm_end, vm_pgoff, vm_flags;
    pgprot_t vm_page_prot;
    struct file *vm_file;
};
unsigned long vm_mmap(struct file *, unsigned long, unsigned long, unsigned long, unsigned long, unsigned long);
int vm_munmap(unsigned long, size_t);
int io_remap_pfn_range(struct vm_area_struct *, unsigned long, unsigned long, unsigned long, pgprot_t);
struct poll_table_struct;
struct file_operations {
    void *owner;
    int (*open)(struct inode *, struct file *);
    int (*release)(struct inode *, struct file *);
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    int (*mmap)(struct file *, struct vm_area_struct *);
    __poll_t (*poll)(struct file *, struct poll_table_struct *);
    long (*compat_ioctl)(struct file *, unsigned int, unsigned long);
    long long (*llseek)(struct file *, long long, int);
};
struct file { const struct file_operations *f_op; void *private_data; };

/* ---- PCI, x86 ------------------------------------------------------------------ */
#define PCI_ANY_ID (~0u)
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class, class_mask; unsigned long driver_data; };
struct pci_dev { struct device dev; u16 vendor, device; };
#define to_pci_dev(d) container_of(d, struct pci_dev, dev)
void pci_set_master(struct pci_dev *);
struct pci_driver { const char *name; const struct pci_device_id *id_table; };
/* arch/x86/mm/pat/memtype.c: 0 (no MTRR added) whenever PAT is in use; the
 * owner sets the aperture's caching through its own mapping. */
static inline int arch_phys_wc_add(unsigned long base, unsigned long size) { (void)base; (void)size; return 0; }

/* ---- module.h (registration: drm_legacy_pci_init in ../services.c) ------------- */
#define THIS_MODULE ((void *)0)
#define module_init(fn) int (*const ciuki_i810_module_init)(void) = fn
#define module_exit(fn) void (*const ciuki_i810_module_exit)(void) = fn
#define MODULE_AUTHOR(s)
#define MODULE_DESCRIPTION(s)
#define MODULE_LICENSE(s)

/* ---- drm_print.h, printk --------------------------------------------------------- */
/* DRM_ERROR/DRM_INFO/printk lines reach the owner's log with Linux's
 * "[drm:function] *ERROR*" prefix, at most a bounded number per device (a
 * hostile stream of dropped state cannot flood the log); DRM_DEBUG is
 * compiled out as in a non-debug build. */
void ciuki_i810_log(int error, const char *function, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define DRM_ERROR(...) ciuki_i810_log(1, __func__, __VA_ARGS__)
#define DRM_INFO(...) ciuki_i810_log(0, __func__, __VA_ARGS__)
#define DRM_DEBUG(...) ((void)0)
#define printk(...) ciuki_i810_log(0, __func__, __VA_ARGS__)
#define pr_err(...) ciuki_i810_log(1, __func__, __VA_ARGS__)

/* ---- uapi/drm/drm.h subset ------------------------------------------------------ */
typedef unsigned int drm_handle_t;
typedef unsigned int drm_context_t;
#define _IOC_NRBITS 8
#define _IOC_TYPEBITS 8
#define _IOC_SIZEBITS 14
#define _IOC_NRSHIFT 0
#define _IOC_TYPESHIFT 8
#define _IOC_SIZESHIFT 16
#define _IOC_DIRSHIFT 30
#define _IOC_NONE 0u
#define _IOC_WRITE 1u
#define _IOC_READ 2u
#define _IOC(dir, type, nr, size) (((dir) << _IOC_DIRSHIFT) | ((type) << _IOC_TYPESHIFT) | \
                                   ((nr) << _IOC_NRSHIFT) | ((size) << _IOC_SIZESHIFT))
#define _IOC_NR(n) (((n) >> _IOC_NRSHIFT) & 0xffu)
#define _IOC_DIR(n) (((n) >> _IOC_DIRSHIFT) & 3u)
#define _IOC_SIZE(n) (((n) >> _IOC_SIZESHIFT) & 0x3fffu)
#define DRM_IOCTL_BASE 'd'
#define DRM_IO(nr) _IOC(_IOC_NONE, DRM_IOCTL_BASE, (nr), 0u)
#define DRM_IOR(nr, type) _IOC(_IOC_READ, DRM_IOCTL_BASE, (nr), (unsigned)sizeof(type))
#define DRM_IOW(nr, type) _IOC(_IOC_WRITE, DRM_IOCTL_BASE, (nr), (unsigned)sizeof(type))
#define DRM_IOWR(nr, type) _IOC(_IOC_READ | _IOC_WRITE, DRM_IOCTL_BASE, (nr), (unsigned)sizeof(type))
#define DRM_COMMAND_BASE 0x40
#define DRM_IOCTL_NR(n) _IOC_NR(n)
struct drm_clip_rect { unsigned short x1, y1, x2, y2; };
struct drm_hw_lock { volatile unsigned int lock; char padding[60]; };
#define _DRM_LOCK_HELD 0x80000000U
#define _DRM_LOCK_CONT 0x40000000U
#define _DRM_LOCK_IS_HELD(lock) ((lock) & _DRM_LOCK_HELD)
#define _DRM_LOCK_IS_CONT(lock) ((lock) & _DRM_LOCK_CONT)
#define _DRM_LOCKING_CONTEXT(lock) ((lock) & ~(_DRM_LOCK_HELD | _DRM_LOCK_CONT))
#define DRM_KERNEL_CONTEXT 0
enum drm_lock_flags { _DRM_LOCK_READY = 0x01, _DRM_LOCK_QUIESCENT = 0x02, _DRM_LOCK_FLUSH = 0x04,
                      _DRM_LOCK_FLUSH_ALL = 0x08, _DRM_HALT_ALL_QUEUES = 0x10, _DRM_HALT_CUR_QUEUES = 0x20 };
struct drm_lock { int context; enum drm_lock_flags flags; };
enum drm_map_type { _DRM_FRAME_BUFFER = 0, _DRM_REGISTERS = 1, _DRM_SHM = 2, _DRM_AGP = 3,
                    _DRM_SCATTER_GATHER = 4, _DRM_CONSISTENT = 5 };
enum drm_map_flags { _DRM_RESTRICTED = 0x01, _DRM_READ_ONLY = 0x02, _DRM_LOCKED = 0x04, _DRM_KERNEL = 0x08,
                     _DRM_WRITE_COMBINING = 0x10, _DRM_CONTAINS_LOCK = 0x20, _DRM_REMOVABLE = 0x40,
                     _DRM_DRIVER = 0x80 };
struct drm_buf_desc {
    int count, size, low_mark, high_mark;
    enum { _DRM_PAGE_ALIGN = 0x01, _DRM_AGP_BUFFER = 0x02, _DRM_SG_BUFFER = 0x04, _DRM_FB_BUFFER = 0x08,
           _DRM_PCI_BUFFER_RO = 0x10 } flags;
    unsigned long agp_start;
};
/* fx-intelops round 4 item 3: the uapi/drm/drm.h (Linux v6.1.100) records of
 * the core ioctls the glue's ci810_core_ioctl serves (lines 139-600, 772-843),
 * member for member; the server passes libdrm's records of the same layout
 * (ciuki_i810_core_record_bytes checks each size against the table). */
#define DRM_IF_MAJOR 1                       /* drm_internal.h */
#define DRM_IF_MINOR 4
#define DRM_IF_VERSION(maj, min) ((maj) << 16 | (min))
#define DRM_RESERVED_CONTEXTS 1              /* drm_legacy.h */
typedef unsigned int drm_drawable_t;
typedef unsigned int drm_magic_t;
struct drm_version {
    int version_major, version_minor, version_patchlevel;
    size_t name_len; char *name;
    size_t date_len; char *date;
    size_t desc_len; char *desc;
};
struct drm_unique { size_t unique_len; char *unique; };
struct drm_block { int unused; };
struct drm_control {
    enum { DRM_ADD_COMMAND, DRM_RM_COMMAND, DRM_INST_HANDLER, DRM_UNINST_HANDLER } func;
    int irq;
};
struct drm_ctx_priv_map { unsigned int ctx_id; void *handle; };
struct drm_map {
    unsigned long offset, size;
    enum drm_map_type type;
    enum drm_map_flags flags;
    void *handle;
    int mtrr;
};
struct drm_client { int idx, auth; unsigned long pid, uid, magic, iocs; };
enum drm_stat_type { _DRM_STAT_LOCK, _DRM_STAT_OPENS, _DRM_STAT_CLOSES, _DRM_STAT_IOCTLS, _DRM_STAT_LOCKS,
                     _DRM_STAT_UNLOCKS, _DRM_STAT_VALUE, _DRM_STAT_BYTE, _DRM_STAT_COUNT, _DRM_STAT_IRQ,
                     _DRM_STAT_PRIMARY, _DRM_STAT_SECONDARY, _DRM_STAT_DMA, _DRM_STAT_SPECIAL,
                     _DRM_STAT_MISSED };
struct drm_stats { unsigned long count; struct { unsigned long value; enum drm_stat_type type; } data[15]; };
struct drm_buf_info { int count; struct drm_buf_desc *list; };
struct drm_buf_free { int count; int *list; };
struct drm_buf_pub { int idx, total, used; void *address; };
struct drm_buf_map { int count; void *virtual; struct drm_buf_pub *list; };
struct drm_dma {
    int context, send_count; int *send_indices, *send_sizes; int flags;
    int request_count, request_size; int *request_indices, *request_sizes; int granted_count;
};
enum drm_ctx_flags { _DRM_CONTEXT_PRESERVED = 0x01, _DRM_CONTEXT_2DONLY = 0x02 };
struct drm_ctx { drm_context_t handle; enum drm_ctx_flags flags; };
struct drm_ctx_res { int count; struct drm_ctx *contexts; };
struct drm_draw { drm_drawable_t handle; };
struct drm_update_draw { drm_drawable_t handle; unsigned int type, num; unsigned long long data; };
struct drm_auth { drm_magic_t magic; };
struct drm_irq_busid { int irq, busnum, devnum, funcnum; };
struct drm_modeset_ctl { __u32 crtc, cmd; };
struct drm_agp_mode { unsigned long mode; };
struct drm_agp_buffer { unsigned long size, handle, type, physical; };
struct drm_agp_binding { unsigned long handle, offset; };
struct drm_agp_info {
    int agp_version_major, agp_version_minor;
    unsigned long mode, aperture_base, aperture_size, memory_allowed, memory_used;
    unsigned short id_vendor, id_device;
};
struct drm_scatter_gather { unsigned long size, handle; };
struct drm_set_version { int drm_di_major, drm_di_minor, drm_dd_major, drm_dd_minor; };
struct drm_get_cap { __u64 capability, value; };
struct drm_set_client_cap { __u64 capability, value; };
#define DRM_CAP_PRIME 0x5
#define DRM_CAP_TIMESTAMP_MONOTONIC 0x6
#define DRM_CAP_SYNCOBJ 0x13
#define DRM_CAP_SYNCOBJ_TIMELINE 0x14

/* ---- drm_legacy.h: maps, lock, DMA buffers ------------------------------------- */
struct drm_local_map {
    dma_addr_t offset;
    unsigned long size;
    enum drm_map_type type;
    enum drm_map_flags flags;
    void *handle;
    int mtrr;
};
typedef struct drm_local_map drm_local_map_t;
struct drm_master;
struct drm_map_list { struct list_head head; struct drm_local_map *map; uint64_t user_token; struct drm_master *master; };
struct drm_file;
struct drm_lock_data {
    struct drm_hw_lock *hw_lock;
    struct drm_file *file_priv;
    wait_queue_head_t lock_queue;
    unsigned long lock_time;
    spinlock_t spinlock;
    uint32_t kernel_waiters, user_waiters;
    int idle_has_lock;
};
struct drm_master { struct drm_lock_data lock; };
/* include/drm/drm_legacy.h lines 194-203, unchanged. */
#define LOCK_TEST_WITH_RETURN(dev, _file_priv)                                            \
do {                                                                                      \
    if (!_DRM_LOCK_IS_HELD(_file_priv->master->lock.hw_lock->lock) ||                     \
        _file_priv->master->lock.file_priv != _file_priv) {                               \
        DRM_ERROR("%s called without lock held, held  %d owner %p %p\n",                  \
                  __func__, _DRM_LOCK_IS_HELD(_file_priv->master->lock.hw_lock->lock),    \
                  (void *)_file_priv->master->lock.file_priv, (void *)_file_priv);        \
        return -EINVAL;                                                                   \
    }                                                                                     \
} while (0)
#define DRM_MIN_ORDER 5
#define DRM_MAX_ORDER 22
enum drm_buf_list { DRM_LIST_NONE = 0, DRM_LIST_FREE = 1, DRM_LIST_WAIT = 2, DRM_LIST_PEND = 3,
                    DRM_LIST_PRIO = 4, DRM_LIST_RECLAIM = 5 };
struct drm_buf {
    int idx, total, order, used;
    unsigned long offset;
    void *address;
    unsigned long bus_address;
    struct drm_buf *next;
    volatile int waiting, pending;
    struct drm_file *file_priv;
    int context, while_locked;
    enum drm_buf_list list;
    int dev_priv_size;
    void *dev_private;
};
struct drm_buf_entry {
    int buf_size, buf_count;
    struct drm_buf *buflist;
    int seg_count, page_order;
    void **seglist;
    int low_mark, high_mark;    /* fx-intelops round 4: drm_legacy_markbufs/infobufs */
};
struct drm_device_dma {
    struct drm_buf_entry bufs[DRM_MAX_ORDER + 1];
    int buf_count;
    struct drm_buf **buflist;
    int seg_count, page_count;
    unsigned long *pagelist;
    unsigned long byte_count;
    enum { _DRM_DMA_USE_AGP = 0x01, _DRM_DMA_USE_SG = 0x02, _DRM_DMA_USE_FB = 0x04,
           _DRM_DMA_USE_PCI_RO = 0x08 } flags;
};
struct drm_device;
struct drm_local_map *drm_legacy_findmap(struct drm_device *, unsigned int);
void drm_legacy_ioremap(struct drm_local_map *, struct drm_device *);
void drm_legacy_ioremapfree(struct drm_local_map *, struct drm_device *);
void drm_legacy_idlelock_take(struct drm_lock_data *);
void drm_legacy_idlelock_release(struct drm_lock_data *);
int drm_legacy_irq_uninstall(struct drm_device *);

/* ---- drm_agpsupport.c: the AGP head of the device -------------------------------- */
/* key/owned (fx-intelops round 4): the owner bridge's agp_memory key of an
 * entry DRM_IOCTL_AGP_ALLOC made (struct agp_memory *memory in Linux);
 * owned 0 marks a zone the owner bound itself (ci810_agp_bind). */
struct drm_agp_mem { unsigned long handle; unsigned long bound; int pages; struct list_head head; uint32_t key; int owned; const void *native_file; };
struct ciuki_agp_kern_info { unsigned long aper_base; unsigned long aper_size; int cant_use_aperture; };
struct drm_agp_head {
    struct ciuki_agp_kern_info agp_info;
    struct list_head memory;
    unsigned long mode;
    int enabled, acquired;
    unsigned long base;
    int agp_mtrr, cant_use_aperture;
    unsigned long page_mask;
};
struct drm_agp_head *drm_legacy_agp_init(struct drm_device *);

/* ---- drm_device.h, drm_file.h, drm_drv.h, drm_ioctl.h ----------------------------- */
struct drm_driver;
struct ci810_device;
struct drm_device {
    void *dev_private;
    struct device *dev;
    struct drm_agp_head *agp;
    struct list_head maplist;
    struct drm_master *master;
    struct mutex struct_mutex;
    const struct drm_driver *driver;
    bool irq_enabled;
    struct drm_device_dma *dma;
    unsigned long agp_buffer_token;
    struct drm_local_map *agp_buffer_map;
    spinlock_t buf_lock;
    int buf_use;
    atomic_t buf_alloc;
    struct ci810_device *ciuki;     /* CiukiOS: the glue's device */
};
struct drm_minor { struct drm_device *dev; };
struct ci810_file;
struct drm_file {
    void *driver_priv;
    bool authenticated, is_master;
    struct drm_master *master;
    struct drm_minor *minor;
    struct file *filp;
    unsigned long lock_count;
    struct ci810_file *ciuki;       /* CiukiOS: the glue's file */
};
typedef int drm_ioctl_t(struct drm_device *, void *, struct drm_file *);
enum drm_ioctl_flags { DRM_AUTH = 0x1, DRM_MASTER = 0x2, DRM_ROOT_ONLY = 0x4, DRM_UNLOCKED = 0x10,
                       DRM_RENDER_ALLOW = 0x20 };
struct drm_ioctl_desc { unsigned int cmd; enum drm_ioctl_flags flags; drm_ioctl_t *func; const char *name; };
#define DRM_IOCTL_DEF_DRV(ioctl, _func, _flags)                              \
    [DRM_IOCTL_NR(DRM_IOCTL_##ioctl) - DRM_COMMAND_BASE] = {                 \
        .cmd = DRM_IOCTL_##ioctl, .flags = _flags, .func = _func, .name = #ioctl }
/* The char-device entry points of the fops tables: CiukiOS has no DRM
 * device node; the glue enters the module through ../ci810_drm.h. Each
 * refuses with -ENODEV if ever called (../services.c). */
int drm_open(struct inode *, struct file *);
int drm_release(struct inode *, struct file *);
long drm_ioctl(struct file *, unsigned int, unsigned long);
int drm_legacy_mmap(struct file *, struct vm_area_struct *);
__poll_t drm_poll(struct file *, struct poll_table_struct *);
long drm_compat_ioctl(struct file *, unsigned int, unsigned long);
long long noop_llseek(struct file *, long long, int);
enum drm_driver_feature { DRIVER_GEM = 1u << 0, DRIVER_MODESET = 1u << 1, DRIVER_USE_AGP = 1u << 25,
                          DRIVER_LEGACY = 1u << 26, DRIVER_PCI_DMA = 1u << 27, DRIVER_SG = 1u << 28,
                          DRIVER_HAVE_DMA = 1u << 29, DRIVER_HAVE_IRQ = 1u << 30 };
struct drm_driver {
    u32 driver_features;
    int dev_priv_size;
    int (*load)(struct drm_device *, unsigned long);
    void (*unload)(struct drm_device *);
    int (*firstopen)(struct drm_device *);
    void (*preclose)(struct drm_device *, struct drm_file *);
    void (*postclose)(struct drm_device *, struct drm_file *);
    void (*lastclose)(struct drm_device *);
    int (*dma_quiescent)(struct drm_device *);
    const struct drm_ioctl_desc *ioctls;
    int num_ioctls;
    const struct file_operations *fops;
    const char *name, *desc, *date;
    int major, minor, patchlevel;
};
static inline bool drm_core_check_feature(const struct drm_device *dev, u32 feature)
{ return (dev->driver->driver_features & feature) != 0; }
/* drm_pci.c registration: records the module's driver and PCI table; the
 * owner binds a device with ci810_create (../services.c). */
int drm_legacy_pci_init(const struct drm_driver *, struct pci_driver *);
void drm_legacy_pci_exit(const struct drm_driver *, struct pci_driver *);
#endif
