/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbstick: the Linux kernel services that the unmodified Linux v6.12.118
 * exFAT driver (third_party/linux-exfat/fs/exfat) and fs/nls/nls_base.c
 * call. Every <linux/...>, <asm/...> header those files include resolves to
 * a one-line header in this directory that includes this file, except the
 * vendored upstream headers (linux/nls.h, uapi/linux/exfat.h).
 *
 * The implementations live in ../linux_port.c; the semantics are those of
 * the Linux v6.12.118 originals named next to each group. Differences from
 * Linux, in short (build/codex/usbstick-exfat-notes.md has the full list):
 *  - no page cache and no dcache: a folio is a temporary page owned by one
 *    call (read_folio, write_begin..write_end, block_truncate_page), always
 *    zero-filled before use; dentries are call arguments only (d_find_alias
 *    finds nothing, d_splice_alias/d_instantiate attach the inode);
 *  - buffer heads are a per-mount table keyed by block number, so two
 *    sb_bread() of one block return the same buffer as in Linux. A dirty
 *    buffer is written into the shared CiukiOS block cache when its last
 *    reference is dropped, by sync/write_dirty_buffer, at the end of every
 *    port operation (long-lived buffers: the allocation bitmap, the boot
 *    sector) and by sync_blockdev; __sync_dirty_buffer with REQ_PREFLUSH /
 *    REQ_FUA brackets the write with cache barriers. A released buffer
 *    keeps its bytes (Linux keeps it in the page cache; dir.c reads an entry
 *    after brelse) on a bounded list emptied at the end of each operation;
 *  - an inode is evicted when its last reference goes (no inode LRU); a
 *    dirty inode is written first. mark_inode_dirty only flags it; the port
 *    writes dirty inodes at the end of each operation (writeback);
 *  - locks are single-thread checks: the VFS namespace lock serializes every
 *    call into the driver (fs_ro.h). A recursive mutex_lock would deadlock
 *    Linux, so it panics here;
 *  - no atime updates on read (file_accessed is a no-op), no discard, no
 *    direct I/O, no mmap, no ioctls but FAT_IOCTL_{GET,SET}_ATTRIBUTES;
 *  - credentials: one owner (uid/gid 0, umask 022), every capability.
 * Freestanding: only compiler headers; never <stddef.h> (its wchar_t would
 * collide with linux/nls.h) and never the host or kernel libc headers. */
#ifndef CIUKI_EXFAT_LINUX_H
#define CIUKI_EXFAT_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <limits.h>

/* ---- linux/types.h, linux/compiler.h ------------------------------------ */
typedef __SIZE_TYPE__ size_t;
typedef __PTRDIFF_TYPE__ ssize_t;
typedef __PTRDIFF_TYPE__ ptrdiff_t;
#define NULL ((void *)0)
#define offsetof(t, m) __builtin_offsetof(t, m)
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef u16 __le16; typedef u32 __le32; typedef u64 __le64; typedef u16 __be16; typedef u32 __be32; typedef u64 __be64;
typedef long long loff_t;
typedef u64 sector_t;
typedef u64 blkcnt_t;
typedef s64 time64_t;
typedef unsigned long pgoff_t;
typedef unsigned short umode_t;
typedef unsigned int mode_t;
typedef u32 dev_t;
typedef u32 uid_t;
typedef u32 gid_t;
typedef unsigned int gfp_t;
typedef unsigned int fmode_t;
typedef unsigned int blk_opf_t;
typedef unsigned int vm_fault_t;
typedef struct { int counter; } atomic_t;
typedef struct { s64 counter; } atomic64_t;
#define __bitwise
#define __force
#define __iomem
#define __user
#define __rcu
#define __init
#define __exit
#define __initdata
#define __cold __attribute__((cold))
#define __must_check
#define __printf(a, b) __attribute__((format(printf, a, b)))
#define __always_unused __attribute__((unused))
#define __maybe_unused __attribute__((unused))
#define __packed __attribute__((packed))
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
#define __BITS_PER_LONG BITS_PER_LONG
#define BITS_PER_BYTE 8
#define BIT(n) (1UL << (n))
#define __stringify_1(x) #x
#define __stringify(x) __stringify_1(x)

/* ---- linux/errno.h ------------------------------------------------------ */
#define EPERM 1
#define ENOENT 2
#define EIO 5
#define ENXIO 6
#define E2BIG 7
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
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define ENOTTY 25
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EMLINK 31
#define ERANGE 34
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39
#define ELOOP 40
#define ENODATA 61
#define EOVERFLOW 75
#define EILSEQ 84
#define EOPNOTSUPP 95
#define EUCLEAN 117
#define ERESTARTSYS 512
#define ENOPARAM 519
#define EIOCBQUEUED 529

/* ---- linux/err.h -------------------------------------------------------- */
#define MAX_ERRNO 4095
#define IS_ERR_VALUE(x) unlikely((unsigned long)(void *)(x) >= (unsigned long)-MAX_ERRNO)
static inline void *ERR_PTR(long error) { return (void *)error; }
static inline long PTR_ERR(const void *ptr) { return (long)ptr; }
static inline bool IS_ERR(const void *ptr) { return IS_ERR_VALUE((unsigned long)ptr); }
static inline bool IS_ERR_OR_NULL(const void *ptr) { return !ptr || IS_ERR(ptr); }
static inline void *ERR_CAST(const void *ptr) { return (void *)ptr; }
static inline int PTR_ERR_OR_ZERO(const void *ptr) { return IS_ERR(ptr) ? (int)PTR_ERR(ptr) : 0; }

/* ---- linux/kernel.h, linux/math.h, linux/minmax.h ----------------------- */
#define min(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a < _b ? _a : _b; })
#define max(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a > _b ? _a : _b; })
#define min_t(t, a, b) ({ t _a = (a); t _b = (b); _a < _b ? _a : _b; })
#define max_t(t, a, b) ({ t _a = (a); t _b = (b); _a > _b ? _a : _b; })
#define __round_mask(x, y) ((__typeof__(x))((y) - 1))
#define round_up(x, y) ((((x) - 1) | __round_mask(x, y)) + 1)
#define round_down(x, y) ((x) & ~__round_mask(x, y))
#define ALIGN_DOWN(x, a) ((x) & ~((__typeof__(x))(a) - 1))
#define ALIGN(x, a) (((x) + ((__typeof__(x))(a) - 1)) & ~((__typeof__(x))(a) - 1))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define ULONG_MAX_LINUX (~0UL)
#define U32_MAX ((u32)~0U)
#define S32_MAX ((s32)(U32_MAX >> 1))
#define LLONG_MAX_LINUX (~0ULL >> 1)
#define MAX_LFS_FILESIZE ((loff_t)LLONG_MAX)
static inline bool is_power_of_2(unsigned long n) { return n != 0 && ((n & (n - 1)) == 0); }
#define SECTOR_SIZE 512
#define SECTOR_SHIFT 9
#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL << PAGE_SHIFT)
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PATH_MAX 4096
#define NSEC_PER_SEC 1000000000L
#define NSEC_PER_MSEC 1000000L
void exfat_platform_service(void);
#define cond_resched() exfat_platform_service()
#define might_sleep() do { } while (0)

