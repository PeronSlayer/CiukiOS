/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbhid: the Linux kernel services that the unmodified Linux v6.12 HID
 * core (drivers/hid/hid-core.c) and HID input mapping (drivers/hid/hid-input.c)
 * call. Every <linux/...>, <asm/...> header those files include resolves to a
 * one-line header in this directory that includes this file, except the
 * vendored upstream headers in third_party/linux-hid/include (linux/hid.h,
 * linux/hid-debug.h, linux/hidraw.h, linux/hiddev.h, linux/hid_bpf.h,
 * linux/input.h, uapi/linux/{hid,hidraw,hiddev,input,input-event-codes}.h).
 *
 * The implementations live in ../linux_port.c. Semantics follow the Linux
 * v6.12 originals named next to each declaration; where CiukiOS differs the
 * difference is stated here and in docs/validation/fx-usbhid.md:
 *  - memory comes from ciuki_hid_platform_alloc (the kernel heap up to its
 *    2040-byte class, whole pages above it), with a size header for krealloc;
 *  - locks, semaphores and wait queues are no-ops: one USB worker owns each
 *    HID device and calls the core from one thread at a time;
 *  - work items run synchronously when scheduled (the LED worker);
 *  - the driver model (bus, sysfs, uevent, module) is declared so the
 *    unmodified files compile; the port never registers a bus or a driver
 *    and the stubs that would be reached refuse with -ENODEV.
 * Freestanding: only compiler headers; never the host or kernel libc. */
#ifndef CIUKI_HID_LINUX_H
#define CIUKI_HID_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1  /* uapi headers: kernel view */
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>

/* ---- linux/types.h, linux/compiler.h ------------------------------------ */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef u16 __le16; typedef u32 __le32; typedef u16 __be16; typedef u32 __be32;
typedef long ssize_t;
typedef long off_t;
typedef long long loff_t;
typedef unsigned long kernel_ulong_t;
typedef unsigned long __kernel_ulong_t;
typedef long __kernel_long_t;
typedef unsigned int gfp_t;
typedef s64 ktime_t;
typedef int pid_t;
typedef unsigned short umode_t;
typedef struct { int counter; } atomic_t;
#define __bitwise
#define __force
#define __iomem
#define __user
#define __rcu
#define __init
#define __exit
#define __initdata
#define __must_check
#define __printf(a, b) __attribute__((format(printf, a, b)))
#define __always_unused __attribute__((unused))
#define __maybe_unused __attribute__((unused))
#define __packed __attribute__((packed))
#define __counted_by(m)
#define __aligned(x) __attribute__((aligned(x)))
#define __weak __attribute__((weak))
#define __always_inline inline __attribute__((always_inline))
#define noinline __attribute__((noinline))
#define fallthrough __attribute__((fallthrough))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v) (*(volatile __typeof__(x) *)&(x) = (v))
#define barrier() __asm__ volatile("" ::: "memory")
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BITS_PER_LONG (__SIZEOF_LONG__ * 8)
#define __BITS_PER_LONG (__SIZEOF_LONG__ * 8)
#define BITS_PER_BYTE 8
#define BIT(n) (1UL << (n))
#define BIT_MASK(n) (1UL << ((n) % BITS_PER_LONG))
#define BIT_WORD(n) ((n) / BITS_PER_LONG)
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define BITS_TO_LONGS(n) DIV_ROUND_UP(n, BITS_PER_LONG)
#define DECLARE_BITMAP(name, bits) unsigned long name[BITS_TO_LONGS(bits)]
#define DIV_ROUND_CLOSEST(x, d) ({ __typeof__(x) __x = (x); __typeof__(d) __d = (d); \
    (((__typeof__(x))-1) > 0 || ((__typeof__(d))-1) > 0 || (((__x) > 0) == ((__d) > 0))) ? \
    (((__x) + ((__d) / 2)) / (__d)) : (((__x) - ((__d) / 2)) / (__d)); })
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define clamp_t(t, v, lo, hi) min_t(t, max_t(t, v, lo), hi)
#define clamp_val(v, lo, hi) clamp_t(__typeof__(v), v, lo, hi)
#define abs(x) ({ __typeof__(x) __a = (x); __a < 0 ? -__a : __a; })
#define U8_MAX 0xffu
#define U16_MAX 0xffffu
#define U32_MAX 0xffffffffu
#define S32_MAX INT32_MAX
#define S32_MIN INT32_MIN
static inline size_t array_size(size_t a, size_t b)
{ return b && a > SIZE_MAX / b ? SIZE_MAX : a * b; }
static inline size_t array3_size(size_t a, size_t b, size_t c)
{ return array_size(array_size(a, b), c); }
#define struct_size(p, member, n) (sizeof(*(p)) + array_size(n, sizeof(*(p)->member)))
#define IS_ENABLED(option) __ciuki_is_enabled_##option
#define IS_BUILTIN(option) __ciuki_is_enabled_##option
#define IS_REACHABLE(option) __ciuki_is_enabled_##option
#define __ciuki_is_enabled_CONFIG_HID_BATTERY_STRENGTH 0
#define __ciuki_is_enabled_CONFIG_HIDRAW 0
#define __ciuki_is_enabled_CONFIG_USB_HIDDEV 0
#define __ciuki_is_enabled_CONFIG_DEBUG_FS 0
#define __ciuki_is_enabled_CONFIG_HID_BPF 0
#define __ciuki_is_enabled_CONFIG_PM 0
#define __ciuki_is_enabled_CONFIG_HID_KUNIT_TEST 0
#define __ciuki_is_enabled_CONFIG_INPUT_FF_MEMLESS 0
#define __ciuki_is_enabled_CONFIG_HID_GENERIC 1
#define CIUKI_HID_PORT 1
/* CONFIG_HID_BATTERY_STRENGTH, CONFIG_HIDRAW, CONFIG_DEBUG_FS, CONFIG_HID_BPF,
 * CONFIG_PM, CONFIG_HID_KUNIT_TEST, MODULE stay undefined. */

