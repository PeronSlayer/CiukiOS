/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the private Linux kernel API under which the unchanged Linux
 * v6.12 PC Card units (drivers/pcmcia: yenta_socket.c with ti113x.h,
 * ricoh.h, o2micro.h, topic.h; cs.c, cardbus.c, socket_sysfs.c,
 * rsrc_nonstatic.c, rsrc_mgr.c, pcmcia_resource.c, cistpl.c, ds.c,
 * pcmcia_cis.c) compile in CiukiOS and in the host tests. Every compat/
 * linux/<name>.h and compat/asm/<name>.h includes only this file. The
 * definitions follow the v6.12 headers named beside them; their bodies are
 * CiukiOS code over platform.h (docs/design/pccard-cardbus.md, section 4).
 * Nothing here is a Linux header; no upstream unit is edited. */
#ifndef CIUKI_PCMCIA_LINUX_H
#define CIUKI_PCMCIA_LINUX_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdarg.h>
#include "platform.h"

/* The configuration the units are built with (Linux v6.12 Kconfig for an
 * i386 laptop kernel: CONFIG_PCCARD, CONFIG_PCMCIA, CONFIG_CARDBUS,
 * CONFIG_YENTA with all four vendor families, CONFIG_PCMCIA_PROBE (ISA),
 * CONFIG_PCMCIA_LOAD_CIS (Kconfig default y), CONFIG_PCI, CONFIG_X86,
 * CONFIG_PM). */
#define __KERNEL__ 1
#define CONFIG_PCCARD 1
#define CONFIG_PCMCIA 1
#define CONFIG_CARDBUS 1
#define CONFIG_YENTA 1
#define CONFIG_YENTA_TI 1
#define CONFIG_YENTA_RICOH 1
#define CONFIG_YENTA_O2 1
#define CONFIG_YENTA_TOSHIBA 1
#define CONFIG_YENTA_ENE_TUNE 1
#define CONFIG_PCMCIA_PROBE 1
#define CONFIG_PCMCIA_LOAD_CIS 1
#define CONFIG_FW_LOADER 1
#define CONFIG_PCI 1
#define CONFIG_X86 1
#define CONFIG_X86_32 1
#define CONFIG_PM 1
#define CONFIG_PM_SLEEP 1

/* ---- include/linux/types.h, compiler*.h ---- */
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef u16 __le16; typedef u32 __le32; typedef u16 __be16; typedef u32 __be32;
typedef unsigned char u_char; typedef unsigned short u_short; typedef unsigned int u_int;
typedef unsigned long u_long;
typedef long ssize_t_pcl;
#define ssize_t ssize_t_pcl
typedef long long loff_t;
typedef long off_t;
typedef u32 phys_addr_t;               /* i386 without PAE */
typedef u32 resource_size_t;
typedef u32 dma_addr_t;
typedef unsigned int gfp_t;
typedef u32 pci_bus_addr_t;
typedef unsigned short umode_t;
typedef unsigned int __bitwise_pcl;
#define __iomem
#define __user
#define __init
#define __exit
#define __ref
#define __devinit
#define __initdata
#define __refdata
#define __must_check
#define __force
#define __bitwise
#define __read_mostly
#define __always_inline inline __attribute__((always_inline))
#define __used __attribute__((used))
#define __maybe_unused __attribute__((unused))
#define __packed __attribute__((packed))
#define __aligned(x) __attribute__((aligned(x)))
#define __printf(a, b) __attribute__((format(printf, a, b)))
#define noinline __attribute__((noinline))
#define fallthrough __attribute__((fallthrough))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define barrier() __asm__ __volatile__("" ::: "memory")
#define mb() barrier()
#define rmb() barrier()
#define wmb() barrier()
#define smp_mb() barrier()
#define smp_rmb() barrier()
#define smp_wmb() barrier()
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v) (*(volatile __typeof__(x) *)&(x) = (v))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define container_of_const(ptr, type, member) container_of(ptr, type, member)
#define BIT(n) (1UL << (n))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define ALIGN(x, a) (((x) + ((a) - 1)) & ~((__typeof__(x))(a) - 1))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define upper_32_bits(n) ((u32)(((u64)(n)) >> 32))
#define lower_32_bits(n) ((u32)(n))
#define L1_CACHE_BYTES 32               /* Pentium III / pentiumpro line */
#define IO_SPACE_LIMIT 0xffff
#define PAGE_SIZE 4096
#define ULONG_MAX (~0UL)
#define UINT_MAX (~0U)
#define USHRT_MAX ((u16)~0U)
#define INT_MAX ((int)(~0U >> 1))
#define __stringify_1(x) #x
#define __stringify(x) __stringify_1(x)
#define BUILD_BUG_ON(c) ((void)sizeof(char[1 - 2 * !!(c)]))
#define unreachable() __builtin_unreachable()

/* ---- include/uapi/asm-generic/errno*.h (the CiukiOS values are Linux's) ---- */
#ifndef EPERM
#define EPERM 1
#endif
#ifndef ENOENT
#define ENOENT 2
#endif
#ifndef EINTR
#define EINTR 4
#endif
#ifndef EIO
#define EIO 5
#endif
#ifndef ENXIO
#define ENXIO 6
#endif
#ifndef E2BIG
#define E2BIG 7
#endif
#ifndef EAGAIN
#define EAGAIN 11
#endif
#ifndef ENOMEM
#define ENOMEM 12
#endif
#ifndef EACCES
#define EACCES 13
#endif
#ifndef EFAULT
#define EFAULT 14
#endif
#ifndef EBUSY
#define EBUSY 16
#endif
#ifndef EEXIST
#define EEXIST 17
#endif
#ifndef ENODEV
#define ENODEV 19
#endif
#ifndef EINVAL
#define EINVAL 22
#endif
#ifndef ENOSPC
#define ENOSPC 28
#endif
#ifndef ESPIPE
#define ESPIPE 29
#endif
#ifndef ERANGE
#define ERANGE 34
#endif
#ifndef ENOSYS
#define ENOSYS 38
#endif
#ifndef ENODATA
#define ENODATA 61
#endif
#ifndef EOVERFLOW
#define EOVERFLOW 75
#endif
#ifndef EOPNOTSUPP
#define EOPNOTSUPP 95
#endif
#ifndef ETIMEDOUT
#define ETIMEDOUT 110
#endif
#ifndef EALREADY
#define EALREADY 114
#endif
#ifndef EPROBE_DEFER
#define EPROBE_DEFER 517
#endif
#ifndef ENOTSUPP
#define ENOTSUPP 524
#endif
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) unlikely((unsigned long)(void *)(x) >= (unsigned long)-MAX_ERRNO)
static inline void *ERR_PTR(long e) { return (void *)e; }
static inline long PTR_ERR(const void *p) { return (long)p; }
static inline bool IS_ERR(const void *p) { return IS_ERR_VALUE((unsigned long)p); }
static inline bool IS_ERR_OR_NULL(const void *p) { return !p || IS_ERR(p); }

/* ---- string.h, the C library subset the units use ---- */
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *pcl_strchr(const char *, int);
char *pcl_strcpy(char *, const char *);
char *pcl_strncpy(char *, const char *, size_t);
char *pcl_strstr(const char *, const char *);
size_t pcl_strnlen(const char *, size_t);
long pcl_strscpy(char *, const char *, size_t);
int pcl_vsnprintf(char *, size_t, const char *, va_list);
int pcl_snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int pcl_scnprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int pcl_sprintf(char *, const char *, ...) __attribute__((format(printf, 2, 3)));
int pcl_sscanf(const char *, const char *, ...);
#define strchr pcl_strchr
#define strcpy pcl_strcpy
#define strncpy pcl_strncpy
#define strstr pcl_strstr
#define strnlen pcl_strnlen
#define strscpy(d, s, ...) pcl_strscpy(d, s, sizeof(d))
#define vsnprintf pcl_vsnprintf
#define snprintf pcl_snprintf
#define scnprintf pcl_scnprintf
#define sprintf pcl_sprintf
#define sscanf pcl_sscanf
int pcl_strcasecmp(const char *, const char *);
#define strcasecmp pcl_strcasecmp
static inline bool isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static inline bool isprint(int c) { return c >= 32 && c < 127; }
static inline bool isdigit(int c) { return c >= '0' && c <= '9'; }

