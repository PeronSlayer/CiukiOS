/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: the Linux kernel services that the unmodified Linux
 * stable v6.1.100 units of the vmwgfx port call (drivers/gpu/drm/vmwgfx:
 * vmwgfx_cmd.c, vmwgfx_cmdbuf.c, vmwgfx_irq.c, vmwgfx_fence.c,
 * vmwgfx_devcaps.c, ttm_object.c; drivers/gpu/drm/drm_mm.c,
 * drivers/dma-buf/dma-fence.c, lib/rbtree.c) and the vendored upstream
 * DRM/TTM headers they include. Every <linux/...>, <asm/...> and
 * <trace/...> header those files include resolves to a one-line header in
 * this directory that includes this file, except the vendored upstream
 * headers (third_party/linux-vmwgfx-6.1.100/include). Semantics follow
 * Linux v6.1.100; each difference is stated next to the item and in
 * docs/design/f7-family-vmware-svga3d.md (section fx-svga).
 *
 * Execution model (the nouveau port's, docs/validation/fx-mesanv.md): one
 * port operation runs at a time under the render3d service reservation, so
 * spinlocks, mutexes, rw-semaphores and RCU are bookkeeping only. The SVGA
 * interrupt (SVGA_IRQSTATUS_PORT) is delivered to the original
 * vmw_irq_handler/vmw_thread_fn pair that vmw_irq_install registers, from
 * every wait point (ciuki_vmw_wait_step: schedule, delays, wait queues,
 * dma_fence waits) and after every port operation. Register, FIFO and DMA
 * memory access goes through the owner's callbacks (vmw_port.h).
 * Freestanding: only compiler headers, never the host or kernel libc. */
#ifndef CIUKI_VMWGFX_LINUX_H
#define CIUKI_VMWGFX_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>

/* ---- configuration: what Linux v6.1 sees (x86, no SMP, no debug) ------------ */
#define CONFIG_X86 1
#if __SIZEOF_POINTER__ == 4
#define CONFIG_X86_32 1
#else
#define CONFIG_X86_64 1
#define CONFIG_64BIT 1
#endif
#define BITS_PER_LONG (__SIZEOF_LONG__ * 8)
#define BITS_PER_TYPE(type) (sizeof(type) * 8)   /* linux/bitops.h */
#define BITS_PER_BYTE 8
#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL << PAGE_SHIFT)
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PAGE_ALIGN(x) ALIGN((x), PAGE_SIZE)
#define PFN_UP(x) (((x) + PAGE_SIZE - 1) >> PAGE_SHIFT)
#define THIS_MODULE ((struct module *)0)
#define KBUILD_MODNAME "vmwgfx"
#define LINUX_VERSION_MAJOR 6
#define LINUX_VERSION_PATCHLEVEL 1
#define LINUX_VERSION_SUBLEVEL 100
#define UTS_RELEASE "6.1.100"
#define IS_ENABLED(option) 0
#define IS_BUILTIN(option) 0
#define IS_REACHABLE(option) 0

/* ---- linux/types.h, linux/compiler*.h ------------------------------------ */
/* include/asm-generic/int-ll64.h: 64-bit types are long long everywhere. */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef u16 __le16; typedef u32 __le32; typedef u64 __le64;
typedef u16 __be16; typedef u32 __be32; typedef u64 __be64;
typedef u16 __sum16; typedef u32 __wsum;
typedef unsigned long uintptr_t_kernel;
#if __SIZEOF_POINTER__ == 4
typedef u32 dma_addr_t;   /* i686 without CONFIG_ARCH_DMA_ADDR_T_64BIT */
typedef u32 phys_addr_t;  /* i686 without PAE */
#else
typedef u64 dma_addr_t;
typedef u64 phys_addr_t;
#endif
typedef phys_addr_t resource_size_t;
typedef unsigned int gfp_t;
typedef unsigned int fmode_t;
typedef long long loff_t;
typedef int pid_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;
typedef unsigned short umode_t;
typedef long ssize_t;
typedef unsigned long pgoff_t;
typedef unsigned long irq_hw_number_t;
typedef u64 sector_t;
typedef s64 time64_t;
typedef size_t __kernel_size_t;
typedef ssize_t __kernel_ssize_t;
typedef long __kernel_long_t;
typedef unsigned long __kernel_ulong_t;
typedef long __kernel_off_t;
typedef long off_t;
#define __iomem
#define __user
#define __force
#define __rcu
#define __kernel
#define __percpu
#define __bitwise
#define __private
#define __init
#define __exit
#define __initdata
#define __read_mostly
#define __ro_after_init
#define __cold
#define __must_check
#define __malloc
#define __randomize_layout
#define __no_randomize_layout
#define __acquires(x)
#define __releases(x)
#define __must_hold(x)
#define __cond_lock(x, c) (c)
#define __always_unused __attribute__((unused))
#define __maybe_unused __attribute__((unused))
#define __used __attribute__((used))
#define __packed __attribute__((packed))
#define __aligned(n) __attribute__((aligned(n)))
#define __attribute_const__ __attribute__((const))
#define __pure __attribute__((pure))
#define __printf(a, b) __attribute__((format(printf, a, b)))
#define __scanf(a, b) __attribute__((format(scanf, a, b)))
#define __weak __attribute__((weak))
#define __noreturn __attribute__((noreturn))
#define __counted_by(m)
#define noinline __attribute__((noinline))
#define notrace
#define __always_inline inline __attribute__((always_inline))
#define __flatten
#define fallthrough __attribute__((__fallthrough__))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define barrier() __asm__ __volatile__("" ::: "memory")
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v) do { *(volatile __typeof__(x) *)&(x) = (v); } while (0)
#define __stringify_1(...) #__VA_ARGS__
#define __stringify(...) __stringify_1(__VA_ARGS__)
#define ___PASTE(a, b) a##b
#define __PASTE(a, b) ___PASTE(a, b)
#define __UNIQUE_ID(prefix) __PASTE(__PASTE(__UNIQUE_ID_, prefix), __COUNTER__)
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234
#endif
#define typeof __typeof__
#define __same_type(a, b) __builtin_types_compatible_p(__typeof__(a), __typeof__(b))
#define __must_be_array(a) 0
#define BUILD_BUG_ON(c) ((void)sizeof(char[1 - 2 * !!(c)]))
#define BUILD_BUG_ON_MSG(c, msg) BUILD_BUG_ON(c)
#define BUILD_BUG_ON_ZERO(e) ((int)(sizeof(struct { int:(-!!(e)); })))
#define BUILD_BUG() do { } while (0)
#define BUILD_BUG_ON_INVALID(e) ((void)(sizeof((long)(e))))
#ifndef static_assert
#define static_assert(expr, ...) _Static_assert(expr, #expr)
#endif
#define offsetofend(T, m) (offsetof(T, m) + sizeof(((T *)0)->m))
#define sizeof_field(T, m) sizeof(((T *)0)->m)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define container_of_const(ptr, type, member) container_of(ptr, type, member)
#define struct_size(p, member, n) (sizeof(*(p)) + sizeof(*(p)->member) * (size_t)(n))
#define array_size(a, b) ((size_t)(a) * (size_t)(b))
#define flex_array_size(p, member, n) (sizeof(*(p)->member) * (size_t)(n))
#define check_add_overflow(a, b, d) __builtin_add_overflow(a, b, d)
#define check_mul_overflow(a, b, d) __builtin_mul_overflow(a, b, d)
#define check_sub_overflow(a, b, d) __builtin_sub_overflow(a, b, d)
#define DECLARE_FLEX_ARRAY(type, name) struct { struct { } __empty_##name; type name[]; }

/* ---- errno (include/uapi/asm-generic/errno*.h, include/linux/errno.h) ------- */
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define ECHILD 10
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define ENODEV 19
#define EINVAL 22
#define ENFILE 23
#define ENOTTY 25
#define ENOSPC 28
#define ESPIPE 29
#define ERANGE 34
#define EDEADLK 35
#define ENOSYS 38
#define ENODATA 61
#define ETIME 62
#define ENOLINK 67
#define EPROTO 71
#define EOVERFLOW 75
#define EILSEQ 84
#define EOPNOTSUPP 95
#define EALREADY 114
#define ETIMEDOUT 110
#define ECANCELED 125
#define ERESTARTSYS 512
#define ERESTARTNOINTR 513
#define ERESTARTNOHAND 514         /* include/linux/errno.h */
#define ERESTART_RESTARTBLOCK 516  /* include/linux/errno.h */
#define ENOTSUPP 524
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) unlikely((unsigned long)(void *)(x) >= (unsigned long)-MAX_ERRNO)
static inline void *ERR_PTR(long e) { return (void *)e; }
static inline long PTR_ERR(const void *p) { return (long)p; }
static inline bool IS_ERR(const void *p) { return IS_ERR_VALUE((unsigned long)p); }
static inline bool IS_ERR_OR_NULL(const void *p) { return !p || IS_ERR(p); }
static inline void *ERR_CAST(const void *p) { return (void *)p; }
static inline int PTR_ERR_OR_ZERO(const void *p) { return IS_ERR(p) ? (int)PTR_ERR(p) : 0; }

/* ---- string, kernel.h, math ---------------------------------------------- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
size_t ciuki_vmw_strscpy(char *, const char *, size_t);
#define strscpy(d, s, n) ((ssize_t)ciuki_vmw_strscpy((d), (s), (n)))
#define strlcpy(d, s, n) ciuki_vmw_strscpy((d), (s), (n))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define min(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a < _b ? _a : _b; })
#define max(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a > _b ? _a : _b; })
#define min3(a, b, c) min(min(a, b), c)
#define max3(a, b, c) max(max(a, b), c)
#define min_t(t, a, b) ({ t _a = (a); t _b = (b); _a < _b ? _a : _b; })
#define max_t(t, a, b) ({ t _a = (a); t _b = (b); _a > _b ? _a : _b; })
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define clamp_t(t, v, lo, hi) min_t(t, max_t(t, v, lo), hi)
#define clamp_val(v, lo, hi) clamp_t(__typeof__(v), v, lo, hi)
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define DIV_ROUND_UP_ULL(n, d) DIV_ROUND_UP((unsigned long long)(n), (d))
#define DIV_ROUND_CLOSEST(x, d) (((x) + ((d) / 2)) / (d))
#define ALIGN(x, a) (((x) + ((__typeof__(x))(a) - 1)) & ~((__typeof__(x))(a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((__typeof__(x))(a) - 1))
#define PTR_ALIGN(p, a) ((__typeof__(p))ALIGN((unsigned long)(p), (a)))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define round_up(x, y) ((((x) - 1) | ((__typeof__(x))((y) - 1))) + 1)
#define round_down(x, y) ((x) & ~((__typeof__(x))((y) - 1)))
#define rounddown(x, y) ({ __typeof__(x) _x = (x); _x - (_x % (y)); })
#define upper_32_bits(n) ((u32)(((u64)(n)) >> 32))
#define lower_32_bits(n) ((u32)((n) & 0xffffffff))
#define BIT(n) (1UL << (n))
#define BIT_ULL(n) (1ULL << (n))
#define BIT_MASK(nr) (1UL << ((nr) % BITS_PER_LONG))
#define BIT_WORD(nr) ((nr) / BITS_PER_LONG)
#define GENMASK(h, l) (((~0UL) - (1UL << (l)) + 1) & (~0UL >> (BITS_PER_LONG - 1 - (h))))
#define GENMASK_ULL(h, l) (((~0ULL) - (1ULL << (l)) + 1) & (~0ULL >> (64 - 1 - (h))))
#define DMA_BIT_MASK(n) (((n) >= 64) ? ~0ULL : ((1ULL << (n)) - 1))
#define U8_MAX ((u8)~0U)
#define U16_MAX ((u16)~0U)
#define U32_MAX ((u32)~0U)
#define S32_MAX ((s32)(U32_MAX >> 1))
#define S32_MIN ((s32)(-S32_MAX - 1))
#define U64_MAX ((u64)~0ULL)
#define S64_MAX ((s64)(U64_MAX >> 1))
#define S64_MIN ((s64)(-S64_MAX - 1))
#define SIZE_MAX_KERNEL (~(size_t)0)
#define swap(a, b) do { __typeof__(a) _t = (a); (a) = (b); (b) = _t; } while (0)
#define hweight32(x) ((unsigned)__builtin_popcount(x))
#define hweight64(x) ((unsigned)__builtin_popcountll(x))
#define hweight_long(x) ((unsigned)__builtin_popcountl(x))
#define ffs(x) __builtin_ffs(x)
static inline unsigned long __ffs(unsigned long x) { return (unsigned long)__builtin_ctzl(x); }
/* include/asm-generic/bitops/__fls.h generic___fls: 0 for 0 (the x86 bsr
 * result is undefined there; ttm_pool_alloc evaluates __fls(0) in its loop
 * step right before the loop ends, ttm_pool.c:446-448). */
