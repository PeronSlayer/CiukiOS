/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: the Linux kernel services that the unmodified Linux
 * v3.3 nouveau DRM units (drivers/gpu/drm/nouveau, the NV04-NV2x 3D path),
 * TTM (drivers/gpu/drm/ttm), drm_gem.c, drm_mm.c, drm_hashtab.c,
 * drm_global.c and lib/rbtree.c call. Every <linux/...>, <asm/...> and
 * DRM core header those files include resolves to a one-line header in this
 * directory that includes this file, except the vendored upstream headers
 * (third_party/linux-nouveau-3.3/include). Semantics follow Linux v3.3; each
 * difference is stated next to the item and in docs/validation/fx-mesanv.md.
 *
 * Execution model: one port operation runs at a time under the render3d
 * service reservation (the display worker's poll, or since fx-q3cpu round 4
 * a CONTROL in the calling thread; or a host test), so spinlocks, mutexes
 * and RCU are bookkeeping only.
 * Routed interrupts mask the device in the hard half and defer the original
 * nouveau_irq_handler to that same reservation. The port also services
 * NV03_PMC_INTR_0 at wait points (schedule, delays, timer polls) and after
 * ioctls, so waits progress while they hold the reservation. An absent route
 * selects master-masked polling. Register, VRAM and page access
 * goes through the owner's callbacks in struct nv_mesa_io (nv_mesa.h).
 * Freestanding: only compiler headers, never the host or kernel libc. */
#ifndef CIUKI_NOUVEAU_LINUX_H
#define CIUKI_NOUVEAU_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>

/* ---- configuration: what Linux v3.3 would see on an i686 PCI box ---------- */
#define CONFIG_X86 1
#define CONFIG_X86_32 1
#define CONFIG_HWMON 1
#define CONFIG_AGP 1
#define __OS_HAS_AGP 1          /* optional requester-bound shared AGP; PCI fallback */
#define __OS_HAS_MTRR 0
#define BITS_PER_LONG (__SIZEOF_LONG__ * 8)
#define PAGE_SIZE 4096UL
#define PAGE_SHIFT 12
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PAGE_ALIGN(x) (((x) + PAGE_SIZE - 1) & PAGE_MASK)
#define THIS_MODULE ((struct module *)0)
#define KBUILD_MODNAME "nouveau"

/* ---- linux/types.h, linux/compiler.h ------------------------------------ */
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; /* linux/types.h: uint64_t is u64 */
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef u16 __le16; typedef u32 __le32; typedef u64 __le64; typedef u16 __be16; typedef u32 __be32;
typedef u32 dma_addr_t;          /* i686: 32-bit bus addresses */
typedef u64 resource_size_t;
typedef unsigned int gfp_t;
typedef long long loff_t;
typedef int pid_t;
typedef unsigned int uid_t;
typedef unsigned int mode_t;
typedef unsigned int umode_t;
typedef long ssize_t;
typedef unsigned long pglong;
typedef s64 ktime_t_value;
typedef unsigned long cycles_t;
#define __iomem
#define __user
#define __force
#define __init
#define __exit
#define __devinit
#define __devexit
#define __devexit_p(x) (x)
#define __initdata
#define __read_mostly
#define __must_check
#define __always_unused __attribute__((unused))
#define __maybe_unused __attribute__((unused))
#define __packed __attribute__((packed))
#define __aligned(n) __attribute__((aligned(n)))
#define __attribute_const__ __attribute__((const))
#define __pure __attribute__((pure))
#define __printf(a, b) __attribute__((format(printf, a, b)))
#define noinline __attribute__((noinline))
#define __always_inline inline __attribute__((always_inline))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define barrier() __asm__ __volatile__("" ::: "memory")
#define ACCESS_ONCE(x) (*(volatile __typeof__(x) *)&(x))
#define __stringify_1(x) #x
#define __stringify(x) __stringify_1(x)
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234
#endif
#define IS_ENABLED(option) 0
#define BUILD_BUG_ON(c) ((void)sizeof(char[1 - 2 * !!(c)]))
#define offsetofend(T, m) (offsetof(T, m) + sizeof(((T *)0)->m))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define typeof __typeof__
#define uninitialized_var(x) x = x
#define KHZ2PICOS(a) (1000000000UL / (a))

/* ---- errno --------------------------------------------------------------- */
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define ENODEV 19
#define EINVAL 22
#define ENFILE 23
#define ENOSPC 28
#define ERANGE 34
#define EDEADLK 35
#define ENOSYS 38
#define ENODATA 61
#define ETIME 62
#define EPROTO 71
#define EOVERFLOW 75
#define EOPNOTSUPP 95
#define ETIMEDOUT 110
#define EREMOTEIO 121
#define ERESTARTSYS 512
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) unlikely((unsigned long)(x) >= (unsigned long)-MAX_ERRNO)
static inline void *ERR_PTR(long e) { return (void *)e; }
static inline long PTR_ERR(const void *p) { return (long)p; }
static inline bool IS_ERR(const void *p) { return IS_ERR_VALUE((unsigned long)p); }
static inline bool IS_ERR_OR_NULL(const void *p) { return !p || IS_ERR(p); }

/* ---- string, kernel.h ---------------------------------------------------- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *ciuki_nv_strncpy(char *, const char *, size_t);
#define strncpy ciuki_nv_strncpy
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define min(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a < _b ? _a : _b; })
#define max(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a > _b ? _a : _b; })
#define min_t(t, a, b) ({ t _a = (a); t _b = (b); _a < _b ? _a : _b; })
#define max_t(t, a, b) ({ t _a = (a); t _b = (b); _a > _b ? _a : _b; })
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define ALIGN(x, a) (((x) + (a) - 1) & ~((__typeof__(x))(a) - 1))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define round_up(x, y) ((((x) - 1) | ((__typeof__(x))((y) - 1))) + 1)
#define round_down(x, y) ((x) & ~((__typeof__(x))((y) - 1)))
#define rounddown(x, y) ({ __typeof__(x) _x = (x); _x - (_x % (y)); })
#define upper_32_bits(n) ((u32)(((u64)(n)) >> 32))
#define lower_32_bits(n) ((u32)(n))
#define BIT(n) (1UL << (n))
#define DMA_BIT_MASK(n) (((n) >= 64) ? ~0ULL : ((1ULL << (n)) - 1))
#define swap(a, b) do { __typeof__(a) _t = (a); (a) = (b); (b) = _t; } while (0)
#define hweight32(x) ((unsigned)__builtin_popcount(x))
#define hweight8(x) ((unsigned)__builtin_popcount((u8)(x)))
#define ffs(x) __builtin_ffs(x)
static inline unsigned long __ffs(unsigned long x) { return (unsigned long)__builtin_ctzl(x); }
static inline int fls(int x) { return x ? 32 - __builtin_clz((unsigned)x) : 0; }
static inline int ilog2_u32(u32 n) { return 31 - __builtin_clz(n); }
#define ilog2(n) ilog2_u32((u32)(n))
#define abs(x) ({ typeof(x) _v = (x); _v < 0 ? -_v : _v; })
static inline unsigned long rounddown_pow_of_two(unsigned long n) { unsigned long r = 1; while (n >>= 1) r <<= 1; return r; }
static inline bool is_power_of_2(unsigned long n) { return n && !(n & (n - 1)); }
static inline unsigned long roundup_pow_of_two(unsigned long n) { unsigned long r = 1; while (r < n) r <<= 1; return r; }
static inline unsigned long order_base_2(unsigned long n) { unsigned long b = 0; while ((1UL << b) < n) b++; return b; }
/* 64-bit division without libgcc: the kernel has no __udivdi3. */
u64 ciuki_nv_div64(u64 n, u32 d, u32 *rem);
#define do_div(n, base) ({ u32 _rem; (n) = ciuki_nv_div64((n), (base), &_rem); _rem; })
static inline u64 div_u64(u64 n, u32 d) { u32 r; return ciuki_nv_div64(n, d, &r); }
static inline u64 div64_u64(u64 n, u64 d)
{
    u64 q = 0, r = 0;
    if (!d) return 0;
    for (int i = 63; i >= 0; i--) {
        bool carry = (r >> 63) != 0;
        r = (r << 1) | ((n >> i) & 1);
        if (carry || r >= d) { r -= d; q |= (u64)1 << i; }
    }
    return q;
}
static inline u64 div_u64_rem(u64 n, u32 d, u32 *r) { return ciuki_nv_div64(n, d, r); }
static inline u16 swab16(u16 v) { return (u16)(v << 8 | v >> 8); }
static inline u32 swab32(u32 v) { return __builtin_bswap32(v); }
#define cpu_to_le16(v) ((u16)(v))
#define cpu_to_le32(v) ((u32)(v))
#define le16_to_cpu(v) ((u16)(v))
#define le32_to_cpu(v) ((u32)(v))
#define le16_to_cpup(p) (*(const u16 *)(p))
#define le32_to_cpup(p) (*(const u32 *)(p))
#define cpu_to_be32(v) __builtin_bswap32(v)
#define be32_to_cpu(v) __builtin_bswap32(v)
#define BUG() __builtin_trap()
#define BUG_ON(c) do { if (unlikely(c)) __builtin_trap(); } while (0)
#define WARN_ON(c) ({ int _w = !!(c); _w; })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define WARN(c, ...) ({ int _w = !!(c); _w; })
#define WARN_ONCE(c, ...) WARN(c)
#define might_sleep() do { } while (0)
#define cond_resched() ciuki_nv_wait_step()
#define cpu_relax() ciuki_nv_wait_step()
#define EXPORT_SYMBOL(s)
#define EXPORT_SYMBOL_GPL(s)
#define MODULE_AUTHOR(s)
#define MODULE_DESCRIPTION(s)
#define MODULE_LICENSE(s)
#define MODULE_PARM_DESC(n, s)
#define MODULE_DEVICE_TABLE(t, n)
#define MODULE_FIRMWARE(n)
#define module_param_named(n, v, t, p)
#define module_param_array(name, type, count, perm)
#define module_param(v, t, p)
/* The port calls the module's own init/exit (nouveau_init/nouveau_exit),
 * which register and remove the PCI driver as on Linux. */
