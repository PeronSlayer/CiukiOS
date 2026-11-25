/* SPDX-License-Identifier: MIT
 * fx-nv30 round 1: the Linux kernel services that the unmodified Linux
 * stable v6.1.100 nvkm and nvif units of the NV30/NV40 path call
 * (third_party/linux-nouveau-6.1.100, docs/design/f7-family-nvidia-nv30.md).
 * Every <linux/...>, <asm/...>, <acpi/...> and <soc/...> header those files
 * include resolves to a one-line header in this directory that includes this
 * file; only lib/rbtree.c and include/linux/rbtree*.h are the vendored
 * upstream files. Semantics follow Linux v6.1; every difference is stated
 * next to the item and in the design document.
 *
 * Scope: this is the nvkm/nvif subset only. The DRM core, TTM, GEM,
 * dma-fence, KMS and i2c services belong to the shared GPU platform
 * (docs/design/gpu-platform-complete.md, lane fx-gpuplat); when that lane
 * publishes its Linux 6.1 service headers this file is rebased onto them
 * instead of growing a second copy.
 *
 * Execution model (as the Linux v3.3 port, nv2d/mesa): one port operation
 * runs at a time under the owner's reservation (or a host test), so
 * mutexes, spinlocks and RCU are bookkeeping that detects recursion, never
 * blocking primitives. Interrupts are not wired: request_irq records the
 * handler and the owner's poll calls it (nv61_poll). Register, BAR and page
 * access goes through the owner's callbacks (nv61.h, struct nv61_io).
 * Freestanding: only compiler headers, never a libc. */
#ifndef CIUKI_NV61_LINUX_H
#define CIUKI_NV61_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>

/* ---- configuration: what Linux v6.1 would see on an i686 PCI/AGP box ----- */
#define CONFIG_X86 1
#define CONFIG_X86_32 1
#define CONFIG_PCI 1
#define BITS_PER_LONG (__SIZEOF_LONG__ * 8)
#define BITS_PER_LONG_LONG 64
#define PAGE_SIZE 4096UL
#define PAGE_SHIFT 12
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PAGE_ALIGN(x) (((x) + PAGE_SIZE - 1) & PAGE_MASK)
#define THIS_MODULE ((struct module *)0)
#ifndef KBUILD_MODNAME
#define KBUILD_MODNAME "nouveau"
#endif
/* IS_ENABLED(CONFIG_X): every option this port does not define is off
 * (CONFIG_ACPI, CONFIG_OF, CONFIG_AGP, CONFIG_IOMMU_API, CONFIG_ARM,
 * CONFIG_NOUVEAU_PLATFORM_DRIVER, CONFIG_DEBUG_FS ...). */
#define __ARG_PLACEHOLDER_1 0,
#define __take_second_arg(__ignored, val, ...) val
#define __is_defined(x) ___is_defined(x)
#define ___is_defined(val) ____is_defined(__ARG_PLACEHOLDER_##val)
#define ____is_defined(arg1_or_junk) __take_second_arg(arg1_or_junk 1, 0)
#define IS_ENABLED(option) __is_defined(option)
#define IS_BUILTIN(option) __is_defined(option)
#define IS_REACHABLE(option) __is_defined(option)
/* drivers/gpu/drm/nouveau/Kconfig:47-71 defaults: messages up to "info"
 * compiled in, "warn" shown unless the debug option raises it. */
#define CONFIG_NOUVEAU_DEBUG 5
#define CONFIG_NOUVEAU_DEBUG_DEFAULT 3

/* ---- linux/types.h, linux/compiler.h ------------------------------------ */
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef u16 __le16; typedef u32 __le32; typedef u64 __le64;
typedef u16 __be16; typedef u32 __be32; typedef u64 __be64;
typedef u32 dma_addr_t;           /* i686 without PAE: 32-bit bus addresses */
typedef u32 phys_addr_t;
typedef u64 resource_size_t;      /* Linux i686 with CONFIG_PHYS_ADDR_T_64BIT off has u32;
                                   * u64 keeps the BAR arithmetic of the host test exact */
typedef unsigned int gfp_t;
typedef long long loff_t;
typedef long ssize_t;
typedef unsigned long pgoff_t;
typedef s64 ktime_t;
typedef int pid_t;
typedef unsigned short umode_t;
typedef unsigned long irq_hw_number_t;
#define __iomem
#define __user
#define __force
#define __rcu
#define __init
#define __exit
#define __initdata
#define __read_mostly
#define __must_check __attribute__((warn_unused_result))
#define __always_unused __attribute__((unused))
#define __maybe_unused __attribute__((unused))
#define __packed __attribute__((packed))
#define __aligned(n) __attribute__((aligned(n)))
#define __attribute_const__ __attribute__((const))
#define __acquires(x)
#define __releases(x)
#define __must_hold(x)
#define __pure __attribute__((pure))
#define __printf(a, b) __attribute__((format(printf, a, b)))
#define __weak __attribute__((weak))
#define __cold __attribute__((cold))
#define noinline __attribute__((noinline))
#define __always_inline inline __attribute__((always_inline))
#define fallthrough __attribute__((__fallthrough__))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define barrier() __asm__ __volatile__("" ::: "memory")
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, val) do { *(volatile __typeof__(x) *)&(x) = (val); } while (0)
#define __stringify_1(x...) #x
#define __stringify(x...) __stringify_1(x)
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234
#endif
#define BUILD_BUG_ON(c) ((void)sizeof(char[1 - 2 * !!(c)]))
#define BUILD_BUG_ON_ZERO(e) ((int)(sizeof(struct { int:(-!!(e)); })))
#define static_assert(expr, ...) _Static_assert(expr, #expr)
#define offsetofend(T, m) (offsetof(T, m) + sizeof(((T *)0)->m))
#define sizeof_field(T, m) sizeof(((T *)0)->m)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define typeof __typeof__
#define __same_type(a, b) __builtin_types_compatible_p(__typeof__(a), __typeof__(b))
#define __must_be_array(a) 0
#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#define struct_size(p, member, n) (sizeof(*(p)) + sizeof(*(p)->member) * (n))
static inline size_t array_size(size_t a, size_t b) { return (b && a > SIZE_MAX / b) ? SIZE_MAX : a * b; }
static inline size_t array3_size(size_t a, size_t b, size_t c) { return array_size(array_size(a, b), c); }

/* ---- errno (asm-generic/errno-base.h, errno.h, linux/errno.h) ------------ */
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
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define EINVAL 22
#define ENFILE 23
#define ENOSPC 28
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
#define ETIMEDOUT 110
#define EALREADY 114
#define ECANCELED 125
#define ERESTARTSYS 512
#define ENOTSUPP 524
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) ((unsigned long)(void *)(x) >= (unsigned long)-MAX_ERRNO)
static inline void *ERR_PTR(long error) { return (void *)error; }
static inline long PTR_ERR(const void *ptr) { return (long)ptr; }
static inline bool IS_ERR(const void *ptr) { return IS_ERR_VALUE((unsigned long)ptr); }
static inline bool IS_ERR_OR_NULL(const void *ptr) { return !ptr || IS_ERR(ptr); }
static inline void *ERR_CAST(const void *ptr) { return (void *)ptr; }
static inline int PTR_ERR_OR_ZERO(const void *ptr) { return IS_ERR(ptr) ? (int)PTR_ERR(ptr) : 0; }

/* ---- limits, linux/kernel.h, linux/math.h, linux/minmax.h ---------------- */
#define U8_MAX ((u8)~0U)
#define U16_MAX ((u16)~0U)
#define U32_MAX ((u32)~0U)
#define U64_MAX ((u64)~0ULL)
#define S8_MAX ((s8)(U8_MAX >> 1))
#define S16_MAX ((s16)(U16_MAX >> 1))
#define S32_MAX ((s32)(U32_MAX >> 1))
#define S32_MIN ((s32)(-S32_MAX - 1))
#define S64_MAX ((s64)(U64_MAX >> 1))
#define S64_MIN ((s64)(-S64_MAX - 1))
#define min(x, y) ({ __typeof__(x) _x = (x); __typeof__(y) _y = (y); (void)(&_x == &_y); _x < _y ? _x : _y; })
#define max(x, y) ({ __typeof__(x) _x = (x); __typeof__(y) _y = (y); (void)(&_x == &_y); _x > _y ? _x : _y; })
#define min3(x, y, z) min((__typeof__(x))min(x, y), z)
#define max3(x, y, z) max((__typeof__(x))max(x, y), z)
#define min_t(type, x, y) ({ type _x = (x); type _y = (y); _x < _y ? _x : _y; })
#define max_t(type, x, y) ({ type _x = (x); type _y = (y); _x > _y ? _x : _y; })
#define clamp(val, lo, hi) min((__typeof__(val))max(val, lo), hi)
#define clamp_t(type, val, lo, hi) min_t(type, max_t(type, val, lo), hi)
#define clamp_val(val, lo, hi) clamp_t(__typeof__(val), val, lo, hi)
#define swap(a, b) do { __typeof__(a) __tmp = (a); (a) = (b); (b) = __tmp; } while (0)
#define abs(x) ({ __typeof__(x) _a = (x); _a < 0 ? -_a : _a; })
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define DIV_ROUND_CLOSEST(x, d) (((x) + ((d) / 2)) / (d))
#define __ALIGN_KERNEL_MASK(x, mask) (((x) + (mask)) & ~(mask))
#define ALIGN(x, a) __ALIGN_KERNEL_MASK(x, (__typeof__(x))(a) - 1)
#define ALIGN_DOWN(x, a) ((x) & ~((__typeof__(x))(a) - 1))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define __round_mask(x, y) ((__typeof__(x))((y) - 1))
#define round_up(x, y) ((((x) - 1) | __round_mask(x, y)) + 1)
#define round_down(x, y) ((x) & ~__round_mask(x, y))
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define rounddown(x, y) ((x) - ((x) % (y)))
#define upper_32_bits(n) ((u32)(((n) >> 16) >> 16))
#define lower_32_bits(n) ((u32)((n) & 0xffffffff))
#define BIT(nr) (1UL << (nr))
#define BIT_ULL(nr) (1ULL << (nr))
#define BIT_MASK(nr) (1UL << ((nr) % BITS_PER_LONG))
#define BIT_WORD(nr) ((nr) / BITS_PER_LONG)
#define BITS_PER_BYTE 8
#define BITS_TO_LONGS(nr) DIV_ROUND_UP(nr, BITS_PER_BYTE * sizeof(long))
#define GENMASK(h, l) (((~0UL) - (1UL << (l)) + 1) & (~0UL >> (BITS_PER_LONG - 1 - (h))))
#define GENMASK_ULL(h, l) (((~0ULL) - (1ULL << (l)) + 1) & (~0ULL >> (63 - (h))))
#define SZ_4K 0x00001000
#define SZ_64K 0x00010000
#define SZ_1M 0x00100000
#define SZ_2M 0x00200000
#define SZ_16M 0x01000000