/* ---- printk (linux/printk.h); %pV is supported ------------------------- */
struct va_format { const char *fmt; va_list *va; };
#define KERN_ERR "<3>"
#define KERN_WARNING "<4>"
#define KERN_INFO "<6>"
#define KERN_DEBUG "<7>"
#define printk exfat_lx_printk
int printk(const char *fmt, ...) __printf(1, 2);
#define pr_err(fmt, ...) printk(KERN_ERR fmt, ##__VA_ARGS__)
#define pr_warn(fmt, ...) printk(KERN_WARNING fmt, ##__VA_ARGS__)
#define pr_info(fmt, ...) printk(KERN_INFO fmt, ##__VA_ARGS__)
#define pr_debug(fmt, ...) ({ if (0) printk(KERN_DEBUG fmt, ##__VA_ARGS__); 0; })
#define panic exfat_lx_panic
void panic(const char *fmt, ...) __printf(1, 2) __attribute__((noreturn));
#define WARN_ON(c) ({ bool _w = !!(c); if (unlikely(_w)) exfat_lx_warn(__FILE__, __LINE__); unlikely(_w); })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define BUG_ON(c) do { if (unlikely(c)) panic("BUG at %s:%d", __FILE__, __LINE__); } while (0)
void exfat_lx_warn(const char *file, int line);
#define lockdep_assert_held(l) exfat_lx_assert_held(&(l)->locked)
void exfat_lx_assert_held(const int *locked);

/* ---- byte order, linux/unaligned.h (little-endian targets only) --------- */
#define cpu_to_le16(x) ((__le16)(u16)(x))
#define cpu_to_le32(x) ((__le32)(u32)(x))
#define cpu_to_le64(x) ((__le64)(u64)(x))
#define le16_to_cpu(x) ((u16)(__le16)(x))
#define le32_to_cpu(x) ((u32)(__le32)(x))
#define le64_to_cpu(x) ((u64)(__le64)(x))
#define __cpu_to_le16(x) cpu_to_le16(x)
#define __le16_to_cpu(x) le16_to_cpu(x)
#define __cpu_to_be16(x) ((__be16)__builtin_bswap16((u16)(x)))
#define __be16_to_cpu(x) ((u16)__builtin_bswap16((u16)(x)))
static inline u16 get_unaligned_le16(const void *p) { const u8 *b = p; return (u16)(b[0] | b[1] << 8); }
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24; }

/* ---- linux/string.h (kernel library) ------------------------------------ */
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
#define strcmp exfat_lx_strcmp
int strcmp(const char *, const char *);
#define memchr_inv exfat_lx_memchr_inv
void *memchr_inv(const void *, int, size_t);

/* ---- bit operations (linux/bitops.h, asm-generic/bitops/le.h) ----------- */
static inline unsigned long ffz(unsigned long word) { return (unsigned long)__builtin_ctzl(~word); }
static inline unsigned int hweight_long(unsigned long w) { return (unsigned int)__builtin_popcountl(w); }
#define BITMAP_LAST_WORD_MASK(nbits) (~0UL >> (-(nbits) & (BITS_PER_LONG - 1)))
static inline void set_bit(long nr, volatile unsigned long *addr) { addr[nr / BITS_PER_LONG] |= 1UL << (nr % BITS_PER_LONG); }
static inline void clear_bit(long nr, volatile unsigned long *addr) { addr[nr / BITS_PER_LONG] &= ~(1UL << (nr % BITS_PER_LONG)); }
static inline bool test_bit(long nr, const volatile unsigned long *addr) { return (addr[nr / BITS_PER_LONG] >> (nr % BITS_PER_LONG)) & 1; }
/* Little-endian CPUs: the little-endian bit order is the native one. */
static inline void set_bit_le(int nr, void *addr) { ((u8 *)addr)[nr >> 3] |= (u8)(1u << (nr & 7)); }
static inline void clear_bit_le(int nr, void *addr) { ((u8 *)addr)[nr >> 3] &= (u8)~(1u << (nr & 7)); }
static inline int test_bit_le(int nr, const void *addr) { return (((const u8 *)addr)[nr >> 3] >> (nr & 7)) & 1; }
#define GOLDEN_RATIO_32 0x61C88647
static inline u32 hash_32(u32 val, unsigned int bits) { return (val * GOLDEN_RATIO_32) >> (32 - bits); }
#define get_random_u32 exfat_lx_get_random_u32
u32 get_random_u32(void);

/* ---- lists (linux/list.h) ------------------------------------------------ */
struct list_head { struct list_head *next, *prev; };
struct hlist_head { struct hlist_node *first; };
struct hlist_node { struct hlist_node *next, **pprev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l; l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; prev->next = n; }
static inline void list_add(struct list_head *n, struct list_head *head) { __list_add(n, head, head->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *head) { __list_add(n, head->prev, head); }
static inline void __list_del(struct list_head *prev, struct list_head *next) { next->prev = prev; prev->next = next; }
static inline void list_del(struct list_head *e) { __list_del(e->prev, e->next); e->next = e->prev = NULL; }
static inline void list_del_init(struct list_head *e) { __list_del(e->prev, e->next); INIT_LIST_HEAD(e); }
static inline void list_move(struct list_head *l, struct list_head *head) { __list_del(l->prev, l->next); list_add(l, head); }
static inline int list_empty(const struct list_head *head) { return head->next == head; }
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member); &pos->member != (head); pos = list_next_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_first_entry(head, __typeof__(*pos), member), n = list_next_entry(pos, member); \
         &pos->member != (head); pos = n, n = list_next_entry(n, member))
#define HLIST_HEAD_INIT { .first = NULL }
static inline void INIT_HLIST_HEAD(struct hlist_head *h) { h->first = NULL; }
static inline void INIT_HLIST_NODE(struct hlist_node *h) { h->next = NULL; h->pprev = NULL; }
static inline int hlist_unhashed(const struct hlist_node *h) { return !h->pprev; }
static inline void hlist_add_head(struct hlist_node *n, struct hlist_head *h)
{ struct hlist_node *first = h->first; n->next = first; if (first) first->pprev = &n->next; h->first = n; n->pprev = &h->first; }
static inline void __hlist_del(struct hlist_node *n)
{ struct hlist_node *next = n->next, **pprev = n->pprev; *pprev = next; if (next) next->pprev = pprev; }
static inline void hlist_del_init(struct hlist_node *n) { if (!hlist_unhashed(n)) { __hlist_del(n); INIT_HLIST_NODE(n); } }
#define hlist_entry(ptr, type, member) container_of(ptr, type, member)
#define hlist_entry_safe(ptr, type, member) ({ __typeof__(ptr) ____ptr = (ptr); ____ptr ? hlist_entry(____ptr, type, member) : NULL; })
#define hlist_for_each_entry(pos, head, member) \
    for (pos = hlist_entry_safe((head)->first, __typeof__(*(pos)), member); pos; \
         pos = hlist_entry_safe((pos)->member.next, __typeof__(*(pos)), member))