/* ---- memory (include/linux/slab.h) ---- */
#define GFP_KERNEL 0u
#define GFP_ATOMIC 1u
#define GFP_NOWAIT 1u
#define __GFP_ZERO 2u
void *pcl_kmalloc(size_t, gfp_t);
void pcl_kfree(const void *);
void *pcl_krealloc(const void *, size_t, gfp_t);
char *pcl_kstrdup(const char *, gfp_t);
void *pcl_kmemdup(const void *, size_t, gfp_t);
char *pcl_kasprintf(gfp_t, const char *, ...) __attribute__((format(printf, 2, 3)));
#define kmalloc(n, f) pcl_kmalloc(n, f)
#define kzalloc(n, f) pcl_kmalloc(n, f)
#define kcalloc(n, s, f) pcl_kmalloc((size_t)(n) * (s), f)
#define kmalloc_array(n, s, f) pcl_kmalloc((size_t)(n) * (s), f)
#define kfree pcl_kfree
#define kfree_const pcl_kfree
#define krealloc pcl_krealloc
#define kstrdup pcl_kstrdup
#define kstrdup_const pcl_kstrdup
#define kmemdup pcl_kmemdup
#define kasprintf pcl_kasprintf
#define vfree pcl_kfree
#define vmalloc(n) pcl_kmalloc(n, 0)
#define vzalloc(n) pcl_kmalloc(n, 0)