/* 64-bit division without libgcc (linux/math64.h, asm/div64.h): the i686
 * kernel links no __udivdi3/__umoddi3, exactly like Linux x86-32. */
u64 ciuki_nv61_div64_u64_rem(u64 dividend, u64 divisor, u64 *remainder);
static inline u64 div_u64_rem(u64 dividend, u32 divisor, u32 *remainder)
{
    u64 r; u64 q = ciuki_nv61_div64_u64_rem(dividend, divisor, &r);
    *remainder = (u32)r; return q;
}
static inline u64 div_u64(u64 dividend, u32 divisor) { u32 r; return div_u64_rem(dividend, divisor, &r); }
static inline u64 div64_u64(u64 dividend, u64 divisor) { u64 r; return ciuki_nv61_div64_u64_rem(dividend, divisor, &r); }
/* round 2: volt/base.c (speedo polynomial). */
static inline s64 div64_s64(s64 dividend, s64 divisor)
{
    bool neg = (dividend < 0) != (divisor < 0);
    u64 r, q = ciuki_nv61_div64_u64_rem(dividend < 0 ? -(u64)dividend : (u64)dividend,
                                        divisor < 0 ? -(u64)divisor : (u64)divisor, &r);
    return neg ? -(s64)q : (s64)q;
}
static inline s64 div_s64(s64 dividend, s32 divisor)
{
    bool neg = (dividend < 0) != (divisor < 0);
    u64 q = div_u64(dividend < 0 ? -(u64)dividend : (u64)dividend, divisor < 0 ? -(u32)divisor : (u32)divisor);
    return neg ? -(s64)q : (s64)q;
}
#define do_div(n, base) ({ u32 __rem; (n) = div_u64_rem((n), (base), &__rem); __rem; })
#define DIV_ROUND_UP_ULL(ll, d) div_u64((ll) + (d) - 1, (d))

/* ---- linux/bitops.h, linux/log2.h ---------------------------------------- */
static inline int fls(unsigned int x) { return x ? 32 - __builtin_clz(x) : 0; }
static inline int fls64(u64 x) { return x ? 64 - __builtin_clzll(x) : 0; }
static inline int ffs(int x) { return __builtin_ffs(x); }
/* __ffs(0)/__ffs64(0): undefined in Linux, harmless on x86 (bsf), and
 * evaluated by upstream loops that discard it (engine/device/user.c:329);
 * the generic C version (include/asm-generic/bitops/__ffs.h) returns
 * BITS - 1 for 0, and so does this one (no C-level undefined behaviour). */
static inline unsigned long __ffs(unsigned long word) { return word ? (unsigned long)__builtin_ctzl(word) : BITS_PER_LONG - 1; }
static inline unsigned long __fls(unsigned long word) { return word ? BITS_PER_LONG - 1 - (unsigned long)__builtin_clzl(word) : 0; }
static inline unsigned long ffz(unsigned long word) { return __ffs(~word); }
static inline unsigned long __ffs64(u64 word) { return word ? (unsigned long)__builtin_ctzll(word) : 63; }
static inline unsigned int hweight8(unsigned int w) { return (unsigned int)__builtin_popcount(w & 0xff); }
static inline unsigned int hweight16(unsigned int w) { return (unsigned int)__builtin_popcount(w & 0xffff); }
static inline unsigned int hweight32(unsigned int w) { return (unsigned int)__builtin_popcount(w); }
static inline unsigned long hweight64(u64 w) { return (unsigned long)__builtin_popcountll(w); }
static inline unsigned long hweight_long(unsigned long w) { return (unsigned long)__builtin_popcountl(w); }
static inline int ilog2_u64(u64 n) { return fls64(n) - 1; }
#define ilog2(n) ((int)ilog2_u64((u64)(n)))
static inline bool is_power_of_2(unsigned long n) { return n != 0 && ((n & (n - 1)) == 0); }
static inline unsigned long roundup_pow_of_two(unsigned long n) { return 1UL << fls64((u64)n - 1); }
static inline unsigned long rounddown_pow_of_two(unsigned long n) { return 1UL << (fls64(n) - 1); }
#define order_base_2(n) ((n) > 1 ? ilog2((n) - 1) + 1 : 0)
static inline void set_bit(long nr, volatile unsigned long *addr) { addr[BIT_WORD(nr)] |= BIT_MASK(nr); }
static inline void clear_bit(long nr, volatile unsigned long *addr) { addr[BIT_WORD(nr)] &= ~BIT_MASK(nr); }
static inline void __set_bit(long nr, volatile unsigned long *addr) { set_bit(nr, addr); }
static inline void __clear_bit(long nr, volatile unsigned long *addr) { clear_bit(nr, addr); }
static inline bool test_bit(long nr, const volatile unsigned long *addr) { return (addr[BIT_WORD(nr)] & BIT_MASK(nr)) != 0; }
static inline bool test_and_set_bit(long nr, volatile unsigned long *addr) { bool o = test_bit(nr, addr); set_bit(nr, addr); return o; }
static inline bool test_and_clear_bit(long nr, volatile unsigned long *addr) { bool o = test_bit(nr, addr); clear_bit(nr, addr); return o; }
unsigned long ciuki_nv61_find_next_bit(const unsigned long *addr, unsigned long size, unsigned long offset, bool zero);
#define find_next_bit(a, s, o) ciuki_nv61_find_next_bit((a), (s), (o), false)
#define find_next_zero_bit(a, s, o) ciuki_nv61_find_next_bit((a), (s), (o), true)
#define find_first_bit(a, s) find_next_bit((a), (s), 0)
#define find_first_zero_bit(a, s) find_next_zero_bit((a), (s), 0)
#define for_each_set_bit(bit, addr, size) \
    for ((bit) = find_first_bit((addr), (size)); (bit) < (size); (bit) = find_next_bit((addr), (size), (bit) + 1))
#define DECLARE_BITMAP(name, bits) unsigned long name[BITS_TO_LONGS(bits)]
static inline void bitmap_zero(unsigned long *dst, unsigned int nbits) { __builtin_memset(dst, 0, BITS_TO_LONGS(nbits) * sizeof(long)); }
static inline void bitmap_fill(unsigned long *dst, unsigned int nbits) { __builtin_memset(dst, 0xff, BITS_TO_LONGS(nbits) * sizeof(long)); }
static inline void bitmap_set(unsigned long *map, unsigned int start, unsigned int n)
{ unsigned int i; for (i = 0; i < n; i++) set_bit(start + i, map); }
static inline void bitmap_clear(unsigned long *map, unsigned int start, unsigned int n)
{ unsigned int i; for (i = 0; i < n; i++) clear_bit(start + i, map); }
static inline unsigned int bitmap_weight(const unsigned long *src, unsigned int nbits)
{
    unsigned int w = 0, i;
    for (i = 0; i < nbits; i++)
        w += test_bit(i, src);
    return w;
}

/* ---- byte order, asm/unaligned.h ----------------------------------------- */
#define swab16(x) __builtin_bswap16(x)
#define swab32(x) __builtin_bswap32(x)
#define swab64(x) __builtin_bswap64(x)
#define cpu_to_le16(x) ((__le16)(u16)(x))
#define cpu_to_le32(x) ((__le32)(u32)(x))
#define cpu_to_le64(x) ((__le64)(u64)(x))
#define le16_to_cpu(x) ((u16)(__le16)(x))
#define le32_to_cpu(x) ((u32)(__le32)(x))
#define le64_to_cpu(x) ((u64)(__le64)(x))
#define cpu_to_be16(x) ((__be16)swab16(x))
#define cpu_to_be32(x) ((__be32)swab32(x))
#define be16_to_cpu(x) swab16((u16)(x))
#define be32_to_cpu(x) swab32((u32)(x))
#define le16_to_cpup(p) le16_to_cpu(*(p))
#define le32_to_cpup(p) le32_to_cpu(*(p))
static inline u16 get_unaligned_le16(const void *p) { const u8 *b = p; return (u16)(b[0] | b[1] << 8); }
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24; }
static inline u16 get_unaligned_be16(const void *p) { const u8 *b = p; return (u16)(b[0] << 8 | b[1]); }
static inline u32 get_unaligned_be32(const void *p) { const u8 *b = p; return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | (u32)b[3]; }
static inline void put_unaligned_le16(u16 v, void *p) { u8 *b = p; b[0] = (u8)v; b[1] = (u8)(v >> 8); }
static inline void put_unaligned_le32(u32 v, void *p) { u8 *b = p; b[0] = (u8)v; b[1] = (u8)(v >> 8); b[2] = (u8)(v >> 16); b[3] = (u8)(v >> 24); }
#define get_unaligned(ptr) ({ __typeof__(*(ptr)) __v; __builtin_memcpy(&__v, (ptr), sizeof(__v)); __v; })
#define put_unaligned(val, ptr) do { __typeof__(*(ptr)) __v = (val); __builtin_memcpy((ptr), &__v, sizeof(__v)); } while (0)