/* ---- locks: single-thread checks (see the header comment) -------------- */
struct mutex { int locked; };
#define mutex_init(m) ((m)->locked = 0)
#define mutex_lock exfat_lx_mutex_lock
#define mutex_unlock exfat_lx_mutex_unlock
void mutex_lock(struct mutex *);
void mutex_unlock(struct mutex *);
typedef struct { int locked; } spinlock_t;
#define DEFINE_SPINLOCK(x) spinlock_t x = { 0 }
#define spin_lock_init(l) ((l)->locked = 0)
static inline void spin_lock(spinlock_t *l) { l->locked++; }
static inline void spin_unlock(spinlock_t *l) { l->locked--; }
struct rw_semaphore { int count; };
#define init_rwsem(s) ((s)->count = 0)
static inline void down_read(struct rw_semaphore *s) { s->count++; }
static inline void up_read(struct rw_semaphore *s) { s->count--; }
static inline void down_write(struct rw_semaphore *s) { s->count++; }
static inline void up_write(struct rw_semaphore *s) { s->count--; }
struct rcu_head { struct rcu_head *next; void (*func)(struct rcu_head *); };
/* No readers can hold an RCU reference: the callback runs at once. */
static inline void call_rcu(struct rcu_head *head, void (*func)(struct rcu_head *)) { func(head); }
static inline void rcu_barrier(void) { }
#define DEFAULT_RATELIMIT_INTERVAL (5 * 1000)
#define DEFAULT_RATELIMIT_BURST 10
struct ratelimit_state { int interval, burst, printed; };
static inline void ratelimit_state_init(struct ratelimit_state *rs, int interval, int burst)
{ rs->interval = interval; rs->burst = burst; rs->printed = 0; }
/* Burst only: the first DEFAULT_RATELIMIT_BURST reports of a mount print. */
static inline int __ratelimit(struct ratelimit_state *rs) { return rs->printed < rs->burst ? (rs->printed++, 1) : 0; }

/* ---- memory (linux/slab.h, linux/mm.h) ----------------------------------- */
#define GFP_KERNEL 0u
#define GFP_NOFS 0u
#define GFP_NOIO 0u
#define __GFP_NOFAIL 0u
#define SLAB_RECLAIM_ACCOUNT 0u
#define kmalloc exfat_lx_kmalloc
#define kzalloc exfat_lx_kzalloc
#define kfree exfat_lx_kfree
#define kmalloc_array exfat_lx_kmalloc_array
#define kvmalloc_array exfat_lx_kvmalloc_array
#define kvcalloc exfat_lx_kvcalloc
#define kvfree exfat_lx_kvfree
void *kmalloc(size_t, gfp_t);
void *kzalloc(size_t, gfp_t);
void kfree(const void *);
void *kmalloc_array(size_t, size_t, gfp_t);
void *kvmalloc_array(size_t, size_t, gfp_t);
void *kvcalloc(size_t, size_t, gfp_t);
void kvfree(const void *);
struct kmem_cache;
struct kmem_cache *kmem_cache_create(const char *name, unsigned int size, unsigned int align, unsigned int flags,
                                     void (*ctor)(void *));
void *kmem_cache_alloc(struct kmem_cache *, gfp_t);
void kmem_cache_free(struct kmem_cache *, void *);
void kmem_cache_destroy(struct kmem_cache *);
#define __getname() kmalloc(PATH_MAX, GFP_KERNEL)
#define __putname(name) kfree(name)

/* ---- time (linux/time64.h, linux/time.h) -------------------------------- */
struct timespec64 { time64_t tv_sec; long tv_nsec; };
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon; long tm_year; int tm_wday, tm_yday; };
struct timezone { int tz_minuteswest, tz_dsttime; };
extern struct timezone sys_tz;
time64_t mktime64(unsigned int year, unsigned int mon, unsigned int day, unsigned int hour, unsigned int min,
                  unsigned int sec);
void time64_to_tm(time64_t totalsecs, int offset, struct tm *result);
static inline bool timespec64_equal(const struct timespec64 *a, const struct timespec64 *b)
{ return a->tv_sec == b->tv_sec && a->tv_nsec == b->tv_nsec; }

/* ---- credentials (linux/cred.h, linux/uidgid.h, linux/mnt_idmapping.h) -- */
typedef struct { uid_t val; } kuid_t;
typedef struct { gid_t val; } kgid_t;
typedef struct { uid_t val; } vfsuid_t;
typedef struct { gid_t val; } vfsgid_t;
#define GLOBAL_ROOT_UID ((kuid_t){ 0 })
#define GLOBAL_ROOT_GID ((kgid_t){ 0 })
struct user_namespace { int unused; };
extern struct user_namespace init_user_ns;
struct mnt_idmap { int unused; };
extern struct mnt_idmap nop_mnt_idmap;
static inline bool uid_eq(kuid_t a, kuid_t b) { return a.val == b.val; }
static inline bool gid_eq(kgid_t a, kgid_t b) { return a.val == b.val; }
static inline uid_t from_kuid_munged(struct user_namespace *ns, kuid_t u) { (void)ns; return u.val; }
static inline gid_t from_kgid_munged(struct user_namespace *ns, kgid_t g) { (void)ns; return g.val; }
#define current_uid() ((kuid_t){ 0 })
#define current_gid() ((kgid_t){ 0 })
#define current_fsuid() ((kuid_t){ 0 })
struct fs_struct { int umask; };
struct task_struct { struct fs_struct *fs; };
extern struct task_struct exfat_lx_current_task;
#define current (&exfat_lx_current_task)
static inline bool fatal_signal_pending(struct task_struct *t) { (void)t; return false; }
#define CAP_SYS_ADMIN 21
#define CAP_LINUX_IMMUTABLE 9
static inline bool capable(int cap) { (void)cap; return true; }
#define MAY_WRITE 0x00000002

/* ---- modules (linux/module.h, linux/init.h, linux/kmod.h) --------------- */
struct module { int unused; };
#define THIS_MODULE ((struct module *)0)
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_AUTHOR(x)
#define MODULE_ALIAS(x)
#define MODULE_ALIAS_FS(x)
#define EXPORT_SYMBOL(x)
#define EXPORT_SYMBOL_GPL(x)
/* The port runs the module's init function once, before the first mount. */
#define module_init(fn) int exfat_lx_module_init(void) { return fn(); }
#define module_exit(fn) void exfat_lx_module_exit(void) { fn(); }
int exfat_lx_module_init(void);
void exfat_lx_module_exit(void);
static inline bool try_module_get(struct module *m) { (void)m; return true; }
static inline void module_put(struct module *m) { (void)m; }
#define try_then_request_module(x, mod, ...) (x)
#define CONFIG_EXFAT_DEFAULT_IOCHARSET "utf8"
#define CONFIG_NLS_DEFAULT "iso8859-1"

/* ---- ioctl numbers (asm-generic/ioctl.h, linux/msdos_fs.h, linux/fs.h) -- */
#define _IOC(dir, type, nr, size) (((dir) << 30) | ((type) << 8) | (nr) | ((size) << 16))
#define _IOR(type, nr, size) _IOC(2U, (type), (nr), sizeof(size))
#define _IOW(type, nr, size) _IOC(1U, (type), (nr), sizeof(size))
#define _IOWR(type, nr, size) _IOC(3U, (type), (nr), sizeof(size))
#define FAT_IOCTL_GET_ATTRIBUTES _IOR('r', 0x10, __u32)
#define FAT_IOCTL_SET_ATTRIBUTES _IOW('r', 0x11, __u32)
struct fstrim_range { u64 start, len, minlen; };
#define FITRIM _IOWR('X', 121, struct fstrim_range)
/* Callers pass kernel pointers through the port; no user address space. */
#define get_user(x, ptr) ({ (x) = *(ptr); 0; })
#define put_user(x, ptr) ({ *(ptr) = (x); 0; })
static inline unsigned long copy_from_user(void *to, const void *from, unsigned long n) { memcpy(to, from, n); return 0; }
static inline unsigned long copy_to_user(void *to, const void *from, unsigned long n) { memcpy(to, from, n); return 0; }

