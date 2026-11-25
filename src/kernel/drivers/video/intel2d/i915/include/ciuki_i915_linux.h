/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 1: the Linux kernel services that the unmodified Linux
 * v6.1.100 i915 units of the gen2/gen3 submission core call
 * (drivers/gpu/drm/i915/gt/gen2_engine_cs.c, intel_ring.c,
 * intel_ring_submission.c, intel_ggtt_gmch.c; see ../build.py). Every
 * <linux/...>, <asm/...>, <trace/...> and <xen/...> header those units (and
 * the unmodified i915 and DRM headers they include) name resolves to a
 * one-line header in this directory that includes this file. The upstream
 * i915 and DRM headers themselves are used unchanged from
 * third_party/linux-i915-6.1.100. Semantics follow Linux v6.1.100; each
 * difference is stated next to the item and in
 * docs/design/f7-family-intel-gen2-gen3.md ("Linux service layer").
 *
 * Execution model (as fx-mesanv's ciuki_nouveau_linux.h): one port
 * operation runs at a time under the display owner's exclusion (the render3d
 * service reservation in the kernel, the test in a host fixture), so
 * spinlocks, mutexes, RCU and seqlocks are bookkeeping only. Interrupts are
 * not wired: waits poll the hardware status page through the port
 * (port.c). Register access goes through the owner's lease (i915_port.h);
 * the MMIO "address" the upstream code computes is a cookie that readl/writel
 * hand to the lease callbacks. Freestanding: only compiler headers. */
#ifndef CIUKI_I915_LINUX_H
#define CIUKI_I915_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>

/* ---- configuration: what Linux v6.1.100 would see on an i686 PCI box ---- */
#define CONFIG_X86 1
#define CONFIG_X86_32 1
#define CONFIG_PCI 1
#define CONFIG_DRM_I915_REQUEST_TIMEOUT 20000
#define CONFIG_DRM_I915_FENCE_TIMEOUT 10000
#define CONFIG_DRM_I915_HEARTBEAT_INTERVAL 2500
#define CONFIG_DRM_I915_PREEMPT_TIMEOUT 640
#define CONFIG_DRM_I915_MAX_REQUEST_BUSYWAIT 8000
#define CONFIG_DRM_I915_STOP_TIMEOUT 100
#define CONFIG_DRM_I915_TIMESLICE_DURATION 1
#define CONFIG_DRM_I915_USERFAULT_AUTOSUSPEND 250
#define CONFIG_DRM_I915_FORCE_PROBE ""
#define CONFIG_NR_CPUS 1
#define BITS_PER_LONG (__SIZEOF_LONG__ * 8)
#define BITS_PER_LONG_LONG 64
#define BITS_PER_BYTE 8
#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL << PAGE_SHIFT)
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PAGE_ALIGN(x) ALIGN((x), PAGE_SIZE)
#define PAGE_ALIGN_DOWN(x) ALIGN_DOWN((x), PAGE_SIZE)
#define offset_in_page(p) ((unsigned long)(p) & ~PAGE_MASK)
#define L1_CACHE_BYTES 64
#define SMP_CACHE_BYTES 64
#define ____cacheline_aligned __attribute__((aligned(SMP_CACHE_BYTES)))
#define ____cacheline_aligned_in_smp ____cacheline_aligned
#define __cacheline_aligned ____cacheline_aligned
#define THIS_MODULE ((struct module *)0)
#ifndef KBUILD_MODNAME
#define KBUILD_MODNAME "i915"
#endif
#define IS_ENABLED(option) __ciuki_is_enabled(option)
#define IS_BUILTIN(option) 0
#define IS_MODULE(option) 0
#define IS_REACHABLE(option) 0
#define __ciuki_arg_placeholder_1 0,
#define __ciuki_take_second(ignored, val, ...) val
#define __ciuki_is_enabled(x) ___ciuki_is_enabled(x)
#define ___ciuki_is_enabled(val) ____ciuki_is_enabled(__ciuki_arg_placeholder_##val)
#define ____ciuki_is_enabled(arg1_or_junk) __ciuki_take_second(arg1_or_junk 1, 0, 0)