#define CIUKI_NV_CAT2(a, b) a##b
#define CIUKI_NV_CAT(a, b) CIUKI_NV_CAT2(a, b)
#define module_init(fn) int CIUKI_NV_CAT(ciuki_nv_init_, CIUKI_NV_MODULE)(void) { return fn(); }
#define module_exit(fn) void CIUKI_NV_CAT(ciuki_nv_exit_, CIUKI_NV_MODULE)(void) { fn(); }
/* All v3.3 units are one K2 module. Non-NULL private modules keep their
 * logical references; the outer bound-device lifetime pins NVIDIA.CKM. */
struct module { unsigned int refs; };
static inline int try_module_get(struct module *m) { if (m) m->refs++; return 1; }
static inline void module_put(struct module *m) { if (m && m->refs) m->refs--; }
/* printk: forwarded to the owner's log callback (nv_mesa_io.log). */
__printf(1, 2) int printk(const char *, ...);
#define KERN_EMERG "<0>"
#define KERN_ERR "<3>"
#define KERN_WARNING "<4>"
#define KERN_NOTICE "<5>"
#define KERN_INFO "<6>"
#define KERN_DEBUG "<7>"
#define pr_err(...) printk(KERN_ERR __VA_ARGS__)
#define pr_warn(...) printk(KERN_WARNING __VA_ARGS__)
#define pr_info(...) printk(KERN_INFO __VA_ARGS__)
#define pr_debug(...) ((void)0)
#define DUMP_PREFIX_NONE 0
static inline void print_hex_dump(const char *level, const char *prefix, int type,
                                  int rows, int groups, const void *buf, size_t len, bool ascii)
{
    const u8 *p = buf;
    (void)level; (void)type; (void)rows; (void)groups; (void)ascii;
    printk("%s", prefix);
    for (size_t i = 0; i < len; i++) printk("%02x%s", p[i], (i % 16 == 15) ? "\n" : " ");
    printk("\n");
}
#define printk_ratelimit() 1
#define printk_once(...) do { static bool printed; if (!printed) { printed = true; printk(__VA_ARGS__); } } while (0)
int ciuki_nv_vsnprintf(char *, size_t, const char *, va_list);
int ciuki_nv_snprintf(char *, size_t, const char *, ...) __printf(3, 4);
/* sysfs store handlers (never called: no sysfs) parse nothing. */
int ciuki_nv_sscanf(const char *, const char *, ...);
long simple_strtol(const char *, char **, unsigned int);
unsigned long simple_strtoul(const char *, char **, unsigned int);
#define sscanf ciuki_nv_sscanf
#define snprintf ciuki_nv_snprintf
#define sprintf(buf, ...) ciuki_nv_snprintf((buf), 64, __VA_ARGS__)
#define dev_err(d, ...) printk(KERN_ERR __VA_ARGS__)
#define dev_warn(d, ...) printk(KERN_WARNING __VA_ARGS__)
#define dev_info(d, ...) printk(KERN_INFO __VA_ARGS__)
#define dev_dbg(d, ...) ((void)0)
#define dev_printk(l, d, ...) printk(__VA_ARGS__)
struct ratelimit_state { int interval, burst; };
#define DEFINE_RATELIMIT_STATE(name, i, b) struct ratelimit_state name = { (i), (b) }
#define __ratelimit(rs) 1

/* ---- port execution hooks (port.c) ----------------------------------------- */
/* One wait step: deliver a pending interrupt to the original handler, run
 * due work items and let the owner advance (on the host, the GPU model). */
void ciuki_nv_wait_step(void);
unsigned long ciuki_nv_jiffies(void);
u64 ciuki_nv_now_ns(void);
void ciuki_nv_udelay(unsigned long);

/* ---- time ------------------------------------------------------------------ */
#define HZ 1000
#define NSEC_PER_USEC 1000L
#define NSEC_PER_MSEC 1000000L
#define NSEC_PER_SEC 1000000000L
#define USEC_PER_SEC 1000000L
#define jiffies ciuki_nv_jiffies()
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_before_eq(a, b) time_after_eq(b, a)
static inline unsigned long msecs_to_jiffies(unsigned int m) { return m; }
static inline unsigned int jiffies_to_msecs(unsigned long j) { return (unsigned int)j; }
static inline unsigned long usecs_to_jiffies(unsigned int u) { return (u + 999) / 1000; }
#define udelay(n) ciuki_nv_udelay(n)
#define ndelay(n) ciuki_nv_udelay(((n) + 999) / 1000)
#define mdelay(n) ciuki_nv_udelay((unsigned long)(n) * 1000)
#define msleep(n) ciuki_nv_udelay((unsigned long)(n) * 1000)
#define usleep_range(a, b) ciuki_nv_udelay(a)
typedef struct { s64 tv64; } ktime_t;
static inline ktime_t ktime_get(void) { ktime_t t = { (s64)ciuki_nv_now_ns() }; return t; }
static inline ktime_t ktime_add_us(ktime_t t, u64 us) { t.tv64 += (s64)us * 1000; return t; }
static inline ktime_t ns_to_ktime(u64 ns) { ktime_t t = { (s64)ns }; return t; }
static inline ktime_t ktime_set(long s, unsigned long ns) { ktime_t t = { (s64)s * 1000000000LL + (s64)ns }; return t; }
static inline s64 ktime_to_ns(ktime_t t) { return t.tv64; }
struct timespec { long tv_sec; long tv_nsec; };
struct timeval { long tv_sec; long tv_usec; };
static inline void do_gettimeofday(struct timeval *t)
{ u64 ns = ciuki_nv_now_ns(); t->tv_sec = ns / 1000000000u; t->tv_usec = (ns % 1000000000u) / 1000u; }
enum hrtimer_mode { HRTIMER_MODE_ABS, HRTIMER_MODE_REL };
/* nouveau_fence_wait's lazy sleep: schedule_hrtimeout returns at once after
 * one wait step (the fence is then polled again). */
int ciuki_nv_schedule_hrtimeout(ktime_t *, enum hrtimer_mode);
#define schedule_hrtimeout(t, m) ciuki_nv_schedule_hrtimeout((t), (m))