/* ---- errno ------------------------------------------------------------- */
#define EPERM 1
#define ENOENT 2
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define EAGAIN 11
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define ENODEV 19
#define EINVAL 22
#define ENOSPC 28
#define ERANGE 34
#define ENOSYS 38
#define ENODATA 61
#define EOVERFLOW 75
#define EOPNOTSUPP 95
#define ESHUTDOWN 108
#define EPROBE_DEFER 517
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) ((unsigned long)(x) >= (unsigned long)-MAX_ERRNO)
static inline void *ERR_PTR(long e) { return (void *)e; }
static inline long PTR_ERR(const void *p) { return (long)p; }
static inline bool IS_ERR(const void *p) { return IS_ERR_VALUE((unsigned long)p); }
static inline bool IS_ERR_OR_NULL(const void *p) { return !p || IS_ERR(p); }

/* ---- string ------------------------------------------------------------- */
/* memcpy/memmove/memset/memcmp/strlen come from the kernel library; the rest
 * are the port's own (linux_port.c), renamed so they never clash with the
 * kernel's or a host libc's. */
void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
#define strcmp hidport_strcmp
#define strncmp hidport_strncmp
#define strrchr hidport_strrchr
#define strchr hidport_strchr
#define snprintf hidport_snprintf
#define sprintf hidport_sprintf
#define scnprintf hidport_scnprintf
#define sscanf hidport_sscanf
#define strscpy hidport_strscpy
#define kasprintf hidport_kasprintf
#define printk hidport_printk
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strrchr(const char *, int);
char *strchr(const char *, int);
int hidport_vsnprintf(char *, size_t, const char *, va_list);
int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int sprintf(char *, const char *, ...) __attribute__((format(printf, 2, 3)));
int scnprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int sscanf(const char *, const char *, ...);
ssize_t strscpy(char *, const char *, size_t);