/* ---- linux/types.h, linux/compiler.h ------------------------------------- */
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef unsigned long long u64; /* asm-generic/int-ll64.h */
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef signed long long s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef u16 __le16; typedef u32 __le32; typedef u64 __le64;
typedef u16 __be16; typedef u32 __be32; typedef u64 __be64;
typedef u32 __wsum;
typedef u64 __aligned_u64 __attribute__((aligned(8)));
typedef u32 dma_addr_t;           /* i686: 32-bit bus addresses (CONFIG_ARCH_DMA_ADDR_T_64BIT off) */
typedef u32 phys_addr_t;          /* i686 without PAE */
typedef u32 resource_size_t;
typedef unsigned int gfp_t;
typedef unsigned int slab_flags_t;
typedef unsigned int fmode_t;
typedef long long loff_t;
typedef long off_t;
typedef unsigned int uint;
typedef unsigned long ulong;
typedef unsigned short ushort;
typedef int pid_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;
typedef unsigned short umode_t;
typedef long ssize_t;
typedef unsigned long pgoff_t;
typedef unsigned long uintptr_t_linux;
typedef s64 ktime_t;
typedef s64 time64_t;
typedef unsigned long irq_hw_number_t;
typedef int __bitwise_int;
typedef unsigned int __poll_t;
typedef struct { unsigned long pte; } pte_t;
typedef struct { unsigned long pgprot; } pgprot_t;
typedef struct { u8 b[16]; } uuid_t;
typedef struct { u8 b[16]; } guid_t;
typedef unsigned long kernel_ulong_t;
typedef size_t __kernel_size_t;
typedef long __kernel_long_t;
typedef unsigned long __kernel_ulong_t;
typedef int pci_power_t;
typedef struct pm_message { int event; } pm_message_t;
typedef u32 compat_uptr_t;
#define __bitwise
#define __iomem
#define __user
#define __force
#define __rcu
#define __percpu
#define __private
#define __init
#define __exit
#define __initdata
#define __initconst
#define __read_mostly
#define __ro_after_init
#define __must_check
#define __cold
#define __weak __attribute__((weak))
#define __noreturn __attribute__((noreturn))
#define __malloc
#define __randomize_layout
#define __no_randomize_layout
#define __designated_init
#define __counted_by(m)
#define __nocast
#define __safe
#define __kernel
#define __acquires(x)
#define __releases(x)
#define __acquire(x) ((void)0)
#define __release(x) ((void)0)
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
#define __scanf(a, b)
#define __section(s)
#define __visible
#define __fallthrough __attribute__((fallthrough))
#define fallthrough __attribute__((fallthrough))
#define noinline __attribute__((noinline))
#define noinline_for_stack noinline
#ifndef __always_inline
#define __always_inline inline __attribute__((always_inline))
#endif
#define notrace
#define asmlinkage
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define barrier() __asm__ __volatile__("" ::: "memory")
#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define rmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define wmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define smp_mb() mb()
#define smp_rmb() rmb()
#define smp_wmb() wmb()
#define smp_mb__before_atomic() mb()
#define smp_mb__after_atomic() mb()
#define smp_store_mb(var, value) do { WRITE_ONCE(var, value); mb(); } while (0)
#define smp_load_acquire(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define smp_store_release(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define dma_wmb() wmb()
#define dma_rmb() rmb()
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, val) do { *(volatile __typeof__(x) *)&(x) = (val); } while (0)
#define data_race(expr) (expr)
#define __stringify_1(x...) #x
#define __stringify(x...) __stringify_1(x)
#define ___PASTE(a, b) a##b
#define __PASTE(a, b) ___PASTE(a, b)
#define __UNIQUE_ID(prefix) __PASTE(__PASTE(__UNIQUE_ID_, prefix), __COUNTER__)
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234
#endif
#define typeof __typeof__
#define __same_type(a, b) __builtin_types_compatible_p(typeof(a), typeof(b))
#define __must_be_array(a) 0
#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
/* Linux v6.1.100 compiletime_assert: diagnosed after inlining (the port is
 * always built with optimisation), so asserts on inlined constants work. */
extern void __ciuki_build_bug_on(void) __attribute__((error("BUILD_BUG_ON failed")));
#define BUILD_BUG_ON(c) do { if (__builtin_constant_p(!!(c)) && !!(c)) __ciuki_build_bug_on(); } while (0)
#define BUILD_BUG_ON_MSG(c, msg) BUILD_BUG_ON(c)
#define BUILD_BUG_ON_ZERO(e) ((int)(sizeof(struct { int:(-!!(e)); })))
#define BUILD_BUG_ON_NOT_POWER_OF_2(n) BUILD_BUG_ON((n) == 0 || (((n) & ((n) - 1)) != 0))
#define BUILD_BUG() ((void)0)
#define BUILD_BUG_ON_INVALID(e) ((void)(sizeof((long)(e))))
#define __deprecated
#define MAX_ORDER 11
#define MAX_JIFFY_OFFSET ((LONG_MAX >> 1) - 1)
#define static_assert(expr, ...) _Static_assert(expr, #expr)
#define offsetofend(T, m) (offsetof(T, m) + sizeof(((T *)0)->m))
#define sizeof_field(T, m) sizeof(((T *)0)->m)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define container_of_const(ptr, type, member) container_of(ptr, type, member)
#define __is_constexpr(x) __builtin_constant_p(x)
#define OPTIMIZER_HIDE_VAR(var) __asm__ ("" : "=r" (var) : "0" (var))
#define unreachable() __builtin_unreachable()
#define prefetch(x) ((void)(x))
#define prefetchw(x) ((void)(x))
/* The x86 PAUSE of a busy-wait (i915_request.c __i915_spin_request polls
 * the clock with it): one bounded wait step of the owner, which also lets
 * the clock and a host model's ring execution advance (port.c). */
