/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the Linux v6.1.100 kernel services of the shared DRM
 * layer (docs/design/gpu-platform-complete.md, sections 4 and 5).
 *
 * Every <linux/...>, <asm/...> and <trace/...> header that the vendored
 * upstream units include and that is kernel infrastructure (types,
 * allocation, locking, waiting, time, user copy) resolves to a one-line
 * header in this directory that includes this file. Upstream headers that
 * are declarations or self-contained inline code (list.h, kref.h, rbtree,
 * xarray, idr, radix-tree, dma-fence, dma-resv, the DRM core headers, the
 * uapi) are vendored unchanged in third_party/linux-drm-6.1.100/include and
 * found after this directory on the include path. The implementations
 * live in ../port.c and call the platform of ../linuxdrm.h.
 *
 * Execution model (doc 4.1, 4.5): one layer operation runs at a time,
 * entered through a linuxdrm_* seam function under the render3d service
 * reservation (or a host test). Locks are therefore ownership checks: a
 * lock that is already held when the single thread takes it again is a
 * self-deadlock, which Linux would hang on; here it is a BUG (quarantine
 * plus unwind, below). Interrupts are polled: the owner's step callback
 * runs at every wait point, and timers, work items and RCU callbacks run
 * at wait points and when the outermost operation leaves.
 *
 * BUG()/BUG_ON() never panic (doc section 6): they record the site,
 * quarantine the bound device and unwind to the seam entry, which returns
 * -EIO; the device then refuses every request and keeps its resources.
 * WARN*() record the site and continue, as Linux does.
 *
 * Every wait is bounded (doc 4.5): a timed wait returns as a timed-out wait
 * does; an untimed Linux wait (MAX_SCHEDULE_TIMEOUT, wait_event,
 * mutex sleeps, wait_for_completion) that is still unsatisfied after
 * LINUXDRM_UNBOUNDED_WAIT_MS is a hung device: quarantine plus unwind with
 * -ETIMEDOUT, never a silent success.
 *
 * Freestanding: only compiler headers; never the host or kernel libc.
 * Builds for the i686 kernel (ILP32) and, for the host tests, x86-64. */
#ifndef CIUKI_LINUXDRM_LINUX_H
#define CIUKI_LINUXDRM_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>
#include <generated/autoconf.h>
#include <linux/kconfig.h>
/* CiukiOS owns struct drm_driver (src/kernel/drivers/video/drm/drm.h, the
 * render3d framework's driver table). Every Linux unit of the layer and of
 * a whole module sees upstream's struct drm_driver under this name; struct
 * tags are not linker symbols, so the rename is invisible at link time and
 * the seam (../linuxdrm.h) can name the Linux type next to drm.h. */
#define drm_driver drm_driver_linux

/* ---- linux/types.h, asm-generic/int-ll64.h -------------------------------- */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
/* linux/types.h: the C99 names are the kernel's own types (uint64_t is
 * u64, unsigned long long, on every architecture), not the host libc's;
 * <stdint.h> is therefore never included on the Linux side. */
typedef u8 uint8_t; typedef u16 uint16_t; typedef u32 uint32_t; typedef u64 uint64_t;
typedef s8 int8_t; typedef s16 int16_t; typedef s32 int32_t; typedef s64 int64_t;
typedef unsigned long uintptr_t; typedef long intptr_t;
#define UINT8_MAX U8_MAX
#define UINT16_MAX U16_MAX
#define UINT32_MAX U32_MAX
#define INT32_MAX S32_MAX
#define UINT64_MAX U64_MAX
#define UINTPTR_MAX ULONG_MAX
typedef u16 __le16; typedef u32 __le32; typedef u64 __le64;
typedef u16 __be16; typedef u32 __be32; typedef u64 __be64;
typedef u32 __wsum;
typedef unsigned int __poll_t;
typedef unsigned long __kernel_ulong_t;
typedef long __kernel_long_t;
typedef size_t __kernel_size_t;
#ifdef CONFIG_64BIT
typedef u64 dma_addr_t;
typedef u64 phys_addr_t;
typedef u64 resource_size_t;
#else
/* i686: 32-bit DMA, physical and resource addresses (no PAE). */
typedef u32 dma_addr_t;
typedef u32 phys_addr_t;
typedef u32 resource_size_t;
#endif
typedef long ssize_t;
typedef unsigned int uint;
typedef unsigned long ulong;
typedef unsigned short ushort;
typedef long long loff_t;
typedef long off_t;
typedef unsigned long kernel_ulong_t;
typedef unsigned int gfp_t;
typedef unsigned int slab_flags_t;
typedef unsigned int fmode_t;
typedef unsigned short umode_t;
typedef int pid_t;
typedef unsigned int uid_t_unused;
typedef u32 dev_t;
typedef int bool_int_unused;
typedef unsigned long uintptr_kernel_t;
typedef unsigned long pgoff_t;
typedef unsigned long vm_flags_t;
typedef u64 sector_t;
typedef s64 time64_t;
typedef struct { unsigned long pgprot; } pgprot_t;
typedef struct { int counter; } atomic_t;
typedef struct { s64 counter; } atomic64_t;
typedef atomic_t atomic_long_t_unused;
typedef struct { long counter; } atomic_long_t;
#define ATOMIC_INIT(i) { (i) }
#define ATOMIC64_INIT(i) { (i) }
#define ATOMIC_LONG_INIT(i) { (i) }
#define BITS_PER_LONG (__SIZEOF_LONG__ * 8)
#define BITS_PER_LONG_LONG 64
#define BITS_PER_BYTE 8
#define BITS_PER_TYPE(type) (sizeof(type) * BITS_PER_BYTE)
#define DECLARE_BITMAP(name, bits) unsigned long name[(((bits) + BITS_PER_LONG - 1) / BITS_PER_LONG)]

/* ---- linux/compiler*.h, linux/stddef.h, linux/const.h -------------------- */
#define __iomem
#define __user
#define __kernel
#define __force
#define __rcu
#define __percpu
#define __bitwise
#define __private
#define __safe
#define __must_hold(x)
#define __acquires(x)
#define __releases(x)
#define __acquire(x) (void)0
#define __release(x) (void)0
#define __cond_lock(x, c) (c)
#define __init
#define __exit
#define __initdata
#define __initconst
#define __ref
#define __read_mostly
#define __ro_after_init
#define __cacheline_aligned
#define __cacheline_aligned_in_smp
#define ____cacheline_aligned
#define ____cacheline_aligned_in_smp
#define __visible
#define __always_inline inline __attribute__((always_inline))
#define noinline __attribute__((noinline))
#define __noreturn __attribute__((noreturn))
#define __printf(a, b) __attribute__((format(printf, a, b)))
#define __scanf(a, b) __attribute__((format(scanf, a, b)))
#define __packed __attribute__((packed))
#define __aligned(x) __attribute__((aligned(x)))
#define __weak __attribute__((weak))
#define __pure __attribute__((pure))
#define __attribute_const__ __attribute__((const))
#define __must_check __attribute__((warn_unused_result))
#define __malloc __attribute__((malloc))
#define __alloc_size(...)
#define __realloc_size(...)
#define __always_unused __attribute__((unused))
#define __maybe_unused __attribute__((unused))
#define __used __attribute__((used))
#define __unused_ciuki __attribute__((unused))
#define __section(s) __attribute__((section(s)))
#define __cold __attribute__((cold))
#define __flatten
#define __nocfi
#define __randomize_layout
#define __no_randomize_layout
#define __diag_push()
#define __diag_pop()
#define __diag_ignore(...)
#define __diag_ignore_all(...)
#define notrace
#define __kprobes
#define fallthrough __attribute__((fallthrough))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define barrier() __asm__ __volatile__("" ::: "memory")
#define barrier_data(p) __asm__ __volatile__("" : : "r"(p) : "memory")
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v) do { *(volatile __typeof__(x) *)&(x) = (v); } while (0)
#define __READ_ONCE(x) READ_ONCE(x)
#define __WRITE_ONCE(x, v) WRITE_ONCE(x, v)
#define data_race(expr) (expr)
#define OPTIMIZER_HIDE_VAR(var) __asm__ ("" : "=r" (var) : "0" (var))
#define __same_type(a, b) __builtin_types_compatible_p(__typeof__(a), __typeof__(b))
#define __must_be_array(a) 0
#define BUILD_BUG_ON_ZERO(e) ((int)(sizeof(struct { int:(-!!(e)); })))
/* Round 4: Linux's compiletime_assert (include/linux/compiler_types.h
 * 343-367, build_bug.h 39-50): a call to an error-attributed function the
 * optimiser removes when the condition folds to false, so conditions that
 * are constant only after folding (drm_edid.c 4035: CEA mode table loads)
 * are checked as upstream checks them. */