static inline unsigned long __fls(unsigned long x) { return x ? BITS_PER_LONG - 1 - (unsigned long)__builtin_clzl(x) : 0; }
static inline int fls(unsigned int x) { return x ? 32 - __builtin_clz(x) : 0; }
static inline int fls64(u64 x) { return x ? 64 - __builtin_clzll(x) : 0; }
static inline int fls_long(unsigned long x) { return x ? BITS_PER_LONG - __builtin_clzl(x) : 0; }
static inline int ilog2_u64(u64 n) { return 63 - __builtin_clzll(n); }
#define ilog2(n) ilog2_u64((u64)(n))
static inline bool is_power_of_2(unsigned long n) { return n && !(n & (n - 1)); }
static inline unsigned long roundup_pow_of_two(unsigned long n) { return n <= 1 ? 1 : 1UL << fls_long(n - 1); }
static inline unsigned long rounddown_pow_of_two(unsigned long n) { return 1UL << (fls_long(n) - 1); }
static inline int get_count_order(unsigned int count) { return count == 0 ? -1 : fls(--count); }
#define order_base_2(n) ((n) > 1 ? ilog2((n) - 1) + 1 : 0)
/* 64-bit division without libgcc: the kernel has no __udivdi3 (port.c). */
u64 ciuki_vmw_div64(u64 n, u32 d, u32 *rem);
#define do_div(n, base) ({ u32 _rem; (n) = ciuki_vmw_div64((n), (base), &_rem); _rem; })
static inline u64 div_u64(u64 n, u32 d) { u32 r; return ciuki_vmw_div64(n, d, &r); }
static inline u64 div_u64_rem(u64 n, u32 d, u32 *r) { return ciuki_vmw_div64(n, d, r); }
u64 ciuki_vmw_div64_64(u64 n, u64 d, u64 *rem);
static inline u64 div64_u64(u64 n, u64 d) { u64 r; return ciuki_vmw_div64_64(n, d, &r); }
static inline u64 div64_u64_rem(u64 n, u64 d, u64 *r) { return ciuki_vmw_div64_64(n, d, r); }
static inline u64 mul_u32_u32(u32 a, u32 b) { return (u64)a * b; }
static inline u16 swab16(u16 v) { return (u16)(v << 8 | v >> 8); }
static inline u32 swab32(u32 v) { return __builtin_bswap32(v); }
#define cpu_to_le16(v) ((u16)(v))
#define cpu_to_le32(v) ((u32)(v))
#define cpu_to_le64(v) ((u64)(v))
#define le16_to_cpu(v) ((u16)(v))
#define le32_to_cpu(v) ((u32)(v))
#define le64_to_cpu(v) ((u64)(v))
#define cpu_to_be32(v) __builtin_bswap32(v)
#define be32_to_cpu(v) __builtin_bswap32(v)

/* ---- BUG/WARN: a broken upstream invariant stops the port, not the kernel ---
 * Linux BUG() oopses the process; here it quarantines the port: the call
 * records the site and the current operation unwinds through
 * ciuki_vmw_bug (port.c), which never returns into upstream code. */
__attribute__((noreturn)) void ciuki_vmw_bug(const char *file, int line);
#define BUG() ciuki_vmw_bug(__FILE__, __LINE__)
#define BUG_ON(c) do { if (unlikely(c)) BUG(); } while (0)
int ciuki_vmw_warn(const char *file, int line);
#define WARN_ON(c) ({ int _w = !!(c); if (unlikely(_w)) ciuki_vmw_warn(__FILE__, __LINE__); unlikely(_w); })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define WARN(c, ...) WARN_ON(c)
#define WARN_ONCE(c, ...) WARN_ON(c)
#define WARN_ON_SMP(c) 0
#define lockdep_assert_held(l) do { (void)(l); } while (0)
#define lockdep_assert_held_once(l) do { (void)(l); } while (0)
#define lockdep_assert_held_write(l) do { (void)(l); } while (0)
#define lockdep_assert_not_held(l) do { (void)(l); } while (0)
#define lockdep_assert_irqs_disabled() do { } while (0)
#define lock_is_held(l) 1
#define might_sleep() do { } while (0)
#define might_lock(l) do { (void)(l); } while (0)
#define cond_resched() ciuki_vmw_wait_step()
#define cpu_relax() ciuki_vmw_wait_step()
#define EXPORT_SYMBOL(s)
#define EXPORT_SYMBOL_GPL(s)
#define EXPORT_SYMBOL_NS_GPL(s, n)
#define MODULE_AUTHOR(s)
#define MODULE_DESCRIPTION(s)
#define MODULE_LICENSE(s)
#define MODULE_VERSION(s)
#define MODULE_PARM_DESC(n, s)
#define MODULE_DEVICE_TABLE(t, n)
#define MODULE_IMPORT_NS(n)
/* Module parameters (moduleparam.h): each one gets an accessor
 * ciuki_vmw_param_<name>() returning the parameter variable, which the
 * glue sets before module_init the way a Linux command line
 * `vmwgfx.<name>=<value>` would (only vmwgfx.force_coherent=1 is set,
 * device.c; the combined object keeps these symbols local). */
#define module_param_named(n, v, t, p) \
    __typeof__(v) *ciuki_vmw_param_##n(void); \
    __typeof__(v) *ciuki_vmw_param_##n(void) { return &(v); }
#define module_param(v, t, p) module_param_named(v, v, t, p)
struct module;

/* ---- printk and device messages: the owner's log callback (port.c) ------- */
__printf(1, 2) int _printk(const char *, ...);
#define printk(...) _printk(__VA_ARGS__)
#define printk_once(...) _printk(__VA_ARGS__)
#define printk_ratelimited(...) _printk(__VA_ARGS__)
#define KERN_SOH "\001"
#define KERN_EMERG KERN_SOH "0"
#define KERN_ALERT KERN_SOH "1"
#define KERN_CRIT KERN_SOH "2"
#define KERN_ERR KERN_SOH "3"
#define KERN_WARNING KERN_SOH "4"
#define KERN_NOTICE KERN_SOH "5"
#define KERN_INFO KERN_SOH "6"
#define KERN_DEBUG KERN_SOH "7"
#define KERN_CONT KERN_SOH "c"
#ifndef pr_fmt
#define pr_fmt(fmt) fmt
#endif
#define pr_err(fmt, ...) _printk(KERN_ERR pr_fmt(fmt), ##__VA_ARGS__)
#define pr_warn(fmt, ...) _printk(KERN_WARNING pr_fmt(fmt), ##__VA_ARGS__)
#define pr_warn_once(fmt, ...) pr_warn(fmt, ##__VA_ARGS__)
#define pr_info(fmt, ...) _printk(KERN_INFO pr_fmt(fmt), ##__VA_ARGS__)
#define pr_notice(fmt, ...) _printk(KERN_NOTICE pr_fmt(fmt), ##__VA_ARGS__)
#define pr_debug(fmt, ...) ((void)0)
#define pr_cont(fmt, ...) _printk(KERN_CONT fmt, ##__VA_ARGS__)
#define no_printk(fmt, ...) ((void)0)
struct va_format { const char *fmt; va_list *va; };
int ciuki_vmw_vsnprintf(char *, size_t, const char *, va_list);
__printf(3, 4) int ciuki_vmw_snprintf(char *, size_t, const char *, ...);
#define snprintf ciuki_vmw_snprintf
#define vsnprintf ciuki_vmw_vsnprintf
#define scnprintf ciuki_vmw_snprintf
struct device;
__printf(3, 4) void ciuki_vmw_dev_printk(const char *level, const struct device *, const char *, ...);
#define dev_err(d, fmt, ...) ciuki_vmw_dev_printk(KERN_ERR, (d), fmt, ##__VA_ARGS__)
#define dev_warn(d, fmt, ...) ciuki_vmw_dev_printk(KERN_WARNING, (d), fmt, ##__VA_ARGS__)
#define dev_notice(d, fmt, ...) ciuki_vmw_dev_printk(KERN_NOTICE, (d), fmt, ##__VA_ARGS__)
#define dev_info(d, fmt, ...) ciuki_vmw_dev_printk(KERN_INFO, (d), fmt, ##__VA_ARGS__)
#define dev_dbg(d, fmt, ...) ((void)(d))
#define dev_err_once dev_err
#define dev_warn_once dev_warn
#define dev_info_once dev_info
#define dev_notice_once dev_notice
#define dev_dbg_once dev_dbg
#define dev_err_ratelimited dev_err
#define dev_warn_ratelimited dev_warn
#define dev_info_ratelimited dev_info
#define dev_notice_ratelimited dev_notice
#define dev_dbg_ratelimited dev_dbg
#define dev_printk(l, d, fmt, ...) ciuki_vmw_dev_printk((l), (d), fmt, ##__VA_ARGS__)
struct _ddebug;               /* no CONFIG_DYNAMIC_DEBUG */
struct ratelimit_state { int interval, burst; };
#define DEFINE_RATELIMIT_STATE(name, i, b) struct ratelimit_state name = { (i), (b) }
#define __ratelimit(rs) 1
#define DEFAULT_RATELIMIT_INTERVAL (5 * HZ)
#define DEFAULT_RATELIMIT_BURST 10

/* ---- port execution hooks (port.c) --------------------------------------- */
/* One wait step: deliver a pending SVGA interrupt to the registered upstream
 * handler pair, run due work items and let the owner advance (on the host:
 * the device model). */
void ciuki_vmw_wait_step(void);
unsigned long ciuki_vmw_jiffies(void);
u64 ciuki_vmw_now_ns(void);
void ciuki_vmw_udelay(unsigned long);