/* ---- printk, dev_printk, hid_printk ------------------------------------- */
#define KERN_EMERG "0"
#define KERN_ALERT "1"
#define KERN_CRIT "2"
#define KERN_ERR "3"
#define KERN_WARNING "4"
#define KERN_NOTICE "5"
#define KERN_INFO "6"
#define KERN_DEBUG "7"
#define KERN_CONT ""
int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
struct device;
void hidport_dev_printk(const struct device *, const char *level, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
#define dev_emerg(d, ...) hidport_dev_printk((d), "emerg", __VA_ARGS__)
#define dev_crit(d, ...) hidport_dev_printk((d), "crit", __VA_ARGS__)
#define dev_alert(d, ...) hidport_dev_printk((d), "alert", __VA_ARGS__)
#define dev_err(d, ...) hidport_dev_printk((d), "err", __VA_ARGS__)
#define dev_warn(d, ...) hidport_dev_printk((d), "warn", __VA_ARGS__)
#define dev_notice(d, ...) hidport_dev_printk((d), "notice", __VA_ARGS__)
#define dev_info(d, ...) hidport_dev_printk((d), "info", __VA_ARGS__)
#define dev_dbg(d, ...) do { (void)(d); } while (0)
#define dev_vdbg(d, ...) do { (void)(d); } while (0)
#define dev_err_once dev_err
#define dev_warn_once dev_warn
#define dev_warn_ratelimited dev_warn
#define dev_err_ratelimited dev_err
#define pr_info(...) printk(__VA_ARGS__)
#define pr_err(...) printk(__VA_ARGS__)
#define pr_warn(...) printk(__VA_ARGS__)
#define pr_notice(...) printk(__VA_ARGS__)
#define pr_debug(...) do { } while (0)
#define pr_err_once(...) printk(__VA_ARGS__)
#define pr_warn_ratelimited(...) printk(__VA_ARGS__)
#define pr_err_ratelimited(...) printk(__VA_ARGS__)
#define pr_warn_once(...) printk(__VA_ARGS__)
#define printk_once(...) printk(__VA_ARGS__)
#define printk_ratelimited(...) printk(__VA_ARGS__)
#define WARN_ON(c) ({ int __w = !!(c); if (__w) printk("hid: WARN_ON(%s)\n", #c); __w; })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define WARN(c, ...) ({ int __w = !!(c); if (__w) printk(__VA_ARGS__); __w; })
#define WARN_ONCE(c, ...) WARN(c, __VA_ARGS__)
#define BUG_ON(c) do { if (c) hidport_bug(#c); } while (0)
#define BUILD_BUG_ON(c) _Static_assert(!(c), #c)
void hidport_bug(const char *);

/* ---- linux/list.h ------------------------------------------------------- */
struct list_head { struct list_head *next, *prev; };
struct hlist_node { struct hlist_node *next, **pprev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l; l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; prev->next = n; }
static inline void list_add(struct list_head *n, struct list_head *h) { __list_add(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { __list_add(n, h->prev, h); }
static inline void list_del(struct list_head *e)
{ e->next->prev = e->prev; e->prev->next = e->next; e->next = e->prev = 0; }
static inline void list_del_init(struct list_head *e)
{ e->next->prev = e->prev; e->prev->next = e->next; INIT_LIST_HEAD(e); }
static inline int list_empty(const struct list_head *h) { return h->next == h; }
static inline void list_replace(struct list_head *o, struct list_head *n)
{ n->next = o->next; n->next->prev = n; n->prev = o->prev; n->prev->next = n; }
static inline int list_is_last(const struct list_head *e, const struct list_head *h) { return e->next == h; }
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_last_entry(ptr, type, member) list_entry((ptr)->prev, type, member)
#define list_first_entry_or_null(ptr, type, member) (list_empty(ptr) ? NULL : list_first_entry(ptr, type, member))
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_entry_is_head(pos, head, member) (&(pos)->member == (head))
#define list_for_each(pos, head) for (pos = (head)->next; pos != (head); pos = pos->next)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member); !list_entry_is_head(pos, head, member); \
         pos = list_next_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member), n = list_next_entry(pos, member); \
         !list_entry_is_head(pos, head, member); pos = n, n = list_next_entry(n, member))
#define list_for_each_entry_rcu(pos, head, member, ...) list_for_each_entry(pos, head, member)
#define list_add_rcu list_add
#define list_add_tail_rcu list_add_tail
#define list_del_rcu list_del

/* ---- linux/bitops.h, linux/bitmap.h ------------------------------------- */
static inline void set_bit(unsigned nr, volatile unsigned long *a) { a[BIT_WORD(nr)] |= BIT_MASK(nr); }
static inline void clear_bit(unsigned nr, volatile unsigned long *a) { a[BIT_WORD(nr)] &= ~BIT_MASK(nr); }
static inline void __set_bit(unsigned nr, volatile unsigned long *a) { set_bit(nr, a); }
static inline void __clear_bit(unsigned nr, volatile unsigned long *a) { clear_bit(nr, a); }
static inline bool test_bit(unsigned nr, const volatile unsigned long *a) { return (a[BIT_WORD(nr)] >> (nr % BITS_PER_LONG)) & 1; }
static inline bool test_and_set_bit(unsigned nr, volatile unsigned long *a)
{ bool o = test_bit(nr, a); set_bit(nr, a); return o; }
static inline bool test_and_clear_bit(unsigned nr, volatile unsigned long *a)
{ bool o = test_bit(nr, a); clear_bit(nr, a); return o; }
#define __test_and_set_bit test_and_set_bit
#define __test_and_clear_bit test_and_clear_bit
static inline void __assign_bit(unsigned nr, volatile unsigned long *a, bool v) { if (v) set_bit(nr, a); else clear_bit(nr, a); }
unsigned long find_next_bit(const unsigned long *, unsigned long size, unsigned long offset);
unsigned long find_next_zero_bit(const unsigned long *, unsigned long size, unsigned long offset);
#define find_first_bit(a, s) find_next_bit(a, s, 0)
#define find_first_zero_bit(a, s) find_next_zero_bit(a, s, 0)
#define for_each_set_bit(bit, addr, size) \
    for ((bit) = find_next_bit((addr), (size), 0); (bit) < (size); (bit) = find_next_bit((addr), (size), (bit) + 1))
static inline int hweight32(u32 w) { return __builtin_popcount(w); }
static inline int hweight8(u8 w) { return __builtin_popcount(w); }
static inline int fls(unsigned x) { return x ? 32 - __builtin_clz(x) : 0; }
static inline int ffs(int x) { return __builtin_ffs(x); }
static inline unsigned long __ffs(unsigned long x) { return __builtin_ctzl(x); }
static inline s32 sign_extend32(u32 value, int index)
{ u8 shift = 31 - index; return (s32)(value << shift) >> shift; }
static inline void bitmap_zero(unsigned long *d, unsigned bits) { memset(d, 0, BITS_TO_LONGS(bits) * sizeof(long)); }
static inline void bitmap_fill(unsigned long *d, unsigned bits) { memset(d, 0xff, BITS_TO_LONGS(bits) * sizeof(long)); }
static inline bool bitmap_empty(const unsigned long *s, unsigned bits)
{ for (unsigned i = 0; i < bits; i++) if (test_bit(i, s)) return false; return true; }
#define GENMASK(h, l) (((~0UL) - (1UL << (l)) + 1) & (~0UL >> (BITS_PER_LONG - 1 - (h))))

/* ---- linux/overflow.h, linux/nospec.h ----------------------------------- */
#define check_mul_overflow(a, b, d) __builtin_mul_overflow(a, b, d)
#define check_add_overflow(a, b, d) __builtin_add_overflow(a, b, d)
#define array_index_nospec(index, size) (index)

/* ---- byte order, unaligned (i686: little endian) ------------------------ */
#define __LITTLE_ENDIAN_BITFIELD 1
#define le16_to_cpu(x) ((u16)(x))
#define le32_to_cpu(x) ((u32)(x))
#define cpu_to_le16(x) ((u16)(x))
#define cpu_to_le32(x) ((u32)(x))
#define be16_to_cpu(x) __builtin_bswap16(x)
#define be32_to_cpu(x) __builtin_bswap32(x)
#define cpu_to_be16(x) __builtin_bswap16(x)
#define cpu_to_be32(x) __builtin_bswap32(x)
static inline u16 get_unaligned_le16(const void *p) { const u8 *b = p; return (u16)(b[0] | b[1] << 8); }
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24; }
static inline u64 get_unaligned_le64(const void *p) { return get_unaligned_le32(p) | (u64)get_unaligned_le32((const u8 *)p + 4) << 32; }
static inline void put_unaligned_le16(u16 v, void *p) { u8 *b = p; b[0] = (u8)v; b[1] = (u8)(v >> 8); }
static inline void put_unaligned_le32(u32 v, void *p) { u8 *b = p; b[0] = (u8)v; b[1] = (u8)(v >> 8); b[2] = (u8)(v >> 16); b[3] = (u8)(v >> 24); }