void ciuki_i915_cpu_relax(void);
#define cpu_relax() ciuki_i915_cpu_relax()
#define might_sleep() ((void)0)
#define might_sleep_if(c) ((void)0)
#define might_lock(l) ((void)0)
#define might_fault() ((void)0)
#define cond_resched() 0
#define in_atomic() 0
#define in_interrupt() 0
#define in_irq() 0
#define in_task() 1
#define irqs_disabled() 0
#define preempt_disable() barrier()
#define preempt_enable() barrier()
#define preempt_disable_notrace() barrier()
#define preempt_enable_notrace() barrier()
#define local_irq_disable() barrier()
#define local_irq_enable() barrier()
#define local_irq_save(f) ((f) = 0)
#define local_irq_restore(f) ((void)(f))
#define local_bh_disable() barrier()
#define local_bh_enable() barrier()
#define lockdep_assert_held(l) ((void)(l))
#define lockdep_assert_not_held(l) ((void)(l))
#define lockdep_assert_held_once(l) ((void)(l))
#define lockdep_assert(c) ((void)0)
#define lockdep_assert_irqs_disabled() ((void)0)
#define lockdep_assert_none_held_once() ((void)0)
#define lockdep_set_class(l, k) ((void)(k))
#define lockdep_set_class_and_name(l, k, n) ((void)(k))
#define lockdep_set_subclass(l, s) ((void)(s))
#define lockdep_init_map(m, n, k, s) ((void)(m))
#define lock_map_acquire(m) ((void)(m))
#define lock_map_release(m) ((void)(m))
#define mutex_acquire(m, s, t, i) ((void)(m))
#define mutex_release(m, i) ((void)(m))
#define lockdep_is_held(l) 1
#define lockdep_pin_lock(l) ((struct pin_cookie){0})
#define lockdep_unpin_lock(l, c) ((void)(c))
#define lockdep_repin_lock(l, c) ((void)(c))
/* RCU on one CPU with one port entry at a time: a grace period has ended
 * at any point outside every read-side section; the callbacks call_rcu and
 * kfree_rcu queue run there (port.c: wait steps, entry exits,
 * synchronize_rcu, rcu_barrier), never inside a reader that may still
 * walk the object (gt/intel_breadcrumbs.c signal_irq_work frees contexts
 * under rcu_read_lock). */
extern int ciuki_i915_rcu_depth;
struct rcu_head;
#define rcu_read_lock() ((void)ciuki_i915_rcu_depth++)
#define rcu_read_unlock() ((void)ciuki_i915_rcu_depth--)
void ciuki_i915_call_rcu(struct rcu_head *, void (*)(struct rcu_head *));
void ciuki_i915_rcu_quiesce(void);
#define rcu_read_lock_held() 1
#define rcu_dereference(p) (p)
#define rcu_dereference_protected(p, c) (p)
#define rcu_dereference_check(p, c) (p)
#define rcu_dereference_raw(p) (p)
#define rcu_access_pointer(p) (p)
#define rcu_assign_pointer(p, v) ((p) = (v))
#define RCU_INIT_POINTER(p, v) ((p) = (v))
#define rcu_replace_pointer(rcu_ptr, ptr, c) ({ typeof(ptr) __tmp = (rcu_ptr); (rcu_ptr) = (ptr); __tmp; })
#define rcu_barrier() ciuki_i915_rcu_quiesce()
#define synchronize_rcu() ciuki_i915_rcu_quiesce()
#define synchronize_rcu_expedited() ciuki_i915_rcu_quiesce()
/* kvfree_call_rcu: the head's offset in the object stands for the callback. */
#define kfree_rcu(p, f) ciuki_i915_call_rcu(&(p)->f, (void (*)(struct rcu_head *))(uintptr_t)offsetof(__typeof__(*(p)), f))
#define unrcu_pointer(p) (p)
struct lock_class_key { int unused; };
struct lockdep_map { int unused; };
struct pin_cookie { unsigned int val; };
struct module { int unused; };
#define EXPORT_SYMBOL(s)
#define EXPORT_SYMBOL_GPL(s)
#define EXPORT_SYMBOL_NS_GPL(s, ns)
#define MODULE_LICENSE(x)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_DEVICE_TABLE(t, n)
#define MODULE_FIRMWARE(x)
#define MODULE_PARM_DESC(p, d)
#define MODULE_IMPORT_NS(ns)
#define ALLOW_ERROR_INJECTION(f, t)