#define __compiletime_error(msg) __attribute__((__error__(msg)))
#define __ldrm_compiletime_assert(cond, msg, prefix, suffix) \
    do { extern void prefix##suffix(void) __compiletime_error(msg); if (!(cond)) prefix##suffix(); } while (0)
#define _ldrm_compiletime_assert(cond, msg, prefix, suffix) __ldrm_compiletime_assert(cond, msg, prefix, suffix)
#define compiletime_assert(cond, msg) _ldrm_compiletime_assert(cond, msg, __ldrm_compiletime_assert_, __COUNTER__)
#define BUILD_BUG_ON_MSG(c, msg) compiletime_assert(!(c), msg)
#define BUILD_BUG_ON(c) BUILD_BUG_ON_MSG(c, "BUILD_BUG_ON failed: " #c)
#define __BUILD_BUG_ON_NOT_POWER_OF_2(n) BUILD_BUG_ON(((n) & ((n) - 1)) != 0)
#define BUILD_BUG_ON_NOT_POWER_OF_2(n) BUILD_BUG_ON((n) == 0 || (((n) & ((n) - 1)) != 0))
#define BUILD_BUG() do { } while (0)
#define static_assert(expr, ...) _Static_assert(expr, #expr)
#define __is_constexpr(x) (sizeof(int) == sizeof(*(8 ? ((void *)((long)(x) * 0l)) : (int *)8)))
#define offsetofend(TYPE, MEMBER) (offsetof(TYPE, MEMBER) + sizeof(((TYPE *)0)->MEMBER))
#define sizeof_field(TYPE, MEMBER) sizeof((((TYPE *)0)->MEMBER))
#define container_of(ptr, type, member) ({ void *__mptr = (void *)(ptr); ((type *)((char *)__mptr - offsetof(type, member))); })
#define container_of_const(ptr, type, member) container_of(ptr, type, member)
#define typeof_member(T, m) __typeof__(((T *)0)->m)
#define _AC(X, Y) X
#define _AT(T, X) ((T)(X))
#define _UL(x) ((unsigned long)(x))
#define _ULL(x) ((unsigned long long)(x))
#define UL(x) _UL(x)
#define ULL(x) _ULL(x)
#define __stringify_1(x...) #x
#define __stringify(x...) __stringify_1(x)
#define ___PASTE(a, b) a##b
#define __PASTE(a, b) ___PASTE(a, b)
#define __UNIQUE_ID(prefix) __PASTE(__PASTE(__UNIQUE_ID_, prefix), __COUNTER__)
#define struct_group(NAME, MEMBERS...) union { struct { MEMBERS }; struct { MEMBERS } NAME; }
#define struct_group_tagged(TAG, NAME, MEMBERS...) union { struct { MEMBERS }; struct TAG { MEMBERS } NAME; }
#define DECLARE_FLEX_ARRAY(TYPE, NAME) struct { struct { } __empty_##NAME; TYPE NAME[]; }
#define __counted_by(m)
#define unsafe_memcpy(dst, src, bytes, justification) memcpy(dst, src, bytes)

/* ---- limits, minmax, math, kernel.h helpers ------------------------------ */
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
#define SIZE_MAX_CIUKI ((size_t)~(size_t)0)
#define PHYS_ADDR_MAX (~(phys_addr_t)0)
#define LLONG_MAX_CIUKI __LONG_LONG_MAX__
#define KTIME_MAX ((s64)~((u64)1 << 63))
#define KTIME_SEC_MAX (KTIME_MAX / NSEC_PER_SEC)
#define __cmp(x, y, op) ((x) op (y) ? (x) : (y))
#define min(x, y) ({ __typeof__(x) _mx = (x); __typeof__(y) _my = (y); (void)(&_mx == &_my); _mx < _my ? _mx : _my; })
#define max(x, y) ({ __typeof__(x) _Mx = (x); __typeof__(y) _My = (y); (void)(&_Mx == &_My); _Mx > _My ? _Mx : _My; })
#define min3(x, y, z) min((__typeof__(x))min(x, y), z)
#define max3(x, y, z) max((__typeof__(x))max(x, y), z)
#define min_t(type, x, y) ({ type _tx = (x); type _ty = (y); _tx < _ty ? _tx : _ty; })
#define max_t(type, x, y) ({ type _tx = (x); type _ty = (y); _tx > _ty ? _tx : _ty; })
#define min_not_zero(x, y) ({ __typeof__(x) __x = (x); __typeof__(y) __y = (y); __x == 0 ? __y : ((__y == 0) ? __x : min(__x, __y)); })
#define clamp(val, lo, hi) min((__typeof__(val))max(val, lo), hi)
#define clamp_t(type, val, lo, hi) min_t(type, max_t(type, val, lo), hi)
#define clamp_val(val, lo, hi) clamp_t(__typeof__(val), val, lo, hi)
/* lib/sort.c includes no header that defines swap() (its wrapper has a
 * member called swap): the recipe builds it with CIUKI_LDRM_NO_SWAP. */
#ifndef CIUKI_LDRM_NO_SWAP
#define swap(a, b) do { __typeof__(a) __tmp = (a); (a) = (b); (b) = __tmp; } while (0)
#endif
#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define DIV_ROUND_UP_ULL(ll, d) ({ unsigned long long _tmp = (ll) + (d) - 1; ciuki_div_u64(_tmp, (d)); })
#define DIV_ROUND_CLOSEST(x, divisor) (((x) + ((divisor) / 2)) / (divisor))
/* include/linux/math.h */
#define DIV_ROUND_CLOSEST_ULL(x, divisor) ({ __typeof__(divisor) __d = (divisor); unsigned long long _tmp = (x) + (__d) / 2; do_div(_tmp, __d); _tmp; })
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define rounddown(x, y) ((x) - ((x) % (y)))
#define __round_mask(x, y) ((__typeof__(x))((y) - 1))
#define round_up(x, y) ((((x) - 1) | __round_mask(x, y)) + 1)
#define round_down(x, y) ((x) & ~__round_mask(x, y))
#define ALIGN(x, a) __ALIGN_KERNEL((x), (a))
#define ALIGN_DOWN(x, a) __ALIGN_KERNEL((x) - ((a) - 1), (a))
#define __ALIGN_KERNEL(x, a) __ALIGN_KERNEL_MASK(x, (__typeof__(x))(a) - 1)
#define __ALIGN_KERNEL_MASK(x, mask) (((x) + (mask)) & ~(mask))
#define PTR_ALIGN(p, a) ((__typeof__(p))ALIGN((unsigned long)(p), (a)))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define upper_32_bits(n) ((u32)(((n) >> 16) >> 16))
#define lower_32_bits(n) ((u32)((n) & 0xffffffff))
#define BIT(nr) (UL(1) << (nr))
#define BIT_ULL(nr) (ULL(1) << (nr))
#define BIT_MASK(nr) (UL(1) << ((nr) % BITS_PER_LONG))
#define BIT_WORD(nr) ((nr) / BITS_PER_LONG)
#define BITS_TO_LONGS(nr) DIV_ROUND_UP(nr, BITS_PER_BYTE * sizeof(long))
#define GENMASK(h, l) (((~UL(0)) - (UL(1) << (l)) + 1) & (~UL(0) >> (BITS_PER_LONG - 1 - (h))))
#define GENMASK_ULL(h, l) (((~ULL(0)) - (ULL(1) << (l)) + 1) & (~ULL(0) >> (BITS_PER_LONG_LONG - 1 - (h))))
#define is_power_of_2_ciuki(n) ((n) != 0 && (((n) & ((n) - 1)) == 0))
static inline bool is_power_of_2(unsigned long n) { return n != 0 && ((n & (n - 1)) == 0); }
#define abs(x) ({ __typeof__(x) _a = (x); _a < 0 ? -_a : _a; })
#define do_div(n, base) ({ u32 __base = (base); u32 __rem = (u32)((n) % __base); (n) = (n) / __base; __rem; })
static inline u64 ciuki_div_u64(u64 dividend, u64 divisor) { return dividend / divisor; }
static inline u64 div_u64(u64 dividend, u32 divisor) { return dividend / divisor; }
static inline s64 div_s64(s64 dividend, s32 divisor) { return dividend / divisor; }
static inline u64 div64_u64(u64 dividend, u64 divisor) { return dividend / divisor; }
static inline s64 div64_s64(s64 dividend, s64 divisor) { return dividend / divisor; }
static inline u64 div_u64_rem(u64 dividend, u32 divisor, u32 *remainder)
{ *remainder = (u32)(dividend % divisor); return dividend / divisor; }
static inline u64 div64_u64_rem(u64 dividend, u64 divisor, u64 *remainder)
{ *remainder = dividend % divisor; return dividend / divisor; }
static inline u64 mul_u32_u32(u32 a, u32 b) { return (u64)a * b; }
#define check_add_overflow(a, b, d) __builtin_add_overflow(a, b, d)
#define check_sub_overflow(a, b, d) __builtin_sub_overflow(a, b, d)
#define check_mul_overflow(a, b, d) __builtin_mul_overflow(a, b, d)
static inline size_t size_mul(size_t a, size_t b) { size_t r; return __builtin_mul_overflow(a, b, &r) ? (size_t)-1 : r; }
static inline size_t size_add(size_t a, size_t b) { size_t r; return __builtin_add_overflow(a, b, &r) ? (size_t)-1 : r; }
#define array_size(a, b) size_mul(a, b)
#define array3_size(a, b, c) size_mul(size_mul(a, b), c)
#define struct_size(p, member, count) size_add(sizeof(*(p)), size_mul(sizeof(*(p)->member), count))
#define flex_array_size(p, member, count) size_mul(count, sizeof(*(p)->member))
#define array_index_nospec(index, size) ((index) < (size) ? (index) : 0)
#define REPEAT_BYTE(x) ((~0ul / 0xff) * (x))
#define u64_to_user_ptr(x) ((void __user *)(uintptr_t)(x))
#define PTR_IF(cond, ptr) ((cond) ? (ptr) : NULL)
#define kernel_ulong_dummy_unused 0
#define might_sleep() do { } while (0)
#define might_sleep_if(c) do { } while (0)
#define might_fault() do { } while (0)
#define might_resched() do { } while (0)
#define cond_resched() ((void)0, 0)
#define cpu_relax() barrier()
#define prefetch(x) ((void)(x))
#define prefetchw(x) ((void)(x))
#define smp_processor_id() 0
#define raw_smp_processor_id() 0
#define num_online_cpus() 1U
#define num_possible_cpus() 1U
#define for_each_possible_cpu(cpu) for ((cpu) = 0; (cpu) < 1; (cpu)++)
#define for_each_online_cpu(cpu) for ((cpu) = 0; (cpu) < 1; (cpu)++)
#define nr_cpu_ids 1U
#define cpu_online(cpu) ((cpu) == 0)
#define SMP_CACHE_BYTES 64
#define L1_CACHE_BYTES 64
#define cache_line_size() 64
#define PAGE_SHIFT 12
#define PAGE_SIZE (_AC(1, UL) << PAGE_SHIFT)
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PAGE_ALIGN(addr) ALIGN(addr, PAGE_SIZE)
#define PAGE_ALIGNED(addr) IS_ALIGNED((unsigned long)(addr), PAGE_SIZE)
#define offset_in_page(p) ((unsigned long)(p) & ~PAGE_MASK)
#define PFN_UP(x) (((x) + PAGE_SIZE - 1) >> PAGE_SHIFT)
#define PFN_DOWN(x) ((x) >> PAGE_SHIFT)
#define ARCH_KMALLOC_MINALIGN __alignof__(unsigned long long)
#define ARCH_SLAB_MINALIGN __alignof__(unsigned long long)
#define KSYM_SYMBOL_LEN 128
#define TASK_COMM_LEN 16
#define NSEC_PER_USEC 1000L
#define NSEC_PER_MSEC 1000000L
#define USEC_PER_MSEC 1000L
#define MSEC_PER_SEC 1000L
#define USEC_PER_SEC 1000000L
#define NSEC_PER_SEC 1000000000L
#define HZ CONFIG_HZ
#define MAX_SCHEDULE_TIMEOUT LONG_MAX
#define MAX_JIFFY_OFFSET ((LONG_MAX >> 1) - 1)
#define ULONG_CMP_GE(a, b) (ULONG_MAX / 2 >= (a) - (b))
#define ULONG_CMP_LT(a, b) (ULONG_MAX / 2 < (a) - (b))

/* ---- errno (vendored uapi asm-generic/errno*.h and linux/errno.h) -------- */
#include <asm-generic/errno.h>
#include <linux/errno.h>
#include <linux/err.h>

/* ---- string (freestanding libc subset the kernel image provides) --------- */
void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
size_t ldrm_strnlen(const char *, size_t);
size_t ldrm_strscpy(char *, const char *, size_t);
char *ldrm_kstrdup(const char *, gfp_t);
void *ldrm_kmemdup(const void *, size_t, gfp_t);
char *ldrm_strchr(const char *, int);
char *ldrm_strrchr(const char *, int);
char *ldrm_strsep(char **, const char *);
char *ldrm_strstr(const char *, const char *);
char *ldrm_strncpy(char *, const char *, size_t);
#define strchr ldrm_strchr
#define strrchr ldrm_strrchr
#define strsep ldrm_strsep
#define strstr ldrm_strstr
#define strncpy ldrm_strncpy
#define strnlen ldrm_strnlen
#define strscpy(d, s, n) ((ssize_t)ldrm_strscpy((d), (s), (n)))
#define kstrdup ldrm_kstrdup
#define kstrdup_const ldrm_kstrdup
#define kfree_const kfree
#define kmemdup ldrm_kmemdup
static inline void memset32(u32 *s, u32 v, size_t count) { while (count--) *s++ = v; }
static inline void memset64(u64 *s, u64 v, size_t count) { while (count--) *s++ = v; }
static inline bool mem_is_zero_ciuki(const void *s, size_t n)
{ const u8 *p = s; while (n--) if (*p++) return false; return true; }
int ldrm_snprintf(char *, size_t, const char *, ...) __printf(3, 4);
int ldrm_vsnprintf(char *, size_t, const char *, va_list);
#define snprintf ldrm_snprintf
#define vsnprintf ldrm_vsnprintf
#define scnprintf ldrm_scnprintf
int ldrm_scnprintf(char *, size_t, const char *, ...) __printf(3, 4);

/* ---- printk, dev_printk (bounded records through the platform log) ------- */
struct va_format { const char *fmt; va_list *va; };
struct debugfs_reg32 { char *name; unsigned long offset; };
struct debugfs_regset32 { const struct debugfs_reg32 *regs; int nregs; void __iomem *base; struct device *dev; };
struct dentry;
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
#define KERN_DEFAULT ""
#define LOGLEVEL_DEBUG 7
int ldrm_printk(const char *fmt, ...) __printf(1, 2);
int ldrm_vprintk(const char *fmt, va_list);
#define printk ldrm_printk
#define vprintk ldrm_vprintk
#define no_printk(fmt, ...) ({ if (0) ldrm_printk(fmt, ##__VA_ARGS__); 0; })
#define pr_fmt_ciuki(fmt) fmt
#ifndef pr_fmt
#define pr_fmt(fmt) fmt
#endif
#define pr_emerg(fmt, ...) printk(KERN_EMERG pr_fmt(fmt), ##__VA_ARGS__)
#define pr_alert(fmt, ...) printk(KERN_ALERT pr_fmt(fmt), ##__VA_ARGS__)
#define pr_crit(fmt, ...) printk(KERN_CRIT pr_fmt(fmt), ##__VA_ARGS__)
#define pr_err(fmt, ...) printk(KERN_ERR pr_fmt(fmt), ##__VA_ARGS__)
#define pr_warn(fmt, ...) printk(KERN_WARNING pr_fmt(fmt), ##__VA_ARGS__)
#define pr_notice(fmt, ...) printk(KERN_NOTICE pr_fmt(fmt), ##__VA_ARGS__)
#define pr_info(fmt, ...) printk(KERN_INFO pr_fmt(fmt), ##__VA_ARGS__)
#define pr_cont(fmt, ...) printk(KERN_CONT fmt, ##__VA_ARGS__)
#define pr_debug(fmt, ...) no_printk(fmt, ##__VA_ARGS__)
#define pr_devel(fmt, ...) no_printk(fmt, ##__VA_ARGS__)
#define pr_err_once pr_err
#define pr_warn_once pr_warn
#define pr_info_once pr_info
#define pr_warn_ratelimited pr_warn
#define pr_err_ratelimited pr_err
#define printk_once printk
#define printk_ratelimited printk
#define printk_ratelimit() 1
struct device;
void ldrm_dev_printk(const struct device *, const char *level, const char *fmt, ...) __printf(3, 4);
#define dev_printk(level, d, fmt, ...) ldrm_dev_printk((d), level, fmt, ##__VA_ARGS__)
#define dev_emerg(d, fmt, ...) ldrm_dev_printk((d), KERN_EMERG, fmt, ##__VA_ARGS__)
#define dev_crit(d, fmt, ...) ldrm_dev_printk((d), KERN_CRIT, fmt, ##__VA_ARGS__)
#define dev_alert(d, fmt, ...) ldrm_dev_printk((d), KERN_ALERT, fmt, ##__VA_ARGS__)
#define dev_err(d, fmt, ...) ldrm_dev_printk((d), KERN_ERR, fmt, ##__VA_ARGS__)
#define dev_warn(d, fmt, ...) ldrm_dev_printk((d), KERN_WARNING, fmt, ##__VA_ARGS__)
#define dev_notice(d, fmt, ...) ldrm_dev_printk((d), KERN_NOTICE, fmt, ##__VA_ARGS__)
#define dev_info(d, fmt, ...) ldrm_dev_printk((d), KERN_INFO, fmt, ##__VA_ARGS__)
#define dev_dbg(d, fmt, ...) ({ if (0) ldrm_dev_printk((d), KERN_DEBUG, fmt, ##__VA_ARGS__); })
#define dev_err_once dev_err
#define dev_warn_once dev_warn
#define dev_info_once dev_info
#define dev_err_ratelimited dev_err
#define dev_warn_ratelimited dev_warn
#define dev_err_probe(d, err, fmt, ...) ({ ldrm_dev_printk((d), KERN_ERR, fmt, ##__VA_ARGS__); (err); })
#define print_hex_dump(...) do { } while (0)
#define dump_stack() do { } while (0)

/* ---- BUG/WARN: quarantine + unwind, record + continue (doc section 6) ---- */
void ldrm_bug(const char *file, int line) __attribute__((noreturn));
/* A revoked I/O authority is a device error, not a BUG. Quarantine and
 * unwind an active driver entry; outside an entry return -EIO safely. */
int ldrm_io_fault(const char *reason);
int ldrm_warn(const char *file, int line, const char *what);
#define BUG() ldrm_bug(__FILE__, __LINE__)
#define BUG_ON(condition) do { if (unlikely(condition)) BUG(); } while (0)
#define WARN_ON(condition) ({ int __ret_warn_on = !!(condition); \
        if (unlikely(__ret_warn_on)) ldrm_warn(__FILE__, __LINE__, #condition); unlikely(__ret_warn_on); })
#define WARN_ON_ONCE(condition) WARN_ON(condition)
#define WARN(condition, format...) ({ int __ret_warn_on = !!(condition); \
        if (unlikely(__ret_warn_on)) ldrm_warn(__FILE__, __LINE__, #condition); unlikely(__ret_warn_on); })
#define WARN_ONCE(condition, format...) WARN(condition, format)
#define WARN_TAINT(condition, taint, format...) WARN(condition, format)
#define WARN_TAINT_ONCE(condition, taint, format...) WARN(condition, format)
#define VM_BUG_ON(c) BUG_ON(c)
#define VM_WARN_ON(c) WARN_ON(c)
#define VM_WARN_ON_ONCE(c) WARN_ON_ONCE(c)
#define BUILD_BUG_ON_INVALID(e) ((void)(sizeof((long)(e))))
#define lockdep_assert_held(l) do { (void)(l); } while (0)
#define lockdep_assert_held_once(l) do { (void)(l); } while (0)
#define lockdep_assert_not_held(l) do { (void)(l); } while (0)
#define lockdep_assert_irqs_disabled() do { } while (0)
#define lockdep_assert_irqs_enabled() do { } while (0)
#define lockdep_assert(c) do { (void)(c); } while (0)
#define lockdep_assert_once(c) do { (void)(c); } while (0)
#define lockdep_is_held(l) 1
#define lockdep_set_class(l, k) do { (void)(k); } while (0)
#define lockdep_set_class_and_name(l, k, n) do { (void)(k); } while (0)
#define lockdep_set_subclass(l, s) do { } while (0)
#define lockdep_init_map(m, n, k, s) do { } while (0)
#define lock_map_acquire(m) do { } while (0)
#define lock_map_release(m) do { } while (0)
#define lock_acquire_shared_recursive(...) do { } while (0)
#define lock_release(...) do { } while (0)
#define _RET_IP_ ((unsigned long)__builtin_return_address(0))
#define _THIS_IP_ ({ __label__ __here; __here: (unsigned long)&&__here; })
#define might_lock(l) do { } while (0)
#define might_lock_nested(l, s) do { } while (0)
#define debug_check_no_locks_freed(a, l) do { } while (0)
#define SINGLE_DEPTH_NESTING 1
struct lock_class_key { int unused; };
struct lockdep_map { int unused; };
#define STATIC_LOCKDEP_MAP_INIT(n, k) { 0 }
#define DEFINE_WAIT_OVERRIDE_MAP(n, t) struct lockdep_map n = { 0 }

/* ---- export, module, init (registration: replaced, doc section 3) -------- */
#define EXPORT_SYMBOL(sym)
#define EXPORT_SYMBOL_GPL(sym)
#define EXPORT_SYMBOL_NS(sym, ns)
#define EXPORT_SYMBOL_NS_GPL(sym, ns)
#define MODULE_LICENSE(x)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_VERSION(x)
#define MODULE_DEVICE_TABLE(t, n)
#define MODULE_FIRMWARE(x)
#define MODULE_PARM_DESC(p, d)
#define MODULE_IMPORT_NS(ns)
#define MODULE_ALIAS(x)
#define MODULE_SOFTDEP(x)
#define THIS_MODULE ((struct module *)0)
#define module_param(name, type, perm)
#define module_param_named(name, value, type, perm)
#define module_param_unsafe(name, type, perm)
#define module_param_named_unsafe(name, value, type, perm)
#define core_param(name, var, type, perm)
#define try_module_get(m) true
#define module_put(m) do { } while (0)
#define __module_get(m) do { } while (0)
struct module;
/* module_init/module_exit name a unit's entry ldrm_init_<unit> (the unit's
 * CIUKI_LDRM_UNIT, set by the recipe), run by the layer or a test, never
 * by an initcall table. */
#ifndef CIUKI_LDRM_UNIT
#define CIUKI_LDRM_UNIT unit
#endif
#define ldrm_init_name(u) __PASTE(ldrm_init_, u)
#define ldrm_exit_name(u) __PASTE(ldrm_exit_, u)
#define module_init(fn) int ldrm_init_name(CIUKI_LDRM_UNIT)(void) { return fn(); }
#define module_exit(fn) void ldrm_exit_name(CIUKI_LDRM_UNIT)(void) { fn(); }
#define late_initcall(fn) module_init(fn)
#define subsys_initcall(fn) module_init(fn)
#define arch_initcall(fn) module_init(fn)
#define core_initcall(fn) module_init(fn)
#define device_initcall(fn) module_init(fn)

/* ---- atomics (one CPU; interrupts are polled, never asynchronous) -------- */
#define atomic_read(v) READ_ONCE((v)->counter)
#define atomic_set(v, i) WRITE_ONCE((v)->counter, (i))
#define atomic_set_release(v, i) atomic_set(v, i)
#define atomic_read_acquire(v) atomic_read(v)
static inline void atomic_add(int i, atomic_t *v) { __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline void atomic_sub(int i, atomic_t *v) { __atomic_sub_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline void atomic_inc(atomic_t *v) { atomic_add(1, v); }
static inline void atomic_dec(atomic_t *v) { atomic_sub(1, v); }
static inline int atomic_add_return(int i, atomic_t *v) { return __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline int atomic_sub_return(int i, atomic_t *v) { return __atomic_sub_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline int atomic_inc_return(atomic_t *v) { return atomic_add_return(1, v); }
static inline int atomic_dec_return(atomic_t *v) { return atomic_sub_return(1, v); }
static inline int atomic_fetch_add(int i, atomic_t *v) { return __atomic_fetch_add(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline int atomic_fetch_inc(atomic_t *v) { return atomic_fetch_add(1, v); }
static inline int atomic_fetch_dec(atomic_t *v) { return __atomic_fetch_sub(&v->counter, 1, __ATOMIC_SEQ_CST); }
static inline bool atomic_dec_and_test(atomic_t *v) { return atomic_dec_return(v) == 0; }
static inline bool atomic_inc_and_test(atomic_t *v) { return atomic_inc_return(v) == 0; }
static inline bool atomic_sub_and_test(int i, atomic_t *v) { return atomic_sub_return(i, v) == 0; }
static inline int atomic_xchg(atomic_t *v, int n) { return __atomic_exchange_n(&v->counter, n, __ATOMIC_SEQ_CST); }
static inline int atomic_cmpxchg(atomic_t *v, int o, int n)
{ __atomic_compare_exchange_n(&v->counter, &o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return o; }
static inline bool atomic_try_cmpxchg(atomic_t *v, int *o, int n)
{ return __atomic_compare_exchange_n(&v->counter, o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
static inline int atomic_fetch_add_unless(atomic_t *v, int a, int u)
{ int c = atomic_read(v); while (c != u && !atomic_try_cmpxchg(v, &c, c + a)) { } return c; }
static inline bool atomic_add_unless(atomic_t *v, int a, int u) { return atomic_fetch_add_unless(v, a, u) != u; }
#define atomic_inc_not_zero(v) atomic_add_unless((v), 1, 0)
static inline void atomic_or(int i, atomic_t *v) { __atomic_or_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline void atomic_andnot(int i, atomic_t *v) { __atomic_and_fetch(&v->counter, ~i, __ATOMIC_SEQ_CST); }
/* 64-bit atomics: plain arithmetic. Only the single layer thread touches
 * them (doc 4.1: no asynchronous interrupt runs layer code). */
#define atomic64_read(v) ((v)->counter)
#define atomic64_set(v, i) ((v)->counter = (i))
static inline s64 atomic64_add_return(s64 i, atomic64_t *v) { return v->counter += i; }
static inline s64 atomic64_sub_return(s64 i, atomic64_t *v) { return v->counter -= i; }
static inline s64 atomic64_fetch_add(s64 i, atomic64_t *v) { s64 o = v->counter; v->counter += i; return o; }
static inline s64 atomic64_inc_return(atomic64_t *v) { return ++v->counter; }
static inline s64 atomic64_dec_return(atomic64_t *v) { return --v->counter; }
static inline void atomic64_inc(atomic64_t *v) { v->counter++; }
static inline void atomic64_dec(atomic64_t *v) { v->counter--; }
static inline void atomic64_add(s64 i, atomic64_t *v) { v->counter += i; }
static inline void atomic64_sub(s64 i, atomic64_t *v) { v->counter -= i; }
#define atomic_long_read(v) READ_ONCE((v)->counter)
#define atomic_long_set(v, i) WRITE_ONCE((v)->counter, (i))
static inline long atomic_long_inc_return(atomic_long_t *v) { return __atomic_add_fetch(&v->counter, 1, __ATOMIC_SEQ_CST); }
static inline void atomic_long_inc(atomic_long_t *v) { __atomic_add_fetch(&v->counter, 1, __ATOMIC_SEQ_CST); }
static inline void atomic_long_dec(atomic_long_t *v) { __atomic_sub_fetch(&v->counter, 1, __ATOMIC_SEQ_CST); }
static inline void atomic_long_add(long i, atomic_long_t *v) { __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline void atomic_long_sub(long i, atomic_long_t *v) { __atomic_sub_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
#define xchg(p, n) __atomic_exchange_n((p), (n), __ATOMIC_SEQ_CST)
#define cmpxchg(p, o, n) ({ __typeof__(*(p)) __o = (o); \
        __atomic_compare_exchange_n((p), &__o, (n), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); __o; })
#define cmpxchg_relaxed cmpxchg
#define try_cmpxchg(p, po, n) __atomic_compare_exchange_n((p), (po), (n), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
#define smp_mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define smp_rmb() barrier()
#define smp_wmb() barrier()
#define mb() smp_mb()
#define rmb() smp_rmb()
#define wmb() smp_wmb()
#define dma_rmb() barrier()
#define dma_wmb() barrier()
#define smp_mb__before_atomic() barrier()
#define smp_mb__after_atomic() barrier()
#define smp_mb__after_spinlock() barrier()
#define smp_store_mb(var, value) do { WRITE_ONCE(var, value); smp_mb(); } while (0)
#define smp_store_release(p, v) do { barrier(); WRITE_ONCE(*(p), (v)); } while (0)
#define smp_load_acquire(p) ({ __typeof__(*(p)) ___p1 = READ_ONCE(*(p)); barrier(); ___p1; })
#define smp_acquire__after_ctrl_dep() barrier()
#define virt_mb() smp_mb()

/* ---- refcount_t (lib/refcount.c semantics: saturate, WARN, never wrap) --- */
typedef struct refcount_struct { atomic_t refs; } refcount_t;
#define REFCOUNT_INIT(n) { .refs = ATOMIC_INIT(n) }
#define REFCOUNT_SATURATED (INT_MIN / 2)
void ldrm_refcount_warn(refcount_t *, const char *what);
static inline void refcount_set(refcount_t *r, int n) { atomic_set(&r->refs, n); }
static inline unsigned int refcount_read(const refcount_t *r) { return (unsigned int)atomic_read(&r->refs); }
static inline bool refcount_add_not_zero(int i, refcount_t *r)
{
    int old = atomic_read(&r->refs);
    if (!old) return false;
    if (old < 0 || old + i < 0) { ldrm_refcount_warn(r, "saturated"); return true; }
    atomic_set(&r->refs, old + i);
    return true;
}
static inline bool refcount_inc_not_zero(refcount_t *r) { return refcount_add_not_zero(1, r); }
static inline void refcount_add(int i, refcount_t *r)
{ int old = atomic_read(&r->refs); if (!old) { ldrm_refcount_warn(r, "addition on 0; use-after-free"); return; } refcount_add_not_zero(i, r); }
static inline void refcount_inc(refcount_t *r) { refcount_add(1, r); }
static inline bool refcount_sub_and_test(int i, refcount_t *r)
{
    int old = atomic_read(&r->refs);
    if (old < 0) return false;            /* saturated: leaked, never freed */
    if (old - i < 0) { ldrm_refcount_warn(r, "underflow; use-after-free"); return false; }
    atomic_set(&r->refs, old - i);
    return old == i;
}
static inline bool refcount_dec_and_test(refcount_t *r) { return refcount_sub_and_test(1, r); }
static inline void refcount_dec(refcount_t *r) { if (refcount_dec_and_test(r)) ldrm_refcount_warn(r, "decrement hit 0; leaking memory"); }
static inline bool refcount_dec_not_one(refcount_t *r)
{ int v = atomic_read(&r->refs); if (v == 1) return false; if (v > 0) atomic_set(&r->refs, v - 1); return true; }

/* ---- spinlock, rwlock, mutex, rwsem: ownership checks (header comment) --- */
typedef struct spinlock { unsigned int held; const char *name; } spinlock_t;
typedef spinlock_t raw_spinlock_t;
typedef struct { unsigned int readers, writer; } rwlock_t;
struct mutex { unsigned int held; const char *name; };
struct rw_semaphore { unsigned int readers, writer; };
void ldrm_lock_acquire(struct spinlock *);
void ldrm_lock_release(struct spinlock *);
bool ldrm_lock_try(struct spinlock *);
struct mutex;
bool ldrm_mutex_trylock(struct mutex *);
void ldrm_mutex_lock(struct mutex *);
void ldrm_mutex_unlock(struct mutex *);
void ldrm_rw_acquire(unsigned int *readers, unsigned int *writer, bool write);
void ldrm_rw_release(unsigned int *readers, unsigned int *writer, bool write);
#define __SPIN_LOCK_UNLOCKED(name) { 0, #name }
#define DEFINE_SPINLOCK(x) spinlock_t x = __SPIN_LOCK_UNLOCKED(x)
#define DEFINE_RAW_SPINLOCK(x) DEFINE_SPINLOCK(x)
#define spin_lock_init(l) do { (l)->held = 0; (l)->name = #l; } while (0)
#define raw_spin_lock_init spin_lock_init
#define spin_lock(l) ldrm_lock_acquire(l)
#define spin_unlock(l) ldrm_lock_release(l)
#define spin_lock_nested(l, s) spin_lock(l)
/* Round 3 (doc 4.7): the _irq/_irqsave forms also exclude the interrupt
 * callback (linuxdrm_irq), as local_irq_save does on the uniprocessor
 * Linux kernel: the platform's irq_save/irq_restore (interrupt masking).
 * spin_lock_irq/spin_unlock_irq nest through a depth count (the first
 * disables, the last restores). */
unsigned long ldrm_irq_save(void);
void ldrm_irq_restore(unsigned long flags);
void ldrm_irq_disable(void);
void ldrm_irq_enable(void);
bool ldrm_irqs_disabled(void);
#define spin_lock_irq(l) do { ldrm_irq_disable(); spin_lock(l); } while (0)
#define spin_unlock_irq(l) do { spin_unlock(l); ldrm_irq_enable(); } while (0)
#define spin_lock_bh(l) spin_lock(l)
#define spin_unlock_bh(l) spin_unlock(l)
#define spin_lock_irqsave(l, f) do { (f) = ldrm_irq_save(); spin_lock(l); } while (0)
#define spin_lock_irqsave_nested(l, f, s) spin_lock_irqsave(l, f)
#define spin_unlock_irqrestore(l, f) do { spin_unlock(l); ldrm_irq_restore(f); } while (0)
#define spin_trylock(l) ldrm_lock_try(l)
#define spin_trylock_irqsave(l, f) ({ (f) = ldrm_irq_save(); bool __t = ldrm_lock_try(l); if (!__t) ldrm_irq_restore(f); __t; })
#define spin_is_locked(l) ((l)->held != 0)
#define assert_spin_locked(l) BUG_ON(!(l)->held)
#define raw_spin_lock spin_lock
#define raw_spin_unlock spin_unlock
#define raw_spin_lock_irqsave spin_lock_irqsave
#define raw_spin_unlock_irqrestore spin_unlock_irqrestore
#define __RW_LOCK_UNLOCKED(name) { 0, 0 }
#define DEFINE_RWLOCK(x) rwlock_t x = __RW_LOCK_UNLOCKED(x)
#define rwlock_init(l) do { (l)->readers = (l)->writer = 0; } while (0)
#define read_lock(l) ldrm_rw_acquire(&(l)->readers, &(l)->writer, false)
#define read_unlock(l) ldrm_rw_release(&(l)->readers, &(l)->writer, false)
#define write_lock(l) ldrm_rw_acquire(&(l)->readers, &(l)->writer, true)
#define write_unlock(l) ldrm_rw_release(&(l)->readers, &(l)->writer, true)
#define read_lock_irqsave(l, f) do { (f) = ldrm_irq_save(); read_lock(l); } while (0)
#define read_unlock_irqrestore(l, f) do { read_unlock(l); ldrm_irq_restore(f); } while (0)
#define write_lock_irqsave(l, f) do { (f) = ldrm_irq_save(); write_lock(l); } while (0)
#define write_unlock_irqrestore(l, f) do { write_unlock(l); ldrm_irq_restore(f); } while (0)
#define read_lock_irq(l) do { ldrm_irq_disable(); read_lock(l); } while (0)
#define read_unlock_irq(l) do { read_unlock(l); ldrm_irq_enable(); } while (0)
#define write_lock_irq(l) do { ldrm_irq_disable(); write_lock(l); } while (0)
#define write_unlock_irq(l) do { write_unlock(l); ldrm_irq_enable(); } while (0)
#define read_lock_bh read_lock
#define read_unlock_bh read_unlock
#define write_lock_bh write_lock
#define write_unlock_bh write_unlock
#define __MUTEX_INITIALIZER(name) { 0, #name }
#define DEFINE_MUTEX(m) struct mutex m = __MUTEX_INITIALIZER(m)
#define mutex_init(m) do { (m)->held = 0; (m)->name = #m; } while (0)
#define __mutex_init(m, n, k) do { (m)->held = 0; (m)->name = (n); } while (0)
#define mutex_lock(m) ldrm_mutex_lock(m)
#define mutex_lock_nested(m, s) mutex_lock(m)
#define mutex_lock_nest_lock(m, n) mutex_lock(m)
#define mutex_lock_interruptible(m) (ldrm_mutex_lock(m), 0)
#define mutex_lock_interruptible_nested(m, s) mutex_lock_interruptible(m)
#define mutex_lock_killable(m) (ldrm_mutex_lock(m), 0)
#define mutex_unlock(m) ldrm_mutex_unlock(m)
#define mutex_trylock(m) ldrm_mutex_trylock(m)
#define mutex_is_locked(m) ((m)->held != 0)
#define mutex_destroy(m) do { WARN_ON((m)->held); } while (0)
#define drmm_mutex_init_ciuki(d, m) (mutex_init(m), 0)
_Static_assert(sizeof(struct mutex) == sizeof(struct spinlock), "mutex is a spinlock record");
#define DECLARE_RWSEM(n) struct rw_semaphore n = { 0, 0 }
#define init_rwsem(s) do { (s)->readers = (s)->writer = 0; } while (0)
#define down_read(s) ldrm_rw_acquire(&(s)->readers, &(s)->writer, false)
#define up_read(s) ldrm_rw_release(&(s)->readers, &(s)->writer, false)
#define down_write(s) ldrm_rw_acquire(&(s)->readers, &(s)->writer, true)
#define up_write(s) ldrm_rw_release(&(s)->readers, &(s)->writer, true)
#define down_read_interruptible(s) (down_read(s), 0)
#define down_write_killable(s) (down_write(s), 0)
#define downgrade_write(s) do { (s)->writer = 0; (s)->readers++; } while (0)
static inline bool atomic_dec_and_mutex_lock(atomic_t *cnt, struct mutex *lock)
{ if (atomic_add_unless(cnt, -1, 1)) return false; mutex_lock(lock); if (!atomic_dec_and_test(cnt)) { mutex_unlock(lock); return false; } return true; }
static inline bool atomic_dec_and_lock(atomic_t *cnt, spinlock_t *lock)
{ if (atomic_add_unless(cnt, -1, 1)) return false; spin_lock(lock); if (!atomic_dec_and_test(cnt)) { spin_unlock(lock); return false; } return true; }
#define _atomic_dec_and_lock atomic_dec_and_lock
static inline bool refcount_dec_and_mutex_lock(refcount_t *r, struct mutex *lock)
{ if (refcount_dec_not_one(r)) return false; mutex_lock(lock); if (!refcount_dec_and_test(r)) { mutex_unlock(lock); return false; } return true; }
static inline bool refcount_dec_and_lock(refcount_t *r, spinlock_t *lock)
{ if (refcount_dec_not_one(r)) return false; spin_lock(lock); if (!refcount_dec_and_test(r)) { spin_unlock(lock); return false; } return true; }
/* local_lock (radix-tree preloads): one CPU, no preemption inside the layer. */
typedef struct { int unused; } local_lock_t;
#define INIT_LOCAL_LOCK(l) { 0 }
#define local_lock(l) ((void)(l))
#define local_unlock(l) ((void)(l))
#define local_lock_irqsave(l, f) ((void)(l), (f) = ldrm_irq_save())
#define local_unlock_irqrestore(l, f) ((void)(l), ldrm_irq_restore(f))
#define local_irq_save(f) ((f) = ldrm_irq_save())
#define local_irq_restore(f) ldrm_irq_restore(f)
#define local_irq_disable() ldrm_irq_disable()
#define local_irq_enable() ldrm_irq_enable()
#define irqs_disabled() ldrm_irqs_disabled()
#define preempt_disable() barrier()
#define preempt_enable() barrier()
#define preempt_enable_no_resched() barrier()
#define preemptible() 0
/* Interrupt context: inside linuxdrm_irq or a polled handler run. */
bool ldrm_in_irq(void);
#define in_interrupt() ldrm_in_irq()
#define in_irq() ldrm_in_irq()
#define in_hardirq() ldrm_in_irq()
#define in_atomic() ldrm_in_irq()
#define in_task() (!ldrm_in_irq())
#define in_softirq() 0
#define in_nmi() 0
#define irq_count() 0

/* ---- ww_mutex (dma_resv): wait-die on the single thread ------------------ */
struct ww_class { atomic_long_t stamp; const char *acquire_name, *mutex_name; unsigned int is_wait_die; };
struct ww_acquire_ctx { const struct ww_class *ww_class; unsigned long stamp; unsigned int acquired; unsigned short wounded, is_wait_die; };
struct ww_mutex { struct mutex base; struct ww_acquire_ctx *ctx; const struct ww_class *ww_class; };
#define __WW_CLASS_INITIALIZER(n, w) { .stamp = ATOMIC_LONG_INIT(0), .acquire_name = #n "_acquire", .mutex_name = #n "_mutex", .is_wait_die = (w) }
#define DEFINE_WD_CLASS(classname) struct ww_class classname = __WW_CLASS_INITIALIZER(classname, 1)
#define DEFINE_WW_CLASS(classname) struct ww_class classname = __WW_CLASS_INITIALIZER(classname, 0)
static inline void ww_mutex_init(struct ww_mutex *lock, struct ww_class *ww_class)
{ lock->base.held = 0; lock->base.name = ww_class->mutex_name; lock->ctx = NULL; lock->ww_class = ww_class; }
static inline void ww_acquire_init(struct ww_acquire_ctx *ctx, struct ww_class *ww_class)
{ ctx->ww_class = ww_class; ctx->stamp = (unsigned long)atomic_long_inc_return(&ww_class->stamp); ctx->acquired = 0; ctx->wounded = 0; ctx->is_wait_die = (unsigned short)ww_class->is_wait_die; }
static inline void ww_acquire_done(struct ww_acquire_ctx *ctx) { (void)ctx; }
static inline void ww_acquire_fini(struct ww_acquire_ctx *ctx) { WARN_ON(ctx->acquired); }
int ldrm_ww_mutex_lock(struct ww_mutex *, struct ww_acquire_ctx *);
void ldrm_ww_mutex_lock_slow(struct ww_mutex *, struct ww_acquire_ctx *);
void ldrm_ww_mutex_unlock(struct ww_mutex *);
bool ldrm_ww_mutex_trylock(struct ww_mutex *, struct ww_acquire_ctx *);
#define ww_mutex_lock(l, c) ldrm_ww_mutex_lock((l), (c))
#define ww_mutex_lock_interruptible(l, c) ldrm_ww_mutex_lock((l), (c))
#define ww_mutex_lock_slow(l, c) ldrm_ww_mutex_lock_slow((l), (c))
#define ww_mutex_lock_slow_interruptible(l, c) (ldrm_ww_mutex_lock_slow((l), (c)), 0)
#define ww_mutex_unlock(l) ldrm_ww_mutex_unlock(l)
#define ww_mutex_trylock(l, c) ldrm_ww_mutex_trylock((l), (c))
#define ww_mutex_is_locked(l) mutex_is_locked(&(l)->base)
#define ww_mutex_destroy(l) mutex_destroy(&(l)->base)

/* ---- seqcount (dma_resv) ------------------------------------------------ */
typedef struct seqcount { unsigned int sequence; } seqcount_t;
typedef seqcount_t seqcount_ww_mutex_t;
typedef seqcount_t seqcount_spinlock_t;
typedef struct { seqcount_t seqcount; spinlock_t lock; } seqlock_t;
#define SEQCNT_ZERO(name) { 0 }
#define seqcount_init(s) ((s)->sequence = 0)
#define seqcount_ww_mutex_init(s, l) seqcount_init(s)
#define seqcount_spinlock_init(s, l) seqcount_init(s)
#define raw_read_seqcount(s) READ_ONCE((s)->sequence)
#define read_seqcount_begin(s) ({ unsigned int __s; while ((__s = READ_ONCE((s)->sequence)) & 1) BUG(); __s; })
#define raw_read_seqcount_begin(s) read_seqcount_begin(s)
#define read_seqcount_retry(s, start) (READ_ONCE((s)->sequence) != (start))
#define write_seqcount_begin(s) do { (s)->sequence++; barrier(); } while (0)
#define write_seqcount_end(s) do { barrier(); (s)->sequence++; } while (0)
#define raw_write_seqcount_begin write_seqcount_begin
#define raw_write_seqcount_end write_seqcount_end
#define seqlock_init(l) do { seqcount_init(&(l)->seqcount); spin_lock_init(&(l)->lock); } while (0)
#define read_seqbegin(l) read_seqcount_begin(&(l)->seqcount)
#define read_seqretry(l, s) read_seqcount_retry(&(l)->seqcount, s)
#define write_seqlock(l) do { spin_lock(&(l)->lock); write_seqcount_begin(&(l)->seqcount); } while (0)
#define write_sequnlock(l) do { write_seqcount_end(&(l)->seqcount); spin_unlock(&(l)->lock); } while (0)

/* ---- RCU: the single-CPU grace period (doc 4.5) ---------------------------
 * Readers never sleep and never yield inside the layer, so the moment no
 * read-side section is open on the one thread is a grace period for every
 * reader. call_rcu runs its callback when the outermost reader leaves (or
 * at once outside any reader); synchronize_rcu inside a reader is a BUG,
 * as in Linux. */
struct callback_head { struct callback_head *next; void (*func)(struct callback_head *head); };
#define rcu_head callback_head
typedef void (*rcu_callback_t)(struct rcu_head *head);
void ldrm_rcu_read_lock(void);
void ldrm_rcu_read_unlock(void);
void ldrm_call_rcu(struct rcu_head *, rcu_callback_t);
void ldrm_synchronize_rcu(void);
void ldrm_kfree_rcu_cb(struct rcu_head *);
#define rcu_read_lock() ldrm_rcu_read_lock()
#define rcu_read_unlock() ldrm_rcu_read_unlock()
#define rcu_read_lock_held() 1
#define rcu_read_lock_any_held() 1
#define rcu_read_lock_bh() rcu_read_lock()
#define rcu_read_unlock_bh() rcu_read_unlock()
#define rcu_read_lock_sched() rcu_read_lock()
#define rcu_read_unlock_sched() rcu_read_unlock()
#define call_rcu(h, f) ldrm_call_rcu((h), (f))
#define synchronize_rcu() ldrm_synchronize_rcu()
#define synchronize_rcu_expedited() ldrm_synchronize_rcu()
#define rcu_barrier() ldrm_synchronize_rcu()
#define rcu_dereference(p) READ_ONCE(p)
#define rcu_dereference_raw(p) READ_ONCE(p)
#define rcu_dereference_check(p, c) READ_ONCE(p)
#define rcu_dereference_protected(p, c) (p)
#define rcu_dereference_bh(p) READ_ONCE(p)
#define rcu_dereference_sched(p) READ_ONCE(p)
#define rcu_access_pointer(p) READ_ONCE(p)
#define rcu_pointer_handoff(p) (p)
#define rcu_assign_pointer(p, v) do { smp_wmb(); WRITE_ONCE((p), (v)); } while (0)
#define RCU_INIT_POINTER(p, v) WRITE_ONCE((p), (v))
#define RCU_INITIALIZER(v) (v)
#define rcu_replace_pointer(rcu_ptr, ptr, c) ({ __typeof__(ptr) __tmp = (rcu_ptr); rcu_assign_pointer((rcu_ptr), (ptr)); __tmp; })
#define unrcu_pointer(p) (p)
#define kfree_rcu(ptr, rhf) ldrm_call_rcu(&(ptr)->rhf, ldrm_kfree_rcu_cb_for(ptr, rhf))
/* kfree_rcu frees the object containing the head: the offset is passed
 * through the callback pointer as Linux's __kvfree_rcu does. */
#define ldrm_kfree_rcu_cb_for(ptr, rhf) ((rcu_callback_t)(uintptr_t)offsetof(__typeof__(*(ptr)), rhf))
#define kvfree_rcu(ptr, rhf) kfree_rcu(ptr, rhf)

/* ---- slab, vmalloc, gfp (platform allocator, header-tracked sizes) ------- */
#include <linux/gfp_types.h>
static inline bool gfpflags_allow_blocking(const gfp_t gfp_flags) { return !!(gfp_flags & __GFP_DIRECT_RECLAIM); }
#define might_alloc(gfp) do { (void)(gfp); } while (0)
#define fs_reclaim_acquire(gfp) do { } while (0)
#define fs_reclaim_release(gfp) do { } while (0)
static inline unsigned int memalloc_nofs_save(void) { return 0; }
static inline void memalloc_nofs_restore(unsigned int f) { (void)f; }
static inline unsigned int memalloc_noreclaim_save(void) { return 0; }
static inline void memalloc_noreclaim_restore(unsigned int f) { (void)f; }
void *ldrm_kmalloc(size_t, gfp_t) __malloc;
void *ldrm_krealloc(const void *, size_t, gfp_t);
void ldrm_kfree(const void *);
size_t ldrm_ksize(const void *);
#define kmalloc(s, f) ldrm_kmalloc((s), (f))
#define kzalloc(s, f) ldrm_kmalloc((s), (f) | __GFP_ZERO)
#define kmalloc_node(s, f, n) kmalloc(s, f)
#define kmalloc_track_caller(s, f) kmalloc(s, f)
#define kmalloc_node_track_caller(s, f, n) kmalloc(s, f)
#define NUMA_NO_NODE (-1)
#define dev_to_node(d) NUMA_NO_NODE
#define kzalloc_node(s, f, n) kzalloc(s, f)
#define kmalloc_array(n, s, f) kmalloc(size_mul((n), (s)), (f))
#define kcalloc(n, s, f) kzalloc(size_mul((n), (s)), (f))
#define krealloc(p, s, f) ldrm_krealloc((p), (s), (f))
#define krealloc_array(p, n, s, f) ldrm_krealloc((p), size_mul((n), (s)), (f))
#define kfree(p) ldrm_kfree(p)
#define kfree_sensitive(p) ldrm_kfree(p)
#define ksize(p) ldrm_ksize(p)
#define kvmalloc(s, f) kmalloc(s, f)
#define kvzalloc(s, f) kzalloc(s, f)
#define kvmalloc_array(n, s, f) kmalloc_array(n, s, f)
#define kvcalloc(n, s, f) kcalloc(n, s, f)
#define kvfree(p) kfree(p)
#define kvfree_sensitive(p, l) kfree(p)
#define kvrealloc(p, o, n, f) krealloc(p, n, f)
/* vmalloc family: page-aligned (port.c ldrm_vmalloc; fx-chromeh6). */
void *ldrm_vmalloc(size_t, gfp_t);
#define vmalloc(s) ldrm_vmalloc((s), GFP_KERNEL)
#define vzalloc(s) ldrm_vmalloc((s), GFP_KERNEL | __GFP_ZERO)
#define vmalloc_array(n, s) vmalloc(size_mul((n), (s)))
#define vcalloc(n, s) vzalloc(size_mul((n), (s)))
#define vfree(p) kfree(p)
#define is_vmalloc_addr(p) false
#define kmemleak_update_trace(p) do { } while (0)
#define kmemleak_not_leak(p) do { } while (0)
#define kmemleak_ignore(p) do { } while (0)
#define kmemleak_alloc(p, s, m, g) do { } while (0)
#define kmemleak_free(p) do { } while (0)
#define ZERO_SIZE_PTR ((void *)16)
#define ZERO_OR_NULL_PTR(x) ((unsigned long)(x) <= (unsigned long)ZERO_SIZE_PTR)
#define SLAB_HWCACHE_ALIGN 0x00002000U
#define SLAB_PANIC 0x00040000U
#define SLAB_RECLAIM_ACCOUNT 0x00020000U
#define SLAB_ACCOUNT 0x04000000U
#define SLAB_TYPESAFE_BY_RCU 0x00080000U
#define SLAB_MEM_SPREAD 0x00100000U
struct kmem_cache;
struct kmem_cache *ldrm_kmem_cache_create(const char *, unsigned int size, unsigned int align, slab_flags_t, void (*ctor)(void *));
void ldrm_kmem_cache_destroy(struct kmem_cache *);
void *ldrm_kmem_cache_alloc(struct kmem_cache *, gfp_t);
void ldrm_kmem_cache_free(struct kmem_cache *, void *);
#define kmem_cache_create(n, s, a, f, c) ldrm_kmem_cache_create((n), (s), (a), (f), (c))
#define kmem_cache_create_usercopy(n, s, a, f, uo, us, c) ldrm_kmem_cache_create((n), (s), (a), (f), (c))
#define KMEM_CACHE(__struct, __flags) ldrm_kmem_cache_create(#__struct, sizeof(struct __struct), __alignof__(struct __struct), (__flags), NULL)
#define kmem_cache_destroy(c) ldrm_kmem_cache_destroy(c)
#define kmem_cache_alloc(c, f) ldrm_kmem_cache_alloc((c), (f))
#define kmem_cache_zalloc(c, f) ldrm_kmem_cache_alloc((c), (f) | __GFP_ZERO)
#define kmem_cache_alloc_lru(c, l, f) ldrm_kmem_cache_alloc((c), (f))
#define kmem_cache_free(c, p) ldrm_kmem_cache_free((c), (p))
#define kmem_cache_shrink(c) 0

/* ---- bitops, bitmap (lib/find_bit.c and lib/bitmap.c semantics) ---------- */
/* arch/x86/include/asm/bitops.h: __ffs/__fls are bsf/bsr, "undefined if no
 * bit exists"; the instruction leaves a value without trapping, and callers
 * may compute it for 0 and not use it (ttm_pool_alloc's loop step computes
 * __fls(0) after the last allocation). Here that value is 0, never a
 * compiler builtin's undefined behaviour. */
static inline unsigned long __ffs(unsigned long w) { return w ? (unsigned long)__builtin_ctzl(w) : 0; }
static inline unsigned long __fls(unsigned long w) { return w ? BITS_PER_LONG - 1 - (unsigned long)__builtin_clzl(w) : 0; }
static inline int ffs(int x) { return __builtin_ffs(x); }
static inline int fls(unsigned int x) { return x ? 32 - __builtin_clz(x) : 0; }
static inline int fls64(u64 x) { return x ? 64 - __builtin_clzll(x) : 0; }
static inline int fls_long(unsigned long x) { return x ? BITS_PER_LONG - __builtin_clzl(x) : 0; }
static inline unsigned long ffz(unsigned long w) { return __ffs(~w); }
/* fx-nv30 round 4 (amendment 13): total like __ffs above; nvkm's
 * engine/device/user.c:329 evaluates __ffs64(0) and discards it. */
static inline unsigned int __ffs64(u64 w) { return w ? (unsigned int)__builtin_ctzll(w) : 0; }
static inline unsigned int hweight32(unsigned int w) { return (unsigned int)__builtin_popcount(w); }
static inline unsigned int hweight64(u64 w) { return (unsigned int)__builtin_popcountll(w); }
static inline unsigned long hweight_long(unsigned long w) { return (unsigned long)__builtin_popcountl(w); }
#define hweight8(w) hweight32((u8)(w))
#define hweight16(w) hweight32((u16)(w))
static inline unsigned long ilog2_ciuki(unsigned long v) { return __fls(v); }
#define ilog2(n) ((n) ? (int)(sizeof(n) <= 4 ? (31 - __builtin_clz((unsigned int)(n))) : (63 - __builtin_clzll((u64)(n)))) : -1)
#define order_base_2(n) ((n) > 1 ? ilog2((n) - 1) + 1 : 0)
static inline unsigned long roundup_pow_of_two(unsigned long n) { return n <= 1 ? 1 : 1UL << fls_long(n - 1); }
static inline unsigned long rounddown_pow_of_two(unsigned long n) { return 1UL << (fls_long(n) - 1); }
static inline void __set_bit(unsigned long nr, volatile unsigned long *addr) { addr[BIT_WORD(nr)] |= BIT_MASK(nr); }
static inline void __clear_bit(unsigned long nr, volatile unsigned long *addr) { addr[BIT_WORD(nr)] &= ~BIT_MASK(nr); }
static inline void __change_bit(unsigned long nr, volatile unsigned long *addr) { addr[BIT_WORD(nr)] ^= BIT_MASK(nr); }
static inline bool test_bit(unsigned long nr, const volatile unsigned long *addr) { return 1UL & (addr[BIT_WORD(nr)] >> (nr & (BITS_PER_LONG - 1))); }
#define set_bit(nr, addr) __set_bit(nr, addr)
#define clear_bit(nr, addr) __clear_bit(nr, addr)
#define change_bit(nr, addr) __change_bit(nr, addr)
#define clear_bit_unlock(nr, addr) __clear_bit(nr, addr)
static inline bool __test_and_set_bit(unsigned long nr, volatile unsigned long *addr)
{ bool old = test_bit(nr, addr); __set_bit(nr, addr); return old; }
static inline bool __test_and_clear_bit(unsigned long nr, volatile unsigned long *addr)
{ bool old = test_bit(nr, addr); __clear_bit(nr, addr); return old; }
#define test_and_set_bit(nr, addr) __test_and_set_bit(nr, addr)
#define test_and_clear_bit(nr, addr) __test_and_clear_bit(nr, addr)
#define test_and_set_bit_lock(nr, addr) __test_and_set_bit(nr, addr)
unsigned long ldrm_find_next_bit(const unsigned long *addr, unsigned long size, unsigned long offset, bool invert);
#define find_next_bit(a, s, o) ldrm_find_next_bit((a), (s), (o), false)
#define find_next_zero_bit(a, s, o) ldrm_find_next_bit((a), (s), (o), true)
#define find_first_bit(a, s) ldrm_find_next_bit((a), (s), 0, false)
#define find_first_zero_bit(a, s) ldrm_find_next_bit((a), (s), 0, true)
unsigned long ldrm_find_last_bit(const unsigned long *addr, unsigned long size);
#define find_last_bit(a, s) ldrm_find_last_bit((a), (s))
#define for_each_set_bit(bit, addr, size) \
    for ((bit) = find_first_bit((addr), (size)); (bit) < (size); (bit) = find_next_bit((addr), (size), (bit) + 1))
#define for_each_clear_bit(bit, addr, size) \
    for ((bit) = find_first_zero_bit((addr), (size)); (bit) < (size); (bit) = find_next_zero_bit((addr), (size), (bit) + 1))
#define BITMAP_FIRST_WORD_MASK(start) (~0UL << ((start) & (BITS_PER_LONG - 1)))
#define BITMAP_LAST_WORD_MASK(nbits) (~0UL >> (-(nbits) & (BITS_PER_LONG - 1)))
#define small_const_nbits(nbits) (__builtin_constant_p(nbits) && (nbits) <= BITS_PER_LONG && (nbits) > 0)
void ldrm_bitmap_set(unsigned long *map, unsigned int start, unsigned int len);
void ldrm_bitmap_clear(unsigned long *map, unsigned int start, unsigned int len);
#define bitmap_set(m, s, l) ldrm_bitmap_set((m), (s), (l))
#define bitmap_clear(m, s, l) ldrm_bitmap_clear((m), (s), (l))
#define __bitmap_set(m, s, l) ldrm_bitmap_set((m), (s), (l))
#define __bitmap_clear(m, s, l) ldrm_bitmap_clear((m), (s), (l))
static inline void bitmap_zero(unsigned long *dst, unsigned int nbits) { memset(dst, 0, BITS_TO_LONGS(nbits) * sizeof(long)); }
static inline void bitmap_fill(unsigned long *dst, unsigned int nbits)
{ unsigned int n = BITS_TO_LONGS(nbits); memset(dst, 0xff, n * sizeof(long)); if (nbits % BITS_PER_LONG) dst[n - 1] = BITMAP_LAST_WORD_MASK(nbits); }
static inline void bitmap_copy(unsigned long *dst, const unsigned long *src, unsigned int nbits) { memcpy(dst, src, BITS_TO_LONGS(nbits) * sizeof(long)); }
static inline bool bitmap_empty(const unsigned long *src, unsigned int nbits) { return find_first_bit(src, nbits) >= nbits; }
static inline bool bitmap_full(const unsigned long *src, unsigned int nbits) { return find_first_zero_bit(src, nbits) >= nbits; }
static inline unsigned int bitmap_weight(const unsigned long *src, unsigned int nbits)
{ unsigned int w = 0, k; for (k = 0; k < nbits / BITS_PER_LONG; k++) w += (unsigned int)hweight_long(src[k]);
  if (nbits % BITS_PER_LONG) w += (unsigned int)hweight_long(src[k] & BITMAP_LAST_WORD_MASK(nbits)); return w; }
/* Declared as Linux declares them; defined by lib/math/int_sqrt.c and
 * lib/bitmap.c where a build links them (the host tests). */
unsigned long int_sqrt(unsigned long);
int bitmap_print_to_pagebuf(bool list, char *buf, const unsigned long *maskp, int nmaskbits);
unsigned long *ldrm_bitmap_alloc(unsigned int nbits, gfp_t);
#define bitmap_alloc(n, f) ldrm_bitmap_alloc((n), (f))
#define bitmap_zalloc(n, f) ldrm_bitmap_alloc((n), (f) | __GFP_ZERO)
#define bitmap_free(p) kfree(p)
static inline bool bitmap_equal(const unsigned long *a, const unsigned long *b, unsigned int nbits)
{ for (unsigned int k = 0; k < nbits / BITS_PER_LONG; k++) if (a[k] != b[k]) return false;
  return !(nbits % BITS_PER_LONG) || !((a[nbits / BITS_PER_LONG] ^ b[nbits / BITS_PER_LONG]) & BITMAP_LAST_WORD_MASK(nbits)); }

/* ---- time: jiffies (HZ 1000), ktime from the platform clock -------------- */
typedef s64 ktime_t;
unsigned long ldrm_jiffies(void);
u64 ldrm_now_ns(void);
#define jiffies ldrm_jiffies()
#define jiffies_64 ((u64)ldrm_jiffies())
#define get_jiffies_64() ((u64)ldrm_jiffies())
#define INITIAL_JIFFIES 0UL
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_before_eq(a, b) time_after_eq(b, a)
#define time_in_range(a, b, c) (time_after_eq(a, b) && time_before_eq(a, c))
#define time_is_after_jiffies(a) time_before(jiffies, a)
#define time_is_before_jiffies(a) time_after(jiffies, a)
static inline unsigned long msecs_to_jiffies(unsigned int m) { return m > (unsigned int)MAX_JIFFY_OFFSET ? MAX_JIFFY_OFFSET : m; }
static inline unsigned long usecs_to_jiffies(unsigned int u) { return (u + 999) / 1000; }
static inline unsigned long nsecs_to_jiffies(u64 n) { return (unsigned long)((n + NSEC_PER_MSEC - 1) / NSEC_PER_MSEC); }
static inline u64 nsecs_to_jiffies64(u64 n) { return (n + NSEC_PER_MSEC - 1) / NSEC_PER_MSEC; }
static inline unsigned int jiffies_to_msecs(unsigned long j) { return (unsigned int)j; }
static inline unsigned int jiffies_to_usecs(unsigned long j) { return (unsigned int)(j * 1000); }
static inline u64 jiffies_to_nsecs(unsigned long j) { return (u64)j * NSEC_PER_MSEC; }
#define ktime_get() ((ktime_t)ldrm_now_ns())
#define ktime_get_raw() ktime_get()
#define ktime_get_mono_fast_ns() ldrm_now_ns()
#define ktime_get_ns() ldrm_now_ns()
#define ktime_get_raw_ns() ldrm_now_ns()
#define ktime_get_real() ktime_get()
#define ktime_get_real_ns() ldrm_now_ns()
#define ktime_get_boottime() ktime_get()
#define ktime_get_seconds() ((time64_t)(ldrm_now_ns() / NSEC_PER_SEC))
#define ktime_get_real_seconds() ktime_get_seconds()
#define ktime_set(s, n) ((ktime_t)(s) * NSEC_PER_SEC + (n))
#define ktime_add(a, b) ((a) + (b))
#define ktime_sub(a, b) ((a) - (b))
#define ktime_add_ns(k, n) ((k) + (ktime_t)(n))
#define ktime_sub_ns(k, n) ((k) - (ktime_t)(n))
#define ktime_add_us(k, u) ((k) + (ktime_t)(u) * NSEC_PER_USEC)
#define ktime_add_ms(k, m) ((k) + (ktime_t)(m) * NSEC_PER_MSEC)
#define ktime_compare(a, b) ((a) < (b) ? -1 : (a) > (b) ? 1 : 0)
#define ktime_after(a, b) ((a) > (b))
#define ktime_before(a, b) ((a) < (b))
#define ktime_to_ns(k) ((s64)(k))
#define ktime_to_us(k) ((s64)(k) / NSEC_PER_USEC)
#define ktime_to_ms(k) ((s64)(k) / NSEC_PER_MSEC)
#define ns_to_ktime(n) ((ktime_t)(n))
#define us_to_ktime(u) ((ktime_t)(u) * NSEC_PER_USEC)
#define ms_to_ktime(m) ((ktime_t)(m) * NSEC_PER_MSEC)
#define ktime_us_delta(a, b) ktime_to_us(ktime_sub(a, b))
#define ktime_ms_delta(a, b) ktime_to_ms(ktime_sub(a, b))
struct timespec64 { time64_t tv_sec; long tv_nsec; };
static inline struct timespec64 ns_to_timespec64(s64 nsec)
{ struct timespec64 ts = { nsec / NSEC_PER_SEC, (long)(nsec % NSEC_PER_SEC) }; return ts; }
#define ktime_to_timespec64(k) ns_to_timespec64(k)
static inline s64 timespec64_to_ns(const struct timespec64 *ts) { return ts->tv_sec * NSEC_PER_SEC + ts->tv_nsec; }
#define timespec64_to_ktime(ts) ((ktime_t)timespec64_to_ns(&(ts)))
void ldrm_udelay(unsigned long us);
#define udelay(us) ldrm_udelay(us)
#define ndelay(ns) ldrm_udelay(((ns) + 999) / 1000)
#define mdelay(ms) ldrm_udelay((unsigned long)(ms) * 1000)
#define msleep(ms) ldrm_udelay((unsigned long)(ms) * 1000)
#define msleep_interruptible(ms) (ldrm_udelay((unsigned long)(ms) * 1000), 0)
#define usleep_range(lo, hi) ldrm_udelay(lo)
#define fsleep(us) ldrm_udelay(us)
#define ssleep(s) ldrm_udelay((unsigned long)(s) * 1000000)

/* ---- current task, scheduling, waits (bounded; header comment) ----------- */
#define LINUXDRM_UNBOUNDED_WAIT_MS 10000UL
#define TASK_RUNNING 0x0000
#define TASK_INTERRUPTIBLE 0x0001
#define TASK_UNINTERRUPTIBLE 0x0002
#define TASK_KILLABLE (TASK_WAKEKILL | TASK_UNINTERRUPTIBLE)
#define TASK_WAKEKILL 0x0100
#define TASK_NORMAL (TASK_INTERRUPTIBLE | TASK_UNINTERRUPTIBLE)
#define TASK_IDLE 0x0402
/* fx-i915 round 11 (listed for fx-gpuplat): next_ciuki links the live pid
 * objects, one per pid number while referenced (port.c ldrm_set_pid). */
struct pid { refcount_t count; int nr; struct pid *next_ciuki; };
struct cred;
struct mm_struct;
struct task_struct { int state; int pid, tgid; char comm[TASK_COMM_LEN]; struct pid *thread_pid; struct mm_struct *mm;
                     unsigned int flags; };   /* fx-i915 round 8: flags (PF_EXITING) appended */
#define PF_EXITING 0x00000004
struct task_struct *ldrm_current(void);
#define current ldrm_current()
#define get_current() ldrm_current()
#define task_pid_nr(t) ((t)->pid)
#define task_tgid_nr(t) ((t)->tgid)
#define task_pid_vnr(t) ((t)->pid)
#define task_tgid_vnr(t) ((t)->tgid)
#define task_pid(t) ((t)->thread_pid)
#define task_tgid(t) ((t)->thread_pid)
#define pid_nr(p) ((p) ? (p)->nr : 0)
#define pid_vnr(p) pid_nr(p)
struct pid *ldrm_get_pid(struct pid *);
void ldrm_put_pid(struct pid *);
#define get_pid(p) ldrm_get_pid(p)
#define put_pid(p) ldrm_put_pid(p)
#define get_task_pid(t, type) ldrm_get_pid((t)->thread_pid)
#define pid_task(p, type) ldrm_current()
#define get_pid_task(p, type) ldrm_current()
#define put_task_struct(t) do { (void)(t); } while (0)
#define get_task_struct(t) (t)
#define signal_pending(t) 0
#define fatal_signal_pending(t) 0
#define signal_pending_state(state, t) 0
#define __set_current_state(s) (current->state = (s))
#define set_current_state(s) (current->state = (s))
#define get_current_state() (current->state)
long ldrm_schedule_timeout(long timeout);
bool ldrm_wake_up_process(struct task_struct *, unsigned int state);
#define schedule_timeout(t) ldrm_schedule_timeout(t)
#define schedule_timeout_interruptible(t) (set_current_state(TASK_INTERRUPTIBLE), ldrm_schedule_timeout(t))
#define schedule_timeout_uninterruptible(t) (set_current_state(TASK_UNINTERRUPTIBLE), ldrm_schedule_timeout(t))
#define schedule_timeout_killable(t) (set_current_state(TASK_KILLABLE), ldrm_schedule_timeout(t))
#define schedule() ((void)ldrm_schedule_timeout(MAX_SCHEDULE_TIMEOUT))
#define io_schedule() schedule()
#define yield() ldrm_wait_step()
#define wake_up_process(t) ldrm_wake_up_process((t), TASK_NORMAL)
#define wake_up_state(t, s) ldrm_wake_up_process((t), (s))
void ldrm_wait_step(void);
/* A failed untimed wait: quarantine and unwind (header comment). */
void ldrm_hang(const char *file, int line) __attribute__((noreturn));
struct wait_queue_entry;
typedef int (*wait_queue_func_t)(struct wait_queue_entry *, unsigned mode, int flags, void *key);
struct list_head { struct list_head *next, *prev; };
struct hlist_head { struct hlist_node *first; };
struct hlist_node { struct hlist_node *next, **pprev; };
struct wait_queue_entry { unsigned int flags; void *private; wait_queue_func_t func; struct list_head entry; };
struct wait_queue_head { spinlock_t lock; struct list_head head; };
typedef struct wait_queue_head wait_queue_head_t;
typedef struct wait_queue_entry wait_queue_entry_t;
#define __WAIT_QUEUE_HEAD_INITIALIZER(name) { .lock = __SPIN_LOCK_UNLOCKED(name.lock), .head = { &(name).head, &(name).head } }
#define DECLARE_WAIT_QUEUE_HEAD(name) struct wait_queue_head name = __WAIT_QUEUE_HEAD_INITIALIZER(name)
#define init_waitqueue_head(wq) do { spin_lock_init(&(wq)->lock); (wq)->head.next = (wq)->head.prev = &(wq)->head; } while (0)
void ldrm_wake_up(struct wait_queue_head *, unsigned int mode, int nr, void *key);
#define wake_up(wq) ldrm_wake_up((wq), TASK_NORMAL, 1, NULL)
#define wake_up_all(wq) ldrm_wake_up((wq), TASK_NORMAL, 0, NULL)
#define wake_up_interruptible(wq) ldrm_wake_up((wq), TASK_INTERRUPTIBLE, 1, NULL)
#define wake_up_interruptible_all(wq) ldrm_wake_up((wq), TASK_INTERRUPTIBLE, 0, NULL)
#define wake_up_interruptible_poll(wq, m) ldrm_wake_up((wq), TASK_INTERRUPTIBLE, 1, (void *)(uintptr_t)(m))
#define wake_up_locked(wq) wake_up(wq)
#define wake_up_all_locked(wq) wake_up_all(wq)
#define waitqueue_active(wq) ((wq)->head.next != &(wq)->head)
#define wq_has_sleeper(wq) waitqueue_active(wq)
/* wait_event*: the condition is re-evaluated at every wait step; untimed
 * waits are bounded by LINUXDRM_UNBOUNDED_WAIT_MS and then hang (unwind). */
#define ldrm_wait_cond(condition, timeout, untimed) ({                                  \
        u64 __deadline = ldrm_now_ns() + (u64)(timeout) * NSEC_PER_MSEC;                \
        long __left = 1;                                                                \
        while (!(condition)) {                                                          \
            if (ldrm_now_ns() >= __deadline) {                                          \
                if (untimed) ldrm_hang(__FILE__, __LINE__);                             \
                __left = 0; break;                                                      \
            }                                                                           \
            ldrm_wait_step();                                                           \
        }                                                                               \
        if (__left) { u64 __now = ldrm_now_ns();                                        \
            __left = __now >= __deadline ? 1 : (long)max_t(u64, 1, nsecs_to_jiffies(__deadline - __now)); } \
        __left; })
#define wait_event(wq, condition) ((void)ldrm_wait_cond(condition, LINUXDRM_UNBOUNDED_WAIT_MS, true))
#define wait_event_interruptible(wq, condition) ((void)ldrm_wait_cond(condition, LINUXDRM_UNBOUNDED_WAIT_MS, true), 0)
#define wait_event_killable(wq, condition) wait_event_interruptible(wq, condition)
#define wait_event_timeout(wq, condition, timeout) \
    ((long)(timeout) >= (long)MAX_SCHEDULE_TIMEOUT ? ldrm_wait_cond(condition, LINUXDRM_UNBOUNDED_WAIT_MS, true) : \
     ldrm_wait_cond(condition, jiffies_to_msecs((unsigned long)(timeout)), false))
/* fx-gpunv A9: Linux ends an interruptible wait with -ERESTARTSYS when a
 * signal is pending (prepare_to_wait_event after the first check), and
 * drm_wait_vblank_ioctl then returns -EINTR with the request rewritten to
 * the absolute target for the restart (libdrm drmWaitVBlank loops on
 * EINTR). CiukiOS has no signals; ldrm_wait_restart answers 1 only for a
 * vblank queue of the device inside linuxdrm_wait_vblank's restart frame,
 * whose caller sleeps outside the service reservation and restarts: one
 * wait step (the polled interrupt), one check, then -ERESTARTSYS. 2 is that
 * caller's 3 s bound: the check, then a timed-out wait (0, upstream's
 * -EBUSY with the reply). 0 everywhere else: the ordinary bounded wait. */
int ldrm_wait_restart(const struct wait_queue_head *);
#define wait_event_interruptible_timeout(wq, condition, timeout) ({                          \
        int __restart = ldrm_wait_restart(&(wq));                                            \
        long __waited;                                                                       \
        if (!__restart) __waited = wait_event_timeout(wq, condition, timeout);              \
        else if (condition) __waited = 1;                                                    \
        else {                                                                               \
            ldrm_wait_step();                                                                \
            __waited = (condition) ? 1 : __restart > 1 ? 0 : -ERESTARTSYS;                   \
        }                                                                                    \
        __waited; })
#define wait_event_lock_irq(wq, condition, lock) do { spin_unlock_irq(&(lock)); wait_event(wq, condition); spin_lock_irq(&(lock)); } while (0)
#define wait_event_interruptible_locked(wq, condition) ({ wait_event(wq, condition); 0; })
/* wait_bit.h: wait_var_event polls its condition like wait_event. */
#define wake_up_var(var) do { (void)(var); } while (0)
#define wait_var_event(var, condition) wait_event(*(var), condition)
#define wait_var_event_timeout(var, condition, timeout) wait_event_timeout(*(var), condition, timeout)
#define wait_var_event_interruptible(var, condition) wait_event_interruptible(*(var), condition)
struct completion { unsigned int done; struct wait_queue_head wait; };
#define COMPLETION_INITIALIZER(work) { 0, __WAIT_QUEUE_HEAD_INITIALIZER((work).wait) }
#define DECLARE_COMPLETION(work) struct completion work = COMPLETION_INITIALIZER(work)
#define DECLARE_COMPLETION_ONSTACK(work) DECLARE_COMPLETION(work)
#define init_completion(x) do { (x)->done = 0; init_waitqueue_head(&(x)->wait); } while (0)
#define reinit_completion(x) ((x)->done = 0)
#define complete(x) do { if ((x)->done != UINT_MAX) (x)->done++; } while (0)
#define complete_all(x) ((x)->done = UINT_MAX)
#define completion_done(x) ((x)->done != 0)
#define try_wait_for_completion(x) ({ bool __r = (x)->done != 0; if (__r && (x)->done != UINT_MAX) (x)->done--; __r; })
#define wait_for_completion(x) do { ldrm_wait_cond((x)->done, LINUXDRM_UNBOUNDED_WAIT_MS, true); if ((x)->done != UINT_MAX) (x)->done--; } while (0)
#define wait_for_completion_interruptible(x) ({ wait_for_completion(x); 0; })
#define wait_for_completion_killable(x) wait_for_completion_interruptible(x)
#define wait_for_completion_timeout(x, t) ({ unsigned long __r = (unsigned long)ldrm_wait_cond((x)->done, jiffies_to_msecs(t), false); \
        if (__r && (x)->done != UINT_MAX) (x)->done--; __r; })
#define wait_for_completion_interruptible_timeout(x, t) ((long)wait_for_completion_timeout(x, t))

/* ---- timers, work queues: run at wait steps and at the operation's end ---- */
struct timer_list { struct list_head entry; unsigned long expires; void (*function)(struct timer_list *); u32 flags; int pending, shutdown; };
#define from_timer(var, callback_timer, timer_fieldname) container_of(callback_timer, __typeof__(*var), timer_fieldname)
void ldrm_timer_setup(struct timer_list *, void (*)(struct timer_list *), unsigned int);
int ldrm_mod_timer(struct timer_list *, unsigned long expires);
int ldrm_del_timer(struct timer_list *);
int ldrm_del_timer_sync(struct timer_list *);
int ldrm_timer_shutdown_sync(struct timer_list *);
#define timer_setup(t, f, fl) ldrm_timer_setup((t), (f), (fl))
#define timer_setup_on_stack(t, f, fl) ldrm_timer_setup((t), (f), (fl))
#define destroy_timer_on_stack(t) do { (void)(t); } while (0)
#define mod_timer(t, e) ldrm_mod_timer((t), (e))
#define add_timer(t) ((void)ldrm_mod_timer((t), (t)->expires))
#define del_timer(t) ldrm_del_timer(t)
#define del_timer_sync(t) ldrm_del_timer_sync(t)
#define timer_delete(t) ldrm_del_timer(t)
#define timer_delete_sync(t) ldrm_del_timer_sync(t)
#define timer_shutdown_sync(t) ldrm_timer_shutdown_sync(t)
#define timer_pending(t) ((t)->pending)
struct work_struct;
typedef void (*work_func_t)(struct work_struct *work);
/* fx-i915 round 11 (listed for fx-gpuplat): wq_ciuki is the queue the item
 * was queued on (flush_workqueue flushes that queue's items only).
 * after_locks_ciuki (ldrm_work_after_locks): the item takes sleeping locks a
 * waiter may hold while it waits (a hotplug or output-poll work that takes
 * the mode-setting and fbdev mutexes after probing): at a wait step of a
 * thread that holds a mutex it stays queued, and runs at the next wait step
 * without one or at the operation's end, where Linux's worker thread would
 * have got the lock. Items a waiter waits for under its mutex (amendment
 * 13) are not marked and run as before. */
struct work_struct { struct list_head entry; work_func_t func; int pending; struct workqueue_struct *wq_ciuki;
                     int after_locks_ciuki; unsigned long sequence_ciuki; };
static inline void ldrm_work_after_locks(struct work_struct *w) { w->after_locks_ciuki = 1; }
struct delayed_work { struct work_struct work; struct timer_list timer; struct workqueue_struct *wq; };
struct workqueue_struct { const char *name; };
struct rcu_work { struct work_struct work; struct rcu_head rcu; struct workqueue_struct *wq; };
extern struct workqueue_struct *system_wq, *system_unbound_wq, *system_long_wq, *system_highpri_wq;
void ldrm_init_work(struct work_struct *, work_func_t);
void ldrm_init_delayed_work(struct delayed_work *, work_func_t);
bool ldrm_queue_work(struct workqueue_struct *, struct work_struct *);
bool ldrm_queue_delayed_work(struct workqueue_struct *, struct delayed_work *, unsigned long delay);
bool ldrm_cancel_work(struct work_struct *);
bool ldrm_cancel_work_sync(struct work_struct *);
bool ldrm_cancel_delayed_work_sync(struct delayed_work *);
bool ldrm_cancel_delayed_work(struct delayed_work *);
bool ldrm_flush_work(struct work_struct *);
void ldrm_flush_workqueue(struct workqueue_struct *);
struct workqueue_struct *ldrm_alloc_workqueue(const char *);
void ldrm_destroy_workqueue(struct workqueue_struct *);
#define INIT_WORK(w, f) ldrm_init_work((w), (f))
#define INIT_WORK_ONSTACK(w, f) ldrm_init_work((w), (f))
#define INIT_DELAYED_WORK(w, f) ldrm_init_delayed_work((w), (f))
#define INIT_DELAYED_WORK_ONSTACK(w, f) ldrm_init_delayed_work((w), (f))
#define DECLARE_WORK(n, f) struct work_struct n = { .entry = { &(n).entry, &(n).entry }, .func = (f) }
#define destroy_work_on_stack(w) do { (void)(w); } while (0)
#define destroy_delayed_work_on_stack(w) do { (void)(w); } while (0)
#define queue_work(wq, w) ldrm_queue_work((wq), (w))
#define queue_delayed_work(wq, w, d) ldrm_queue_delayed_work((wq), (w), (d))
#define mod_delayed_work(wq, w, d) (ldrm_cancel_delayed_work(w), ldrm_queue_delayed_work((wq), (w), (d)))
#define schedule_work(w) ldrm_queue_work(system_wq, (w))
#define schedule_delayed_work(w, d) ldrm_queue_delayed_work(system_wq, (w), (d))
#define cancel_work(w) ldrm_cancel_work(w)
#define cancel_work_sync(w) ldrm_cancel_work_sync(w)
#define cancel_delayed_work(w) ldrm_cancel_delayed_work(w)
#define cancel_delayed_work_sync(w) ldrm_cancel_delayed_work_sync(w)
#define flush_work(w) ldrm_flush_work(w)
#define flush_delayed_work(w) ldrm_flush_work(&(w)->work)
#define flush_workqueue(wq) ldrm_flush_workqueue(wq)
#define flush_scheduled_work() ldrm_flush_workqueue(system_wq)
#define drain_workqueue(wq) ldrm_flush_workqueue(wq)
#define alloc_workqueue(fmt, flags, max, ...) ldrm_alloc_workqueue(fmt)
#define alloc_ordered_workqueue(fmt, flags, ...) ldrm_alloc_workqueue(fmt)
#define create_singlethread_workqueue(n) ldrm_alloc_workqueue(n)
#define destroy_workqueue(wq) ldrm_destroy_workqueue(wq)
#define work_pending(w) ((w)->pending)
#define delayed_work_pending(w) ((w)->work.pending)
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
#define WQ_UNBOUND 0x2
#define WQ_FREEZABLE 0x4
#define WQ_MEM_RECLAIM 0x8
#define WQ_HIGHPRI 0x10
/* fx-i915 round 4 (appended member): Linux's struct irq_work begins with
 * the __call_single_node of include/linux/smp_types.h, whose llist link
 * i915_request.c reuses to chain its execute callbacks before it queues
 * them (__notify_execute_cb, __await_execution: work.node.llist). The
 * layer's own queue keeps using `entry`; `node` is the module's. */
#include <linux/llist.h>
struct __call_single_node { struct llist_node llist; unsigned int u_flags; u16 src, dst; };
struct irq_work { struct list_head entry; void (*func)(struct irq_work *); int pending; struct __call_single_node node; };
#define IRQ_WORK_INIT(f) { .func = (f) }
void ldrm_init_irq_work(struct irq_work *, void (*)(struct irq_work *));
bool ldrm_irq_work_queue(struct irq_work *);
void ldrm_irq_work_sync(struct irq_work *);
#define init_irq_work(w, f) ldrm_init_irq_work((w), (f))
#define irq_work_queue(w) ldrm_irq_work_queue(w)
#define irq_work_sync(w) ldrm_irq_work_sync(w)
typedef enum irqreturn { IRQ_NONE = 0, IRQ_HANDLED = 1, IRQ_WAKE_THREAD = 2 } irqreturn_t;
#define IRQ_RETVAL(x) ((x) ? IRQ_HANDLED : IRQ_NONE)

/* ---- per-CPU data, CPU hotplug (one CPU) --------------------------------- */
#define DEFINE_PER_CPU(type, name) __typeof__(type) name
#define EXPORT_PER_CPU_SYMBOL(x)
#define EXPORT_PER_CPU_SYMBOL_GPL(x)
#define DECLARE_PER_CPU(type, name) extern __typeof__(type) name
#define this_cpu_ptr(p) (p)
#define raw_cpu_ptr(p) (p)
#define per_cpu_ptr(p, cpu) (p)
#define per_cpu(var, cpu) (var)
#define get_cpu_ptr(p) (p)
#define put_cpu_ptr(p) do { (void)(p); } while (0)
#define this_cpu_read(v) (v)
#define this_cpu_write(v, x) ((v) = (x))
#define this_cpu_inc(v) ((v)++)
#define this_cpu_dec(v) ((v)--)
#define this_cpu_add(v, x) ((v) += (x))
#define __this_cpu_read(v) (v)
#define __this_cpu_write(v, x) ((v) = (x))
#define __this_cpu_inc(v) ((v)++)
#define __this_cpu_dec(v) ((v)--)
#define get_cpu() 0
#define put_cpu() do { } while (0)
enum cpuhp_state { CPUHP_RADIX_DEAD = 1, CPUHP_ONLINE_DYN = 2 };
#define cpuhp_setup_state_nocalls(state, name, startup, teardown) 0
#define cpuhp_remove_state_nocalls(state) do { } while (0)

/* ---- user memory (doc 4.2: the call's argument window, then the caller) -- */
unsigned long ldrm_copy_from_user(void *to, const void __user *from, unsigned long n);
unsigned long ldrm_copy_to_user(void __user *to, const void *from, unsigned long n);
unsigned long ldrm_clear_user(void __user *to, unsigned long n);
long ldrm_strncpy_from_user(char *dst, const char __user *src, long count);
#define copy_from_user(to, from, n) ldrm_copy_from_user((to), (from), (n))
#define copy_to_user(to, from, n) ldrm_copy_to_user((to), (from), (n))
#define __copy_from_user(to, from, n) ldrm_copy_from_user((to), (from), (n))
#define __copy_to_user(to, from, n) ldrm_copy_to_user((to), (from), (n))
#define copy_from_user_inatomic(to, from, n) ldrm_copy_from_user((to), (from), (n))
#define __copy_from_user_inatomic(to, from, n) ldrm_copy_from_user((to), (from), (n))
#define clear_user(to, n) ldrm_clear_user((to), (n))
#define strncpy_from_user(d, s, c) ldrm_strncpy_from_user((d), (s), (c))
#define access_ok(addr, size) true
#define user_access_begin(p, s) true
#define user_access_end() do { } while (0)
#define get_user(x, ptr) ({ __typeof__(*(ptr)) __gu_v; int __gu_e = ldrm_copy_from_user(&__gu_v, (ptr), sizeof(__gu_v)) ? -EFAULT : 0; \
        (x) = __gu_e ? (__typeof__(*(ptr)))0 : __gu_v; __gu_e; })
#define put_user(x, ptr) ({ __typeof__(*(ptr)) __pu_v = (x); ldrm_copy_to_user((ptr), &__pu_v, sizeof(__pu_v)) ? -EFAULT : 0; })
#define __get_user(x, ptr) get_user(x, ptr)
#define __put_user(x, ptr) put_user(x, ptr)
#define unsafe_put_user(x, ptr, label) do { if (put_user(x, ptr)) goto label; } while (0)
#define unsafe_get_user(x, ptr, label) do { if (get_user(x, ptr)) goto label; } while (0)
static inline void *memdup_user(const void __user *src, size_t len)
{ void *p = ldrm_kmalloc(len, GFP_KERNEL); if (!p) return (void *)(intptr_t)-ENOMEM;
  if (ldrm_copy_from_user(p, src, len)) { ldrm_kfree(p); return (void *)(intptr_t)-EFAULT; } return p; }
#define vmemdup_user(src, len) memdup_user(src, len)
#define CAP_SYS_ADMIN 21
#define capable(cap) false   /* clients never hold CAP_SYS_ADMIN (doc 4.2) */
#define perfmon_capable() false

/* ---- files, inodes, poll, mm objects (the parts the DRM core reads) ------ */
struct inode { dev_t i_rdev; void *i_private; struct address_space *i_mapping; };
struct address_space_operations;
struct address_space { void *host; const struct address_space_operations *a_ops;
    gfp_t gfp_mask; bool unevictable_ciuki; void *shmem_ciuki; };
struct file_operations;
struct file { void *private_data; unsigned int f_flags; fmode_t f_mode; loff_t f_pos;
              struct inode *f_inode; const struct file_operations *f_op; struct address_space *f_mapping;
              /* fx-svga round 4: upstream's reference count (vmwgfx ttm_object.c
               * get_dma_buf_unless_doomed reads it; the layer never shares a file) */
              atomic_long_t f_count;
              /* fx-i915 round 8 (appended): which of the layer's files this
               * is (LDRM_FILE_*): get_file/fput count references of every
               * kind; only an anonymous file is released at its last fput
               * (fs/file_table.c __fput: f_op->release), a client file's
               * life is linuxdrm_open/close's, a shmem file is freed at
               * its one fput (amendment 14). */
              int kind_ciuki; };
#define LDRM_FILE_UNKNOWN 0
#define LDRM_FILE_CLIENT 1     /* linuxdrm_open's struct linuxdrm_file.file */
#define LDRM_FILE_SHMEM 2      /* shmem_file_setup (amendment 14) */
#define LDRM_FILE_ANON 3       /* anon_inode_getfile (fx-i915 round 8) */
#define FMODE_READ 0x1
#define FMODE_WRITE 0x2
#define FMODE_UNSIGNED_OFFSET 0x2000
#define O_EXCL 00000200
#define O_CLOEXEC 02000000
#define O_RDWR 00000002
#define O_NONBLOCK 00004000
static inline u16 old_encode_dev(dev_t dev) { return (u16)(((dev >> 20) << 8) | (dev & 0xfffff)); }
/* fs/anon_inodes.c anon_inode_getfile (fx-i915 round 8: i915_gem_mman.c
 * mmap_singleton): a file of its own with f_count 1, the given
 * file_operations and private data, O_RDWR giving FMODE_READ|FMODE_WRITE;
 * its last fput runs f_op->release. Every such file is one allocation of
 * the layer. */
struct file *ldrm_anon_inode_getfile(const char *, const struct file_operations *, void *, int);
#define anon_inode_getfile(n, f, p, fl) ldrm_anon_inode_getfile((n), (f), (p), (fl))
#define overflowuid 65534
#define overflowgid 65534
#define MINORBITS 20
#define MINORMASK ((1U << MINORBITS) - 1)
#define MAJOR(dev) ((unsigned int)((dev) >> MINORBITS))
#define MINOR(dev) ((unsigned int)((dev) & MINORMASK))
#define MKDEV(ma, mi) (((ma) << MINORBITS) | (mi))
static inline unsigned iminor(const struct inode *inode) { return MINOR(inode->i_rdev); }
static inline unsigned imajor(const struct inode *inode) { return MAJOR(inode->i_rdev); }
#define file_inode(f) ((f)->f_inode)
/* drm_vma_node_unmap: revoke every client mapping of the range (doc 4.3);
 * the platform's unmap hook, a no-op until client mappings exist. */
void ldrm_unmap_mapping_range(struct address_space *, loff_t holebegin, loff_t holelen, int even_cows);
#define unmap_mapping_range(m, b, l, e) ldrm_unmap_mapping_range((m), (b), (l), (e))
#define fput(f) ldrm_fput(f)
/* include/linux/fs.h get_file (atomic_long_inc of f_count) and
 * get_file_rcu (atomic_long_inc_not_zero): fx-i915 round 8, the vma's
 * reference of its vm_file (mm/mmap.c mmap_region 2732, vma_set_file). */
static inline struct file *get_file(struct file *f) { atomic_long_inc(&f->f_count); return f; }
static inline bool get_file_rcu(struct file *f)
{
    long c = atomic_long_read(&f->f_count);
    while (c && !__atomic_compare_exchange_n(&f->f_count.counter, &c, c + 1, false, __ATOMIC_SEQ_CST,
                                             __ATOMIC_SEQ_CST)) { }
    return c != 0;
}
void ldrm_fput(struct file *);
typedef struct poll_table_struct { int unused; } poll_table;
#define poll_wait(f, wq, p) do { (void)(f); (void)(wq); (void)(p); } while (0)
#define EPOLLIN 0x00000001
#define EPOLLRDNORM 0x00000040
#define EPOLLOUT 0x00000004
#define nonseekable_open(i, f) 0
#define noop_llseek NULL
#define no_llseek NULL
/* fx-i915 round 11 (listed for fx-gpuplat): `private` as include/linux/
 * seq_file.h 27 (a unit's debugfs show function reads it; never called). */
struct seq_file { int unused; void *private; };
#define seq_printf(m, fmt, ...) do { (void)(m); } while (0)
#define seq_puts(m, s) do { (void)(m); (void)(s); } while (0)
#define seq_putc(m, c) do { (void)(m); } while (0)
struct vm_area_struct;
struct vm_operations_struct;
struct page;
struct folio;
struct sg_table;
struct dma_buf;
struct dma_buf_attachment;
struct pci_dev;
struct kobject { const char *name; };
/* devres: the managed actions of a device (devm_add_action), released by
 * ldrm_devres_release_all when the owner unbinds the module. */
struct device_driver;
struct device { const char *init_name; void *driver_data; struct device *parent; dev_t devt;
                struct kobject kobj; struct list_head devres_ciuki, registry_ciuki; bool registered_ciuki;
                int refs_ciuki; void (*release)(struct device *); char name_ciuki[24];
                /* round 3 (doc 4.6): dma_set_mask/dma_set_coherent_mask */
                u64 *dma_mask; u64 coherent_dma_mask; u64 dma_mask_ciuki;
                /* round 4: the bound driver (i2c clients: drm_encoder_slave.c) */
                struct device_driver *driver;
                /* round 5: mm/dmapool.c's pools of the device (device_initialize
                 * initialises the list, drivers/base/core.c:3152) */
                struct list_head dma_pools;
                /* fx-i915 round 11 (listed for fx-gpuplat): include/linux/pm.h
                 * dev_pm_info.is_suspended, which i915's display power code
                 * reads (no system suspend: always false) */
                struct { bool is_suspended; } power;
                void *platform_data;
                /* fx-chromeh6 part 3: include/linux/device.h's bus type
                 * (dev_is_pci); NULL unless a glue sets &pci_bus_type */
                const struct bus_type *bus; };
/* drivers/base/core.c reference counting: device_initialize takes the
 * first reference; the last put_device calls release. */
void ldrm_device_initialize(struct device *);
struct device *ldrm_get_device(struct device *);
void ldrm_put_device(struct device *);
#define device_initialize(d) ldrm_device_initialize(d)
int ldrm_devm_add_action(struct device *, void (*action)(void *), void *data);
void ldrm_devres_release_all(struct device *);
#define devm_add_action(d, a, p) ldrm_devm_add_action((d), (a), (p))
#define devm_add_action_or_reset(d, a, p) ({ int __r = ldrm_devm_add_action((d), (a), (p)); if (__r) (a)(p); __r; })
#define sysfs_create_link(k, t, n) 0
#define sysfs_remove_link(k, n) do { } while (0)
/* ---- round 5: what mm/dmapool.c (compiled unchanged) needs --------------
 * Device attributes (include/linux/device.h, sysfs.h): no sysfs, so a
 * device file is accepted and never shown (dmapool.c's "pools" file). */
struct attribute { const char *name; umode_t mode; };
struct device_attribute {
    struct attribute attr;
    ssize_t (*show)(struct device *, struct device_attribute *, char *);
    ssize_t (*store)(struct device *, struct device_attribute *, const char *, size_t);
};
#define __ATTR_RO(_name) { .attr = { .name = __stringify(_name), .mode = 0444 }, .show = _name##_show }
#define DEVICE_ATTR_RO(_name) struct device_attribute dev_attr_##_name = __ATTR_RO(_name)
/* A module that publishes its device files to the native owner interposes
 * the two calls for that unit only (its build.py UNIT_DEFINES); every other
 * unit keeps the accepted-and-never-shown files (dmapool.c's "pools"). */
#ifndef device_create_file
#define device_create_file(d, a) ((void)(d), (void)(a), 0)
#endif
#ifndef device_remove_file
#define device_remove_file(d, a) do { (void)(d); (void)(a); } while (0)
#endif
/* drivers/base/devres.c: resources released with the device's managed
 * actions (devm_add_action) at unbind, in reverse order of addition. */
typedef void (*dr_release_t)(struct device *dev, void *res);
typedef int (*dr_match_t)(struct device *dev, void *res, void *match_data);
void *ldrm_devres_alloc(dr_release_t release, size_t size, gfp_t gfp);
void ldrm_devres_add(struct device *dev, void *res);
void ldrm_devres_free(void *res);
int ldrm_devres_release(struct device *dev, dr_release_t release, dr_match_t match, void *match_data);
#define devres_alloc(r, s, g) ldrm_devres_alloc((r), (s), (g))
#define devres_add(d, r) ldrm_devres_add((d), (r))
#define devres_free(r) ldrm_devres_free(r)
#define devres_release(d, r, m, md) ldrm_devres_release((d), (r), (m), (md))
/* include/linux/mm.h: CONFIG_INIT_ON_ALLOC_DEFAULT_ON and
 * CONFIG_INIT_ON_FREE_DEFAULT_ON are off (the boot options too). */
#define want_init_on_alloc(gfp) (((gfp) & __GFP_ZERO) != 0)
#define want_init_on_free() false
/* include/linux/dmapool.h (CONFIG_HAS_DMA): mm/dmapool.c of v6.1.100,
 * compiled unchanged in the layer, over dma_alloc_coherent. */
struct dma_pool;
struct dma_pool *dma_pool_create(const char *name, struct device *dev, size_t size, size_t align, size_t allocation);
void dma_pool_destroy(struct dma_pool *pool);
void *dma_pool_alloc(struct dma_pool *pool, gfp_t mem_flags, dma_addr_t *handle);
void dma_pool_free(struct dma_pool *pool, void *vaddr, dma_addr_t addr);
struct dma_pool *dmam_pool_create(const char *name, struct device *dev, size_t size, size_t align, size_t allocation);
void dmam_pool_destroy(struct dma_pool *pool);
static inline void *dma_pool_zalloc(struct dma_pool *pool, gfp_t mem_flags, dma_addr_t *handle)
{
    return dma_pool_alloc(pool, mem_flags | __GFP_ZERO, handle);
}
/* ---- round 5: the PCI function vocabulary (include/linux/ioport.h and
 * include/linux/pci.h, the members whole modules read; doc 14.8). One
 * definition for every whole module (the vmwgfx, radeon and nouveau ports
 * each carried their own): the layer fills the AGP host bridge that
 * agp_copy_info returns (agp_kern_info.device, fx-r300 D17), and a
 * module's glue fills its owner's function from struct linuxdrm_owner
 * (identity, IRQ, BARs with their sizes: resource[], pci_resource_len).
 * Linux's member names; members no module reads are left out. */
struct resource { resource_size_t start, end; const char *name; unsigned long flags; };
/* include/linux/ioport.h (v6.1.100) resource flags: the type and the
 * memory attributes a BAR decode sets (drivers/pci/probe.c decode_bar,
 * __pci_read_base; round 6, one vocabulary for every module). */
#define IORESOURCE_TYPE_BITS 0x00001f00
#define IORESOURCE_IO 0x00000100
#define IORESOURCE_MEM 0x00000200
#define IORESOURCE_PREFETCH 0x00002000
#define IORESOURCE_READONLY 0x00004000
#define IORESOURCE_SIZEALIGN 0x00040000
#define IORESOURCE_MEM_64 0x00100000
#define IORESOURCE_UNSET 0x20000000
static inline resource_size_t resource_size(const struct resource *res) { return res->end - res->start + 1; }
static inline unsigned long resource_type(const struct resource *res) { return res->flags & IORESOURCE_TYPE_BITS; }
#define DEVICE_COUNT_RESOURCE 11          /* PCI_NUM_RESOURCES: 6 BARs, the ROM, 4 bridge windows */
#define PCI_ROM_RESOURCE 6
#define PCI_CLASS_BRIDGE_HOST 0x0600      /* include/linux/pci_ids.h */
/* include/linux/pci.h (v6.1.100) enum pci_bus_speed and struct pci_bus:
 * the members modules read (radeon's pdev->bus->number, the AGP host
 * bridge's bus, nouveau's PCIe link speed). Round 6 (lead decision 3): the
 * layer's, not each module's. */
enum pci_bus_speed {
    PCI_SPEED_33MHz = 0x00, PCI_SPEED_66MHz = 0x01, PCI_SPEED_66MHz_PCIX = 0x02, PCI_SPEED_100MHz_PCIX = 0x03,
    PCI_SPEED_133MHz_PCIX = 0x04, PCI_SPEED_66MHz_PCIX_ECC = 0x05, PCI_SPEED_100MHz_PCIX_ECC = 0x06,
    PCI_SPEED_133MHz_PCIX_ECC = 0x07, PCI_SPEED_66MHz_PCIX_266 = 0x09, PCI_SPEED_100MHz_PCIX_266 = 0x0a,
    PCI_SPEED_133MHz_PCIX_266 = 0x0b, AGP_UNKNOWN = 0x0c, AGP_1X = 0x0d, AGP_2X = 0x0e, AGP_4X = 0x0f, AGP_8X = 0x10,
    PCI_SPEED_66MHz_PCIX_533 = 0x11, PCI_SPEED_100MHz_PCIX_533 = 0x12, PCI_SPEED_133MHz_PCIX_533 = 0x13,
    PCIE_SPEED_2_5GT = 0x14, PCIE_SPEED_5_0GT = 0x15, PCIE_SPEED_8_0GT = 0x16, PCIE_SPEED_16_0GT = 0x17,
    PCIE_SPEED_32_0GT = 0x18, PCIE_SPEED_64_0GT = 0x19, PCI_SPEED_UNKNOWN = 0xff,
};
struct pci_bus { unsigned char number; struct pci_dev *self; enum pci_bus_speed max_bus_speed; };
struct pci_dev {
    struct device dev;                    /* the layer's device: the parent of the drm_device */
    struct pci_bus *bus;
    unsigned int devfn;
    unsigned short vendor, device, subsystem_vendor, subsystem_device;
    unsigned int class;                   /* class << 8 | prog_if, as Linux */
    u8 revision, hdr_type, pin, pm_cap;
    u8 pcie_cap;                          /* round 6: the PCIe capability offset (0: not PCIe), Linux's */
    u64 dma_mask;
    unsigned int irq;
    struct resource resource[DEVICE_COUNT_RESOURCE];
    unsigned int is_busmaster:1, msi_enabled:1, no_64bit_msi:1;
    resource_size_t rom;                  /* a platform ROM copy not in a BAR (x86 pci_fixup_video); 0: none */
    size_t romlen;
};
#define pci_resource_start(dev, bar) ((dev)->resource[(bar)].start)
#define pci_resource_end(dev, bar) ((dev)->resource[(bar)].end)
#define pci_resource_flags(dev, bar) ((dev)->resource[(bar)].flags)
#define pci_resource_len(dev, bar) \
    ((pci_resource_end((dev), (bar)) == 0) ? 0 : (pci_resource_end((dev), (bar)) - pci_resource_start((dev), (bar)) + 1))
char *ldrm_kasprintf(gfp_t, const char *fmt, ...) __printf(2, 3);
#define kasprintf ldrm_kasprintf
struct file_operations { struct module *owner; loff_t (*llseek)(struct file *, loff_t, int);
    ssize_t (*read)(struct file *, char __user *, size_t, loff_t *);
    ssize_t (*write)(struct file *, const char __user *, size_t, loff_t *);
    __poll_t (*poll)(struct file *, struct poll_table_struct *);
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    long (*compat_ioctl)(struct file *, unsigned int, unsigned long);
    int (*mmap)(struct file *, struct vm_area_struct *);
    int (*open)(struct inode *, struct file *);
    int (*release)(struct inode *, struct file *);
    int (*fasync)(int, struct file *, int);
    unsigned long (*get_unmapped_area)(struct file *, unsigned long, unsigned long, unsigned long, unsigned long);
    void (*show_fdinfo)(struct seq_file *, struct file *); };
static inline void *dev_get_drvdata(const struct device *d) { return d->driver_data; }
static inline void dev_set_drvdata(struct device *d, void *p) { d->driver_data = p; }
static inline const char *dev_name(const struct device *d) { return d && d->init_name ? d->init_name : "linuxdrm"; }
#define get_device(d) ldrm_get_device(d)
#define put_device(d) ldrm_put_device(d)
/* include/linux/pci.h (v6.1.100): dev_is_pci(d) ((d)->bus == &pci_bus_type).
 * fx-chromeh6 part 3 (listed layer change): a module glue that presents its
 * owner's function as the PCI core does (drivers/pci/probe.c
 * pci_setup_device: dev->dev.bus = &pci_bus_type) makes drm_set_busid
 * answer with drm_pci_set_busid (drm_pci.c), "pci:DDDD:BB:SS.F", as Linux;
 * any other device keeps dev->unique. Defined once by the layer (device.c). */
struct bus_type { const char *name; };
extern const struct bus_type pci_bus_type;
#define dev_is_pci(d) ((d)->bus == &pci_bus_type)
#ifdef CIUKI_LDRM_PCI_UNIT
/* include/uapi/linux/pci.h and arch/x86/include/asm/pci.h
 * (CONFIG_PCI_DOMAINS: the root bus's segment, 0 on every CiukiOS target),
 * for drm_pci.c only: each module port defines its own copies. */
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)
static inline int pci_domain_nr(struct pci_bus *bus) { (void)bus; return 0; }
#endif
#define compat_ptr(x) ((void __user *)(uintptr_t)(x))
#define in_compat_syscall() false

/* ---- MMIO and DMA directions (x86: plain accesses to ioremap()ed memory) - */
static inline u8 readb(const volatile void __iomem *a) { return *(const volatile u8 *)a; }
static inline u16 readw(const volatile void __iomem *a) { return *(const volatile u16 *)a; }
static inline u32 readl(const volatile void __iomem *a) { return *(const volatile u32 *)a; }
static inline void writeb(u8 v, volatile void __iomem *a) { *(volatile u8 *)a = v; }
static inline void writew(u16 v, volatile void __iomem *a) { *(volatile u16 *)a = v; }
static inline void writel(u32 v, volatile void __iomem *a) { *(volatile u32 *)a = v; }
#define readl_relaxed readl
#define writel_relaxed writel
#define ioread8 readb
#define ioread16 readw
#define ioread32 readl
#define iowrite8 writeb
#define iowrite16 writew
#define iowrite32 writel
static inline void memcpy_toio(volatile void __iomem *d, const void *s, size_t n) { memcpy((void *)d, s, n); }
static inline void memcpy_fromio(void *d, const volatile void __iomem *s, size_t n) { memcpy(d, (const void *)s, n); }
static inline void memset_io(volatile void __iomem *d, int c, size_t n) { memset((void *)d, c, n); }
enum dma_data_direction { DMA_BIDIRECTIONAL = 0, DMA_TO_DEVICE = 1, DMA_FROM_DEVICE = 2, DMA_NONE = 3 };

/* ---- mm: VMAs, pages, shmem (doc 4.3: mappings and pages are round 3) ----
 * Declarations the GEM core compiles against. fx-nv30 round 4 (amendment 14
 * of gpu-platform-complete.md): shmem_file_setup gives drm_gem_object_init's
 * backing file to TTM modules that create their GEM objects with it
 * (nouveau). The file is the resident page cache of linuxdrm/shmem.c
 * (fx-intelops round 3), which also serves a shmem-helper module's objects
 * (fx-chromeh6: drm_gem_get_pages -> shmem_read_mapping_page): pages from
 * the page service, held until shmem_truncate_range or the file's last
 * fput; put_page/pagevec_release drop a reader's reference. */
#define VM_NONE 0x00000000UL
#define VM_READ 0x00000001UL
#define VM_WRITE 0x00000002UL
#define VM_EXEC 0x00000004UL
#define VM_SHARED 0x00000008UL
#define VM_MAYREAD 0x00000010UL
#define VM_MAYWRITE 0x00000020UL
#define VM_MAYEXEC 0x00000040UL
#define VM_MAYSHARE 0x00000080UL
#define VM_PFNMAP 0x00000400UL
#define VM_IO 0x00004000UL
#define VM_DONTCOPY 0x00020000UL
#define VM_DONTEXPAND 0x00040000UL
#define VM_NORESERVE 0x00200000UL
#define VM_MIXEDMAP 0x10000000UL
#define VM_DONTDUMP 0x04000000UL
struct vm_area_struct { unsigned long vm_start, vm_end; struct mm_struct *vm_mm; pgprot_t vm_page_prot;
    unsigned long vm_flags; const struct vm_operations_struct *vm_ops; unsigned long vm_pgoff;
    struct file *vm_file; void *vm_private_data; };
typedef unsigned int vm_fault_t;
struct vm_fault { struct vm_area_struct *vma; unsigned int flags; pgoff_t pgoff; unsigned long address; struct page *page; };
struct vm_operations_struct { void (*open)(struct vm_area_struct *); void (*close)(struct vm_area_struct *);
    vm_fault_t (*fault)(struct vm_fault *); int (*access)(struct vm_area_struct *, unsigned long, void *, int, int); };
unsigned long ldrm_vm_mmap(struct file *, unsigned long addr, unsigned long len, unsigned long prot,
                           unsigned long flags, unsigned long offset);
struct vm_area_struct *ldrm_find_vma(struct mm_struct *, unsigned long addr);
int ldrm_mmap_write_lock_killable(struct mm_struct *);
static inline unsigned long vma_pages(const struct vm_area_struct *vma) { return (vma->vm_end - vma->vm_start) >> PAGE_SHIFT; }
static inline pgprot_t vm_get_page_prot(unsigned long vm_flags) { pgprot_t p = { vm_flags }; return p; }
/* The caching of a mapping rides in two pgprot bits above the VM_* flags
 * (vm_get_page_prot keeps the flags): x86 PAT write-combining or UC-. */
#define LDRM_PGPROT_WC 0x40000000UL
#define LDRM_PGPROT_UC 0x80000000UL
#define pgprot_writecombine(p) __pgprot((pgprot_val(p) & ~LDRM_PGPROT_UC) | LDRM_PGPROT_WC)
#define pgprot_noncached(p) __pgprot((pgprot_val(p) & ~LDRM_PGPROT_WC) | LDRM_PGPROT_UC)
#define pgprot_decrypted(p) (p)
#define pgprot_val(p) ((p).pgprot)
#define __pgprot(x) ((pgprot_t){ (x) })
#define PAGE_KERNEL __pgprot(VM_READ | VM_WRITE)
/* A page of the page service (round 3, doc 4.6; linuxdrm/mem.c): every
 * page the layer hands out belongs to one run of 2^order physically
 * contiguous platform pages, whose struct pages are consecutive (Linux's
 * mem_map arithmetic p + i holds inside a run). virtual_ciuki is the
 * kernel's linear address, bus_ciuki the bus (= physical) address. No
 * page is highmem. */
struct ldrm_run;
struct page { unsigned long flags; unsigned long private; struct list_head lru; void *virtual_ciuki;
              dma_addr_t bus_ciuki; struct ldrm_run *run_ciuki;
              unsigned int shmem_refs_ciuki; };
struct folio { struct page page; };
unsigned long ldrm_page_to_pfn(const struct page *);
struct page *ldrm_pfn_to_page(unsigned long);
#define page_to_pfn(p) ldrm_page_to_pfn(p)
#define page_to_phys(p) ((phys_addr_t)(p)->bus_ciuki)
#define page_address(p) ((p)->virtual_ciuki)
#define lowmem_page_address(p) page_address(p)
#define set_page_private(p, v) ((p)->private = (unsigned long)(v))
#define page_private(p) ((p)->private)
#define put_page(p) ldrm_put_page(p)
void ldrm_get_page(struct page *);
#define get_page(p) ldrm_get_page(p)
#define LDRM_PAGE_DIRTY (1UL << 0)
#define LDRM_PAGE_ACCESSED (1UL << 1)
#define LDRM_PAGE_RECLAIM (1UL << 2)
#define set_page_dirty(p) ((p)->flags |= LDRM_PAGE_DIRTY)
#define mark_page_accessed(p) ((p)->flags |= LDRM_PAGE_ACCESSED)
static inline bool clear_page_dirty_for_io(struct page *p)
{ bool dirty = !!(p->flags & LDRM_PAGE_DIRTY); p->flags &= ~LDRM_PAGE_DIRTY; return dirty; }
#define SetPageReclaim(p) ((p)->flags |= LDRM_PAGE_RECLAIM)
#define ClearPageReclaim(p) ((p)->flags &= ~LDRM_PAGE_RECLAIM)
/* No swap I/O is outstanding on the resident platform. Pinned pages are
 * conservatively in use and must not enter the no-swap writeback path. */
#define PageWriteback(p) ((void)(p), false)
#define page_mapped(p) ((p)->shmem_refs_ciuki > 1)
/* fx-i915 round 8: the page lock (one operation at a time, doc 4.1: free). */
#define trylock_page(p) ((void)(p), true)
#define unlock_page(p) ((void)(p))
#define PageHighMem(p) ((void)(p), false)
void ldrm_put_page(struct page *);
#define PAGEVEC_SIZE 15
struct pagevec { unsigned char nr; bool percpu_pvec_drained; struct page *pages[PAGEVEC_SIZE]; };
static inline void pagevec_init(struct pagevec *pvec) { pvec->nr = 0; pvec->percpu_pvec_drained = false; }
static inline unsigned pagevec_count(struct pagevec *pvec) { return pvec->nr; }
static inline unsigned pagevec_space(struct pagevec *pvec) { return PAGEVEC_SIZE - pvec->nr; }
static inline unsigned pagevec_add(struct pagevec *pvec, struct page *page) { pvec->pages[pvec->nr++] = page; return pagevec_space(pvec); }
void ldrm_pagevec_release(struct pagevec *);
#define __pagevec_release(pv) ldrm_pagevec_release(pv)
#define pagevec_release(pv) ldrm_pagevec_release(pv)
#define check_move_unevictable_pages(pv) ((void)(pv))
#define mapping_set_unevictable(m) ((m)->unevictable_ciuki = true)
#define mapping_clear_unevictable(m) ((m)->unevictable_ciuki = false)
#define mapping_gfp_constraint(m, f) (mapping_gfp_mask(m) & (f))
#define mapping_set_gfp_mask(m, f) ((m)->gfp_mask = (f))
#define mapping_gfp_mask(m) ((m)->gfp_mask ? (m)->gfp_mask : GFP_KERNEL)
struct file *ldrm_shmem_file_setup(const char *name, loff_t size, unsigned long flags);
struct page *ldrm_shmem_read_mapping_page(struct address_space *, pgoff_t);
struct page *ldrm_shmem_read_mapping_page_gfp(struct address_space *, pgoff_t, gfp_t);
struct page *ldrm_find_lock_page(struct address_space *, pgoff_t);
void ldrm_shmem_truncate_range(struct inode *, loff_t, loff_t);
void ldrm_shmem_fput(struct file *);
struct vfsmount;
static inline struct file *shmem_file_setup_with_mnt(struct vfsmount *mnt, const char *name, loff_t size,
                                                   unsigned long flags)
{ if (mnt) return (struct file *)(intptr_t)-EOPNOTSUPP; return ldrm_shmem_file_setup(name, size, flags); }
#define shmem_file_setup(n, s, f) ldrm_shmem_file_setup((n), (s), (f))
#define shmem_read_mapping_page(m, i) ldrm_shmem_read_mapping_page((m), (i))
#define shmem_read_mapping_page_gfp(m, i, g) ldrm_shmem_read_mapping_page_gfp((m), (i), (g))
#define find_lock_page(m, i) ldrm_find_lock_page((m), (i))
#define shmem_truncate_range(n, s, e) ldrm_shmem_truncate_range((n), (s), (e))
/* mm/truncate.c invalidate_mapping_pages (shmem.c; fx-chromeh6: the GEM
 * shmem helper's drm_gem_shmem_purge_locked calls it after truncation). */
unsigned long ldrm_invalidate_mapping_pages(struct address_space *, pgoff_t start, pgoff_t end);
#define invalidate_mapping_pages(m, s, e) ldrm_invalidate_mapping_pages((m), (s), (e))
#define WB_SYNC_NONE 0
#define SWAP_CLUSTER_MAX 32
#define AOP_WRITEPAGE_ACTIVATE 0x80000
struct writeback_control { int sync_mode; long nr_to_write; loff_t range_start, range_end; int for_reclaim; };
struct address_space_operations {
    int (*writepage)(struct page *, struct writeback_control *);
    int (*write_begin)(struct file *, struct address_space *, loff_t, unsigned int, struct page **, void **);
    int (*write_end)(struct file *, struct address_space *, loff_t, unsigned int, unsigned int, struct page *, void *);
};
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); struct notifier_block *next; int priority; };
struct device_node;
struct fwnode_handle;
/* kthread workers (round 3, doc 4.7: drm_vblank_work.c's per-CRTC
 * worker). A worker is a queue of work run in thread context at the
 * layer's deferred points (wait steps without a held spinlock: amendment
 * 13, the end of the outermost operation), like the work queues; kthread_flush_worker and
 * kthread_cancel_work_sync run or drop queued work in the caller. */
struct kthread_work;
typedef void (*kthread_work_func_t)(struct kthread_work *work);
struct kthread_worker { struct list_head work_list; struct task_struct *task; const char *name;
                        struct kthread_work *current_work; struct list_head node_ciuki; };
struct kthread_work { struct list_head node; kthread_work_func_t func; struct kthread_worker *worker; int canceling; };
struct kthread_worker *ldrm_kthread_create_worker(const char *name);
void ldrm_kthread_init_work(struct kthread_work *, kthread_work_func_t);
bool ldrm_kthread_queue_work(struct kthread_worker *, struct kthread_work *);
bool ldrm_kthread_cancel_work_sync(struct kthread_work *);
void ldrm_kthread_flush_work(struct kthread_work *);
void ldrm_kthread_flush_worker(struct kthread_worker *);
void ldrm_kthread_destroy_worker(struct kthread_worker *);
#define kthread_create_worker(flags, namefmt, ...) ldrm_kthread_create_worker(namefmt)
#define kthread_init_work(w, f) ldrm_kthread_init_work((w), (f))
#define kthread_queue_work(wk, w) ldrm_kthread_queue_work((wk), (w))
#define kthread_cancel_work_sync(w) ldrm_kthread_cancel_work_sync(w)
#define kthread_flush_work(w) ldrm_kthread_flush_work(w)
#define kthread_flush_worker(w) ldrm_kthread_flush_worker(w)
#define kthread_destroy_worker(w) ldrm_kthread_destroy_worker(w)
#define sched_set_fifo(t) do { (void)(t); } while (0)

/* ---- registration (doc section 3): sysfs, debugfs, chrdev, pseudo fs -----
 * drm_drv.c is compiled unchanged; what it registers with Linux becomes a
 * recorded no-op here. The DRM pseudo fs gives each device its anonymous
 * inode, whose address_space names the device's client mappings (the
 * drm_vma_node_unmap target). Minors are not character devices: the
 * linuxdrm seam opens a minor by its id (linuxdrm.h). */
struct super_block { int unused; };
struct vfsmount { struct super_block *mnt_sb; };
struct fs_context;
struct file_system_type { const char *name; struct module *owner; int (*init_fs_context)(struct fs_context *); void (*kill_sb)(struct super_block *); };
/* No mountable tmpfs/THP filesystem: shmem_file_setup uses the resident
 * platform service. i915_gemfs_init on gen2/gen3 returns before lookup. */
#define SB_KERNMOUNT (1UL << 22)
static inline struct file_system_type *get_fs_type(const char *name)
{ (void)name; return NULL; }
static inline struct vfsmount *vfs_kern_mount(struct file_system_type *type, int flags,
                                            const char *name, void *data)
{ (void)type; (void)flags; (void)name; (void)data; return (struct vfsmount *)(intptr_t)-ENODEV; }
static inline void kern_unmount(struct vfsmount *mnt) { WARN_ON(mnt); }
struct pseudo_fs_context { int unused; };
int ldrm_simple_pin_fs(struct file_system_type *, struct vfsmount **, int *count);
void ldrm_simple_release_fs(struct vfsmount **, int *count);
struct inode *ldrm_alloc_anon_inode(struct super_block *);
void ldrm_iput(struct inode *);
#define simple_pin_fs(t, m, c) ldrm_simple_pin_fs((t), (m), (c))
#define simple_release_fs(m, c) ldrm_simple_release_fs((m), (c))
#define alloc_anon_inode(sb) ldrm_alloc_anon_inode(sb)
#define iput(i) ldrm_iput(i)
#define init_pseudo(fc, magic) ((struct pseudo_fs_context *)(fc))
#define kill_anon_super NULL
#define fops_get(f) (f)
#define fops_put(f) do { (void)(f); } while (0)
#define replace_fops(f, fops) ((f)->f_op = (fops))
#define register_chrdev(major, name, fops) 0
#define unregister_chrdev(major, name) do { } while (0)
#define debugfs_create_dir(name, parent) ((struct dentry *)NULL)
#define debugfs_remove(d) do { (void)(d); } while (0)
#define debugfs_remove_recursive(d) do { (void)(d); } while (0)
int ldrm_device_add(struct device *);
void ldrm_device_del(struct device *);
bool ldrm_device_is_registered(struct device *);
#define device_add(d) ldrm_device_add(d)
#define device_del(d) ldrm_device_del(d)
#define device_is_registered(d) ldrm_device_is_registered(d)
struct srcu_struct { unsigned int readers; };
#define DEFINE_STATIC_SRCU(name) static struct srcu_struct name = { 0 }
#define DEFINE_SRCU(name) struct srcu_struct name = { 0 }
int ldrm_srcu_read_lock(struct srcu_struct *);
void ldrm_srcu_read_unlock(struct srcu_struct *, int);
void ldrm_synchronize_srcu(struct srcu_struct *);
#define srcu_read_lock(s) ldrm_srcu_read_lock(s)
#define srcu_read_unlock(s, i) ldrm_srcu_read_unlock((s), (i))
#define synchronize_srcu(s) ldrm_synchronize_srcu(s)

/* ---- ctype (lib/ctype.c classes for ASCII), kgdb ------------------------ */
static inline int isdigit(int c) { return c >= '0' && c <= '9'; }
static inline int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static inline int islower(int c) { return c >= 'a' && c <= 'z'; }
static inline int isupper(int c) { return c >= 'A' && c <= 'Z'; }
static inline int isalpha(int c) { return islower(c) || isupper(c); }
static inline int isalnum(int c) { return isalpha(c) || isdigit(c); }
static inline int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static inline int isprint(int c) { return c >= 0x20 && c < 0x7f; }
static inline int isgraph(int c) { return c > 0x20 && c < 0x7f; }
static inline int ispunct(int c) { return isgraph(c) && !isalnum(c); }
static inline int iscntrl(int c) { return (c >= 0 && c < 0x20) || c == 0x7f; }
static inline int tolower(int c) { return isupper(c) ? c - 'A' + 'a' : c; }
static inline int toupper(int c) { return islower(c) ? c - 'a' + 'A' : c; }
#define in_dbg_master() 0

/* ---- round 3: page and DMA service, io mappings (doc 4.4, 4.6; mem.c) ----
 * Pages come from the platform's DMA runs (linuxdrm.h dma_alloc_run):
 * pinned, zeroed, below the device's DMA mask, linear in the kernel. The
 * layer's page budget is the owner's ram_budget (doc 4.4: until measured,
 * the render3d resident ledger of 32 MiB): an allocation beyond it fails
 * as Linux's alloc_pages does under memory pressure (NULL), and TTM
 * answers -ENOMEM. x86 caching attributes go to the platform's
 * set_caching; without it the pages stay write-back (recorded once). */
#define MAX_ORDER 11
struct page *ldrm_alloc_pages(gfp_t, unsigned int order);
void ldrm_free_pages(struct page *, unsigned int order);
struct page *ldrm_virt_to_page(const void *);
#define alloc_pages(g, o) ldrm_alloc_pages((g), (o))
#define alloc_page(g) ldrm_alloc_pages((g), 0)
#define alloc_pages_node(n, g, o) ldrm_alloc_pages((g), (o))
#define __free_pages(p, o) ldrm_free_pages((p), (o))
#define __free_page(p) ldrm_free_pages((p), 0)
#define virt_to_page(v) ldrm_virt_to_page(v)
#define vmalloc_to_page(v) ldrm_virt_to_page(v)
#define virt_addr_valid(v) (ldrm_virt_to_page(v) != NULL)
unsigned long ldrm_get_free_pages(gfp_t, unsigned int order);
void ldrm_free_pages_addr(unsigned long addr, unsigned int order);
#define __get_free_pages(g, o) ldrm_get_free_pages((g), (o))
#define __get_free_page(g) ldrm_get_free_pages((g), 0)
#define get_zeroed_page(g) ldrm_get_free_pages((g) | __GFP_ZERO, 0)
#define free_pages(a, o) ldrm_free_pages_addr((a), (o))
#define free_page(a) ldrm_free_pages_addr((a), 0)
int ldrm_set_pages_caching(struct page **pages, int count, int caching);
#define set_pages_array_wc(p, n) ldrm_set_pages_caching((p), (n), 1)
#define set_pages_array_uc(p, n) ldrm_set_pages_caching((p), (n), 2)
#define set_pages_array_wb(p, n) ldrm_set_pages_caching((p), (n), 0)
static inline int set_pages_wb(struct page *page, int numpages)
{ int r = 0; for (int i = 0; i < numpages && !r; i++) { struct page *p = page + i; r = ldrm_set_pages_caching(&p, 1, 0); } return r; }
static inline int set_pages_uc(struct page *page, int numpages)
{ int r = 0; for (int i = 0; i < numpages && !r; i++) { struct page *p = page + i; r = ldrm_set_pages_caching(&p, 1, 2); } return r; }
/* fx-i915 round 9 (listed for fx-gpuplat): x86 pat_enabled()
 * (arch/x86/include/asm/memtype.h; arch/x86/mm/pat/memtype.c) is the
 * platform's answer (linuxdrm.h pat_enabled: the kernel programs PAT at
 * boot, core/mtrr.c). With it a module's write-combined or uncached CPU
 * view of a RAM page (vmap with pgprot_writecombine, a WC client mapping)
 * changes the page run's type first (mem.c ldrm_request_caching), as
 * set_pages_array_wc/uc does: every alias keeps one type. */
int linuxdrm_pat_enabled(void);
#define pat_enabled() (linuxdrm_pat_enabled() != 0)
/* vmap (mm/vmalloc.c): one linear run maps at its linear address, any
 * other page array through the platform's vmap (NULL without it). */
#define VM_MAP 0x00000004UL
#define VM_MAP_PUT_PAGES 0x00000200UL
/* Functions, not macros: struct members share the names (drm_gem_object_funcs). */
void *vmap(struct page **pages, unsigned int count, unsigned long flags, pgprot_t prot);
void vunmap(const void *addr);
/* include/linux/mm.h si_meminfo: totalram from the platform. */
struct sysinfo { long uptime; unsigned long loads[3]; unsigned long totalram, freeram, sharedram, bufferram;
                 unsigned long totalswap, freeswap; unsigned short procs, pad; unsigned long totalhigh, freehigh;
                 unsigned int mem_unit; };
void ldrm_si_meminfo(struct sysinfo *);
#define si_meminfo(i) ldrm_si_meminfo(i)
#define totalram_pages() ({ struct sysinfo __si; ldrm_si_meminfo(&__si); __si.totalram; })
/* Shrinkers (mm/vmscan.c): registered, run by linuxdrm_shrink. */
struct shrink_control { gfp_t gfp_mask; int nid; unsigned long nr_to_scan; unsigned long nr_scanned; void *memcg; };
#define SHRINK_STOP (~0UL)
#define SHRINK_EMPTY (~0UL - 1)
struct shrinker { unsigned long (*count_objects)(struct shrinker *, struct shrink_control *);
                  unsigned long (*scan_objects)(struct shrinker *, struct shrink_control *);
                  long batch; int seeks; unsigned flags; struct list_head list; const char *name; };
int ldrm_register_shrinker(struct shrinker *, const char *name);
void ldrm_unregister_shrinker(struct shrinker *);
#define register_shrinker(s, fmt, ...) ldrm_register_shrinker((s), (fmt))
#define unregister_shrinker(s) ldrm_unregister_shrinker(s)
#define synchronize_shrinkers() do { } while (0)   /* shrinkers run inside one layer operation */
#define DEFAULT_SEEKS 2
/* DMA mapping (kernel/dma/mapping.c, include/linux/dma-mapping.h): bus
 * addresses are physical (no IOMMU, coherent x86), checked against the
 * device's mask; a page beyond it is refused, never bounced (no swiotlb). */
#define DMA_BIT_MASK(n) (((n) == 64) ? ~0ULL : ((1ULL << (n)) - 1))
#define DMA_MAPPING_ERROR (~(dma_addr_t)0)
#define DMA_ATTR_WEAK_ORDERING (1UL << 1)
#define DMA_ATTR_WRITE_COMBINE (1UL << 2)
#define DMA_ATTR_NO_KERNEL_MAPPING (1UL << 4)
#define DMA_ATTR_SKIP_CPU_SYNC (1UL << 5)
#define DMA_ATTR_FORCE_CONTIGUOUS (1UL << 6)
#define DMA_ATTR_ALLOC_SINGLE_PAGES (1UL << 7)
#define DMA_ATTR_NO_WARN (1UL << 8)
#define DMA_ATTR_PRIVILEGED (1UL << 9)
int ldrm_dma_set_mask(struct device *, u64 mask);
int ldrm_dma_set_coherent_mask(struct device *, u64 mask);
u64 ldrm_dma_get_mask(struct device *);
void *ldrm_dma_alloc_attrs(struct device *, size_t, dma_addr_t *, gfp_t, unsigned long attrs);
void ldrm_dma_free_attrs(struct device *, size_t, void *, dma_addr_t, unsigned long attrs);
dma_addr_t ldrm_dma_map_page(struct device *, struct page *, size_t offset, size_t size, enum dma_data_direction);
void ldrm_dma_unmap_page(struct device *, dma_addr_t, size_t, enum dma_data_direction);
#define dma_set_mask(d, m) ldrm_dma_set_mask((d), (m))
#define dma_set_coherent_mask(d, m) ldrm_dma_set_coherent_mask((d), (m))
#define dma_set_mask_and_coherent(d, m) ({ int __r = ldrm_dma_set_mask((d), (m)); if (!__r) __r = ldrm_dma_set_coherent_mask((d), (m)); __r; })
#define dma_get_mask(d) ldrm_dma_get_mask(d)
#define dma_addressing_limited(d) (ldrm_dma_get_mask(d) < 0xffffffffULL)
#define dma_max_mapping_size(d) ((size_t)-1)
#define dma_alloc_attrs(d, s, h, g, a) ldrm_dma_alloc_attrs((d), (s), (h), (g), (a))
#define dma_free_attrs(d, s, v, h, a) ldrm_dma_free_attrs((d), (s), (v), (h), (a))
#define dma_alloc_coherent(d, s, h, g) ldrm_dma_alloc_attrs((d), (s), (h), (g), 0)
#define dma_free_coherent(d, s, v, h) ldrm_dma_free_attrs((d), (s), (v), (h), 0)
#define dma_alloc_wc(d, s, h, g) ldrm_dma_alloc_attrs((d), (s), (h), (g), DMA_ATTR_WRITE_COMBINE)
#define dma_free_wc(d, s, v, h) ldrm_dma_free_attrs((d), (s), (v), (h), DMA_ATTR_WRITE_COMBINE)
#define dma_map_page(d, p, o, s, dir) ldrm_dma_map_page((d), (p), (o), (s), (dir))
#define dma_map_page_attrs(d, p, o, s, dir, a) ldrm_dma_map_page((d), (p), (o), (s), (dir))
#define dma_unmap_page(d, a, s, dir) ldrm_dma_unmap_page((d), (a), (s), (dir))
#define dma_unmap_page_attrs(d, a, s, dir, at) ldrm_dma_unmap_page((d), (a), (s), (dir))
#define dma_mapping_error(d, a) ((void)(d), (a) == DMA_MAPPING_ERROR ? -ENOMEM : 0)
#define dma_sync_single_for_cpu(d, a, s, dir) do { (void)(d); (void)(a); } while (0)
#define dma_sync_single_for_device(d, a, s, dir) do { (void)(d); (void)(a); } while (0)
/* Scatter lists (include/linux/scatterlist.h subset): one entry per page
 * range; TTM reads sg_dma_address/len of imported tables, which PRIME's
 * refusal leaves without a source (no ttm_tt has an sg table). */
struct scatterlist { unsigned long page_link; unsigned int offset, length; dma_addr_t dma_address; unsigned int dma_length; };
struct sg_table { struct scatterlist *sgl; unsigned int nents, orig_nents; };
#define sg_dma_address(sg) ((sg)->dma_address)
#define sg_dma_len(sg) ((sg)->dma_length)
static inline struct page *sg_page(struct scatterlist *sg) { return (struct page *)(sg->page_link & ~3UL); }
static inline bool sg_is_last(struct scatterlist *sg) { return sg->page_link & 2; }
static inline struct scatterlist *sg_next(struct scatterlist *sg) { return sg_is_last(sg) ? NULL : sg + 1; }
#define for_each_sgtable_dma_sg(sgt, sg, i) for ((i) = 0, (sg) = (sgt)->sgl; (i) < (sgt)->nents; (i)++, (sg) = sg_next(sg))
int ldrm_dma_map_sgtable(struct device *, struct sg_table *, enum dma_data_direction, unsigned long attrs);
#define dma_map_sgtable(d, t, dir, a) ldrm_dma_map_sgtable((d), (t), (dir), (a))
#define dma_unmap_sgtable(d, t, dir, a) do { (void)(d); (void)(t); } while (0)
/* io mappings: only inside the owner's BARs (linuxdrm_owner bar/bar_map;
 * a module never maps memory its owner did not give it), at the owner's
 * mapping; anything else is refused (NULL, recorded). */
void __iomem *ldrm_ioremap(resource_size_t, size_t, int caching);
void ldrm_iounmap(const volatile void __iomem *);
#define ioremap(a, s) ldrm_ioremap((a), (s), 2)
#define ioremap_uc(a, s) ldrm_ioremap((a), (s), 2)
#define ioremap_wc(a, s) ldrm_ioremap((a), (s), 1)
#define ioremap_cache(a, s) ldrm_ioremap((a), (s), 0)
#define ioremap_wt(a, s) ldrm_ioremap((a), (s), 2)
#define iounmap(a) ldrm_iounmap(a)
#define MEMREMAP_WB 1
#define MEMREMAP_WT 2
#define MEMREMAP_WC 4
/* kernel/iomem.c memremap/memunmap (v6.1.100 71-160), acpi.c: a range
 * inside the owner's BARs or the aperture is ldrm_ioremap's (as before);
 * MEMREMAP_WB of any other range is arch_memremap_wb's (ioremap_cache of
 * memory that is not RAM), the platform's firmware_map (linuxdrm.h), which
 * maps only firmware-reserved memory; then MEMREMAP_WT and MEMREMAP_WC in
 * upstream's order. memunmap gives back either kind. */
void *ldrm_memremap(resource_size_t, size_t, unsigned long flags);
void ldrm_memunmap(void *);
#define memremap(a, s, f) ldrm_memremap((a), (s), (f))
#define memunmap(a) ldrm_memunmap(a)
struct io_mapping { resource_size_t base; unsigned long size; pgprot_t prot; void __iomem *iomem; };
static inline struct io_mapping *io_mapping_init_wc(struct io_mapping *m, resource_size_t base, unsigned long size)
{ m->iomem = ldrm_ioremap(base, size, 1); if (!m->iomem) return NULL; m->base = base; m->size = size;
  m->prot = pgprot_writecombine(PAGE_KERNEL); return m; }
static inline void io_mapping_fini(struct io_mapping *m) { ldrm_iounmap(m->iomem); }
static inline struct io_mapping *io_mapping_create_wc(resource_size_t base, unsigned long size)
{ struct io_mapping *m = kmalloc(sizeof(*m), GFP_KERNEL); if (m && !io_mapping_init_wc(m, base, size)) { kfree(m); m = NULL; } return m; }
static inline void io_mapping_free(struct io_mapping *m) { io_mapping_fini(m); kfree(m); }
static inline void __iomem *io_mapping_map_wc(struct io_mapping *m, unsigned long offset, unsigned long size)
{ (void)size; return (char __iomem *)m->iomem + offset; }
static inline void io_mapping_unmap(void __iomem *v) { (void)v; }
#define io_mapping_map_local_wc(m, off) io_mapping_map_wc((m), (off), PAGE_SIZE)
#define io_mapping_unmap_local(v) io_mapping_unmap(v)
#define io_mapping_map_atomic_wc(m, off) io_mapping_map_wc((m), (off), PAGE_SIZE)
#define io_mapping_unmap_atomic(v) io_mapping_unmap(v)
/* fx-patwc: x86 arch_phys_wc_add/del (mtrr.c 565-598) through the
 * platform (linuxdrm.h phys_wc_add): a WC MTRR where the PAT gives none
 * (radeon_bo_init's VRAM aperture, radeon's AGP aperture, i915's GMADR). */
int linuxdrm_phys_wc_add(unsigned long long base, unsigned long long size);
void linuxdrm_phys_wc_del(int handle);
#define arch_phys_wc_add(base, size) linuxdrm_phys_wc_add((base), (size))
#define arch_phys_wc_del(h) linuxdrm_phys_wc_del(h)
/* fx-radeonops final round: power_supply_is_system_supplied through the
 * platform (linuxdrm.h power_supplied; 1 without a known supply). A module's
 * include/linux/power_supply.h names it; no macro here, so a module with its
 * own definition keeps it. */
int linuxdrm_power_supply_is_system_supplied(void);
#define arch_io_reserve_memtype_wc(b, s) 0
#define arch_io_free_memtype_wc(b, s) do { } while (0)
/* x86 cpuinfo: the CiukiOS baseline is i686 (family 6, doc
 * hardware-baseline.md); ttm_prot_from_caching tests x86 > 3. */
struct cpuinfo_x86 { u8 x86; u8 x86_vendor; u8 x86_model; };
extern const struct cpuinfo_x86 ldrm_boot_cpu_data;
#define boot_cpu_data ldrm_boot_cpu_data
#define clflush_cache_range(a, s) do { (void)(a); (void)(s); } while (0)
#define wbinvd_on_all_cpus() do { } while (0)
/* debugfs files (registration, doc section 3): nothing is created. */
#define debugfs_create_atomic_t(n, m, p, v) do { (void)(v); } while (0)
#define debugfs_create_file(n, m, p, d, f) ((struct dentry *)NULL)
#define debugfs_create_u32(n, m, p, v) do { (void)(v); } while (0)
#define debugfs_create_bool(n, m, p, v) do { (void)(v); } while (0)
#define DEFINE_SHOW_ATTRIBUTE(name) static const int name##_fops __attribute__((unused)) = 0
/* Page faults of client mappings (mm/memory.c): ttm_bo_vm.c compiles
 * unchanged; its vmf_insert_pfn_prot feeds the layer's mapping collector
 * (mem.c), which a mapping request drives (doc 4.3); outside one it
 * answers VM_FAULT_SIGBUS. */
#define VM_FAULT_OOM 0x000001
#define VM_FAULT_SIGBUS 0x000002
#define VM_FAULT_MAJOR 0x000004
#define VM_FAULT_HWPOISON 0x000010
#define VM_FAULT_HWPOISON_LARGE 0x000020
#define VM_FAULT_SIGSEGV 0x000040
#define VM_FAULT_NOPAGE 0x000100
#define VM_FAULT_LOCKED 0x000200
#define VM_FAULT_RETRY 0x000400
#define VM_FAULT_FALLBACK 0x000800
#define VM_FAULT_DONE_COW 0x001000
#define VM_FAULT_NEEDDSYNC 0x002000
#define VM_FAULT_ERROR (VM_FAULT_OOM | VM_FAULT_SIGBUS | VM_FAULT_SIGSEGV | VM_FAULT_HWPOISON | \
                        VM_FAULT_HWPOISON_LARGE | VM_FAULT_FALLBACK)
#define FAULT_FLAG_WRITE 0x01
#define FAULT_FLAG_MKWRITE 0x02
#define FAULT_FLAG_ALLOW_RETRY 0x04
#define FAULT_FLAG_RETRY_NOWAIT 0x08
#define FAULT_FLAG_KILLABLE 0x10
#define FAULT_FLAG_TRIED 0x20
static inline bool fault_flag_allow_retry_first(unsigned int flags)
{ return (flags & FAULT_FLAG_ALLOW_RETRY) && !(flags & FAULT_FLAG_TRIED); }
/* fx-i915 round 8 (listed for fx-gpuplat): one record per client process
 * (current->mm, the layer's pid of the operation), carrying its interval
 * notifiers (mm/mmu_notifier.c): see "user memory" below. */
struct mm_struct { unsigned refs_ciuki; int unused; uint32_t pid_ciuki; unsigned long seq_ciuki; struct list_head notifiers_ciuki;
                   struct list_head link_ciuki; };
#define mmap_read_unlock(mm) do { (void)(mm); } while (0)
#define mmap_read_lock(mm) do { (void)(mm); } while (0)
#define is_cow_mapping(flags) (((flags) & (VM_SHARED | VM_MAYWRITE)) == VM_MAYWRITE)
typedef struct { u64 val; } pfn_t;
#define PFN_DEV (1ULL << 60)
#define PFN_MAP (1ULL << 59)
static inline pfn_t __pfn_to_pfn_t(unsigned long pfn, u64 flags) { pfn_t r = { pfn | flags }; return r; }
vm_fault_t ldrm_vmf_insert_pfn_prot(struct vm_area_struct *, unsigned long addr, unsigned long pfn, pgprot_t);
#define vmf_insert_pfn_prot(v, a, p, prot) ldrm_vmf_insert_pfn_prot((v), (a), (p), (prot))
#define vmf_insert_pfn(v, a, p) ldrm_vmf_insert_pfn_prot((v), (a), (p), (v)->vm_page_prot)
#define vmf_insert_mixed(v, a, pf) ldrm_vmf_insert_pfn_prot((v), (a), (unsigned long)((pf).val & ((1ULL << 52) - 1)), (v)->vm_page_prot)
#define zap_vma_ptes(v, a, s) do { (void)(v); } while (0)
/* mm/mmap.c vma_set_file (fx-i915 round 8; it was a plain assignment): the
 * vma takes a reference of the new file and drops the old one's
 * (i915_gem_mman.c i915_gem_mmap gives its vmas the device's anonymous
 * file, then drops the creation reference). */
static inline void vma_set_file(struct vm_area_struct *vma, struct file *file)
{
    struct file *old = vma->vm_file;          /* swap(vma->vm_file, file), lib/sort.c builds without swap() */
    vma->vm_file = get_file(file);
    fput(old);
}
/* ---- fx-i915 round 8: page-table entries of a client mapping --------------
 * (listed for fx-gpuplat). arch/x86 pte_t, pfn_pte, pte_mkspecial,
 * set_pte_at and mm/memory.c apply_to_page_range as i915_mm.c
 * remap_io_mapping and remap_io_sg (the GTT and CPU fault handlers of
 * gem/i915_gem_mman.c) use them. A client mapping has no page table the
 * layer owns (doc 12.7): apply_to_page_range calls the callback once per
 * page of the range with an entry of its own, and set_pte_at reports the
 * entry's frame and caching to the mapping request's collector, as
 * vmf_insert_pfn_prot does; apply_to_page_range answers -EFAULT when the
 * collector refused one (or outside a mapping request). The caching bits
 * of an entry are the pgprot's LDRM_PGPROT_WC/UC (_PAGE_CACHE_MASK). */
typedef struct { unsigned long pfn; pgprot_t prot; } pte_t;
#define _PAGE_CACHE_MASK (LDRM_PGPROT_WC | LDRM_PGPROT_UC)
static inline pte_t pfn_pte(unsigned long pfn, pgprot_t prot) { pte_t e = { pfn, prot }; return e; }
static inline pte_t pte_mkspecial(pte_t e) { return e; }
static inline unsigned long pte_pfn(pte_t e) { return e.pfn; }
typedef int (*pte_fn_t)(pte_t *pte, unsigned long addr, void *data);
int ldrm_apply_to_page_range(struct mm_struct *, unsigned long addr, unsigned long size, pte_fn_t, void *);
void ldrm_set_pte_at(struct mm_struct *, unsigned long addr, pte_t *ptep, pte_t pte);
#define apply_to_page_range(mm, a, s, fn, d) ldrm_apply_to_page_range((mm), (a), (s), (fn), (d))
#define set_pte_at(mm, a, p, e) ldrm_set_pte_at((mm), (a), (p), (e))
#define flush_cache_range(vma, a, s) do { (void)(vma); (void)(a); (void)(s); } while (0)
/* ---- fx-i915 round 8: user memory of a buffer object --------------------
 * (listed for fx-gpuplat). mm/mmu_notifier.c interval notifiers and
 * mm/gup.c pin_user_pages_fast/unpin_user_pages, as
 * gem/i915_gem_userptr.c (CONFIG_MMU_NOTIFIER) uses them, over the
 * platform's user_pin/user_unpin/user_plain (linuxdrm.h). current->mm is
 * the record of the operation's process (ldrm_set_pid). An invalidation
 * runs from linuxdrm_user_invalidate (the platform, before it removes or
 * changes user memory), never concurrently with an operation (doc 4.1), so
 * mmu_interval_read_begin never waits. The pages pin_user_pages_fast gives
 * are page records of the layer (virtual_ciuki, bus_ciuki the platform's,
 * run_ciuki NULL); a module finds them by frame (ldrm_user_pfn_to_page). */
struct mm_struct *ldrm_mm_get(void);
void ldrm_mm_put(struct mm_struct *);
struct mmu_notifier_range { struct vm_area_struct *vma; struct mm_struct *mm; unsigned long start, end; unsigned flags;
                            int event; void *owner; };
#define MMU_NOTIFIER_RANGE_BLOCKABLE (1u << 0)
static inline bool mmu_notifier_range_blockable(const struct mmu_notifier_range *r)
{ return r->flags & MMU_NOTIFIER_RANGE_BLOCKABLE; }
struct mmu_interval_notifier;
struct mmu_interval_notifier_ops {
    bool (*invalidate)(struct mmu_interval_notifier *, const struct mmu_notifier_range *, unsigned long cur_seq);
};
struct mmu_interval_notifier { struct list_head link_ciuki; unsigned long start, last;
                               const struct mmu_interval_notifier_ops *ops; struct mm_struct *mm;
                               unsigned long invalidate_seq; };
int ldrm_mmu_interval_notifier_insert(struct mmu_interval_notifier *, struct mm_struct *, unsigned long start,
                                      unsigned long length, const struct mmu_interval_notifier_ops *);
void ldrm_mmu_interval_notifier_remove(struct mmu_interval_notifier *);
#define mmu_interval_notifier_insert(s, mm, a, l, o) ldrm_mmu_interval_notifier_insert((s), (mm), (a), (l), (o))
#define mmu_interval_notifier_remove(s) ldrm_mmu_interval_notifier_remove(s)
static inline unsigned long mmu_interval_read_begin(struct mmu_interval_notifier *s) { return READ_ONCE(s->invalidate_seq); }
static inline void mmu_interval_set_seq(struct mmu_interval_notifier *s, unsigned long cur_seq)
{ WRITE_ONCE(s->invalidate_seq, cur_seq); }
static inline bool mmu_interval_read_retry(struct mmu_interval_notifier *s, unsigned long seq)
{ return s->invalidate_seq != seq; }
static inline bool mmu_interval_check_retry(struct mmu_interval_notifier *s, unsigned long seq)
{ return READ_ONCE(s->invalidate_seq) != seq; }
#define FOLL_WRITE 0x01
long ldrm_pin_user_pages_fast(unsigned long start, int nr_pages, unsigned int gup_flags, struct page **pages);
void ldrm_unpin_user_pages(struct page **pages, unsigned long npages);
struct page *ldrm_user_pfn_to_page(unsigned long pfn);
#define pin_user_pages_fast(a, n, f, p) ldrm_pin_user_pages_fast((a), (n), (f), (p))
#define unpin_user_pages(p, n) ldrm_unpin_user_pages((p), (n))
/* The VMA walk of I915_USERPTR_PROBE (mm/mmap.c VMA_ITERATOR and
 * for_each_vma_range): one vma spanning the range when the platform calls
 * it ordinary memory of the process (user_plain), none otherwise. */
struct vma_iterator { struct mm_struct *mm; unsigned long index; struct vm_area_struct vma_ciuki; bool done_ciuki; };
#define VMA_ITERATOR(name, mm_, addr) struct vma_iterator name = { .mm = (mm_), .index = (addr) }
struct vm_area_struct *ldrm_vma_find_plain(struct vma_iterator *, unsigned long end);
#define for_each_vma_range(vmi, vma, end) \
    for ((vma) = ldrm_vma_find_plain(&(vmi), (end)); (vma); (vma) = ldrm_vma_find_plain(&(vmi), (end)))

/* ---- round 3: interrupts (doc 4.7; irq.c) --------------------------------
 * kernel/irq/manage.c request_threaded_irq/free_irq on the owner's line
 * through the platform (linuxdrm.h irq_attach), or a polled registration
 * when no route is proven: the handler then runs at every wait step and
 * linuxdrm_poll, in an interrupt frame. One action per device (the owner's
 * function has one INTx line). */
typedef irqreturn_t (*irq_handler_t)(int, void *);
#define IRQF_SHARED 0x00000080
#define IRQF_ONESHOT 0x00002000
#define IRQF_NO_SUSPEND 0x00004000
#define IRQ_NOTCONNECTED (1U << 31)
int ldrm_request_threaded_irq(unsigned int irq, irq_handler_t handler, irq_handler_t thread_fn,
                              unsigned long flags, const char *name, void *dev);
const void *ldrm_free_irq(unsigned int irq, void *dev);
void ldrm_disable_irq(unsigned int irq);
void ldrm_enable_irq(unsigned int irq);
void ldrm_synchronize_irq(unsigned int irq);
#define request_irq(irq, h, f, n, d) ldrm_request_threaded_irq((irq), (h), NULL, (f), (n), (d))
#define request_threaded_irq(irq, h, t, f, n, d) ldrm_request_threaded_irq((irq), (h), (t), (f), (n), (d))
#define devm_request_irq(dv, irq, h, f, n, d) ldrm_request_threaded_irq((irq), (h), NULL, (f), (n), (d))
#define free_irq(irq, d) ldrm_free_irq((irq), (d))
#define disable_irq(irq) ldrm_disable_irq(irq)
#define disable_irq_nosync(irq) ldrm_disable_irq(irq)
#define enable_irq(irq) ldrm_enable_irq(irq)
#define synchronize_irq(irq) ldrm_synchronize_irq(irq)
#define synchronize_hardirq(irq) (ldrm_synchronize_irq(irq), true)

/* ---- the rest of the kernel API a DRM core unit may name ---------------- */
#define ERR_CAST_ciuki(p) ((void *)(p))
#define get_random_u32() ldrm_get_random_u32()
#define get_random_int() ldrm_get_random_u32()
u32 ldrm_get_random_u32(void);
#define add_taint(f, l) do { } while (0)
#define stack_trace_save(e, n, s) 0
#define stack_trace_snprint(b, s, e, n, sp) 0
typedef u32 depot_stack_handle_t;
#define stack_depot_save(e, n, f) 0
#define stack_depot_snprint(h, b, s, sp) 0
#define stack_depot_init() do { } while (0)
#define stack_depot_print(h) do { } while (0)
#define unreachable() __builtin_unreachable()
#define panic(...) BUG()
#define sysfs_streq(a, b) (strcmp(a, b) == 0)
#define str_yes_no(v) ((v) ? "yes" : "no")
#define str_on_off(v) ((v) ? "on" : "off")
#define str_enabled_disabled(v) ((v) ? "enabled" : "disabled")
/* No highmem: a page is mapped at its linear address (round 3). */
#define kmap(p) page_address(p)
#define kunmap(p) ((void)(p))
#define kmap_local_page(p) page_address(p)
#define kmap_local_page_prot(p, prot) ((void)(prot), page_address(p))
#define kmap_atomic(p) page_address(p)
#define kmap_atomic_prot(p, prot) ((void)(prot), page_address(p))
#define kunmap_local(a) ((void)(a))
#define kunmap_atomic(a) ((void)(a))
static inline void copy_highpage(struct page *to, struct page *from)
{ memcpy(page_address(to), page_address(from), PAGE_SIZE); }
#define clear_page(a) memset((a), 0, PAGE_SIZE)
#define clear_highpage(p) clear_page(page_address(p))
/* list.h comes with linux/kernel.h's closure in Linux (units such as
 * lib/test_xarray.c use LIST_HEAD without including it). */
#include <linux/list.h>

/* ---- round 4: the KMS object core (doc 13.2) -----------------------------
 * What drm_mode_config.c, drm_crtc.c, drm_connector.c, drm_edid.c,
 * drm_modes.c, drm_atomic*.c and the drm_kms_helper units of Linux
 * v6.1.100 call beyond rounds 2-3. */
/* Byte order: x86 is little-endian (include/linux/byteorder/little_endian.h). */
#define cpu_to_le16(x) ((__force __le16)(u16)(x))
#define cpu_to_le32(x) ((__force __le32)(u32)(x))
#define cpu_to_le64(x) ((__force __le64)(u64)(x))
#define le16_to_cpu(x) ((__force u16)(__le16)(x))
#define le32_to_cpu(x) ((__force u32)(__le32)(x))
#define le64_to_cpu(x) ((__force u64)(__le64)(x))
#define swab16(x) __builtin_bswap16((u16)(x))
#define swab32(x) __builtin_bswap32((u32)(x))
#define swab64(x) __builtin_bswap64((u64)(x))
#define cpu_to_be16(x) ((__force __be16)swab16(x))
#define cpu_to_be32(x) ((__force __be32)swab32(x))
#define cpu_to_be64(x) ((__force __be64)swab64(x))
#define be16_to_cpu(x) swab16((__force u16)(__be16)(x))
#define be32_to_cpu(x) swab32((__force u32)(__be32)(x))
#define be64_to_cpu(x) swab64((__force u64)(__be64)(x))
/* lib/sort.c, lib/list_sort.c (compiled unchanged): the types of linux/types.h. */
typedef int (*cmp_func_t)(const void *a, const void *b);
typedef void (*swap_func_t)(void *a, void *b, int size);
typedef int (*cmp_r_func_t)(const void *a, const void *b, const void *priv);
typedef void (*swap_r_func_t)(void *a, void *b, int size, const void *priv);
/* Strings (lib/string.c, lib/vsprintf.c, lib/kasprintf.c). */
#define strcpy(d, s) ((char *)memcpy((d), (s), strlen(s) + 1))
#define sprintf(b, ...) ldrm_snprintf((b), (size_t)0x7fffffff, __VA_ARGS__)
static inline bool str_has_prefix(const char *str, const char *prefix)
{ size_t n = strlen(prefix); return strncmp(str, prefix, n) == 0 ? n : 0; }
long ldrm_simple_strtol(const char *cp, char **endp, unsigned int base);
unsigned long ldrm_simple_strtoul(const char *cp, char **endp, unsigned int base);
#define simple_strtol ldrm_simple_strtol
#define simple_strtoul ldrm_simple_strtoul
char *ldrm_kvasprintf(gfp_t gfp, const char *fmt, va_list ap) __printf(2, 0);
#define kvasprintf ldrm_kvasprintf
ssize_t ldrm_strscpy_pad(char *dest, const char *src, size_t count);
#define strscpy_pad(d, s, n) ldrm_strscpy_pad((d), (s), (n))
void *ldrm_memchr_inv(const void *start, int c, size_t bytes);
#define memchr_inv ldrm_memchr_inv
/* memdup_array_user (include/linux/string.h): n * size bytes from the caller. */
void *ldrm_memdup_user(const void __user *src, size_t len);
static inline void *memdup_array_user(const void __user *src, size_t n, size_t size)
{
    size_t bytes;
    if (__builtin_mul_overflow(n, size, &bytes)) return (void *)(long)-EOVERFLOW;   /* ERR_PTR */
    return ldrm_memdup_user(src, bytes);
}
#define oops_in_progress 0
#define NOTIFY_DONE 0x0000
#define NOTIFY_OK 0x0001
/* include/linux/notifier.h 199-205: the stop bit and NOTIFY_BAD. */
#define NOTIFY_STOP_MASK 0x8000
#define NOTIFY_BAD 0x8002
/* fx-intelops final round (acpi.c): drivers/acpi/event.c's chain
 * (v6.1.100 25-50) on kernel/notifier.c's register/unregister/call
 * (22-94), and include/acpi/acpi_bus.h 501-507's event record (the list
 * node is the netlink queue's, unused by notifiers). The events come from
 * the kernel's ACPI worker (linuxdrm_acpi_event) and are delivered at the
 * owner's next deferred-work point, without a held lock (port.c). */
typedef char acpi_device_class[20];
typedef char acpi_bus_id[8];
struct acpi_bus_event { struct list_head node; acpi_device_class device_class; acpi_bus_id bus_id; u32 type; u32 data; };
int ldrm_register_acpi_notifier(struct notifier_block *);
int ldrm_unregister_acpi_notifier(struct notifier_block *);
#define register_acpi_notifier(nb) ldrm_register_acpi_notifier(nb)
#define unregister_acpi_notifier(nb) ldrm_unregister_acpi_notifier(nb)
/* fx-intelops round 2: the backlight type is upstream's
 * __acpi_video_get_backlight_type (drivers/acpi/video_detect.c, compiled
 * whole into the layer, build.py ACPI_UNITS) over the ACPI device
 * interface of ciuki_linuxdrm_acpi.h; a module declares it through its
 * acpi/video.h (include/acpi/video.h 71-82 with CONFIG_ACPI_VIDEO). */
/* dynamic debug class maps (no CONFIG_DYNAMIC_DEBUG_CORE: empty). */
#ifndef DECLARE_DYNDBG_CLASSMAP
#define DECLARE_DYNDBG_CLASSMAP(...) struct ldrm_dyndbg_unused
#endif
/* Descriptors: the layer has none (no fd table of its own; buffer sharing
 * across processes is refused, doc 4.2), so explicit fences through sync
 * files, lease files and their fds are refused at the first step, with
 * upstream's own error paths (get_unused_fd_flags < 0, sync_file_create
 * NULL -> -ENOMEM, sync_file_get_fence NULL -> -EINVAL). */
static inline int get_unused_fd_flags(unsigned flags) { (void)flags; return -EMFILE; }
static inline void put_unused_fd(unsigned int fd) { (void)fd; }
static inline void fd_install(unsigned int fd, struct file *file) { (void)fd; (void)file; }
static inline struct file *file_clone_open(struct file *file) { (void)file; return (struct file *)(long)-EOPNOTSUPP; }
struct sync_file { struct file *file; char user_name[32]; struct dma_fence *fence; };
static inline struct sync_file *sync_file_create(struct dma_fence *fence) { (void)fence; return NULL; }
static inline struct dma_fence *sync_file_get_fence(int fd) { (void)fd; return NULL; }
/* fbdev (CONFIG_FB off: drm_fb_helper.h's prototypes name these; KHZ2PICOS
 * from include/uapi/linux/fb.h 240). video= options are never set. */
struct fb_info;
struct fb_var_screeninfo;
struct fb_fix_screeninfo;
struct fb_image;
struct fb_fillrect;
struct fb_copyarea;
struct fb_cmap;
struct fb_ops;
struct dev_pm_domain;
#define KHZ2PICOS(a) (1000000000UL / (a))
#define PICOS2KHZ(a) (1000000000UL / (a))
static inline int fb_get_options(const char *name, char **option) { (void)name; if (option) *option = NULL; return 0; }
/* fwnode (no firmware nodes: connectors never have one). */
struct fwnode_handle { struct fwnode_handle *secondary; struct device *dev; };
#define fwnode_handle_put(f) do { (void)(f); } while (0)
#define fwnode_handle_get(f) (f)
#define to_pci_dev(d) container_of((d), struct pci_dev, dev)   /* round 5: the layer's struct pci_dev */
#define DIV_ROUND_DOWN_ULL(ll, d) ({ unsigned long long _tmp = (ll); do_div(_tmp, d); _tmp; })
/* kernel/workqueue.c current_work: the work item the calling worker runs. */
struct work_struct *ldrm_current_work(void);
#define current_work() ldrm_current_work()
/* Modules are linked in: request_module finds nothing to load. */
#define request_module(...) (-ENOENT)
/* i2c (drivers/i2c/i2c-core-base.c semantics, i2c.c): adapters a module
 * registers for DDC (i2c-algo-bit or its own algorithm) and i2c_transfer;
 * explicitly instantiated clients bind registered original drivers. */
#include <uapi/linux/i2c.h>
#define I2C_NAME_SIZE 20
#define I2C_MODULE_PREFIX "i2c:"
#define I2C_CLASS_HWMON (1 << 0)
#define I2C_CLASS_DDC (1 << 3)
#define I2C_CLASS_SPD (1 << 7)
#define I2C_CLIENT_TEN 0x10
#define I2C_CLIENT_SLAVE 0x20
#define I2C_LOCK_ROOT_ADAPTER 0x01
#define I2C_LOCK_SEGMENT 0x02
struct i2c_adapter;
struct i2c_algorithm {
    int (*master_xfer)(struct i2c_adapter *adap, struct i2c_msg *msgs, int num);
    int (*master_xfer_atomic)(struct i2c_adapter *adap, struct i2c_msg *msgs, int num);
    int (*smbus_xfer)(struct i2c_adapter *adap, u16 addr, unsigned short flags, char read_write, u8 command,
                      int size, void *data);
    int (*smbus_xfer_atomic)(struct i2c_adapter *adap, u16 addr, unsigned short flags, char read_write, u8 command,
                             int size, void *data);
    u32 (*functionality)(struct i2c_adapter *adap);
};
struct i2c_lock_operations {
    void (*lock_bus)(struct i2c_adapter *, unsigned int flags);
    int (*trylock_bus)(struct i2c_adapter *, unsigned int flags);
    void (*unlock_bus)(struct i2c_adapter *, unsigned int flags);
};
struct i2c_adapter_quirks;
struct i2c_adapter {
    struct module *owner;
    unsigned int class;
    const struct i2c_algorithm *algo;
    void *algo_data;
    const struct i2c_lock_operations *lock_ops;
    struct mutex bus_lock;
    int timeout;                       /* jiffies */
    int retries;
    struct device dev;
    unsigned long locked_flags;
    int nr;
    char name[48];
    const struct i2c_adapter_quirks *quirks;
    struct list_head ldrm_node;        /* the layer's adapter list */
    struct list_head ldrm_clients;
};
#define to_i2c_adapter(d) container_of(d, struct i2c_adapter, dev)
struct i2c_client {
    unsigned short flags, addr;
    char name[I2C_NAME_SIZE];
    struct i2c_adapter *adapter;
    struct device dev;
    int init_irq, irq;
    struct list_head ldrm_node;
};
#define to_i2c_client(d) container_of(d, struct i2c_client, dev)
struct i2c_board_info {
    char type[I2C_NAME_SIZE];
    unsigned short flags, addr;
    const char *dev_name;
    void *platform_data;
    int irq;
};
#define I2C_BOARD_INFO(dev_type, dev_addr) .type = dev_type, .addr = (dev_addr)
struct i2c_device_id { char name[I2C_NAME_SIZE]; unsigned long driver_data; };
/* include/linux/device/driver.h (the members modules set: i2c drivers,
 * pci_driver.driver.pm; round 5 adds pm for vmwgfx's dev_pm_ops). */
struct dev_pm_ops;
struct device_driver { const char *name; struct module *owner; const struct dev_pm_ops *pm; };
struct i2c_driver {
    unsigned int class;
    int (*probe)(struct i2c_client *client, const struct i2c_device_id *id);
    void (*remove)(struct i2c_client *client);
    int (*probe_new)(struct i2c_client *client);
    void (*shutdown)(struct i2c_client *client);
    struct device_driver driver;
    const struct i2c_device_id *id_table;
    /* Explicit sensor candidates call the original detector through
     * nvkm/subdev/therm/ic.c; no firmware-wide automatic I2C scan. */
    int (*detect)(struct i2c_client *client, struct i2c_board_info *info);
    struct list_head ldrm_node;
};
#define to_i2c_driver(d) container_of(d, struct i2c_driver, driver)
static inline void *i2c_get_adapdata(const struct i2c_adapter *a) { return dev_get_drvdata(&a->dev); }
static inline void i2c_set_adapdata(struct i2c_adapter *a, void *data) { dev_set_drvdata(&a->dev, data); }
static inline void *i2c_get_clientdata(const struct i2c_client *c) { return dev_get_drvdata(&c->dev); }
static inline void i2c_set_clientdata(struct i2c_client *c, void *data) { dev_set_drvdata(&c->dev, data); }
static inline bool i2c_client_has_driver(struct i2c_client *c)
{
    /* linux/err.h itself includes this service header through linux/types.h. */
    return c && (uintptr_t)c < (uintptr_t)-4095 && c->dev.driver;
}
#define I2C_AQ_NO_CLK_STRETCH (1 << 4)
#define I2C_AQ_NO_ZERO_LEN (I2C_AQ_NO_ZERO_LEN_READ | I2C_AQ_NO_ZERO_LEN_WRITE)
#define I2C_AQ_NO_ZERO_LEN_READ (1 << 5)
#define I2C_AQ_NO_ZERO_LEN_WRITE (1 << 6)
struct i2c_adapter_quirks { u64 flags; int max_num_msgs; u16 max_write_len, max_read_len, max_comb_1st_msg_len,
                            max_comb_2nd_msg_len; };
static inline u8 i2c_8bit_addr_from_msg(const struct i2c_msg *msg)
{ return (u8)((msg->addr << 1) | (msg->flags & I2C_M_RD ? 1 : 0)); }
int i2c_transfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num);
int __i2c_transfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num);
int i2c_add_adapter(struct i2c_adapter *adap);
int i2c_add_numbered_adapter(struct i2c_adapter *adap);
void i2c_del_adapter(struct i2c_adapter *adap);
void i2c_lock_bus(struct i2c_adapter *adap, unsigned int flags);
int i2c_trylock_bus(struct i2c_adapter *adap, unsigned int flags);
void i2c_unlock_bus(struct i2c_adapter *adap, unsigned int flags);
static inline u32 i2c_get_functionality(struct i2c_adapter *a) { return a->algo->functionality(a); }
static inline int i2c_check_functionality(struct i2c_adapter *a, u32 func) { return (func & i2c_get_functionality(a)) == func; }
struct i2c_client *i2c_new_client_device(struct i2c_adapter *a, struct i2c_board_info const *info);
void i2c_unregister_device(struct i2c_client *c);
int i2c_register_driver(struct module *owner, struct i2c_driver *driver);
void i2c_del_driver(struct i2c_driver *driver);
#define i2c_add_driver(d) i2c_register_driver(THIS_MODULE, d)
static inline int i2c_master_send(const struct i2c_client *c, const char *buf, int count)
{
    struct i2c_msg m = { .addr = c->addr, .flags = c->flags & I2C_M_TEN, .len = (u16)count, .buf = (u8 *)buf };
    int r = i2c_transfer(c->adapter, &m, 1);
    return r == 1 ? count : (r < 0 ? r : -EIO);
}
static inline int i2c_master_recv(const struct i2c_client *c, char *buf, int count)
{
    struct i2c_msg m = { .addr = c->addr, .flags = (u16)((c->flags & I2C_M_TEN) | I2C_M_RD), .len = (u16)count,
                         .buf = (u8 *)buf };
    int r = i2c_transfer(c->adapter, &m, 1);
    return r == 1 ? count : (r < 0 ? r : -EIO);
}
/* vga_switcheroo: no switcheroo client (CONFIG_VGA_SWITCHEROO off; the
 * vendored header's stubs). */
#endif