/* ---- linux/slab.h, linux/vmalloc.h: the platform allocator ------------- */
#define GFP_KERNEL 0u
#define GFP_ATOMIC 1u
#define GFP_NOIO 2u
#define GFP_NOWAIT 3u
#define __GFP_ZERO 0x100u
#define __GFP_NOWARN 0x200u
#define kmalloc hidport_kmalloc
#define kzalloc hidport_kzalloc
#define kcalloc hidport_kcalloc
#define kmalloc_array hidport_kmalloc_array
#define krealloc hidport_krealloc
#define kmemdup hidport_kmemdup
#define kfree hidport_kfree
void *kmalloc(size_t, gfp_t);
void *kzalloc(size_t, gfp_t);
void *kcalloc(size_t, size_t, gfp_t);
void *kmalloc_array(size_t, size_t, gfp_t);
void *krealloc(const void *, size_t, gfp_t);
void *kmemdup(const void *, size_t, gfp_t);
char *kasprintf(gfp_t, const char *, ...) __attribute__((format(printf, 2, 3)));
void kfree(const void *);
#define kvzalloc(n, g) kzalloc(n, g)
#define kvmalloc(n, g) kmalloc(n, g)
#define kvcalloc(n, s, g) kcalloc(n, s, g)
#define kvfree(p) kfree(p)
#define vmalloc(n) kmalloc(n, GFP_KERNEL)
#define vzalloc(n) kzalloc(n, GFP_KERNEL)
#define vfree(p) kfree(p)
#define kfree_const(p) kfree(p)
#define kstrdup(s, g) ((char *)kmemdup(s, strlen(s) + 1, g))

