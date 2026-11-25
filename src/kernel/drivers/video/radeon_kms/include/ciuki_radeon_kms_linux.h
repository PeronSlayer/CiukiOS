/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: the Linux kernel services that the unmodified Linux
 * stable v6.1.100 radeon KMS units (third_party/linux-radeon-6.1.100:
 * r100.c, r200.c, r300.c, r420.c, radeon_asic.c, radeon_ring.c, radeon_ib.c,
 * radeon_fence.c, radeon_sa.c, radeon_semaphore.c, radeon_sync.c,
 * radeon_cs.c and the headers they include) need. Every <linux/...>,
 * <drm/...>, <asm/...> and <trace/...> header those files include resolves
 * to a one-line header of this directory that includes this file, except
 * the vendored upstream headers drm/radeon_drm.h (uapi), drm/drm_fixed.h and
 * drm/drm_pciids.h (include paths of build.py).
 *
 * Family-local until fx-gpuplat publishes the shared Linux DRM/TTM/GEM
 * services (docs/design/gpu-platform-complete.md); names, types and
 * semantics follow Linux v6.1.100 so that the switch is an include-path
 * change. Implemented here (inline) or by ../port.c: memory, logging,
 * register access (the owner's lent mapping), firmware, copies, time,
 * waits, locks, work items, kref/list/atomic helpers. Declared only (the
 * shared TTM/GEM/dma-fence/dma-resv services; round 1's host tests link a
 * test double): ttm_*, drm_gem_*, dma_fence_* bodies, dma_resv_*,
 * radeon_bo_* of radeon_object.c. No PCI discovery, interrupt line, user
 * mapping or mode setting is provided. Freestanding: compiler headers only.
 * Differences from Linux are stated next to each item and in
 * docs/design/f7-family-radeon-r300.md section 3.2. */
#ifndef CIUKI_RADEON_KMS_LINUX_H
#define CIUKI_RADEON_KMS_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>

/* ---- linux/types.h, linux/compiler.h ------------------------------------- */
/* Linux's own fixed-width names (include/linux/types.h over
 * asm-generic/int-ll64.h): uint64_t is unsigned long long on every target,
 * so the host tier (x86-64) sees the same types as the i686 kernel. No
 * <stdint.h>: its uint64_t is unsigned long on x86-64. */
typedef unsigned char uint8_t; typedef unsigned short uint16_t; typedef unsigned int uint32_t; typedef unsigned long long uint64_t;
typedef signed char int8_t; typedef short int16_t; typedef int int32_t; typedef long long int64_t;
typedef unsigned long uintptr_t; typedef long intptr_t;
#define UINT8_MAX 0xff
#define UINT16_MAX 0xffff
#define UINT32_MAX 0xffffffffU
#define UINT64_MAX 0xffffffffffffffffULL
#define INT32_MAX 0x7fffffff
#define INT64_MAX 0x7fffffffffffffffLL
#ifndef SIZE_MAX
#define SIZE_MAX (~(size_t)0)
#endif
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef u16 __le16; typedef u32 __le32; typedef u64 __le64; typedef u16 __be16; typedef u32 __be32; typedef u64 __be64;
typedef u64 dma_addr_t;   /* CONFIG_ARCH_DMA_ADDR_T_64BIT=n on i686; u64 keeps the host tier exact too */
typedef u64 phys_addr_t;
typedef u64 resource_size_t;
typedef long long loff_t;
typedef unsigned int gfp_t;
typedef unsigned int fmode_t;
typedef int pid_t;
typedef unsigned short umode_t;
typedef long ssize_t_k;
#define ssize_t ssize_t_k
typedef unsigned long pgoff_t;
typedef s64 ktime_t;
typedef unsigned int vm_fault_t;
typedef int irqreturn_t;
#define IRQ_NONE 0
#define IRQ_HANDLED 1
/* linux/interrupt.h: round 1 installs no interrupt line (decision D5);
 * request_irq is refused by ../excluded.c, so rdev->irq.installed stays
 * false and the fence waits poll (radeon_irq_kms.c's own no-IRQ paths). */
#define IRQF_SHARED 0x80
#define IRQ_NOTCONNECTED (1U << 31)
typedef irqreturn_t (*irq_handler_t)(int, void *);
int request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev);
void free_irq(unsigned int irq, void *dev);
#define __iomem
#define __user
#define __force
#define __rcu
#define __init
#define __exit
#define __must_check
#undef __always_inline
#define __always_inline inline __attribute__((always_inline))
#define noinline __attribute__((noinline))
#define __maybe_unused __attribute__((unused))
#define __printf(a, b) __attribute__((format(printf, a, b)))
#define __packed __attribute__((packed))
#define __aligned(x) __attribute__((aligned(x)))
#define fallthrough __attribute__((fallthrough))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v) (*(volatile __typeof__(x) *)&(x) = (v))
#define barrier() __asm__ __volatile__("" ::: "memory")
#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define rmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define wmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define smp_mb() mb()
#define smp_rmb() rmb()
#define smp_wmb() wmb()
#define mmiowb() wmb()
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234 /* i686 and x86-64 host tier */
#endif
#define IS_ENABLED(option) 0 /* CONFIG_AGP, CONFIG_ACPI, CONFIG_DEBUG_FS, CONFIG_MMU_NOTIFIER: not built (section 3.2) */
#define BITS_PER_LONG (sizeof(long) * 8)
#define __stringify_1(x...) #x
#define __stringify(x...) __stringify_1(x)
#define BUILD_BUG_ON(c) _Static_assert(!(c), "BUILD_BUG_ON")
#define __same_type(a, b) __builtin_types_compatible_p(__typeof__(a), __typeof__(b))

/* ---- errno (Linux numbering, which CiukiOS's kernel errno set shares) ----- */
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
#define ENOSPC 28
#define ERANGE 34
#define EDEADLK 35
#define ENOTTY 25
#define EMULTIHOP 72
#define ENOSYS 38
#define ENODATA 61
#define ETIME 62
#define EOPNOTSUPP 95
#define ETIMEDOUT 110
#define EALREADY 114
#define ECANCELED 125
#define ERESTARTSYS 512
#define ENOTSUPP 524
#define ENOTCONN 107
#define EPROBE_DEFER 517
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) ((uintptr_t)(void *)(x) >= (uintptr_t)-MAX_ERRNO)
static inline bool IS_ERR(const void *p) { return IS_ERR_VALUE(p); }
static inline bool IS_ERR_OR_NULL(const void *p) { return !p || IS_ERR_VALUE(p); }
static inline long PTR_ERR(const void *p) { return (long)(intptr_t)p; }
static inline void *ERR_PTR(long e) { return (void *)(intptr_t)e; }
#define ERR_CAST(p) ((void *)(p))