/* ---- atomics, bitops, barriers ---------------------------------------------- */
typedef struct { int counter; } atomic_t;
typedef struct { long long counter; } atomic64_t;
#define ATOMIC_INIT(i) { (i) }
#define atomic_read(v) ((v)->counter)
#define atomic_set(v, i) ((v)->counter = (i))
#define atomic_inc(v) ((void)((v)->counter++))
#define atomic_dec(v) ((void)((v)->counter--))
#define atomic_add(i, v) ((void)((v)->counter += (i)))
#define atomic_sub(i, v) ((void)((v)->counter -= (i)))
#define atomic_inc_return(v) (++(v)->counter)
#define atomic_dec_return(v) (--(v)->counter)
#define atomic_add_return(i, v) ((v)->counter += (i))
#define atomic_sub_return(i, v) ((v)->counter -= (i))
#define atomic_dec_and_test(v) (--(v)->counter == 0)
#define atomic_inc_and_test(v) (++(v)->counter == 0)
#define atomic_sub_and_test(i, v) (((v)->counter -= (i)) == 0)
static inline int atomic_cmpxchg(atomic_t *v, int old, int new_)
{ int r = v->counter; if (r == old) v->counter = new_; return r; }
static inline int atomic_xchg(atomic_t *v, int new_) { int r = v->counter; v->counter = new_; return r; }
static inline int atomic_add_unless(atomic_t *v, int a, int u)
{ if (v->counter == u) return 0; v->counter += a; return 1; }
#define atomic_inc_not_zero(v) atomic_add_unless((v), 1, 0)
#define atomic64_read(v) ((v)->counter)
#define atomic64_set(v, i) ((v)->counter = (i))
#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define rmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define wmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define smp_mb() mb()
#define smp_rmb() rmb()
#define smp_wmb() wmb()
#define smp_mb__before_clear_bit() mb()
#define smp_mb__after_clear_bit() mb()
#define smp_mb__after_atomic_dec() mb()
#define smp_mb__before_atomic_dec() mb()
#define DRM_MEMORYBARRIER() mb()
#define BITS_TO_LONGS(n) DIV_ROUND_UP(n, BITS_PER_LONG)
#define DECLARE_BITMAP(name, bits) unsigned long name[BITS_TO_LONGS(bits)]
static inline void set_bit(int nr, volatile unsigned long *a) { a[nr / BITS_PER_LONG] |= 1UL << (nr % BITS_PER_LONG); }
static inline void clear_bit(int nr, volatile unsigned long *a) { a[nr / BITS_PER_LONG] &= ~(1UL << (nr % BITS_PER_LONG)); }
static inline int test_bit(int nr, const volatile unsigned long *a) { return (a[nr / BITS_PER_LONG] >> (nr % BITS_PER_LONG)) & 1; }
static inline int test_and_set_bit(int nr, volatile unsigned long *a) { int o = test_bit(nr, a); set_bit(nr, a); return o; }
static inline int test_and_clear_bit(int nr, volatile unsigned long *a) { int o = test_bit(nr, a); clear_bit(nr, a); return o; }
#define __set_bit set_bit
#define __clear_bit clear_bit

/* ---- locks: bookkeeping only (one port operation at a time) ---------------- */
typedef struct { int locked; } spinlock_t;
typedef struct { int locked; } rwlock_t;
typedef struct { int locked; } raw_spinlock_t;
#define __SPIN_LOCK_UNLOCKED(name) { 0 }
#define DEFINE_SPINLOCK(name) spinlock_t name = { 0 }
#define spin_lock_init(l) ((l)->locked = 0)
#define spin_lock(l) ((l)->locked++)
#define spin_unlock(l) ((l)->locked--)
#define spin_lock_irq(l) spin_lock(l)
#define spin_unlock_irq(l) spin_unlock(l)
#define spin_lock_bh(l) spin_lock(l)
#define spin_unlock_bh(l) spin_unlock(l)
#define spin_lock_irqsave(l, f) ((void)(f = 0), spin_lock(l))
#define spin_unlock_irqrestore(l, f) ((void)(f), spin_unlock(l))
#define assert_spin_locked(l) ((void)(l))
#define rwlock_init(l) ((l)->locked = 0)
#define read_lock(l) ((l)->locked++)
#define read_unlock(l) ((l)->locked--)
#define write_lock(l) ((l)->locked++)
#define write_unlock(l) ((l)->locked--)
struct mutex { int locked; };
#define DEFINE_MUTEX(name) struct mutex name = { 0 }
#define mutex_init(m) ((m)->locked = 0)
#define mutex_lock(m) ((void)((m)->locked++))
#define mutex_lock_nested(m, c) mutex_lock(m)
#define mutex_unlock(m) ((void)((m)->locked--))
#define mutex_lock_interruptible(m) ((m)->locked++, 0)
#define mutex_trylock(m) ((m)->locked ? 0 : ((m)->locked = 1))
#define mutex_is_locked(m) ((m)->locked != 0)
#define mutex_destroy(m) ((void)(m))
struct rw_semaphore { int count; };
#define init_rwsem(s) ((s)->count = 0)
#define down_read(s) ((s)->count++)
#define up_read(s) ((s)->count--)
#define down_write(s) ((s)->count++)
#define up_write(s) ((s)->count--)
#define rcu_read_lock() do { } while (0)
#define rcu_read_unlock() do { } while (0)
#define synchronize_rcu() do { } while (0)
#define local_irq_save(f) ((void)((f) = 0))
#define local_irq_restore(f) ((void)(f))
#define preempt_disable() do { } while (0)
#define preempt_enable() do { } while (0)
#define in_interrupt() 0
#define in_atomic() 0