/* ---- errno ----------------------------------------------------------------- */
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
#define EWOULDBLOCK EAGAIN               /* include/uapi/asm-generic/errno.h */
#define EBADSLT 57
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define EINVAL 22
#define ENFILE 23
#define ENOTTY 25
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EPIPE 32
#define EDOM 33
#define ERANGE 34
#define EDEADLK 35
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39
#define EALREADY 114
#define EINPROGRESS 115
#define ENOTCONN 107
#define ESTALE 116
#define ENOLINK 67
#define ENODATA 61
#define ETIME 62
#define ENOSR 63
#define EPROTO 71
#define EBADMSG 74
#define EOVERFLOW 75
#define EILSEQ 84
#define EOPNOTSUPP 95
#define ENOBUFS 105
#define ETIMEDOUT 110
#define ECANCELED 125
#define ENOTRECOVERABLE 131
#define EHWPOISON 133
#define ERESTARTSYS 512
#define ENOTSUPP 524
#define EPROBE_DEFER 517
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) unlikely((unsigned long)(void *)(x) >= (unsigned long)-MAX_ERRNO)
static inline void *ERR_PTR(long e) { return (void *)e; }
static inline long PTR_ERR(const void *p) { return (long)p; }
static inline bool IS_ERR(const void *p) { return IS_ERR_VALUE((unsigned long)p); }
static inline bool IS_ERR_OR_NULL(const void *p) { return !p || IS_ERR(p); }
static inline void *ERR_CAST(const void *p) { return (void *)p; }
static inline int PTR_ERR_OR_ZERO(const void *p) { return IS_ERR(p) ? (int)PTR_ERR(p) : 0; }

/* ---- string.h, kernel.h, math ------------------------------------------- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strncmp(const char *, const char *, size_t);
/* Every other string/format routine is the port's own (port.c), renamed so
 * that neither the kernel's nor a host libc's copy is replaced. */