/* ---- linux/kernel.h, math ---------------------------------------------- */
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define container_of(ptr, type, member) ((type *)(void *)((char *)(ptr) - offsetof(type, member)))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min3(a, b, c) min(min(a, b), c)
#define max3(a, b, c) max(max(a, b), c)
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define clamp_t(t, v, lo, hi) min_t(t, max_t(t, v, lo), hi)
#define swap(a, b) do { __typeof__(a) __t = (a); (a) = (b); (b) = __t; } while (0)
#define abs(x) ((x) < 0 ? -(x) : (x))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define DIV_ROUND_UP_ULL(n, d) ((u64)(((u64)(n) + (d) - 1) / (d)))
#define DIV_ROUND_CLOSEST(x, d) (((x) + ((d) / 2)) / (d))
#define ALIGN(x, a) (((x) + ((__typeof__(x))(a) - 1)) & ~((__typeof__(x))(a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((__typeof__(x))(a) - 1))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define rounddown(x, y) ((x) - ((x) % (y)))
#define round_up(x, y) ((((x) - 1) | ((__typeof__(x))((y) - 1))) + 1)
#define round_down(x, y) ((x) & ~((__typeof__(x))((y) - 1)))
#define BIT(n) (1UL << (n))
#define BIT_ULL(n) (1ULL << (n))
#define BITS_TO_LONGS(n) DIV_ROUND_UP(n, BITS_PER_LONG)
#define DECLARE_BITMAP(name, bits) unsigned long name[BITS_TO_LONGS(bits)]
#define GENMASK(h, l) (((~0UL) - (1UL << (l)) + 1) & (~0UL >> (BITS_PER_LONG - 1 - (h))))
#define upper_32_bits(n) ((u32)(((u64)(n)) >> 32))
#define lower_32_bits(n) ((u32)((n) & 0xffffffff))
#define U32_MAX ((u32)~0U)
#define S32_MAX ((s32)(U32_MAX >> 1))
#define U64_MAX ((u64)~0ULL)
#define S64_MAX ((s64)(U64_MAX >> 1))
#define MAX_SCHEDULE_TIMEOUT LONG_MAX
static inline bool is_power_of_2(unsigned long n) { return n && !(n & (n - 1)); }
static inline int fls(unsigned int x) { return x ? 32 - __builtin_clz(x) : 0; }
static inline int fls64(u64 x) { return x ? 64 - __builtin_clzll(x) : 0; }
static inline unsigned long __ffs(unsigned long x) { return (unsigned long)__builtin_ctzl(x); }
static inline int ffs(int x) { return __builtin_ffs(x); }
static inline int ilog2_u64(u64 n) { return fls64(n) - 1; }
#define ilog2(n) ilog2_u64((u64)(n))
static inline unsigned long roundup_pow_of_two(unsigned long n) { return n <= 1 ? 1 : 1UL << fls64((u64)n - 1); }
static inline unsigned long order_base_2(unsigned long n) { return n <= 1 ? 0 : (unsigned long)fls64((u64)n - 1); }
static inline u64 div_u64_rem(u64 dividend, u32 divisor, u32 *remainder)
{ *remainder = (u32)(dividend % divisor); return dividend / divisor; }
static inline u64 div_u64(u64 dividend, u32 divisor) { return dividend / divisor; }
static inline s64 div_s64(s64 dividend, s32 divisor) { return dividend / divisor; }
static inline u64 div64_u64(u64 dividend, u64 divisor) { return dividend / divisor; }
static inline s64 div64_s64(s64 dividend, s64 divisor) { return dividend / divisor; }
static inline u64 div64_u64_rem(u64 dividend, u64 divisor, u64 *remainder) { *remainder = dividend % divisor; return dividend / divisor; }
static inline u64 mul_u32_u32(u32 a, u32 b) { return (u64)a * b; }
#define do_div(n, base) ({ u32 __base = (base); u32 __rem = (u32)((u64)(n) % __base); (n) = (u64)(n) / __base; __rem; })
static inline size_t array_size(size_t a, size_t b) { return b && a > SIZE_MAX / b ? SIZE_MAX : a * b; }
static inline size_t size_mul(size_t a, size_t b) { return array_size(a, b); }
#define struct_size(p, member, n) (sizeof(*(p)) + array_size(n, sizeof(*(p)->member)))
#define hweight32(x) __builtin_popcount(x)
#define hweight8(x) __builtin_popcount((u8)(x))

/* ---- byte order -------------------------------------------------------- */
#define cpu_to_le16(v) ((u16)(v))
#define le16_to_cpu(v) ((u16)(v))
#define cpu_to_le32(v) ((u32)(v))
#define le32_to_cpu(v) ((u32)(v))
#define cpu_to_le64(v) ((u64)(v))
#define le64_to_cpu(v) ((u64)(v))
#define le16_to_cpup(p) (*(const u16 *)(p))
#define le32_to_cpup(p) (*(const u32 *)(p))
#define be32_to_cpu(v) __builtin_bswap32(v)
#define cpu_to_be32(v) __builtin_bswap32(v)
static inline u32 be32_to_cpup(const __be32 *p)
{
    const u8 *v = (const void *)p;
    return (u32)v[0] << 24 | (u32)v[1] << 16 | (u32)v[2] << 8 | v[3];
}
static inline u16 get_unaligned_le16(const void *p) { const u8 *b = p; return (u16)(b[0] | b[1] << 8); }
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24; }

/* ---- platform services (../port.c) ------------------------------------- */
/* Log levels: 0 error, 1 warning, 2 info, 3 debug. */
void ciuki_radeon_kms_log(int level, const char *fmt, ...) __printf(2, 3);
/* An upstream BUG/BUG_ON/WARN: never halts; records and quarantines the 3D
 * service (design section 5). */
void ciuki_radeon_kms_bug(const char *file, int line);
void *ciuki_radeon_kms_alloc(size_t bytes, bool zero);
void ciuki_radeon_kms_free(const void *p);
u32 ciuki_radeon_kms_readl(const volatile void *addr);
void ciuki_radeon_kms_writel(u32 value, volatile void *addr);
u8 ciuki_radeon_kms_readb(const volatile void *addr);
void ciuki_radeon_kms_writeb(u8 value, volatile void *addr);
void ciuki_radeon_kms_udelay(unsigned long us);
u64 ciuki_radeon_kms_now_us(void);
/* Copies from/to the caller of the current ioctl (the transport's
 * drm_user_copy); returns the bytes NOT copied, as Linux. */
unsigned long ciuki_radeon_kms_copy_from_user(void *to, const void __user *from, unsigned long n);
unsigned long ciuki_radeon_kms_copy_to_user(void __user *to, const void *from, unsigned long n);
/* One scheduler tick of a wait whose condition the caller re-evaluates;
 * returns non-zero when the wait must end (signal/teardown). */
int ciuki_radeon_kms_wait_tick(void);
/* Pinned, coherent, physically contiguous pages below 1 GiB (the GART
 * table, the dummy page, the writeback page); *bus is the bus address. */
void *ciuki_radeon_kms_dma_alloc(size_t bytes, dma_addr_t *bus);
void ciuki_radeon_kms_dma_free(void *cpu, size_t bytes, dma_addr_t bus);
/* The register BAR the owner lends (no second mapping); NULL otherwise. */
void __iomem *ciuki_radeon_kms_ioremap(resource_size_t base, unsigned long size);
void ciuki_radeon_kms_iounmap(volatile void __iomem *addr);

/* ---- printk, dev_*, WARN/BUG ------------------------------------------- */
#define KERN_ERR ""
#define KERN_WARNING ""
#define KERN_INFO ""
#define KERN_DEBUG ""
#define KERN_CONT ""
#define printk(fmt, ...) ciuki_radeon_kms_log(2, fmt, ##__VA_ARGS__)
#define pr_err(fmt, ...) ciuki_radeon_kms_log(0, fmt, ##__VA_ARGS__)
#define pr_warn(fmt, ...) ciuki_radeon_kms_log(1, fmt, ##__VA_ARGS__)
#define pr_info(fmt, ...) ciuki_radeon_kms_log(2, fmt, ##__VA_ARGS__)
#define pr_debug(fmt, ...) ciuki_radeon_kms_log(3, fmt, ##__VA_ARGS__)
#define pr_cont(fmt, ...) ciuki_radeon_kms_log(3, fmt, ##__VA_ARGS__)
#define dev_err(dev, fmt, ...) ((void)(dev), ciuki_radeon_kms_log(0, fmt, ##__VA_ARGS__))
#define dev_warn(dev, fmt, ...) ((void)(dev), ciuki_radeon_kms_log(1, fmt, ##__VA_ARGS__))
#define dev_info(dev, fmt, ...) ((void)(dev), ciuki_radeon_kms_log(2, fmt, ##__VA_ARGS__))
#define dev_dbg(dev, fmt, ...) ((void)(dev), ciuki_radeon_kms_log(3, fmt, ##__VA_ARGS__))
#define dev_err_once dev_err
#define dev_warn_once dev_warn
#define DRM_ERROR(fmt, ...) ciuki_radeon_kms_log(0, fmt, ##__VA_ARGS__)
#define DRM_INFO(fmt, ...) ciuki_radeon_kms_log(2, fmt, ##__VA_ARGS__)
#define DRM_DEBUG(fmt, ...) ciuki_radeon_kms_log(3, fmt, ##__VA_ARGS__)
#define DRM_DEBUG_KMS(fmt, ...) ciuki_radeon_kms_log(3, fmt, ##__VA_ARGS__)
#define DRM_DEBUG_VBL(fmt, ...) ciuki_radeon_kms_log(3, fmt, ##__VA_ARGS__)
#define DRM_DEBUG_DRIVER(fmt, ...) ciuki_radeon_kms_log(3, fmt, ##__VA_ARGS__)
#define DRM_DEV_ERROR(dev, fmt, ...) dev_err(dev, fmt, ##__VA_ARGS__)
#define DRM_WARN(fmt, ...) ciuki_radeon_kms_log(1, fmt, ##__VA_ARGS__)
#define DRM_NOTE(fmt, ...) ciuki_radeon_kms_log(2, fmt, ##__VA_ARGS__)
#define DRM_ERROR_RATELIMITED DRM_ERROR
#define DRM_DEBUG_DRIVER_RATELIMITED DRM_DEBUG
#define BUG() ciuki_radeon_kms_bug(__FILE__, __LINE__)
#define BUG_ON(c) do { if (unlikely(c)) ciuki_radeon_kms_bug(__FILE__, __LINE__); } while (0)
#define WARN_ON(c) ({ bool __w = !!(c); if (unlikely(__w)) ciuki_radeon_kms_bug(__FILE__, __LINE__); __w; })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define WARN(c, fmt, ...) ({ bool __w = !!(c); if (unlikely(__w)) { ciuki_radeon_kms_log(1, fmt, ##__VA_ARGS__); ciuki_radeon_kms_bug(__FILE__, __LINE__); } __w; })
#define WARN_ONCE WARN
#define might_sleep() ((void)0)
#define lockdep_assert_held(l) ((void)(l))

