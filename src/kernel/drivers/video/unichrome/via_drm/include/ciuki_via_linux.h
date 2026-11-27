/* SPDX-License-Identifier: MIT
 * fx-viadrm: the Linux v6.1.100 kernel and DRM-core services that the whole
 * drivers/gpu/drm/via/via_dri1.c module calls (docs/design/via-drm-complete.md
 * section 2). The angle includes of the upstream file (<linux/delay.h>,
 * <drm/drm_legacy.h>, ...) resolve to one-line headers in this directory that
 * include this file. Declarations follow the 6.1.100 headers they replace
 * (include/linux/{types,list,jiffies,timer,workqueue,wait,mm,dma-mapping,
 * idr,ktime}.h, include/drm/{drm_device,drm_drv,drm_file,drm_ioctl,
 * drm_legacy,drm_mm,drm_vblank}.h, include/uapi/drm/drm.h); implementations
 * live in ../services.c over the owner platform of ../uc_via_drm.h.
 * Differences from Linux are stated next to each item. Freestanding: only
 * compiler headers. */
#ifndef CIUKI_VIA_LINUX_H
#define CIUKI_VIA_LINUX_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ---- linux/types.h, compiler.h --------------------------------------- */
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef uint32_t __u32; typedef uint64_t __u64; typedef int32_t __s32;
typedef uint32_t dma_addr_t;          /* i686, no IOMMU: bus = physical */
typedef unsigned int __poll_t;
typedef struct { int counter; } atomic_t;
typedef int irqreturn_t;
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define __iomem
#ifndef __user
#define __user
#endif
#define __init
#define __exit
#define fallthrough __attribute__((__fallthrough__))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif
/* include/linux/minmax.h min(): both operands of via_dri1.c are unsigned long. */
#define min(a, b) ((a) < (b) ? (a) : (b))
/* include/linux/math.h abs() of 6.1.100 evaluates int and unsigned int
 * operands as signed int (__abs_choose_expr); via_build_sg_info applies it to
 * the u32 fb_stride, so a negative stride written as u32 is honoured. */
#define abs(x) ({ int ciuki_abs_ = (int)(x); ciuki_abs_ < 0 ? -ciuki_abs_ : ciuki_abs_; })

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
#define ETIMEDOUT 110

/* ---- string, barriers, atomics ----------------------------------------- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
/* asm/barrier.h on i686 without SSE2 is a locked instruction; that also
 * drains the write-combining buffers (via_flush_write_combine). */
#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define wmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define rmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define atomic_read(a) __atomic_load_n(&(a)->counter, __ATOMIC_SEQ_CST)
#define atomic_set(a, v) __atomic_store_n(&(a)->counter, (v), __ATOMIC_SEQ_CST)
#define atomic_inc(a) ((void)__atomic_add_fetch(&(a)->counter, 1, __ATOMIC_SEQ_CST))
#define atomic_dec(a) ((void)__atomic_sub_fetch(&(a)->counter, 1, __ATOMIC_SEQ_CST))
#define atomic_add_return(i, a) __atomic_add_fetch(&(a)->counter, (i), __ATOMIC_SEQ_CST)
#define atomic_dec_and_test(a) (__atomic_sub_fetch(&(a)->counter, 1, __ATOMIC_SEQ_CST) == 0)

/* ---- asm/io.h: MMIO through the owner platform ------------------------- */
/* Every readl/writel/readb/writeb of via_read/via_write/via_write8 reaches
 * the owner's bounded accessors (lease generation, register model in host
 * tests). The direct hw_addr_ptr reads of the ring code use the MMIO map's
 * CPU mapping, as upstream; the owner keeps it valid while the ring is up. */
u32 ciuki_via_readl(const volatile void *);
void ciuki_via_writel(u32, volatile void *);
u8 ciuki_via_readb(const volatile void *);
void ciuki_via_writeb(u8, volatile void *);
#define readl(a) ciuki_via_readl((const volatile void *)(a))
#define writel(v, a) ciuki_via_writel((u32)(v), (volatile void *)(a))
#define readb(a) ciuki_via_readb((const volatile void *)(a))
#define writeb(v, a) ciuki_via_writeb((u8)(v), (volatile void *)(a))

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
static inline int list_is_singular(const struct list_head *h) { return !list_empty(h) && h->next == h->prev; }
#define list_entry(p, type, member) container_of(p, type, member)
#define list_first_entry(h, type, member) list_entry((h)->next, type, member)
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member); &pos->member != (head); \
         pos = list_next_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member), n = list_next_entry(pos, member); \
         &pos->member != (head); pos = n, n = list_next_entry(n, member))