/* ---- linux/string.h: freestanding implementations live in port.c --------- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
size_t ciuki_nv61_strnlen(const char *, size_t);
#define strnlen ciuki_nv61_strnlen
char *ciuki_nv61_strchr(const char *, int);
#define strchr ciuki_nv61_strchr
int ciuki_nv61_strncasecmp(const char *, const char *, size_t);
#define strncasecmp ciuki_nv61_strncasecmp
int ciuki_nv61_strcasecmp(const char *, const char *);
#define strcasecmp ciuki_nv61_strcasecmp
ssize_t ciuki_nv61_strscpy(char *, const char *, size_t);
#define strscpy ciuki_nv61_strscpy
char *ciuki_nv61_strncpy(char *, const char *, size_t);
#define strncpy ciuki_nv61_strncpy
size_t ciuki_nv61_strlcpy(char *, const char *, size_t);
#define strlcpy ciuki_nv61_strlcpy
char *ciuki_nv61_kstrdup(const char *, gfp_t);
#define kstrdup ciuki_nv61_kstrdup
char *ciuki_nv61_kstrndup(const char *, size_t, gfp_t);
#define kstrndup ciuki_nv61_kstrndup
size_t ciuki_nv61_strcspn(const char *, const char *);
#define strcspn ciuki_nv61_strcspn
void *ciuki_nv61_kmemdup(const void *, size_t, gfp_t);
#define kmemdup ciuki_nv61_kmemdup
int ciuki_nv61_vsnprintf(char *, size_t, const char *, va_list);
#define vsnprintf ciuki_nv61_vsnprintf
int ciuki_nv61_snprintf(char *, size_t, const char *, ...) __printf(3, 4);
#define snprintf ciuki_nv61_snprintf
#define scnprintf ciuki_nv61_snprintf
#define sprintf(buf, ...) ciuki_nv61_snprintf((buf), (size_t)INT_MAX, __VA_ARGS__)
int ciuki_nv61_kstrtol(const char *, unsigned int, long *);
#define kstrtol ciuki_nv61_kstrtol
int ciuki_nv61_kstrtoul(const char *, unsigned int, unsigned long *);
#define kstrtoul ciuki_nv61_kstrtoul
static inline int kstrtouint(const char *s, unsigned int base, unsigned int *res)
{ unsigned long v; int r = kstrtoul(s, base, &v); if (!r) *res = (unsigned int)v; return r; }
static inline int kstrtoint(const char *s, unsigned int base, int *res)
{ long v; int r = kstrtol(s, base, &v); if (!r) *res = (int)v; return r; }
static inline int kstrtobool(const char *s, bool *res)
{
    if (!s) return -EINVAL;
    switch (s[0]) {
    case 'y': case 'Y': case '1': *res = true; return 0;
    case 'n': case 'N': case '0': *res = false; return 0;
    case 'o': case 'O': if (s[1] == 'n' || s[1] == 'N') { *res = true; return 0; }
        if (s[1] == 'f' || s[1] == 'F') { *res = false; return 0; } break;
    default: break;
    }
    return -EINVAL;
}
static inline bool isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static inline bool isdigit(int c) { return c >= '0' && c <= '9'; }
static inline bool isprint(int c) { return c >= 0x20 && c < 0x7f; }
static inline int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static inline int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

/* ---- linux/slab.h, linux/vmalloc.h --------------------------------------- */
#define GFP_KERNEL 0x01u
#define GFP_ATOMIC 0x02u
#define GFP_NOWAIT 0x04u
#define GFP_DMA32 0x08u
#define GFP_HIGHUSER 0x10u
#define GFP_USER 0x20u
#define __GFP_ZERO 0x100u
#define __GFP_NOWARN 0x200u
#define __GFP_RETRY_MAYFAIL 0x400u
#define __GFP_NORETRY 0x800u
void *ciuki_nv61_kmalloc(size_t size, gfp_t flags);
void ciuki_nv61_kfree(const void *ptr);
#define kmalloc(s, f) ciuki_nv61_kmalloc((s), (f))
#define kzalloc(s, f) ciuki_nv61_kmalloc((s), (f) | __GFP_ZERO)
#define kfree(p) ciuki_nv61_kfree(p)
#define kvfree(p) ciuki_nv61_kfree(p)
#define vfree(p) ciuki_nv61_kfree(p)
#define kfree_const(p) ciuki_nv61_kfree(p)
static inline void *kmalloc_array(size_t n, size_t size, gfp_t flags)
{ return (size && n > SIZE_MAX / size) ? NULL : kmalloc(n * size, flags); }
static inline void *kcalloc(size_t n, size_t size, gfp_t flags) { return kmalloc_array(n, size, flags | __GFP_ZERO); }
#define kvmalloc(s, f) kmalloc((s), (f))
#define kvzalloc(s, f) kzalloc((s), (f))
#define kvmalloc_array(n, s, f) kmalloc_array((n), (s), (f))
#define kvcalloc(n, s, f) kcalloc((n), (s), (f))
#define vmalloc(s) kmalloc((s), GFP_KERNEL)
#define vzalloc(s) kzalloc((s), GFP_KERNEL)
void *ciuki_nv61_krealloc(const void *p, size_t size, gfp_t flags);
#define krealloc(p, s, f) ciuki_nv61_krealloc((p), (s), (f))

/* ---- printk, linux/dev_printk.h, WARN/BUG -------------------------------- */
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
int ciuki_nv61_printk(const char *fmt, ...) __printf(1, 2);
#define printk ciuki_nv61_printk
#define pr_fmt(fmt) fmt
#define pr_emerg(fmt, ...) printk(KERN_EMERG pr_fmt(fmt), ##__VA_ARGS__)
#define pr_err(fmt, ...) printk(KERN_ERR pr_fmt(fmt), ##__VA_ARGS__)
#define pr_warn(fmt, ...) printk(KERN_WARNING pr_fmt(fmt), ##__VA_ARGS__)
#define pr_notice(fmt, ...) printk(KERN_NOTICE pr_fmt(fmt), ##__VA_ARGS__)
#define pr_info(fmt, ...) printk(KERN_INFO pr_fmt(fmt), ##__VA_ARGS__)
#define pr_cont(fmt, ...) printk(KERN_CONT fmt, ##__VA_ARGS__)
#define pr_debug(fmt, ...) do { if (0) printk(KERN_DEBUG pr_fmt(fmt), ##__VA_ARGS__); } while (0)
#define pr_err_once pr_err
#define pr_warn_once pr_warn
#define printk_once printk
void ciuki_nv61_warn(const char *file, int line);
void ciuki_nv61_bug(const char *file, int line);
#define WARN_ON(cond) ({ int __c = !!(cond); if (unlikely(__c)) ciuki_nv61_warn(__FILE__, __LINE__); unlikely(__c); })
#define WARN_ON_ONCE(cond) WARN_ON(cond)
#define WARN(cond, fmt...) ({ int __c = !!(cond); if (unlikely(__c)) { printk(KERN_WARNING fmt); ciuki_nv61_warn(__FILE__, __LINE__); } unlikely(__c); })
#define WARN_ONCE(cond, fmt...) WARN(cond, fmt)
#define dev_WARN(dev, fmt, ...) do { dev_printk(KERN_WARNING, dev, fmt, ##__VA_ARGS__); ciuki_nv61_warn(__FILE__, __LINE__); } while (0)
#define dev_WARN_ONCE(dev, cond, fmt, ...) ({ int __c = !!(cond); if (__c) dev_WARN(dev, fmt, ##__VA_ARGS__); __c; })
/* BUG/BUG_ON: no new panic paths (AGENTS.md hardware rules). The port
 * records the fault and quarantines the device instead of halting; the
 * caller continues as Linux would after an oops in a non-fatal context. */
#define BUG() ciuki_nv61_bug(__FILE__, __LINE__)
#define BUG_ON(cond) do { if (unlikely(cond)) BUG(); } while (0)
#define might_sleep() do { } while (0)
#define might_lock(l) do { (void)(l); } while (0)
#define dump_stack() do { } while (0)
#define lockdep_assert_held(l) do { (void)(l); } while (0)
#define lockdep_set_class(l, k) do { (void)(l); } while (0)
struct lock_class_key { int unused; };

/* ---- RCU (linux/rcupdate.h): single executor, plain accesses ------------- */
#define rcu_assign_pointer(p, v) WRITE_ONCE((p), (v))
#define rcu_dereference(p) READ_ONCE(p)
#define rcu_dereference_raw(p) READ_ONCE(p)
#define rcu_dereference_protected(p, c) (p)
#define RCU_INIT_POINTER(p, v) do { (p) = (v); } while (0)
#define rcu_read_lock() do { } while (0)
#define rcu_read_unlock() do { } while (0)
#define synchronize_rcu() do { } while (0)
#define rcu_access_pointer(p) READ_ONCE(p)