/* ---- slab, vmalloc, string ---------------------------------------------- */
#define GFP_KERNEL 0u
#define GFP_ATOMIC 1u
#define GFP_NOWAIT 2u
#define __GFP_NOWARN 0u
#define __GFP_ZERO 8u
static inline void *kmalloc(size_t n, gfp_t f) { return ciuki_radeon_kms_alloc(n, (f & __GFP_ZERO) != 0); }
static inline void *kzalloc(size_t n, gfp_t f) { (void)f; return ciuki_radeon_kms_alloc(n, true); }
static inline void *kcalloc(size_t n, size_t s, gfp_t f)
{ (void)f; return s && n > SIZE_MAX / s ? NULL : ciuki_radeon_kms_alloc(n * s, true); }
static inline void *kmalloc_array(size_t n, size_t s, gfp_t f)
{ (void)f; return s && n > SIZE_MAX / s ? NULL : ciuki_radeon_kms_alloc(n * s, false); }
static inline void *kvmalloc_array(size_t n, size_t s, gfp_t f) { return kmalloc_array(n, s, f); }
static inline void *kvmalloc(size_t n, gfp_t f) { return kmalloc(n, f); }
static inline void *kvzalloc(size_t n, gfp_t f) { return kzalloc(n, f); }
static inline void *kvcalloc(size_t n, size_t s, gfp_t f) { return kcalloc(n, s, f); }
static inline void *vmalloc(unsigned long n) { return ciuki_radeon_kms_alloc(n, false); }
static inline void *vzalloc(unsigned long n) { return ciuki_radeon_kms_alloc(n, true); }
static inline void kfree(const void *p) { ciuki_radeon_kms_free(p); }
static inline void kvfree(const void *p) { ciuki_radeon_kms_free(p); }
static inline void vfree(const void *p) { ciuki_radeon_kms_free(p); }
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
int snprintf(char *, size_t, const char *, ...) __printf(3, 4);
int sprintf(char *, const char *, ...) __printf(2, 3);
size_t strscpy(char *, const char *, size_t);
/* lib/string.c strlcpy: copies at most size-1 bytes, always terminates,
 * returns strlen(src). */
static inline size_t strlcpy(char *dest, const char *src, size_t size)
{
    size_t ret = strlen(src);
    if (size) { size_t len = ret >= size ? size - 1 : ret; memcpy(dest, src, len); dest[len] = '\0'; }
    return ret;
}
static inline void memset_io(volatile void *p, int c, size_t n) { memset((void *)(uintptr_t)p, c, n); }
static inline void memcpy_toio(volatile void *d, const void *s, size_t n) { memcpy((void *)(uintptr_t)d, s, n); }
static inline void memcpy_fromio(void *d, const volatile void *s, size_t n) { memcpy(d, (const void *)(uintptr_t)s, n); }
#define PAGE_SIZE 4096UL
#define PAGE_SHIFT 12
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PAGE_ALIGN(x) ALIGN(x, PAGE_SIZE)
#define PFN_UP(x) (((x) + PAGE_SIZE - 1) >> PAGE_SHIFT)
#define offset_in_page(p) ((unsigned long)(uintptr_t)(p) & ~PAGE_MASK)