/* ---- atomics, locking, sleeping (one worker thread per device) ---------- */
#define ATOMIC_INIT(i) { (i) }
static inline int atomic_read(const atomic_t *v) { return v->counter; }
static inline void atomic_set(atomic_t *v, int i) { v->counter = i; }
static inline void atomic_inc(atomic_t *v) { v->counter++; }
static inline void atomic_dec(atomic_t *v) { v->counter--; }
static inline int atomic_inc_return(atomic_t *v) { return ++v->counter; }
static inline int atomic_dec_return(atomic_t *v) { return --v->counter; }
static inline bool atomic_dec_and_test(atomic_t *v) { return --v->counter == 0; }
typedef struct { int unused; } spinlock_t;
typedef struct { int unused; } raw_spinlock_t;
#define DEFINE_SPINLOCK(x) spinlock_t x
#define spin_lock_init(l) ((void)(l))
#define spin_lock(l) ((void)(l))
#define spin_unlock(l) ((void)(l))
#define spin_lock_irq(l) ((void)(l))
#define spin_unlock_irq(l) ((void)(l))
#define spin_lock_irqsave(l, f) do { (void)(l); (f) = 0; } while (0)
#define spin_unlock_irqrestore(l, f) do { (void)(l); (void)(f); } while (0)
#define spin_lock_bh(l) ((void)(l))
#define spin_unlock_bh(l) ((void)(l))
struct mutex { int unused; };
struct lock_class_key { int unused; };
#define DEFINE_MUTEX(m) struct mutex m
#define mutex_init(m) ((void)(m))
#define mutex_lock(m) ((void)(m))
#define mutex_unlock(m) ((void)(m))
#define mutex_lock_interruptible(m) ({ (void)(m); 0; })
#define mutex_trylock(m) ({ (void)(m); 1; })
#define mutex_lock_killable(m) ({ (void)(m); 0; })
#define mutex_destroy(m) ((void)(m))
#define lockdep_assert_held(m) ((void)(m))
#define guard(t) (void)
struct semaphore { int count; };
#define sema_init(s, v) ((s)->count = (v))
#define down(s) ((void)(s))
#define up(s) ((void)(s))
#define down_trylock(s) ({ (void)(s); 0; })
#define down_interruptible(s) ({ (void)(s); 0; })
typedef struct { int unused; } wait_queue_head_t;
#define init_waitqueue_head(w) ((void)(w))
#define wake_up(w) ((void)(w))
#define wake_up_interruptible(w) ((void)(w))
#define wake_up_all(w) ((void)(w))
#define might_sleep() do { } while (0)
#define in_interrupt() 0
#define synchronize_rcu() do { } while (0)
#define rcu_read_lock() do { } while (0)
#define rcu_read_unlock() do { } while (0)
#define rcu_dereference(p) (p)
#define rcu_assign_pointer(p, v) ((p) = (v))
#define RCU_INIT_POINTER(p, v) ((p) = (v))
#define smp_wmb() barrier()
#define smp_rmb() barrier()
#define smp_mb() barrier()
struct srcu_struct { int unused; };
void msleep(unsigned int);
#define usleep_range(a, b) msleep(((a) + 999) / 1000)