/* ---- atomics, refcount, kref --------------------------------------------- */
typedef struct { int counter; } atomic_t;
typedef struct { s64 counter; } atomic64_t;
#define ATOMIC_INIT(i) { (i) }
static inline int atomic_read(const atomic_t *v) { return READ_ONCE(v->counter); }
static inline void atomic_set(atomic_t *v, int i) { WRITE_ONCE(v->counter, i); }
static inline void atomic_add(int i, atomic_t *v) { v->counter += i; }
static inline void atomic_sub(int i, atomic_t *v) { v->counter -= i; }
static inline void atomic_inc(atomic_t *v) { v->counter++; }
static inline void atomic_dec(atomic_t *v) { v->counter--; }
static inline int atomic_add_return(int i, atomic_t *v) { return v->counter += i; }
static inline int atomic_sub_return(int i, atomic_t *v) { return v->counter -= i; }
static inline int atomic_inc_return(atomic_t *v) { return ++v->counter; }
static inline int atomic_dec_return(atomic_t *v) { return --v->counter; }
static inline bool atomic_dec_and_test(atomic_t *v) { return --v->counter == 0; }
static inline bool atomic_inc_and_test(atomic_t *v) { return ++v->counter == 0; }
static inline int atomic_xchg(atomic_t *v, int n) { int o = v->counter; v->counter = n; return o; }
static inline int atomic_cmpxchg(atomic_t *v, int o, int n) { int r = v->counter; if (r == o) v->counter = n; return r; }
static inline bool atomic_add_unless(atomic_t *v, int a, int u) { if (v->counter == u) return false; v->counter += a; return true; }
#define atomic_inc_not_zero(v) atomic_add_unless((v), 1, 0)
static inline s64 atomic64_read(const atomic64_t *v) { return v->counter; }
static inline void atomic64_set(atomic64_t *v, s64 i) { v->counter = i; }
static inline s64 atomic64_add_return(s64 i, atomic64_t *v) { return v->counter += i; }
static inline s64 atomic64_inc_return(atomic64_t *v) { return ++v->counter; }
#define xchg(ptr, v) ({ __typeof__(*(ptr)) __o = *(ptr); *(ptr) = (v); __o; })
#define cmpxchg(ptr, o, n) ({ __typeof__(*(ptr)) __r = *(ptr); if (__r == (o)) *(ptr) = (n); __r; })
#define smp_mb() barrier()
#define smp_rmb() barrier()
#define smp_wmb() barrier()
#define smp_mb__before_atomic() barrier()
#define smp_mb__after_atomic() barrier()
#define smp_store_release(p, v) WRITE_ONCE(*(p), (v))
#define smp_load_acquire(p) READ_ONCE(*(p))
/* I/O ordering: mb()/wmb()/rmb() order device accesses on x86 (lock; addl,
 * sfence/lfence on SSE2 parts); the owner's register callbacks are
 * serialising, so a compiler barrier is the CPU-side requirement here. */
#define mb() barrier()
#define rmb() barrier()
#define wmb() barrier()
typedef struct refcount_struct { atomic_t refs; } refcount_t;
#define REFCOUNT_INIT(n) { .refs = ATOMIC_INIT(n) }
static inline void refcount_set(refcount_t *r, int n) { atomic_set(&r->refs, n); }
static inline unsigned int refcount_read(const refcount_t *r) { return (unsigned int)atomic_read(&r->refs); }
static inline void refcount_inc(refcount_t *r) { atomic_inc(&r->refs); }
static inline bool refcount_inc_not_zero(refcount_t *r) { return atomic_inc_not_zero(&r->refs); }
static inline bool refcount_dec_and_test(refcount_t *r) { return atomic_dec_and_test(&r->refs); }
static inline void refcount_dec(refcount_t *r) { atomic_dec(&r->refs); }
struct kref { refcount_t refcount; };
#define KREF_INIT(n) { .refcount = REFCOUNT_INIT(n) }
static inline void kref_init(struct kref *k) { refcount_set(&k->refcount, 1); }
static inline void kref_get(struct kref *k) { refcount_inc(&k->refcount); }
static inline unsigned int kref_read(const struct kref *k) { return refcount_read(&k->refcount); }
static inline int kref_put(struct kref *k, void (*release)(struct kref *))
{ if (refcount_dec_and_test(&k->refcount)) { release(k); return 1; } return 0; }
static inline int kref_get_unless_zero(struct kref *k) { return refcount_inc_not_zero(&k->refcount); }

/* ---- locks: bookkeeping under the single executor ------------------------ */
void ciuki_nv61_lock_fault(const char *what, const void *lock);
struct mutex { int held; const char *name; };
#define __MUTEX_INITIALIZER(n) { 0, #n }
#define DEFINE_MUTEX(n) struct mutex n = __MUTEX_INITIALIZER(n)
static inline void __mutex_init(struct mutex *m, const char *n, struct lock_class_key *k) { (void)k; m->held = 0; m->name = n; }
#define mutex_init(m) __mutex_init((m), #m, NULL)
static inline void mutex_destroy(struct mutex *m) { if (m->held) ciuki_nv61_lock_fault("mutex_destroy held", m); }
static inline void mutex_lock(struct mutex *m) { if (m->held) ciuki_nv61_lock_fault("mutex recursion", m); m->held = 1; }
static inline void mutex_unlock(struct mutex *m) { if (!m->held) ciuki_nv61_lock_fault("mutex unlock", m); m->held = 0; }
static inline int mutex_trylock(struct mutex *m) { if (m->held) return 0; m->held = 1; return 1; }
static inline int mutex_lock_interruptible(struct mutex *m) { mutex_lock(m); return 0; }
static inline bool mutex_is_locked(struct mutex *m) { return m->held != 0; }
#define mutex_lock_nested(m, s) mutex_lock(m)
static inline bool refcount_dec_and_mutex_lock(refcount_t *r, struct mutex *m)
{ if (!refcount_dec_and_test(r)) return false; mutex_lock(m); return true; }
typedef struct { int held; } spinlock_t;
typedef struct { int readers, writer; } rwlock_t;
#define __SPIN_LOCK_UNLOCKED(n) { 0 }
#define DEFINE_SPINLOCK(n) spinlock_t n = __SPIN_LOCK_UNLOCKED(n)
static inline void spin_lock_init(spinlock_t *l) { l->held = 0; }
static inline void spin_lock(spinlock_t *l) { if (l->held) ciuki_nv61_lock_fault("spinlock recursion", l); l->held = 1; }
static inline void spin_unlock(spinlock_t *l) { if (!l->held) ciuki_nv61_lock_fault("spin unlock", l); l->held = 0; }
static inline int spin_trylock(spinlock_t *l) { if (l->held) return 0; l->held = 1; return 1; }
#define spin_lock_irq(l) spin_lock(l)
#define spin_unlock_irq(l) spin_unlock(l)
#define spin_lock_bh(l) spin_lock(l)
#define spin_unlock_bh(l) spin_unlock(l)
#define spin_lock_irqsave(l, f) do { (f) = 0; spin_lock(l); } while (0)
#define spin_unlock_irqrestore(l, f) do { (void)(f); spin_unlock(l); } while (0)
#define assert_spin_locked(l) do { (void)(l); } while (0)
static inline void rwlock_init(rwlock_t *l) { l->readers = 0; l->writer = 0; }
static inline void read_lock(rwlock_t *l) { if (l->writer) ciuki_nv61_lock_fault("read_lock under writer", l); l->readers++; }
static inline void read_unlock(rwlock_t *l) { l->readers--; }
static inline void write_lock(rwlock_t *l) { if (l->writer || l->readers) ciuki_nv61_lock_fault("write_lock", l); l->writer = 1; }
static inline void write_unlock(rwlock_t *l) { l->writer = 0; }
#define read_lock_irqsave(l, f) do { (f) = 0; read_lock(l); } while (0)
#define read_unlock_irqrestore(l, f) do { (void)(f); read_unlock(l); } while (0)
#define write_lock_irqsave(l, f) do { (f) = 0; write_lock(l); } while (0)
#define write_unlock_irqrestore(l, f) do { (void)(f); write_unlock(l); } while (0)
#define write_lock_irq(l) write_lock(l)
#define write_unlock_irq(l) write_unlock(l)
struct rw_semaphore { int readers, writer; };
static inline void init_rwsem(struct rw_semaphore *s) { s->readers = 0; s->writer = 0; }
static inline void down_read(struct rw_semaphore *s) { if (s->writer) ciuki_nv61_lock_fault("down_read under writer", s); s->readers++; }
static inline void up_read(struct rw_semaphore *s) { s->readers--; }
static inline void down_write(struct rw_semaphore *s) { if (s->writer || s->readers) ciuki_nv61_lock_fault("down_write", s); s->writer = 1; }
static inline void up_write(struct rw_semaphore *s) { s->writer = 0; }
#define local_irq_save(f) do { (f) = 0; } while (0)
#define local_irq_restore(f) do { (void)(f); } while (0)