/* ---- block device (linux/blkdev.h, linux/blk_types.h) ------------------- */
#define REQ_SYNC (1u << 11)
#define REQ_FUA (1u << 17)
#define REQ_PREFLUSH (1u << 18)
#define READ 0
#define WRITE 1
struct block_device {
    dev_t bd_dev;
    unsigned int logical_block_size;
    struct exfat_port *port;         /* the port's per-mount state */
};
static inline unsigned int bdev_logical_block_size(struct block_device *b) { return b->logical_block_size; }
static inline unsigned int bdev_max_discard_sectors(struct block_device *b) { (void)b; return 0; }
static inline unsigned int bdev_discard_granularity(struct block_device *b) { (void)b; return 0; }
static inline u64 huge_encode_dev(dev_t dev) { return dev; }
int sync_blockdev(struct block_device *);
int sync_blockdev_nowait(struct block_device *);
int sync_blockdev_range(struct block_device *, loff_t lstart, loff_t lend);
int blkdev_issue_flush(struct block_device *);
static inline int bdev_freeze(struct block_device *b) { return sync_blockdev(b); }
static inline int bdev_thaw(struct block_device *b) { (void)b; return 0; }

/* ---- forward declarations ----------------------------------------------- */
struct super_block;
struct inode;
struct dentry;
struct file;
struct folio;
struct kiocb;
struct iov_iter;
struct kstat;
struct iattr;
struct path;
struct seq_file;
struct kstatfs;
struct writeback_control;
struct readahead_control;
struct vm_area_struct;
struct vm_fault;
struct fs_context;
struct fs_parameter;
struct dir_context;
struct address_space;

/* ---- buffer heads (linux/buffer_head.h) ----------------------------------- */
enum bh_state_bits { BH_Uptodate, BH_Dirty, BH_Lock, BH_Req, BH_Mapped, BH_New, BH_Async_Read, BH_Async_Write,
                     BH_Delay, BH_Boundary, BH_Write_EIO, BH_Unwritten, BH_Quiet, BH_Meta, BH_Prio, BH_Defer_Completion };
struct buffer_head {
    unsigned long b_state;
    struct buffer_head *b_this_page;
    struct folio *b_folio;
    sector_t b_blocknr;
    size_t b_size;
    char *b_data;
    struct block_device *b_bdev;
    atomic_t b_count;
    /* port: membership of the per-mount block table, and of its list of
     * released buffers kept until the end of the port operation */
    struct hlist_node b_hash;
    struct list_head b_lru;
    unsigned char b_cached;
};
#define BUFFER_FNS(bit, name) \
    static inline void set_buffer_##name(struct buffer_head *bh) { bh->b_state |= 1UL << BH_##bit; } \
    static inline void clear_buffer_##name(struct buffer_head *bh) { bh->b_state &= ~(1UL << BH_##bit); } \
    static inline int buffer_##name(const struct buffer_head *bh) { return (bh->b_state >> BH_##bit) & 1; }
BUFFER_FNS(Uptodate, uptodate)
BUFFER_FNS(Dirty, dirty)
BUFFER_FNS(Mapped, mapped)
BUFFER_FNS(New, new)
BUFFER_FNS(Delay, delay)
BUFFER_FNS(Unwritten, unwritten)
BUFFER_FNS(Write_EIO, write_io_error)
struct buffer_head *__bread(struct super_block *, sector_t block);
static inline struct buffer_head *sb_bread(struct super_block *sb, sector_t block) { return __bread(sb, block); }
struct buffer_head *sb_getblk(struct super_block *, sector_t block);
struct buffer_head *sb_find_get_block(struct super_block *, sector_t block);
void sb_breadahead(struct super_block *, sector_t block);
void __brelse(struct buffer_head *);
static inline void brelse(struct buffer_head *bh) { if (bh) __brelse(bh); }
void __bforget(struct buffer_head *);
static inline void bforget(struct buffer_head *bh) { if (bh) __bforget(bh); }
void mark_buffer_dirty(struct buffer_head *);
int sync_dirty_buffer(struct buffer_head *);
int __sync_dirty_buffer(struct buffer_head *, blk_opf_t op_flags);
void write_dirty_buffer(struct buffer_head *, blk_opf_t op_flags);
static inline void wait_on_buffer(struct buffer_head *bh) { (void)bh; }
int bh_read(struct buffer_head *, blk_opf_t op_flags);
void map_bh(struct buffer_head *, struct super_block *, sector_t block);
int sb_set_blocksize(struct super_block *, int size);
int sb_min_blocksize(struct super_block *, int size);
typedef int (get_block_t)(struct inode *inode, sector_t iblock, struct buffer_head *bh_result, int create);
int block_write_begin(struct address_space *, loff_t pos, unsigned len, struct folio **foliop, get_block_t *);
int generic_write_end(struct file *, struct address_space *, loff_t pos, unsigned len, unsigned copied,
                      struct folio *, void *fsdata);
void folio_zero_new_buffers(struct folio *, size_t from, size_t to);
int block_truncate_page(struct address_space *, loff_t from, get_block_t *);
sector_t generic_block_bmap(struct address_space *, sector_t block, get_block_t *);
bool block_dirty_folio(struct address_space *, struct folio *);
void block_invalidate_folio(struct folio *, size_t offset, size_t length);
int buffer_migrate_folio(struct address_space *, struct folio *dst, struct folio *src, int mode);
static inline void invalidate_inode_buffers(struct inode *inode) { (void)inode; }

/* ---- folios (linux/pagemap.h, linux/highmem.h): temporary pages --------- */
#define FOLIO_UPTODATE 1ul
struct folio {
    char *data;
    pgoff_t index;
    struct address_space *mapping;
    unsigned long flags;
    struct buffer_head bhs[PAGE_SIZE / SECTOR_SIZE]; /* the folio's buffers, one per block */
    unsigned int nr_bhs;
};
static inline void *folio_address(const struct folio *f) { return f->data; }
static inline size_t folio_size(const struct folio *f) { (void)f; return PAGE_SIZE; }
static inline loff_t folio_pos(const struct folio *f) { return (loff_t)f->index << PAGE_SHIFT; }
static inline size_t offset_in_folio(const struct folio *f, loff_t pos) { (void)f; return (size_t)(pos & (PAGE_SIZE - 1)); }
static inline bool folio_test_uptodate(const struct folio *f) { return f->flags & FOLIO_UPTODATE; }
static inline void folio_mark_uptodate(struct folio *f) { f->flags |= FOLIO_UPTODATE; }
static inline void folio_zero_segment(struct folio *f, size_t start, size_t end)
{ if (end > start) memset(f->data + start, 0, end - start); }
static inline void folio_zero_segments(struct folio *f, size_t s1, size_t e1, size_t s2, size_t e2)
{ folio_zero_segment(f, s1, e1); folio_zero_segment(f, s2, e2); }
static inline void folio_zero_range(struct folio *f, size_t start, size_t len) { folio_zero_segment(f, start, start + len); }
/* linux/pagemap.h folio_buffers: the folio's buffer list, NULL without. */
static inline struct buffer_head *folio_buffers(struct folio *f) { return f->nr_bhs ? &f->bhs[0] : NULL; }
static inline void folio_set_bh(struct buffer_head *bh, struct folio *folio, unsigned long offset)
{ bh->b_folio = folio; bh->b_data = folio_address(folio) + offset; }