/* ---- printk, dev_printk (include/linux/printk.h, dev_printk.h) ---- */
#define KERN_EMERG "\0010"
#define KERN_ALERT "\0011"
#define KERN_CRIT "\0012"
#define KERN_ERR "\0013"
#define KERN_WARNING "\0014"
#define KERN_NOTICE "\0015"
#define KERN_INFO "\0016"
#define KERN_DEBUG "\0017"
#define KERN_CONT "\001c"
struct device;
void pcl_printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void pcl_dev_printk(int level, const struct device *dev, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define printk pcl_printk
#define pr_err(fmt, ...) pcl_printk(KERN_ERR fmt, ##__VA_ARGS__)
#define pr_warn(fmt, ...) pcl_printk(KERN_WARNING fmt, ##__VA_ARGS__)
#define pr_warning pr_warn
#define pr_notice(fmt, ...) pcl_printk(KERN_NOTICE fmt, ##__VA_ARGS__)
#define pr_info(fmt, ...) pcl_printk(KERN_INFO fmt, ##__VA_ARGS__)
#define pr_cont(fmt, ...) pcl_printk(KERN_CONT fmt, ##__VA_ARGS__)
extern bool pcl_debug;              /* dev_dbg/pr_debug on (dynamic debug); off by default */
#define pr_debug(fmt, ...) do { if (pcl_debug) pcl_printk(KERN_DEBUG fmt, ##__VA_ARGS__); } while (0)
#define pr_devel pr_debug
#define dev_emerg(d, fmt, ...) pcl_dev_printk(0, d, fmt, ##__VA_ARGS__)
#define dev_crit(d, fmt, ...) pcl_dev_printk(2, d, fmt, ##__VA_ARGS__)
#define dev_err(d, fmt, ...) pcl_dev_printk(3, d, fmt, ##__VA_ARGS__)
#define dev_warn(d, fmt, ...) pcl_dev_printk(4, d, fmt, ##__VA_ARGS__)
#define dev_notice(d, fmt, ...) pcl_dev_printk(5, d, fmt, ##__VA_ARGS__)
#define dev_info(d, fmt, ...) pcl_dev_printk(6, d, fmt, ##__VA_ARGS__)
#define dev_dbg(d, fmt, ...) do { if (pcl_debug) pcl_dev_printk(7, d, fmt, ##__VA_ARGS__); } while (0)
#define dev_vdbg dev_dbg
#define dev_printk(lvl, d, fmt, ...) pcl_dev_printk(6, d, fmt, ##__VA_ARGS__)
#define dev_err_probe(d, e, fmt, ...) (pcl_dev_printk(3, d, fmt, ##__VA_ARGS__), (e))
#define netdev_err(n, fmt, ...) pcl_printk(KERN_ERR fmt, ##__VA_ARGS__)
#define netdev_warn(n, fmt, ...) pcl_printk(KERN_WARNING fmt, ##__VA_ARGS__)
#define netdev_notice(n, fmt, ...) pcl_printk(KERN_NOTICE fmt, ##__VA_ARGS__)
#define netdev_info(n, fmt, ...) pcl_printk(KERN_INFO fmt, ##__VA_ARGS__)
#define netdev_dbg(n, fmt, ...) do { if (0) pcl_printk(fmt, ##__VA_ARGS__); } while (0)
bool pcl_warn(bool cond, const char *where);
#define WARN_ON(c) pcl_warn(!!(c), __FILE__ ":" __stringify(__LINE__))
#define WARN_ON_ONCE(c) WARN_ON(c)
#define WARN(c, fmt, ...) pcl_warn(!!(c), fmt)
#define WARN_ONCE(c, fmt, ...) pcl_warn(!!(c), fmt)
#define BUG_ON(c) do { if (c) pcl_warn(true, "BUG " __FILE__ ":" __stringify(__LINE__)); } while (0)
#define BUG() BUG_ON(1)
#define might_sleep() do { } while (0)
#define cond_resched() do { } while (0)
#define lockdep_assert_held(l) do { (void)(l); } while (0)

/* ---- modules (include/linux/module.h, moduleparam.h, init.h) ---- */
struct module { const char *name; };
#define THIS_MODULE ((struct module *)0)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_LICENSE(x)
#define MODULE_ALIAS(x)
#define MODULE_VERSION(x)
#define MODULE_FIRMWARE(x)
#define MODULE_IMPORT_NS(x)
#define MODULE_DEVICE_TABLE(type, name)
#define MODULE_PARM_DESC(var, desc)
#define module_param(name, type, perm)
#define module_param_named(name, var, type, perm)
#define module_param_string(name, str, len, perm)
#define module_param_array(name, type, nump, perm)
#define EXPORT_SYMBOL(s)
#define EXPORT_SYMBOL_GPL(s)
#define EXPORT_SYMBOL_NS(s, ns)
static inline bool try_module_get(struct module *m) { (void)m; return true; }
static inline void module_put(struct module *m) { (void)m; }
static inline void __module_get(struct module *m) { (void)m; }
static inline int request_module_nowait(const char *n, ...) { (void)n; return 0; }
static inline int request_module(const char *n, ...) { (void)n; return 0; }
/* Initcalls become named entry points that linux_core.c's pcmcia_start
 * calls in Linux's link order (drivers/pcmcia/Makefile, initcall levels). */
#define PCL_PASTE2(a, b) a##b
#define PCL_PASTE(a, b) PCL_PASTE2(a, b)
#define PCL_INITCALL(fn, tag) int PCL_PASTE(pcl_initcall_, tag)(void); \
    int PCL_PASTE(pcl_initcall_, tag)(void) { return fn(); }
#define PCL_EXITCALL(fn, tag) void PCL_PASTE(pcl_exitcall_, tag)(void); \
    void PCL_PASTE(pcl_exitcall_, tag)(void) { fn(); }
#define subsys_initcall(fn) PCL_INITCALL(fn, PCL_UNIT)
#define fs_initcall(fn) PCL_INITCALL(fn, PCL_UNIT)
#define module_init(fn) PCL_INITCALL(fn, PCL_UNIT)
#define late_initcall(fn) PCL_INITCALL(fn, PCL_UNIT)
#define module_exit(fn) PCL_EXITCALL(fn, PCL_UNIT)

/* ---- lists (include/linux/list.h) ---- */
struct list_head { struct list_head *next, *prev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l; l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; prev->next = n; }
static inline void list_add(struct list_head *n, struct list_head *h) { __list_add(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { __list_add(n, h->prev, h); }
static inline void list_del(struct list_head *e)
{ e->next->prev = e->prev; e->prev->next = e->next; e->next = e->prev = 0; }
static inline void list_del_init(struct list_head *e) { e->next->prev = e->prev; e->prev->next = e->next; INIT_LIST_HEAD(e); }
static inline bool list_empty(const struct list_head *h) { return h->next == h; }
static inline void list_move_tail(struct list_head *e, struct list_head *h) { list_del(e); list_add_tail(e, h); }
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_for_each(pos, head) for (pos = (head)->next; pos != (head); pos = pos->next)
#define list_for_each_safe(pos, n, head) for (pos = (head)->next, n = pos->next; pos != (head); pos = n, n = pos->next)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_entry((head)->next, __typeof__(*pos), member); &pos->member != (head); \
         pos = list_entry(pos->member.next, __typeof__(*pos), member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_entry((head)->next, __typeof__(*pos), member), \
         n = list_entry(pos->member.next, __typeof__(*pos), member); &pos->member != (head); \
         pos = n, n = list_entry(n->member.next, __typeof__(*n), member))
#define list_for_each_entry_reverse(pos, head, member) \
    for (pos = list_entry((head)->prev, __typeof__(*pos), member); &pos->member != (head); \
         pos = list_entry(pos->member.prev, __typeof__(*pos), member))
#define list_for_each_entry_safe_reverse(pos, n, head, member) \
    for (pos = list_entry((head)->prev, __typeof__(*pos), member), \
         n = list_entry(pos->member.prev, __typeof__(*pos), member); &pos->member != (head); \
         pos = n, n = list_entry(n->member.prev, __typeof__(*n), member))

/* ---- atomics, kref (include/linux/atomic.h, kref.h) ---- */
typedef struct { volatile int counter; } atomic_t;
#define ATOMIC_INIT(i) { (i) }
static inline int atomic_read(const atomic_t *a) { return a->counter; }
static inline void atomic_set(atomic_t *a, int i) { a->counter = i; }
static inline void atomic_inc(atomic_t *a) { uint32_t f = pcp_irq_save(); a->counter++; pcp_irq_restore(f); }
static inline void atomic_dec(atomic_t *a) { uint32_t f = pcp_irq_save(); a->counter--; pcp_irq_restore(f); }
static inline bool atomic_dec_and_test(atomic_t *a)
{ uint32_t f = pcp_irq_save(); bool z = --a->counter == 0; pcp_irq_restore(f); return z; }
struct kref { atomic_t refcount; };
static inline void kref_init(struct kref *k) { atomic_set(&k->refcount, 1); }
static inline void kref_get(struct kref *k) { atomic_inc(&k->refcount); }
static inline int kref_put(struct kref *k, void (*release)(struct kref *))
{ if (atomic_dec_and_test(&k->refcount)) { release(k); return 1; } return 0; }

/* ---- locks (include/linux/spinlock.h, mutex.h, rwsem.h, completion.h) ----
 * One CPU and a non-preemptible kernel: a spinlock with interrupts off is
 * the interrupt flag; a mutex and a rw semaphore sleep on the port's wait
 * queue (platform.h) while another thread holds them. */
typedef struct { int dummy; } spinlock_t;
#define DEFINE_SPINLOCK(x) spinlock_t x = { 0 }
#define __SPIN_LOCK_UNLOCKED(x) { 0 }
static inline void spin_lock_init(spinlock_t *l) { (void)l; }
#define spin_lock_irqsave(l, flags) do { (void)(l); (flags) = pcp_irq_save(); } while (0)
#define spin_unlock_irqrestore(l, flags) do { (void)(l); pcp_irq_restore((uint32_t)(flags)); } while (0)
#define spin_lock(l) do { (void)(l); } while (0)
#define spin_unlock(l) do { (void)(l); } while (0)
#define spin_lock_irq(l) do { (void)(l); (void)pcp_irq_save(); } while (0)
#define spin_unlock_irq(l) do { (void)(l); pcp_irq_restore(0x200); } while (0)
#define local_irq_save(flags) do { (flags) = pcp_irq_save(); } while (0)
#define local_irq_restore(flags) pcp_irq_restore((uint32_t)(flags))
struct mutex { void *owner; unsigned depth; const char *name; };
#define DEFINE_MUTEX(m) struct mutex m = { 0, 0, #m }
void pcl_mutex_init(struct mutex *);
void pcl_mutex_lock(struct mutex *);
void pcl_mutex_unlock(struct mutex *);
bool pcl_mutex_is_locked(struct mutex *);
bool pcl_mutex_trylock(struct mutex *);
#define mutex_init pcl_mutex_init
#define mutex_lock pcl_mutex_lock
#define mutex_lock_interruptible(m) (pcl_mutex_lock(m), 0)
#define mutex_unlock pcl_mutex_unlock
#define mutex_is_locked pcl_mutex_is_locked
#define mutex_trylock pcl_mutex_trylock
#define mutex_destroy(m) do { (void)(m); } while (0)
struct rw_semaphore { int readers; void *writer; };
#define DECLARE_RWSEM(n) struct rw_semaphore n = { 0, 0 }
void pcl_down_read(struct rw_semaphore *);
void pcl_up_read(struct rw_semaphore *);
void pcl_down_write(struct rw_semaphore *);
void pcl_up_write(struct rw_semaphore *);
#define down_read pcl_down_read
#define up_read pcl_up_read
#define down_write pcl_down_write
#define up_write pcl_up_write
#define init_rwsem(s) do { (s)->readers = 0; (s)->writer = 0; } while (0)
struct completion { volatile unsigned done; };
#define DECLARE_COMPLETION(c) struct completion c = { 0 }
static inline void init_completion(struct completion *c) { c->done = 0; }
static inline void reinit_completion(struct completion *c) { c->done = 0; }
void pcl_complete(struct completion *);
void pcl_complete_all(struct completion *);
void pcl_wait_for_completion(struct completion *);
unsigned long pcl_wait_for_completion_timeout(struct completion *, unsigned long);
#define complete pcl_complete
#define complete_all pcl_complete_all
#define wait_for_completion pcl_wait_for_completion
#define wait_for_completion_timeout pcl_wait_for_completion_timeout
#define completion_done(c) ((c)->done != 0)

/* ---- threads (include/linux/sched.h, kthread.h, freezer.h) ---- */
#define TASK_RUNNING 0
#define TASK_INTERRUPTIBLE 1
#define TASK_UNINTERRUPTIBLE 2
struct task_struct {
    volatile int state;
    volatile bool woken, should_stop, exited;
    int (*fn)(void *);
    void *arg;
    void *native;
    const char *name;
    int result;
};
struct task_struct *pcl_current(void);
#define current pcl_current()
void pcl_set_current_state(int);
#define set_current_state pcl_set_current_state
#define __set_current_state pcl_set_current_state
void pcl_schedule(void);
#define schedule pcl_schedule
long pcl_schedule_timeout(long);
#define schedule_timeout pcl_schedule_timeout
#define schedule_timeout_interruptible(t) (pcl_set_current_state(TASK_INTERRUPTIBLE), pcl_schedule_timeout(t))
#define schedule_timeout_uninterruptible(t) (pcl_set_current_state(TASK_UNINTERRUPTIBLE), pcl_schedule_timeout(t))
int pcl_wake_up_process(struct task_struct *);
#define wake_up_process pcl_wake_up_process
struct task_struct *pcl_kthread_run(int (*fn)(void *), void *arg, const char *name);
#define kthread_run(fn, arg, name, ...) pcl_kthread_run(fn, arg, name)
int pcl_kthread_stop(struct task_struct *);
#define kthread_stop pcl_kthread_stop
bool pcl_kthread_should_stop(void);
#define kthread_should_stop pcl_kthread_should_stop
#define set_freezable() do { } while (0)
#define try_to_freeze() false
#define signal_pending(t) 0
#define in_interrupt() 0

/* ---- time (include/linux/jiffies.h, delay.h, timer.h) ---- */
#define HZ 1000
#define jiffies ((unsigned long)pcp_jiffies())
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_before_eq(a, b) time_after_eq(b, a)
#define msecs_to_jiffies(m) ((unsigned long)(m))
#define jiffies_to_msecs(j) ((unsigned int)(j))
#define udelay(us) pcp_udelay((unsigned)(us))
#define ndelay(ns) pcp_udelay(((unsigned)(ns) + 999u) / 1000u)
#define mdelay(ms) pcp_udelay((unsigned)(ms) * 1000u)
#define msleep(ms) pcp_msleep((unsigned)(ms))
#define msleep_interruptible(ms) (pcp_msleep((unsigned)(ms)), 0)
#define ssleep(s) pcp_msleep((unsigned)(s) * 1000u)
#define usleep_range(lo, hi) pcp_udelay((unsigned)(lo))
#define fsleep(us) pcp_udelay((unsigned)(us))
struct timer_list {
    struct pcp_timer t;
    unsigned long expires;
    void (*function)(struct timer_list *);
    unsigned flags;
};
void pcl_timer_setup(struct timer_list *, void (*)(struct timer_list *), unsigned);
int pcl_mod_timer(struct timer_list *, unsigned long);
void pcl_add_timer(struct timer_list *);
int pcl_del_timer(struct timer_list *);
int pcl_timer_shutdown_sync(struct timer_list *);
#define timer_setup pcl_timer_setup
#define mod_timer pcl_mod_timer
#define add_timer pcl_add_timer
#define del_timer pcl_del_timer
#define del_timer_sync pcl_del_timer
#define timer_delete_sync pcl_del_timer
#define timer_shutdown_sync pcl_timer_shutdown_sync
#define from_timer(var, callback_timer, timer_fieldname) container_of(callback_timer, __typeof__(*var), timer_fieldname)
#define timer_container_of from_timer
struct work_struct { void (*func)(struct work_struct *); struct pcp_timer t; bool pending; };
void pcl_init_work(struct work_struct *, void (*)(struct work_struct *));
bool pcl_schedule_work(struct work_struct *);
bool pcl_cancel_work_sync(struct work_struct *);
#define INIT_WORK pcl_init_work
#define schedule_work pcl_schedule_work
#define cancel_work_sync pcl_cancel_work_sync
#define flush_work(w) do { (void)(w); } while (0)

/* ---- byte order (include/linux/byteorder, unaligned) ---- */
#define le16_to_cpu(x) ((u16)(x))
#define le32_to_cpu(x) ((u32)(x))
#define cpu_to_le16(x) ((u16)(x))
#define cpu_to_le32(x) ((u32)(x))
#define le16_to_cpup(p) (*(const u16 *)(p))
#define __le16_to_cpu(x) ((u16)(x))
#define __cpu_to_le16(x) ((u16)(x))
#define be16_to_cpu(x) __builtin_bswap16(x)
#define cpu_to_be16(x) __builtin_bswap16(x)
#define be32_to_cpu(x) __builtin_bswap32(x)
#define cpu_to_be32(x) __builtin_bswap32(x)
#define ntohs(x) __builtin_bswap16(x)
#define htons(x) __builtin_bswap16(x)
static inline u16 get_unaligned_le16(const void *p) { const u8 *b = p; return (u16)(b[0] | b[1] << 8); }
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24; }
static inline void put_unaligned_le16(u16 v, void *p) { u8 *b = p; b[0] = (u8)v; b[1] = (u8)(v >> 8); }
static inline void put_unaligned_le32(u32 v, void *p) { u8 *b = p; b[0] = (u8)v; b[1] = (u8)(v >> 8); b[2] = (u8)(v >> 16); b[3] = (u8)(v >> 24); }
#define get_unaligned(p) (*(p))

/* ---- port and memory-mapped I/O (include/asm-generic/io.h, x86 io.h) ---- */
#define inb(p) ((u8)pcp_port_read((unsigned)(p), 1))
#define inw(p) ((u16)pcp_port_read((unsigned)(p), 2))
#define inl(p) ((u32)pcp_port_read((unsigned)(p), 4))
#define outb(v, p) pcp_port_write((unsigned)(p), 1, (u8)(v))
#define outw(v, p) pcp_port_write((unsigned)(p), 2, (u16)(v))
#define outl(v, p) pcp_port_write((unsigned)(p), 4, (u32)(v))
#define inb_p inb
#define outb_p outb
static inline void insw(unsigned long p, void *d, unsigned long n) { u16 *w = d; while (n--) *w++ = inw(p); }
static inline void outsw(unsigned long p, const void *s, unsigned long n) { const u16 *w = s; while (n--) outw(*w++, p); }
static inline void insb(unsigned long p, void *d, unsigned long n) { u8 *w = d; while (n--) *w++ = inb(p); }
static inline void outsb(unsigned long p, const void *s, unsigned long n) { const u8 *w = s; while (n--) outb(*w++, p); }
static inline void insl(unsigned long p, void *d, unsigned long n) { u32 *w = d; while (n--) *w++ = inl(p); }
static inline void outsl(unsigned long p, const void *s, unsigned long n) { const u32 *w = s; while (n--) outl(*w++, p); }
#define readb(a) ((u8)pcp_mmio_read((a), 1))
#define readw(a) ((u16)pcp_mmio_read((a), 2))
#define readl(a) ((u32)pcp_mmio_read((a), 4))
#define writeb(v, a) pcp_mmio_write((a), 1, (u8)(v))
#define writew(v, a) pcp_mmio_write((a), 2, (u16)(v))
#define writel(v, a) pcp_mmio_write((a), 4, (u32)(v))
#define ioread8 readb
#define ioread16 readw
#define ioread32 readl
#define iowrite8 writeb
#define iowrite16 writew
#define iowrite32 writel
#define __raw_readb readb
#define __raw_writeb writeb
static inline void memcpy_fromio(void *d, const volatile void *s, size_t n)
{ u8 *b = d; const volatile u8 *a = s; while (n--) *b++ = readb(a++); }
static inline void memcpy_toio(volatile void *d, const void *s, size_t n)
{ const u8 *b = s; volatile u8 *a = d; while (n--) writeb(*b++, a++); }
static inline void memset_io(volatile void *d, int v, size_t n) { volatile u8 *a = d; while (n--) writeb(v, a++); }
void *pcl_ioremap(phys_addr_t, size_t);
void pcl_iounmap(volatile void *);
#define ioremap pcl_ioremap
#define ioremap_cache pcl_ioremap
#define ioremap_uc pcl_ioremap
#define iounmap pcl_iounmap

/* ---- resources (include/linux/ioport.h, kernel/resource.c v6.12) ---- */
struct resource {
    resource_size_t start, end;
    const char *name;
    unsigned long flags, desc;
    struct resource *parent, *sibling, *child;
    int pcl_claim;                     /* the registry handle of a range taken below a system scope */
    bool pcl_claimed;
    bool pcl_scope;                    /* a PCI-PCI window: ranges below it are checked against the system */
    bool pcl_window;                   /* a bridge window: decoded space, never a registry claim */
};
#define IORESOURCE_BITS 0x000000ff
#define IORESOURCE_TYPE_BITS 0x00001f00
#define IORESOURCE_IO 0x00000100
#define IORESOURCE_MEM 0x00000200
#define IORESOURCE_REG 0x00000300
#define IORESOURCE_IRQ 0x00000400
#define IORESOURCE_DMA 0x00000800
#define IORESOURCE_BUS 0x00001000
#define IORESOURCE_PREFETCH 0x00002000
#define IORESOURCE_READONLY 0x00004000
#define IORESOURCE_CACHEABLE 0x00008000
#define IORESOURCE_RANGELENGTH 0x00010000
#define IORESOURCE_SHADOWABLE 0x00020000
#define IORESOURCE_SIZEALIGN 0x00040000
#define IORESOURCE_STARTALIGN 0x00080000
#define IORESOURCE_MEM_64 0x00100000
#define IORESOURCE_WINDOW 0x00200000
#define IORESOURCE_MUXED 0x00400000
#define IORESOURCE_EXT_TYPE_BITS 0x01000000
#define IORESOURCE_SYSRAM 0x01000000
#define IORESOURCE_EXCLUSIVE 0x08000000
#define IORESOURCE_DISABLED 0x10000000
#define IORESOURCE_UNSET 0x20000000
#define IORESOURCE_AUTO 0x40000000
#define IORESOURCE_BUSY 0x80000000
#define IORESOURCE_IO_16BIT_ADDR (1 << 0)
#define IORESOURCE_IO_FIXED (1 << 4)
#define IORESOURCE_ROM_ENABLE (1 << 0)
/* drivers/pcmcia (include/pcmcia/ds.h uses these flags in IORESOURCE_BITS) */
#define IORESOURCE_IRQ_SHAREABLE (1 << 4)
extern struct resource ioport_resource, iomem_resource;
static inline resource_size_t resource_size(const struct resource *r) { return r->end - r->start + 1; }
static inline unsigned long resource_type(const struct resource *r) { return r->flags & IORESOURCE_TYPE_BITS; }
#define DEFINE_RES_NAMED(_start, _size, _name, _flags) \
    { .start = (_start), .end = (_start) + (_size) - 1, .name = (_name), .flags = (_flags) }
#define DEFINE_RES_IO(_start, _size) DEFINE_RES_NAMED(_start, _size, NULL, IORESOURCE_IO)
#define DEFINE_RES_MEM(_start, _size) DEFINE_RES_NAMED(_start, _size, NULL, IORESOURCE_MEM)
typedef resource_size_t (*resource_alignf)(void *, const struct resource *, resource_size_t, resource_size_t);
/* include/linux/ioport.h (v6.12): resource_contains; struct
 * resource_constraint and find_resource_space (kernel/resource.c), which
 * setup-bus.c's pbus_upstream_space_available asks. */
#define IORESOURCE_PCI_FIXED (1 << 4)  /* the PCI-specific IORESOURCE_BITS flag */
#define RESOURCE_SIZE_MAX ((resource_size_t)~0)
static inline bool resource_contains(const struct resource *r1, const struct resource *r2)
{
    if (resource_type(r1) != resource_type(r2)) return false;
    if (r1->flags & IORESOURCE_UNSET || r2->flags & IORESOURCE_UNSET) return false;
    return r1->start <= r2->start && r1->end >= r2->end;
}
struct resource_constraint { resource_size_t min, max, align; resource_alignf alignf; void *alignf_data; };
int pcl_find_resource_space(struct resource *, struct resource *, resource_size_t, struct resource_constraint *);
#define find_resource_space pcl_find_resource_space
/* kernel/resource.c resource_alignment */
static inline resource_size_t resource_alignment(struct resource *res)
{
    switch (res->flags & (IORESOURCE_SIZEALIGN | IORESOURCE_STARTALIGN)) {
    case IORESOURCE_SIZEALIGN: return resource_size(res);
    case IORESOURCE_STARTALIGN: return res->start;
    default: return 0;
    }
}
int pcl_request_resource(struct resource *root, struct resource *n);
int pcl_release_resource(struct resource *old);
int pcl_allocate_resource(struct resource *root, struct resource *n, resource_size_t size,
                          resource_size_t min, resource_size_t max, resource_size_t align,
                          resource_alignf alignf, void *alignf_data);
struct resource *pcl_request_region(struct resource *parent, resource_size_t start, resource_size_t n,
                                    const char *name, int flags);
void pcl_release_region(struct resource *parent, resource_size_t start, resource_size_t n);
int pcl_adjust_resource(struct resource *res, resource_size_t start, resource_size_t size);
int pcl_insert_scope(struct resource *root, struct resource *window);
#define request_resource pcl_request_resource
#define release_resource pcl_release_resource
#define allocate_resource pcl_allocate_resource
#define adjust_resource pcl_adjust_resource
#define __request_region pcl_request_region
#define __release_region pcl_release_region
#define request_region(s, n, name) pcl_request_region(&ioport_resource, (s), (n), (name), 0)
#define release_region(s, n) pcl_release_region(&ioport_resource, (s), (n))
#define request_mem_region(s, n, name) pcl_request_region(&iomem_resource, (s), (n), (name), 0)
#define release_mem_region(s, n) pcl_release_region(&iomem_resource, (s), (n))
#define check_region(s, n) 0

/* ---- interrupts (include/linux/interrupt.h, irqreturn.h) ---- */
typedef int irqreturn_t;
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define IRQ_WAKE_THREAD 2
#define IRQ_RETVAL(x) ((x) ? IRQ_HANDLED : IRQ_NONE)
typedef irqreturn_t (*irq_handler_t)(int, void *);
#define IRQF_SHARED 0x00000080
#define IRQF_PROBE_SHARED 0x00000100
#define IRQF_TRIGGER_NONE 0
int pcl_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev);
const void *pcl_free_irq(unsigned int irq, void *dev);
#define request_irq pcl_request_irq
#define free_irq pcl_free_irq
unsigned long pcl_probe_irq_on(void);
unsigned int pcl_probe_irq_mask(unsigned long);
#define probe_irq_on pcl_probe_irq_on
#define probe_irq_mask pcl_probe_irq_mask
#define synchronize_irq(i) do { (void)(i); } while (0)
#define disable_irq(i) do { (void)(i); } while (0)
#define enable_irq(i) do { (void)(i); } while (0)
#define NR_IRQS 16

/* ---- the driver core (include/linux/device.h, kobject.h, sysfs.h) ---- */
struct kobject { const char *name; };
struct kobj_uevent_env { char buf[256]; int buflen; int envp_idx; };
int pcl_add_uevent_var(struct kobj_uevent_env *, const char *, ...) __attribute__((format(printf, 2, 3)));
#define add_uevent_var pcl_add_uevent_var
enum kobject_action { KOBJ_ADD, KOBJ_REMOVE, KOBJ_CHANGE, KOBJ_MOVE, KOBJ_ONLINE, KOBJ_OFFLINE };
struct attribute { const char *name; umode_t mode; };
struct device_attribute {
    struct attribute attr;
    ssize_t (*show)(struct device *, struct device_attribute *, char *);
    ssize_t (*store)(struct device *, struct device_attribute *, const char *, size_t);
};
struct bin_attribute;
struct file;
struct bin_attribute {
    struct attribute attr;
    size_t size;
    ssize_t (*read)(struct file *, struct kobject *, struct bin_attribute *, char *, loff_t, size_t);
    ssize_t (*write)(struct file *, struct kobject *, struct bin_attribute *, char *, loff_t, size_t);
};
struct attribute_group {
    const char *name;
    umode_t (*is_visible)(struct kobject *, struct attribute *, int);
    struct attribute **attrs;
    const struct bin_attribute *const *bin_attrs;
};
#define S_IRUSR 00400
#define S_IWUSR 00200
#define S_IRUGO 00444
#define S_IWUSR_ 00200
#define __ATTR(_name, _mode, _show, _store) { .attr = { .name = #_name, .mode = (_mode) }, .show = (_show), .store = (_store) }
#define __ATTR_RO(_name) { .attr = { .name = #_name, .mode = 0444 }, .show = _name##_show }
#define __ATTR_RW(_name) __ATTR(_name, 0644, _name##_show, _name##_store)
#define __ATTR_WO(_name) { .attr = { .name = #_name, .mode = 0200 }, .store = _name##_store }
#define DEVICE_ATTR(_name, _mode, _show, _store) struct device_attribute dev_attr_##_name = __ATTR(_name, _mode, _show, _store)
#define DEVICE_ATTR_RO(_name) struct device_attribute dev_attr_##_name = __ATTR_RO(_name)
#define DEVICE_ATTR_RW(_name) struct device_attribute dev_attr_##_name = __ATTR_RW(_name)
#define DEVICE_ATTR_WO(_name) struct device_attribute dev_attr_##_name = __ATTR_WO(_name)
#define ATTRIBUTE_GROUPS(_name) \
    static const struct attribute_group _name##_group = { .attrs = _name##_attrs }; \
    static const struct attribute_group *_name##_groups[] = { &_name##_group, NULL }
#define __BIN_ATTR(_name, _mode, _read, _write, _size) { .attr = { .name = #_name, .mode = (_mode) }, \
    .read = (_read), .write = (_write), .size = (_size) }