#define strcmp ciuki_i915_strcmp
#define strcpy ciuki_i915_strcpy
#define strncpy ciuki_i915_strncpy
#define strchr ciuki_i915_strchr
#define strnlen ciuki_i915_strnlen
#define strlcpy ciuki_i915_strlcpy
#define strscpy ciuki_i915_strscpy
#define snprintf ciuki_i915_snprintf
#define scnprintf ciuki_i915_snprintf
#define vsnprintf ciuki_i915_vsnprintf
#define sscanf ciuki_i915_sscanf
#define kasprintf ciuki_i915_kasprintf
#define kstrdup ciuki_i915_kstrdup
#define kstrtouint ciuki_i915_kstrtouint
#define kstrtoint ciuki_i915_kstrtoint
#define kstrtobool ciuki_i915_kstrtobool
#define kstrtou16 ciuki_i915_kstrtou16
#define strsep ciuki_i915_strsep
int strcmp(const char *, const char *);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
char *strchr(const char *, int);
size_t strnlen(const char *, size_t);
size_t strlcpy(char *, const char *, size_t);
size_t strscpy(char *, const char *, size_t);
int snprintf(char *, size_t, const char *, ...) __printf(3, 4);
int vsnprintf(char *, size_t, const char *, va_list);
char *kasprintf(gfp_t, const char *, ...) __printf(2, 3);
char *kstrdup(const char *, gfp_t);
#define kstrdup_const(s, g) kstrdup((s), (g))
#define kfree_const(p) kfree(p)
int sscanf(const char *, const char *, ...);
int kstrtouint(const char *, unsigned int, unsigned int *);
int kstrtoint(const char *, unsigned int, int *);
int kstrtobool(const char *, bool *);
int kstrtou16(const char *, unsigned int, u16 *);
char *strsep(char **, const char *);
static inline void memset32(u32 *s, u32 v, size_t n) { while (n--) *s++ = v; }
static inline void memset64(u64 *s, u64 v, size_t n) { while (n--) *s++ = v; }
static inline const char *str_yes_no(bool v) { return v ? "yes" : "no"; }
static inline const char *str_on_off(bool v) { return v ? "on" : "off"; }
static inline const char *str_enable_disable(bool v) { return v ? "enable" : "disable"; }
static inline const char *str_enabled_disabled(bool v) { return v ? "enabled" : "disabled"; }
static inline const char *str_plural(size_t n) { return n == 1 ? "" : "s"; }
#define U8_MAX ((u8)~0U)
#define S8_MAX ((s8)(U8_MAX >> 1))
#define U16_MAX ((u16)~0U)
#define S16_MAX ((s16)(U16_MAX >> 1))
#define U32_MAX ((u32)~0U)
#define S32_MAX ((s32)(U32_MAX >> 1))
#define S32_MIN ((s32)(-S32_MAX - 1))
#define U64_MAX ((u64)~0ULL)
#define S64_MAX ((s64)(U64_MAX >> 1))
#define S64_MIN ((s64)(-S64_MAX - 1))
#define SIZE_MAX_LINUX (~(size_t)0)
#define PHYS_ADDR_MAX (~(phys_addr_t)0)
#define KTIME_MAX ((s64)~((u64)1 << 63))
#define MAX_SCHEDULE_TIMEOUT LONG_MAX
#define HZ 1000
#define MSEC_PER_SEC 1000L
#define USEC_PER_MSEC 1000L
#define NSEC_PER_USEC 1000L
#define NSEC_PER_MSEC 1000000L
#define USEC_PER_SEC 1000000L
#define NSEC_PER_SEC 1000000000L
#define SZ_1 0x00000001
#define SZ_2 0x00000002
#define SZ_4 0x00000004
#define SZ_8 0x00000008
#define SZ_16 0x00000010
#define SZ_32 0x00000020
#define SZ_64 0x00000040
#define SZ_128 0x00000080
#define SZ_256 0x00000100
#define SZ_512 0x00000200
#define SZ_1K 0x00000400
#define SZ_2K 0x00000800
#define SZ_4K 0x00001000
#define SZ_8K 0x00002000
#define SZ_16K 0x00004000
#define SZ_32K 0x00008000
#define SZ_64K 0x00010000
#define SZ_128K 0x00020000
#define SZ_256K 0x00040000
#define SZ_512K 0x00080000
#define SZ_1M 0x00100000
#define SZ_2M 0x00200000
#define SZ_4M 0x00400000
#define SZ_8M 0x00800000
#define SZ_16M 0x01000000
#define SZ_32M 0x02000000
#define SZ_64M 0x04000000
#define SZ_128M 0x08000000
#define SZ_256M 0x10000000
#define SZ_512M 0x20000000
#define SZ_1G 0x40000000
#define SZ_2G 0x80000000
#define SZ_4G 0x100000000ULL
#define SZ_8G 0x200000000ULL
#define SZ_64G 0x1000000000ULL
#define __ALIGN_KERNEL_MASK(x, mask) (((x) + (mask)) & ~(mask))
#define __ALIGN_KERNEL(x, a) __ALIGN_KERNEL_MASK(x, (typeof(x))(a) - 1)
#define ALIGN(x, a) __ALIGN_KERNEL((x), (a))
#define ALIGN_DOWN(x, a) __ALIGN_KERNEL((x) - ((a) - 1), (a))
#define PTR_ALIGN(p, a) ((typeof(p))ALIGN((unsigned long)(p), (a)))
#define PTR_ALIGN_DOWN(p, a) ((typeof(p))ALIGN_DOWN((unsigned long)(p), (a)))
#define IS_ALIGNED(x, a) (((x) & ((typeof(x))(a) - 1)) == 0)
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define DIV_ROUND_UP_ULL(ll, d) ((u64)(((u64)(ll) + (d) - 1) / (d)))
#define DIV_ROUND_CLOSEST(x, divisor) ((((x) + ((divisor) / 2)) / (divisor)))
#define DIV_ROUND_CLOSEST_ULL(x, d) ((u64)(((u64)(x) + ((d) / 2)) / (d)))
#define DIV_ROUND_DOWN_ULL(ll, d) ((u64)(ll) / (d))
#define round_up(x, y) ((((x) - 1) | ((typeof(x))((y) - 1))) + 1)
#define round_down(x, y) ((x) & ~((typeof(x))((y) - 1)))
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define rounddown(x, y) ((x) - ((x) % (y)))
#define min(x, y) ({ typeof(x) _x = (x); typeof(y) _y = (y); _x < _y ? _x : _y; })
#define max(x, y) ({ typeof(x) _x = (x); typeof(y) _y = (y); _x > _y ? _x : _y; })
#define min3(x, y, z) min((typeof(x))min(x, y), z)
#define max3(x, y, z) max((typeof(x))max(x, y), z)
#define min_t(type, x, y) ({ type _x = (x); type _y = (y); _x < _y ? _x : _y; })
#define max_t(type, x, y) ({ type _x = (x); type _y = (y); _x > _y ? _x : _y; })
#define clamp(val, lo, hi) min((typeof(val))max(val, lo), hi)
#define clamp_t(type, val, lo, hi) min_t(type, max_t(type, val, lo), hi)
#define clamp_val(val, lo, hi) clamp_t(typeof(val), val, lo, hi)
#define swap(a, b) do { typeof(a) __tmp = (a); (a) = (b); (b) = __tmp; } while (0)
#define abs(x) ({ typeof(x) __x = (x); __x < 0 ? -__x : __x; })
#define upper_32_bits(n) ((u32)(((n) >> 16) >> 16))
#define lower_32_bits(n) ((u32)((n) & 0xffffffff))
#define upper_16_bits(n) ((u16)((n) >> 16))
#define lower_16_bits(n) ((u16)((n) & 0xffff))
#define do_div(n, base) ({ u32 __base = (base); u32 __rem = (u32)((u64)(n) % __base); (n) = (u64)(n) / __base; __rem; })
static inline u64 div_u64(u64 dividend, u32 divisor) { return dividend / divisor; }
static inline s64 div_s64(s64 dividend, s32 divisor) { return dividend / divisor; }
static inline u64 div64_u64(u64 dividend, u64 divisor) { return dividend / divisor; }
static inline s64 div64_s64(s64 dividend, s64 divisor) { return dividend / divisor; }
static inline u64 div_u64_rem(u64 dividend, u32 divisor, u32 *rem) { *rem = (u32)(dividend % divisor); return dividend / divisor; }
static inline u64 mul_u32_u32(u32 a, u32 b) { return (u64)a * b; }
/* include/linux/math64.h generic mul_u64_u32_div (no 128-bit type on i686). */
static inline u64 mul_u64_u32_div(u64 a, u32 mul, u32 divisor)
{
    u64 rl = mul_u32_u32((u32)a, mul), rh = mul_u32_u32((u32)(a >> 32), mul) + (rl >> 32);
    u32 rem = (u32)(rh % divisor);
    rh /= divisor;
    u64 low = (((u64)rem << 32) | (u32)rl) / divisor;
    return ((u64)(u32)rh << 32) | (u32)low;
}
#define check_add_overflow(a, b, d) __builtin_add_overflow(a, b, d)
#define check_sub_overflow(a, b, d) __builtin_sub_overflow(a, b, d)
#define check_mul_overflow(a, b, d) __builtin_mul_overflow(a, b, d)
#define size_add(a, b) ((a) + (b))
#define size_mul(a, b) ((a) * (b))
#define struct_size(p, member, count) (sizeof(*(p)) + sizeof(*(p)->member) * (count))
#define array_size(a, b) ((a) * (b))
#define BIT(nr) (1UL << (nr))
#define BIT_ULL(nr) (1ULL << (nr))
#define BIT_MASK(nr) (1UL << ((nr) % BITS_PER_LONG))
#define BIT_WORD(nr) ((nr) / BITS_PER_LONG)
#define BITS_TO_LONGS(nr) DIV_ROUND_UP(nr, BITS_PER_LONG)
#define BITS_PER_TYPE(type) (sizeof(type) * BITS_PER_BYTE)
#define GENMASK(h, l) (((~0UL) - (1UL << (l)) + 1) & (~0UL >> (BITS_PER_LONG - 1 - (h))))
#define GENMASK_ULL(h, l) (((~0ULL) - (1ULL << (l)) + 1) & (~0ULL >> (BITS_PER_LONG_LONG - 1 - (h))))
#define __bf_shf(x) (__builtin_ffsll(x) - 1)
#define FIELD_PREP(_mask, _val) (((typeof(_mask))(_val) << __bf_shf(_mask)) & (_mask))
#define FIELD_GET(_mask, _reg) ((typeof(_mask))(((_reg) & (_mask)) >> __bf_shf(_mask)))
#define FIELD_FIT(_mask, _val) (!((((typeof(_mask))(_val)) << __bf_shf(_mask)) & ~(_mask)))
#define FIELD_MAX(_mask) ((typeof(_mask))((_mask) >> __bf_shf(_mask)))
static inline int fls(unsigned int x) { return x ? 32 - __builtin_clz(x) : 0; }
static inline int fls64(u64 x) { return x ? 64 - __builtin_clzll(x) : 0; }
static inline int ffs(int x) { return __builtin_ffs(x); }
static inline unsigned long __ffs(unsigned long w) { return (unsigned long)__builtin_ctzl(w); }
static inline unsigned long __fls(unsigned long w) { return BITS_PER_LONG - 1 - (unsigned long)__builtin_clzl(w); }
static inline unsigned long __ffs64(u64 w) { return (unsigned long)__builtin_ctzll(w); }
static inline unsigned long ffz(unsigned long w) { return __ffs(~w); }
static inline unsigned int hweight32(u32 w) { return (unsigned int)__builtin_popcount(w); }
static inline unsigned int hweight16(u16 w) { return (unsigned int)__builtin_popcount(w); }
static inline unsigned int hweight8(u8 w) { return (unsigned int)__builtin_popcount(w); }
static inline unsigned long hweight64(u64 w) { return (unsigned long)__builtin_popcountll(w); }
static inline unsigned long hweight_long(unsigned long w) { return (unsigned long)__builtin_popcountl(w); }
static inline bool is_power_of_2(unsigned long n) { return n != 0 && ((n & (n - 1)) == 0); }
static inline int ilog2_ul(unsigned long n) { return (int)__fls(n); }
#define ilog2(n) ((n) < 1 ? -1 : (int)(BITS_PER_TYPE(unsigned long long) - 1 - __builtin_clzll((unsigned long long)(n))))
#define order_base_2(n) ((n) > 1 ? ilog2((n) - 1) + 1 : 0)
static inline unsigned long rounddown_pow_of_two(unsigned long n) { return 1UL << __fls(n); }
#define fls_long_ciuki(n) ((n) ? (int)(BITS_PER_LONG - __builtin_clzl(n)) : 0)
static inline int fls_long(unsigned long l) { return fls_long_ciuki(l); }
static inline unsigned long roundup_pow_of_two(unsigned long n) { return 1UL << fls_long_ciuki(n - 1); }
static inline int get_order(unsigned long size) { return size <= PAGE_SIZE ? 0 : fls_long_ciuki((size - 1) >> PAGE_SHIFT); }
static inline s64 sign_extend64(u64 value, int index) { u8 shift = 63 - index; return (s64)(value << shift) >> shift; }
static inline s32 sign_extend32(u32 value, int index) { u8 shift = 31 - index; return (s32)(value << shift) >> shift; }
static inline u32 rol32(u32 w, unsigned int s) { return (w << (s & 31)) | (w >> ((-s) & 31)); }
static inline u32 ror32(u32 w, unsigned int s) { return (w >> (s & 31)) | (w << ((-s) & 31)); }
static inline u16 swab16(u16 x) { return __builtin_bswap16(x); }
static inline u32 swab32(u32 x) { return __builtin_bswap32(x); }
#define cpu_to_le16(x) ((__le16)(u16)(x))
#define cpu_to_le32(x) ((__le32)(u32)(x))
#define cpu_to_le64(x) ((__le64)(u64)(x))
#define le16_to_cpu(x) ((u16)(__le16)(x))
#define le32_to_cpu(x) ((u32)(__le32)(x))
#define le64_to_cpu(x) ((u64)(__le64)(x))
#define cpu_to_be32(x) ((__be32)swab32((x)))
#define be32_to_cpu(x) swab32((u32)(x))
#define get_unaligned_le16(p) (*(const u16 *)(p))
#define get_unaligned_le32(p) (*(const u32 *)(p))
static inline u32 hash_32(u32 val, unsigned int bits) { return (val * 0x61C88647u) >> (32 - bits); }
static inline u32 hash_64(u64 val, unsigned int bits) { return (u32)((val * 0x61C8864680B583EBull) >> (64 - bits)); }
#define hash_long(val, bits) hash_32((u32)(val), bits)
static inline u32 prandom_u32_max(u32 ceil) { return 0; }
#define get_random_u32() 0U
#define typecheck(type, x) 1
#define READ_ONCE_NOCHECK(x) READ_ONCE(x)
#define __diag_push()
#define __diag_pop()
#define __diag_ignore(c, v, o, r)
#define __diag_ignore_all(o, r)
#define kernel_ulong_t_ciuki unsigned long
#define _RET_IP_ ((unsigned long)__builtin_return_address(0))
#define _THIS_IP_ ({ __label__ __here; __here: (unsigned long)&&__here; })
#define __builtin_constant_p_ciuki(x) __builtin_constant_p(x)
#define DECLARE_BITMAP(name, bits) unsigned long name[BITS_TO_LONGS(bits)]
#define DECLARE_FLEX_ARRAY(TYPE, NAME) struct { struct { } __empty_##NAME; TYPE NAME[]; }
#define __DECLARE_FLEX_ARRAY(TYPE, NAME) DECLARE_FLEX_ARRAY(TYPE, NAME)
#define struct_group(NAME, MEMBERS...) union { struct { MEMBERS }; struct { MEMBERS } NAME; }
#define __struct_group(TAG, NAME, ATTRS, MEMBERS...) union { struct { MEMBERS } ATTRS; struct TAG { MEMBERS } ATTRS NAME; }