/* ---- linux/list.h (the subset of the v6.1 API these units use) ----------- */
struct list_head { struct list_head *next, *prev; };
struct hlist_head { struct hlist_node *first; };
struct hlist_node { struct hlist_node *next, **pprev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l; l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; prev->next = n; }
static inline void list_add(struct list_head *n, struct list_head *head) { __list_add(n, head, head->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *head) { __list_add(n, head->prev, head); }
static inline void __list_del(struct list_head *prev, struct list_head *next) { next->prev = prev; prev->next = next; }
#define LIST_POISON1 ((struct list_head *)0x100)
#define LIST_POISON2 ((struct list_head *)0x122)
static inline void list_del(struct list_head *e) { __list_del(e->prev, e->next); e->next = LIST_POISON1; e->prev = LIST_POISON2; }
static inline void list_del_init(struct list_head *e) { __list_del(e->prev, e->next); INIT_LIST_HEAD(e); }
static inline void list_move(struct list_head *e, struct list_head *head) { __list_del(e->prev, e->next); list_add(e, head); }
static inline void list_move_tail(struct list_head *e, struct list_head *head) { __list_del(e->prev, e->next); list_add_tail(e, head); }
static inline int list_empty(const struct list_head *head) { return READ_ONCE(head->next) == head; }
static inline int list_is_last(const struct list_head *l, const struct list_head *head) { return l->next == head; }
static inline int list_is_first(const struct list_head *l, const struct list_head *head) { return l->prev == head; }
static inline int list_is_singular(const struct list_head *head) { return !list_empty(head) && head->next == head->prev; }
static inline void list_replace(struct list_head *o, struct list_head *n)
{ n->next = o->next; n->next->prev = n; n->prev = o->prev; n->prev->next = n; }
static inline void __list_splice(const struct list_head *list, struct list_head *prev, struct list_head *next)
{ struct list_head *first = list->next, *last = list->prev; first->prev = prev; prev->next = first; last->next = next; next->prev = last; }
static inline void list_splice(const struct list_head *list, struct list_head *head) { if (!list_empty(list)) __list_splice(list, head, head->next); }
static inline void list_splice_tail(struct list_head *list, struct list_head *head) { if (!list_empty(list)) __list_splice(list, head->prev, head); }
static inline void list_splice_init(struct list_head *list, struct list_head *head) { if (!list_empty(list)) { __list_splice(list, head, head->next); INIT_LIST_HEAD(list); } }
static inline void list_splice_tail_init(struct list_head *list, struct list_head *head) { if (!list_empty(list)) { __list_splice(list, head->prev, head); INIT_LIST_HEAD(list); } }
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_last_entry(ptr, type, member) list_entry((ptr)->prev, type, member)
#define list_first_entry_or_null(ptr, type, member) ({ struct list_head *__h = (ptr); struct list_head *__p = READ_ONCE(__h->next); __p != __h ? list_entry(__p, type, member) : NULL; })
#define list_last_entry_or_null(ptr, type, member) (!list_empty(ptr) ? list_last_entry(ptr, type, member) : NULL)
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_prev_entry(pos, member) list_entry((pos)->member.prev, __typeof__(*(pos)), member)
#define list_entry_is_head(pos, head, member) (&(pos)->member == (head))
#define list_for_each(pos, head) for (pos = (head)->next; pos != (head); pos = pos->next)
#define list_for_each_safe(pos, n, head) for (pos = (head)->next, n = pos->next; pos != (head); pos = n, n = pos->next)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member); !list_entry_is_head(pos, head, member); pos = list_next_entry(pos, member))
#define list_for_each_entry_reverse(pos, head, member) \
    for (pos = list_last_entry(head, __typeof__(*pos), member); !list_entry_is_head(pos, head, member); pos = list_prev_entry(pos, member))
#define list_for_each_entry_continue(pos, head, member) \
    for (pos = list_next_entry(pos, member); !list_entry_is_head(pos, head, member); pos = list_next_entry(pos, member))
#define list_for_each_entry_continue_reverse(pos, head, member) \
    for (pos = list_prev_entry(pos, member); !list_entry_is_head(pos, head, member); pos = list_prev_entry(pos, member))
#define list_for_each_entry_from(pos, head, member) for (; !list_entry_is_head(pos, head, member); pos = list_next_entry(pos, member))
#define list_for_each_entry_from_reverse(pos, head, member) for (; !list_entry_is_head(pos, head, member); pos = list_prev_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member), n = list_next_entry(pos, member); \
         !list_entry_is_head(pos, head, member); pos = n, n = list_next_entry(n, member))
#define list_for_each_entry_safe_reverse(pos, n, head, member) \
    for (pos = list_last_entry(head, __typeof__(*pos), member), n = list_prev_entry(pos, member); \
         !list_entry_is_head(pos, head, member); pos = n, n = list_prev_entry(n, member))
#define list_for_each_entry_safe_continue(pos, n, head, member) \
    for (pos = list_next_entry(pos, member), n = list_next_entry(pos, member); \
         !list_entry_is_head(pos, head, member); pos = n, n = list_next_entry(n, member))
#define list_prepare_entry(pos, head, member) ((pos) ? : list_entry(head, __typeof__(*pos), member))
static inline size_t list_count_nodes(struct list_head *head) { size_t n = 0; struct list_head *p; list_for_each(p, head) n++; return n; }
#define INIT_HLIST_HEAD(ptr) ((ptr)->first = NULL)
static inline void INIT_HLIST_NODE(struct hlist_node *h) { h->next = NULL; h->pprev = NULL; }

/* ---- linux/rbtree.h: the vendored v6.1.100 header and lib/rbtree.c ------- */
#include <linux/rbtree.h>

/* ---- time: linux/ktime.h, linux/jiffies.h, linux/delay.h ----------------- */
#define NSEC_PER_USEC 1000L
#define NSEC_PER_MSEC 1000000L
#define NSEC_PER_SEC 1000000000LL
#define USEC_PER_MSEC 1000L
#define USEC_PER_SEC 1000000L
#define MSEC_PER_SEC 1000L
#define HZ 1000
#define MAX_SCHEDULE_TIMEOUT LONG_MAX
u64 ciuki_nv61_now_ns(void);
void ciuki_nv61_udelay(unsigned long usecs);
static inline ktime_t ktime_get(void) { return (ktime_t)ciuki_nv61_now_ns(); }
static inline ktime_t ktime_get_raw(void) { return ktime_get(); }
static inline ktime_t ktime_get_real(void) { return ktime_get(); }
static inline u64 ktime_get_ns(void) { return ciuki_nv61_now_ns(); }
static inline u64 ktime_get_raw_ns(void) { return ciuki_nv61_now_ns(); }
static inline s64 ktime_to_ns(ktime_t kt) { return kt; }
static inline s64 ktime_to_us(ktime_t kt) { return div_s64(kt, (s32)NSEC_PER_USEC); }
static inline s64 ktime_to_ms(ktime_t kt) { return div_s64(kt, (s32)NSEC_PER_MSEC); }
static inline ktime_t ktime_add_us(ktime_t kt, u64 us) { return kt + (ktime_t)(us * NSEC_PER_USEC); }
static inline ktime_t ktime_add_ns(ktime_t kt, u64 ns) { return kt + (ktime_t)ns; }
static inline ktime_t ns_to_ktime(u64 ns) { return (ktime_t)ns; }
static inline int ktime_compare(ktime_t a, ktime_t b) { return a < b ? -1 : a > b ? 1 : 0; }
static inline bool ktime_after(ktime_t a, ktime_t b) { return a > b; }
static inline bool ktime_before(ktime_t a, ktime_t b) { return a < b; }
static inline s64 ktime_us_delta(ktime_t later, ktime_t earlier) { return ktime_to_us(later - earlier); }
static inline ktime_t ktime_sub(ktime_t a, ktime_t b) { return a - b; }
#define jiffies ((unsigned long)div_u64(ciuki_nv61_now_ns(), (u32)NSEC_PER_MSEC))
#define jiffies_64 ((u64)jiffies)
static inline unsigned long msecs_to_jiffies(unsigned int m) { return m; }
static inline unsigned long usecs_to_jiffies(unsigned int u) { return DIV_ROUND_UP(u, 1000); }
static inline unsigned int jiffies_to_msecs(unsigned long j) { return (unsigned int)j; }
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_before_eq(a, b) time_after_eq(b, a)
#define udelay(n) ciuki_nv61_udelay(n)
#define ndelay(n) ciuki_nv61_udelay(DIV_ROUND_UP((unsigned long)(n), 1000))
#define mdelay(n) ciuki_nv61_udelay((unsigned long)(n) * 1000)
#define msleep(n) ciuki_nv61_udelay((unsigned long)(n) * 1000)
#define usleep_range(a, b) ciuki_nv61_udelay(a)
#define fsleep(n) ciuki_nv61_udelay(n)
static inline unsigned long msleep_interruptible(unsigned int m) { msleep(m); return 0; }
void ciuki_nv61_schedule(void);
#define schedule() ciuki_nv61_schedule()
#define cond_resched() ciuki_nv61_schedule()
#define yield() ciuki_nv61_schedule() /* round 2: i2c-algo-bit.c bit_xfer */
#define cpu_relax() ciuki_nv61_schedule()
static inline long schedule_timeout(long t) { ciuki_nv61_schedule(); return t > 0 ? t - 1 : 0; }

/* ---- wait queues, completions -------------------------------------------- */
typedef struct wait_queue_head { int waiters; } wait_queue_head_t;
static inline void init_waitqueue_head(wait_queue_head_t *q) { q->waiters = 0; }
#define DECLARE_WAIT_QUEUE_HEAD(n) wait_queue_head_t n = { 0 }
static inline void wake_up(wait_queue_head_t *q) { (void)q; }
#define wake_up_all(q) wake_up(q)
#define wake_up_interruptible(q) wake_up(q)
#define wake_up_interruptible_all(q) wake_up(q)
/* Waits poll the condition, delivering interrupts at each step (schedule). */
#define wait_event(wq, cond) do { while (!(cond)) ciuki_nv61_schedule(); } while (0)
#define wait_event_timeout(wq, cond, timeout) ({ \
    long __t = (long)(timeout); u64 __end = ciuki_nv61_now_ns() + (u64)__t * NSEC_PER_MSEC; \
    while (!(cond) && ciuki_nv61_now_ns() < __end) ciuki_nv61_schedule(); \
    (cond) ? (__t ? __t : 1) : 0; })
#define wait_event_interruptible(wq, cond) ({ wait_event(wq, cond); 0; })
#define wait_event_interruptible_timeout(wq, cond, t) wait_event_timeout(wq, cond, t)
#define wait_event_killable(wq, cond) ({ wait_event(wq, cond); 0; })