/* ---- address spaces (linux/fs.h) ------------------------------------------ */
struct address_space_operations {
    bool (*dirty_folio)(struct address_space *, struct folio *);
    void (*invalidate_folio)(struct folio *, size_t offset, size_t len);
    int (*read_folio)(struct file *, struct folio *);
    void (*readahead)(struct readahead_control *);
    int (*writepages)(struct address_space *, struct writeback_control *);
    int (*write_begin)(struct file *, struct address_space *, loff_t pos, unsigned len, struct folio **foliop,
                       void **fsdata);
    int (*write_end)(struct file *, struct address_space *, loff_t pos, unsigned len, unsigned copied,
                     struct folio *folio, void *fsdata);
    ssize_t (*direct_IO)(struct kiocb *, struct iov_iter *);
    sector_t (*bmap)(struct address_space *, sector_t);
    int (*migrate_folio)(struct address_space *, struct folio *dst, struct folio *src, int mode);
};
struct address_space {
    struct inode *host;
    const struct address_space_operations *a_ops;
    unsigned long nrpages;
};
struct readahead_control {
    struct file *file;
    struct address_space *mapping;
    pgoff_t _index;
    unsigned int _nr_pages;
    /* port: the folios of the window, in index order */
    struct folio **folios;
};
static inline loff_t readahead_pos(struct readahead_control *rac) { return (loff_t)rac->_index * PAGE_SIZE; }
static inline size_t readahead_length(struct readahead_control *rac) { return (size_t)rac->_nr_pages * PAGE_SIZE; }
int mpage_read_folio(struct folio *, get_block_t *);
void mpage_readahead(struct readahead_control *, get_block_t *);
enum writeback_sync_modes { WB_SYNC_NONE, WB_SYNC_ALL };
struct writeback_control { enum writeback_sync_modes sync_mode; long nr_to_write; };
int mpage_writepages(struct address_space *, struct writeback_control *, get_block_t *);
ssize_t blockdev_direct_IO(struct kiocb *, struct inode *, struct iov_iter *, get_block_t *);
static inline void truncate_inode_pages(struct address_space *m, loff_t lstart) { (void)m; (void)lstart; }
static inline void truncate_pagecache(struct inode *inode, loff_t newsize) { (void)inode; (void)newsize; }
static inline void balance_dirty_pages_ratelimited(struct address_space *m) { (void)m; }

/* ---- inodes (linux/fs.h) ------------------------------------------------- */
#define S_IFMT 00170000
#define S_IFLNK 0120000
#define S_IFREG 0100000
#define S_IFDIR 0040000
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_SYNC 1u
#define S_DIRSYNC 0x10000u
#define I_DIRTY_SYNC (1u << 0)
#define I_DIRTY_DATASYNC (1u << 1)
#define I_DIRTY_PAGES (1u << 2)
#define I_DIRTY (I_DIRTY_SYNC | I_DIRTY_DATASYNC)
#define I_DIRTY_ALL (I_DIRTY | I_DIRTY_PAGES)
#define I_NEW (1u << 3)
#define I_WILL_FREE (1u << 4)
#define I_FREEING (1u << 5)
#define I_CLEAR (1u << 6)
struct inode_operations;
struct file_operations;
struct inode {
    umode_t i_mode;
    unsigned short i_opflags;
    kuid_t i_uid;
    kgid_t i_gid;
    unsigned int i_flags;
    const struct inode_operations *i_op;
    struct super_block *i_sb;
    struct address_space *i_mapping;
    unsigned long i_ino;
    unsigned int i_nlink;
    dev_t i_rdev;
    loff_t i_size;
    struct timespec64 __i_atime, __i_mtime, __i_ctime;
    blkcnt_t i_blocks;
    u8 i_blkbits;
    unsigned long i_state;
    u64 i_version;
    atomic_t i_count;
    u32 i_generation;
    const struct file_operations *i_fop;
    struct address_space i_data;
    struct list_head i_sb_list;
    struct hlist_node i_hash;
    void *i_private;
};
static inline loff_t i_size_read(const struct inode *inode) { return inode->i_size; }
/* linux/fs.h i_blocksize */
static inline unsigned int i_blocksize(const struct inode *node) { return 1u << node->i_blkbits; }
static inline void i_size_write(struct inode *inode, loff_t size) { inode->i_size = size; }
static inline void set_nlink(struct inode *inode, unsigned int nlink) { inode->i_nlink = nlink; }
static inline void inc_nlink(struct inode *inode) { inode->i_nlink++; }
static inline void drop_nlink(struct inode *inode) { WARN_ON(inode->i_nlink == 0); if (inode->i_nlink) inode->i_nlink--; }
static inline void clear_nlink(struct inode *inode) { inode->i_nlink = 0; }
static inline struct timespec64 inode_get_atime(const struct inode *inode) { return inode->__i_atime; }
static inline struct timespec64 inode_get_mtime(const struct inode *inode) { return inode->__i_mtime; }
static inline struct timespec64 inode_get_ctime(const struct inode *inode) { return inode->__i_ctime; }
static inline struct timespec64 inode_set_atime_to_ts(struct inode *inode, struct timespec64 ts) { inode->__i_atime = ts; return ts; }
static inline struct timespec64 inode_set_mtime_to_ts(struct inode *inode, struct timespec64 ts) { inode->__i_mtime = ts; return ts; }
static inline struct timespec64 inode_set_ctime_to_ts(struct inode *inode, struct timespec64 ts) { inode->__i_ctime = ts; return ts; }
struct timespec64 current_time(struct inode *);
struct timespec64 inode_set_ctime_current(struct inode *);
struct timespec64 simple_inode_init_ts(struct inode *);
/* linux/iversion.h: the counter without the "queried" flag. */
static inline void inode_set_iversion(struct inode *inode, u64 val) { inode->i_version = val; }
static inline bool inode_inc_iversion(struct inode *inode) { inode->i_version++; return true; }
static inline u64 inode_peek_iversion_raw(const struct inode *inode) { return inode->i_version; }
static inline u64 inode_query_iversion(struct inode *inode) { return inode->i_version; }
static inline bool inode_eq_iversion(const struct inode *inode, u64 old) { return inode->i_version == old; }
#define IS_SYNC(inode) (((inode)->i_sb->s_flags & SB_SYNCHRONOUS) || ((inode)->i_flags & S_SYNC))
#define IS_DIRSYNC(inode) (((inode)->i_sb->s_flags & (SB_SYNCHRONOUS | SB_DIRSYNC)) || ((inode)->i_flags & (S_SYNC | S_DIRSYNC)))
#define inode_needs_sync(inode) (IS_SYNC(inode) || (S_ISDIR((inode)->i_mode) && IS_DIRSYNC(inode)))
#define mark_inode_dirty exfat_lx_mark_inode_dirty
void mark_inode_dirty(struct inode *);
int write_inode_now(struct inode *, int sync);
struct inode *new_inode(struct super_block *);
void *alloc_inode_sb(struct super_block *, struct kmem_cache *, gfp_t);
void inode_init_once(struct inode *);
void iput(struct inode *);
struct inode *igrab(struct inode *);
unsigned long iunique(struct super_block *, unsigned long max_reserved);
void insert_inode_hash(struct inode *);
void clear_inode(struct inode *);
int inode_newsize_ok(const struct inode *, loff_t offset);
void truncate_setsize(struct inode *, loff_t newsize);
static inline void inode_lock(struct inode *inode) { (void)inode; }
static inline void inode_unlock(struct inode *inode) { (void)inode; }
static inline int inode_trylock(struct inode *inode) { (void)inode; return 1; }
static inline void inode_lock_shared(struct inode *inode) { (void)inode; }
static inline void inode_unlock_shared(struct inode *inode) { (void)inode; }
static inline struct user_namespace *i_user_ns(const struct inode *inode) { (void)inode; return &init_user_ns; }
static inline vfsuid_t i_uid_into_vfsuid(struct mnt_idmap *idmap, const struct inode *inode)
{ (void)idmap; return (vfsuid_t){ inode->i_uid.val }; }
static inline vfsgid_t i_gid_into_vfsgid(struct mnt_idmap *idmap, const struct inode *inode)
{ (void)idmap; return (vfsgid_t){ inode->i_gid.val }; }
static inline bool vfsuid_eq_kuid(vfsuid_t a, kuid_t b) { return a.val == b.val; }
static inline bool vfsgid_in_group_p(vfsgid_t g) { return g.val == 0; }
static inline kuid_t from_vfsuid(struct mnt_idmap *idmap, struct user_namespace *ns, vfsuid_t u)
{ (void)idmap; (void)ns; return (kuid_t){ u.val }; }
static inline kgid_t from_vfsgid(struct mnt_idmap *idmap, struct user_namespace *ns, vfsgid_t g)
{ (void)idmap; (void)ns; return (kgid_t){ g.val }; }