/* ---- linux/list.h (the semantics of include/linux/list.h) ----------------- */
struct list_head { struct list_head *next, *prev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l; l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *p, struct list_head *x)
{ x->prev = n; n->next = x; n->prev = p; p->next = n; }
static inline void list_add(struct list_head *n, struct list_head *h) { __list_add(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { __list_add(n, h->prev, h); }
static inline void __list_del(struct list_head *p, struct list_head *n) { n->prev = p; p->next = n; }
static inline void list_del(struct list_head *e) { __list_del(e->prev, e->next); e->next = (void *)0x00100100; e->prev = (void *)0x00200200; }
static inline void list_del_init(struct list_head *e) { __list_del(e->prev, e->next); INIT_LIST_HEAD(e); }
static inline void list_move(struct list_head *l, struct list_head *h) { __list_del(l->prev, l->next); list_add(l, h); }
static inline void list_move_tail(struct list_head *l, struct list_head *h) { __list_del(l->prev, l->next); list_add_tail(l, h); }
static inline int list_empty(const struct list_head *h) { return h->next == h; }
static inline int list_is_last(const struct list_head *l, const struct list_head *h) { return l->next == h; }
static inline void list_replace(struct list_head *o, struct list_head *n)
{ n->next = o->next; n->next->prev = n; n->prev = o->prev; n->prev->next = n; }
static inline void __list_splice(const struct list_head *l, struct list_head *p, struct list_head *n)
{ struct list_head *f = l->next, *t = l->prev; f->prev = p; p->next = f; t->next = n; n->prev = t; }
static inline void list_splice(const struct list_head *l, struct list_head *h) { if (!list_empty(l)) __list_splice(l, h, h->next); }
static inline void list_splice_init(struct list_head *l, struct list_head *h) { if (!list_empty(l)) { __list_splice(l, h, h->next); INIT_LIST_HEAD(l); } }
static inline void list_splice_tail(struct list_head *l, struct list_head *h) { if (!list_empty(l)) __list_splice(l, h->prev, h); }
static inline void list_splice_tail_init(struct list_head *l, struct list_head *h) { if (!list_empty(l)) { __list_splice(l, h->prev, h); INIT_LIST_HEAD(l); } }
static inline void list_cut_position(struct list_head *l, struct list_head *h, struct list_head *e)
{
    if (list_empty(h)) return;
    if (h == e) { INIT_LIST_HEAD(l); return; }
    struct list_head *n = e->next;
    l->next = h->next; l->next->prev = l; l->prev = e; e->next = l; h->next = n; n->prev = h;
}
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_for_each(pos, head) for (pos = (head)->next; pos != (head); pos = pos->next)
#define list_for_each_prev(pos, head) for (pos = (head)->prev; pos != (head); pos = pos->prev)
#define list_for_each_safe(pos, n, head) for (pos = (head)->next, n = pos->next; pos != (head); pos = n, n = pos->next)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_entry((head)->next, __typeof__(*pos), member); &pos->member != (head); \
         pos = list_entry(pos->member.next, __typeof__(*pos), member))
#define list_for_each_entry_reverse(pos, head, member) \
    for (pos = list_entry((head)->prev, __typeof__(*pos), member); &pos->member != (head); \
         pos = list_entry(pos->member.prev, __typeof__(*pos), member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_entry((head)->next, __typeof__(*pos), member), \
         n = list_entry(pos->member.next, __typeof__(*pos), member); &pos->member != (head); \
         pos = n, n = list_entry(n->member.next, __typeof__(*n), member))
#define list_for_each_entry_safe_reverse(pos, n, head, member) \
    for (pos = list_entry((head)->prev, __typeof__(*pos), member), \
         n = list_entry(pos->member.prev, __typeof__(*pos), member); &pos->member != (head); \
         pos = n, n = list_entry(n->member.prev, __typeof__(*n), member))
#define list_for_each_entry_continue(pos, head, member) \
    for (pos = list_entry(pos->member.next, __typeof__(*pos), member); &pos->member != (head); \
         pos = list_entry(pos->member.next, __typeof__(*pos), member))
struct hlist_head { struct hlist_node *first; };
struct hlist_node { struct hlist_node *next, **pprev; };
#define INIT_HLIST_HEAD(p) ((p)->first = NULL)
static inline void INIT_HLIST_NODE(struct hlist_node *h) { h->next = NULL; h->pprev = NULL; }
static inline void hlist_add_head(struct hlist_node *n, struct hlist_head *h)
{ struct hlist_node *f = h->first; n->next = f; if (f) f->pprev = &n->next; h->first = n; n->pprev = &h->first; }
static inline void hlist_add_before(struct hlist_node *n, struct hlist_node *next)
{ n->pprev = next->pprev; n->next = next; next->pprev = &n->next; *(n->pprev) = n; }
static inline void hlist_add_after(struct hlist_node *n, struct hlist_node *next)
{ next->next = n->next; n->next = next; next->pprev = &n->next; if (next->next) next->next->pprev = &next->next; }
static inline void hlist_del(struct hlist_node *n)
{ struct hlist_node *next = n->next, **pprev = n->pprev; *pprev = next; if (next) next->pprev = pprev; n->next = NULL; n->pprev = NULL; }
static inline void hlist_del_init(struct hlist_node *n) { if (n->pprev) { hlist_del(n); } }
#define hlist_entry(ptr, type, member) container_of(ptr, type, member)
#define hlist_for_each(pos, head) for (pos = (head)->first; pos; pos = pos->next)
#define hlist_for_each_entry(tpos, pos, head, member) \
    for (pos = (head)->first; pos && ({ tpos = hlist_entry(pos, __typeof__(*tpos), member); 1; }); pos = pos->next)
#define hlist_add_head_rcu hlist_add_head
#define hlist_add_before_rcu hlist_add_before
#define hlist_add_after_rcu hlist_add_after
#define hlist_del_init_rcu hlist_del_init
#define hlist_for_each_entry_rcu hlist_for_each_entry
#define list_add_rcu list_add
#define list_del_rcu list_del
#define list_for_each_entry_rcu list_for_each_entry
static inline unsigned long hash_long(unsigned long val, unsigned int bits)
{ return (unsigned long)((u32)((u32)val * 0x9e370001u) >> (32 - bits)); }

/* ---- kref, kobject (refcounted; no sysfs) ----------------------------------- */
struct kref { atomic_t refcount; };
static inline void kref_init(struct kref *k) { atomic_set(&k->refcount, 1); }
static inline void kref_get(struct kref *k) { atomic_inc(&k->refcount); }
static inline int kref_sub(struct kref *k, unsigned int n, void (*release)(struct kref *))
{ if (atomic_sub_and_test((int)n, &k->refcount)) { release(k); return 1; } return 0; }
static inline int kref_put(struct kref *k, void (*release)(struct kref *))
{ if (atomic_dec_and_test(&k->refcount)) { release(k); return 1; } return 0; }
struct attribute { const char *name; umode_t mode; };
struct kobject;
struct sysfs_ops {
    ssize_t (*show)(struct kobject *, struct attribute *, char *);
    ssize_t (*store)(struct kobject *, struct attribute *, const char *, size_t);
};
struct kobj_type { void (*release)(struct kobject *); const struct sysfs_ops *sysfs_ops; struct attribute **default_attrs; };
struct kobject { const char *name; struct kobject *parent; struct kobj_type *ktype; struct kref kref; };
int ciuki_nv_kobject_init_and_add(struct kobject *, struct kobj_type *, struct kobject *, const char *, ...);
void ciuki_nv_kobject_put(struct kobject *);
#define kobject_init_and_add ciuki_nv_kobject_init_and_add
#define kobject_put ciuki_nv_kobject_put
#define kobject_del(k) ((void)(k))
#define kobject_get(k) (kref_get(&(k)->kref), (k))
#define kobject_create_and_add(n, p) ciuki_nv_kobject_create(n)
struct kobject *ciuki_nv_kobject_create(const char *);
struct attribute_group { const char *name; struct attribute **attrs; };
int sysfs_create_file(struct kobject *, const struct attribute *);
void sysfs_remove_file(struct kobject *, const struct attribute *);
int sysfs_create_group(struct kobject *, const struct attribute_group *);
void sysfs_remove_group(struct kobject *, const struct attribute_group *);
int sysfs_chmod_file(struct kobject *, const struct attribute *, umode_t);
struct device_type;
struct device { struct device *parent; struct kobject kobj; void *driver_data, *platform_data; const struct device_type *type; void (*release)(struct device *); };
struct device_attribute { struct attribute attr;
    ssize_t (*show)(struct device *, struct device_attribute *, char *);
    ssize_t (*store)(struct device *, struct device_attribute *, const char *, size_t); };
/* Private device-bound attribute registry, not a Linux filesystem. */
#define __ATTR(n, m, r, w) { {#n, (m)}, (r), (w) }
#define DEVICE_ATTR(n, m, r, w) struct device_attribute dev_attr_##n = { {#n, (m)}, (r), (w) }
int device_create_file(struct device *, const struct device_attribute *);
void device_remove_file(struct device *, const struct device_attribute *);
struct device *hwmon_device_register(struct device *);
void hwmon_device_unregister(struct device *);
#define dev_get_drvdata(d) ((d)->driver_data)
#define dev_set_drvdata(d, p) ((d)->driver_data = (p))
#define sysfs_attr_init(a) ((void)(a))
#define dev_name(d) "nouveau"
struct device_type { const char *name; void (*release)(struct device *); };
#define dev_set_name(d, ...) ((void)(d), 0)
#define S_IRUGO 0444
#define S_IWUSR 0200
#define S_IRUSR 0400
#define capable(c) 1
#define CAP_SYS_ADMIN 21
#define get_device(d) (d)
#define put_device(d) ((void)(d))

/* ---- memory: pages and allocations (port.c) -------------------------------- */
#define GFP_KERNEL 0x10u
#define GFP_ATOMIC 0x20u
#define GFP_NOWAIT 0x20u
#define GFP_USER 0x10u
#define GFP_HIGHUSER 0x10u
#define GFP_DMA32 0x40u
#define GFP_DMA 0x40u
#define __GFP_ZERO 0x100u
#define __GFP_HIGHMEM 0u
#define __GFP_NOWARN 0u
#define __GFP_NORETRY 0u
#define __GFP_COLD 0u
#define __GFP_DMA32 0x40u
#define __GFP_DMA 0x40u
#define __GFP_HIGH 0u
#define __GFP_FS 0u
#define __GFP_IO 0u
#define __GFP_NOFAIL 0u
#define __GFP_WAIT 0u
#define __GFP_COMP 0u
void *ciuki_nv_kmalloc(size_t, gfp_t);
void ciuki_nv_kfree(const void *);
#define kmalloc(n, f) ciuki_nv_kmalloc((n), (f))
#define kzalloc(n, f) ciuki_nv_kmalloc((n), (f) | __GFP_ZERO)
#define kcalloc(n, s, f) ciuki_nv_kmalloc((size_t)(n) * (s), (f) | __GFP_ZERO)
#define kfree ciuki_nv_kfree
#define vmalloc(n) ciuki_nv_kmalloc((n), GFP_KERNEL)
#define vzalloc(n) ciuki_nv_kmalloc((n), GFP_KERNEL | __GFP_ZERO)
#define __vmalloc(n, f, p) ciuki_nv_kmalloc((n), (f))
#define vfree(p) ciuki_nv_kfree(p)
#define kmemdup(p, n, f) ({ void *_d = kmalloc((n), (f)); if (_d) memcpy(_d, (p), (n)); _d; })
#define krealloc(p, n, f) ciuki_nv_krealloc((p), (n))
void *ciuki_nv_krealloc(const void *, size_t);
#define ksize(p) 0
struct kmem_cache;
/* struct page: one 4 KiB page from the owner's pinned DMA allocator; bus is
 * its bus address (pci_map_page), virtual its kernel mapping. */
struct page {
    struct list_head lru;
    void *virtual;
    dma_addr_t bus;
    unsigned long flags, private;
    atomic_t _count;
    void *mapping;
};
typedef struct { unsigned long pgprot; } pgprot_t;
#define PAGE_KERNEL ((pgprot_t){0})
#define PAGE_KERNEL_IO ((pgprot_t){0})
#define pgprot_val(x) ((x).pgprot)
#define pgprot_noncached(p) (p)
#define pgprot_writecombine(p) (p)
struct page *ciuki_nv_alloc_page(gfp_t);
void ciuki_nv_free_page(struct page *);
#define alloc_page(f) ciuki_nv_alloc_page(f)
#define alloc_pages(f, o) ((o) ? NULL : ciuki_nv_alloc_page(f))
#define __free_page(p) ciuki_nv_free_page(p)
#define __free_pages(p, o) ciuki_nv_free_page(p)
#define put_page(p) ciuki_nv_free_page(p)
#define page_address(p) ((p)->virtual)
#define page_to_phys(p) ((resource_size_t)(p)->bus)
#define page_count(p) atomic_read(&(p)->_count)
#define page_to_pfn(p) ((unsigned long)((p)->bus >> PAGE_SHIFT))
#define is_vmalloc_addr(a) 0
#define PageHighMem(p) 0
#define kmap(p) page_address(p)
#define kunmap(p) ((void)(p))
#define kmap_atomic(p, ...) page_address(p)
#define __kunmap_atomic(a) ((void)(a))
#define kunmap_atomic(a, ...) ((void)(a))
#define kmap_atomic_prot(p, prot) page_address(p)
/* vmap: the owner's pages are mapped one by one; a multi-page vmap succeeds
 * only when the pages are virtually consecutive, else it fails like an
 * exhausted vmalloc area (NULL), which every caller handles. */
void *ciuki_nv_vmap(struct page **, unsigned int);
#define vmap(pages, n, f, prot) ciuki_nv_vmap((pages), (n))
#define vunmap(a) ((void)(a))
#define VM_MAP 0
#define VM_NORESERVE 0
#define set_page_dirty(p) ((void)(p))
#define set_page_dirty_lock(p) ((void)(p))
#define mark_page_accessed(p) ((void)(p))
#define page_cache_release(p) ((void)(p))
#define clear_page(a) memset((a), 0, PAGE_SIZE)
#define copy_highpage(to, from) memcpy(page_address(to), page_address(from), PAGE_SIZE)
/* x86 set_pages_array_{wb,uc,wc}: page attribute changes. nouveau's PCI GART
 * is snooped, so the owner's cached pages stay coherent; the request
 * succeeds without changing them (port.c). */
int ciuki_nv_set_pages_caching(struct page **, int, int);
#define set_pages_array_wb(p, n) ciuki_nv_set_pages_caching((p), (n), 0)
#define set_pages_array_wc(p, n) ciuki_nv_set_pages_caching((p), (n), 1)
#define set_pages_array_uc(p, n) ciuki_nv_set_pages_caching((p), (n), 2)
#define set_pages_wb(p, n) ciuki_nv_set_pages_caching(&(p), (n), 0)
#define set_pages_uc(p, n) ciuki_nv_set_pages_caching(&(p), (n), 2)
/* arch/x86 boot_cpu_data: ttm_bo_util.c asks for PAT (x86_32 i686 has none
 * assumed here; ttm_io_prot then keeps the requested caching). */
struct cpuinfo_x86 { int x86; };
extern struct cpuinfo_x86 boot_cpu_data;
#define X86_FEATURE_PAT 0
#define boot_cpu_has(f) 0
#define cpu_has_pat 0
#define set_memory_wb(a, n) 0
#define set_memory_wc(a, n) 0
#define set_memory_uc(a, n) 0
struct sysinfo { unsigned long totalram, totalhigh, freeram, mem_unit; };
void ciuki_nv_si_meminfo(struct sysinfo *);
#define si_meminfo(si) ciuki_nv_si_meminfo(si)
/* Snooped PCI DMA needs no flush. Acquired AGP uses the OS cache service. */
void ciuki_nv_agp_flush(void);
#define drm_clflush_pages(p, n) ((void)(p), (void)(n), ciuki_nv_agp_flush())
#define flush_agp_cache() ciuki_nv_agp_flush()
#define wbinvd() ciuki_nv_agp_flush()
/* shrinkers are registered but memory pressure never calls them. */
struct shrink_control { gfp_t gfp_mask; unsigned long nr_to_scan; };
struct shrinker { int (*shrink)(struct shrinker *, struct shrink_control *); int seeks; long batch; struct list_head list; };
#define DEFAULT_SEEKS 2
#define register_shrinker(s) ((void)(s))
#define unregister_shrinker(s) ((void)(s))

/* ---- io: registers and the VRAM aperture (port.c) ------------------------- */
/* ioremap returns a port cookie for BAR0 (registers, PRAMIN) and the owner's
 * VRAM mapping for BAR1; ioread/iowrite dispatch on the cookie. */
void __iomem *ciuki_nv_ioremap(resource_size_t, unsigned long);
void ciuki_nv_iounmap(void __iomem *);
u32 ciuki_nv_ioread32(const void __iomem *);
void ciuki_nv_iowrite32(u32, void __iomem *);
u16 ciuki_nv_ioread16(const void __iomem *);
void ciuki_nv_iowrite16(u16, void __iomem *);
u8 ciuki_nv_ioread8(const void __iomem *);
void ciuki_nv_iowrite8(u8, void __iomem *);
void ciuki_nv_memcpy_fromio(void *, const void __iomem *, size_t);
void ciuki_nv_memcpy_toio(void __iomem *, const void *, size_t);
void ciuki_nv_memset_io(void __iomem *, int, size_t);
#define ioremap(a, n) ciuki_nv_ioremap((a), (n))
#define ioremap_nocache(a, n) ciuki_nv_ioremap((a), (n))
#define ioremap_wc(a, n) ciuki_nv_ioremap((a), (n))
#define iounmap(p) ciuki_nv_iounmap(p)
#define ioread32(p) ciuki_nv_ioread32(p)
#define iowrite32(v, p) ciuki_nv_iowrite32((v), (p))
#define ioread32_native(p) ciuki_nv_ioread32(p)
#define iowrite32_native(v, p) ciuki_nv_iowrite32((v), (p))
#define ioread16(p) ciuki_nv_ioread16(p)
#define iowrite16(v, p) ciuki_nv_iowrite16((v), (p))
#define ioread16_native(p) ciuki_nv_ioread16(p)
#define iowrite16_native(v, p) ciuki_nv_iowrite16((v), (p))
#define ioread8(p) ciuki_nv_ioread8(p)
#define iowrite8(v, p) ciuki_nv_iowrite8((v), (p))
#define readl(p) ciuki_nv_ioread32(p)
#define writel(v, p) ciuki_nv_iowrite32((v), (p))
#define readb(p) ciuki_nv_ioread8(p)
#define writeb(v, p) ciuki_nv_iowrite8((v), (p))
#define memcpy_fromio(d, s, n) ciuki_nv_memcpy_fromio((d), (s), (n))
#define memcpy_toio(d, s, n) ciuki_nv_memcpy_toio((d), (s), (n))
#define memset_io(d, v, n) ciuki_nv_memset_io((d), (v), (n))
#define mmiowb() wmb()

/* ---- user copies: every "user" pointer is a copied wire record ------------ */
unsigned long ciuki_nv_copy_from_user(void *, const void __user *, unsigned long);
unsigned long ciuki_nv_copy_to_user(void __user *, const void *, unsigned long);
#define copy_from_user(d, s, n) ciuki_nv_copy_from_user((d), (s), (n))
#define copy_to_user(d, s, n) ciuki_nv_copy_to_user((d), (s), (n))
#define DRM_COPY_FROM_USER(d, s, n) copy_from_user(d, s, n)
#define DRM_COPY_TO_USER(d, s, n) copy_to_user(d, s, n)
#define access_ok(t, p, n) 1
#define VERIFY_READ 0
#define VERIFY_WRITE 1
#define put_user(v, p) (copy_to_user((p), &(__typeof__(*(p))){ (v) }, sizeof(*(p))) ? -EFAULT : 0)
#define get_user(v, p) (copy_from_user(&(v), (p), sizeof(*(p))) ? -EFAULT : 0)

/* ---- wait queues and scheduling -------------------------------------------- */
typedef struct { int unused; } wait_queue_head_t;
#define DECLARE_WAIT_QUEUE_HEAD(name) wait_queue_head_t name = { 0 }
#define init_waitqueue_head(q) ((void)(q))
#define wake_up(q) ((void)(q))
#define wake_up_all(q) ((void)(q))
#define wake_up_interruptible(q) ((void)(q))
#define wake_up_interruptible_all(q) ((void)(q))
#define TASK_RUNNING 0
#define TASK_INTERRUPTIBLE 1
#define TASK_UNINTERRUPTIBLE 2
#define MAX_SCHEDULE_TIMEOUT LONG_MAX
#define __set_current_state(s) ((void)(s))
#define set_current_state(s) ((void)(s))
#define signal_pending(t) 0
#define fatal_signal_pending(t) 0
#define current ((struct task_struct *)0)
struct task_struct;
/* A wait polls its condition at every wait step until the wait bound (the
 * caller's timeout, or CIUKI_NV_WAIT_MS for an unbounded Linux wait) and
 * then fails as a timed-out (or, interruptible, a signalled) wait does. */
#define CIUKI_NV_WAIT_MS 2000UL
long ciuki_nv_schedule_timeout(long);
#define schedule() ((void)ciuki_nv_schedule_timeout(1))
#define schedule_timeout(t) ciuki_nv_schedule_timeout(t)
#define schedule_timeout_uninterruptible(t) ciuki_nv_schedule_timeout(t)
#define schedule_timeout_interruptible(t) ciuki_nv_schedule_timeout(t)
#define io_schedule() ((void)ciuki_nv_schedule_timeout(1))
#define ciuki_nv_wait_cond(condition, limit) ({                                    \
        unsigned long _start = jiffies; long _left = 1;                           \
        while (!(condition)) {                                                    \
            if (time_after_eq(jiffies, _start + (limit))) { _left = 0; break; }   \
            ciuki_nv_wait_step();                                                 \
        }                                                                         \
        _left; })