/* ---- time: jiffies, ktime ------------------------------------------------ */
/* CONFIG_HZ: the 6.1 x86 default (250). VIA_WAIT_ON then sleeps 2 jiffies
 * (8 ms) per step and the blit poll timer runs every 4 ms. jiffies is the
 * owner's monotonic clock in ticks. */
#define HZ 250
unsigned long ciuki_via_jiffies(void);
#define jiffies ciuki_via_jiffies()
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_after(a, b) ((long)((b) - (a)) < 0)
typedef s64 ktime_t;
typedef s64 time64_t;
struct timespec64 { time64_t tv_sec; long tv_nsec; };
#define NSEC_PER_USEC 1000L
#define NSEC_PER_SEC 1000000000L
ktime_t ktime_get(void);
#define ktime_sub(a, b) ((a) - (b))
#define ktime_to_ns(k) ((s64)(k))
void ktime_get_ts64(struct timespec64 *);
/* linux/delay.h. msleep sleeps through the owner; once the request's wait
 * budget is spent it returns at once (upstream loops stay bounded by their
 * own iteration counts; docs/design/via-drm-complete.md section 5). */
void msleep(unsigned int);
void udelay(unsigned long);

/* ---- wait queues and scheduling (VIA_WAIT_ON) ------------------------------ */
/* VIA_WAIT_ON polls its condition every schedule_timeout step, as the
 * upstream comment says; wake_up is a hint. signal_pending(current) is true
 * once the request's wait budget is spent or its caller is being ended:
 * upstream then returns -EINTR/-EAGAIN for the caller to reissue the ioctl,
 * exactly its documented behaviour under the X server's signals. */
typedef struct { int waiters; unsigned int wakeups; } wait_queue_head_t;
struct wait_queue_entry { int unused; };
#define DECLARE_WAITQUEUE(name, tsk) struct wait_queue_entry name = { 0 }
#define init_waitqueue_head(q) ((void)((q)->waiters = 0, (q)->wakeups = 0))
void ciuki_via_wake_up(wait_queue_head_t *);
#define wake_up(q) ciuki_via_wake_up(q)
#define add_wait_queue(q, e) ((void)(e), (void)((q)->waiters++))
#define remove_wait_queue(q, e) ((void)(e), (void)((q)->waiters--))
#define TASK_RUNNING 0
#define TASK_INTERRUPTIBLE 1
#define current ((void *)0)
#define __set_current_state(s) ((void)(s))
long schedule_timeout(long);
int ciuki_via_signal_pending(void);
#define signal_pending(t) ((void)(t), ciuki_via_signal_pending())

/* ---- spinlocks, mutexes --------------------------------------------------- */
/* Uniprocessor, non-preemptible kernel: irqsave masks the device's handler. */
typedef struct { int depth; } spinlock_t;
unsigned long ciuki_via_irq_save(void);
void ciuki_via_irq_restore(unsigned long);
#define spin_lock_init(l) ((void)((l)->depth = 0))
#define spin_lock(l) ((void)((l)->depth++))
#define spin_unlock(l) ((void)((l)->depth--))
#define spin_lock_irqsave(l, flags) do { (flags) = ciuki_via_irq_save(); (l)->depth++; } while (0)
#define spin_unlock_irqrestore(l, flags) do { (l)->depth--; ciuki_via_irq_restore(flags); } while (0)
/* drm_device.struct_mutex: the glue serializes every entry into one device
 * (the device lock of ../module.c), so this is the nesting record only. */
struct mutex { int depth; };
#define mutex_lock(m) ((void)((m)->depth++))
#define mutex_unlock(m) ((void)((m)->depth--))

/* ---- timers and work (run by the owner's poll and by every wait step) ------ */
struct timer_list {
    void (*function)(struct timer_list *);
    unsigned long expires;
    bool pending, linked;
    struct timer_list *ciuki_next;
};
void timer_setup(struct timer_list *, void (*)(struct timer_list *), unsigned int);
int mod_timer(struct timer_list *, unsigned long);
int del_timer(struct timer_list *);
#define timer_pending(t) ((t)->pending)
#define from_timer(var, timer, field) container_of(timer, __typeof__(*var), field)
struct work_struct {
    void (*func)(struct work_struct *);
    bool pending, linked;
    struct work_struct *ciuki_next;
};
void ciuki_via_init_work(struct work_struct *, void (*)(struct work_struct *));
#define INIT_WORK(w, f) ciuki_via_init_work((w), (f))
bool schedule_work(struct work_struct *);