int pcl_sysfs_emit(char *buf, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
int pcl_sysfs_emit_at(char *buf, int at, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define sysfs_emit pcl_sysfs_emit
#define sysfs_emit_at pcl_sysfs_emit_at
struct dev_pm_ops {
    int (*prepare)(struct device *); void (*complete)(struct device *);
    int (*suspend)(struct device *); int (*resume)(struct device *);
    int (*freeze)(struct device *); int (*thaw)(struct device *);
    int (*poweroff)(struct device *); int (*restore)(struct device *);
    int (*suspend_noirq)(struct device *); int (*resume_noirq)(struct device *);
    int (*freeze_noirq)(struct device *); int (*thaw_noirq)(struct device *);
    int (*poweroff_noirq)(struct device *); int (*restore_noirq)(struct device *);
};
#define SET_SYSTEM_SLEEP_PM_OPS(s, r) .suspend = (s), .resume = (r), .freeze = (s), .thaw = (r), .poweroff = (s), .restore = (r),
#define SET_NOIRQ_SYSTEM_SLEEP_PM_OPS(s, r) .suspend_noirq = (s), .resume_noirq = (r), .freeze_noirq = (s), \
    .thaw_noirq = (r), .poweroff_noirq = (s), .restore_noirq = (r),
typedef struct pm_message { int event; } pm_message_t;
#define PMSG_SUSPEND ((struct pm_message){ 2 })
#define PMSG_ON ((struct pm_message){ 0 })
struct device_driver;
struct bus_type;
struct class;
struct pcl_groups_ref { const struct attribute_group *const *groups; const struct attribute_group *group;
                        struct device_attribute *attr; };
#define PCL_DEV_GROUPS 8
struct device {
    struct device *parent;
    const char *init_name;
    char pcl_name[32];
    const struct bus_type *bus;
    struct device_driver *driver;
    const struct class *class;
    void *driver_data;
    void *platform_data;
    void (*release)(struct device *);
    const struct attribute_group **groups;
    struct kobject kobj;
    struct kref pcl_ref;
    struct list_head pcl_node;         /* the core's list of registered devices */
    struct pcl_groups_ref pcl_attrs[PCL_DEV_GROUPS];
    bool pcl_registered, pcl_initialized;
    struct mutex pcl_lock;
    u64 *dma_mask;
    u64 coherent_dma_mask;
    void *pcl_owner;                   /* the CiukiOS object this device mirrors */
};
struct device_driver {
    const char *name;
    const struct bus_type *bus;
    struct module *owner;
    const struct dev_pm_ops *pm;
    int (*probe)(struct device *);
    int (*remove)(struct device *);
    const struct attribute_group **groups;
    struct list_head pcl_node;
    bool pcl_registered;
};
struct bus_type {
    const char *name;
    const struct attribute_group **dev_groups;
    const struct attribute_group **drv_groups;
    int (*match)(struct device *, const struct device_driver *);
    int (*uevent)(const struct device *, struct kobj_uevent_env *);
    int (*probe)(struct device *);
    void (*remove)(struct device *);
    void (*shutdown)(struct device *);
    const struct dev_pm_ops *pm;
};
struct class {
    const char *name;
    int (*dev_uevent)(const struct device *, struct kobj_uevent_env *);
    void (*dev_release)(struct device *);
    void (*class_release)(const struct class *);
    const struct dev_pm_ops *pm;
};
struct class_interface {
    struct list_head node;
    const struct class *class;
    int (*add_dev)(struct device *);
    void (*remove_dev)(struct device *);
};
struct driver_attribute {
    struct attribute attr;
    ssize_t (*show)(struct device_driver *, char *);
    ssize_t (*store)(struct device_driver *, const char *, size_t);
};
#define DRIVER_ATTR_WO(_name) struct driver_attribute driver_attr_##_name = __ATTR_WO(_name)
#define DRIVER_ATTR_RW(_name) struct driver_attribute driver_attr_##_name = __ATTR_RW(_name)
void pcl_device_initialize(struct device *);
int pcl_device_add(struct device *);
void pcl_device_del(struct device *);
int pcl_device_register(struct device *);
void pcl_device_unregister(struct device *);
struct device *pcl_get_device(struct device *);
void pcl_put_device(struct device *);
int pcl_dev_set_name(struct device *, const char *, ...) __attribute__((format(printf, 2, 3)));
const char *pcl_dev_name(const struct device *);
int pcl_driver_register(struct device_driver *);
void pcl_driver_unregister(struct device_driver *);
int pcl_driver_attach(struct device_driver *);
int pcl_bus_for_each_dev(const struct bus_type *, struct device *, void *, int (*)(struct device *, void *));
int pcl_bus_rescan_devices(const struct bus_type *);
int pcl_device_attach(struct device *);
void pcl_device_release_driver(struct device *);
int pcl_bus_register(const struct bus_type *);
void pcl_bus_unregister(const struct bus_type *);
int pcl_class_register(const struct class *);
void pcl_class_unregister(const struct class *);
int pcl_class_interface_register(struct class_interface *);
void pcl_class_interface_unregister(struct class_interface *);
int pcl_device_create_file(struct device *, const struct device_attribute *);
void pcl_device_remove_file(struct device *, const struct device_attribute *);
int pcl_sysfs_create_group(struct kobject *, const struct attribute_group *);
void pcl_sysfs_remove_group(struct kobject *, const struct attribute_group *);
int pcl_sysfs_create_groups(struct kobject *, const struct attribute_group **);
void pcl_sysfs_remove_groups(struct kobject *, const struct attribute_group **);
int pcl_driver_create_file(struct device_driver *, const struct driver_attribute *);
void pcl_driver_remove_file(struct device_driver *, const struct driver_attribute *);
int pcl_kobject_uevent(struct kobject *, enum kobject_action);
#define device_initialize pcl_device_initialize
#define device_add pcl_device_add
#define device_del pcl_device_del
#define device_register pcl_device_register
#define device_unregister pcl_device_unregister
#define get_device pcl_get_device
#define put_device pcl_put_device
#define dev_set_name pcl_dev_set_name
#define dev_name pcl_dev_name
#define driver_register pcl_driver_register
#define driver_unregister pcl_driver_unregister
#define driver_attach pcl_driver_attach
#define bus_for_each_dev pcl_bus_for_each_dev
#define bus_rescan_devices pcl_bus_rescan_devices
#define device_attach pcl_device_attach
#define device_release_driver pcl_device_release_driver
#define bus_register pcl_bus_register
#define bus_unregister pcl_bus_unregister
#define class_register pcl_class_register
#define class_unregister pcl_class_unregister
#define class_interface_register pcl_class_interface_register
#define class_interface_unregister pcl_class_interface_unregister
#define device_create_file pcl_device_create_file
#define device_remove_file pcl_device_remove_file
#define sysfs_create_group pcl_sysfs_create_group
#define sysfs_remove_group pcl_sysfs_remove_group
#define sysfs_create_groups pcl_sysfs_create_groups
#define sysfs_remove_groups pcl_sysfs_remove_groups
#define sysfs_create_bin_file(k, a) 0
#define sysfs_remove_bin_file(k, a) do { } while (0)
#define driver_create_file pcl_driver_create_file
#define driver_remove_file pcl_driver_remove_file
#define kobject_uevent pcl_kobject_uevent
#define device_lock(d) pcl_mutex_lock(&(d)->pcl_lock)
#define device_unlock(d) pcl_mutex_unlock(&(d)->pcl_lock)
#define device_lock_assert(d) do { (void)(d); } while (0)
#define device_set_wakeup_capable(d, v) do { (void)(d); } while (0)
#define device_is_registered(d) ((d)->pcl_registered)
#define kobj_to_dev(k) container_of(k, struct device, kobj)
#define capable(c) 1
#define CAP_SYS_ADMIN 21
static inline void dev_set_drvdata(struct device *d, void *p) { d->driver_data = p; }
static inline void *dev_get_drvdata(const struct device *d) { return d->driver_data; }
#define to_pci_dev(d) container_of(d, struct pci_dev, dev)

/* ---- include/linux/security.h: no lockdown in CiukiOS (the CIS sysfs
 * write path is not exposed to users; see the design document). ---- */
enum lockdown_reason { LOCKDOWN_NONE, LOCKDOWN_PCMCIA_CIS };
static inline int security_locked_down(enum lockdown_reason r) { (void)r; return 0; }

/* ---- firmware (include/linux/firmware.h): the linux-firmware CIS files
 * built into the kernel (cis_firmware.c, generated by build.py). ---- */
struct firmware { size_t size; const u8 *data; };
int pcl_request_firmware(const struct firmware **, const char *, struct device *);
void pcl_release_firmware(const struct firmware *);
#define request_firmware pcl_request_firmware
#define release_firmware pcl_release_firmware

/* ---- crc32 (include/linux/crc32.h: crc32 is crc32_le) ---- */
u32 pcl_crc32_le(u32 crc, const void *p, size_t len);
#define crc32(seed, data, length) pcl_crc32_le(seed, (const unsigned char *)(data), length)

/* ---- device tables (include/linux/mod_devicetable.h) ---- */
#define PCI_ANY_ID (~0)
struct pci_device_id {
    u32 vendor, device, subvendor, subdevice, class, class_mask;
    unsigned long driver_data;
    u32 override_only;
};
struct pcmcia_device_id {
    u16 match_flags;
    u16 manf_id;
    u16 card_id;
    u8 func_id;
    u8 function;
    u8 device_no;
    u32 prod_id_hash[4];
    const char *prod_id[4];
    unsigned long driver_info;
    char *cisfile;
};
#define PCMCIA_DEV_ID_MATCH_MANF_ID 0x0001
#define PCMCIA_DEV_ID_MATCH_CARD_ID 0x0002
#define PCMCIA_DEV_ID_MATCH_FUNC_ID 0x0004
#define PCMCIA_DEV_ID_MATCH_FUNCTION 0x0008
#define PCMCIA_DEV_ID_MATCH_PROD_ID1 0x0010
#define PCMCIA_DEV_ID_MATCH_PROD_ID2 0x0020
#define PCMCIA_DEV_ID_MATCH_PROD_ID3 0x0040
#define PCMCIA_DEV_ID_MATCH_PROD_ID4 0x0080
#define PCMCIA_DEV_ID_MATCH_DEVICE_NO 0x0100
#define PCMCIA_DEV_ID_MATCH_FAKE_CIS 0x0200
#define PCMCIA_DEV_ID_MATCH_ANONYMOUS 0x0400

/* ---- PCI (include/linux/pci.h, pci_ids.h, uapi pci_regs.h) ---- */
#include "../../../../third_party/linux-pcmcia-6.12/include/uapi/linux/pci_regs.h"
#include "../../../../third_party/linux-pcmcia-6.12/include/linux/pci_ids.h"
#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_STD_NUM_BARS 6
enum {
    PCI_STD_RESOURCES, PCI_STD_RESOURCE_END = 5, PCI_ROM_RESOURCE,
    PCI_BRIDGE_RESOURCES, PCI_BRIDGE_RESOURCE_END = PCI_BRIDGE_RESOURCES + 3,
    PCI_NUM_RESOURCES, DEVICE_COUNT_RESOURCE = PCI_NUM_RESOURCES,
};
#define PCI_BRIDGE_RESOURCE_NUM 4
#define PCI_BRIDGE_IO_WINDOW (PCI_BRIDGE_RESOURCES + 0)
#define PCI_BRIDGE_MEM_WINDOW (PCI_BRIDGE_RESOURCES + 1)
#define PCI_BRIDGE_PREF_MEM_WINDOW (PCI_BRIDGE_RESOURCES + 2)
#define PCI_CB_BRIDGE_IO_0_WINDOW (PCI_BRIDGE_RESOURCES + 0)
#define PCI_CB_BRIDGE_IO_1_WINDOW (PCI_BRIDGE_RESOURCES + 1)
#define PCI_CB_BRIDGE_MEM_0_WINDOW (PCI_BRIDGE_RESOURCES + 2)
#define PCI_CB_BRIDGE_MEM_1_WINDOW (PCI_BRIDGE_RESOURCES + 3)
#define PCI_BUS_NUM_RESOURCES 4
#define PCIBIOS_SUCCESSFUL 0x00
#define PCIBIOS_DEVICE_NOT_FOUND 0x86
#define PCIBIOS_MIN_IO 0x1000          /* arch/x86/include/asm/pci.h */
#define PCIBIOS_MIN_MEM ((unsigned long)pcp_min_mem())
#define PCIBIOS_MIN_CARDBUS_IO 0x4000  /* arch/x86/include/asm/pci.h */
#define CARDBUS_RESERVE_BUSNR 3        /* drivers/pci/probe.c */
struct pci_bus;
struct pci_driver;
struct pci_bus_region { pci_bus_addr_t start, end; };
struct pci_dev {
    struct list_head bus_list;
    struct pci_bus *bus;
    struct pci_bus *subordinate;
    unsigned int devfn;
    unsigned short vendor, device, subsystem_vendor, subsystem_device;
    unsigned int class;
    u8 revision, hdr_type, pin;
    u8 pcie_cap;
    unsigned int irq;
    struct resource resource[DEVICE_COUNT_RESOURCE];
    struct device dev;
    struct pci_driver *driver;
    u64 dma_mask;
    bool is_added, is_busmaster;
    bool pcl_unconfigured;            /* resource assignment failed: report, never activate */
    bool pcl_resume_rebind;           /* this old function was selected by locked PM complete */
    unsigned int transparent:1, multifunction:1;
    /* probe.c pci_read_bridge_windows (round 2: bridges on a card) */
    unsigned int io_window:1, pref_window:1, pref_64_window:1, io_window_1k:1, is_hotplug_bridge:1;
    int enable_cnt;                    /* atomic_t enable_cnt: pci_is_enabled */
    int pcl_inventory;                 /* the registry inventory slot this function mirrors, -1 */
    void *pcl_binding;                 /* the CiukiOS owner told to stop at removal */
    u32 pcl_saved[16];
};
struct pci_bus {
    bool pcl_assign_failed;           /* setup-bus sort allocation failed on this bridge */
    struct list_head node;
    struct pci_bus *parent;
    struct list_head children;
    struct list_head devices;
    struct pci_dev *self;
    struct resource *resource[PCI_BUS_NUM_RESOURCES];
    struct resource busn_res;
    unsigned char number, primary;
    char name[48];
    unsigned short bridge_ctl;
    struct device dev;
    struct device *bridge;             /* the host bridge of a root bus */
    unsigned int is_added:1;
};
/* include/linux/pci.h (v6.12): the one- and two-variable forms of
 * pci_bus_for_each_resource and pci_dev_for_each_resource. */
static inline struct resource *pcl_pci_bus_resource_n(const struct pci_bus *bus, unsigned n)
{ return n < PCI_BUS_NUM_RESOURCES ? bus->resource[n] : 0; }
#define pcl_bus_res_(bus, res) \
    for (unsigned int __b = 0; (res = pcl_pci_bus_resource_n(bus, __b)) || __b < PCI_BRIDGE_RESOURCE_NUM; __b++)
#define pcl_bus_res_1(bus, res, __b) \
    for (__b = 0; (res = pcl_pci_bus_resource_n(bus, __b)) || __b < PCI_BRIDGE_RESOURCE_NUM; __b++)
#define pci_bus_for_each_resource(bus, res, ...) pcl_bus_res_ ## __VA_OPT__(1)(bus, res __VA_OPT__(,) __VA_ARGS__)
#define pcl_dev_res_(dev, res) \
    for (unsigned int __i = 0; __i < PCI_NUM_RESOURCES && (res = &(dev)->resource[__i]); __i++)
#define pcl_dev_res_1(dev, res, __i) \
    for (__i = 0; __i < PCI_NUM_RESOURCES && (res = &(dev)->resource[__i]); __i++)
#define pci_dev_for_each_resource(dev, res, ...) pcl_dev_res_ ## __VA_OPT__(1)(dev, res __VA_OPT__(,) __VA_ARGS__)
struct pci_host_bridge { struct device dev; unsigned int size_windows:1; };
#define to_pci_host_bridge(n) container_of(n, struct pci_host_bridge, dev)
static inline bool pci_is_root_bus(const struct pci_bus *b) { return !b->parent; }
static inline int pci_domain_nr(const struct pci_bus *b) { (void)b; return 0; }
#define pci_is_enabled(d) ((d)->enable_cnt > 0)
#define SZ_1M 0x00100000
#define __ffs(x) ((unsigned long)__builtin_ctzl((unsigned long)(x)))
#ifndef __weak
#define __weak __attribute__((weak))
#endif
#define for_each_pci_bridge(dev, bus) \
    list_for_each_entry(dev, &(bus)->devices, bus_list) if (!pcl_pci_is_bridge(dev)) {} else
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    struct device_driver driver;
};
#define pci_resource_start(dev, bar) ((dev)->resource[(bar)].start)
#define pci_resource_end(dev, bar) ((dev)->resource[(bar)].end)
#define pci_resource_flags(dev, bar) ((dev)->resource[(bar)].flags)
#define pci_resource_len(dev, bar) \
    ((pci_resource_end((dev), (bar)) == 0) ? 0 : (pci_resource_end((dev), (bar)) - pci_resource_start((dev), (bar)) + 1))
static inline void pci_set_drvdata(struct pci_dev *d, void *p) { d->dev.driver_data = p; }
static inline void *pci_get_drvdata(struct pci_dev *d) { return d->dev.driver_data; }
static inline const char *pci_name(const struct pci_dev *d) { return pcl_dev_name(&d->dev); }
static inline bool pcl_pci_is_bridge(const struct pci_dev *d)
{ return d->hdr_type == PCI_HEADER_TYPE_BRIDGE || d->hdr_type == PCI_HEADER_TYPE_CARDBUS; }
#define pci_is_bridge pcl_pci_is_bridge
int pcl_pci_read_config_byte(const struct pci_dev *, int, u8 *);
int pcl_pci_read_config_word(const struct pci_dev *, int, u16 *);
int pcl_pci_read_config_dword(const struct pci_dev *, int, u32 *);
int pcl_pci_write_config_byte(const struct pci_dev *, int, u8);
int pcl_pci_write_config_word(const struct pci_dev *, int, u16);
int pcl_pci_write_config_dword(const struct pci_dev *, int, u32);
int pcl_pci_bus_read_config_dword(struct pci_bus *, unsigned int, int, u32 *);
#define pci_read_config_byte pcl_pci_read_config_byte
#define pci_read_config_word pcl_pci_read_config_word
#define pci_read_config_dword pcl_pci_read_config_dword
#define pci_write_config_byte pcl_pci_write_config_byte
#define pci_write_config_word pcl_pci_write_config_word
#define pci_write_config_dword pcl_pci_write_config_dword
#define pci_bus_read_config_dword pcl_pci_bus_read_config_dword
int pcl_pci_enable_device(struct pci_dev *);
void pcl_pci_disable_device(struct pci_dev *);
int pcl_pci_request_regions(struct pci_dev *, const char *);
void pcl_pci_release_regions(struct pci_dev *);
void pcl_pci_set_master(struct pci_dev *);
int pcl_pci_claim_resource(struct pci_dev *, int);
void pcl_pcibios_resource_to_bus(struct pci_bus *, struct pci_bus_region *, struct resource *);
void pcl_pcibios_bus_to_resource(struct pci_bus *, struct resource *, struct pci_bus_region *);
struct resource *pcl_pci_find_parent_resource(const struct pci_dev *, struct resource *);
int pcl_pci_bus_alloc_resource(struct pci_bus *, struct resource *, resource_size_t, resource_size_t,
                               resource_size_t, unsigned long, resource_alignf, void *);
void pcl_pci_setup_cardbus(struct pci_bus *);
/* round 2: setup-res.c, pci.c and the rest of setup-bus.c below a card */
int pcl_pci_assign_resource(struct pci_dev *, int);
int pcl_pci_reassign_resource(struct pci_dev *, int, resource_size_t, resource_size_t);
const char *pcl_pci_resource_name(struct pci_dev *, unsigned int);
unsigned long pcl_pci_cardbus_resource_alignment(struct resource *);
void pcl_pci_setup_bridge(struct pci_bus *);
void pcl_pcibios_setup_bridge(struct pci_bus *, unsigned long);
resource_size_t pcl_pcibios_window_alignment(struct pci_bus *, unsigned long);
void pcl___pci_bus_size_bridges(struct pci_bus *, struct list_head *);
void pcl___pci_bus_assign_resources(const struct pci_bus *, struct list_head *, struct list_head *);
extern unsigned long pci_hotplug_io_size, pci_hotplug_mmio_size, pci_hotplug_mmio_pref_size;
/* drivers/pci/pci.h pci_resource_alignment (no CONFIG_PCI_IOV) */
static inline resource_size_t pcl_pci_resource_alignment(struct pci_dev *dev, struct resource *res)
{
    if (dev->class >> 8 == PCI_CLASS_BRIDGE_CARDBUS) return pcl_pci_cardbus_resource_alignment(res);
    return resource_alignment(res);
}
void pcl_pci_lock_rescan_remove(void);
void pcl_pci_unlock_rescan_remove(void);
int pcl_pci_scan_slot(struct pci_bus *, int);
void pcl_pci_fixup_cardbus(struct pci_bus *);
int pcl_pci_scan_bridge(struct pci_bus *, struct pci_dev *, int, int);
void pcl_pci_bus_size_bridges(struct pci_bus *);
void pcl_pci_bus_assign_resources(const struct pci_bus *);
void pcl_pci_bus_add_devices(const struct pci_bus *);
void pcl_pci_stop_and_remove_bus_device(struct pci_dev *);
int pcl_pci_set_cacheline_size(struct pci_dev *);
struct pci_dev *pcl_pci_get_slot(struct pci_bus *, unsigned int);
void pcl_pci_dev_put(struct pci_dev *);
int pcl_pci_save_state(struct pci_dev *);
void pcl_pci_restore_state(struct pci_dev *);
#define pci_enable_device pcl_pci_enable_device
#define pci_disable_device pcl_pci_disable_device
#define pci_request_regions pcl_pci_request_regions
#define pci_release_regions pcl_pci_release_regions
#define pci_set_master pcl_pci_set_master
#define pci_claim_resource pcl_pci_claim_resource
#define pcibios_resource_to_bus pcl_pcibios_resource_to_bus
#define pcibios_bus_to_resource pcl_pcibios_bus_to_resource
#define pci_find_parent_resource pcl_pci_find_parent_resource
#define pci_bus_alloc_resource pcl_pci_bus_alloc_resource
#define pci_setup_cardbus pcl_pci_setup_cardbus
#define pci_assign_resource pcl_pci_assign_resource
#define pci_reassign_resource pcl_pci_reassign_resource
#define pci_resource_name pcl_pci_resource_name
#define pci_resource_alignment pcl_pci_resource_alignment
#define pci_cardbus_resource_alignment pcl_pci_cardbus_resource_alignment
#define pci_setup_bridge pcl_pci_setup_bridge
#define pcibios_setup_bridge pcl_pcibios_setup_bridge
#define pcibios_window_alignment pcl_pcibios_window_alignment
#define __pci_bus_size_bridges pcl___pci_bus_size_bridges
#define __pci_bus_assign_resources pcl___pci_bus_assign_resources
#define pci_lock_rescan_remove pcl_pci_lock_rescan_remove
#define pci_unlock_rescan_remove pcl_pci_unlock_rescan_remove
#define pci_scan_slot pcl_pci_scan_slot
#define pci_fixup_cardbus pcl_pci_fixup_cardbus
#define pci_scan_bridge pcl_pci_scan_bridge
#define pci_bus_size_bridges pcl_pci_bus_size_bridges
#define pci_bus_assign_resources pcl_pci_bus_assign_resources
#define pci_bus_add_devices pcl_pci_bus_add_devices
#define pci_stop_and_remove_bus_device pcl_pci_stop_and_remove_bus_device
#define pci_set_cacheline_size pcl_pci_set_cacheline_size
#define pci_get_slot pcl_pci_get_slot
#define pci_dev_put pcl_pci_dev_put
#define pci_save_state pcl_pci_save_state
#define pci_restore_state pcl_pci_restore_state
const struct pci_device_id *pcl_pci_match_id(const struct pci_device_id *, struct pci_dev *);
#define pci_match_id pcl_pci_match_id
int pcl_pci_register_driver(struct pci_driver *);
void pcl_pci_unregister_driver(struct pci_driver *);
#define pci_register_driver pcl_pci_register_driver
#define pci_unregister_driver pcl_pci_unregister_driver
#define module_driver(drv, reg, unreg, ...) \
    int PCL_PASTE(pcl_initcall_, PCL_UNIT)(void); \
    int PCL_PASTE(pcl_initcall_, PCL_UNIT)(void) { return reg(&(drv)); } \
    void PCL_PASTE(pcl_exitcall_, PCL_UNIT)(void); \
    void PCL_PASTE(pcl_exitcall_, PCL_UNIT)(void) { unreg(&(drv)); }
#define module_pci_driver(drv) \
    int PCL_PASTE(pcl_initcall_, PCL_UNIT)(void); \
    int PCL_PASTE(pcl_initcall_, PCL_UNIT)(void) { return pcl_pci_register_driver(&drv); } \
    void PCL_PASTE(pcl_exitcall_, PCL_UNIT)(void); \
    void PCL_PASTE(pcl_exitcall_, PCL_UNIT)(void) { pcl_pci_unregister_driver(&drv); }

/* ---- round 2: the 8250 core serial_cs.c uses (include/linux/serial_core.h
 * v6.12 struct uart_port and UPF_* values, drivers/tty/serial/8250/8250.h
 * struct uart_8250_port, include/linux/serial_8250.h): the port glue
 * serial8250.c hands the UART to the CiukiOS COM driver ---- */
typedef u64 upf_t;
#define UPF_SKIP_TEST ((upf_t)1 << 6)          /* ASYNC_SKIP_TEST */
#define UPF_BUGGY_UART ((upf_t)1 << 14)        /* ASYNC_BUGGY_UART */
#define UPF_SHARE_IRQ ((upf_t)1 << 24)
#define UPF_BOOT_AUTOCONF ((upf_t)1 << 28)
struct uart_port {
    unsigned long iobase;
    unsigned int irq;
    unsigned int uartclk;
    upf_t flags;
    unsigned char iotype;
    unsigned int type;
    struct device *dev;
};
struct uart_8250_port { struct uart_port port; };
int pcl_serial8250_register_8250_port(const struct uart_8250_port *);
void pcl_serial8250_unregister_port(int line);
void pcl_serial8250_suspend_port(int line);
void pcl_serial8250_resume_port(int line);
#define serial8250_register_8250_port pcl_serial8250_register_8250_port
#define serial8250_unregister_port pcl_serial8250_unregister_port
#define serial8250_suspend_port pcl_serial8250_suspend_port
#define serial8250_resume_port pcl_serial8250_resume_port

/* ---- DMA, netdevice stubs needed by the core headers only ---- */
#define DMA_BIT_MASK(n) (((n) == 64) ? ~0ULL : ((1ULL << (n)) - 1))

/* ---- the CiukiOS side of the port (linux_core.c, pci_core.c) ---- */
/* Bring the core up in Linux's initcall order and register the yenta
 * driver; then pcl_pci_probe_bridges binds every CardBus bridge. */
int pcmcia_core_start(void);
int pcl_pci_enumerate(void);
struct device_attribute *pcl_sysfs_find(struct device *, const char *);
/* kernel/irq/pm.c suspend_device_irqs / resume_device_irqs for the port's
 * handlers (round 2): while suspended no port handler runs. */
void pcl_suspend_device_irqs(void);
void pcl_resume_device_irqs(void);
struct pci_dev *pcl_pci_bridge_add(unsigned bus, unsigned devfn);
int pcl_pci_driver_bind(struct pci_driver *, struct pci_dev *);
void pcl_dev_init_name(struct device *);
void pcl_socket_resume_complete(struct device *);

#endif