#define wait_event(wq, condition) ((void)ciuki_nv_wait_cond(condition, CIUKI_NV_WAIT_MS))
#define wait_event_interruptible(wq, condition) (ciuki_nv_wait_cond(condition, CIUKI_NV_WAIT_MS) ? 0 : -ERESTARTSYS)
#define wait_event_timeout(wq, condition, timeout) \
    ({ unsigned long _t0 = jiffies; long _ok = ciuki_nv_wait_cond(condition, (unsigned long)(timeout)); \
       _ok ? (long)max_t(long, 1, (long)(timeout) - (long)(jiffies - _t0)) : 0L; })
#define wait_event_interruptible_timeout(wq, condition, timeout) wait_event_timeout(wq, condition, timeout)
#define DRM_WAIT_ON(ret, queue, timeout, condition) \
    do { (ret) = ciuki_nv_wait_cond(condition, (unsigned long)(timeout)) ? 0 : -EBUSY; } while (0)
struct completion { unsigned int done; };
#define init_completion(c) ((c)->done = 0)
#define complete(c) ((c)->done++)
#define complete_all(c) ((c)->done = UINT_MAX / 2)
#define wait_for_completion(c) ((void)ciuki_nv_wait_cond((c)->done, CIUKI_NV_WAIT_MS))
#define yield() ciuki_nv_wait_step()