/* ---- memory ---------------------------------------------------------------- */
#define GFP_KERNEL 0u
#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL << PAGE_SHIFT)
#define PAGE_MASK (~(PAGE_SIZE - 1))
void *ciuki_via_alloc(size_t);     /* zeroed */
void ciuki_via_free(void *);
#define kmalloc(n, f) ciuki_via_alloc(n)
#define kzalloc(n, f) ciuki_via_alloc(n)
#define vzalloc(n) ciuki_via_alloc(n)
#define kfree(p) ciuki_via_free(p)
#define vfree(p) ciuki_via_free(p)
static inline size_t array_size(size_t a, size_t b)
{ return b && a > SIZE_MAX / b ? SIZE_MAX : a * b; }
#define kcalloc(n, s, f) ciuki_via_alloc(array_size((n), (s)))
/* One whole page of the DMA page pool (descriptor chains). */
unsigned long __get_free_page(unsigned int);
void free_page(unsigned long);

/* ---- asm/uaccess.h: every buffer the glue hands the module is kernel
 * memory (the copy of a client's words made once at entry, a master
 * buffer), so copy_from_user is a copy that cannot fault. */
#define copy_from_user(to, from, n) (memcpy((to), (const void *)(from), (n)), 0UL)

/* ---- user pages and streaming DMA (via_dmablit) ----------------------------- */
/* struct page * is the page's kernel virtual address. The glue only ever
 * hands kernel buffers to via_dmablit (the master's memory, or a client's
 * staging copy), so pin_user_pages_fast pins those pages in the owner's page
 * descriptors; x86 PCI bus mastering snoops the CPU caches, so map/unmap
 * are address translations (Linux x86 dma-direct does the same). */
struct page;
#define FOLL_WRITE 0x01u
int pin_user_pages_fast(unsigned long, int, unsigned int, struct page **);
void unpin_user_pages_dirty_lock(struct page **, unsigned long, bool);
enum dma_data_direction { DMA_BIDIRECTIONAL = 0, DMA_TO_DEVICE = 1, DMA_FROM_DEVICE = 2, DMA_NONE = 3 };
struct device { int ciuki_unused; };
dma_addr_t dma_map_page(struct device *, struct page *, size_t, size_t, enum dma_data_direction);
void dma_unmap_page(struct device *, dma_addr_t, size_t, enum dma_data_direction);
dma_addr_t dma_map_single(struct device *, void *, size_t, enum dma_data_direction);
void dma_unmap_single(struct device *, dma_addr_t, size_t, enum dma_data_direction);

/* ---- PCI --------------------------------------------------------------------- */
#define PCI_ANY_ID (~0u)
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class, class_mask; unsigned long driver_data; };
struct pci_dev { struct device dev; u16 vendor, device; };
#define to_pci_dev(d) container_of(d, struct pci_dev, dev)
void pci_set_master(struct pci_dev *);
struct pci_driver { const char *name; const struct pci_device_id *id_table; };
#define dev_is_pci(d) ((void)(d), 1)

/* ---- capabilities ------------------------------------------------------------ */
/* The bound owner (DRM master, in-kernel DDX) is the only CAP_SYS_ADMIN
 * caller; CiukiOS clients are not. */
#define CAP_SYS_ADMIN 21
bool capable(int);