/* ---- time ------------------------------------------------------------------ */
#define HZ 1000
#define MAX_SCHEDULE_TIMEOUT LONG_MAX
#define NSEC_PER_USEC 1000L
#define NSEC_PER_MSEC 1000000L
#define NSEC_PER_SEC 1000000000L
#define USEC_PER_MSEC 1000L
#define USEC_PER_SEC 1000000L
#define MSEC_PER_SEC 1000L
#define jiffies ciuki_vmw_jiffies()
#define jiffies_64 ((u64)ciuki_vmw_jiffies())
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_before_eq(a, b) time_after_eq(b, a)
#define time_is_before_jiffies(a) time_after(jiffies, a)
static inline unsigned long msecs_to_jiffies(unsigned int m) { return m; }
static inline unsigned int jiffies_to_msecs(unsigned long j) { return (unsigned int)j; }
static inline unsigned int jiffies_to_usecs(unsigned long j) { return (unsigned int)(j * 1000); }
static inline unsigned long usecs_to_jiffies(unsigned int u) { return (u + 999) / 1000; }
static inline unsigned long nsecs_to_jiffies(u64 n) { u32 r; return (unsigned long)ciuki_vmw_div64(n, 1000000, &r); }
static inline u64 nsecs_to_jiffies64(u64 n) { u32 r; return ciuki_vmw_div64(n, 1000000, &r); }
#define udelay(n) ciuki_vmw_udelay(n)
#define ndelay(n) ciuki_vmw_udelay(((n) + 999) / 1000)
#define mdelay(n) ciuki_vmw_udelay((unsigned long)(n) * 1000)
#define msleep(n) ciuki_vmw_udelay((unsigned long)(n) * 1000)
#define usleep_range(a, b) ciuki_vmw_udelay(a)
typedef s64 ktime_t;
static inline ktime_t ktime_get(void) { return (ktime_t)ciuki_vmw_now_ns(); }
static inline ktime_t ktime_get_raw(void) { return ktime_get(); }
static inline ktime_t ktime_add_us(ktime_t t, u64 us) { return t + (s64)us * 1000; }
static inline ktime_t ktime_add_ns(ktime_t t, u64 ns) { return t + (s64)ns; }
static inline ktime_t ktime_sub(ktime_t a, ktime_t b) { return a - b; }
static inline ktime_t ns_to_ktime(u64 ns) { return (ktime_t)ns; }
static inline s64 ktime_to_ns(ktime_t t) { return t; }
static inline s64 ktime_to_us(ktime_t t) { u32 r; return t >= 0 ? (s64)ciuki_vmw_div64((u64)t, 1000, &r) : -(s64)ciuki_vmw_div64((u64)0 - (u64)t, 1000, &r); }
static inline s64 ktime_us_delta(ktime_t a, ktime_t b) { return ktime_to_us(a - b); }
static inline u64 ktime_get_ns(void) { return ciuki_vmw_now_ns(); }
static inline u64 ktime_get_mono_fast_ns(void) { return ciuki_vmw_now_ns(); }
static inline bool ktime_after(ktime_t a, ktime_t b) { return a > b; }
static inline bool ktime_before(ktime_t a, ktime_t b) { return a < b; }
#define KTIME_MAX ((s64)~((u64)1 << 63))
struct timespec64 { time64_t tv_sec; long tv_nsec; };
/* kernel/time/time.c ns_to_timespec64 (div_s64_rem: no libgcc division). */
static inline struct timespec64 ns_to_timespec64(s64 ns)
{
    struct timespec64 t = { 0, 0 };
    u32 rem;
    if (ns >= 0) { t.tv_sec = (time64_t)ciuki_vmw_div64((u64)ns, NSEC_PER_SEC, &rem); t.tv_nsec = (long)rem; }
    else {
        t.tv_sec = -(time64_t)ciuki_vmw_div64((u64)0 - (u64)ns, NSEC_PER_SEC, &rem);
        if (rem) { t.tv_sec--; t.tv_nsec = NSEC_PER_SEC - (long)rem; }
    }
    return t;
}
static inline void ktime_get_ts64(struct timespec64 *t) { *t = ns_to_timespec64((s64)ciuki_vmw_now_ns()); }
static inline struct timespec64 ktime_to_timespec64(ktime_t t) { return ns_to_timespec64(t); }
enum hrtimer_mode { HRTIMER_MODE_ABS, HRTIMER_MODE_REL };

/* ---- atomics, bitops, barriers --------------------------------------------- */
typedef struct { int counter; } atomic_t;
typedef struct { s64 counter; } atomic64_t;
typedef atomic_t atomic_long_t_int;
typedef struct { long counter; } atomic_long_t;
#define ATOMIC_INIT(i) { (i) }
#define ATOMIC64_INIT(i) { (i) }
#define atomic_read(v) READ_ONCE((v)->counter)
#define atomic_set(v, i) WRITE_ONCE((v)->counter, (i))
#define atomic_inc(v) ((void)((v)->counter++))
#define atomic_dec(v) ((void)((v)->counter--))
#define atomic_add(i, v) ((void)((v)->counter += (i)))
#define atomic_sub(i, v) ((void)((v)->counter -= (i)))
#define atomic_inc_return(v) (++(v)->counter)
#define atomic_dec_return(v) (--(v)->counter)
#define atomic_add_return(i, v) ((v)->counter += (i))
#define atomic_sub_return(i, v) ((v)->counter -= (i))
#define atomic_fetch_add(i, v) ({ int _o = (v)->counter; (v)->counter += (i); _o; })
#define atomic_dec_and_test(v) (--(v)->counter == 0)
#define atomic_inc_and_test(v) (++(v)->counter == 0)
#define atomic_sub_and_test(i, v) (((v)->counter -= (i)) == 0)
static inline int atomic_cmpxchg(atomic_t *v, int old, int new_)
{ int r = v->counter; if (r == old) v->counter = new_; return r; }
static inline int atomic_xchg(atomic_t *v, int new_) { int r = v->counter; v->counter = new_; return r; }
static inline int atomic_add_unless(atomic_t *v, int a, int u)
{ if (v->counter == u) return 0; v->counter += a; return 1; }
#define atomic_inc_not_zero(v) atomic_add_unless((v), 1, 0)
#define atomic64_read(v) READ_ONCE((v)->counter)
#define atomic64_set(v, i) WRITE_ONCE((v)->counter, (i))
#define atomic64_inc(v) ((void)((v)->counter++))
#define atomic64_add(i, v) ((void)((v)->counter += (i)))
#define atomic64_sub(i, v) ((void)((v)->counter -= (i)))
#define atomic64_inc_return(v) (++(v)->counter)
#define atomic64_add_return(i, v) ((v)->counter += (i))
#define atomic64_fetch_add(i, v) ({ s64 _o = (v)->counter; (v)->counter += (i); _o; })
#define atomic_long_read(v) READ_ONCE((v)->counter)
#define atomic_long_set(v, i) WRITE_ONCE((v)->counter, (i))
#define atomic_long_add(i, v) ((void)((v)->counter += (i)))
#define atomic_long_sub(i, v) ((void)((v)->counter -= (i)))
/* The single-operation execution model makes these plain read-modify-writes;
 * the IRQ top half runs only from the port's own wait points (see top). */
#define cmpxchg(p, o, n) ({ __typeof__(*(p)) _o = (o), _r = *(p); if (_r == _o) *(p) = (n); _r; })
#define xchg(p, n) ({ __typeof__(*(p)) _r = *(p); *(p) = (n); _r; })
#define try_cmpxchg(p, po, n) ({ __typeof__(*(p)) _r = cmpxchg((p), *(po), (n)); bool _ok = _r == *(po); if (!_ok) *(po) = _r; _ok; })
#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define rmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define wmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define smp_mb() mb()
#define smp_rmb() rmb()
#define smp_wmb() wmb()
#define smp_mb__before_atomic() mb()
#define smp_mb__after_atomic() mb()
#define smp_store_mb(v, x) do { WRITE_ONCE(v, x); mb(); } while (0)
#define smp_store_release(p, v) do { mb(); WRITE_ONCE(*(p), (v)); } while (0)
#define smp_load_acquire(p) ({ __typeof__(*(p)) _v = READ_ONCE(*(p)); mb(); _v; })
#define BITS_TO_LONGS(n) DIV_ROUND_UP(n, BITS_PER_LONG)
#define DECLARE_BITMAP(name, bits) unsigned long name[BITS_TO_LONGS(bits)]
/* Atomic as on Linux: vmw_irq_handler (IRQ context, vmw_port_interrupt)
 * and vmw_thread_fn share irqthread_pending through these. */
static inline void set_bit(long nr, volatile unsigned long *a)
{ __atomic_fetch_or(&a[nr / BITS_PER_LONG], 1UL << (nr % BITS_PER_LONG), __ATOMIC_SEQ_CST); }
static inline void clear_bit(long nr, volatile unsigned long *a)
{ __atomic_fetch_and(&a[nr / BITS_PER_LONG], ~(1UL << (nr % BITS_PER_LONG)), __ATOMIC_SEQ_CST); }
static inline bool test_bit(long nr, const volatile unsigned long *a) { return (a[nr / BITS_PER_LONG] >> (nr % BITS_PER_LONG)) & 1; }
static inline bool test_and_set_bit(long nr, volatile unsigned long *a)
{ unsigned long m = 1UL << (nr % BITS_PER_LONG); return (__atomic_fetch_or(&a[nr / BITS_PER_LONG], m, __ATOMIC_SEQ_CST) & m) != 0; }
static inline bool test_and_clear_bit(long nr, volatile unsigned long *a)
{ unsigned long m = 1UL << (nr % BITS_PER_LONG); return (__atomic_fetch_and(&a[nr / BITS_PER_LONG], ~m, __ATOMIC_SEQ_CST) & m) != 0; }
#define __set_bit set_bit
#define __clear_bit clear_bit
#define __test_and_set_bit test_and_set_bit
#define __test_and_clear_bit test_and_clear_bit
#define clear_bit_unlock clear_bit
#define test_and_set_bit_lock test_and_set_bit
static inline void bitmap_zero(unsigned long *d, unsigned int n) { memset(d, 0, BITS_TO_LONGS(n) * sizeof(long)); }
unsigned long ciuki_vmw_find_next_bit(const unsigned long *, unsigned long, unsigned long, bool);
#define find_next_bit(a, s, o) ciuki_vmw_find_next_bit((a), (s), (o), true)
#define find_next_zero_bit(a, s, o) ciuki_vmw_find_next_bit((a), (s), (o), false)
#define find_first_bit(a, s) find_next_bit((a), (s), 0)
#define find_first_zero_bit(a, s) find_next_zero_bit((a), (s), 0)
#define for_each_set_bit(b, a, s) for ((b) = find_first_bit((a), (s)); (b) < (s); (b) = find_next_bit((a), (s), (b) + 1))