struct completion { unsigned int done; };
static inline void init_completion(struct completion *c) { c->done = 0; }
static inline void reinit_completion(struct completion *c) { c->done = 0; }
static inline void complete(struct completion *c) { c->done++; }
static inline void complete_all(struct completion *c) { c->done = UINT_MAX / 2; }
static inline void wait_for_completion(struct completion *c) { while (!c->done) ciuki_nv61_schedule(); c->done--; }
static inline unsigned long wait_for_completion_timeout(struct completion *c, unsigned long t)
{ unsigned long r = (unsigned long)wait_event_timeout(*(wait_queue_head_t *)0, c->done != 0, t); if (c->done) c->done--; return r; }
static inline bool completion_done(struct completion *c) { return c->done != 0; }

/* ---- linux/workqueue.h: work runs at the owner's poll ------------------- */
struct work_struct;
typedef void (*work_func_t)(struct work_struct *work);
struct work_struct { struct list_head entry; work_func_t func; int pending; };
struct workqueue_struct { int unused; };
extern struct workqueue_struct *system_wq;
#define INIT_WORK(w, f) do { INIT_LIST_HEAD(&(w)->entry); (w)->func = (f); (w)->pending = 0; } while (0)
bool ciuki_nv61_queue_work(struct work_struct *w);
void ciuki_nv61_flush_work(struct work_struct *w);
bool ciuki_nv61_cancel_work(struct work_struct *w);
#define schedule_work(w) ciuki_nv61_queue_work(w)
#define queue_work(q, w) ciuki_nv61_queue_work(w)
#define flush_work(w) ciuki_nv61_flush_work(w)
#define cancel_work_sync(w) ciuki_nv61_cancel_work(w)
#define cancel_work(w) ciuki_nv61_cancel_work(w)
static inline bool work_pending(const struct work_struct *w) { return w->pending != 0; }

/* ---- struct device, struct module, notifiers ----------------------------- */
struct module { int unused; };
struct device_driver { const char *name; };
struct device { const char *init_name; struct device_driver *driver; void *driver_data; u64 *dma_mask; u64 coherent_dma_mask; bool is_pci;
                struct device *parent; /* round 2: i2c adapters (i2c/bus.c) */ };
#define dev_is_pci(d) ((d) && (d)->is_pci)
static inline const char *dev_name(const struct device *dev) { return dev && dev->init_name ? dev->init_name : "nouveau"; }
static inline void *dev_get_drvdata(const struct device *dev) { return dev->driver_data; }
static inline void dev_set_drvdata(struct device *dev, void *data) { dev->driver_data = data; }
int ciuki_nv61_dev_printk(const char *level, const struct device *dev, const char *fmt, ...) __printf(3, 4);
#define dev_printk(level, dev, fmt, ...) ciuki_nv61_dev_printk(level, (dev), fmt, ##__VA_ARGS__)
#define dev_emerg(dev, fmt, ...) dev_printk(KERN_EMERG, dev, fmt, ##__VA_ARGS__)
#define dev_crit(dev, fmt, ...) dev_printk(KERN_CRIT, dev, fmt, ##__VA_ARGS__)
#define dev_alert(dev, fmt, ...) dev_printk(KERN_ALERT, dev, fmt, ##__VA_ARGS__)
#define dev_err(dev, fmt, ...) dev_printk(KERN_ERR, dev, fmt, ##__VA_ARGS__)
#define dev_warn(dev, fmt, ...) dev_printk(KERN_WARNING, dev, fmt, ##__VA_ARGS__)
#define dev_notice(dev, fmt, ...) dev_printk(KERN_NOTICE, dev, fmt, ##__VA_ARGS__)
#define dev_info(dev, fmt, ...) dev_printk(KERN_INFO, dev, fmt, ##__VA_ARGS__)
#define dev_dbg(dev, fmt, ...) dev_printk(KERN_DEBUG, dev, fmt, ##__VA_ARGS__)
#define dev_err_once dev_err
#define dev_warn_once dev_warn
#define dev_info_once dev_info
#define dev_err_ratelimited dev_err
#define dev_warn_ratelimited dev_warn
#define dev_info_ratelimited dev_info
#define dev_dbg_ratelimited dev_dbg
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); struct notifier_block *next; int priority; };
#define NOTIFY_DONE 0x0000
#define NOTIFY_OK 0x0001
#define NOTIFY_BAD 0x8002

/* ---- linux/io.h: register/BAR access through the owner (port.c) --------- */
void __iomem *ciuki_nv61_ioremap(resource_size_t offset, resource_size_t size);
void ciuki_nv61_iounmap(volatile void __iomem *addr);
u8 ciuki_nv61_ioread8(const volatile void __iomem *addr);
u16 ciuki_nv61_ioread16(const volatile void __iomem *addr);
u32 ciuki_nv61_ioread32(const volatile void __iomem *addr);
void ciuki_nv61_iowrite8(u8 v, volatile void __iomem *addr);
void ciuki_nv61_iowrite16(u16 v, volatile void __iomem *addr);
void ciuki_nv61_iowrite32(u32 v, volatile void __iomem *addr);
#define ioremap(o, s) ciuki_nv61_ioremap((o), (s))
#define ioremap_wc(o, s) ciuki_nv61_ioremap((o), (s))
#define ioremap_uc(o, s) ciuki_nv61_ioremap((o), (s))
#define iounmap(a) ciuki_nv61_iounmap(a)
#define ioread8(a) ciuki_nv61_ioread8(a)
#define ioread16(a) ciuki_nv61_ioread16(a)
#define ioread32(a) ciuki_nv61_ioread32(a)
#define iowrite8(v, a) ciuki_nv61_iowrite8((v), (a))
#define iowrite16(v, a) ciuki_nv61_iowrite16((v), (a))
#define iowrite32(v, a) ciuki_nv61_iowrite32((v), (a))
#define ioread16be(a) swab16(ciuki_nv61_ioread16(a))
#define ioread32be(a) swab32(ciuki_nv61_ioread32(a))
#define iowrite16be(v, a) ciuki_nv61_iowrite16(swab16(v), (a))
#define iowrite32be(v, a) ciuki_nv61_iowrite32(swab32(v), (a))
#define readl(a) ciuki_nv61_ioread32(a)
#define writel(v, a) ciuki_nv61_iowrite32((v), (a))
#define readb(a) ciuki_nv61_ioread8(a)
#define writeb(v, a) ciuki_nv61_iowrite8((v), (a))
#define readw(a) ciuki_nv61_ioread16(a)
#define writew(v, a) ciuki_nv61_iowrite16((v), (a))
#define nvkm_rd08_compat(a) ciuki_nv61_ioread8(a)
static inline void memcpy_fromio(void *dst, const volatile void __iomem *src, size_t n)
{ u8 *d = dst; size_t i; for (i = 0; i < n; i++) d[i] = ioread8((const volatile u8 __iomem *)src + i); }
static inline void memcpy_toio(volatile void __iomem *dst, const void *src, size_t n)
{ const u8 *s = src; size_t i; for (i = 0; i < n; i++) iowrite8(s[i], (volatile u8 __iomem *)dst + i); }
static inline void memset_io(volatile void __iomem *dst, int c, size_t n)
{ size_t i; for (i = 0; i < n; i++) iowrite8((u8)c, (volatile u8 __iomem *)dst + i); }
struct io_mapping;
/* VGA I/O ports (nvkm_rdport/wrport for VGA CRTC/sequencer state). */
u8 ciuki_nv61_inb(unsigned long port);
void ciuki_nv61_outb(u8 v, unsigned long port);
#define inb(p) ciuki_nv61_inb(p)
#define outb(v, p) ciuki_nv61_outb((v), (p))

/* ---- pages and DMA (linux/mm.h, linux/dma-mapping.h) --------------------- */
struct page { void *virt; dma_addr_t bus; };
struct page *ciuki_nv61_alloc_page(gfp_t gfp);
void ciuki_nv61_free_page(struct page *page);
#define alloc_page(g) ciuki_nv61_alloc_page(g)
#define __free_page(p) ciuki_nv61_free_page(p)
static inline void *page_address(const struct page *p) { return p->virt; }
/* vmap: a contiguous kernel mapping of separate pages needs the owner's
 * address-space service (struct nv61_io vmap); without it the call fails
 * and nvkm reports -EFAULT, as Linux does when vmap fails. */
#define VM_MAP 0x00000004
#define PAGE_KERNEL 0
void *ciuki_nv61_vmap(struct page **pages, unsigned int count);
void ciuki_nv61_vunmap(const void *addr);
#define vmap(p, n, f, prot) ciuki_nv61_vmap((p), (n))
#define vunmap(a) ciuki_nv61_vunmap(a)
/* linux/scatterlist.h: flat tables only (no chaining); the producer is the
 * shared GPU platform's TTM page arrays. */
struct scatterlist { unsigned long page_link; unsigned int offset, length; dma_addr_t dma_address; unsigned int dma_length; };
struct sg_table { struct scatterlist *sgl; unsigned int nents, orig_nents; };
#define SG_END 0x02UL
#define sg_is_last(sg) (((sg)->page_link & SG_END) != 0)
static inline struct scatterlist *sg_next(struct scatterlist *sg) { return sg_is_last(sg) ? NULL : sg + 1; }
#define sg_dma_address(sg) ((sg)->dma_address)
#define sg_dma_len(sg) ((sg)->dma_length)
#define for_each_sg(sglist, sg, nr, __i) for (__i = 0, sg = (sglist); __i < (nr); __i++, sg = sg_next(sg))
#define for_each_sgtable_dma_sg(sgt, sg, i) for_each_sg((sgt)->sgl, sg, (sgt)->nents, i)
#define DMA_BIT_MASK(n) (((n) == 64) ? ~0ULL : ((1ULL << (n)) - 1))
enum dma_data_direction { DMA_BIDIRECTIONAL = 0, DMA_TO_DEVICE = 1, DMA_FROM_DEVICE = 2, DMA_NONE = 3 };
void *ciuki_nv61_dma_alloc_coherent(struct device *dev, size_t size, dma_addr_t *handle, gfp_t gfp);
void ciuki_nv61_dma_free_coherent(struct device *dev, size_t size, void *cpu, dma_addr_t handle);
#define dma_alloc_coherent(d, s, h, g) ciuki_nv61_dma_alloc_coherent((d), (s), (h), (g))
#define dma_free_coherent(d, s, c, h) ciuki_nv61_dma_free_coherent((d), (s), (c), (h))
static inline dma_addr_t dma_map_page(struct device *dev, struct page *p, size_t off, size_t size, enum dma_data_direction dir)
{ (void)dev; (void)size; (void)dir; return p->bus + (dma_addr_t)off; }
static inline void dma_unmap_page(struct device *dev, dma_addr_t a, size_t s, enum dma_data_direction dir) { (void)dev; (void)a; (void)s; (void)dir; }
static inline int dma_mapping_error(struct device *dev, dma_addr_t a) { (void)dev; (void)a; return 0; }
static inline int dma_set_mask_and_coherent(struct device *dev, u64 mask) { (void)dev; return mask >= DMA_BIT_MASK(32) ? 0 : -EIO; }
static inline int dma_set_mask(struct device *dev, u64 mask) { return dma_set_mask_and_coherent(dev, mask); }