/* ---- module.h (registration, compiled but replaced by the display registry) --- */
#define THIS_MODULE ((void *)0)
#define module_init(fn) int (*const ciuki_via_module_init)(void) = fn
#define module_exit(fn) void (*const ciuki_via_module_exit)(void) = fn
#define MODULE_AUTHOR(s)
#define MODULE_DESCRIPTION(s)
#define MODULE_LICENSE(s)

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
#define IOC_IN (_IOC_WRITE << _IOC_DIRSHIFT)
#define IOC_OUT (_IOC_READ << _IOC_DIRSHIFT)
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
enum drm_vblank_seq_type {
    _DRM_VBLANK_ABSOLUTE = 0x0, _DRM_VBLANK_RELATIVE = 0x1,
    _DRM_VBLANK_HIGH_CRTC_MASK = 0x0000003e, _DRM_VBLANK_EVENT = 0x4000000,
    _DRM_VBLANK_FLIP = 0x8000000, _DRM_VBLANK_NEXTONMISS = 0x10000000,
    _DRM_VBLANK_SECONDARY = 0x20000000, _DRM_VBLANK_SIGNAL = 0x40000000
};
#define _DRM_VBLANK_HIGH_CRTC_SHIFT 1
#define _DRM_VBLANK_TYPES_MASK (_DRM_VBLANK_ABSOLUTE | _DRM_VBLANK_RELATIVE)
#define _DRM_VBLANK_FLAGS_MASK (_DRM_VBLANK_EVENT | _DRM_VBLANK_SIGNAL | _DRM_VBLANK_SECONDARY | _DRM_VBLANK_NEXTONMISS)
struct drm_wait_vblank_request { enum drm_vblank_seq_type type; unsigned int sequence; unsigned long signal; };
struct drm_wait_vblank_reply { enum drm_vblank_seq_type type; unsigned int sequence; long tval_sec, tval_usec; };
union drm_wait_vblank { struct drm_wait_vblank_request request; struct drm_wait_vblank_reply reply; };

/* ---- drm_legacy.h: maps, lock --------------------------------------------------- */
enum drm_map_type { _DRM_FRAME_BUFFER = 0, _DRM_REGISTERS = 1, _DRM_SHM = 2, _DRM_AGP = 3,
                    _DRM_SCATTER_GATHER = 4, _DRM_CONSISTENT = 5 };
enum drm_map_flags { _DRM_RESTRICTED = 0x01, _DRM_READ_ONLY = 0x02, _DRM_LOCKED = 0x04, _DRM_KERNEL = 0x08,
                     _DRM_WRITE_COMBINING = 0x10, _DRM_CONTAINS_LOCK = 0x20, _DRM_REMOVABLE = 0x40,
                     _DRM_DRIVER = 0x80 };
struct drm_local_map {
    dma_addr_t offset;
    unsigned long size;
    enum drm_map_type type;
    enum drm_map_flags flags;
    void *handle;
    int mtrr;
};
typedef struct drm_local_map drm_local_map_t;
struct drm_map_list { struct list_head head; struct drm_local_map *map; uint64_t user_token; };
struct drm_file;
struct drm_lock_data {
    struct drm_hw_lock *hw_lock;
    struct drm_file *file_priv;
    wait_queue_head_t lock_queue;
    unsigned long lock_time;
    int user_waiters, idle_has_lock;
};
struct drm_master { struct drm_lock_data lock; };
/* drm_legacy.h LOCK_TEST_WITH_RETURN, unchanged: the glue holds the
 * hardware lock for the calling file for the duration of each ioctl (the
 * DRI lock CiukiOS clients take with drmGetLock is client-side). */
#define DRM_ERROR(...) ciuki_via_log(1, __func__, __VA_ARGS__)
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
void drm_legacy_idlelock_take(struct drm_lock_data *);
void drm_legacy_idlelock_release(struct drm_lock_data *);

/* ---- drm_print.h -------------------------------------------------------------- */
/* DRM_ERROR lines reach the owner's log with Linux's "[drm:function] *ERROR*"
 * prefix, at most a bounded number per device (a hostile command stream
 * cannot flood the log); DRM_DEBUG is compiled out as in a non-debug build. */