/* ---- locks: bookkeeping only (one port operation at a time) ---------------- */
typedef struct { int locked; } spinlock_t;
typedef struct { int locked; } rwlock_t;
typedef struct { int locked; } raw_spinlock_t;
#define __SPIN_LOCK_UNLOCKED(name) { 0 }
#define DEFINE_SPINLOCK(name) spinlock_t name = { 0 }
#define spin_lock_init(l) ((l)->locked = 0)
#define spin_lock(l) ((void)((l)->locked++))
#define spin_unlock(l) ((void)((l)->locked--))
#define spin_trylock(l) ((l)->locked ? 0 : ((l)->locked = 1))
#define spin_lock_irq(l) spin_lock(l)
#define spin_unlock_irq(l) spin_unlock(l)
#define spin_lock_bh(l) spin_lock(l)
#define spin_unlock_bh(l) spin_unlock(l)
#define spin_lock_irqsave(l, f) ((void)((f) = 0), spin_lock(l))
#define spin_unlock_irqrestore(l, f) ((void)(f), spin_unlock(l))
#define spin_is_locked(l) ((l)->locked != 0)
#define assert_spin_locked(l) ((void)(l))
#define rwlock_init(l) ((l)->locked = 0)
#define read_lock(l) ((void)((l)->locked++))
#define read_unlock(l) ((void)((l)->locked--))
#define write_lock(l) ((void)((l)->locked++))
#define write_unlock(l) ((void)((l)->locked--))
struct lock_class_key { int unused; };
struct lockdep_map { int unused; };
#define lockdep_set_class(l, k) ((void)(k))
#define lockdep_set_class_and_name(l, k, n) ((void)(k))
#define lock_acquire(...) do { } while (0)
#define lock_release(...) do { } while (0)
#define lock_map_acquire(m) do { (void)(m); } while (0)
#define lock_map_release(m) do { (void)(m); } while (0)
struct mutex { int locked; };
#define DEFINE_MUTEX(name) struct mutex name = { 0 }
#define __MUTEX_INITIALIZER(name) { 0 }
#define mutex_init(m) ((m)->locked = 0)
#define mutex_lock(m) ((void)((m)->locked++))
#define mutex_lock_nested(m, c) mutex_lock(m)
#define mutex_unlock(m) ((void)((m)->locked--))
#define mutex_lock_interruptible(m) ((m)->locked++, 0)
#define mutex_lock_killable(m) ((m)->locked++, 0)
#define mutex_trylock(m) ((m)->locked ? 0 : ((m)->locked = 1))
#define mutex_is_locked(m) ((m)->locked != 0)
#define mutex_destroy(m) ((void)(m))
struct rw_semaphore { int count; };
#define DECLARE_RWSEM(name) struct rw_semaphore name = { 0 }
#define init_rwsem(s) ((s)->count = 0)
#define down_read(s) ((void)((s)->count++))
#define down_read_trylock(s) ((s)->count++, 1)
#define down_read_interruptible(s) ((s)->count++, 0)
#define up_read(s) ((void)((s)->count--))
#define down_write(s) ((void)((s)->count++))
#define down_write_trylock(s) ((s)->count++, 1)
#define up_write(s) ((void)((s)->count--))
#define downgrade_write(s) ((void)(s))
typedef struct { unsigned sequence; } seqcount_t;
typedef struct { seqcount_t seqcount; spinlock_t lock; } seqlock_t;
#define seqlock_init(s) ((s)->seqcount.sequence = 0, spin_lock_init(&(s)->lock))
#define read_seqbegin(s) ((s)->seqcount.sequence)
#define read_seqretry(s, v) ((s)->seqcount.sequence != (v))
#define write_seqlock(s) ((void)((s)->seqcount.sequence++))
#define write_sequnlock(s) ((void)((s)->seqcount.sequence++))
#define rcu_read_lock() do { } while (0)
#define rcu_read_unlock() do { } while (0)
#define rcu_read_lock_held() 1
#define synchronize_rcu() do { } while (0)
#define rcu_barrier() do { } while (0)
#define rcu_dereference(p) (p)
#define rcu_dereference_raw(p) (p)
#define rcu_dereference_protected(p, c) (p)
#define rcu_dereference_check(p, c) (p)
#define rcu_access_pointer(p) (p)
#define rcu_assign_pointer(p, v) ((p) = (v))
#define RCU_INIT_POINTER(p, v) ((p) = (v))
#define rcu_pointer_handoff(p) (p)
#define RCU_INITIALIZER(v) (v)
struct rcu_head { struct rcu_head *next; void (*func)(struct rcu_head *); };
typedef void (*rcu_callback_t)(struct rcu_head *);
/* No readers outlive an operation: call_rcu runs the callback at once
 * (Linux defers it to the end of a grace period). */
#define call_rcu(h, f) (f)(h)
void ciuki_vmw_kfree(const void *);
#define kfree_rcu(p, m) ciuki_vmw_kfree(p)
#define local_irq_save(f) ((void)((f) = 0))
#define local_irq_restore(f) ((void)(f))
#define local_irq_disable() do { } while (0)
#define local_irq_enable() do { } while (0)
#define local_bh_disable() do { } while (0)
#define local_bh_enable() do { } while (0)
#define preempt_disable() do { } while (0)
#define preempt_enable() do { } while (0)
#define in_interrupt() 0
#define in_atomic() 0
#define in_task() 1
#define irqs_disabled() 0

/* ---- linux/list.h (the semantics of include/linux/list.h) ----------------- */
struct list_head { struct list_head *next, *prev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
#define LIST_POISON1 ((void *)0x100)
#define LIST_POISON2 ((void *)0x122)
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l; l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *p, struct list_head *x)
{ x->prev = n; n->next = x; n->prev = p; p->next = n; }
static inline void list_add(struct list_head *n, struct list_head *h) { __list_add(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { __list_add(n, h->prev, h); }
static inline void __list_del(struct list_head *p, struct list_head *n) { n->prev = p; p->next = n; }
static inline void __list_del_entry(struct list_head *e) { __list_del(e->prev, e->next); }
static inline void list_del(struct list_head *e) { __list_del(e->prev, e->next); e->next = LIST_POISON1; e->prev = LIST_POISON2; }
static inline void list_del_init(struct list_head *e) { __list_del(e->prev, e->next); INIT_LIST_HEAD(e); }
static inline void list_move(struct list_head *l, struct list_head *h) { __list_del(l->prev, l->next); list_add(l, h); }
static inline void list_move_tail(struct list_head *l, struct list_head *h) { __list_del(l->prev, l->next); list_add_tail(l, h); }
static inline int list_empty(const struct list_head *h) { return READ_ONCE(h->next) == h; }
static inline int list_empty_careful(const struct list_head *h) { return h->next == h && h->prev == h; }
static inline int list_is_last(const struct list_head *l, const struct list_head *h) { return l->next == h; }
static inline int list_is_first(const struct list_head *l, const struct list_head *h) { return l->prev == h; }
static inline int list_is_singular(const struct list_head *h) { return !list_empty(h) && h->next == h->prev; }
static inline int list_is_head(const struct list_head *l, const struct list_head *h) { return l == h; }
static inline void list_replace(struct list_head *o, struct list_head *n)
{ n->next = o->next; n->next->prev = n; n->prev = o->prev; n->prev->next = n; }
static inline void list_replace_init(struct list_head *o, struct list_head *n) { list_replace(o, n); INIT_LIST_HEAD(o); }
static inline void __list_splice(const struct list_head *l, struct list_head *p, struct list_head *n)
{ struct list_head *f = l->next, *t = l->prev; f->prev = p; p->next = f; t->next = n; n->prev = t; }
static inline void list_splice(const struct list_head *l, struct list_head *h) { if (!list_empty(l)) __list_splice(l, h, h->next); }
static inline void list_splice_init(struct list_head *l, struct list_head *h) { if (!list_empty(l)) { __list_splice(l, h, h->next); INIT_LIST_HEAD(l); } }
static inline void list_splice_tail(struct list_head *l, struct list_head *h) { if (!list_empty(l)) __list_splice(l, h->prev, h); }
static inline void list_splice_tail_init(struct list_head *l, struct list_head *h) { if (!list_empty(l)) { __list_splice(l, h->prev, h); INIT_LIST_HEAD(l); } }
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_last_entry(ptr, type, member) list_entry((ptr)->prev, type, member)
#define list_first_entry_or_null(ptr, type, member) ({ struct list_head *_h = (ptr), *_p = _h->next; _p != _h ? list_entry(_p, type, member) : NULL; })
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_prev_entry(pos, member) list_entry((pos)->member.prev, __typeof__(*(pos)), member)
#define list_entry_is_head(pos, head, member) (&(pos)->member == (head))
#define list_for_each(pos, head) for (pos = (head)->next; pos != (head); pos = pos->next)
#define list_for_each_prev(pos, head) for (pos = (head)->prev; pos != (head); pos = pos->prev)
#define list_for_each_safe(pos, n, head) for (pos = (head)->next, n = pos->next; pos != (head); pos = n, n = pos->next)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member); !list_entry_is_head(pos, head, member); \
         pos = list_next_entry(pos, member))
#define list_for_each_entry_reverse(pos, head, member) \
    for (pos = list_last_entry(head, __typeof__(*pos), member); !list_entry_is_head(pos, head, member); \
         pos = list_prev_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member), n = list_next_entry(pos, member); \
         !list_entry_is_head(pos, head, member); pos = n, n = list_next_entry(n, member))
#define list_for_each_entry_safe_reverse(pos, n, head, member) \
    for (pos = list_last_entry(head, __typeof__(*pos), member), n = list_prev_entry(pos, member); \
         !list_entry_is_head(pos, head, member); pos = n, n = list_prev_entry(n, member))
#define list_for_each_entry_continue(pos, head, member) \
    for (pos = list_next_entry(pos, member); !list_entry_is_head(pos, head, member); pos = list_next_entry(pos, member))
#define list_for_each_entry_from(pos, head, member) \
    for (; !list_entry_is_head(pos, head, member); pos = list_next_entry(pos, member))
#define list_for_each_entry_safe_from(pos, n, head, member) \
    for (n = list_next_entry(pos, member); !list_entry_is_head(pos, head, member); pos = n, n = list_next_entry(n, member))
#define list_safe_reset_next(pos, n, member) n = list_next_entry(pos, member)
#define list_add_rcu list_add
#define list_add_tail_rcu list_add_tail
#define list_del_rcu list_del
#define list_for_each_entry_rcu(pos, head, member, ...) list_for_each_entry(pos, head, member)
struct hlist_head { struct hlist_node *first; };
struct hlist_node { struct hlist_node *next, **pprev; };
#define HLIST_HEAD_INIT { .first = NULL }
#define INIT_HLIST_HEAD(p) ((p)->first = NULL)
static inline void INIT_HLIST_NODE(struct hlist_node *h) { h->next = NULL; h->pprev = NULL; }
static inline int hlist_unhashed(const struct hlist_node *h) { return !h->pprev; }
static inline int hlist_empty(const struct hlist_head *h) { return !READ_ONCE(h->first); }
static inline void hlist_add_head(struct hlist_node *n, struct hlist_head *h)
{ struct hlist_node *f = h->first; n->next = f; if (f) f->pprev = &n->next; h->first = n; n->pprev = &h->first; }
static inline void __hlist_del(struct hlist_node *n)
{ struct hlist_node *next = n->next, **pprev = n->pprev; *pprev = next; if (next) next->pprev = pprev; }
static inline void hlist_del(struct hlist_node *n) { __hlist_del(n); n->next = LIST_POISON1; n->pprev = LIST_POISON2; }
static inline void hlist_del_init(struct hlist_node *n) { if (!hlist_unhashed(n)) { __hlist_del(n); INIT_HLIST_NODE(n); } }
#define hlist_entry(ptr, type, member) container_of(ptr, type, member)
#define hlist_entry_safe(ptr, type, member) ({ __typeof__(ptr) _p = (ptr); _p ? hlist_entry(_p, type, member) : NULL; })
#define hlist_for_each(pos, head) for (pos = (head)->first; pos; pos = pos->next)
#define hlist_for_each_entry(pos, head, member) \
    for (pos = hlist_entry_safe((head)->first, __typeof__(*(pos)), member); pos; \
         pos = hlist_entry_safe((pos)->member.next, __typeof__(*(pos)), member))
#define hlist_for_each_entry_safe(pos, n, head, member) \
    for (pos = hlist_entry_safe((head)->first, __typeof__(*pos), member); \
         pos && ({ n = pos->member.next; 1; }); pos = hlist_entry_safe(n, __typeof__(*pos), member))
#define hlist_add_head_rcu hlist_add_head
#define hlist_del_init_rcu hlist_del_init
#define hlist_del_rcu hlist_del
#define hlist_for_each_entry_rcu(pos, head, member, ...) hlist_for_each_entry(pos, head, member)
struct llist_node { struct llist_node *next; };
struct llist_head { struct llist_node *first; };
#define init_llist_head(h) ((h)->first = NULL)

/* ---- linux/hash.h, linux/hashtable.h ------------------------------------- */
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
#define hash_add_rcu hash_add
static inline bool hash_hashed(struct hlist_node *node) { return !hlist_unhashed(node); }
#define hash_del(node) hlist_del_init(node)
#define hash_del_rcu(node) hlist_del_init(node)
#define hash_for_each_possible(name, obj, member, key) hlist_for_each_entry(obj, &name[hash_min(key, HASH_BITS(name))], member)
#define hash_for_each_possible_rcu(name, obj, member, key, ...) hash_for_each_possible(name, obj, member, key)
#define hash_for_each_possible_safe(name, obj, tmp, member, key) hlist_for_each_entry_safe(obj, tmp, &name[hash_min(key, HASH_BITS(name))], member)
#define hash_for_each(name, bkt, obj, member) \
    for ((bkt) = 0, obj = NULL; obj == NULL && (bkt) < HASH_SIZE(name); (bkt)++) hlist_for_each_entry(obj, &name[bkt], member)
#define hash_for_each_safe(name, bkt, tmp, obj, member) \
    for ((bkt) = 0, obj = NULL; obj == NULL && (bkt) < HASH_SIZE(name); (bkt)++) hlist_for_each_entry_safe(obj, tmp, &name[bkt], member)