/* ---- attributes (linux/fs.h, linux/stat.h, linux/statfs.h) -------------- */
#define ATTR_MODE (1u << 0)
#define ATTR_UID (1u << 1)
#define ATTR_GID (1u << 2)
#define ATTR_SIZE (1u << 3)
#define ATTR_ATIME (1u << 4)
#define ATTR_MTIME (1u << 5)
#define ATTR_CTIME (1u << 6)
#define ATTR_ATIME_SET (1u << 7)
#define ATTR_MTIME_SET (1u << 8)
#define ATTR_FORCE (1u << 9)
#define ATTR_TIMES_SET (1u << 16)
struct iattr {
    unsigned int ia_valid;
    umode_t ia_mode;
    union { kuid_t ia_uid; vfsuid_t ia_vfsuid; };
    union { kgid_t ia_gid; vfsgid_t ia_vfsgid; };
    loff_t ia_size;
    struct timespec64 ia_atime, ia_mtime, ia_ctime;
};
int setattr_prepare(struct mnt_idmap *, struct dentry *, struct iattr *);
void setattr_copy(struct mnt_idmap *, struct inode *, const struct iattr *);
#define STATX_BTIME 0x00000800U
struct kstat {
    u32 result_mask;
    umode_t mode;
    unsigned int nlink;
    u32 blksize;
    u64 ino;
    dev_t dev;
    kuid_t uid;
    kgid_t gid;
    loff_t size;
    struct timespec64 atime, mtime, ctime, btime;
    u64 blocks;
};
void generic_fillattr(struct mnt_idmap *, u32 request_mask, struct inode *, struct kstat *);
typedef struct { int val[2]; } __kernel_fsid_t;
struct kstatfs {
    long f_type, f_bsize;
    u64 f_blocks, f_bfree, f_bavail, f_files, f_ffree;
    __kernel_fsid_t f_fsid;
    long f_namelen, f_frsize, f_flags;
};
static inline __kernel_fsid_t u64_to_fsid(u64 v) { return (__kernel_fsid_t){ { (int)(u32)v, (int)(u32)(v >> 32) } }; }

/* ---- dentries (linux/dcache.h, linux/namei.h) ---------------------------- */
#define HASH_LEN_DECLARE u32 hash; u32 len
struct qstr {
    union { struct { HASH_LEN_DECLARE; }; u64 hash_len; };
    const unsigned char *name;
};
#define QSTR_INIT(n, l) { { { .len = l } }, .name = n }
#define DCACHE_DISCONNECTED (1u << 5)
#define DCACHE_PORT_ALLOCATED (1u << 30) /* port: d_make_root's dentry, freed by dput */
struct dentry_operations;
struct dentry {
    unsigned int d_flags;
    spinlock_t d_lock;
    struct dentry *d_parent;
    struct qstr d_name;
    struct inode *d_inode;
    struct super_block *d_sb;
    void *d_fsdata;
    const struct dentry_operations *d_op;
    int d_count;
};
struct dentry_operations {
    int (*d_revalidate)(struct dentry *, unsigned int);
    int (*d_hash)(const struct dentry *, struct qstr *);
    int (*d_compare)(const struct dentry *, unsigned int, const char *, const struct qstr *);
};
static inline struct inode *d_inode(const struct dentry *d) { return d->d_inode; }
static inline struct inode *d_backing_inode(const struct dentry *d) { return d->d_inode; }
static inline bool d_really_is_positive(const struct dentry *d) { return d->d_inode != NULL; }
static inline int d_unhashed(const struct dentry *d) { (void)d; return 0; }
static inline void d_drop(struct dentry *d) { (void)d; }
static inline void d_rehash(struct dentry *d) { (void)d; }
static inline void d_move(struct dentry *a, struct dentry *b) { (void)a; (void)b; }
#define IS_ROOT(x) ((x) == (x)->d_parent)
struct dentry *d_splice_alias(struct inode *, struct dentry *);
struct dentry *d_find_alias(struct inode *);
void d_instantiate(struct dentry *, struct inode *);
struct dentry *d_make_root(struct inode *);
struct dentry *dget(struct dentry *);
void dput(struct dentry *);
#define init_name_hash(salt) (unsigned long)(salt)
static inline unsigned long partial_name_hash(unsigned long c, unsigned long prevhash)
{ return (prevhash + (c << 4) + (c >> (8 * sizeof(prevhash) - 4))) * 11; }
static inline unsigned int end_name_hash(unsigned long hash) { return hash_32((u32)hash, 32); }
#define LOOKUP_RCU 0x0040
#define LOOKUP_CREATE 0x0200
#define LOOKUP_RENAME_TARGET 0x0800
#define RENAME_NOREPLACE (1 << 0)
void simple_rename_timestamp(struct inode *old_dir, struct dentry *old_dentry, struct inode *new_dir,
                             struct dentry *new_dentry);