/* ---- time ------------------------------------------------------------- */
#define HZ 1000
extern unsigned long jiffies;
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define msecs_to_jiffies(m) ((unsigned long)(m))
#define NSEC_PER_MSEC 1000000LL
ktime_t ktime_get_coarse(void);
ktime_t ktime_get(void);
static inline ktime_t ktime_add_ms(ktime_t t, u64 ms) { return t + (ktime_t)ms * NSEC_PER_MSEC; }
static inline bool ktime_after(ktime_t a, ktime_t b) { return a > b; }
static inline bool ktime_before(ktime_t a, ktime_t b) { return a < b; }
static inline s64 ktime_ms_delta(ktime_t a, ktime_t b) { return (a - b) / NSEC_PER_MSEC; }
struct timespec64 { s64 tv_sec; long tv_nsec; };
struct timer_list { void (*function)(struct timer_list *); unsigned long expires; };
#define timer_setup(t, f, flags) ((t)->function = (f))
#define mod_timer(t, e) ((t)->expires = (e), 0)
#define del_timer(t) ((void)(t), 0)
#define del_timer_sync(t) ((void)(t), 0)
#define timer_shutdown_sync(t) ((void)(t), 0)
#define from_timer(var, t, field) container_of(t, __typeof__(*var), field)

/* ---- work queues: run synchronously ------------------------------------- */
struct work_struct;
typedef void (*work_func_t)(struct work_struct *);
struct work_struct { work_func_t func; };
struct delayed_work { struct work_struct work; struct timer_list timer; };
#define INIT_WORK(w, f) ((w)->func = (f))
#define INIT_DELAYED_WORK(w, f) ((w)->work.func = (f))
static inline bool schedule_work(struct work_struct *w) { if (w->func) w->func(w); return true; }
static inline bool cancel_work_sync(struct work_struct *w) { (void)w; return false; }
static inline bool cancel_delayed_work_sync(struct delayed_work *w) { (void)w; return false; }
#define to_delayed_work(w) container_of(w, struct delayed_work, work)

/* ---- kref ------------------------------------------------------------- */
struct kref { atomic_t refcount; };
static inline void kref_init(struct kref *k) { k->refcount.counter = 1; }
static inline void kref_get(struct kref *k) { k->refcount.counter++; }
static inline int kref_put(struct kref *k, void (*release)(struct kref *))
{ if (--k->refcount.counter == 0) { release(k); return 1; } return 0; }

/* ---- module, init, params, exports ------------------------------------- */
struct module;
#define THIS_MODULE ((struct module *)0)
#define KBUILD_MODNAME "hid"
#define MODULE_LICENSE(x)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_DEVICE_TABLE(t, n)
#define MODULE_PARM_DESC(n, d)
#define MODULE_IMPORT_NS(n)
#define module_param(n, t, p)
#define module_param_named(n, v, t, p)
#define module_param_cb(n, o, a, p)
#define EXPORT_SYMBOL(s)
#define EXPORT_SYMBOL_GPL(s)
#define EXPORT_SYMBOL_NS_GPL(s, n)
#define module_init(f)
#define module_exit(f)
#define subsys_initcall(f)
#define late_initcall(f)
/* module_driver: the port's probe path reaches the driver through this
 * accessor (linux_port.c); nothing is registered on a bus. */
#define module_driver(__driver, __register, __unregister, ...) \
    void *hidport_module_driver_##__driver(void) { return &(__driver); }
int request_module(const char *, ...);
static inline bool try_module_get(struct module *m) { (void)m; return true; }
static inline void module_put(struct module *m) { (void)m; }

/* ---- the driver model (declared; never registered) ---------------------- */
struct kobject { const char *name; };
struct attribute { const char *name; umode_t mode; };
struct attribute_group { const char *name; struct attribute **attrs; struct bin_attribute **bin_attrs;
    umode_t (*is_visible)(struct kobject *, struct attribute *, int); };
struct file;
struct bin_attribute { struct attribute attr; size_t size;
    ssize_t (*read)(struct file *, struct kobject *, struct bin_attribute *, char *, loff_t, size_t); };