static inline bool __hash_empty(struct hlist_head *ht, unsigned int sz)
{ for (unsigned int i = 0; i < sz; i++) if (!hlist_empty(&ht[i])) return false; return true; }
#define hash_empty(hashtable) __hash_empty(hashtable, HASH_SIZE(hashtable))

/* ---- kref, refcount -------------------------------------------------------- */
typedef struct { atomic_t refs; } refcount_t;
#define REFCOUNT_INIT(n) { .refs = ATOMIC_INIT(n) }
#define refcount_set(r, n) atomic_set(&(r)->refs, (n))
#define refcount_read(r) atomic_read(&(r)->refs)
#define refcount_inc(r) atomic_inc(&(r)->refs)
#define refcount_inc_not_zero(r) atomic_inc_not_zero(&(r)->refs)
#define refcount_dec_and_test(r) atomic_dec_and_test(&(r)->refs)
#define refcount_dec(r) atomic_dec(&(r)->refs)
struct kref { refcount_t refcount; };
#define KREF_INIT(n) { .refcount = REFCOUNT_INIT(n), }
static inline void kref_init(struct kref *k) { refcount_set(&k->refcount, 1); }
static inline unsigned int kref_read(const struct kref *k) { return (unsigned int)refcount_read(&k->refcount); }
static inline void kref_get(struct kref *k) { refcount_inc(&k->refcount); }
static inline int kref_put(struct kref *k, void (*release)(struct kref *))
{ if (refcount_dec_and_test(&k->refcount)) { release(k); return 1; } return 0; }
static inline int kref_get_unless_zero(struct kref *k) { return refcount_inc_not_zero(&k->refcount); }
static inline int kref_put_mutex(struct kref *k, void (*release)(struct kref *), struct mutex *m)
{ (void)m; return kref_put(k, release); }

/* ---- wait queues, scheduling, completions, work ------------------------------
 * A wait loops over ciuki_vmw_wait_step until its condition holds or its
 * timeout passes; wake_up only counts. Signals never arrive (no process
 * context crosses the copied DEVCTL boundary), so interruptible waits end
 * like uninterruptible ones. */
struct task_struct { int pid; int state; char comm[16]; };
extern struct task_struct ciuki_vmw_task;
#define current (&ciuki_vmw_task)
#define TASK_RUNNING 0
#define TASK_INTERRUPTIBLE 1
#define TASK_UNINTERRUPTIBLE 2
#define TASK_KILLABLE 0x102
#define TASK_NORMAL (TASK_INTERRUPTIBLE | TASK_UNINTERRUPTIBLE)
/* Linux sleep protocol: a task declares a sleeping state, re-checks its
 * condition and sleeps in schedule_timeout until a wake-up puts it back to
 * TASK_RUNNING (then schedule_timeout returns the remaining time) or the
 * timeout passes (0). A wake-up before the sleep makes it return at once. */
#define set_current_state(s) ((void)(current->state = (s)))
#define __set_current_state(s) ((void)(current->state = (s)))
#define ciuki_vmw_wake() ((void)(current->state = TASK_RUNNING))
#define signal_pending(t) 0
#define fatal_signal_pending(t) 0
#define signal_pending_state(s, t) 0
#define task_pid_nr(t) ((t)->pid)
#define get_task_comm(buf, t) ciuki_vmw_strscpy((buf), (t)->comm, sizeof(buf))
long ciuki_vmw_schedule_timeout(long);
#define schedule_timeout(t) ciuki_vmw_schedule_timeout(t)
#define schedule_timeout_interruptible(t) ciuki_vmw_schedule_timeout(t)
#define schedule_timeout_uninterruptible(t) ciuki_vmw_schedule_timeout(t)
#define schedule() ((void)ciuki_vmw_schedule_timeout(1))
#define io_schedule_timeout(t) ciuki_vmw_schedule_timeout(t)
#define yield() ciuki_vmw_wait_step()
struct wait_queue_entry;
typedef int (*wait_queue_func_t)(struct wait_queue_entry *, unsigned, int, void *);
struct wait_queue_entry { unsigned int flags; void *private; wait_queue_func_t func; struct list_head entry; };
typedef struct wait_queue_entry wait_queue_entry_t;
struct wait_queue_head { spinlock_t lock; struct list_head head; unsigned wakeups; };
typedef struct wait_queue_head wait_queue_head_t;
#define __WAIT_QUEUE_HEAD_INITIALIZER(name) { { 0 }, { &(name).head, &(name).head }, 0 }
#define DECLARE_WAIT_QUEUE_HEAD(name) struct wait_queue_head name = __WAIT_QUEUE_HEAD_INITIALIZER(name)
static inline void init_waitqueue_head(struct wait_queue_head *q) { spin_lock_init(&q->lock); INIT_LIST_HEAD(&q->head); q->wakeups = 0; }
#define DEFINE_WAIT(name) struct wait_queue_entry name = { 0, current, NULL, LIST_HEAD_INIT((name).entry) }
#define DECLARE_WAITQUEUE(name, tsk) struct wait_queue_entry name = { 0, (tsk), NULL, LIST_HEAD_INIT((name).entry) }
#define prepare_to_wait(q, w, s) ((void)(q), (void)(w), set_current_state(s))
#define finish_wait(q, w) ((void)(q), (void)(w), __set_current_state(TASK_RUNNING))
#define add_wait_queue(q, w) ((void)(q), (void)(w))
#define remove_wait_queue(q, w) ((void)(q), (void)(w))
#define wake_up(q) ((void)__atomic_fetch_add(&(q)->wakeups, 1, __ATOMIC_SEQ_CST), ciuki_vmw_wake())
#define wake_up_all(q) wake_up(q)
#define wake_up_interruptible(q) wake_up(q)
#define wake_up_interruptible_all(q) wake_up(q)
#define wake_up_process(t) ((void)(t), ciuki_vmw_wake(), 1)
#define wake_up_state(t, s) ((void)(t), ciuki_vmw_wake(), 1)
#define waitqueue_active(q) (!list_empty(&(q)->head))
/* wait_event_timeout family: the condition is evaluated after every wait
 * step; the result follows Linux (remaining jiffies, at least 1, when the
 * condition held; 0 at the timeout). */
/* A lost device (lockup, BUG) ends every wait at once with the timeout
 * result, so teardown cannot hang on hardware that stopped answering. */
bool ciuki_vmw_is_lost(void);
#define __ciuki_vmw_wait_event(cond, timeout) ({ \
    long _left = (long)(timeout); unsigned long _end = jiffies + (unsigned long)_left; long _ret; \
    for (;;) { if (cond) { _ret = (long)(_end - jiffies); if (_ret < 1) _ret = 1; break; } \
               if (time_after_eq(jiffies, _end) || ciuki_vmw_is_lost()) { _ret = (cond) ? 1 : 0; break; } \
               ciuki_vmw_wait_step(); } \
    _ret; })
#define wait_event_timeout(q, cond, t) ((void)(q), __ciuki_vmw_wait_event((cond), (t)))
#define wait_event_interruptible_timeout(q, cond, t) wait_event_timeout(q, cond, t)
#define wait_event_killable_timeout(q, cond, t) wait_event_timeout(q, cond, t)
#define wait_event_lock_irq_timeout(q, cond, l, t) wait_event_timeout(q, cond, t)
#define wait_event_interruptible_lock_irq_timeout(q, cond, l, t) wait_event_timeout(q, cond, t)
/* Untimed waits: Linux sleeps forever; here they are bounded by the port's
 * device-lockup limit (ciuki_vmw_wait_limit, port.c). A wait that reaches
 * the bound means the device made no progress for that long: the port
 * marks it lost (ciuki_vmw_wait_expired; round 3, decision S11.12) instead
 * of hanging the caller, so every later request answers -EIO. */
long ciuki_vmw_wait_limit(void);
void ciuki_vmw_wait_expired(void);
#define __ciuki_vmw_wait_untimed(cond) ({ \
    long _u = __ciuki_vmw_wait_event((cond), ciuki_vmw_wait_limit()); \
    if (!_u) ciuki_vmw_wait_expired(); \
    _u; })
#define wait_event(q, cond) ((void)(q), (void)__ciuki_vmw_wait_untimed(cond))
#define wait_event_interruptible(q, cond) ((void)(q), __ciuki_vmw_wait_untimed(cond) ? 0 : -ERESTARTSYS)
#define wait_event_killable(q, cond) wait_event_interruptible(q, cond)
#define wait_event_lock_irq(q, cond, l) wait_event(q, cond)
struct completion { unsigned int done; struct wait_queue_head wait; };
#define init_completion(c) ((c)->done = 0, init_waitqueue_head(&(c)->wait))
#define reinit_completion(c) ((c)->done = 0)
#define complete(c) ((void)((c)->done++), ciuki_vmw_wake())
#define complete_all(c) ((void)((c)->done = UINT_MAX / 2))
#define wait_for_completion(c) wait_event((c)->wait, (c)->done)
#define completion_done(c) ((c)->done != 0)
struct work_struct;
typedef void (*work_func_t)(struct work_struct *);
struct work_struct { atomic_long_t data; struct list_head entry; work_func_t func; int pending; };
struct timer_list { struct list_head entry; unsigned long expires; void (*function)(struct timer_list *); u32 flags; int pending; };
struct delayed_work { struct work_struct work; struct timer_list timer; unsigned long due; };
struct workqueue_struct { int unused; };
extern struct workqueue_struct *system_wq;
#define INIT_WORK(w, f) do { INIT_LIST_HEAD(&(w)->entry); (w)->func = (f); (w)->pending = 0; } while (0)
#define INIT_DELAYED_WORK(w, f) do { INIT_WORK(&(w)->work, (f)); (w)->due = 0; } while (0)
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
/* Work runs from the port's next wait step or poll, in its own operation. */
bool ciuki_vmw_queue_work(struct work_struct *, unsigned long delay);
bool ciuki_vmw_cancel_work(struct work_struct *);
void ciuki_vmw_flush_work(struct work_struct *);
#define schedule_work(w) ciuki_vmw_queue_work((w), 0)
#define queue_work(q, w) ciuki_vmw_queue_work((w), 0)
#define schedule_delayed_work(w, d) ciuki_vmw_queue_work(&(w)->work, (d))
#define queue_delayed_work(q, w, d) ciuki_vmw_queue_work(&(w)->work, (d))
#define mod_delayed_work(q, w, d) ciuki_vmw_queue_work(&(w)->work, (d))
#define cancel_work_sync(w) ciuki_vmw_cancel_work(w)
#define cancel_delayed_work(w) ciuki_vmw_cancel_work(&(w)->work)
#define cancel_delayed_work_sync(w) ciuki_vmw_cancel_work(&(w)->work)
#define flush_work(w) ciuki_vmw_flush_work(w)
#define flush_delayed_work(w) ciuki_vmw_flush_work(&(w)->work)
#define flush_scheduled_work() ciuki_vmw_wait_step()
#define work_pending(w) ((w)->pending)
struct irq_work { void (*func)(struct irq_work *); int pending; };
#define init_irq_work(w, f) ((w)->func = (f), (w)->pending = 0)
#define irq_work_queue(w) ((w)->func(w), true)
#define irq_work_sync(w) ((void)(w))
struct tasklet_struct { int unused; };