/* ---- work queues: run at wait steps and after each port operation --------- */
struct work_struct;
typedef void (*work_func_t)(struct work_struct *);
struct work_struct { struct list_head entry; work_func_t func; int pending; unsigned long due; };
struct delayed_work { struct work_struct work; };
struct workqueue_struct { int unused; };
#define INIT_WORK(w, f) do { INIT_LIST_HEAD(&(w)->entry); (w)->func = (f); (w)->pending = 0; } while (0)
#define INIT_DELAYED_WORK(w, f) INIT_WORK(&(w)->work, f)
#define INIT_DELAYED_WORK_DEFERRABLE(w, f) INIT_DELAYED_WORK(w, f)
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
int ciuki_nv_queue_work(struct work_struct *, unsigned long);
int ciuki_nv_cancel_work(struct work_struct *);
void ciuki_nv_flush_work(void);
#define schedule_work(w) ciuki_nv_queue_work((w), 0)
#define queue_work(q, w) ciuki_nv_queue_work((w), 0)
#define schedule_delayed_work(w, d) ciuki_nv_queue_work(&(w)->work, (d))
#define queue_delayed_work(q, w, d) ciuki_nv_queue_work(&(w)->work, (d))
#define cancel_delayed_work(w) ciuki_nv_cancel_work(&(w)->work)
#define cancel_delayed_work_sync(w) ciuki_nv_cancel_work(&(w)->work)
#define cancel_work_sync(w) ciuki_nv_cancel_work(w)
#define flush_scheduled_work() ciuki_nv_flush_work()
#define flush_workqueue(q) ciuki_nv_flush_work()
#define flush_work_sync(w) ciuki_nv_flush_work()
#define flush_delayed_work_sync(w) ciuki_nv_flush_work()
#define create_singlethread_workqueue(n) ((struct workqueue_struct *)ciuki_nv_kmalloc(sizeof(struct workqueue_struct), __GFP_ZERO))
#define create_workqueue(n) create_singlethread_workqueue(n)
#define destroy_workqueue(q) (ciuki_nv_flush_work(), ciuki_nv_kfree(q))
#define round_jiffies_relative(j) (j)

/* ---- idr (the semantics of lib/idr.c; port.c) ------------------------------- */
struct idr { void **slot; int size; int last; };
void ciuki_nv_idr_init(struct idr *);
int ciuki_nv_idr_get_new_above(struct idr *, void *, int, int *);
void *ciuki_nv_idr_find(struct idr *, int);
void ciuki_nv_idr_remove(struct idr *, int);
void *ciuki_nv_idr_replace(struct idr *, void *, int);
int ciuki_nv_idr_for_each(struct idr *, int (*)(int, void *, void *), void *);
void ciuki_nv_idr_destroy(struct idr *);
#define idr_init(i) ciuki_nv_idr_init(i)
#define idr_pre_get(i, f) 1
#define idr_get_new_above(i, p, s, id) ciuki_nv_idr_get_new_above((i), (p), (s), (id))
#define idr_get_new(i, p, id) ciuki_nv_idr_get_new_above((i), (p), 0, (id))
#define idr_find(i, id) ciuki_nv_idr_find((i), (id))
#define idr_remove(i, id) ciuki_nv_idr_remove((i), (id))
#define idr_replace(i, p, id) ciuki_nv_idr_replace((i), (p), (id))
#define idr_for_each(i, fn, d) ciuki_nv_idr_for_each((i), (fn), (d))
#define idr_remove_all(i) ((void)(i))
#define idr_destroy(i) ciuki_nv_idr_destroy(i)

/* ---- files, shmem, address spaces (GEM backing is TTM's, never shmem) ----- */
struct address_space { int unused; };
struct inode { struct address_space *i_mapping; };
struct dentry { struct inode *d_inode; };
struct path { struct dentry *dentry; };
struct file { void *private_data; struct address_space *f_mapping; struct path f_path; };
struct poll_table_struct;
struct vm_area_struct;
struct vm_fault { unsigned int flags; pglong pgoff; void __user *virtual_address; struct page *page; };
struct vm_operations_struct {
    void (*open)(struct vm_area_struct *);
    void (*close)(struct vm_area_struct *);
    int (*fault)(struct vm_area_struct *, struct vm_fault *);
};
/* The port never maps objects into a client: these records only let the
 * unmodified mmap paths of drm_gem.c and nouveau_ttm.c compile; they are
 * never reached (no mmap entry point exists). */