/* ---- linux/pci.h (the owner's PCI function) ------------------------------ */
#define PCI_ANY_ID (~0)
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_VENDOR_ID_NVIDIA 0x10de
#define PCI_CAP_ID_AGP 0x02
#define PCI_CAP_ID_EXP 0x10
#define PCI_CAP_ID_MSI 0x05
#define PCI_COMMAND 0x04
#define PCI_COMMAND_MEMORY 0x2
#define PCI_COMMAND_MASTER 0x4
#define PCI_EXP_LNKCAP 12
#define PCI_EXP_LNKCAP_SLS 0x0000000f
#define PCI_EXP_LNKCTL2 48
#define PCI_EXP_LNKSTA 18
#define PCI_EXP_LNKSTA_CLS 0x000f
#define PCI_EXP_LNKCAP2 44
#define PCI_EXP_LNKCAP2_SLS_2_5GB 0x00000002
#define PCI_EXP_LNKCAP2_SLS_5_0GB 0x00000004
#define PCI_EXP_LNKCAP2_SLS_8_0GB 0x00000008
#define IORESOURCE_MEM 0x00000200
#define IORESOURCE_IO 0x00000100
#define DEVICE_COUNT_RESOURCE 12
struct resource { resource_size_t start, end; const char *name; unsigned long flags; };
/* include/linux/pci.h enum pci_bus_speed values (the PCIe subset). */
enum pci_bus_speed { PCIE_SPEED_2_5GT = 0x14, PCIE_SPEED_5_0GT = 0x15, PCIE_SPEED_8_0GT = 0x16,
                     PCIE_SPEED_16_0GT = 0x17, PCI_SPEED_UNKNOWN = 0xff };
struct pci_bus { unsigned char number; struct pci_dev *self; enum pci_bus_speed max_bus_speed; };
struct pci_dev {
    struct device dev;
    struct pci_bus *bus;
    unsigned int devfn;
    unsigned short vendor, device, subsystem_vendor, subsystem_device;
    unsigned int class;
    u8 revision;
    unsigned int irq;
    struct resource resource[DEVICE_COUNT_RESOURCE];
    unsigned int is_pcie:1, msi_enabled:1, enabled:1, master:1;
    u8 agp_cap;
    /* round 2: the platform ROM image (x86: the boot VGA device's shadow
     * at 0xC0000, arch/x86/pci/fixup.c pci_fixup_video) that
     * bios/shadowpci.c platform_init ioremaps; 0 when the owner has none. */
    resource_size_t rom;
    size_t romlen;
};
#define to_pci_dev(d) container_of((d), struct pci_dev, dev)
static inline resource_size_t pci_resource_start(const struct pci_dev *p, int bar) { return p->resource[bar].start; }
static inline resource_size_t pci_resource_end(const struct pci_dev *p, int bar) { return p->resource[bar].end; }
static inline unsigned long pci_resource_flags(const struct pci_dev *p, int bar) { return p->resource[bar].flags; }
static inline resource_size_t pci_resource_len(const struct pci_dev *p, int bar)
{ return p->resource[bar].end ? p->resource[bar].end - p->resource[bar].start + 1 : 0; }
static inline int pci_domain_nr(const struct pci_bus *b) { (void)b; return 0; }
static inline bool pci_is_pcie(const struct pci_dev *p) { return p->is_pcie; }
int ciuki_nv61_pci_read_config(const struct pci_dev *p, int where, u32 *val, int bytes);
int ciuki_nv61_pci_write_config(const struct pci_dev *p, int where, u32 val, int bytes);
static inline int pci_read_config_byte(const struct pci_dev *p, int w, u8 *v) { u32 x = 0; int r = ciuki_nv61_pci_read_config(p, w, &x, 1); *v = (u8)x; return r; }
static inline int pci_read_config_word(const struct pci_dev *p, int w, u16 *v) { u32 x = 0; int r = ciuki_nv61_pci_read_config(p, w, &x, 2); *v = (u16)x; return r; }
static inline int pci_read_config_dword(const struct pci_dev *p, int w, u32 *v) { return ciuki_nv61_pci_read_config(p, w, v, 4); }
static inline int pci_write_config_byte(const struct pci_dev *p, int w, u8 v) { return ciuki_nv61_pci_write_config(p, w, v, 1); }
static inline int pci_write_config_word(const struct pci_dev *p, int w, u16 v) { return ciuki_nv61_pci_write_config(p, w, v, 2); }
static inline int pci_write_config_dword(const struct pci_dev *p, int w, u32 v) { return ciuki_nv61_pci_write_config(p, w, v, 4); }
int ciuki_nv61_pci_find_capability(struct pci_dev *p, int cap);
#define pci_find_capability(p, c) ciuki_nv61_pci_find_capability((p), (c))
/* The owner enabled memory decoding before handing the function over;
 * bus mastering is the owner's decision (struct nv61_io bus_master). */
int ciuki_nv61_pci_enable_device(struct pci_dev *p);
void ciuki_nv61_pci_disable_device(struct pci_dev *p);
void ciuki_nv61_pci_set_master(struct pci_dev *p);
#define pci_enable_device(p) ciuki_nv61_pci_enable_device(p)
#define pci_disable_device(p) ciuki_nv61_pci_disable_device(p)
#define pci_set_master(p) ciuki_nv61_pci_set_master(p)
static inline int pcie_capability_read_word(struct pci_dev *p, int pos, u16 *v) { (void)p; (void)pos; *v = 0; return -EINVAL; }
static inline int pcie_capability_read_dword(struct pci_dev *p, int pos, u32 *v) { (void)p; (void)pos; *v = 0; return -EINVAL; }
static inline int pcie_capability_write_word(struct pci_dev *p, int pos, u16 v) { (void)p; (void)pos; (void)v; return -EINVAL; }
static inline int pci_enable_msi(struct pci_dev *p) { (void)p; return -ENOSYS; }
static inline void pci_disable_msi(struct pci_dev *p) { (void)p; }
static inline struct pci_dev *pci_upstream_bridge(struct pci_dev *p) { (void)p; return NULL; }
static inline void *pci_get_drvdata(struct pci_dev *p) { return p->dev.driver_data; }
static inline void pci_set_drvdata(struct pci_dev *p, void *d) { p->dev.driver_data = d; }
static inline int pci_bus_read_config_dword(struct pci_bus *b, unsigned int devfn, int w, u32 *v) { (void)b; (void)devfn; (void)w; *v = ~0u; return -ENODEV; }
static inline struct pci_dev *pci_get_domain_bus_and_slot(int d, unsigned int b, unsigned int devfn) { (void)d; (void)b; (void)devfn; return NULL; }
static inline void pci_dev_put(struct pci_dev *p) { (void)p; }
/* round 2: drivers/pci/rom.c, over the owner's copy of the expansion ROM
 * (struct nv61_io rom); the mapping is a read-only cookie window. */
int ciuki_nv61_pci_enable_rom(struct pci_dev *p);
void ciuki_nv61_pci_disable_rom(struct pci_dev *p);
void __iomem *ciuki_nv61_pci_map_rom(struct pci_dev *p, size_t *size);
void ciuki_nv61_pci_unmap_rom(struct pci_dev *p, void __iomem *rom);
#define pci_enable_rom(p) ciuki_nv61_pci_enable_rom(p)
#define pci_disable_rom(p) ciuki_nv61_pci_disable_rom(p)
#define pci_map_rom(p, s) ciuki_nv61_pci_map_rom((p), (s))
#define pci_unmap_rom(p, r) ciuki_nv61_pci_unmap_rom((p), (r))
/* ---- linux/io-mapping.h (round 2: devinit/fbmem.h maps BAR1) ------------- */
struct io_mapping { resource_size_t base; unsigned long size; void __iomem *iomem; };
struct io_mapping *ciuki_nv61_io_mapping_create_wc(resource_size_t base, unsigned long size);
void ciuki_nv61_io_mapping_free(struct io_mapping *m);
#define io_mapping_create_wc(b, s) ciuki_nv61_io_mapping_create_wc((b), (s))
#define io_mapping_free(m) ciuki_nv61_io_mapping_free(m)
static inline void __iomem *io_mapping_map_atomic_wc(struct io_mapping *m, unsigned long off)
{ return (u8 __iomem *)m->iomem + off; }
static inline void io_mapping_unmap_atomic(void __iomem *p) { (void)p; }
/* ---- linux/dmi.h (round 2: gpio/base.c quirk table) ----------------------
 * include/linux/mod_devicetable.h records. The port sees no SMBIOS table:
 * dmi_check_system matches nothing (the only table, gpio_reset_ids, names
 * an Apple MacBookPro10,1, outside the hardware baseline). */