/* ---- memory: allocations and pages (port.c) -------------------------------- */
#define GFP_KERNEL 0x10u
#define GFP_ATOMIC 0x20u
#define GFP_NOWAIT 0x20u
#define GFP_USER 0x10u
#define GFP_HIGHUSER 0x10u
#define GFP_DMA32 0x40u
#define GFP_DMA 0x40u
#define GFP_NOFS 0x10u
#define GFP_NOIO 0x10u
#define __GFP_ZERO 0x100u
#define __GFP_HIGHMEM 0u
#define __GFP_NOWARN 0u
#define __GFP_NORETRY 0u
#define __GFP_RETRY_MAYFAIL 0u
#define __GFP_DMA32 0x40u
#define __GFP_DMA 0x40u
#define __GFP_ACCOUNT 0u
#define __GFP_NOFAIL 0u
#define __GFP_COMP 0u
#define __GFP_NOMEMALLOC 0u
#define __GFP_KSWAPD_RECLAIM 0u
#define __GFP_DIRECT_RECLAIM 0u
#define __GFP_RECLAIM 0u
void *ciuki_vmw_kmalloc(size_t, gfp_t);
void *ciuki_vmw_krealloc(const void *, size_t, gfp_t);
size_t ciuki_vmw_ksize(const void *);
#define kmalloc(n, f) ciuki_vmw_kmalloc((n), (f))
#define kzalloc(n, f) ciuki_vmw_kmalloc((n), (f) | __GFP_ZERO)
#define kcalloc(n, s, f) (((s) && (n) > SIZE_MAX / (s)) ? NULL : ciuki_vmw_kmalloc((size_t)(n) * (s), (f) | __GFP_ZERO))
#define kmalloc_array(n, s, f) (((s) && (n) > SIZE_MAX / (s)) ? NULL : ciuki_vmw_kmalloc((size_t)(n) * (s), (f)))
#define kfree(p) ciuki_vmw_kfree(p)
#define kfree_sensitive(p) ciuki_vmw_kfree(p)
#define kvfree(p) ciuki_vmw_kfree(p)
#define kvmalloc(n, f) ciuki_vmw_kmalloc((n), (f))
#define kvzalloc(n, f) ciuki_vmw_kmalloc((n), (f) | __GFP_ZERO)
#define kvmalloc_array(n, s, f) kmalloc_array(n, s, f)
#define kvcalloc(n, s, f) kcalloc(n, s, f)
#define vmalloc(n) ciuki_vmw_kmalloc((n), GFP_KERNEL)
#define vzalloc(n) ciuki_vmw_kmalloc((n), GFP_KERNEL | __GFP_ZERO)
#define vfree(p) ciuki_vmw_kfree(p)
#define kmemdup(p, n, f) ({ void *_d = kmalloc((n), (f)); if (_d) memcpy(_d, (p), (n)); _d; })
#define krealloc(p, n, f) ciuki_vmw_krealloc((p), (n), (f))
#define ksize(p) ciuki_vmw_ksize(p)
#define ZERO_SIZE_PTR ((void *)16)
#define ZERO_OR_NULL_PTR(x) ((unsigned long)(x) <= (unsigned long)ZERO_SIZE_PTR)
/* kmem_cache: fixed-size objects from kmalloc (Linux slab semantics minus
 * the per-cache freelists; constructors are not used by the port's units). */
struct kmem_cache { size_t size; const char *name; };
struct kmem_cache *ciuki_vmw_kmem_cache_create(const char *, size_t);
#define kmem_cache_create(name, size, align, flags, ctor) ciuki_vmw_kmem_cache_create((name), (size))
#define KMEM_CACHE(s, f) ciuki_vmw_kmem_cache_create(#s, sizeof(struct s))
#define kmem_cache_alloc(c, f) ciuki_vmw_kmalloc((c)->size, (f))
#define kmem_cache_zalloc(c, f) ciuki_vmw_kmalloc((c)->size, (f) | __GFP_ZERO)
#define kmem_cache_free(c, p) ciuki_vmw_kfree(p)
#define kmem_cache_destroy(c) ciuki_vmw_kfree(c)
#define SLAB_HWCACHE_ALIGN 0
#define SLAB_RECLAIM_ACCOUNT 0
#define SLAB_TYPESAFE_BY_RCU 0
/* struct page: one 4 KiB page from the owner's pinned DMA allocator; bus is
 * its bus address, virtual its kernel mapping. */
struct page {
    struct list_head lru;
    void *virtual;
    dma_addr_t bus;
    unsigned long flags, private;
    atomic_t _refcount;
    void *mapping;
    pgoff_t index;
};
struct folio { struct page page; };
typedef struct { unsigned long pgprot; } pgprot_t;
#define PAGE_KERNEL ((pgprot_t){0})
#define PAGE_KERNEL_IO ((pgprot_t){0})
#define pgprot_val(x) ((x).pgprot)
#define __pgprot(x) ((pgprot_t){(x)})
#define pgprot_noncached(p) (p)
#define pgprot_writecombine(p) (p)
#define pgprot_decrypted(p) (p)
struct page *ciuki_vmw_alloc_page(gfp_t);
void ciuki_vmw_free_page(struct page *);
#define alloc_page(f) ciuki_vmw_alloc_page(f)
#define alloc_pages(f, o) ((o) ? NULL : ciuki_vmw_alloc_page(f))
#define __free_page(p) ciuki_vmw_free_page(p)
#define __free_pages(p, o) ciuki_vmw_free_page(p)
#define put_page(p) ciuki_vmw_free_page(p)
#define get_page(p) atomic_inc(&(p)->_refcount)
#define page_address(p) ((p)->virtual)
#define page_to_phys(p) ((phys_addr_t)(p)->bus)
#define page_count(p) atomic_read(&(p)->_refcount)
#define page_to_pfn(p) ((unsigned long)((p)->bus >> PAGE_SHIFT))
#define is_vmalloc_addr(a) 0
#define PageHighMem(p) 0
#define kmap(p) page_address(p)
#define kunmap(p) ((void)(p))
#define kmap_local_page(p) page_address(p)
#define kunmap_local(a) ((void)(a))
#define kmap_atomic(p) page_address(p)
#define kunmap_atomic(a) ((void)(a))
#define kmap_local_page_prot(p, prot) page_address(p)
#define kmap_atomic_prot(p, prot) page_address(p)
#define VM_MAP 0
#define set_page_dirty(p) ((void)(p))
#define set_page_dirty_lock(p) ((void)(p))
#define mark_page_accessed(p) ((void)(p))
#define clear_page(a) memset((a), 0, PAGE_SIZE)
#define copy_highpage(to, from) memcpy(page_address(to), page_address(from), PAGE_SIZE)
#define totalram_pages() ((unsigned long)(128UL << 20 >> PAGE_SHIFT))
struct mm_struct;
struct address_space;
typedef unsigned int vm_fault_t;
struct debugfs_regset32;
void ciuki_vmw_unmap_mapping_range(struct address_space *, loff_t, loff_t, int);
#define unmap_mapping_range(m, s, n, e) ciuki_vmw_unmap_mapping_range((m), (s), (n), (e))
struct vm_area_struct;
struct vm_operations_struct;
struct address_space;
struct inode;
struct file;
struct poll_table_struct;
struct kobject;
struct shrinker;
struct sg_table { void *sgl; unsigned int nents, orig_nents; };
struct scatterlist { unsigned long page_link; unsigned int offset, length; dma_addr_t dma_address; };
struct sg_page_iter { struct scatterlist *sg; unsigned int sg_pgoffset, __nents; int __pg_advance; };
struct sg_dma_page_iter { struct sg_page_iter base; };
struct dma_buf;
struct dma_buf_attachment;
struct dma_buf_ops;
struct dma_buf_export_info;
struct seq_file;
struct dentry;
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); struct notifier_block *next; int priority; };

/* ---- I/O: SVGA ports and FIFO/VRAM mappings through the owner (port.c) ----- */
u32 ciuki_vmw_inl(unsigned long port);
void ciuki_vmw_outl(u32 value, unsigned long port);
#define inl(port) ciuki_vmw_inl(port)
#define outl(value, port) ciuki_vmw_outl((value), (port))
static inline u32 ioread32(const volatile void __iomem *a) { return *(const volatile u32 *)a; }
static inline void iowrite32(u32 v, volatile void __iomem *a) { *(volatile u32 *)a = v; }
static inline u32 readl(const volatile void __iomem *a) { return *(const volatile u32 *)a; }
static inline void writel(u32 v, volatile void __iomem *a) { *(volatile u32 *)a = v; }
#define memcpy_toio(d, s, n) memcpy((void *)(d), (s), (n))
#define memcpy_fromio(d, s, n) memcpy((d), (const void *)(s), (n))
#define memset_io(d, c, n) memset((void *)(d), (c), (n))
#define iounmap(a) ((void)(a))
#define MEMREMAP_WB 1

/* ---- DMA (dma_alloc_coherent and dma_pool: the owner's pinned pages) -------- */
enum dma_data_direction { DMA_BIDIRECTIONAL = 0, DMA_TO_DEVICE = 1, DMA_FROM_DEVICE = 2, DMA_NONE = 3 };
void *ciuki_vmw_dma_alloc_coherent(struct device *, size_t, dma_addr_t *, gfp_t);
void ciuki_vmw_dma_free_coherent(struct device *, size_t, void *, dma_addr_t);
#define dma_alloc_coherent(d, n, h, f) ciuki_vmw_dma_alloc_coherent((d), (n), (h), (f))
#define dma_free_coherent(d, n, p, h) ciuki_vmw_dma_free_coherent((d), (n), (p), (h))
#define dma_set_mask_and_coherent(d, m) ((void)(d), 0)
#define dma_set_max_seg_size(d, n) ((void)(d), 0)
#define dma_mapping_error(d, a) 0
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

/* ---- devices, PCI, interrupts ----------------------------------------------- */
struct device {
    struct kobject *kobj_unused;
    void *driver_data;
    const char *init_name;
    u64 *dma_mask;
    u64 coherent_dma_mask;
};
#define dev_name(d) "vmwgfx"
#define dev_get_drvdata(d) ((d)->driver_data)
#define dev_set_drvdata(d, p) ((d)->driver_data = (p))
#define get_device(d) (d)
#define put_device(d) ((void)(d))
/* The owner's view of the function (fx-gpuplat 4.1 linuxdrm_owner): BARs
 * as the owner found and claimed them; the module never scans PCI. */
struct resource { resource_size_t start, end; unsigned long flags; };
struct pci_dev {
    struct device dev; unsigned short vendor, device, subsystem_vendor, subsystem_device;
    unsigned int irq; u8 revision; struct resource resource[6]; bool is_busmaster;
};
#define to_pci_dev(d) container_of((d), struct pci_dev, dev)
#define PCI_IRQ_LEGACY (1 << 0)
#define PCI_IRQ_MSI (1 << 1)
#define PCI_IRQ_MSIX (1 << 2)
#define PCI_IRQ_ALL_TYPES (PCI_IRQ_LEGACY | PCI_IRQ_MSI | PCI_IRQ_MSIX)
/* One legacy INTx vector: the owner's interrupt attachment (vmw_port.h). */
int ciuki_vmw_pci_alloc_irq_vectors(struct pci_dev *, unsigned int, unsigned int, unsigned int);
void ciuki_vmw_pci_free_irq_vectors(struct pci_dev *);
int ciuki_vmw_pci_irq_vector(struct pci_dev *, unsigned int);
#define pci_alloc_irq_vectors(d, mn, mx, f) ciuki_vmw_pci_alloc_irq_vectors((d), (mn), (mx), (f))
#define pci_free_irq_vectors(d) ciuki_vmw_pci_free_irq_vectors(d)
#define pci_irq_vector(d, n) ciuki_vmw_pci_irq_vector((d), (n))
typedef enum irqreturn { IRQ_NONE = 0, IRQ_HANDLED = 1, IRQ_WAKE_THREAD = 2 } irqreturn_t;
typedef irqreturn_t (*irq_handler_t)(int, void *);
#define IRQF_SHARED 0x80
int ciuki_vmw_request_threaded_irq(unsigned int, irq_handler_t, irq_handler_t, unsigned long, const char *, void *);
void ciuki_vmw_free_irq(unsigned int, void *);
#define request_threaded_irq(i, h, t, f, n, d) ciuki_vmw_request_threaded_irq((i), (h), (t), (f), (n), (d))
#define free_irq(i, d) ciuki_vmw_free_irq((i), (d))