struct vm_area_struct {
    unsigned long vm_start, vm_end, vm_pgoff, vm_flags;
    pgprot_t vm_page_prot;
    const struct vm_operations_struct *vm_ops;
    void *vm_private_data;
    struct file *vm_file;
};
#define VM_RESERVED 0x00080000
#define VM_IO 0x00004000
#define VM_PFNMAP 0x00000400
#define VM_DONTEXPAND 0x00040000
#define VM_MIXEDMAP 0x10000000
#define vm_get_page_prot(f) ((pgprot_t){0})
struct file_operations {
    struct module *owner;
    int (*open)(struct inode *, struct file *);
    int (*release)(struct inode *, struct file *);
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    long (*compat_ioctl)(struct file *, unsigned int, unsigned long);
    int (*mmap)(struct file *, struct vm_area_struct *);
    unsigned int (*poll)(struct file *, struct poll_table_struct *);
    int (*fasync)(int, struct file *, int);
    ssize_t (*read)(struct file *, char __user *, size_t, loff_t *);
    loff_t (*llseek)(struct file *, loff_t, int);
};
/* drm_gem_object_init's shmem backing: nouveau objects live in TTM, so the
 * file is only a token released by fput. TTM swap-out to shmem ("ttm swap")
 * is refused (-ENOMEM): CiukiOS has no swap backing, so TTM keeps the
 * object resident as when its shmem allocation fails on Linux. */
struct file *ciuki_nv_shmem_file_setup(const char *, loff_t, unsigned long);
void ciuki_nv_fput(struct file *);
#define shmem_file_setup(n, s, f) ciuki_nv_shmem_file_setup((n), (s), (f))
#define fput(f) ciuki_nv_fput(f)
#define unmap_mapping_range(m, s, n, e) ((void)(m), (void)(s), (void)(n), (void)(e))
#define shmem_read_mapping_page(m, i) ((struct page *)ERR_PTR(-ENOMEM))
#define noop_llseek NULL
#define iminor(i) 0

/* ---- PCI ----------------------------------------------------------------------- */
#define PCI_ANY_ID (~0u)
#define PCI_VENDOR_ID_NVIDIA 0x10de
#define PCI_VENDOR_ID_NVIDIA_SGS 0x12d2
#define PCI_BASE_CLASS_DISPLAY 0x03
#define PCI_ROM_RESOURCE 6
#define IORESOURCE_ROM_SHADOW (1 << 1)
#define PCI_DEVICE(vend, dev) .vendor = (vend), .device = (dev), .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
#define PCI_DMA_BIDIRECTIONAL 0
#define PCI_DMA_TODEVICE 1
#define PCI_DMA_FROMDEVICE 2
#define PCI_D0 0
#define PCI_D3hot 3
bool ciuki_nv_io_blocked(void);
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class, class_mask; unsigned long driver_data; };
struct resource { resource_size_t start, end; unsigned long flags; };
/* resource[] is filled from the owner's BARs; nothing is discovered here. */
struct pci_dev {
    unsigned short vendor, device, subsystem_vendor, subsystem_device;
    unsigned int class;
    int irq;
    struct resource resource[7];
    struct device dev;
    bool msi_enabled;
    u16 bdf;
    u32 saved_config[16];
    bool state_saved;
    struct { u16 offset, control; } saved_caps[16];
    unsigned saved_cap_count;
};
#define to_pci_dev(d) container_of(d, struct pci_dev, dev)
struct pci_driver;
typedef struct pm_message { int event; } pm_message_t;
#define PM_EVENT_SUSPEND 2
#define PM_EVENT_PRETHAW 8
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    int (*suspend)(struct pci_dev *, pm_message_t);
    int (*resume)(struct pci_dev *);
};
#define pci_resource_start(p, b) ((p)->resource[(b)].start)
#define pci_resource_len(p, b) ((p)->resource[(b)].end ? (p)->resource[(b)].end - (p)->resource[(b)].start + 1 : 0)
#define pci_get_drvdata(p) dev_get_drvdata(&(p)->dev)
#define pci_set_drvdata(p, d) dev_set_drvdata(&(p)->dev, d)
#define pci_set_dma_mask(p, m) ((m) < DMA_BIT_MASK(32) ? -EIO : 0)
#define pci_set_consistent_dma_mask(p, m) ((m) < DMA_BIT_MASK(32) ? -EIO : 0)
#define pci_dma_supported(p, m) ((m) <= DMA_BIT_MASK(32))
int pci_find_capability(struct pci_dev *, int);
#define pci_is_pcie(p) (pci_find_capability((p), 0x10) != 0)
#define pci_map_page(p, page, off, n, dir) ((page)->bus + (off))
#define pci_unmap_page(p, a, n, dir) ((void)(a))
#define pci_dma_mapping_error(p, a) (!(a))
#define dma_map_page(d, page, off, n, dir) ((page)->bus + (off))
#define dma_unmap_page(d, a, n, dir) ((void)(a))
int pci_save_state(struct pci_dev *);
void pci_restore_state(struct pci_dev *);
void pci_disable_device(struct pci_dev *);
int pci_enable_device(struct pci_dev *);
int pci_set_power_state(struct pci_dev *, int);
int pci_read_config_word(struct pci_dev *, int, u16 *);
int pci_write_config_word(struct pci_dev *, int, u16);
/* PCI bus mastering (Linux pci_set_master) is the owner's, enabled while a
 * client is open (the NV04 push buffer and every GART object need it). */
void ciuki_nv_pci_set_master(struct pci_dev *);
#define pci_set_master(p) ciuki_nv_pci_set_master(p)
int ciuki_nv_pci_read_config_dword(struct pci_dev *, int, u32 *);
int ciuki_nv_pci_write_config_dword(struct pci_dev *, int, u32);
#define pci_read_config_dword(p, o, v) ciuki_nv_pci_read_config_dword((p), (o), (v))
#define pci_write_config_dword(p, o, v) ciuki_nv_pci_write_config_dword((p), (o), (v))
#define swiotlb_nr_tbl() 0
#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
struct pci_dev *pci_get_bus_and_slot(unsigned, unsigned);
void pci_dev_put(struct pci_dev *);
#define pci_enable_msi(p) (-EINVAL)
#define pci_disable_msi(p) ((void)(p))
#define vga_client_register(p, c, a, d) ((void)(p), 0)
#define vga_switcheroo_register_client(p, a, b, c) 0
#define vga_switcheroo_unregister_client(p) ((void)(p))
#define vga_switcheroo_process_delayed_switch() 0
#define VGA_RSRC_LEGACY_IO 0x01
#define VGA_RSRC_LEGACY_MEM 0x02
#define VGA_RSRC_NORMAL_IO 0x04
#define VGA_RSRC_NORMAL_MEM 0x08
enum vga_switcheroo_state { VGA_SWITCHEROO_OFF, VGA_SWITCHEROO_ON };
#define drm_mtrr_add(b, s, f) 0
#define drm_mtrr_del(h, b, s, f) 0
#define DRM_MTRR_WC 1
struct apertures_struct { unsigned int count; struct aperture { resource_size_t base, size; } ranges[]; };
struct apertures_struct *ciuki_nv_alloc_apertures(unsigned int);
#define alloc_apertures(n) ciuki_nv_alloc_apertures(n)
/* The VBE/nv2d owner keeps the display: no framebuffer driver is removed. */
#define remove_conflicting_framebuffers(a, n, p) ((void)(a), (void)(p))

/* ---- interrupts ------------------------------------------------------------- */
typedef int irqreturn_t;
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define IRQF_SHARED 0x80
typedef irqreturn_t (*irq_handler_t)(int, void *);
struct tasklet_struct { void (*func)(unsigned long); unsigned long data; };
#define tasklet_init(t, f, d) ((t)->func = (f), (t)->data = (d))
#define tasklet_schedule(t) ((t)->func((t)->data))
#define tasklet_kill(t) ((void)(t))

/* ---- Linux v3.3 AGP personality over the requester-bound shared seam ------- */
#define AGP_USER_MEMORY (1u << 16)
#define AGP_USER_CACHED_MEMORY ((1u << 16) + 1)
#define PCI_AGP_COMMAND_FW 0x10
struct agp_bridge_data { struct ciuki_nv_port *port; };
struct agp_memory {
    struct list_head link;
    struct agp_bridge_data *bridge;
    struct page **pages;
    u32 *bus;
    unsigned long page_count, capacity;
    u32 handle;
    long start;
    bool pm_bound;
    int type, is_bound, is_flushed, allocated;
};
struct agp_memory *agp_allocate_memory(struct agp_bridge_data *, size_t, u32);
int agp_bind_memory(struct agp_memory *, long);
int agp_unbind_memory(struct agp_memory *);
void agp_free_memory(struct agp_memory *);
struct agp_kern_info { unsigned long aper_base; size_t aper_size; int cant_use_aperture; unsigned long mode; };
/* Private v3.3 head; never cast records from another Linux personality. */
struct ciuki_nv_agp_head { struct agp_kern_info agp_info; struct list_head memory; struct agp_bridge_data *bridge;
    int acquired, enabled; unsigned long mode, base; int agp_mtrr, cant_use_aperture; unsigned long page_mask; };