/* ---- linux/list.h ------------------------------------------------------ */
struct list_head { struct list_head *next, *prev; };
struct hlist_head { struct hlist_node *first; };
struct hlist_node { struct hlist_node *next, **pprev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l; l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; prev->next = n; }
static inline void list_add(struct list_head *n, struct list_head *h) { __list_add(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { __list_add(n, h->prev, h); }
static inline void __list_del(struct list_head *prev, struct list_head *next) { next->prev = prev; prev->next = next; }
static inline void list_del(struct list_head *e) { __list_del(e->prev, e->next); e->next = e->prev = NULL; }
static inline void list_del_init(struct list_head *e) { __list_del(e->prev, e->next); INIT_LIST_HEAD(e); }
static inline void list_replace(struct list_head *old, struct list_head *new)
{ new->next = old->next; new->next->prev = new; new->prev = old->prev; new->prev->next = new; }
#define list_for_each_entry_continue_reverse(pos, head, member) \
    for (pos = list_prev_entry(pos, member); &pos->member != (head); pos = list_prev_entry(pos, member))
static inline void list_move_tail(struct list_head *e, struct list_head *h) { __list_del(e->prev, e->next); list_add_tail(e, h); }
static inline void list_move(struct list_head *e, struct list_head *h) { __list_del(e->prev, e->next); list_add(e, h); }
static inline int list_empty(const struct list_head *h) { return READ_ONCE(h->next) == h; }
static inline int list_is_last(const struct list_head *l, const struct list_head *h) { return l->next == h; }
static inline void __list_splice(const struct list_head *list, struct list_head *prev, struct list_head *next)
{
    struct list_head *first = list->next, *last = list->prev;
    first->prev = prev; prev->next = first; last->next = next; next->prev = last;
}
static inline void list_splice(const struct list_head *l, struct list_head *h) { if (!list_empty(l)) __list_splice(l, h, h->next); }
static inline void list_splice_tail(struct list_head *l, struct list_head *h) { if (!list_empty(l)) __list_splice(l, h->prev, h); }
static inline void list_splice_init(struct list_head *l, struct list_head *h) { if (!list_empty(l)) { __list_splice(l, h, h->next); INIT_LIST_HEAD(l); } }
static inline void list_splice_tail_init(struct list_head *l, struct list_head *h) { if (!list_empty(l)) { __list_splice(l, h->prev, h); INIT_LIST_HEAD(l); } }
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_last_entry(ptr, type, member) list_entry((ptr)->prev, type, member)
#define list_first_entry_or_null(ptr, type, member) (list_empty(ptr) ? NULL : list_first_entry(ptr, type, member))
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_prev_entry(pos, member) list_entry((pos)->member.prev, __typeof__(*(pos)), member)
#define list_entry_is_head(pos, head, member) (&(pos)->member == (head))
#define list_for_each(pos, head) for ((pos) = (head)->next; (pos) != (head); (pos) = (pos)->next)
#define list_for_each_safe(pos, n, head) for ((pos) = (head)->next, (n) = (pos)->next; (pos) != (head); (pos) = (n), (n) = (pos)->next)
#define list_for_each_entry(pos, head, member) \
    for ((pos) = list_first_entry(head, __typeof__(*(pos)), member); !list_entry_is_head(pos, head, member); \
         (pos) = list_next_entry(pos, member))
#define list_for_each_entry_reverse(pos, head, member) \
    for ((pos) = list_last_entry(head, __typeof__(*(pos)), member); !list_entry_is_head(pos, head, member); \
         (pos) = list_prev_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for ((pos) = list_first_entry(head, __typeof__(*(pos)), member), (n) = list_next_entry(pos, member); \
         !list_entry_is_head(pos, head, member); (pos) = (n), (n) = list_next_entry(n, member))
#define list_for_each_entry_safe_from(pos, n, head, member) \
    for ((n) = list_next_entry(pos, member); !list_entry_is_head(pos, head, member); \
         (pos) = (n), (n) = list_next_entry(n, member))
#define list_for_each_entry_continue(pos, head, member) \
    for ((pos) = list_next_entry(pos, member); !list_entry_is_head(pos, head, member); (pos) = list_next_entry(pos, member))
#define list_for_each_entry_from(pos, head, member) \
    for (; !list_entry_is_head(pos, head, member); (pos) = list_next_entry(pos, member))
#define list_prepare_entry(pos, head, member) ((pos) ? : list_entry(head, __typeof__(*(pos)), member))
/* linux/list_sort.h (lib/list_sort.c semantics: stable merge sort); ../port.c */
typedef int (*list_cmp_func_t)(void *, const struct list_head *, const struct list_head *);
void list_sort(void *priv, struct list_head *head, list_cmp_func_t cmp);
#define INIT_HLIST_HEAD(h) ((h)->first = NULL)
static inline void INIT_HLIST_NODE(struct hlist_node *n) { n->next = NULL; n->pprev = NULL; }
static inline void hlist_add_head(struct hlist_node *n, struct hlist_head *h)
{ struct hlist_node *f = h->first; n->next = f; if (f) f->pprev = &n->next; h->first = n; n->pprev = &h->first; }
static inline void hlist_del(struct hlist_node *n)
{ struct hlist_node *next = n->next, **pprev = n->pprev; *pprev = next; if (next) next->pprev = pprev; n->next = NULL; n->pprev = NULL; }
static inline int hlist_unhashed(const struct hlist_node *h) { return !h->pprev; }
static inline void hlist_del_init(struct hlist_node *n) { if (!hlist_unhashed(n)) { hlist_del(n); INIT_HLIST_NODE(n); } }
#define hlist_entry(ptr, type, member) container_of(ptr, type, member)
#define hlist_entry_safe(ptr, type, member) ({ __typeof__(ptr) ____p = (ptr); ____p ? hlist_entry(____p, type, member) : NULL; })
#define hlist_for_each_entry(pos, head, member) \
    for ((pos) = hlist_entry_safe((head)->first, __typeof__(*(pos)), member); (pos); \
         (pos) = hlist_entry_safe((pos)->member.next, __typeof__(*(pos)), member))
#define hlist_for_each_entry_safe(pos, n, head, member) \
    for ((pos) = hlist_entry_safe((head)->first, __typeof__(*(pos)), member); \
         (pos) && ({ (n) = (pos)->member.next; 1; }); (pos) = hlist_entry_safe(n, __typeof__(*(pos)), member))
/* linux/hashtable.h */
#define DECLARE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)]
#define HASH_SIZE(name) (ARRAY_SIZE(name))
static inline u32 hash_64_generic(u64 val, unsigned int bits) { return (u32)((val * 0x61C8864680B583EBull) >> (64 - bits)); }
#define hash_min(val, bits) hash_64_generic((u64)(val), bits)
#define hash_init(table) do { for (unsigned __i = 0; __i < HASH_SIZE(table); __i++) INIT_HLIST_HEAD(&(table)[__i]); } while (0)
#define hash_add(table, node, key) hlist_add_head(node, &(table)[hash_min(key, ilog2(HASH_SIZE(table)))])
#define hash_del(node) hlist_del_init(node)
#define hash_for_each_possible(name, obj, member, key) hlist_for_each_entry(obj, &(name)[hash_min(key, ilog2(HASH_SIZE(name)))], member)

/* ---- atomics (single-processor kernel; GCC atomics keep them exact) ----- */
typedef struct { int counter; } atomic_t;
typedef struct { s64 __attribute__((aligned(8))) counter; } atomic64_t; /* as Linux i386 (asm/atomic64_32.h) */
typedef atomic_t atomic_long_t;
#define ATOMIC_INIT(i) { (i) }
#define ATOMIC64_INIT(i) { (i) }
static inline int atomic_read(const atomic_t *v) { return __atomic_load_n(&v->counter, __ATOMIC_SEQ_CST); }
static inline void atomic_set(atomic_t *v, int i) { __atomic_store_n(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline void atomic_inc(atomic_t *v) { __atomic_add_fetch(&v->counter, 1, __ATOMIC_SEQ_CST); }
static inline void atomic_dec(atomic_t *v) { __atomic_sub_fetch(&v->counter, 1, __ATOMIC_SEQ_CST); }
static inline int atomic_inc_return(atomic_t *v) { return __atomic_add_fetch(&v->counter, 1, __ATOMIC_SEQ_CST); }
static inline int atomic_dec_return(atomic_t *v) { return __atomic_sub_fetch(&v->counter, 1, __ATOMIC_SEQ_CST); }
static inline bool atomic_dec_and_test(atomic_t *v) { return atomic_dec_return(v) == 0; }
static inline void atomic_add(int i, atomic_t *v) { __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline void atomic_sub(int i, atomic_t *v) { __atomic_sub_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline int atomic_xchg(atomic_t *v, int n) { return __atomic_exchange_n(&v->counter, n, __ATOMIC_SEQ_CST); }
static inline int atomic_cmpxchg(atomic_t *v, int o, int n)
{ __atomic_compare_exchange_n(&v->counter, &o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return o; }
static inline s64 atomic64_read(const atomic64_t *v) { return __atomic_load_n(&v->counter, __ATOMIC_SEQ_CST); }
static inline void atomic64_set(atomic64_t *v, s64 i) { __atomic_store_n(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline void atomic64_add(s64 i, atomic64_t *v) { __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline s64 atomic64_add_return(s64 i, atomic64_t *v) { return __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline void atomic64_sub(s64 i, atomic64_t *v) { __atomic_sub_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
static inline s64 atomic64_xchg(atomic64_t *v, s64 n) { return __atomic_exchange_n(&v->counter, n, __ATOMIC_SEQ_CST); }
static inline s64 atomic64_cmpxchg(atomic64_t *v, s64 o, s64 n)
{ __atomic_compare_exchange_n(&v->counter, &o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return o; }
static inline void set_bit(long nr, volatile unsigned long *a) { __atomic_or_fetch(&a[nr / BITS_PER_LONG], 1UL << (nr % BITS_PER_LONG), __ATOMIC_SEQ_CST); }
static inline void clear_bit(long nr, volatile unsigned long *a) { __atomic_and_fetch(&a[nr / BITS_PER_LONG], ~(1UL << (nr % BITS_PER_LONG)), __ATOMIC_SEQ_CST); }
static inline bool test_bit(long nr, const volatile unsigned long *a) { return (a[nr / BITS_PER_LONG] >> (nr % BITS_PER_LONG)) & 1; }
static inline bool test_and_set_bit(long nr, volatile unsigned long *a)
{ unsigned long m = 1UL << (nr % BITS_PER_LONG); return (__atomic_fetch_or(&a[nr / BITS_PER_LONG], m, __ATOMIC_SEQ_CST) & m) != 0; }
static inline void __set_bit(long nr, volatile unsigned long *a) { a[nr / BITS_PER_LONG] |= 1UL << (nr % BITS_PER_LONG); }
static inline void __clear_bit(long nr, volatile unsigned long *a) { a[nr / BITS_PER_LONG] &= ~(1UL << (nr % BITS_PER_LONG)); }
static inline unsigned long find_first_zero_bit(const unsigned long *a, unsigned long size)
{ for (unsigned long i = 0; i < size; i++) if (!test_bit((long)i, a)) return i; return size; }
static inline unsigned long find_first_bit(const unsigned long *a, unsigned long size)
{ for (unsigned long i = 0; i < size; i++) if (test_bit((long)i, a)) return i; return size; }
#define cmpxchg(ptr, o, n) ({ __typeof__(*(ptr)) __o = (o); __atomic_compare_exchange_n(ptr, &__o, (n), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); __o; })
#define xchg(ptr, n) __atomic_exchange_n(ptr, (n), __ATOMIC_SEQ_CST)

/* ---- locks: one kernel thread at a time inside the module (the render3d
 * reservation and the owner section stand for the upstream exclusion);
 * the lock words record their holder so that misuse is caught by the host
 * tier. ---------------------------------------------------------------- */
typedef struct { int locked; } spinlock_t;
typedef struct { int locked; } rwlock_t;
struct mutex { int locked; };
struct rw_semaphore { int readers, writer; };
struct lock_class_key { int unused; };
struct ww_class { int unused; };
struct ww_acquire_ctx { int unused; };
struct ww_mutex { struct mutex base; struct ww_acquire_ctx *ctx; };
#define __SPIN_LOCK_UNLOCKED(n) { 0 }
#define DEFINE_SPINLOCK(n) spinlock_t n = { 0 }
#define DEFINE_MUTEX(n) struct mutex n = { 0 }
static inline void spin_lock_init(spinlock_t *l) { l->locked = 0; }
static inline void spin_lock(spinlock_t *l) { l->locked++; }
static inline void spin_unlock(spinlock_t *l) { l->locked--; }
#define spin_lock_irqsave(l, f) do { (f) = 0; spin_lock(l); } while (0)
#define spin_unlock_irqrestore(l, f) do { (void)(f); spin_unlock(l); } while (0)
#define spin_lock_irq(l) spin_lock(l)
#define spin_unlock_irq(l) spin_unlock(l)
#define spin_lock_bh(l) spin_lock(l)
#define spin_unlock_bh(l) spin_unlock(l)
static inline void mutex_init(struct mutex *m) { m->locked = 0; }
static inline void mutex_lock(struct mutex *m) { m->locked++; }
static inline int mutex_lock_interruptible(struct mutex *m) { m->locked++; return 0; }
static inline int mutex_trylock(struct mutex *m) { if (m->locked) return 0; m->locked = 1; return 1; }
static inline void mutex_unlock(struct mutex *m) { m->locked--; }
static inline bool mutex_is_locked(struct mutex *m) { return m->locked != 0; }
static inline void mutex_destroy(struct mutex *m) { (void)m; }
static inline void init_rwsem(struct rw_semaphore *s) { s->readers = 0; s->writer = 0; }
static inline void down_read(struct rw_semaphore *s) { s->readers++; }
static inline int down_read_trylock(struct rw_semaphore *s) { if (s->writer) return 0; s->readers++; return 1; }
static inline void up_read(struct rw_semaphore *s) { s->readers--; }
static inline void down_write(struct rw_semaphore *s) { s->writer++; }
static inline int down_write_trylock(struct rw_semaphore *s) { if (s->writer || s->readers) return 0; s->writer = 1; return 1; }
static inline void up_write(struct rw_semaphore *s) { s->writer--; }
static inline void downgrade_write(struct rw_semaphore *s) { s->writer--; s->readers++; }

/* ---- time, delays, wait queues, scheduling ------------------------------ */
#define HZ 1000
#define jiffies ((unsigned long)(ciuki_radeon_kms_now_us() / 1000u))
#define jiffies_64 ((u64)(ciuki_radeon_kms_now_us() / 1000u))
static inline unsigned long msecs_to_jiffies(unsigned int m) { return m; }
static inline unsigned long usecs_to_jiffies(unsigned int u) { return (u + 999u) / 1000u; }
static inline unsigned int jiffies_to_msecs(unsigned long j) { return (unsigned int)j; }
static inline u64 jiffies_to_nsecs(unsigned long j) { return (u64)j * 1000000u; }
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_before_eq(a, b) time_after_eq(b, a)
#define time_after64(a, b) ((s64)((b) - (a)) < 0)
#define NSEC_PER_USEC 1000L
#define NSEC_PER_MSEC 1000000L
#define USEC_PER_SEC 1000000L
#define NSEC_PER_SEC 1000000000L
static inline ktime_t ktime_get(void) { return (ktime_t)ciuki_radeon_kms_now_us() * 1000; }
static inline ktime_t ktime_add_us(ktime_t t, u64 us) { return t + (ktime_t)us * 1000; }
static inline ktime_t ktime_add_ns(ktime_t t, u64 ns) { return t + (ktime_t)ns; }
static inline ktime_t ktime_sub(ktime_t a, ktime_t b) { return a - b; }
static inline s64 ktime_to_us(ktime_t t) { return t / 1000; }
static inline s64 ktime_to_ns(ktime_t t) { return t; }
static inline s64 ktime_us_delta(ktime_t a, ktime_t b) { return (a - b) / 1000; }
static inline bool ktime_after(ktime_t a, ktime_t b) { return a > b; }
static inline u64 ktime_get_ns(void) { return ciuki_radeon_kms_now_us() * 1000u; }
static inline ktime_t ns_to_ktime(u64 ns) { return (ktime_t)ns; }
static inline void udelay(unsigned long us) { ciuki_radeon_kms_udelay(us); }
static inline void ndelay(unsigned long ns) { ciuki_radeon_kms_udelay((ns + 999u) / 1000u); }
static inline void mdelay(unsigned long ms) { ciuki_radeon_kms_udelay(ms * 1000u); }
static inline void msleep(unsigned int ms) { ciuki_radeon_kms_udelay((unsigned long)ms * 1000u); }
static inline void usleep_range(unsigned long lo, unsigned long hi) { (void)hi; ciuki_radeon_kms_udelay(lo); }
/* kernel/time/timer.c schedule_timeout: sleep until woken or the timeout,
 * return the jiffies left. Here one scheduler tick (which delivers the
 * polled interrupt and due work, so a fence signalled meanwhile wakes the
 * waiter's condition), then the remaining time. */
static inline long schedule_timeout(long t)
{
    u64 start;
    unsigned long elapsed;
    if (t <= 0) return 0;
    start = ciuki_radeon_kms_now_us();
    (void)ciuki_radeon_kms_wait_tick();
    elapsed = (unsigned long)((ciuki_radeon_kms_now_us() - start) / 1000u);
    return t > (long)elapsed ? t - (long)elapsed : 0;
}
static inline long schedule_timeout_uninterruptible(long t) { return schedule_timeout(t); }
static inline void schedule(void) { (void)ciuki_radeon_kms_wait_tick(); }
static inline void cpu_relax(void) { barrier(); }
struct mm_struct { int unused; };
struct task_struct { int pid; struct mm_struct *mm; };
/* The caller of the current request; mm is NULL (no user mapping service). */
extern struct task_struct ciuki_radeon_kms_current;
#define current (&ciuki_radeon_kms_current)
static inline void mmap_read_lock(struct mm_struct *mm) { (void)mm; }
static inline void mmap_read_unlock(struct mm_struct *mm) { (void)mm; }
#define TASK_RUNNING 0
#define TASK_INTERRUPTIBLE 1
#define TASK_UNINTERRUPTIBLE 2
#define set_current_state(s) ((void)(s))
#define __set_current_state(s) ((void)(s))
static inline int signal_pending(struct task_struct *t) { (void)t; return 0; }
static inline int wake_up_process(struct task_struct *t) { (void)t; return 1; }
/* A wait queue is a condition the waiter re-evaluates (Linux allows
 * spurious re-evaluation): wait_event_* poll the upstream condition once a
 * scheduler tick until it holds or the upstream timeout expires; wake_up_*
 * run the queue's entries (round 2; round 1 only counted) (design section 3.2, decision D5). */
struct wait_queue_head { spinlock_t lock; struct list_head head; unsigned long wakes; };
typedef struct wait_queue_head wait_queue_head_t;
struct wait_queue_entry;
typedef int (*wait_queue_func_t)(struct wait_queue_entry *wq_entry, unsigned mode, int flags, void *key);
struct wait_queue_entry { unsigned int flags; void *private; wait_queue_func_t func; struct list_head entry; };
typedef struct wait_queue_entry wait_queue_entry_t;
static inline void add_wait_queue(wait_queue_head_t *q, wait_queue_entry_t *e) { list_add_tail(&e->entry, &q->head); }
static inline void remove_wait_queue(wait_queue_head_t *q, wait_queue_entry_t *e) { (void)q; list_del_init(&e->entry); }
static inline void __add_wait_queue(wait_queue_head_t *q, wait_queue_entry_t *e) { list_add(&e->entry, &q->head); }
static inline void __remove_wait_queue(wait_queue_head_t *q, wait_queue_entry_t *e) { (void)q; list_del_init(&e->entry); }
static inline void init_waitqueue_head(wait_queue_head_t *q) { q->lock.locked = 0; INIT_LIST_HEAD(&q->head); q->wakes = 0; }
#define TASK_NORMAL (TASK_INTERRUPTIBLE | TASK_UNINTERRUPTIBLE)
/* __wake_up_common (round 2): every entry's function runs, in ../port.c. */
void ciuki_radeon_kms_wake_up(wait_queue_head_t *q);
static inline void wake_up_all(wait_queue_head_t *q) { ciuki_radeon_kms_wake_up(q); }
static inline void wake_up(wait_queue_head_t *q) { ciuki_radeon_kms_wake_up(q); }
static inline void wake_up_all_locked(wait_queue_head_t *q) { ciuki_radeon_kms_wake_up(q); }
static inline void wake_up_interruptible(wait_queue_head_t *q) { ciuki_radeon_kms_wake_up(q); }
#define __ciuki_wait_event_timeout(cond, timeout, intr) ({                                     \
    long __left = (long)(timeout);                                                            \
    u64 __end = ciuki_radeon_kms_now_us() + (u64)__left * 1000u;                              \
    long __ret = 0;                                                                           \
    for (;;) {                                                                                \
        if (cond) { __ret = __left > 0 ? __left : 1; break; }                                 \
        u64 __now = ciuki_radeon_kms_now_us();                                                \
        if (__now >= __end) { __ret = (cond) ? 1 : 0; break; }                                \
        __left = (long)((__end - __now + 999u) / 1000u);                                      \
        if (ciuki_radeon_kms_wait_tick() && (intr)) { __ret = -ERESTARTSYS; break; }          \
    }                                                                                         \
    __ret; })
#define wait_event_timeout(wq, cond, timeout) ((void)(wq), __ciuki_wait_event_timeout(cond, timeout, 0))
#define wait_event_interruptible_timeout(wq, cond, timeout) ((void)(wq), __ciuki_wait_event_timeout(cond, timeout, 1))
#define wait_event(wq, cond) do { while (!(cond)) (void)ciuki_radeon_kms_wait_tick(); } while (0)
#define wait_event_interruptible(wq, cond) ({ int __r = 0; while (!(cond)) if (ciuki_radeon_kms_wait_tick()) { __r = -ERESTARTSYS; break; } __r; })
#define wait_event_interruptible_locked(wq, cond) wait_event_interruptible(wq, cond)

/* ---- work items: run by the owner's poll (../port.c); never in IRQ ------- */
struct work_struct;
typedef void (*work_func_t)(struct work_struct *);
struct work_struct { work_func_t func; int pending; };
struct timer_list { int unused; };
struct delayed_work { struct work_struct work; u64 due_us; struct timer_list timer; };
struct workqueue_struct { int unused; };
extern struct workqueue_struct *system_wq;
extern struct workqueue_struct *system_power_efficient_wq;
#define INIT_WORK(w, f) do { (w)->func = (f); (w)->pending = 0; } while (0)
#define INIT_DELAYED_WORK(w, f) do { INIT_WORK(&(w)->work, f); (w)->due_us = 0; } while (0)
static inline struct delayed_work *to_delayed_work(struct work_struct *w) { return container_of(w, struct delayed_work, work); }
bool schedule_work(struct work_struct *w);
bool schedule_delayed_work(struct delayed_work *w, unsigned long delay);
bool queue_delayed_work(struct workqueue_struct *q, struct delayed_work *w, unsigned long delay);
bool queue_work(struct workqueue_struct *q, struct work_struct *w);
bool cancel_delayed_work(struct delayed_work *w);
bool cancel_delayed_work_sync(struct delayed_work *w);
bool cancel_work_sync(struct work_struct *w);
void flush_work(struct work_struct *w);
static inline bool flush_delayed_work(struct delayed_work *w) { flush_work(&w->work); return true; }

/* ---- kref --------------------------------------------------------------- */
struct kref { atomic_t refcount; };
static inline void kref_init(struct kref *k) { atomic_set(&k->refcount, 1); }
static inline void kref_get(struct kref *k) { atomic_inc(&k->refcount); }
static inline unsigned int kref_read(const struct kref *k) { return (unsigned int)atomic_read(&k->refcount); }
static inline int kref_put(struct kref *k, void (*release)(struct kref *))
{ if (atomic_dec_and_test(&k->refcount)) { release(k); return 1; } return 0; }
static inline int kref_get_unless_zero(struct kref *k)
{ int v = atomic_read(&k->refcount); if (!v) return 0; atomic_inc(&k->refcount); return 1; }

/* ---- rbtree / interval tree (types only: radeon_vm.c is excluded) ------- */
struct rb_node { unsigned long __rb_parent_color; struct rb_node *rb_right, *rb_left; };
struct rb_root { struct rb_node *rb_node; };
struct rb_root_cached { struct rb_root rb_root; struct rb_node *rb_leftmost; };
#define RB_ROOT_CACHED ((struct rb_root_cached){ { NULL }, NULL })
struct interval_tree_node { struct rb_node rb; unsigned long start, last, __subtree_last; };

/* ---- firmware (FIRMWARE folder, ../port.c) ------------------------------ */
struct device;
struct firmware { size_t size; const u8 *data; void *priv; };
int request_firmware(const struct firmware **fw, const char *name, struct device *dev);
void release_firmware(const struct firmware *fw);
#define MODULE_FIRMWARE(n)

/* ---- module, params, export ------------------------------------------- */
#define EXPORT_SYMBOL(s)
#define EXPORT_SYMBOL_GPL(s)
#define MODULE_AUTHOR(s)
#define MODULE_DESCRIPTION(s)
#define MODULE_LICENSE(s)
#define MODULE_PARM_DESC(a, b)
#define module_param_named(n, v, t, p)
#define THIS_MODULE ((struct module *)0)
struct module;

/* ---- device, PCI (the owner's identity; no discovery) ------------------ */
struct dev_pm_ops {
    int (*suspend)(struct device *); int (*resume)(struct device *); int (*freeze)(struct device *);
    int (*thaw)(struct device *); int (*poweroff)(struct device *); int (*restore)(struct device *);
    int (*runtime_suspend)(struct device *); int (*runtime_resume)(struct device *); int (*runtime_idle)(struct device *);
};
struct dev_pm_domain { struct dev_pm_ops ops; };
struct device { void *driver_data; const char *init_name; };
static inline void *dev_get_drvdata(const struct device *d) { return d->driver_data; }
struct pci_bus { unsigned char number; struct pci_dev *self; };
struct pci_controller;
struct pci_dev {
    struct device dev;
    struct pci_bus *bus;
    unsigned int devfn;
    unsigned short vendor, device, subsystem_vendor, subsystem_device;
    u8 revision;
    unsigned int irq;
    unsigned int class;
    u64 dma_mask;
    resource_size_t resource_start[6], resource_len[6];
    bool msi_enabled, no_64bit_msi;
    phys_addr_t rom;     /* platform ROM copy (none: 0) */
    size_t romlen;
};
#define PCI_ANY_ID (~0u)
#define PCI_VENDOR_ID_ATI 0x1002
#define PCI_VENDOR_ID_APPLE 0x106b
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_CAP_ID_AGP 0x02
#define PCI_CAP_ID_EXP 0x10
#define PCI_DEVFN(s, f) ((((s) & 0x1f) << 3) | ((f) & 0x07))
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class, class_mask; unsigned long driver_data; };
static inline void *pci_get_drvdata(struct pci_dev *p) { return p->dev.driver_data; }
static inline void pci_set_drvdata(struct pci_dev *p, void *d) { p->dev.driver_data = d; }
static inline resource_size_t pci_resource_start(struct pci_dev *p, int bar) { return p->resource_start[bar]; }
static inline resource_size_t pci_resource_len(struct pci_dev *p, int bar) { return p->resource_len[bar]; }
void pci_set_master(struct pci_dev *p);
void pci_clear_master(struct pci_dev *p);
int pci_save_state(struct pci_dev *p);
void pci_restore_state(struct pci_dev *p);
int pci_find_capability(struct pci_dev *p, int cap);
int pci_read_config_byte(const struct pci_dev *p, int where, u8 *v);
int pci_read_config_word(const struct pci_dev *p, int where, u16 *v);
int pci_read_config_dword(const struct pci_dev *p, int where, u32 *v);
int pci_write_config_byte(const struct pci_dev *p, int where, u8 v);
int pci_write_config_word(const struct pci_dev *p, int where, u16 v);
int pci_write_config_dword(const struct pci_dev *p, int where, u32 v);
static inline int pci_is_pcie(struct pci_dev *p) { return pci_find_capability(p, PCI_CAP_ID_EXP) != 0; }
static inline int pci_domain_nr(struct pci_bus *b) { (void)b; return 0; }
#define to_pci_dev(d) container_of(d, struct pci_dev, dev)
#define DEVICE_COUNT_RESOURCE 6
#define IORESOURCE_IO 0x00000100
#define IORESOURCE_MEM 0x00000200
typedef int pci_power_t;
#define PCI_D0 ((pci_power_t)0)
#define PCI_D3hot ((pci_power_t)3)
unsigned long pci_resource_flags(struct pci_dev *p, int bar);
void __iomem *pci_iomap(struct pci_dev *p, int bar, unsigned long max);
void pci_iounmap(struct pci_dev *p, void __iomem *addr);
int pci_enable_device(struct pci_dev *p);
void pci_disable_device(struct pci_dev *p);
int pci_set_power_state(struct pci_dev *p, pci_power_t state);
static inline bool pci_is_thunderbolt_attached(struct pci_dev *p) { (void)p; return false; }
int dma_set_mask_and_coherent(struct device *d, u64 mask);
int pci_enable_msi(struct pci_dev *p);
void pci_disable_msi(struct pci_dev *p);
#define PCI_D3cold ((pci_power_t)4)
#define PCI_DEVICE_ID_ATI_RADEON_QY 0x5159
/* The expansion ROM image of the owner's function (pci_map_rom, the
 * platform's rom service: the legacy VGA shadow or the ROM BAR copy). */
void __iomem *pci_map_rom(struct pci_dev *pdev, size_t *size);
void pci_unmap_rom(struct pci_dev *pdev, void __iomem *rom);
#define MEMREMAP_WB 1
void *memremap(resource_size_t offset, size_t size, unsigned long flags);
void memunmap(void *addr);
/* Registration (replaced by the display registry, design section 3.2):
 * declared so radeon_drv.c compiles unchanged; module_init/module_exit do
 * not reference the functions, so the pci_driver path is never emitted. */
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *dev, const struct pci_device_id *id);
    void (*remove)(struct pci_dev *dev);
    void (*shutdown)(struct pci_dev *dev);
    struct { const struct dev_pm_ops *pm; } driver;
};
int pci_register_driver(struct pci_driver *drv);
void pci_unregister_driver(struct pci_driver *drv);
static inline void pci_ignore_hotplug(struct pci_dev *dev) { (void)dev; }
static inline bool vga_switcheroo_client_probe_defer(struct pci_dev *pdev) { (void)pdev; return false; }
static inline void mmu_notifier_synchronize(void) {}
#define MODULE_DEVICE_TABLE(type, name)
#define module_init(fn)
#define module_exit(fn)
/* linux/pm_runtime.h, linux/console.h: no runtime PM, no fbcon. */
static inline void pm_runtime_put_noidle(struct device *d) { (void)d; }
static inline void pm_runtime_get_noresume(struct device *d) { (void)d; }
static inline int pm_runtime_get_sync(struct device *d) { (void)d; return 0; }
static inline void pm_runtime_mark_last_busy(struct device *d) { (void)d; }
static inline int pm_runtime_put_autosuspend(struct device *d) { (void)d; return 0; }
static inline void pm_runtime_forbid(struct device *d) { (void)d; }
static inline void pm_runtime_allow(struct device *d) { (void)d; }
static inline void pm_runtime_use_autosuspend(struct device *d) { (void)d; }
static inline void pm_runtime_set_autosuspend_delay(struct device *d, int delay) { (void)d; (void)delay; }
static inline int pm_runtime_set_active(struct device *d) { (void)d; return 0; }
static inline void pm_runtime_enable(struct device *d) { (void)d; }
static inline void pm_runtime_disable(struct device *d) { (void)d; }
static inline int pm_runtime_autosuspend(struct device *d) { (void)d; return 0; }
#define DPM_FLAG_NO_DIRECT_COMPLETE (1u << 1)
static inline void dev_pm_set_driver_flags(struct device *d, u32 flags) { (void)d; (void)flags; }
static inline void console_lock(void) {}
static inline void console_unlock(void) {}

/* ---- MMIO (the owner's lent register mapping) -------------------------- */
static inline u32 readl(const volatile void __iomem *a) { return ciuki_radeon_kms_readl(a); }
static inline void writel(u32 v, volatile void __iomem *a) { ciuki_radeon_kms_writel(v, a); }
static inline u8 readb(const volatile void __iomem *a) { return ciuki_radeon_kms_readb(a); }
static inline void writeb(u8 v, volatile void __iomem *a) { ciuki_radeon_kms_writeb(v, a); }
static inline u32 ioread32(const volatile void __iomem *a) { return ciuki_radeon_kms_readl(a); }
static inline void iowrite32(u32 v, volatile void __iomem *a) { ciuki_radeon_kms_writel(v, a); }
static inline u32 readl_relaxed(const volatile void __iomem *a) { return ciuki_radeon_kms_readl(a); }
static inline void writel_relaxed(u32 v, volatile void __iomem *a) { ciuki_radeon_kms_writel(v, a); }

static inline void __iomem *ioremap(resource_size_t base, unsigned long size) { return ciuki_radeon_kms_ioremap(base, size); }
static inline void __iomem *ioremap_wc(resource_size_t base, unsigned long size) { return ciuki_radeon_kms_ioremap(base, size); }
static inline void iounmap(volatile void __iomem *a) { ciuki_radeon_kms_iounmap(a); }

/* ---- DMA pages (dma-mapping.h, gfp.h) ------------------------------------
 * A struct page here is one pinned coherent page of ../port.c. */
#define GFP_DMA32 0x10u
#define __GFP_DMA32 0x10u
enum dma_data_direction { DMA_BIDIRECTIONAL = 0, DMA_TO_DEVICE = 1, DMA_FROM_DEVICE = 2, DMA_NONE = 3 };
struct page { void *virtual; dma_addr_t bus; };
struct page *alloc_page(gfp_t f);
void __free_page(struct page *p);
static inline void *page_address(const struct page *p) { return p->virtual; }
static inline dma_addr_t dma_map_page(struct device *d, struct page *p, size_t off, size_t size, enum dma_data_direction dir)
{ (void)d; (void)size; (void)dir; return p->bus + off; }
static inline void dma_unmap_page(struct device *d, dma_addr_t a, size_t size, enum dma_data_direction dir)
{ (void)d; (void)a; (void)size; (void)dir; }
static inline int dma_mapping_error(struct device *d, dma_addr_t a) { (void)d; (void)a; return 0; }
static inline void *dma_alloc_coherent(struct device *d, size_t size, dma_addr_t *bus, gfp_t f)
{ (void)d; (void)f; return ciuki_radeon_kms_dma_alloc(size, bus); }
static inline void dma_free_coherent(struct device *d, size_t size, void *cpu, dma_addr_t bus)
{ (void)d; ciuki_radeon_kms_dma_free(cpu, size, bus); }
int dma_set_mask(struct device *d, u64 mask);
int dma_set_coherent_mask(struct device *d, u64 mask);
#define DMA_BIT_MASK(n) (((n) == 64) ? ~0ULL : ((1ULL << (n)) - 1))
/* EFI: the 1998-2004 baseline boots by BIOS only. */
#define EFI_BOOT 0
static inline bool efi_enabled(int feature) { (void)feature; return false; }

/* ---- memory types, MTRR/PAT (asm/io.h, asm/pgtable.h) ----------------------
 * The i686 kernel maps the lent BARs itself; no MTRR or PAT entry is added
 * by the module (arch_phys_wc_add returns 0: "no handle", as Linux without
 * MTRR support). */
typedef struct { unsigned long pgprot; } pgprot_t;
static inline int arch_phys_wc_add(unsigned long base, unsigned long size) { (void)base; (void)size; return 0; }
static inline void arch_phys_wc_del(int handle) { (void)handle; }
static inline int arch_io_reserve_memtype_wc(resource_size_t start, resource_size_t size) { (void)start; (void)size; return 0; }
static inline void arch_io_free_memtype_wc(resource_size_t start, resource_size_t size) { (void)start; (void)size; }
static inline bool dma_addressing_limited(struct device *dev) { (void)dev; return false; }

/* ---- userptr helpers (mm, scatterlists): the GEM_USERPTR path is refused
 * at dispatch (no MMU notifier, design section 3.2); these are declared so
 * radeon_ttm.c compiles unchanged and are bound to the not-admitted trap. */
#define FOLL_WRITE 0x01
#define FAULT_FLAG_RETRY_NOWAIT 0x04
struct scatterlist { unsigned long page_link; unsigned int offset, length; dma_addr_t dma_address; };
struct sg_table { struct scatterlist *sgl; unsigned int nents, orig_nents; };
struct sg_page_iter { struct scatterlist *sg; unsigned int sg_pgoffset, __nents; int __pg_advance; };
struct vm_area_struct;
struct vm_area_struct *find_vma(struct mm_struct *mm, unsigned long addr);
long get_user_pages(unsigned long start, unsigned long nr_pages, unsigned int gup_flags, struct page **pages,
                    struct vm_area_struct **vmas);
int sg_alloc_table_from_pages(struct sg_table *sgt, struct page **pages, unsigned int n_pages, unsigned int offset,
                              unsigned long size, gfp_t gfp_mask);
void sg_free_table(struct sg_table *table);
int dma_map_sgtable(struct device *dev, struct sg_table *sgt, enum dma_data_direction dir, unsigned long attrs);
void dma_unmap_sgtable(struct device *dev, struct sg_table *sgt, enum dma_data_direction dir, unsigned long attrs);
void release_pages(struct page **pages, int nr);
bool __sg_page_iter_next(struct sg_page_iter *piter);
void __sg_page_iter_start(struct sg_page_iter *piter, struct scatterlist *sglist, unsigned int nents, unsigned long pgoffset);
struct page *sg_page_iter_page(struct sg_page_iter *piter);
#define for_each_sgtable_page(sgt, piter, pgoffset) \
    for (__sg_page_iter_start((piter), (sgt)->sgl, (sgt)->orig_nents, pgoffset); __sg_page_iter_next(piter);)
int set_page_dirty(struct page *page);
void mark_page_accessed(struct page *page);
void put_page(struct page *page);
static inline unsigned long untagged_addr(unsigned long addr) { return addr; }
struct pid;
static inline int task_pid_nr(struct task_struct *t) { return t->pid; }

/* ---- uaccess ----------------------------------------------------------- */
static inline unsigned long copy_from_user(void *to, const void __user *from, unsigned long n)
{ return ciuki_radeon_kms_copy_from_user(to, from, n); }
static inline unsigned long copy_to_user(void __user *to, const void *from, unsigned long n)
{ return ciuki_radeon_kms_copy_to_user(to, from, n); }
#define u64_to_user_ptr(x) ((void __user *)(uintptr_t)(x))

/* ---- seq_file (debugfs is excluded; the show functions still compile) --- */
struct seq_file { void *private; };
void seq_printf(struct seq_file *m, const char *fmt, ...) __printf(2, 3);
void seq_puts(struct seq_file *m, const char *s);
#define DEFINE_SHOW_ATTRIBUTE(name) /* debugfs files are not created */
struct dentry;
struct inode;
struct file;
struct vm_area_struct;

/* ---- tracepoints: compiled out, as CONFIG_TRACEPOINTS=n --------------- */
#define TP_PROTO(args...) args
#define TP_ARGS(args...) args
#define TP_STRUCT__entry(args...)
#define TP_fast_assign(args...)
#define TP_printk(args...)
#define TRACE_EVENT(name, proto, args, tstruct, assign, print) static inline void trace_##name(proto) {}
#define DECLARE_EVENT_CLASS(name, proto, args, tstruct, assign, print)
#define DEFINE_EVENT(template, name, proto, args) static inline void trace_##name(proto) {}
#define CREATE_TRACE_POINTS_UNUSED

/* ---- AGP (types only: radeon.agpmode=-1, the v6.1.100 default) --------- */
struct agp_memory;
struct agp_bridge_data;
struct agp_version { u16 major, minor; };
struct agp_kern_info {
    struct agp_version version;
    struct pci_dev *device;
    int chipset;
    unsigned long mode;
    unsigned long aper_base;
    size_t aper_size;
    int max_memory, current_memory;
    bool cant_use_aperture;
    unsigned long page_mask;
    const void *vm_ops;
};

/* ---- i2c, backlight, misc device types the display paths embed ---------- */
struct i2c_adapter { struct device dev; void *algo_data; char name[48]; int class; };
struct i2c_algo_bit_data {
    void *data;
    void (*setsda)(void *, int);
    void (*setscl)(void *, int);
    int (*getsda)(void *);
    int (*getscl)(void *);
    int (*pre_xfer)(struct i2c_adapter *);
    void (*post_xfer)(struct i2c_adapter *);
    int udelay, timeout;
};
struct i2c_msg { u16 addr, flags, len; u8 *buf; };
struct i2c_client;
#define I2C_NAME_SIZE 20
struct i2c_board_info { char type[I2C_NAME_SIZE]; unsigned short flags; unsigned short addr; void *platform_data; int irq; };
struct i2c_client *i2c_new_client_device(struct i2c_adapter *adap, struct i2c_board_info const *info);
struct backlight_device;
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); struct notifier_block *next; int priority; };
struct mmu_interval_notifier;
struct page;
struct card_info;
/* linux/vgaarb.h, linux/vga_switcheroo.h: no VGA arbiter client and no
 * switcheroo (single legacy GPU per machine in the baseline); ../excluded.c */
#define VGA_RSRC_NONE 0x00
#define VGA_RSRC_LEGACY_IO 0x01
#define VGA_RSRC_LEGACY_MEM 0x02
#define VGA_RSRC_LEGACY_MASK (VGA_RSRC_LEGACY_IO | VGA_RSRC_LEGACY_MEM)
#define VGA_RSRC_NORMAL_IO 0x04
#define VGA_RSRC_NORMAL_MEM 0x08
enum vga_switcheroo_state { VGA_SWITCHEROO_OFF, VGA_SWITCHEROO_ON, VGA_SWITCHEROO_NOT_FOUND };
struct vga_switcheroo_client_ops {
    void (*set_gpu_state)(struct pci_dev *dev, enum vga_switcheroo_state);
    void (*reprobe)(struct pci_dev *dev);
    bool (*can_switch)(struct pci_dev *dev);
    void (*gpu_bound)(struct pci_dev *dev, int id);
};
int vga_client_register(struct pci_dev *pdev, unsigned int (*set_decode)(struct pci_dev *pdev, bool state));
static inline void vga_client_unregister(struct pci_dev *pdev) { (void)pdev; }
int vga_switcheroo_register_client(struct pci_dev *dev, const struct vga_switcheroo_client_ops *ops, bool driver_power_control);
void vga_switcheroo_unregister_client(struct pci_dev *dev);
int vga_switcheroo_init_domain_pm_ops(struct device *dev, struct dev_pm_domain *domain);
void vga_switcheroo_fini_domain_pm_ops(struct device *dev);
static inline bool vga_switcheroo_handler_flags(void) { return false; }
static inline int vga_switcheroo_process_delayed_switch(void) { return 0; }
static inline bool vga_default_device_unused(void) { return false; }
struct cs_section_def;
struct dma_buf;
struct dma_buf_attachment;

#include "ciuki_radeon_kms_drm.h"
#endif