/* ---- bitops ----------------------------------------------------------------- */
static inline void set_bit(long nr, volatile unsigned long *addr) { __atomic_fetch_or(&addr[BIT_WORD(nr)], BIT_MASK(nr), __ATOMIC_SEQ_CST); }
static inline void clear_bit(long nr, volatile unsigned long *addr) { __atomic_fetch_and(&addr[BIT_WORD(nr)], ~BIT_MASK(nr), __ATOMIC_SEQ_CST); }
static inline void change_bit(long nr, volatile unsigned long *addr) { __atomic_fetch_xor(&addr[BIT_WORD(nr)], BIT_MASK(nr), __ATOMIC_SEQ_CST); }
static inline bool test_bit(long nr, const volatile unsigned long *addr) { return (addr[BIT_WORD(nr)] >> (nr % BITS_PER_LONG)) & 1UL; }
static inline bool test_and_set_bit(long nr, volatile unsigned long *addr) { return (__atomic_fetch_or(&addr[BIT_WORD(nr)], BIT_MASK(nr), __ATOMIC_SEQ_CST) & BIT_MASK(nr)) != 0; }
static inline bool test_and_clear_bit(long nr, volatile unsigned long *addr) { return (__atomic_fetch_and(&addr[BIT_WORD(nr)], ~BIT_MASK(nr), __ATOMIC_SEQ_CST) & BIT_MASK(nr)) != 0; }
#define __set_bit(nr, addr) set_bit(nr, addr)
#define __clear_bit(nr, addr) clear_bit(nr, addr)
#define __test_and_set_bit(nr, addr) test_and_set_bit(nr, addr)
#define __test_and_clear_bit(nr, addr) test_and_clear_bit(nr, addr)
#define clear_bit_unlock(nr, addr) clear_bit(nr, addr)
#define test_and_set_bit_lock(nr, addr) test_and_set_bit(nr, addr)
#define for_each_set_bit(bit, addr, size) \
    for ((bit) = 0; (bit) < (size); (bit)++) if (test_bit((bit), (addr)))