#define drm_pci_device_is_agp(dev) ((dev)->agp != NULL)

/* ---- consoles, misc headers ------------------------------------------------- */
#define console_lock() do { } while (0)
#define console_unlock() do { } while (0)
#define vgacon_text_force() 0
struct seq_file;
#define seq_printf(m, ...) ((void)(m), 0)
#define seq_puts(m, s) ((void)(m), 0)
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); };
struct acpi_bus_event { char device_class[20]; char bus_id[15]; u32 type; u32 data; };
#ifndef ENODATA
#define ENODATA 61
#endif
#define NOTIFY_OK 1
int register_acpi_notifier(struct notifier_block *);
int unregister_acpi_notifier(struct notifier_block *);
int power_supply_is_system_supplied(void);
struct kthread;
struct fb_info;
struct backlight_device;
struct acpi_device;
struct i2c_client;
/* linux/i2c.h records used by the original nouveau I2C/VBIOS/PM code. */
struct i2c_adapter;
struct i2c_msg;
struct i2c_algorithm { int (*master_xfer)(struct i2c_adapter *, struct i2c_msg *, int); u32 (*functionality)(struct i2c_adapter *); };
struct i2c_adapter { struct module *owner; unsigned int class; const struct i2c_algorithm *algo; void *algo_data;
    int timeout, retries, nr; struct device dev; char name[48];
    struct list_head registry_link, clients; bool registered; };
struct i2c_algo_bit_data { void *data; void (*setsda)(void *, int); void (*setscl)(void *, int);
    int (*getsda)(void *); int (*getscl)(void *); int (*pre_xfer)(struct i2c_adapter *);
    void (*post_xfer)(struct i2c_adapter *); int udelay, timeout; };
struct i2c_msg { u16 addr, flags, len; u8 *buf; };
struct i2c_board_info { char type[20]; unsigned short flags, addr; void *platform_data; };
struct i2c_device_id { char name[20]; unsigned long driver_data; };
struct i2c_driver { unsigned int class; int (*probe)(struct i2c_client *, const struct i2c_device_id *);
    int (*remove)(struct i2c_client *); int (*detect)(struct i2c_client *, struct i2c_board_info *);
    int (*suspend)(struct i2c_client *, pm_message_t); int (*resume)(struct i2c_client *);
    struct list_head registry_link; bool registered;
    const unsigned short *address_list;
    void (*alert)(struct i2c_client *, unsigned int);
    const struct i2c_device_id *id_table; struct { struct module *owner; const char *name; } driver; };
struct i2c_client { unsigned short flags, addr; char name[20]; struct i2c_adapter *adapter; struct device dev; struct i2c_driver *driver; struct list_head registry_link; };
#define i2c_adapter_id(a) ((a)->nr)
#define I2C_NAME_SIZE 20
#define I2C_M_RD 0x0001
#define I2C_FUNC_I2C 0x00000001
#define I2C_FUNC_10BIT_ADDR 0x00000002
#define I2C_FUNC_SMBUS_BLOCK_PROC_CALL 0x00008000
#define I2C_FUNC_SMBUS_READ_BLOCK_DATA 0x01000000
#define I2C_FUNC_SMBUS_EMUL 0x0eff0008
#define I2C_SMBUS_READ 1
#define I2C_SMBUS_WRITE 0
#define I2C_SMBUS_BYTE_DATA 2
#define I2C_SMBUS_BYTE 1
#define I2C_SMBUS_WORD_DATA 3
#define I2C_FUNC_SMBUS_BYTE 0x00060000u
#define I2C_FUNC_SMBUS_BYTE_DATA 0x00180000u
#define I2C_FUNC_SMBUS_WORD_DATA 0x00600000u
#define I2C_CLASS_HWMON 1u
#define I2C_CLIENT_END 0xfffeu
#define I2C_CLIENT_PEC 4u
#define I2C_PROTOCOL_SMBUS_ALERT 0u
#ifndef EBADMSG
#define EBADMSG 74
#endif
union i2c_smbus_data { u8 byte; u16 word; u8 block[34]; };
static inline void i2c_set_adapdata(struct i2c_adapter *a, void *d) { a->dev.driver_data = d; }
int i2c_add_adapter(struct i2c_adapter *);
void i2c_del_adapter(struct i2c_adapter *);
int i2c_transfer(struct i2c_adapter *, struct i2c_msg *, int);
s32 i2c_smbus_xfer(struct i2c_adapter *, u16, unsigned short, char, u8, int, union i2c_smbus_data *);
int i2c_register_driver(struct module *, struct i2c_driver *);
#define i2c_add_driver(d) i2c_register_driver(THIS_MODULE, d)
#define to_i2c_adapter(d) container_of(d, struct i2c_adapter, dev)
#define to_i2c_client(d) container_of(d, struct i2c_client, dev)
#define i2c_get_clientdata(c) ((c)->dev.driver_data)
#define i2c_set_clientdata(c, p) ((c)->dev.driver_data = (p))
static inline int i2c_check_functionality(struct i2c_adapter *a, u32 mask)
{ return a && a->algo && a->algo->functionality && (a->algo->functionality(a) & mask) == mask; }
struct i2c_client *i2c_new_dummy(struct i2c_adapter *, u16);
s32 i2c_smbus_read_byte(const struct i2c_client *);
s32 i2c_smbus_write_byte(const struct i2c_client *, u8);
s32 i2c_smbus_read_byte_data(const struct i2c_client *, u8);
s32 i2c_smbus_write_byte_data(const struct i2c_client *, u8, u8);
s32 i2c_smbus_read_word_data(const struct i2c_client *, u8);
s32 i2c_smbus_write_word_data(const struct i2c_client *, u8, u16);
static inline s32 i2c_smbus_read_word_swapped(const struct i2c_client *c, u8 reg)
{ s32 v = i2c_smbus_read_word_data(c, reg); return v < 0 ? v : swab16(v); }
static inline s32 i2c_smbus_write_word_swapped(const struct i2c_client *c, u8 reg, u16 v)
{ return i2c_smbus_write_word_data(c, reg, swab16(v)); }
int kstrtol(const char *, unsigned int, long *);
int kstrtoul(const char *, unsigned int, unsigned long *);
#define strict_strtol kstrtol
#define strict_strtoul kstrtoul
size_t strlcpy(char *, const char *, size_t);
#define DIV_ROUND_CLOSEST(x, d) ({ __typeof__(x) _x = (x); __typeof__(d) _d = (d); (_x >= 0 ? _x + _d / 2 : _x - _d / 2) / _d; })
#define SENSORS_LIMIT(v, low, high) min(max((v), (low)), (high))
void i2c_del_driver(struct i2c_driver *);
#define I2C_MODULE_PREFIX "i2c:"
#define I2C_BOARD_INFO(n, a) .type = n, .addr = a
int request_module(const char *, ...);
struct i2c_client *i2c_new_device(struct i2c_adapter *, const struct i2c_board_info *);
void i2c_unregister_device(struct i2c_client *);
int i2c_master_send(const struct i2c_client *, const char *, int);
int i2c_master_recv(const struct i2c_client *, char *, int);
/* Original PCI-ROM API over an owner-owned bounded snapshot. */
int pci_enable_rom(struct pci_dev *);
void pci_disable_rom(struct pci_dev *);
void *pci_map_rom(struct pci_dev *, size_t *);
void pci_unmap_rom(struct pci_dev *, void *);
struct io_mapping { resource_size_t base; unsigned long size; void *mapping; };
struct io_mapping *io_mapping_create_wc(resource_size_t, unsigned long);
void io_mapping_free(struct io_mapping *);
void *io_mapping_map_atomic_wc(struct io_mapping *, unsigned long);
void io_mapping_unmap_atomic(void *);
int strcasecmp(const char *, const char *);

/* linux/fb.h records named by drm_fb_helper.h. */
struct fb_var_screeninfo { u32 xres, yres, xres_virtual, yres_virtual, xoffset, yoffset, bits_per_pixel; };
struct fb_fix_screeninfo { unsigned long smem_start; u32 smem_len, line_length; };
struct fb_cmap { u32 start, len; u16 *red, *green, *blue, *transp; };
struct fb_fillrect; struct fb_copyarea; struct fb_image;
#define FB_BLANK_UNBLANK 0
struct fb_ops;
/* hdmi/edid helpers are display code. */
struct hdmi_avi_infoframe;
#endif