struct device;
struct device_attribute { struct attribute attr;
    ssize_t (*show)(struct device *, struct device_attribute *, char *);
    ssize_t (*store)(struct device *, struct device_attribute *, const char *, size_t); };
#define __ATTR_RO(n) { .attr = { .name = #n, .mode = 0444 }, .show = n##_show }
#define __ATTR(n, m, s, st) { .attr = { .name = #n, .mode = m }, .show = s, .store = st }
#define DEVICE_ATTR(n, m, s, st) struct device_attribute dev_attr_##n = __ATTR(n, m, s, st)
#define DEVICE_ATTR_RO(n) struct device_attribute dev_attr_##n = __ATTR_RO(n)
#define BIN_ATTR_RO(n, sz) struct bin_attribute bin_attr_##n = { .attr = { .name = #n, .mode = 0444 }, .size = sz, .read = n##_read }
#define S_IRUGO 0444
#define S_IWUSR 0200
#define __ATTRIBUTE_GROUPS(n) static const struct attribute_group *n##_groups[] = { &n##_group, NULL }
#define ATTRIBUTE_GROUPS(n) \
    static const struct attribute_group n##_group = { .attrs = n##_attrs }; \
    static const struct attribute_group *n##_groups[] = { &n##_group, NULL }
struct kobj_uevent_env { char buf[1]; };
int add_uevent_var(struct kobj_uevent_env *, const char *, ...);
struct device_driver;
struct bus_type {
    const char *name;
    const struct attribute_group **dev_groups, **drv_groups;
    int (*match)(struct device *, const struct device_driver *);
    int (*uevent)(const struct device *, struct kobj_uevent_env *);
    int (*probe)(struct device *);
    void (*remove)(struct device *);
};
struct driver_attribute { struct attribute attr;
    ssize_t (*show)(struct device_driver *, char *);
    ssize_t (*store)(struct device_driver *, const char *, size_t); };
#define DRIVER_ATTR_WO(n) struct driver_attribute driver_attr_##n = { .attr = { .name = #n, .mode = 0200 }, .store = n##_store }
struct device_driver { const char *name; const struct bus_type *bus; struct module *owner;
    const char *mod_name; const struct attribute_group **groups; const struct attribute_group **dev_groups; };
struct device_type { const char *name; };
struct dev_pm_info { int unused; };
typedef struct pm_message { int event; } pm_message_t;
struct device {
    struct device *parent;
    struct kobject kobj;
    const char *init_name;
    const struct device_type *type;
    const struct bus_type *bus;
    struct device_driver *driver;
    void *driver_data;
    const struct attribute_group **groups;
    void (*release)(struct device *);
    char ciuki_name[40];
    struct dev_pm_info power;
};
static inline const char *dev_name(const struct device *d) { return d->ciuki_name[0] ? d->ciuki_name : "hid"; }
int dev_set_name(struct device *, const char *, ...) __attribute__((format(printf, 2, 3)));
static inline void *dev_get_drvdata(const struct device *d) { return d->driver_data; }
static inline void dev_set_drvdata(struct device *d, void *p) { d->driver_data = p; }
void device_initialize(struct device *);
int device_add(struct device *);
void device_del(struct device *);
void put_device(struct device *);
struct device *get_device(struct device *);
int device_create_file(struct device *, const struct device_attribute *);
void device_remove_file(struct device *, const struct device_attribute *);
int device_reprobe(struct device *);
static inline void device_enable_async_suspend(struct device *d) { (void)d; }
static inline bool device_is_registered(struct device *d) { (void)d; return false; }
static inline bool device_may_wakeup(struct device *d) { (void)d; return false; }
void *devres_open_group(struct device *, void *, gfp_t);
void devres_release_group(struct device *, void *);
void devres_close_group(struct device *, void *);
int bus_register(const struct bus_type *);
void bus_unregister(const struct bus_type *);
int bus_for_each_dev(const struct bus_type *, struct device *, void *, int (*)(struct device *, void *));
int bus_for_each_drv(const struct bus_type *, struct device_driver *, void *, int (*)(struct device_driver *, void *));
int bus_rescan_devices(const struct bus_type *);
int driver_register(struct device_driver *);
void driver_unregister(struct device_driver *);
int driver_attach(struct device_driver *);
int driver_create_file(struct device_driver *, const struct driver_attribute *);
void driver_remove_file(struct device_driver *, const struct driver_attribute *);
#define to_dev(k) container_of(k, struct device, kobj)
#define kobj_to_dev(k) container_of(k, struct device, kobj)