static inline void bitmap_zero(unsigned long *dst, unsigned int nbits) { memset(dst, 0, BITS_TO_LONGS(nbits) * sizeof(unsigned long)); }
static inline void bitmap_fill(unsigned long *dst, unsigned int nbits) { memset(dst, 0xff, BITS_TO_LONGS(nbits) * sizeof(unsigned long)); }
static inline bool bitmap_empty(const unsigned long *src, unsigned int nbits) { for (unsigned int i = 0; i < nbits; i++) if (test_bit(i, src)) return false; return true; }
static inline unsigned int bitmap_weight(const unsigned long *src, unsigned int nbits) { unsigned int w = 0; for (unsigned int i = 0; i < nbits; i++) w += test_bit(i, src); return w; }
static inline void bitmap_or(unsigned long *dst, const unsigned long *a, const unsigned long *b, unsigned int nbits) { for (unsigned int i = 0; i < BITS_TO_LONGS(nbits); i++) dst[i] = a[i] | b[i]; }
static inline bool bitmap_equal(const unsigned long *a, const unsigned long *b, unsigned int nbits) { for (unsigned int i = 0; i < nbits; i++) if (test_bit(i, a) != test_bit(i, b)) return false; return true; }
static inline unsigned long find_first_bit(const unsigned long *addr, unsigned long size) { for (unsigned long i = 0; i < size; i++) if (test_bit(i, addr)) return i; return size; }
static inline unsigned long find_next_bit(const unsigned long *addr, unsigned long size, unsigned long off) { for (unsigned long i = off; i < size; i++) if (test_bit(i, addr)) return i; return size; }
static inline unsigned long find_first_zero_bit(const unsigned long *addr, unsigned long size) { for (unsigned long i = 0; i < size; i++) if (!test_bit(i, addr)) return i; return size; }
static inline unsigned long find_next_zero_bit(const unsigned long *addr, unsigned long size, unsigned long off) { for (unsigned long i = off; i < size; i++) if (!test_bit(i, addr)) return i; return size; }