/* ---- files (linux/fs.h, linux/uio.h) -------------------------------------- */
struct vfsmount { int unused; };
struct path { struct vfsmount *mnt; struct dentry *dentry; };
struct file {
    struct path f_path;
    struct inode *f_inode;
    struct address_space *f_mapping;
    const struct file_operations *f_op;
    unsigned int f_flags;
    loff_t f_pos;
};
static inline struct inode *file_inode(const struct file *f) { return f->f_inode; }
static inline struct mnt_idmap *file_mnt_idmap(const struct file *f) { (void)f; return &nop_mnt_idmap; }
static inline int mnt_want_write_file(struct file *f) { (void)f; return 0; }
static inline void mnt_drop_write_file(struct file *f) { (void)f; }
static inline void file_accessed(struct file *f) { (void)f; }
static inline int security_inode_setattr(struct mnt_idmap *m, struct dentry *d, struct iattr *a)
{ (void)m; (void)d; (void)a; return 0; }
static inline void fsnotify_change(struct dentry *d, unsigned int ia_valid) { (void)d; (void)ia_valid; }
#define IOCB_APPEND (1 << 1)
#define IOCB_DIRECT (1 << 2)
#define IOCB_DSYNC (1 << 4)
#define IOCB_SYNC (1 << 5)
struct kiocb { struct file *ki_filp; loff_t ki_pos; int ki_flags; };
static inline bool iocb_is_dsync(const struct kiocb *iocb) { return (iocb->ki_flags & (IOCB_DSYNC | IOCB_SYNC)) != 0; }
/* A flat kernel buffer (ITER_KVEC with one segment). */
struct iov_iter { unsigned char data_source; char *base; size_t count; size_t done; };
static inline size_t iov_iter_count(const struct iov_iter *i) { return i->count; }
static inline int iov_iter_rw(const struct iov_iter *i) { return i->data_source ? WRITE : READ; }
/* lib/iov_iter.c iov_iter_alignment (one kvec segment): address | length. */
static inline unsigned long iov_iter_alignment(const struct iov_iter *i)
{ return i->count ? (unsigned long)(uintptr_t)(i->base + i->done) | (unsigned long)i->count : 0; }
void iov_iter_revert(struct iov_iter *, size_t bytes);
size_t iov_iter_zero(size_t bytes, struct iov_iter *);
ssize_t generic_write_checks(struct kiocb *, struct iov_iter *);
ssize_t __generic_file_write_iter(struct kiocb *, struct iov_iter *);
ssize_t generic_file_read_iter(struct kiocb *, struct iov_iter *);
int vfs_fsync_range(struct file *, loff_t start, loff_t end, int datasync);
/* linux/fs.h generic_write_sync (v6.12.118): a DSYNC/SYNC write is made
 * durable over the bytes just written. */
static inline ssize_t generic_write_sync(struct kiocb *iocb, ssize_t count)
{
    if (iocb_is_dsync(iocb)) {
        int ret = vfs_fsync_range(iocb->ki_filp, iocb->ki_pos - count, iocb->ki_pos - 1,
                                  (iocb->ki_flags & IOCB_SYNC) ? 0 : 1);
        if (ret) return ret;
    }
    return count;
}
int __generic_file_fsync(struct file *, loff_t start, loff_t end, int datasync);
loff_t generic_file_llseek(struct file *, loff_t offset, int whence);
ssize_t generic_read_dir(struct file *, char *buf, size_t siz, loff_t *ppos);
struct pipe_inode_info;
ssize_t filemap_splice_read(struct file *, loff_t *ppos, struct pipe_inode_info *, size_t len, unsigned int flags);
ssize_t iter_file_splice_write(struct pipe_inode_info *, struct file *, loff_t *ppos, size_t len, unsigned int flags);

/* ---- mmap (linux/mm.h): declared for the operation tables only ---------- */
#define VM_FAULT_SIGBUS 0x000002
#define VM_FAULT_RETRY 0x000400
struct vm_operations_struct;
struct vm_area_struct {
    unsigned long vm_start, vm_end;
    pgoff_t vm_pgoff;
    struct file *vm_file;
    const struct vm_operations_struct *vm_ops;
};
struct vm_fault { struct vm_area_struct *vma; };
struct vm_operations_struct {
    vm_fault_t (*fault)(struct vm_fault *);
    vm_fault_t (*map_pages)(struct vm_fault *, pgoff_t start, pgoff_t end);
    vm_fault_t (*page_mkwrite)(struct vm_fault *);
};
static inline vm_fault_t vmf_fs_error(int err) { (void)err; return VM_FAULT_SIGBUS; }
vm_fault_t filemap_fault(struct vm_fault *);
vm_fault_t filemap_map_pages(struct vm_fault *, pgoff_t start, pgoff_t end);
vm_fault_t filemap_page_mkwrite(struct vm_fault *);

/* ---- directory iteration (linux/fs.h, fs/readdir.c) --------------------- */
#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8
struct dir_context;
typedef bool (*filldir_t)(struct dir_context *, const char *, int, loff_t, u64, unsigned);
struct dir_context { filldir_t actor; loff_t pos; };
static inline bool dir_emit(struct dir_context *ctx, const char *name, int namelen, u64 ino, unsigned type)
{ return ctx->actor(ctx, name, namelen, ctx->pos, ino, type); }
static inline bool dir_emit_dot(struct file *file, struct dir_context *ctx)
{ return ctx->actor(ctx, ".", 1, ctx->pos, file->f_path.dentry->d_inode->i_ino, DT_DIR); }
static inline bool dir_emit_dotdot(struct file *file, struct dir_context *ctx)
{ return ctx->actor(ctx, "..", 2, ctx->pos, file->f_path.dentry->d_parent->d_inode->i_ino, DT_DIR); }
static inline bool dir_emit_dots(struct file *file, struct dir_context *ctx)
{
    if (ctx->pos == 0) { if (!dir_emit_dot(file, ctx)) return false; ctx->pos = 1; }
    if (ctx->pos == 1) { if (!dir_emit_dotdot(file, ctx)) return false; ctx->pos = 2; }
    return true;
}
/* fs/readdir.c: the caller holds no inode lock to upgrade. */
static inline int wrap_directory_iterator(struct file *file, struct dir_context *ctx,
                                          int (*iter)(struct file *, struct dir_context *))
{ return iter(file, ctx); }
#define WRAP_DIR_ITER(x) \
    static int shared_##x(struct file *file, struct dir_context *ctx) { return wrap_directory_iterator(file, ctx, x); }