/* ---- linux/mod_devicetable.h (the two tables the HID files read) -------- */
#define HID_ANY_ID (~0)
#define HID_BUS_ANY 0xffff
#define HID_GROUP_ANY 0x0000
struct hid_device_id { __u16 bus; __u16 group; __u32 vendor; __u32 product; kernel_ulong_t driver_data; };
#define ACPI_ID_LEN 16
struct acpi_device_id { __u8 id[ACPI_ID_LEN]; kernel_ulong_t driver_data; __u32 cls; __u32 cls_msk; };
#define INPUT_DEVICE_ID_EV_MAX 0x1f
#define INPUT_DEVICE_ID_KEY_MIN_INTERESTING 0x71
#define INPUT_DEVICE_ID_KEY_MAX 0x2ff
#define INPUT_DEVICE_ID_REL_MAX 0x0f
#define INPUT_DEVICE_ID_ABS_MAX 0x3f
#define INPUT_DEVICE_ID_MSC_MAX 0x07
#define INPUT_DEVICE_ID_LED_MAX 0x0f
#define INPUT_DEVICE_ID_SND_MAX 0x07
#define INPUT_DEVICE_ID_FF_MAX 0x7f
#define INPUT_DEVICE_ID_SW_MAX 0x10
#define INPUT_DEVICE_ID_PROP_MAX 0x1f
struct input_device_id {
    kernel_ulong_t flags; __u16 bustype, vendor, product, version;
    kernel_ulong_t evbit[INPUT_DEVICE_ID_EV_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t keybit[INPUT_DEVICE_ID_KEY_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t relbit[INPUT_DEVICE_ID_REL_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t absbit[INPUT_DEVICE_ID_ABS_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t mscbit[INPUT_DEVICE_ID_MSC_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t ledbit[INPUT_DEVICE_ID_LED_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t sndbit[INPUT_DEVICE_ID_SND_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t ffbit[INPUT_DEVICE_ID_FF_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t swbit[INPUT_DEVICE_ID_SW_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t propbit[INPUT_DEVICE_ID_PROP_MAX / BITS_PER_LONG + 1];
    kernel_ulong_t driver_info;
};

/* ---- linux/power_supply.h (HID battery strength is not configured) ------ */
struct power_supply;
struct power_supply_desc;
struct power_supply_config;
union power_supply_propval { int intval; const char *strval; };
enum power_supply_property { POWER_SUPPLY_PROP_STATUS = 0 };
enum power_supply_type { POWER_SUPPLY_TYPE_UNKNOWN = 0, POWER_SUPPLY_TYPE_BATTERY };
#define POWER_SUPPLY_STATUS_UNKNOWN 0

/* ---- linux/kfifo.h, debugfs (hid-debug.h without CONFIG_DEBUG_FS) ------- */
struct dentry;
struct seq_file;

/* ---- ioctl numbers (uapi hidraw/hiddev) --------------------------------- */
#define _IOC(dir, type, nr, size) (((dir) << 30) | ((type) << 8) | (nr) | ((size) << 16))
#define _IO(t, n) _IOC(0u, (t), (n), 0u)
#define _IOR(t, n, s) _IOC(2u, (t), (n), sizeof(s))
#define _IOW(t, n, s) _IOC(1u, (t), (n), sizeof(s))
#define _IOWR(t, n, s) _IOC(3u, (t), (n), sizeof(s))
#define _IOC_READ 2u
#define _IOC_WRITE 1u

/* ---- input core: provided by the port (linux_port.c) ------------------- */
#define BUS_USB 0x03

/* ---- misc ------------------------------------------------------------- */
struct task_struct { char comm[16]; };
extern struct task_struct hidport_current;
#define current (&hidport_current)
#define current_comm() "hid"
#define capable(c) 1
#define CAP_SYS_ADMIN 21
#define PAGE_SIZE 4096u
#define kstrtouint(s, b, r) hidport_kstrtouint(s, b, r)
int hidport_kstrtouint(const char *, unsigned, unsigned *);
struct ida { int next; };
#define DEFINE_IDA(n) struct ida n
#endif