/* ---- bug.h, printk ------------------------------------------------------- */
void ciuki_i915_bug(const char *file, int line);
void ciuki_i915_log(const char *fmt, ...) __printf(1, 2);
#define BUG() ciuki_i915_bug(__FILE__, __LINE__)
#define BUG_ON(c) do { if (unlikely(c)) BUG(); } while (0)
#define WARN(c, fmt...) ({ int __ret_warn = !!(c); if (unlikely(__ret_warn)) { ciuki_i915_log("WARN %s:%d\n", __FILE__, __LINE__); ciuki_i915_log(fmt); } unlikely(__ret_warn); })
#define WARN_ON(c) ({ int __ret_warn = !!(c); if (unlikely(__ret_warn)) ciuki_i915_log("WARN_ON %s:%d\n", __FILE__, __LINE__); unlikely(__ret_warn); })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define WARN_ONCE(c, fmt...) WARN(c, fmt)
#define WARN_TAINT(c, t, fmt...) WARN(c, fmt)
#define pr_fmt(fmt) fmt
#define printk(fmt...) ciuki_i915_log(fmt)
#define pr_err(fmt...) ciuki_i915_log(fmt)
#define pr_warn(fmt...) ciuki_i915_log(fmt)
#define pr_notice(fmt...) ciuki_i915_log(fmt)
#define pr_info(fmt...) ciuki_i915_log(fmt)
#define pr_debug(fmt...) ((void)0)
#define pr_devel(fmt...) ((void)0)
#define pr_emerg(fmt...) ciuki_i915_log(fmt)
#define pr_crit(fmt...) ciuki_i915_log(fmt)
#define pr_info_once(fmt...) ciuki_i915_log(fmt)
#define pr_warn_once(fmt...) ciuki_i915_log(fmt)
#define pr_err_once(fmt...) ciuki_i915_log(fmt)
#define pr_notice_once(fmt...) ciuki_i915_log(fmt)
#define pr_info_ratelimited(fmt...) ciuki_i915_log(fmt)
#define pr_cont(fmt...) ((void)0)
#define no_printk(fmt...) ((void)0)
#define KERN_EMERG ""
#define KERN_ALERT ""
#define KERN_CRIT ""
#define KERN_ERR ""
#define KERN_WARNING ""
#define KERN_NOTICE ""
#define KERN_INFO ""
#define KERN_DEBUG ""
#define KERN_CONT ""
#define dump_stack() ((void)0)
#define add_taint(f, l) ((void)0)
#define TAINT_WARN 9
#define LOCKDEP_STILL_OK 1
#define print_hex_dump(...) ((void)0)
#define ratelimit_state_init(r, i, b) ((void)(r))
#define UUID_STRING_LEN 36
struct ratelimit_state { int interval, burst, printed, missed; unsigned long begin; };
#define DEFINE_RATELIMIT_STATE(name, i, b) struct ratelimit_state name = { i, b, 0, 0, 0 }
#define __ratelimit(r) 1
#define printk_ratelimit() 1

/* The remaining services, in dependency order. */
#include "ciuki_i915_struct.h"   /* lists, trees, xarray, idr, hash tables */
#include "ciuki_i915_sync.h"     /* atomics, locks, kref, wait, work, timers */
#include "ciuki_i915_mm.h"       /* pages, sg tables, DMA, MMIO, PCI, device */
#include "ciuki_i915_fence.h"    /* dma-fence, dma-resv, misc subsystems */
#include "ciuki_i915_extra.h"    /* round 2: services of the P2 units */
#endif