/* ---- idr, xarray (ttm_object.c, vmwgfx_drv.h) ------------------------------- */
struct idr { void **slots; unsigned int size, base, next; };
#define IDR_INIT(name) { NULL, 0, 0, 0 }
#define DEFINE_IDR(name) struct idr name = IDR_INIT(name)
void ciuki_vmw_idr_init_base(struct idr *, unsigned int);
int ciuki_vmw_idr_alloc(struct idr *, void *, int, int, gfp_t);
void *ciuki_vmw_idr_find(const struct idr *, unsigned long);
void *ciuki_vmw_idr_remove(struct idr *, unsigned long);
void ciuki_vmw_idr_destroy(struct idr *);
void *ciuki_vmw_idr_replace(struct idr *, void *, unsigned long);
#define idr_init(i) ciuki_vmw_idr_init_base((i), 0)
#define idr_init_base(i, b) ciuki_vmw_idr_init_base((i), (b))
#define idr_alloc(i, p, s, e, f) ciuki_vmw_idr_alloc((i), (p), (s), (e), (f))
#define idr_find(i, id) ciuki_vmw_idr_find((i), (id))
#define idr_remove(i, id) ciuki_vmw_idr_remove((i), (id))
#define idr_destroy(i) ciuki_vmw_idr_destroy(i)
#define idr_replace(i, p, id) ciuki_vmw_idr_replace((i), (p), (id))
#define idr_preload(f) ((void)(f))
#define idr_preload_end() do { } while (0)
#define idr_is_empty(i) ciuki_vmw_idr_empty(i)
bool ciuki_vmw_idr_empty(const struct idr *);
struct ida { struct idr idr; };
#define DEFINE_IDA(name) struct ida name = { IDR_INIT(name) }

/* ---- files, user copies, uaccess (ioctl paths) ------------------------------ */
unsigned long ciuki_vmw_copy_to_user(void __user *, const void *, unsigned long);
unsigned long ciuki_vmw_copy_from_user(void *, const void __user *, unsigned long);
#define copy_to_user(d, s, n) ciuki_vmw_copy_to_user((d), (s), (n))
#define copy_from_user(d, s, n) ciuki_vmw_copy_from_user((d), (s), (n))
#define u64_to_user_ptr(x) ((void __user *)(uintptr_t)(x))
#define put_user(v, p) (ciuki_vmw_copy_to_user((p), &(__typeof__(*(p))){(v)}, sizeof(*(p))) ? -EFAULT : 0)
typedef unsigned int __poll_t;
struct pid;
struct cred;
struct poll_table_struct;
struct vm_fault;
struct fasync_struct;
struct dma_fence;
struct sync_file;

/* ---- misc kernel headers ------------------------------------------------------ */
#define num_possible_cpus() 1
#define num_online_cpus() 1
#define smp_processor_id() 0
#define raw_smp_processor_id() 0
#define NUMA_NO_NODE (-1)
#define MAX_ORDER 11
#define is_vmalloc_or_module_addr(a) 0
/* Clients of the DRM device are applications: no CiukiOS client holds
 * CAP_SYS_ADMIN (fx-gpuplat 4.2: DRM_ROOT_ONLY is refused for clients), so
 * vmw_generic_ioctl's DRM_VMW_UPDATE_LAYOUT check refuses non-masters. */
#define capable(c) 0
#define CAP_SYS_ADMIN 21
#define S_IRUGO 0444
#define S_IWUSR 0200
#define S_IRUSR 0400
#define cc_platform_has(a) false
#define CC_ATTR_MEM_ENCRYPT 0
#define mem_encrypt_active() 0
#define trace_printk(...) ((void)0)
#define kmemleak_ignore(p) ((void)(p))
#define register_pm_notifier(n) ((void)(n), 0)
#define unregister_pm_notifier(n) ((void)(n), 0)
#define num_physpages_unused 0


/* ==== fx-svga round 2: TTM, buffer objects, GMR/MOB, resources, ioctls =====
 * Services of Linux v6.1.100 the TTM core (drivers/gpu/drm/ttm), the
 * vmwgfx buffer-object, GMR/MOB, resource, execbuf and ioctl units, the
 * DRM vma manager and dma-resv/dma-fence-array call. Same rules as above:
 * Linux semantics, every difference stated here and in PATCHES.md. */
typedef unsigned int uint;                         /* include/linux/types.h */
#define TASK_COMM_LEN 16
#define __KERNEL_DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))   /* include/uapi/linux/const.h */
#define PFN_ALIGN(x) (((unsigned long)(x) + (PAGE_SIZE - 1)) & PAGE_MASK)   /* include/linux/pfn.h */
#define PFN_DOWN(x) ((x) >> PAGE_SHIFT)
#define PHYS_PFN(x) ((unsigned long)((x) >> PAGE_SHIFT))
#define EMULTIHOP 72
#define EMFILE 24
#define O_CLOEXEC 02000000
#define list_for_each_entry_continue_reverse(pos, head, member) \
    for (pos = list_prev_entry(pos, member); !list_entry_is_head(pos, head, member); pos = list_prev_entry(pos, member))
/* include/linux/list.h list_bulk_move_tail */
static inline void list_bulk_move_tail(struct list_head *head, struct list_head *first, struct list_head *last)
{
    first->prev->next = last->next; last->next->prev = first->prev;
    head->prev->next = first; first->prev = head->prev;
    last->next = head; head->prev = last;
}
#define lockdep_is_held(l) 1
#define rcu_replace_pointer(rcu_ptr, ptr, c) ({ __typeof__(ptr) __tmp = (rcu_ptr); (rcu_ptr) = (ptr); __tmp; })
static inline void *krealloc_array(void *p, size_t n, size_t s, gfp_t f)
{ size_t b; if (__builtin_mul_overflow(n, s, &b)) return NULL; return ciuki_vmw_krealloc(p, b, f); }
static inline void bitmap_set(unsigned long *map, unsigned int start, unsigned int len)
{ for (unsigned int i = 0; i < len; i++) map[(start + i) / BITS_PER_LONG] |= 1UL << ((start + i) % BITS_PER_LONG); }
static inline void bitmap_clear(unsigned long *map, unsigned int start, unsigned int len)
{ for (unsigned int i = 0; i < len; i++) map[(start + i) / BITS_PER_LONG] &= ~(1UL << ((start + i) % BITS_PER_LONG)); }
/* include/linux/string.h memdup_user / memdup_array_user (mm/util.c). */
void *ciuki_vmw_memdup_user(const void __user *, size_t);
#define memdup_user(s, n) ciuki_vmw_memdup_user((s), (n))
static inline void *memdup_array_user(const void __user *src, size_t n, size_t size)
{ size_t b; if (__builtin_mul_overflow(n, size, &b)) return ERR_PTR(-EOVERFLOW); return ciuki_vmw_memdup_user(src, b); }
/* arch/x86: ttm_prot_from_caching tests the CPU family (i686: family 6). */
struct cpuinfo_x86 { u8 x86; };
extern struct cpuinfo_x86 boot_cpu_data;

/* ---- memory size (ttm_global_init) ------------------------------------------
 * si_meminfo reports twice the owner's ram_budget as total RAM, so TTM's own
 * rule "pool and TT pages at most half of system memory" (ttm_device.c:83-92)
 * caps TTM at the budget the owner reserved (fx-gpuplat 4.4). */
struct sysinfo { unsigned long totalram, freeram, sharedram, bufferram, totalswap, freeswap, totalhigh, freehigh; unsigned int mem_unit; };
void ciuki_vmw_si_meminfo(struct sysinfo *);
#define si_meminfo(s) ciuki_vmw_si_meminfo(s)

/* ---- debugfs: not built (as CONFIG_DEBUG_FS=n, include/linux/debugfs.h) ---- */
#define debugfs_create_dir(n, p) ((struct dentry *)ERR_PTR(-ENODEV))
#define debugfs_create_file(n, m, p, d, f) ((struct dentry *)ERR_PTR(-ENODEV))
#define debugfs_create_atomic_t(n, m, p, v) do { (void)(v); } while (0)
#define debugfs_create_u32(n, m, p, v) do { (void)(v); } while (0)
#define debugfs_create_bool(n, m, p, v) do { (void)(v); } while (0)
#define debugfs_remove(d) do { (void)(d); } while (0)
#define debugfs_remove_recursive(d) do { (void)(d); } while (0)
#define DEFINE_SHOW_ATTRIBUTE(n) static const int n##_fops_unused __attribute__((unused)) = 0

/* ---- shrinkers: no memory-pressure reclaim; the budget above bounds TTM ---- */
struct shrink_control { gfp_t gfp_mask; int nid; unsigned long nr_to_scan, nr_scanned; };
struct shrinker {
    unsigned long (*count_objects)(struct shrinker *, struct shrink_control *);
    unsigned long (*scan_objects)(struct shrinker *, struct shrink_control *);
    long batch; int seeks; unsigned flags;
};
#define DEFAULT_SEEKS 2
#define SHRINK_STOP (~0UL)
#define SHRINK_EMPTY (~0UL - 1)
#define register_shrinker(s, ...) ((void)(s), 0)
#define unregister_shrinker(s) ((void)(s))
#define synchronize_shrinkers() do { } while (0)

/* ---- ida (lib/idr.c semantics over the port's idr) --------------------------- */
#define ida_init(i) ciuki_vmw_idr_init_base(&(i)->idr, 0)
#define ida_destroy(i) ciuki_vmw_idr_destroy(&(i)->idr)
#define ida_alloc_range(i, mn, mx, f) ciuki_vmw_idr_alloc(&(i)->idr, (void *)(i), (int)(mn), (int)(mx) + 1, (f))
#define ida_alloc_max(i, mx, f) ida_alloc_range((i), 0, (mx), (f))
#define ida_alloc_min(i, mn, f) ida_alloc_range((i), (mn), INT_MAX - 1, (f))
#define ida_alloc(i, f) ida_alloc_range((i), 0, INT_MAX - 1, (f))
#define ida_free(i, id) ((void)ciuki_vmw_idr_remove(&(i)->idr, (unsigned long)(id)))

/* ---- pages from the owner's DMA service (TTM pool, dma_alloc_attrs) ----------
 * The port selects vmwgfx's vmw_dma_alloc_coherent mode (module parameter
 * force_coherent=1, vmwgfx_drv.c:661-668), so ttm_pool allocates every TT
 * page with dma_alloc_attrs and finds its struct page with virt_to_page
 * (ttm_pool.c:101-124). Higher orders carrying DMA_ATTR_NO_WARN are refused
 * and ttm_pool_alloc falls back to single pages (ttm_pool.c:444-449); every
 * page is a pinned 4 KiB page below 4 GiB with its bus address. */
#define DMA_ATTR_WEAK_ORDERING (1UL << 1)
#define DMA_ATTR_WRITE_COMBINE (1UL << 2)
#define DMA_ATTR_NO_KERNEL_MAPPING (1UL << 4)
#define DMA_ATTR_SKIP_CPU_SYNC (1UL << 5)
#define DMA_ATTR_FORCE_CONTIGUOUS (1UL << 6)
#define DMA_ATTR_NO_WARN (1UL << 8)
void *ciuki_vmw_dma_alloc_attrs(struct device *, size_t, dma_addr_t *, gfp_t, unsigned long);
void ciuki_vmw_dma_free_attrs(struct device *, size_t, void *, dma_addr_t, unsigned long);
#define dma_alloc_attrs(d, n, h, f, a) ciuki_vmw_dma_alloc_attrs((d), (n), (h), (f), (a))
#define dma_free_attrs(d, n, v, h, a) ciuki_vmw_dma_free_attrs((d), (n), (v), (h), (a))
struct page *ciuki_vmw_virt_to_page(const void *);
#define virt_to_page(v) ciuki_vmw_virt_to_page(v)
#define vmalloc_to_page(v) ciuki_vmw_virt_to_page(v)
#define clear_highpage(p) memset(page_address(p), 0, PAGE_SIZE)
/* x86 set_memory_* page attributes: CiukiOS maps RAM write-back and the
 * SVGA device is a virtual device reading guest memory coherently. */