void ciuki_via_log(int error, const char *function, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define DRM_DEBUG(...) ((void)0)
#define DRM_DEBUG_DRIVER(...) ((void)0)
#define DRM_INFO(...) ciuki_via_log(0, __func__, __VA_ARGS__)

/* ---- idr ------------------------------------------------------------------------ */
struct ciuki_idr_entry;
struct idr { struct ciuki_idr_entry *first; unsigned int base; };
void idr_init_base(struct idr *, int);
int idr_alloc(struct idr *, void *, int, int, unsigned int);
void *idr_find(const struct idr *, unsigned long);
void *idr_remove(struct idr *, unsigned long);
void idr_destroy(struct idr *);

/* ---- drm_mm.h: the best-fit range allocator (DRM_MM_INSERT_BEST) ------------------ */
struct drm_mm;
struct drm_mm_node { u64 start, size; struct drm_mm *mm; struct drm_mm_node *ciuki_next; bool allocated; };
struct drm_mm { u64 start, size; struct drm_mm_node *first; };
void drm_mm_init(struct drm_mm *, u64, u64);
int drm_mm_insert_node(struct drm_mm *, struct drm_mm_node *, u64);
void drm_mm_remove_node(struct drm_mm_node *);
void drm_mm_takedown(struct drm_mm *);

/* ---- drm_device.h, drm_file.h, drm_drv.h, drm_ioctl.h ----------------------------- */
struct drm_agp_head { unsigned long base; int acquired, enabled; };
struct drm_vblank_crtc {
    struct drm_device *dev;
    wait_queue_head_t queue;
    struct timer_list disable_timer;
    u64 count;
    ktime_t time;
    atomic_t refcount;
    u32 last;
    unsigned int pipe;
    bool enabled;
};
struct drm_driver;
struct uc_via_device;
struct drm_device {
    void *dev_private;
    struct device *dev;
    struct drm_agp_head *agp;
    struct list_head maplist, ctxlist;
    struct drm_master *master;
    struct mutex struct_mutex;
    const struct drm_driver *driver;
    bool irq_enabled;
    int irq;
    unsigned int num_crtcs;
    struct drm_vblank_crtc *vblank;
    spinlock_t vbl_lock, vblank_time_lock;
    bool vblank_disable_immediate;
    struct uc_via_device *ciuki;     /* CiukiOS: the glue's device */
};
struct uc_via_file;
struct drm_file {
    void *driver_priv;
    bool authenticated, is_master;
    struct drm_master *master;
    struct uc_via_file *ciuki;       /* CiukiOS: the glue's file */
};
typedef int drm_ioctl_t(struct drm_device *, void *, struct drm_file *);
enum drm_ioctl_flags { DRM_AUTH = 0x1, DRM_MASTER = 0x2, DRM_ROOT_ONLY = 0x4, DRM_UNLOCKED = 0x10,
                       DRM_RENDER_ALLOW = 0x20 };
struct drm_ioctl_desc { unsigned int cmd; enum drm_ioctl_flags flags; drm_ioctl_t *func; const char *name; };
#define DRM_IOCTL_DEF_DRV(ioctl, _func, _flags)                              \
    [DRM_IOCTL_NR(DRM_IOCTL_##ioctl) - DRM_COMMAND_BASE] = {                 \
        .cmd = DRM_IOCTL_##ioctl, .flags = _flags, .func = _func, .name = #ioctl }
struct inode;
struct file;
struct vm_area_struct;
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
    int (*load)(struct drm_device *, unsigned long);
    void (*unload)(struct drm_device *);
    int (*open)(struct drm_device *, struct drm_file *);
    void (*preclose)(struct drm_device *, struct drm_file *);
    void (*postclose)(struct drm_device *, struct drm_file *);
    void (*lastclose)(struct drm_device *);
    int (*context_dtor)(struct drm_device *, int);
    u32 (*get_vblank_counter)(struct drm_device *, unsigned int);
    int (*enable_vblank)(struct drm_device *, unsigned int);
    void (*disable_vblank)(struct drm_device *, unsigned int);
    void (*irq_preinstall)(struct drm_device *);
    int (*irq_postinstall)(struct drm_device *);
    void (*irq_uninstall)(struct drm_device *);
    irqreturn_t (*irq_handler)(int, void *);
    int (*dma_quiescent)(struct drm_device *);
    const struct drm_ioctl_desc *ioctls;
    int num_ioctls;
    const struct file_operations *fops;
    const char *name, *desc, *date;
    int major, minor, patchlevel;
};
/* drm_pci.c registration: not executed; the display registry binds the
 * owner and the glue calls driver.load with the viadrv_PCI_IDS family. */
int drm_legacy_pci_init(const struct drm_driver *, struct pci_driver *);
void drm_legacy_pci_exit(const struct drm_driver *, struct pci_driver *);

/* drm_legacy.h maps (drm_bufs.c / drm_memory.c semantics, kernel maps only). */
struct drm_local_map *drm_legacy_getsarea(struct drm_device *);
struct drm_local_map *drm_legacy_findmap(struct drm_device *, unsigned int);
void drm_legacy_ioremap(struct drm_local_map *, struct drm_device *);
void drm_legacy_ioremapfree(struct drm_local_map *, struct drm_device *);
/* drm_irq.c / drm_vblank.c (legacy subset in ../services.c). */
int drm_legacy_irq_uninstall(struct drm_device *);
int drm_vblank_init(struct drm_device *, unsigned int);
bool drm_handle_vblank(struct drm_device *, unsigned int);
#endif