/* ---- operation tables (linux/fs.h) ---------------------------------------- */
struct file_operations {
    struct module *owner;
    loff_t (*llseek)(struct file *, loff_t, int);
    ssize_t (*read)(struct file *, char *, size_t, loff_t *);
    ssize_t (*read_iter)(struct kiocb *, struct iov_iter *);
    ssize_t (*write_iter)(struct kiocb *, struct iov_iter *);
    int (*iterate_shared)(struct file *, struct dir_context *);
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    long (*compat_ioctl)(struct file *, unsigned int, unsigned long);
    int (*mmap)(struct file *, struct vm_area_struct *);
    int (*fsync)(struct file *, loff_t, loff_t, int datasync);
    ssize_t (*splice_read)(struct file *, loff_t *, struct pipe_inode_info *, size_t, unsigned int);
    ssize_t (*splice_write)(struct pipe_inode_info *, struct file *, loff_t *, size_t, unsigned int);
};
struct inode_operations {
    struct dentry *(*lookup)(struct inode *, struct dentry *, unsigned int);
    int (*create)(struct mnt_idmap *, struct inode *, struct dentry *, umode_t, bool);
    int (*unlink)(struct inode *, struct dentry *);
    int (*mkdir)(struct mnt_idmap *, struct inode *, struct dentry *, umode_t);
    int (*rmdir)(struct inode *, struct dentry *);
    int (*rename)(struct mnt_idmap *, struct inode *, struct dentry *, struct inode *, struct dentry *, unsigned int);
    int (*setattr)(struct mnt_idmap *, struct dentry *, struct iattr *);
    int (*getattr)(struct mnt_idmap *, const struct path *, struct kstat *, u32, unsigned int);
};
struct super_operations {
    struct inode *(*alloc_inode)(struct super_block *sb);
    void (*destroy_inode)(struct inode *);
    void (*free_inode)(struct inode *);
    int (*write_inode)(struct inode *, struct writeback_control *wbc);
    void (*evict_inode)(struct inode *);
    void (*put_super)(struct super_block *);
    int (*sync_fs)(struct super_block *sb, int wait);
    int (*statfs)(struct dentry *, struct kstatfs *);
    int (*show_options)(struct seq_file *, struct dentry *);
    void (*shutdown)(struct super_block *sb);
};

/* ---- super blocks (linux/fs.h, linux/fs_context.h, linux/fs_parser.h) --- */
#define SB_RDONLY (1UL << 0)
#define SB_SYNCHRONOUS (1UL << 4)
#define SB_DIRSYNC (1UL << 7)
#define SB_NODIRATIME (1UL << 11)
#define SB_ACTIVE (1UL << 30)
#define FS_REQUIRES_DEV 1
#define FS_ALLOW_IDMAP 32
#define EXFAT_SUPER_MAGIC 0x2011BAB0UL
struct file_system_type;
struct super_block {
    unsigned char s_blocksize_bits;
    unsigned long s_blocksize;
    loff_t s_maxbytes;
    struct file_system_type *s_type;
    const struct super_operations *s_op;
    unsigned long s_flags;
    unsigned long s_magic;
    struct dentry *s_root;
    struct block_device *s_bdev;
    void *s_fs_info;
    u32 s_time_gran;
    time64_t s_time_min, s_time_max;
    char s_id[32];
    const struct dentry_operations *s_d_op;
    struct list_head s_inodes;
};
static inline bool sb_rdonly(const struct super_block *sb) { return sb->s_flags & SB_RDONLY; }
int sync_filesystem(struct super_block *);
struct fs_parameter_spec;
struct fs_context_operations {
    void (*free)(struct fs_context *fc);
    int (*dup)(struct fs_context *fc, struct fs_context *src_fc);
    int (*parse_param)(struct fs_context *fc, struct fs_parameter *param);
    int (*parse_monolithic)(struct fs_context *fc, void *data);
    int (*get_tree)(struct fs_context *fc);
    int (*reconfigure)(struct fs_context *fc);
};
enum fs_context_purpose { FS_CONTEXT_FOR_MOUNT, FS_CONTEXT_FOR_SUBMOUNT, FS_CONTEXT_FOR_RECONFIGURE };
struct fs_context {
    const struct fs_context_operations *ops;
    enum fs_context_purpose purpose;
    struct file_system_type *fs_type;
    void *fs_private;
    struct dentry *root;
    void *s_fs_info;
    unsigned int sb_flags;
    unsigned int sb_flags_mask;
    /* port: the block device the tree is built on */
    struct block_device *bdev;
};
struct file_system_type {
    const char *name;
    int fs_flags;
    int (*init_fs_context)(struct fs_context *);
    const struct fs_parameter_spec *parameters;
    void (*kill_sb)(struct super_block *);
    struct module *owner;
};
int register_filesystem(struct file_system_type *);
int unregister_filesystem(struct file_system_type *);
int get_tree_bdev(struct fs_context *fc, int (*fill_super)(struct super_block *sb, struct fs_context *fc));
void kill_block_super(struct super_block *sb);
enum fs_value_type { fs_value_is_undefined, fs_value_is_flag, fs_value_is_string };
struct fs_parameter {
    const char *key;
    enum fs_value_type type : 8;
    union { char *string; void *blob; };
    size_t size;
    int dirfd;
};
struct fs_parse_result {
    bool negated;
    union { bool boolean; int int_32; unsigned int uint_32; u64 uint_64; kuid_t uid; kgid_t gid; };
};
struct fs_parameter_spec;
typedef int fs_param_type(struct fs_context *, const struct fs_parameter_spec *, struct fs_parameter *,
                          struct fs_parse_result *);
fs_param_type fs_param_is_bool, fs_param_is_u32, fs_param_is_s32, fs_param_is_u64, fs_param_is_enum,
    fs_param_is_string, fs_param_is_blob, fs_param_is_fd, fs_param_is_uid, fs_param_is_gid;
struct fs_parameter_spec {
    const char *name;
    fs_param_type *type;
    u8 opt;
    unsigned short flags;
    const void *data;
};
struct constant_table { const char *name; int value; };
#define fs_param_neg_with_no 0x0002
#define fs_param_can_be_empty 0x0004
#define fs_param_deprecated 0x0008
#define __fsparam(TYPE, NAME, OPT, FLAGS, DATA) { .name = NAME, .opt = OPT, .type = TYPE, .flags = FLAGS, .data = DATA }
#define fsparam_flag(NAME, OPT) __fsparam(NULL, NAME, OPT, 0, NULL)
#define fsparam_u32(NAME, OPT) __fsparam(fs_param_is_u32, NAME, OPT, 0, NULL)
#define fsparam_u32oct(NAME, OPT) __fsparam(fs_param_is_u32, NAME, OPT, 0, (void *)8)
#define fsparam_s32(NAME, OPT) __fsparam(fs_param_is_s32, NAME, OPT, 0, NULL)
#define fsparam_enum(NAME, OPT, array) __fsparam(fs_param_is_enum, NAME, OPT, 0, array)
#define fsparam_string(NAME, OPT) __fsparam(fs_param_is_string, NAME, OPT, 0, NULL)
#define fsparam_uid(NAME, OPT) __fsparam(fs_param_is_uid, NAME, OPT, 0, NULL)
#define fsparam_gid(NAME, OPT) __fsparam(fs_param_is_gid, NAME, OPT, 0, NULL)
int fs_parse(struct fs_context *fc, const struct fs_parameter_spec *desc, struct fs_parameter *param,
             struct fs_parse_result *result);

/* ---- seq_file (linux/seq_file.h): show_options only --------------------- */
struct seq_file { char *buf; size_t size, count; };
void seq_printf(struct seq_file *, const char *fmt, ...) __printf(2, 3);
void seq_puts(struct seq_file *, const char *s);

/* ---- discard (linux/blkdev.h) --------------------------------------------- */
static inline int sb_issue_discard(struct super_block *sb, sector_t block, sector_t nr_blocks, gfp_t gfp, unsigned long flags)
{ (void)sb; (void)block; (void)nr_blocks; (void)gfp; (void)flags; return -EOPNOTSUPP; }
#endif