enum dmi_field { DMI_NONE, DMI_BIOS_VENDOR, DMI_BIOS_VERSION, DMI_BIOS_DATE, DMI_BIOS_RELEASE,
                 DMI_EC_FIRMWARE_RELEASE, DMI_SYS_VENDOR, DMI_PRODUCT_NAME, DMI_PRODUCT_VERSION,
                 DMI_PRODUCT_SERIAL, DMI_PRODUCT_UUID, DMI_PRODUCT_SKU, DMI_PRODUCT_FAMILY, DMI_BOARD_VENDOR,
                 DMI_BOARD_NAME, DMI_BOARD_VERSION, DMI_BOARD_SERIAL, DMI_BOARD_ASSET_TAG };
struct dmi_strmatch { unsigned char slot:7; unsigned char exact_match:1; char substr[79]; };
struct dmi_system_id {
    int (*callback)(const struct dmi_system_id *);
    const char *ident;
    struct dmi_strmatch matches[4];
    void *driver_data;
};
#define DMI_MATCH(a, b) { .slot = a, .substr = b }
static inline int dmi_check_system(const struct dmi_system_id *list) { (void)list; return 0; }
/* ---- acpi (round 2: bios/shadowacpi.c without CONFIG_ACPI) ---------------- */
typedef void *acpi_handle;
/* ---- linux/reboot.h (round 2: therm/temp.c critical temperature) --------- */
void ciuki_nv61_orderly_poweroff(bool force);
#define orderly_poweroff(f) ciuki_nv61_orderly_poweroff(f)
/* ---- linux/kmod.h: CiukiOS loads no kernel modules ----------------------- */
#define request_module(...) (-ENOENT)
/* ---- linux/string_helpers.h ---------------------------------------------- */
static inline const char *str_yes_no(bool v) { return v ? "yes" : "no"; }
struct platform_device { struct device dev; };

/* ---- linux/interrupt.h: the handler is polled by the owner --------------- */
typedef enum irqreturn { IRQ_NONE = 0, IRQ_HANDLED = 1, IRQ_WAKE_THREAD = 2 } irqreturn_t;
typedef irqreturn_t (*irq_handler_t)(int, void *);
#define IRQF_SHARED 0x00000080
int ciuki_nv61_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev);
void ciuki_nv61_free_irq(unsigned int irq, void *dev);
#define request_irq(i, h, f, n, d) ciuki_nv61_request_irq((i), (h), (f), (n), (d))
#define free_irq(i, d) ciuki_nv61_free_irq((i), (d))
static inline void disable_irq(unsigned int irq) { (void)irq; }
static inline void enable_irq(unsigned int irq) { (void)irq; }
static inline void synchronize_irq(unsigned int irq) { (void)irq; }

/* ---- linux/firmware.h: NV30/NV40 need no firmware file ------------------- */
struct firmware { size_t size; const u8 *data; };
static inline int request_firmware(const struct firmware **fw, const char *name, struct device *dev)
{ (void)name; (void)dev; *fw = NULL; return -ENOENT; }
#define firmware_request_nowarn(fw, n, d) request_firmware((fw), (n), (d))
#define request_firmware_direct(fw, n, d) request_firmware((fw), (n), (d))
static inline void release_firmware(const struct firmware *fw) { (void)fw; }
#define MODULE_FIRMWARE(x)

/* ---- module, misc -------------------------------------------------------- */
#define EXPORT_SYMBOL(s)
#define EXPORT_SYMBOL_GPL(s)
#define MODULE_LICENSE(s)
#define MODULE_AUTHOR(s)
#define MODULE_DESCRIPTION(s)
#define MODULE_PARM_DESC(v, d)
#define module_param_named(n, v, t, p)
#define module_param(n, t, p)
#define module_init(f)
#define module_exit(f)
#define num_online_cpus() 1
#define get_order(n) order_base_2(DIV_ROUND_UP((unsigned long)(n), PAGE_SIZE))
struct seq_file;
struct dentry;
/* ---- linux/i2c.h, linux/i2c-algo-bit.h: the records nvkm's I2C subdevice
 * embeds; the I2C core itself (i2c_transfer through the adapter's
 * algorithm) is in port.c, as drivers/i2c/i2c-core-base.c __i2c_transfer. */
#define I2C_M_RD 0x0001
#define I2C_M_TEN 0x0010
#define I2C_M_DMA_SAFE 0x0200
#define I2C_M_RECV_LEN 0x0400
#define I2C_M_NO_RD_ACK 0x0800
#define I2C_M_IGNORE_NAK 0x1000
#define I2C_M_REV_DIR_ADDR 0x2000
#define I2C_M_NOSTART 0x4000
#define I2C_M_STOP 0x8000
#define I2C_SMBUS_BLOCK_MAX 32
#define I2C_FUNC_10BIT_ADDR 0x00000002
#define I2C_FUNC_PROTOCOL_MANGLING 0x00000004
#define I2C_FUNC_NOSTART 0x00000010
#define I2C_FUNC_SMBUS_BLOCK_PROC_CALL 0x00008000
#define I2C_FUNC_SMBUS_READ_BLOCK_DATA 0x01000000
#define I2C_FUNC_SMBUS_EMUL_ALL (I2C_FUNC_SMBUS_EMUL | I2C_FUNC_SMBUS_READ_BLOCK_DATA | I2C_FUNC_SMBUS_BLOCK_PROC_CALL)
#define I2C_AQ_NO_CLK_STRETCH 0x00000040
struct i2c_adapter_quirks { u64 flags; int max_num_msgs; u16 max_write_len, max_read_len, max_comb_1st_msg_len, max_comb_2nd_msg_len; };
#define I2C_MODULE_PREFIX "i2c:"
#define I2C_NAME_SIZE 20
#define I2C_FUNC_I2C 0x00000001
#define I2C_FUNC_SMBUS_EMUL 0x0eff0008
#define I2C_CLASS_DDC (1 << 3)
struct i2c_msg { u16 addr; u16 flags; u16 len; u8 *buf; };
struct i2c_adapter;
struct i2c_algorithm {
    int (*master_xfer)(struct i2c_adapter *adap, struct i2c_msg *msgs, int num);
    int (*master_xfer_atomic)(struct i2c_adapter *adap, struct i2c_msg *msgs, int num);
    u32 (*functionality)(struct i2c_adapter *adap);
};
struct i2c_adapter {
    struct module *owner;
    unsigned int class;
    const struct i2c_algorithm *algo;
    const struct i2c_adapter_quirks *quirks;
    void *algo_data;
    int timeout, retries;
    struct device dev;
    int nr;
    char name[48];
};
struct i2c_board_info { char type[I2C_NAME_SIZE]; unsigned short flags; unsigned short addr; void *platform_data; int irq; };
#define I2C_BOARD_INFO(dev_type, dev_addr) .type = dev_type, .addr = (dev_addr)
struct i2c_client { unsigned short flags; unsigned short addr; char name[I2C_NAME_SIZE]; struct i2c_adapter *adapter; struct device dev; };
struct i2c_algo_bit_data {
    void *data;
    void (*setsda)(void *data, int state);
    void (*setscl)(void *data, int state);
    int (*getsda)(void *data);
    int (*getscl)(void *data);
    int (*pre_xfer)(struct i2c_adapter *);
    void (*post_xfer)(struct i2c_adapter *);
    int udelay;
    int timeout;
    bool can_do_atomic;
};
static inline void *i2c_get_adapdata(const struct i2c_adapter *a) { return a->dev.driver_data; }
static inline void i2c_set_adapdata(struct i2c_adapter *a, void *d) { a->dev.driver_data = d; }
int ciuki_nv61_i2c_transfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num);
#define i2c_transfer(a, m, n) ciuki_nv61_i2c_transfer((a), (m), (n))
/* round 2: the i2c core entry points nvkm's buses, drivers/i2c/algos/
 * i2c-algo-bit.c (compiled unchanged) and therm/ic.c use
 * (drivers/i2c/i2c-core-base.c semantics, port.c). */
static inline u8 i2c_8bit_addr_from_msg(const struct i2c_msg *msg)
{ return (u8)((msg->addr << 1) | (msg->flags & I2C_M_RD)); }
/* Real functions (i2c-algo-bit.c passes i2c_add_adapter as a pointer);
 * the combined object keeps them local like every non-nv61_ symbol. */
int i2c_add_adapter(struct i2c_adapter *adap);
int i2c_add_numbered_adapter(struct i2c_adapter *adap);
void i2c_del_adapter(struct i2c_adapter *adap);
struct i2c_driver {
    int (*detect)(struct i2c_client *client, struct i2c_board_info *info);
    struct device_driver driver;
};
#define to_i2c_driver(d) container_of((d), struct i2c_driver, driver)
/* A client device on an adapter. No Linux I2C client driver (lm90,
 * adt7475, ...) exists in CiukiOS, so dev.driver stays NULL. */
struct i2c_client *ciuki_nv61_i2c_new_client_device(struct i2c_adapter *adap, struct i2c_board_info const *info);
void ciuki_nv61_i2c_unregister_device(struct i2c_client *client);
#define i2c_new_client_device(a, i) ciuki_nv61_i2c_new_client_device((a), (i))
#define i2c_unregister_device(c) ciuki_nv61_i2c_unregister_device(c)
int i2c_bit_add_bus(struct i2c_adapter *);
int i2c_bit_add_numbered_bus(struct i2c_adapter *);
extern const struct i2c_algorithm i2c_bit_algo;
struct acpi_device;
struct clk;
struct regulator;
struct reset_control;
struct iommu_domain;
struct agp_bridge_data;
static inline bool power_supply_is_system_supplied(void) { return true; }

#endif