#define set_pages_wb(p, n) ((void)(p), 0)
#define set_pages_array_wc(p, n) ((void)(p), 0)
#define set_pages_array_uc(p, n) ((void)(p), 0)
#define set_pages_array_wb(p, n) ((void)(p), 0)
static inline dma_addr_t dma_map_page(struct device *d, struct page *p, size_t off, size_t n, enum dma_data_direction dir)
{ (void)d; (void)n; (void)dir; return p->bus + (dma_addr_t)off; }
#define dma_unmap_page(d, a, n, dir) do { (void)(a); } while (0)
#define dma_get_max_seg_size(d) ((unsigned int)U32_MAX)
#define dma_max_mapping_size(d) ((size_t)U32_MAX)
/* Scatter-gather tables serve vmwgfx's vmw_dma_map_bind/populate modes,
 * which the port never selects (above): the calls refuse. */
int ciuki_vmw_sg_refused(void);
#define sg_alloc_table_from_pages_segment(t, p, n, o, s, m, g) ((void)(t), ciuki_vmw_sg_refused())
#define sg_free_table(t) do { (void)(t); } while (0)
#define dma_map_sgtable(d, t, dir, a) ((void)(t), ciuki_vmw_sg_refused())
#define dma_unmap_sgtable(d, t, dir, a) do { (void)(t); } while (0)
#define __sg_page_iter_start(it, sgl, n, o) do { (void)(it); } while (0)
#define __sg_page_iter_dma_next(it) ((void)(it), false)
#define sg_page_iter_dma_address(it) ((void)(it), (dma_addr_t)0)
#define sg_next(s) ((void)(s), (struct scatterlist *)NULL)
#define sg_dma_len(s) ((s)->length)
#define sg_dma_address(s) ((s)->dma_address)

/* ---- kernel mappings ---------------------------------------------------------
 * vmap maps scattered pages into one contiguous kernel range (TTM kmap of a
 * multi-page buffer object, ttm_bo_util.c:331-345) through the owner's page
 * mapping service; ioremap/memremap of a bus range return the owner's
 * mapping of BAR1 (VRAM) at that offset, NULL outside it. */
/* Real functions (port.c): struct members named vmap/vunmap (drm_gem
 * object functions) must not meet a function-like macro. */
void *vmap(struct page **, unsigned int, unsigned long, pgprot_t);
void vunmap(const void *);
void __iomem *ciuki_vmw_ioremap(resource_size_t, unsigned long);
#define ioremap(a, n) ciuki_vmw_ioremap((a), (n))
#define ioremap_wc(a, n) ciuki_vmw_ioremap((a), (n))
#define ioremap_cache(a, n) ciuki_vmw_ioremap((a), (n))
#define MEMREMAP_WT 2
#define MEMREMAP_WC 4
#define memremap(a, n, f) ((void *)ciuki_vmw_ioremap((a), (n)))
#define memunmap(a) ((void)(a))
struct io_mapping { resource_size_t base; unsigned long size; pgprot_t prot; void __iomem *iomem; };
#define io_mapping_map_local_wc(m, off) ((void __iomem *)((u8 __iomem *)(m)->iomem + (off)))
#define io_mapping_unmap_local(v) ((void)(v))
#define io_mapping_map_wc(m, off, n) io_mapping_map_local_wc((m), (off))
#define io_mapping_unmap(v) ((void)(v))

/* ---- files (struct file of the DRM device; no shmem, no fd export) -----------
 * TT swap-out (ttm_tt_swapout) needs shmem backing store, which CiukiOS does
 * not have: shmem_file_setup fails with -ENOSPC and the BO stays resident
 * (TTM handles the failure, ttm_bo.c:1180-1187). Fence file descriptors
 * (sync_file, DRM_VMW_EXECBUF_FLAG_EXPORT_FENCE_FD) cross no CiukiOS process
 * boundary: get_unused_fd_flags refuses with -EMFILE before anything is
 * created, so execbuf fails before submitting. */
struct file_operations {
    struct module *owner;
    loff_t (*llseek)(struct file *, loff_t, int);
    ssize_t (*read)(struct file *, char __user *, size_t, loff_t *);
    __poll_t (*poll)(struct file *, struct poll_table_struct *);
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    long (*compat_ioctl)(struct file *, unsigned int, unsigned long);
    int (*mmap)(struct file *, struct vm_area_struct *);
    int (*open)(struct inode *, struct file *);
    int (*release)(struct inode *, struct file *);
};
struct inode { struct address_space *i_mapping; void *i_private; };
struct file {
    atomic_long_t f_count;
    void *private_data;
    const struct file_operations *f_op;
    struct address_space *f_mapping;
    struct inode *f_inode;
    fmode_t f_mode;
    unsigned int f_flags;
};
#define FMODE_READ 0x1
#define FMODE_WRITE 0x2
#define noop_llseek NULL
#define file_inode(f) ((f)->f_inode)
#define fput(f) do { (void)(f); } while (0)
#define get_file(f) (f)
#define get_unused_fd_flags(fl) (-EMFILE)
#define put_unused_fd(fd) do { (void)(fd); } while (0)
#define fd_install(fd, f) do { (void)(fd); (void)(f); } while (0)
struct file *ciuki_vmw_shmem_file_setup(const char *, loff_t, unsigned long);
#define shmem_file_setup(n, s, f) ciuki_vmw_shmem_file_setup((n), (s), (f))
#define shmem_read_mapping_page_gfp(m, i, g) ((struct page *)ERR_PTR(-ENOSPC))
#define mapping_gfp_mask(m) GFP_KERNEL
#define VM_NORESERVE 0x00200000


/* ---- PCI driver vocabulary (vmwgfx_drv.c registration and resources) ---------
 * Registration is CiukiOS's (fx-gpuplat section 3): pci_register_driver
 * records the module's pci_driver for the port glue, which calls its probe
 * once with the owner's pci_dev and the matching id_table entry. Regions are
 * the owner's (claimed before the bind); resources come from its view;
 * bus mastering is requested from the owner (the SVGA device reads command
 * buffers, GMR and MOB pages from guest memory; decision S11.1). */
#define PCI_ANY_ID (~0U)
#define PCI_VENDOR_ID_VMWARE 0x15ad          /* include/linux/pci_ids.h */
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
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    struct device_driver driver;
};
int ciuki_vmw_pci_register_driver(struct pci_driver *);
#define pci_register_driver(d) ciuki_vmw_pci_register_driver(d)
#define pci_unregister_driver(d) do { (void)(d); } while (0)
#define module_init(fn) int ciuki_module_init_##fn(void) { return fn(); }
#define module_exit(fn) void ciuki_module_exit_##fn(void) { fn(); }
#define module_driver(__driver, __register, __unregister, ...) \
    static int __driver##_init(void) { return __register(&(__driver), ##__VA_ARGS__); } \
    module_init(__driver##_init); \
    static void __driver##_exit(void) { __unregister(&(__driver), ##__VA_ARGS__); } \
    module_exit(__driver##_exit);
#define pci_resource_start(d, b) ((d)->resource[(b)].start)
#define pci_resource_len(d, b) ((d)->resource[(b)].end ? (d)->resource[(b)].end - (d)->resource[(b)].start + 1 : 0)
#define pci_request_regions(d, n) ((void)(d), 0)
#define pci_release_regions(d) do { (void)(d); } while (0)
void ciuki_vmw_pci_set_master(struct pci_dev *);
#define pci_set_master(d) ciuki_vmw_pci_set_master(d)
#define pcim_enable_device(d) ((void)(d), 0)
#define pci_set_drvdata(d, p) ((d)->dev.driver_data = (p))
#define pci_get_drvdata(d) ((d)->dev.driver_data)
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
/* devm_memremap of the FIFO BAR (vmw_setup_pci_resources): the owner's
 * mapping; devm_ioremap (SVGA3 MMIO, refused by the preflight) has none. */
#define devm_memremap(dev, a, n, f) ({ void *_m = (void *)ciuki_vmw_ioremap((a), (n)); _m ? _m : ERR_PTR(-ENXIO); })
#define devm_ioremap(dev, a, n) ((void)(dev), (void __iomem *)NULL)


/* ---- mm vocabulary of drm_gem.c (Linux v6.1.100 include/linux/mm*.h) ---------
 * Client mappings are the CiukiOS kernel's (fx-gpuplat decision D2); the
 * Linux mmap/fault paths of drm_gem.c are compiled but the port never
 * calls them. shmem-backed GEM objects (drm_gem_object_init,
 * drm_gem_get_pages) have no backing store here and fail with -ENOSPC;
 * vmwgfx buffer objects are TTM objects (drm_gem_private_object_init). */
typedef unsigned long vm_flags_t;
struct vm_area_struct {
    unsigned long vm_start, vm_end, vm_pgoff;
    vm_flags_t vm_flags;
    pgprot_t vm_page_prot;
    const struct vm_operations_struct *vm_ops;
    void *vm_private_data;
    struct file *vm_file;
    struct mm_struct *vm_mm;
};
struct vm_operations_struct {
    void (*open)(struct vm_area_struct *);
    void (*close)(struct vm_area_struct *);
    vm_fault_t (*fault)(struct vm_fault *);
    vm_fault_t (*page_mkwrite)(struct vm_fault *);
    int (*access)(struct vm_area_struct *, unsigned long, void *, int, int);
};
#define VM_READ 0x00000001
#define VM_WRITE 0x00000002
#define VM_EXEC 0x00000004
#define VM_SHARED 0x00000008
#define VM_MAYWRITE 0x00000020
#define VM_IO 0x00004000
#define VM_DONTEXPAND 0x00040000
#define VM_DONTDUMP 0x04000000
#define VM_PFNMAP 0x00000400
#define VM_MIXEDMAP 0x10000000
#define vm_get_page_prot(f) ((pgprot_t){ (f) })
static inline unsigned long vma_pages(const struct vm_area_struct *v) { return (v->vm_end - v->vm_start) >> PAGE_SHIFT; }
static inline const char *str_yes_no(bool v) { return v ? "yes" : "no"; }
#define PAGEVEC_SIZE 15
struct pagevec { unsigned char nr; bool percpu_pvec_drained; struct page *pages[PAGEVEC_SIZE]; };
static inline void pagevec_init(struct pagevec *pv) { pv->nr = 0; pv->percpu_pvec_drained = false; }
static inline unsigned pagevec_count(struct pagevec *pv) { return pv->nr; }
static inline unsigned pagevec_add(struct pagevec *pv, struct page *pg) { pv->pages[pv->nr++] = pg; return PAGEVEC_SIZE - pv->nr; }
static inline void __pagevec_release(struct pagevec *pv) { for (unsigned i = 0; i < pv->nr; i++) put_page(pv->pages[i]); pv->nr = 0; }
#define check_move_unevictable_pages(pv) do { (void)(pv); } while (0)
#define mapping_set_unevictable(m) do { (void)(m); } while (0)
#define mapping_clear_unevictable(m) do { (void)(m); } while (0)
#define mapping_gfp_constraint(m, f) (f)
#define shmem_read_mapping_page(m, i) ((struct page *)ERR_PTR(-ENOSPC))
#define unrcu_pointer(p) (p)
int ciuki_vmw_idr_for_each(const struct idr *, int (*)(int, void *, void *), void *);
#define idr_for_each(i, f, d) ciuki_vmw_idr_for_each((i), (f), (d))
struct kthread_worker { int unused; };
struct kthread_work { int unused; };
#define kthread_flush_worker(w) do { (void)(w); } while (0)
#define kthread_destroy_worker(w) do { (void)(w); } while (0)

#endif
