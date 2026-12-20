/* NTFS $LogFile replay (fx-ntfslog): the log replay of Linux v6.12.123
 * fs/ntfs3, as a whole, for the NTFS mount (ntfs_fs.c mount_ntfs).
 *
 * Upstream (https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git,
 * tag v6.12.123, fs/ntfs3; Copyright (C) 2019-2021 Paragon Software GmbH):
 *  - ntfs_fslog_replay.inc: fslog.c, the whole file (log_replay, do_action,
 *    the restart tables and the log record reader);
 *  - ntfs_fslog_layout.inc: ntfs.h lines 22-816 (on-disk structures);
 *  - ntfs_fslog_support.inc: the functions of upcase.c, run.c, record.c,
 *    attrlist.c, frecord.c, attrib.c, fsntfs.c, bitmap.c and inode.c that
 *    log_replay calls, whole, each with its origin;
 *  - this file: the kernel interfaces those functions use (allocation,
 *    buffer heads, the inode cache, the block device), ntfs_read_mft
 *    (inode.c) reduced to what the replay reads, the boot sector parse and
 *    the mount order of super.c ntfs_fill_super up to the replay, and the
 *    CiukiOS additions marked below.
 * SPDX-License-Identifier: GPL-2.0-only (upstream: GPL-2.0; notices in
 * docs/licenses/linux-ntfs3-fslog-v6.12-NOTICES.txt).
 *
 * CiukiOS additions (docs/validation/fx-ntfslog.md):
 *  - only an unclean log is replayed (a client in use and no clean flag,
 *    ntfs_ro.c log_clean); a clean or empty log is left as it is;
 *  - hibernation: ntfs3 has no check; nothing is written to a volume whose
 *    hiberfil.sys holds an image (the ntfs_ro.c mount rule) or whose log is
 *    version 2.0 (Windows 8 fast startup);
 *  - undo: ntfs3 writes no compensation records, so a replay interrupted
 *    during its undo pass undoes again on the next mount. When every undo
 *    action of the open transactions gives the same result applied twice
 *    (ciuki_undo_absolute), the undo writes go to the disk as in ntfs3 and
 *    a power cut anywhere is repaired by the next replay. Otherwise (an
 *    index entry added or deleted, an attribute created or deleted, a
 *    record deallocated) the undo writes are kept in memory: the volume is
 *    marked dirty first, the clean restart area follows, then the staged
 *    writes. A cut before the clean restart area replays again from the
 *    same log; after it, the volume stays marked dirty (chkdsk), never half
 *    undone and clean;
 *  - an undo chain must go back in the log (find_client_next_lsn), so a
 *    damaged log cannot loop the undo pass;
 *  - a damaged log fails the replay instead of reading or writing outside
 *    its buffers: a log page whose update sequence does not match is BAAD
 *    (read_log_page); a record's redo and undo data lie inside it, table
 *    offsets name whole entries after the header, checkpoint tables have
 *    the entry sizes the code assumes (check_log_rec, ciuki_rt_offset_ok
 *    and the checkpoint loads); a version 0 dirty page table that cannot
 *    be converted fails instead of returning success unreplayed;
 *  - a failed allocation or device request fails the replay before the
 *    clean restart area, also where log_replay absorbs it (fake_attr, the
 *    undo pass's dropped do_action result);
 *  - ntfs_iget5 marks the volume with an error only for a lookup by name
 *    (the v6.6-v6.10 rule; see ntfs_fslog_support.inc);
 *  - $LogFile is filled with 0xFF from its end, the two restart pages last,
 *    so a cut never leaves a first page of 0xFF over a log that is not.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ciuki/ntfs_fslog.h>

/* ===================== Linux interfaces (compat) ===================== */
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef u16 __le16;
typedef u32 __le32;
typedef u64 __le64;
typedef u64 sector_t;
typedef unsigned int gfp_t;
typedef unsigned int mode_t;

#define GFP_NOFS 0u
#define GFP_KERNEL 0u

#ifndef ENOENT
#define ENOENT 2
#endif
#ifndef EIO
#define EIO 5
#endif
#ifndef ENOMEM
#define ENOMEM 12
#endif
#ifndef EBUSY
#define EBUSY 16
#endif
#ifndef EINVAL
#define EINVAL 22
#endif
#ifndef EROFS
#define EROFS 30
#endif
#ifndef EOPNOTSUPP
#define EOPNOTSUPP 95
#endif
#ifndef ESTALE
#define ESTALE 116
#endif
#define MAX_ERRNO 4095

#define memcpy __builtin_memcpy
#define memmove __builtin_memmove
#define memset __builtin_memset
#define memcmp __builtin_memcmp

#define cpu_to_le16(x) ((__le16)(x))
#define cpu_to_le32(x) ((__le32)(x))
#define cpu_to_le64(x) ((__le64)(x))
#define le16_to_cpu(x) ((u16)(x))
#define le32_to_cpu(x) ((u32)(x))
#define le64_to_cpu(x) ((u64)(x))
static inline void le16_add_cpu(__le16 *var, u16 val) { *var = (u16)(*var + val); }
static inline void le32_add_cpu(__le32 *var, u32 val) { *var += val; }

#define SECTOR_SHIFT 9
#define SECTOR_SIZE 512u
#define PAGE_SHIFT 12
#define PAGE_SIZE 4096u
#define U16_MAX 0xFFFFu
#define U32_MAX 0xFFFFFFFFu
#define U64_MAX (~0ull)
#define BITS_PER_LONG (__SIZEOF_LONG__ * 8)
#define BIT_WORD(nr) ((nr) / BITS_PER_LONG)
#define BITMAP_FIRST_WORD_MASK(start) (~0UL << ((start) & (BITS_PER_LONG - 1)))
#define BITMAP_LAST_WORD_MASK(nbits) (~0UL >> (-(nbits) & (BITS_PER_LONG - 1)))

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ALIGN(x, a) (((x) + ((__typeof__(x))(a) - 1)) & ~((__typeof__(x))(a) - 1))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define min(x, y) ({ __typeof__(x) _min1 = (x); __typeof__(y) _min2 = (y); _min1 < _min2 ? _min1 : _min2; })
#define max(x, y) ({ __typeof__(x) _max1 = (x); __typeof__(y) _max2 = (y); _max1 > _max2 ? _max1 : _max2; })
#define min_t(t, x, y) ({ t _min1 = (x); t _min2 = (y); _min1 < _min2 ? _min1 : _min2; })
#define max_t(t, x, y) ({ t _max1 = (x); t _max2 = (y); _max1 > _max2 ? _max1 : _max2; })
#define check_add_overflow(a, b, d) __builtin_add_overflow(a, b, d)
#define size_add(a, b) ({ size_t _sa; __builtin_add_overflow((size_t)(a), (size_t)(b), &_sa) ? SIZE_MAX : _sa; })
#define size_mul(a, b) ({ size_t _sm; __builtin_mul_overflow((size_t)(a), (size_t)(b), &_sm) ? SIZE_MAX : _sm; })
#define struct_size(p, member, count) \
	size_add(sizeof(*(p)), size_mul(sizeof(*(p)->member), (count)))
#define is_power_of_2(n) ((n) != 0 && (((n) & ((n) - 1)) == 0))
#define fallthrough __attribute__((__fallthrough__))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define WARN_ON(c) ({ int _w = !!(c); _w; })
/* debug.h */
#define Add2Ptr(P, I) ((void *)((u8 *)(P) + (I)))
#define PtrOffset(B, O) ((size_t)((size_t)(O) - (size_t)(B)))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#if __STDC_VERSION__ < 202311L && !defined(static_assert)
#define static_assert(e, ...) _Static_assert(e, #e)
#endif

static inline bool IS_ERR(const void *p) { return (uintptr_t)p >= (uintptr_t)-MAX_ERRNO; }
static inline long PTR_ERR(const void *p) { return (long)(intptr_t)p; }
static inline void *ERR_PTR(long e) { return (void *)(intptr_t)e; }

static inline int blksize_bits(unsigned int size)
{
	int bits = SECTOR_SHIFT;

	while ((1u << bits) < size && bits < 31)
		bits++;
	return bits;
}

/* Locks: one replay runs at a time on one volume (ntfs_fslog_replay). */
struct mutex { int unused; };
struct rw_semaphore { int unused; };
#define mutex_lock_nested(m, c) ((void)(m))
#define init_rwsem(s) ((void)(s))
#define down_read(s) ((void)(s))
#define up_read(s) ((void)(s))
#define down_write(s) ((void)(s))
#define up_write(s) ((void)(s))

struct ciuki_fslog;
static void ciuki_message(const char *text);
#define ntfs_err(sb, fmt, ...) ciuki_message(fmt)
#define ntfs_warn(sb, fmt, ...) ciuki_message(fmt)
#define ntfs_notice(sb, fmt, ...) ciuki_message(fmt)
#define ntfs_info(sb, fmt, ...) ((void)0)
#define ntfs_inode_err(inode, fmt, ...) ciuki_message(fmt)
#define ntfs_inode_warn(inode, fmt, ...) ((void)0)

/* Allocation: kmalloc and friends over the caller's memory source. */
static void *ciuki_kmalloc(size_t bytes, bool zero);
static void ciuki_kfree(const void *p);
static void *ciuki_krealloc(const void *p, size_t bytes);
#define kmalloc(n, gfp) ciuki_kmalloc((n), false)
#define kzalloc(n, gfp) ciuki_kmalloc((n), true)
#define kvmalloc(n, gfp) ciuki_kmalloc((n), false)
#define kfree(p) ciuki_kfree(p)
#define kvfree(p) ciuki_kfree(p)
#define krealloc(p, n, gfp) ciuki_krealloc((p), (n))
static void *kmemdup(const void *src, size_t len, gfp_t gfp)
{
	void *p = ciuki_kmalloc(len, false);

	if (p)
		memcpy(p, src, len);
	return p;
}
static u32 get_random_u32(void);

/* =================== on-disk structures (ntfs.h) =================== */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "ntfs_fslog_layout.inc"

/* The extern name tables of ntfs.h this unit uses (super.c values). */
static const __le16 I30_NAME[4] = { cpu_to_le16('$'), cpu_to_le16('I'), cpu_to_le16('3'), cpu_to_le16('0') };
static const __le16 BAD_NAME[4] = { cpu_to_le16('$'), cpu_to_le16('B'), cpu_to_le16('a'), cpu_to_le16('d') };
static const __le16 SDS_NAME[4] = { cpu_to_le16('$'), cpu_to_le16('S'), cpu_to_le16('D'), cpu_to_le16('S') };

/* ============ kernel and ntfs_fs.h types, reduced to what is used ============ */
#define S_IFMT 00170000u
#define S_IFDIR 0040000u
#define S_IFREG 0100000u
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define SB_RDONLY 1u
#define I_NEW 1u

struct super_block {
	unsigned long s_flags;
	u32 s_blocksize;
	u8 s_blocksize_bits;
	struct ciuki_fslog *s_bdev;    /* CiukiOS: the volume callbacks */
	struct ntfs_sb_info *s_fs_info;
	void *s_root;                  /* always NULL: the replay runs before the mount */
};
static inline bool sb_rdonly(const struct super_block *sb) { return sb->s_flags & SB_RDONLY; }

struct inode {
	unsigned long i_ino;
	mode_t i_mode;
	u32 i_state;
	u32 i_count;
	u32 i_nlink;
	u32 i_generation;
	bool bad;
	u64 i_size;
	struct super_block *i_sb;
};
static inline bool is_bad_inode(struct inode *inode) { return inode->bad; }

/* ntfs_fs.h lines 52-70 (the values used here). */
#define MAXIMUM_BYTES_PER_MFT 4096
#define MAXIMUM_SHIFT_BYTES_PER_MFT 12
#define MAXIMUM_BYTES_PER_INDEX 4096
#define MAXIMUM_SHIFT_BYTES_PER_INDEX 12
#define E_NTFS_FIXUP 555
#define E_NTFS_NONRESIDENT 556
#define E_NTFS_NOTALIGNED 557
#define E_NTFS_CORRUPT 558
#define NTFS_FLAGS_LOG_REPLAYING 0x00000008
#define NTFS_FLAGS_MFTMIRR 0x00001000
#define NTFS_FLAGS_NEED_REPLAY 0x04000000
#define NI_FLAG_DIR 0x00000040
#define NI_FLAG_RESIDENT 0x00000080
#define RUN_DEALLOCATE ((struct runs_tree *)(size_t)1)
#define run_unpack_ex run_unpack

struct ntfs_run;
struct runs_tree {
	struct ntfs_run *runs;
	size_t count;
	size_t allocated;
};

/* CiukiOS: bh[] holds block numbers (sector_t) instead of buffer heads. */
struct ntfs_buffers {
	sector_t bh[PAGE_SIZE >> SECTOR_SHIFT];
	u32 bytes;
	u32 nbufs;
	u32 off;
};

struct wnd_bitmap {
	struct runs_tree run;
	size_t nbits;
};

/* CiukiOS: ntfs_index reduced to the runs ntfs_read_mft fills. */
struct ntfs_index {
	struct runs_tree bitmap_run;
	struct runs_tree alloc_run;
};

struct ntfs_sb_info {
	struct super_block *sb;
	u32 cluster_size;
	u32 cluster_mask;
	u64 cluster_mask_inv;
	u32 record_size;
	u32 index_size;
	u8 cluster_bits;
	u8 record_bits;
	u32 flags;
	struct MFT_REC *new_rec;
	u16 *upcase;      /* NULL: ntfs3 loads $UpCase after the replay */
	struct {
		u64 lbo, lbo2;
		struct ntfs_inode *ni;
		struct wnd_bitmap bitmap;
		CLST used;
		size_t recs_mirr;
	} mft;
	struct {
		struct wnd_bitmap bitmap;
	} used;
	struct {
		u64 size;
		struct ntfs_inode *ni;
		__le16 flags;
		u8 major_ver;
		u8 minor_ver;
		bool real_dirty;
	} volume;
	struct ciuki_fslog *ciuki;    /* CiukiOS */
};

/* CiukiOS: node links the inode's records (a list instead of the rb tree). */
struct mft_inode {
	struct mft_inode *node;
	struct ntfs_sb_info *sbi;
	struct MFT_REC *mrec;
	struct ntfs_buffers nb;
	CLST rno;
	bool dirty;
};

struct ntfs_inode {
	struct mft_inode mi;
	u64 i_valid;
	u32 ni_flags;
	struct mft_inode *mi_tree;     /* CiukiOS: list of the other records */
	u8 mi_loaded;
	union {
		struct ntfs_index dir;
		struct {
			struct rw_semaphore run_lock;
			struct runs_tree run;
		} file;
	};
	struct {
		struct runs_tree run;
		struct ATTR_LIST_ENTRY *le;
		size_t size;
		bool dirty;
	} attr_list;
	struct mutex ni_lock;
	struct ntfs_inode *cache_next; /* CiukiOS: inode cache */
	struct inode vfs_inode;
};

struct cpu_str;

enum NTFS_DIRTY_FLAGS {
	NTFS_DIRTY_CLEAR = 0,
	NTFS_DIRTY_DIRTY = 1,
	NTFS_DIRTY_ERROR = 2,
};

static inline bool is_mounted(struct ntfs_sb_info *sbi) { return !!sbi->sb->s_root; }
static inline struct ntfs_inode *ntfs_i(struct inode *inode)
{
	return container_of(inode, struct ntfs_inode, vfs_inode);
}
static inline void ni_lock(struct ntfs_inode *ni) { (void)ni; }
static inline void ni_unlock(struct ntfs_inode *ni) { (void)ni; }
static inline size_t al_aligned(size_t size) { return size_add(size, 1023) & ~(size_t)1023; }
static inline void run_init(struct runs_tree *run)
{
	run->runs = NULL;
	run->count = 0;
	run->allocated = 0;
}
static inline void run_close(struct runs_tree *run)
{
	kvfree(run->runs);
	memset(run, 0, sizeof(*run));
}
static inline u64 ntfs_up_cluster(const struct ntfs_sb_info *sbi, u64 size)
{
	return (size + sbi->cluster_mask) & sbi->cluster_mask_inv;
}
static inline CLST bytes_to_cluster(const struct ntfs_sb_info *sbi, u64 size)
{
	return (size + sbi->cluster_mask) >> sbi->cluster_bits;
}
static inline void le16_sub_cpu(__le16 *var, u16 val) { *var = cpu_to_le16(le16_to_cpu(*var) - val); }
static inline void le32_sub_cpu(__le32 *var, u32 val) { *var = cpu_to_le32(le32_to_cpu(*var) - val); }
static inline void mi_clear(struct mft_inode *mi)
{
	mi->nb.nbufs = 0;
	kfree(mi->mrec);
	mi->mrec = NULL;
}

/* Declarations of the ported functions (ntfs_fs.h prototypes, static). */
static int ntfs_cmp_names(const __le16 *s1, size_t l1, const __le16 *s2, size_t l2,
			  const u16 *upcase, bool bothcase);
static bool run_lookup_entry(const struct runs_tree *run, CLST vcn, CLST *lcn,
			     CLST *len, size_t *index);
static bool run_add_entry(struct runs_tree *run, CLST vcn, CLST lcn, CLST len,
			  bool is_mft);
static bool run_get_entry(const struct runs_tree *run, size_t index, CLST *vcn,
			  CLST *lcn, CLST *len);
static int run_unpack(struct runs_tree *run, struct ntfs_sb_info *sbi, CLST ino,
		      CLST svcn, CLST evcn, CLST vcn, const u8 *run_buf,
		      int run_buf_size);
static int run_get_highest_vcn(CLST vcn, const u8 *run_buf, size_t run_buf_size,
			       u64 *highest_vcn);
static int mi_get(struct ntfs_sb_info *sbi, CLST rno, struct mft_inode **mi);
static void mi_put(struct mft_inode *mi);
static int mi_init(struct mft_inode *mi, struct ntfs_sb_info *sbi, CLST rno);
static int mi_read(struct mft_inode *mi, bool is_mft);
static struct ATTRIB *mi_enum_attr(struct ntfs_inode *ni, struct mft_inode *mi,
				   struct ATTRIB *attr);
static struct ATTRIB *mi_find_attr(struct ntfs_inode *ni, struct mft_inode *mi,
				   struct ATTRIB *attr, enum ATTR_TYPE type,
				   const __le16 *name, u8 name_len, const __le16 *id);
static inline struct ATTRIB *rec_find_attr_le(struct ntfs_inode *ni,
					      struct mft_inode *rec,
					      struct ATTR_LIST_ENTRY *le)
{
	return mi_find_attr(ni, rec, NULL, le->type, le_name(le), le->name_len,
			    &le->id);
}
static int mi_write(struct mft_inode *mi, int wait);
static int mi_format_new(struct mft_inode *mi, struct ntfs_sb_info *sbi, CLST rno,
			 __le16 flags, bool is_mft);
static void al_destroy(struct ntfs_inode *ni);
static int ntfs_load_attr_list(struct ntfs_inode *ni, struct ATTRIB *attr);
static struct ATTR_LIST_ENTRY *al_enumerate(struct ntfs_inode *ni,
					    struct ATTR_LIST_ENTRY *le);
static struct ATTR_LIST_ENTRY *al_find_ex(struct ntfs_inode *ni,
					  struct ATTR_LIST_ENTRY *le,
					  enum ATTR_TYPE type, const __le16 *name,
					  u8 name_len, const CLST *vcn);
static int ni_load_mi_ex(struct ntfs_inode *ni, CLST rno, struct mft_inode **mi);
static int ni_load_mi(struct ntfs_inode *ni, const struct ATTR_LIST_ENTRY *le,
		      struct mft_inode **mi);
static struct ATTRIB *ni_find_attr(struct ntfs_inode *ni, struct ATTRIB *attr,
				   struct ATTR_LIST_ENTRY **entry_o,
				   enum ATTR_TYPE type, const __le16 *name,
				   u8 name_len, const CLST *vcn,
				   struct mft_inode **mi);
static struct ATTRIB *ni_enum_attr_ex(struct ntfs_inode *ni, struct ATTRIB *attr,
				      struct ATTR_LIST_ENTRY **le,
				      struct mft_inode **mi);
static int ni_load_all_mi(struct ntfs_inode *ni);
static int attr_load_runs_vcn(struct ntfs_inode *ni, enum ATTR_TYPE type,
			      const __le16 *name, u8 name_len, struct runs_tree *run,
			      CLST vcn);
static bool ntfs_fix_pre_write(struct NTFS_RECORD_HEADER *rhdr, size_t bytes);
static int ntfs_fix_post_read(struct NTFS_RECORD_HEADER *rhdr, size_t bytes,
			      bool simple);
static int ntfs_loadlog_and_replay(struct ntfs_inode *ni, struct ntfs_sb_info *sbi);
static void ntfs_bad_inode(struct inode *inode, const char *hint);
#define _ntfs_bad_inode(i) ntfs_bad_inode(i, __func__)
#define make_bad_inode(i) ((i)->bad = true)
static int ntfs_set_state(struct ntfs_sb_info *sbi, enum NTFS_DIRTY_FLAGS dirty);
static int log_replay(struct ntfs_inode *ni, bool *initialized);
static int ntfs_sb_write_run(struct ntfs_sb_info *sbi, const struct runs_tree *run,
			     u64 vbo, const void *buf, size_t bytes, int sync);
static void ntfs_bitmap_set_le(void *map, unsigned int start, int len);
static void ntfs_bitmap_clear_le(void *map, unsigned int start, int len);
static struct inode *ntfs_iget5(struct super_block *sb, const struct MFT_REF *ref,
				const struct cpu_str *name);

/* Supplied below (fsntfs.c, inode.c and the VFS, adapted). */
static int ntfs_sb_read(struct super_block *sb, u64 lbo, size_t bytes, void *buffer);
static int ntfs_sb_write(struct super_block *sb, u64 lbo, size_t bytes,
			 const void *buf, int wait);
static int ntfs_read_run_nb(struct ntfs_sb_info *sbi, const struct runs_tree *run,
			    u64 vbo, void *buf, u32 bytes, struct ntfs_buffers *nb);
static int ntfs_read_bh(struct ntfs_sb_info *sbi, const struct runs_tree *run, u64 vbo,
			struct NTFS_RECORD_HEADER *rhdr, u32 bytes,
			struct ntfs_buffers *nb);
static int ntfs_get_bh(struct ntfs_sb_info *sbi, const struct runs_tree *run, u64 vbo,
		       u32 bytes, struct ntfs_buffers *nb);
static int ntfs_write_bh(struct ntfs_sb_info *sbi, struct NTFS_RECORD_HEADER *rhdr,
			 struct ntfs_buffers *nb, int sync);
static void ntfs_update_mftmirr(struct ntfs_sb_info *sbi, int wait);
static int ntfs_bio_fill_1(struct ntfs_sb_info *sbi, const struct runs_tree *run);
static struct inode *ntfs_read_mft(struct inode *inode, const struct cpu_str *name,
				   const struct MFT_REF *ref);
static struct inode *ciuki_iget5_locked(struct super_block *sb, unsigned long ino);
#define iget5_locked(sb, ino, test, set, data) ciuki_iget5_locked(sb, ino)
static struct inode *ilookup(struct super_block *sb, unsigned long ino);
static void iput(struct inode *inode);
static void iget_failed(struct inode *inode);
static int sync_blockdev(struct ciuki_fslog *c);
static int ciuki_ni_write_inode(struct inode *inode, int sync);
#define _ni_write_inode(i, w) ciuki_ni_write_inode(i, w)
#define mark_inode_dirty_sync(i) ((void)(i))
static struct mft_inode *ni_find_mi(struct ntfs_inode *ni, CLST rno);
static void ni_add_mi(struct ntfs_inode *ni, struct mft_inode *mi);

#include "ntfs_fslog_support.inc"
#pragma GCC diagnostic pop

/* ======================= the replay's context ======================= */
#define OVL_BUCKETS 256u
#define FILL_BYTES 65536u
#define ARENA_CHUNK 65536u
#define KM_CLASSES 9u        /* 32 to 8192 bytes */
#define KM_HEAD 16u
#define KM_CHUNK_HEAD ((sizeof(struct ciuki_chunk) + 15) & ~(size_t)15)
#define KM_MAGIC 0x6b6d6e74u

/* Host sanitizer builds (tests/host/fs/ntfs_fslog_harness.c): free and
 * unused bytes of the allocator's chunks are poisoned and every block gets
 * a poisoned tail, so AddressSanitizer sees accesses past a block. */
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define CIUKI_FSLOG_ASAN 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) && !defined(CIUKI_FSLOG_ASAN)
#define CIUKI_FSLOG_ASAN 1
#endif
#ifdef CIUKI_FSLOG_ASAN
void __asan_poison_memory_region(void const volatile *addr, size_t size);
void __asan_unpoison_memory_region(void const volatile *addr, size_t size);
#define KM_POISON(p, n) __asan_poison_memory_region((p), (n))
#define KM_UNPOISON(p, n) __asan_unpoison_memory_region((p), (n))
#define KM_REDZONE 16u
#else
#define KM_POISON(p, n) ((void)(p), (void)(n))
#define KM_UNPOISON(p, n) ((void)(p), (void)(n))
#define KM_REDZONE 0u
#endif

struct ciuki_ovl {
	struct ciuki_ovl *next;
	u64 sec;
	u8 data[];
};

struct ciuki_chunk {
	struct ciuki_chunk *next;
	size_t bytes;
};

struct ciuki_fslog {
	const struct ntfs_fslog_volume *vol;
	struct ntfs_fslog_report *report;
	u32 sector;              /* bytes per volume sector */
	u8 sector_bits;
	u64 sectors;
	u8 *bounce;              /* one sector */
	u8 *fill;                /* FILL_BYTES of 0xFF */
	bool staging;            /* writes go to the overlay */
	bool refuse_writes;      /* nothing more may reach the disk */
	bool marked_dirty;       /* this replay set $Volume's dirty flag */
	bool error_marked;       /* log_replay asked for NTFS_DIRTY_ERROR */
	bool alloc_failed;       /* an allocation of the replay failed */
	bool io_failed;          /* a device read or write failed */
	int replay_err;          /* log_replay's own result */
	u32 ovl_count;
	struct ciuki_ovl *ovl[OVL_BUCKETS];
	struct ntfs_inode *icache;
	/* allocator */
	struct ciuki_chunk *chunks;   /* arena chunks and large blocks */
	u8 *arena;
	size_t arena_left;
	void *free_list[KM_CLASSES]; /* size classes 32 << i */
	u64 held, peak, limit;
	bool has_limit;
	u32 seed;
	u32 log_bytes;               /* bytes of the two restart pages */
};


static struct ciuki_fslog *ciuki_current;

static void ciuki_message(const char *text)
{
	struct ciuki_fslog *c = ciuki_current;
	size_t i = 0;

	if (!c || !c->report)
		return;
	while (text[i] && i + 1 < sizeof(c->report->message)) {
		char ch = text[i];

		c->report->message[i++] = ch == '\n' ? ' ' : ch;
	}
	c->report->message[i] = 0;
}

static u32 get_random_u32(void)
{
	struct ciuki_fslog *c = ciuki_current;

	/* xorshift32 over the caller's seed (ntfs3: a random open log count). */
	c->seed ^= c->seed << 13;
	c->seed ^= c->seed >> 17;
	c->seed ^= c->seed << 5;
	return c->seed;
}

/* ---- allocation: size classes 32..8192 bytes carved from 64 KiB chunks,
 * larger blocks taken alone; every block has a 16-byte head (class or
 * size). All of it is returned at the end of the replay. ---- */
struct km_head {
	u32 magic;
	u32 cls;          /* below KM_CLASSES: class 32 << cls; KM_CLASSES: large */
	u32 bytes;        /* large: bytes taken from the source */
	u32 pad;
};

static void *ciuki_source_alloc(struct ciuki_fslog *c, size_t bytes)
{
	const struct ntfs_ro_pages *m = c->vol->memory;
	u64 pages = (bytes + 4095) / 4096;
	struct ciuki_chunk *ch;

	if (c->has_limit && c->held + pages * 4096 > c->limit)
		return NULL;
	ch = m->alloc(m->ctx, (size_t)pages * 4096);
	if (!ch)
		return NULL;
	ch->bytes = (size_t)pages * 4096;
	ch->next = c->chunks;
	c->chunks = ch;
	c->held += ch->bytes;
	if (c->held > c->peak)
		c->peak = c->held;
	return ch;
}

static void *ciuki_kmalloc(size_t bytes, bool zero)
{
	struct ciuki_fslog *c = ciuki_current;
	struct km_head *h;
	u32 cls = 0;

	if (bytes > 0x40000000u) {
		c->alloc_failed = true;
		return NULL;
	}
	while (cls < KM_CLASSES && (32u << cls) < bytes + KM_HEAD + KM_REDZONE)
		cls++;
	if (cls == KM_CLASSES) {
		/* Large: a chunk of its own, head after the chunk link. */
		size_t used = KM_CHUNK_HEAD + KM_HEAD + bytes;
		size_t total = used + KM_REDZONE;
		u8 *p = ciuki_source_alloc(c, total);

		if (!p) {
			c->alloc_failed = true;
			return NULL;
		}
		h = (struct km_head *)(p + KM_CHUNK_HEAD);
		h->bytes = (u32)bytes;
		KM_POISON(p + used, ((total + 4095) & ~(size_t)4095) - used);
	} else if (c->free_list[cls]) {
		h = c->free_list[cls];
		KM_UNPOISON(h, KM_HEAD + sizeof(void *));
		c->free_list[cls] = *(void **)(h + 1);
	} else {
		u32 size = 32u << cls;

		if (c->arena_left < size) {
			u8 *p = ciuki_source_alloc(c, ARENA_CHUNK);

			if (!p) {
				c->alloc_failed = true;
				return NULL;
			}
			c->arena = p + 64;
			c->arena_left = ARENA_CHUNK - 64;
			KM_POISON(c->arena, c->arena_left);
		}
		h = (struct km_head *)c->arena;
		c->arena += size;
		c->arena_left -= size;
	}
	if (cls < KM_CLASSES) {
		KM_UNPOISON(h, KM_HEAD + bytes);
		KM_POISON((u8 *)(h + 1) + bytes, (32u << cls) - KM_HEAD - bytes);
	}
	h->magic = KM_MAGIC;
	h->cls = cls;
	if (cls < KM_CLASSES)
		h->bytes = (u32)bytes;
	if (zero)
		memset(h + 1, 0, bytes);
	return h + 1;
}

static void ciuki_kfree(const void *p)
{
	struct ciuki_fslog *c = ciuki_current;
	struct km_head *h;

	if (!p)
		return;
	h = (struct km_head *)p - 1;
	if (h->magic != KM_MAGIC)
		return; /* not ours: never happens; ignore rather than corrupt */
	h->magic = 0;
	if (h->cls < KM_CLASSES) {
		KM_UNPOISON(h + 1, sizeof(void *));
		*(void **)(h + 1) = c->free_list[h->cls];
		c->free_list[h->cls] = h;
		KM_POISON(h, 32u << h->cls);
		return;
	}
	/* Large: unlink its chunk and give it back. */
	{
		struct ciuki_chunk **pp = &c->chunks;
		u8 *base = (u8 *)h - KM_CHUNK_HEAD;

		while (*pp && (u8 *)*pp != base)
			pp = &(*pp)->next;
		if (*pp) {
			struct ciuki_chunk *ch = *pp;

			*pp = ch->next;
			c->held -= ch->bytes;
			KM_UNPOISON(ch, ch->bytes);
			c->vol->memory->release(c->vol->memory->ctx, ch, ch->bytes);
		}
	}
}

static void *ciuki_krealloc(const void *p, size_t bytes)
{
	const struct km_head *h;
	void *n;

	if (!p)
		return ciuki_kmalloc(bytes, false);
	h = (const struct km_head *)p - 1;
	n = ciuki_kmalloc(bytes, false);
	if (!n)
		return NULL;
	memcpy(n, p, h->bytes < bytes ? h->bytes : bytes);
	ciuki_kfree(p);
	return n;
}

static void ciuki_release_all(struct ciuki_fslog *c)
{
	while (c->chunks) {
		struct ciuki_chunk *ch = c->chunks;

		c->chunks = ch->next;
		KM_UNPOISON(ch, ch->bytes);
		c->vol->memory->release(c->vol->memory->ctx, ch, ch->bytes);
	}
	c->held = 0;
}

/* ======================= block device ======================= */
static int ciuki_dev_read(struct ciuki_fslog *c, u64 sec, u32 count, void *buf)
{
	if (sec > c->sectors || count > c->sectors - sec || c->vol->read(c->vol->opaque, sec, count, buf)) {
		c->io_failed = true;
		return -EIO;
	}
	return 0;
}

static int ciuki_dev_write(struct ciuki_fslog *c, u64 sec, u32 count, const void *buf)
{
	if (c->vol->read_only || c->refuse_writes || !c->vol->write)
		return -EROFS;
	if (sec > c->sectors || count > c->sectors - sec || c->vol->write(c->vol->opaque, sec, count, buf)) {
		c->io_failed = true;
		return -EIO;
	}
	c->report->sectors_written += count;
	return 0;
}

static struct ciuki_ovl *ciuki_ovl_find(struct ciuki_fslog *c, u64 sec)
{
	struct ciuki_ovl *o = c->ovl[sec % OVL_BUCKETS];

	while (o && o->sec != sec)
		o = o->next;
	return o;
}

/* Sectors as the replay sees them: the disk, then the staged writes. */
static int ciuki_read_sectors(struct ciuki_fslog *c, u64 sec, u32 count, void *buf)
{
	int err = ciuki_dev_read(c, sec, count, buf);

	if (err || !c->ovl_count)
		return err;
	for (u32 i = 0; i < count; i++) {
		struct ciuki_ovl *o = ciuki_ovl_find(c, sec + i);

		if (o)
			memcpy((u8 *)buf + ((size_t)i << c->sector_bits), o->data, c->sector);
	}
	return 0;
}

static int ciuki_write_sectors(struct ciuki_fslog *c, u64 sec, u32 count, const void *buf)
{
	if (!c->staging)
		return ciuki_dev_write(c, sec, count, buf);
	if (c->vol->read_only || c->refuse_writes)
		return -EROFS;
	for (u32 i = 0; i < count; i++) {
		struct ciuki_ovl *o = ciuki_ovl_find(c, sec + i);

		if (!o) {
			if (sec + i >= c->sectors) {
				c->io_failed = true; /* CiukiOS: review r1 L2 */
				return -EIO;
			}
			o = ciuki_kmalloc(sizeof(*o) + c->sector, false);
			if (!o)
				return -ENOMEM;
			o->sec = sec + i;
			o->next = c->ovl[o->sec % OVL_BUCKETS];
			c->ovl[o->sec % OVL_BUCKETS] = o;
			c->ovl_count++;
		}
		memcpy(o->data, (const u8 *)buf + ((size_t)i << c->sector_bits), c->sector);
	}
	return 0;
}

static void ciuki_ovl_drop(struct ciuki_fslog *c)
{
	for (u32 b = 0; b < OVL_BUCKETS; b++) {
		while (c->ovl[b]) {
			struct ciuki_ovl *o = c->ovl[b];

			c->ovl[b] = o->next;
			kfree(o);
		}
	}
	c->ovl_count = 0;
}

/* The staged sectors, each run of consecutive sectors in one request
 * (gathered in the 0xFF fill buffer, refilled afterwards): a record or
 * index block of several sectors is never split over two requests, so a
 * request that fails, or is lost at a power cut, does not tear it. */
static int ciuki_ovl_commit(struct ciuki_fslog *c)
{
	const u32 cap = FILL_BYTES >> c->sector_bits;
	int err = 0;

	for (u32 b = 0; b < OVL_BUCKETS && !err; b++) {
		for (struct ciuki_ovl *o = c->ovl[b]; o && !err; o = o->next) {
			u64 sec = o->sec;
			struct ciuki_ovl *n = o;

			if (sec && ciuki_ovl_find(c, sec - 1))
				continue; /* not the first sector of its run */
			while (n && !err) {
				u32 count = 0;

				while (n && count < cap) {
					memcpy(c->fill + ((size_t)count << c->sector_bits), n->data, c->sector);
					count++;
					n = ciuki_ovl_find(c, sec + count);
				}
				err = ciuki_dev_write(c, sec, count, c->fill);
				sec += count;
			}
		}
	}
	memset(c->fill, 0xFF, FILL_BYTES);
	if (err)
		return err;
	ciuki_ovl_drop(c);
	return 0;
}

static int sync_blockdev(struct ciuki_fslog *c)
{
	if (c->vol->read_only || c->refuse_writes || !c->vol->flush)
		return 0;
	return c->vol->flush(c->vol->opaque) ? -EIO : 0;
}

/*
 * ntfs_sb_read - fsntfs.c lines 1038-1064. CiukiOS: whole sectors in one
 * request, the partial first and last sector through a bounce buffer.
 */
static int ntfs_sb_read(struct super_block *sb, u64 lbo, size_t bytes, void *buffer)
{
	struct ciuki_fslog *c = sb->s_bdev;
	u8 *dst = buffer;

	while (bytes) {
		u64 sec = lbo >> c->sector_bits;
		u32 off = lbo & (c->sector - 1);
		int err;

		if (off || bytes < c->sector) {
			u32 op = c->sector - off;

			if (op > bytes)
				op = (u32)bytes;
			err = ciuki_read_sectors(c, sec, 1, c->bounce);
			if (err)
				return err;
			memcpy(dst, c->bounce + off, op);
			dst += op;
			lbo += op;
			bytes -= op;
		} else {
			u64 n = bytes >> c->sector_bits;

			if (n > 256)
				n = 256;
			err = ciuki_read_sectors(c, sec, (u32)n, dst);
			if (err)
				return err;
			dst += n << c->sector_bits;
			lbo += n << c->sector_bits;
			bytes -= n << c->sector_bits;
		}
	}
	return 0;
}

/*
 * ntfs_sb_write - fsntfs.c lines 1066-1129: buf NULL writes 0xFF. CiukiOS:
 * whole sectors in one request, partial sectors read, merged and written;
 * the write is ordered by the next flush (wait is not needed).
 */
static int ntfs_sb_write(struct super_block *sb, u64 lbo, size_t bytes,
			 const void *buf, int wait)
{
	struct ciuki_fslog *c = sb->s_bdev;
	const u8 *src = buf;

	(void)wait;
	while (bytes) {
		u64 sec = lbo >> c->sector_bits;
		u32 off = lbo & (c->sector - 1);
		int err;
		u32 op;

		if (off || bytes < c->sector) {
			op = c->sector - off;
			if (op > bytes)
				op = (u32)bytes;
			err = ciuki_read_sectors(c, sec, 1, c->bounce);
			if (err)
				return err;
			if (src)
				memcpy(c->bounce + off, src, op);
			else
				memset(c->bounce + off, 0xFF, op);
			err = ciuki_write_sectors(c, sec, 1, c->bounce);
		} else {
			u64 n = bytes >> c->sector_bits;
			u32 cap = src ? 256u : FILL_BYTES >> c->sector_bits;

			if (n > cap)
				n = cap;
			op = (u32)(n << c->sector_bits);
			err = ciuki_write_sectors(c, sec, (u32)n, src ? src : c->fill);
		}
		if (err)
			return err;
		if (src)
			src += op;
		lbo += op;
		bytes -= op;
	}
	return 0;
}

/*
 * ntfs_read_run_nb - Linux v6.12.123 fs/ntfs3/fsntfs.c lines 1195-1312.
 * CiukiOS: ntfs_bread and the buffer heads are replaced by ntfs_sb_read of
 * each block; nb keeps the block numbers.
 */
static int ntfs_read_run_nb(struct ntfs_sb_info *sbi, const struct runs_tree *run,
			    u64 vbo, void *buf, u32 bytes, struct ntfs_buffers *nb)
{
	int err;
	struct super_block *sb = sbi->sb;
	u32 blocksize = sb->s_blocksize;
	u8 cluster_bits = sbi->cluster_bits;
	u32 off = vbo & sbi->cluster_mask;
	u32 nbh = 0;
	CLST vcn_next, vcn = vbo >> cluster_bits;
	CLST lcn, clen;
	u64 lbo, len;
	size_t idx;

	if (!run) {
		/* First reading of $Volume + $MFTMirr + $LogFile goes here. */
		if (vbo > MFT_REC_VOL * sbi->record_size) {
			err = -ENOENT;
			goto out;
		}

		/* Use absolute boot's 'MFTCluster' to read record. */
		lbo = vbo + sbi->mft.lbo;
		len = sbi->record_size;
	} else if (!run_lookup_entry(run, vcn, &lcn, &clen, &idx)) {
		err = -ENOENT;
		goto out;
	} else {
		if (lcn == SPARSE_LCN) {
			err = -EINVAL;
			goto out;
		}

		lbo = ((u64)lcn << cluster_bits) + off;
		len = ((u64)clen << cluster_bits) - off;
	}

	off = lbo & (blocksize - 1);
	if (nb) {
		nb->off = off;
		nb->bytes = bytes;
	}

	for (;;) {
		u32 len32 = len >= bytes ? bytes : len;
		sector_t block = lbo >> sb->s_blocksize_bits;

		do {
			u32 op = blocksize - off;

			if (op > len32)
				op = len32;

			if (buf) {
				err = ntfs_sb_read(sb, ((u64)block << sb->s_blocksize_bits) + off,
						   op, buf);
				if (err)
					goto out;
				buf = Add2Ptr(buf, op);
			}

			if (!nb) {
				;
			} else if (nbh >= ARRAY_SIZE(nb->bh)) {
				err = -EINVAL;
				goto out;
			} else {
				nb->bh[nbh++] = block;
				nb->nbufs = nbh;
			}

			bytes -= op;
			if (!bytes)
				return 0;
			len32 -= op;
			block += 1;
			off = 0;

		} while (len32);

		if (!run) {
			err = -EINVAL;
			goto out;
		}

		/* Get next fragment to read. */
		vcn_next = vcn + clen;
		if (!run_get_entry(run, ++idx, &vcn, &lcn, &clen) ||
		    vcn != vcn_next) {
			err = -ENOENT;
			goto out;
		}

		if (lcn == SPARSE_LCN) {
			err = -EINVAL;
			goto out;
		}

		lbo = ((u64)lcn << cluster_bits);
		len = ((u64)clen << cluster_bits);
	}

out:
	if (!nbh)
		return err;

	nb->nbufs = 0;
	return err;
}

/* ntfs_read_bh - fsntfs.c lines 1319-1328 (unchanged). */
static int ntfs_read_bh(struct ntfs_sb_info *sbi, const struct runs_tree *run, u64 vbo,
			struct NTFS_RECORD_HEADER *rhdr, u32 bytes,
			struct ntfs_buffers *nb)
{
	int err = ntfs_read_run_nb(sbi, run, vbo, rhdr, bytes, nb);

	if (err)
		return err;
	return ntfs_fix_post_read(rhdr, nb->bytes, true);
}

/*
 * ntfs_get_bh - fsntfs.c lines 1330-1430. CiukiOS: records the block
 * numbers only; ntfs_write_bh merges partial blocks with the disk.
 */
static int ntfs_get_bh(struct ntfs_sb_info *sbi, const struct runs_tree *run, u64 vbo,
		       u32 bytes, struct ntfs_buffers *nb)
{
	int err = 0;
	struct super_block *sb = sbi->sb;
	u32 blocksize = sb->s_blocksize;
	u8 cluster_bits = sbi->cluster_bits;
	CLST vcn_next, vcn = vbo >> cluster_bits;
	u32 off;
	u32 nbh = 0;
	CLST lcn, clen;
	u64 lbo, len;
	size_t idx;

	nb->bytes = bytes;

	if (!run_lookup_entry(run, vcn, &lcn, &clen, &idx)) {
		err = -ENOENT;
		goto out;
	}

	off = vbo & sbi->cluster_mask;
	lbo = ((u64)lcn << cluster_bits) + off;
	len = ((u64)clen << cluster_bits) - off;

	nb->off = off = lbo & (blocksize - 1);

	for (;;) {
		u32 len32 = min_t(u64, len, bytes);
		sector_t block = lbo >> sb->s_blocksize_bits;

		do {
			u32 op;

			if (nbh >= ARRAY_SIZE(nb->bh)) {
				err = -EINVAL;
				goto out;
			}

			op = blocksize - off;
			if (op > len32)
				op = len32;

			nb->bh[nbh++] = block;
			bytes -= op;
			if (!bytes) {
				nb->nbufs = nbh;
				return 0;
			}

			block += 1;
			len32 -= op;
			off = 0;
		} while (len32);

		vcn_next = vcn + clen;
		if (!run_get_entry(run, ++idx, &vcn, &lcn, &clen) ||
		    vcn != vcn_next) {
			err = -ENOENT;
			goto out;
		}

		lbo = ((u64)lcn << cluster_bits);
		len = ((u64)clen << cluster_bits);
	}

out:
	nb->nbufs = 0;

	return err;
}

/*
 * ntfs_write_bh - fsntfs.c lines 1432-1504. CiukiOS: the same steps (the
 * update sequence number incremented in the first block and stored back
 * into rhdr, each sector's last word saved in the array and replaced by
 * it) on one image of the record; then one request per run of adjacent
 * blocks.
 */
static int ntfs_write_bh(struct ntfs_sb_info *sbi, struct NTFS_RECORD_HEADER *rhdr,
			 struct ntfs_buffers *nb, int sync)
{
	int err = 0;
	struct super_block *sb = sbi->sb;
	u32 block_size = sb->s_blocksize;
	u32 bytes = nb->bytes;
	u32 off = nb->off;
	u16 fo = le16_to_cpu(rhdr->fix_off);
	u16 fn = le16_to_cpu(rhdr->fix_num);
	u32 idx, done;
	__le16 *fixup, *ptr, *end_data;
	__le16 sample;
	u16 t16;
	u8 *img;

	if ((fo & 1) || fo + fn * sizeof(short) > SECTOR_SIZE || !fn-- ||
	    fn * SECTOR_SIZE > bytes) {
		return -EINVAL;
	}

	img = kmalloc(bytes, GFP_NOFS);
	if (!img)
		return -ENOMEM;
	memcpy(img, rhdr, bytes);

	fixup = Add2Ptr(img, fo);
	sample = *fixup;
	t16 = le16_to_cpu(sample);
	if (t16 >= 0x7FFF) {
		sample = *fixup = cpu_to_le16(1);
	} else {
		sample = cpu_to_le16(t16 + 1);
		*fixup = sample;
	}
	*(__le16 *)Add2Ptr(rhdr, fo) = sample;

	ptr = Add2Ptr(img, SECTOR_SIZE - sizeof(short));
	end_data = Add2Ptr(img, bytes);
	do {
		*++fixup = *ptr;
		*ptr = sample;
		ptr += SECTOR_SIZE / sizeof(short);
	} while (ptr < end_data);

	for (idx = 0, done = 0; done < bytes && idx < nb->nbufs; off = 0) {
		u64 lbo = ((u64)nb->bh[idx] << sb->s_blocksize_bits) + off;
		u32 op = block_size - off;

		while (idx + 1 < nb->nbufs && nb->bh[idx + 1] == nb->bh[idx] + 1 &&
		       done + op < bytes) {
			idx += 1;
			op += block_size;
		}
		idx += 1;
		if (op > bytes - done)
			op = bytes - done;
		err = ntfs_sb_write(sb, lbo, op, img + done, sync);
		if (err)
			break;
		done += op;
	}

	kfree(img);
	return err;
}

/*
 * ntfs_update_mftmirr - fsntfs.c lines 846-897. CiukiOS: the first
 * recs_mirr records are read from $MFT and written to $MFTMirr in one
 * request each, instead of block by block through buffer heads.
 */
static void ntfs_update_mftmirr(struct ntfs_sb_info *sbi, int wait)
{
	struct super_block *sb = sbi->sb;
	u32 bytes;
	void *buf;

	if (!sb || !(sbi->flags & NTFS_FLAGS_MFTMIRR))
		return;

	bytes = sbi->mft.recs_mirr << sbi->record_bits;
	bytes &= ~(sb->s_blocksize - 1);
	buf = kmalloc(bytes ? bytes : 1, GFP_NOFS);
	if (!buf)
		return;
	if (bytes && (ntfs_sb_read(sb, sbi->mft.lbo, bytes, buf) ||
		      ntfs_sb_write(sb, sbi->mft.lbo2, bytes, buf, wait))) {
		kfree(buf);
		return;
	}
	kfree(buf);

	sbi->flags &= ~NTFS_FLAGS_MFTMIRR;
}

/*
 * ntfs_bio_fill_1 - fsntfs.c (fills $LogFile with 0xFF). CiukiOS: from
 * the end of the file back to its third page, then the two restart pages
 * in one request: until that last request the restart area is the clean
 * one end_replay wrote (ntfs_ro.c log_clean refuses a log whose first page
 * is 0xFF unless the whole log is).
 */
static int ntfs_bio_fill_1(struct ntfs_sb_info *sbi, const struct runs_tree *run)
{
	struct ciuki_fslog *c = sbi->ciuki;
	u8 cluster_bits = sbi->cluster_bits;
	u64 head = c->log_bytes;
	size_t i;
	int err;

	for (i = run->count; i--;) {
		CLST vcn, lcn, len;
		u64 vbo, bytes, lbo;

		if (!run_get_entry(run, i, &vcn, &lcn, &len) || lcn == SPARSE_LCN)
			continue;
		vbo = (u64)vcn << cluster_bits;
		bytes = (u64)len << cluster_bits;
		lbo = (u64)lcn << cluster_bits;
		if (vbo + bytes <= head)
			continue;
		if (vbo < head) {
			lbo += head - vbo;
			bytes -= head - vbo;
		}
		err = ntfs_sb_write(sbi->sb, lbo, bytes, NULL, 0);
		if (err)
			return err;
	}
	err = sync_blockdev(c);
	if (err)
		return err;
	err = ntfs_sb_write_run(sbi, run, 0, NULL, head, 0);
	if (!err)
		err = sync_blockdev(c);
	return err;
}

/* ====================== the inode cache (VFS) ====================== */
/* CiukiOS: iget5_locked/ilookup/iput over a list. As in Linux, an inode
 * whose read failed is dropped (iget_failed), one with links stays cached
 * after its last iput; everything is freed when the replay ends. */
static void ciuki_free_inode(struct ntfs_inode *ni)
{
	struct mft_inode *mi = ni->mi_tree;

	while (mi) {
		struct mft_inode *next = mi->node;

		mi_put(mi);
		mi = next;
	}
	ni->mi_tree = NULL;
	al_destroy(ni);
	if (ni->ni_flags & NI_FLAG_DIR) {
		run_close(&ni->dir.bitmap_run);
		run_close(&ni->dir.alloc_run);
	} else {
		run_close(&ni->file.run);
	}
	mi_clear(&ni->mi);
	kfree(ni);
}

static void ciuki_unhash(struct ntfs_inode *ni)
{
	struct ciuki_fslog *c = ni->vfs_inode.i_sb->s_bdev;
	struct ntfs_inode **pp = &c->icache;

	while (*pp && *pp != ni)
		pp = &(*pp)->cache_next;
	if (*pp)
		*pp = ni->cache_next;
}

static struct inode *ciuki_iget5_locked(struct super_block *sb, unsigned long ino)
{
	struct ciuki_fslog *c = sb->s_bdev;
	struct ntfs_inode *ni;

	for (ni = c->icache; ni; ni = ni->cache_next) {
		if (ni->vfs_inode.i_ino == ino) {
			ni->vfs_inode.i_count++;
			return &ni->vfs_inode;
		}
	}
	ni = kzalloc(sizeof(*ni), GFP_NOFS);
	if (!ni)
		return NULL;
	ni->vfs_inode.i_ino = ino;
	ni->vfs_inode.i_sb = sb;
	ni->vfs_inode.i_state = I_NEW;
	ni->vfs_inode.i_count = 1;
	ni->cache_next = c->icache;
	c->icache = ni;
	return &ni->vfs_inode;
}

static struct inode *ilookup(struct super_block *sb, unsigned long ino)
{
	struct ciuki_fslog *c = sb->s_bdev;

	for (struct ntfs_inode *ni = c->icache; ni; ni = ni->cache_next) {
		if (ni->vfs_inode.i_ino == ino && !(ni->vfs_inode.i_state & I_NEW)) {
			ni->vfs_inode.i_count++;
			return &ni->vfs_inode;
		}
	}
	return NULL;
}

static void iput(struct inode *inode)
{
	if (!inode || !inode->i_count)
		return;
	if (--inode->i_count || inode->i_nlink)
		return;
	/* generic_drop_inode: no links left, evict. */
	ciuki_unhash(ntfs_i(inode));
	ciuki_free_inode(ntfs_i(inode));
}

static void iget_failed(struct inode *inode)
{
	inode->bad = true;
	inode->i_nlink = 0;
	inode->i_count = 1;
	iput(inode);
}

static void ciuki_drop_cache(struct ciuki_fslog *c)
{
	while (c->icache) {
		struct ntfs_inode *ni = c->icache;

		c->icache = ni->cache_next;
		ciuki_free_inode(ni);
	}
}

/* frecord.c ni_find_mi/ni_add_mi. CiukiOS: a list instead of the rb tree. */
static struct mft_inode *ni_find_mi(struct ntfs_inode *ni, CLST rno)
{
	struct mft_inode *mi = ni->mi_tree;

	while (mi && mi->rno != rno)
		mi = mi->node;
	return mi;
}

static void ni_add_mi(struct ntfs_inode *ni, struct mft_inode *mi)
{
	if (ni_find_mi(ni, mi->rno))
		return;
	mi->node = ni->mi_tree;
	ni->mi_tree = mi;
}

/* _ni_write_inode for ntfs_set_state: the inode's dirty records (frecord.c
 * ni_write_inode writes the base and every subrecord the same way). */
static int ciuki_ni_write_inode(struct inode *inode, int sync)
{
	struct ntfs_inode *ni = ntfs_i(inode);
	struct mft_inode *mi;
	int err = 0, err2;

	for (mi = ni->mi_tree; mi; mi = mi->node) {
		err2 = mi_write(mi, sync);
		if (!err)
			err = err2;
	}
	err2 = mi_write(&ni->mi, sync);
	return err ? err : err2;
}

/*
 * ntfs_read_mft - Linux v6.12.123 fs/ntfs3/inode.c lines 23-521, reduced
 * to what the replay reads of an inode: the record checks (none of the
 * sequence/in-use checks while LOG_REPLAYING), the attribute list, the
 * runs of the unnamed $DATA ($MFT: every segment, its $BITMAP into
 * mft.bitmap.run; $Bitmap into used.bitmap.run), a directory's $I30
 * allocation and bitmap runs, i_size, i_valid, the link counts and the
 * mode type (directory or regular). Dropped: times, owners and permissions,
 * the name match (the replay passes no name), reparse points and EA modes
 * (a directory junction keeps S_IFDIR; the replay then takes the same
 * first-segment runs from the inode instead of unpacking them from the
 * attribute), compression state and the inode operations.
 */
static struct inode *ntfs_read_mft(struct inode *inode, const struct cpu_str *name,
				   const struct MFT_REF *ref)
{
	int err = 0;
	struct ntfs_inode *ni = ntfs_i(inode);
	struct super_block *sb = inode->i_sb;
	struct ntfs_sb_info *sbi = sb->s_fs_info;
	mode_t mode = 0;
	struct ATTR_STD_INFO5 *std5 = NULL;
	struct ATTR_LIST_ENTRY *le;
	struct ATTRIB *attr;
	bool is_root = false;
	bool is_dir;
	unsigned long ino = inode->i_ino;
	u32 asize, t32;
	u16 roff, rsize, names = 0, links = 0;
	const struct ATTR_FILE_NAME *fname = NULL;
	const struct INDEX_ROOT *root;
	u64 t64;
	struct MFT_REC *rec;
	struct runs_tree *run;

	(void)name;
	err = mi_init(&ni->mi, sbi, ino);
	if (err)
		goto out;

	if (!sbi->mft.ni && ino == MFT_REC_MFT && !sb->s_root) {
		t64 = sbi->mft.lbo >> sbi->cluster_bits;
		t32 = bytes_to_cluster(sbi, MFT_REC_VOL * sbi->record_size);
		sbi->mft.ni = ni;
		init_rwsem(&ni->file.run_lock);

		if (!run_add_entry(&ni->file.run, 0, t64, t32, true)) {
			err = -ENOMEM;
			goto out;
		}
	}

	err = mi_read(&ni->mi, ino == MFT_REC_MFT);

	if (err)
		goto out;

	rec = ni->mi.mrec;

	if (sbi->flags & NTFS_FLAGS_LOG_REPLAYING) {
		;
	} else if (ref->seq != rec->seq) {
		err = -EINVAL;
		ntfs_err(sb, "MFT: r=%lx, expect seq=%x instead of %x!", ino,
			 le16_to_cpu(ref->seq), le16_to_cpu(rec->seq));
		goto out;
	} else if (!is_rec_inuse(rec)) {
		err = -ESTALE;
		ntfs_err(sb, "Inode r=%x is not in use!", (u32)ino);
		goto out;
	}

	if (le32_to_cpu(rec->total) != sbi->record_size) {
		/* Bad inode? */
		err = -EINVAL;
		goto out;
	}

	if (!is_rec_base(rec)) {
		err = -EINVAL;
		goto out;
	}

	/* Record should contain $I30 root. */
	is_dir = rec->flags & RECORD_FLAG_DIR;

	/* MFT_REC_MFT is not a dir */
	if (is_dir && ino == MFT_REC_MFT) {
		err = -EINVAL;
		goto out;
	}

	inode->i_generation = le16_to_cpu(rec->seq);

	/* Enumerate all struct Attributes MFT. */
	le = NULL;
	attr = NULL;

next_attr:
	run = NULL;
	err = -EINVAL;
	attr = ni_enum_attr_ex(ni, attr, &le, NULL);
	if (!attr)
		goto end_enum;

	if (le && le->vcn) {
		/* This is non primary attribute segment. Ignore if not MFT. */
		if (ino != MFT_REC_MFT)
			goto next_attr;

		if (attr->type == ATTR_DATA)
			run = &ni->file.run;
		else if (attr->type == ATTR_BITMAP)
			run = &sbi->mft.bitmap.run;
		else
			goto next_attr;

		asize = le32_to_cpu(attr->size);
		goto attr_unpack_run;
	}

	roff = attr->non_res ? 0 : le16_to_cpu(attr->res.data_off);
	rsize = attr->non_res ? 0 : le32_to_cpu(attr->res.data_size);
	asize = le32_to_cpu(attr->size);

	if (attr->name_len &&
	    sizeof(short) * attr->name_len + le16_to_cpu(attr->name_off) >
		    asize)
		goto out;

	if (attr->non_res) {
		t64 = le64_to_cpu(attr->nres.alloc_size);
		if (le64_to_cpu(attr->nres.data_size) > t64 ||
		    le64_to_cpu(attr->nres.valid_size) > t64)
			goto out;
	}

	switch (attr->type) {
	case ATTR_STD:
		if (attr->non_res ||
		    asize < sizeof(struct ATTR_STD_INFO) + roff ||
		    rsize < sizeof(struct ATTR_STD_INFO))
			goto out;

		if (std5)
			goto next_attr;

		std5 = Add2Ptr(attr, roff);
		goto next_attr;

	case ATTR_LIST:
		if (attr->name_len || le || ino == MFT_REC_LOG)
			goto out;

		err = ntfs_load_attr_list(ni, attr);
		if (err)
			goto out;

		le = NULL;
		attr = NULL;
		goto next_attr;

	case ATTR_NAME:
		if (attr->non_res || asize < SIZEOF_ATTRIBUTE_FILENAME + roff ||
		    rsize < SIZEOF_ATTRIBUTE_FILENAME)
			goto out;

		names += 1;
		fname = Add2Ptr(attr, roff);

		/* Make sure the full name fits in the resident data. */
		if (rsize < fname_full_size(fname))
			goto out;

		if (fname->type == FILE_NAME_DOS)
			goto next_attr;

		links += 1;
		goto next_attr;

	case ATTR_DATA:
		if (is_dir) {
			/* Ignore data attribute in dir record. */
			goto next_attr;
		}

		if (ino == MFT_REC_BADCLUST && !attr->non_res)
			goto next_attr;

		if (attr->name_len &&
		    ((ino != MFT_REC_BADCLUST || !attr->non_res ||
		      attr->name_len != ARRAY_SIZE(BAD_NAME) ||
		      memcmp(attr_name(attr), BAD_NAME, sizeof(BAD_NAME))) &&
		     (ino != MFT_REC_SECURE || !attr->non_res ||
		      attr->name_len != ARRAY_SIZE(SDS_NAME) ||
		      memcmp(attr_name(attr), SDS_NAME, sizeof(SDS_NAME))))) {
			/* File contains stream attribute. Ignore it. */
			goto next_attr;
		}

		if (!attr->non_res) {
			ni->i_valid = inode->i_size = rsize;
		}

		mode = S_IFREG;

		if (!attr->non_res) {
			ni->ni_flags |= NI_FLAG_RESIDENT;
			goto next_attr;
		}

		ni->i_valid = le64_to_cpu(attr->nres.valid_size);
		inode->i_size = le64_to_cpu(attr->nres.data_size);
		if (!attr->nres.alloc_size)
			goto next_attr;

		run = ino == MFT_REC_BITMAP ? &sbi->used.bitmap.run :
					      &ni->file.run;
		break;

	case ATTR_ROOT:
		if (attr->non_res ||
		    asize < sizeof(struct INDEX_ROOT) + roff ||
		    rsize < sizeof(struct INDEX_ROOT))
			goto out;

		root = Add2Ptr(attr, roff);

		if (attr->name_len != ARRAY_SIZE(I30_NAME) ||
		    memcmp(attr_name(attr), I30_NAME, sizeof(I30_NAME)))
			goto next_attr;

		if (root->type != ATTR_NAME ||
		    root->rule != NTFS_COLLATION_TYPE_FILENAME)
			goto out;

		if (!is_dir)
			goto next_attr;

		is_root = true;
		ni->ni_flags |= NI_FLAG_DIR;
		mode = S_IFDIR;
		goto next_attr;

	case ATTR_ALLOC:
		if (!is_root || attr->name_len != ARRAY_SIZE(I30_NAME) ||
		    memcmp(attr_name(attr), I30_NAME, sizeof(I30_NAME)))
			goto next_attr;

		inode->i_size = le64_to_cpu(attr->nres.data_size);
		ni->i_valid = le64_to_cpu(attr->nres.valid_size);

		run = &ni->dir.alloc_run;
		break;

	case ATTR_BITMAP:
		if (ino == MFT_REC_MFT) {
			if (!attr->non_res)
				goto out;
			/* 0x20000000 = 2^32 / 8 */
			if (le64_to_cpu(attr->nres.alloc_size) >= 0x20000000)
				goto out;
			run = &sbi->mft.bitmap.run;
			break;
		} else if (is_dir && attr->name_len == ARRAY_SIZE(I30_NAME) &&
			   !memcmp(attr_name(attr), I30_NAME,
				   sizeof(I30_NAME)) &&
			   attr->non_res) {
			run = &ni->dir.bitmap_run;
			break;
		}
		goto next_attr;

	default:
		goto next_attr;
	}

attr_unpack_run:
	roff = le16_to_cpu(attr->nres.run_off);

	if (roff > asize) {
		err = -EINVAL;
		goto out;
	}

	t64 = le64_to_cpu(attr->nres.svcn);

	err = run_unpack_ex(run, sbi, ino, t64, le64_to_cpu(attr->nres.evcn),
			    t64, Add2Ptr(attr, roff), asize - roff);
	if (err < 0)
		goto out;
	err = 0;
	goto next_attr;

end_enum:

	if (!std5)
		goto out;

	if (is_bad_inode(inode))
		goto out;

	if (!names) {
		err = -EINVAL;
		goto out;
	}

	if (names != le16_to_cpu(rec->hard_links)) {
		/* Correct minor error on the fly. Do not mark inode as dirty. */
		ntfs_inode_warn(inode, "Correct links count -> %u.", names);
		rec->hard_links = cpu_to_le16(names);
		ni->mi.dirty = true;
	}

	inode->i_nlink = links;

	if (S_ISDIR(mode)) {
		ni->i_valid = 0;
	} else if (S_ISREG(mode)) {
		;
	} else if (fname && fname->home.low == cpu_to_le32(MFT_REC_EXTEND) &&
		   fname->home.seq == cpu_to_le16(MFT_REC_EXTEND)) {
		/* Records in $Extend are not a files or general directories. */
		mode = S_IFREG;
	} else {
		err = -EINVAL;
		goto out;
	}

	inode->i_mode = mode;

	if (ino == MFT_REC_MFT && !sb->s_root)
		sbi->mft.ni = NULL;

	inode->i_state &= ~I_NEW;

	return inode;

out:
	if (ino == MFT_REC_MFT && !sb->s_root)
		sbi->mft.ni = NULL;

	iget_failed(inode);
	return ERR_PTR(err);
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
/* Hooks the replay calls (defined after it). */
struct ntfs_log;
struct RESTART_TABLE;
static void ciuki_count_action(struct ntfs_log *log, const u64 *rlsn);
static int ciuki_undo_begin(struct ntfs_log *log, struct RESTART_TABLE *trtbl);
static int ciuki_restart_begin(struct ntfs_log *log);
static int ciuki_restart_end(struct ntfs_log *log);
static void ciuki_replay_out(struct ntfs_log *log, int err);

#include "ntfs_fslog_replay.inc"
#pragma GCC diagnostic pop

#if defined(__i386__)
/* A version 0 restart area has 0x2C-byte open attribute entries
 * (OPEN_ATTR_ENRTY_32) that fslog.c accesses as struct OPEN_ATTR_ENRTY and
 * 0x24 + 8n-byte dirty page entries: on i686 these structures need 4-byte
 * alignment, which every entry of such a table has (the tables come from
 * kmalloc, 16-byte aligned, and every entry size is a multiple of 4). */
static_assert(_Alignof(struct OPEN_ATTR_ENRTY) <= 4, "i686 open attribute entry alignment");
static_assert(_Alignof(struct DIR_PAGE_ENTRY) <= 4, "i686 dirty page entry alignment");
#endif

/* =========================== CiukiOS hooks =========================== */
static struct ciuki_fslog *log_ctx(struct ntfs_log *log)
{
	return log->ni->mi.sbi->ciuki;
}

static void ciuki_count_action(struct ntfs_log *log, const u64 *rlsn)
{
	struct ciuki_fslog *c = log_ctx(log);

	if (rlsn)
		c->report->redo_actions++;
	else
		c->report->undo_actions++;
}

/* Undo actions whose do_action gives the same result applied again to its
 * own result (an absolute value, image or size is set). A replay cut after
 * such undo writes runs again: its redo pass skips the records the page
 * LSNs show applied (the undo does not change a page LSN) or applies whole
 * images and bits again, and the undo pass then sets the same values. Index
 * entry insertion and deletion, attribute creation and deletion and record
 * deallocation (sequence number + 1) are not of this kind. */
static bool ciuki_undo_absolute(u16 op)
{
	switch (op) {
	case InitializeFileRecordSegment:
	case WriteEndOfFileRecordSegment:
	case UpdateResidentValue:
	case UpdateNonresidentValue:
	case UpdateMappingPairs:
	case SetNewAttributeSizes:
	case WriteEndOfIndexBuffer:
	case SetIndexEntryVcnRoot:
	case SetIndexEntryVcnAllocation:
	case UpdateFileNameRoot:
	case UpdateFileNameAllocation:
	case SetBitsInNonresidentBitMap:
	case ClearBitsInNonresidentBitMap:
	case UpdateRecordDataRoot:
	case UpdateRecordDataAllocation:
	case ZeroEndOfFileRecord:
		return true;
	default:
		return op <= ZeroEndOfFileRecord && can_skip_action((enum NTFS_LOG_OPERATION)op);
	}
}

/* Whether every undo action of the transactions to undo is absolute: the
 * undo chains are read as the undo pass reads them. */
static int ciuki_undo_idempotent(struct ntfs_log *log, struct RESTART_TABLE *trtbl, bool *idempotent)
{
	struct TRANSACTION_ENTRY *tr = NULL;
	struct lcb *lcb = NULL;
	u64 lsn;
	int err = 0;

	*idempotent = true;
	while (*idempotent && (tr = enum_rstbl(trtbl, tr))) {
		if (tr->transact_state != TransactionActive || !tr->undo_next_lsn)
			continue;
		err = read_log_rec_lcb(log, le64_to_cpu(tr->undo_next_lsn), lcb_ctx_undo_next, &lcb);
		if (err)
			return err;
		for (;;) {
			const struct LOG_REC_HDR *lrh = lcb->log_rec;

			if (le32_to_cpu(lcb->lrh->client_data_len) < sizeof(*lrh) ||
			    !ciuki_undo_absolute(le16_to_cpu(lrh->undo_op))) {
				*idempotent = false;
				break;
			}
			err = read_next_log_rec(log, lcb, &lsn);
			if (err || !lsn)
				break;
		}
		lcb_put(lcb);
		lcb = NULL;
		if (err)
			return err;
	}
	return 0;
}

/* $MFTMirr: mi_write marks it stale (NTFS_FLAGS_MFTMIRR) when one of its
 * records changes; log_replay copies it after the undo pass
 * (undo_action_done). Before staged undo writes it is copied as well, so
 * the mirror matches the redo writes even when the volume was already
 * marked dirty (ntfs_set_state then writes nothing and copies nothing),
 * and the final clear of the dirty flag reaches the mirror first. */
static int ciuki_mirror(struct ciuki_fslog *c, struct ntfs_sb_info *sbi)
{
	if (!(sbi->flags & NTFS_FLAGS_MFTMIRR))
		return 0;
	ntfs_update_mftmirr(sbi, 1);
	if (sbi->flags & NTFS_FLAGS_MFTMIRR)
		return -EIO;
	return sync_blockdev(c);
}

/* Before the undo pass: if a transaction is to be undone and an undo action
 * is not absolute, the redo writes, the $MFTMirr copy and then $Volume's
 * dirty flag are made durable, and the undo writes are staged from here
 * on. */
static int ciuki_undo_begin(struct ntfs_log *log, struct RESTART_TABLE *trtbl)
{
	struct ciuki_fslog *c = log_ctx(log);
	struct ntfs_sb_info *sbi = log->ni->mi.sbi;
	struct TRANSACTION_ENTRY *tr = NULL;
	bool idempotent;
	u32 undo = 0;
	int err;

	/* An allocation or device request that failed so far may have been
	 * absorbed by log_replay (an attribute opened as a fake one, an undo
	 * action whose result is dropped): fail instead. */
	if (c->alloc_failed)
		return -ENOMEM;
	if (c->io_failed)
		return -EIO;
	while ((tr = enum_rstbl(trtbl, tr)))
		if (tr->transact_state == TransactionActive && tr->undo_next_lsn)
			undo++;
	if (!undo)
		return 0;
	c->report->transactions_undone = undo;
	err = ciuki_undo_idempotent(log, trtbl, &idempotent);
	if (err || idempotent)
		return err;
	c->report->undo_staged = 1;
	err = sync_blockdev(c);
	if (!err)
		err = ciuki_mirror(c, sbi);
	if (err)
		return err;
	if (!(sbi->volume.flags & VOLUME_FLAG_DIRTY)) {
		err = ntfs_set_state(sbi, NTFS_DIRTY_DIRTY);
		if (err)
			return err;
		c->marked_dirty = !!(sbi->volume.flags & VOLUME_FLAG_DIRTY);
		ntfs_update_mftmirr(sbi, 1);
		err = sync_blockdev(c);
		if (err)
			return err;
	}
	c->staging = true;
	return 0;
}

/* end_replay, before the clean restart area: writes go to the disk again;
 * everything written so far is durable first. A replay during which an
 * allocation or a device request failed is not declared complete:
 * log_replay absorbs some failures (fake_attr: an attribute that could not
 * be loaded is rebuilt from the log; the undo pass drops do_action's
 * result, fslog.c line 5305), which can skip redo or undo actions; the old
 * log is kept and the next mount replays again. */
static int ciuki_restart_begin(struct ntfs_log *log)
{
	struct ciuki_fslog *c = log_ctx(log);

	if (c->alloc_failed)
		return -ENOMEM;
	if (c->io_failed)
		return -EIO;
	c->staging = false;
	return sync_blockdev(c);
}

/* After the clean restart area: it is durable, then the staged undo
 * writes reach the disk. */
static int ciuki_restart_end(struct ntfs_log *log)
{
	struct ciuki_fslog *c = log_ctx(log);
	int err = sync_blockdev(c);

	if (!err && c->ovl_count) {
		err = ciuki_ovl_commit(c);
		if (!err)
			err = sync_blockdev(c);
	}
	return err;
}

/* A failed replay keeps the old log: the staged undo writes are dropped
 * and, once staging began, nothing more is written (records in memory may
 * hold staged changes). */
static void ciuki_replay_out(struct ntfs_log *log, int err)
{
	struct ciuki_fslog *c = log_ctx(log);

	/* ntfs_set_state(NTFS_DIRTY_ERROR) changes nothing on a volume this
	 * replay already marked dirty, so the request is remembered here, with
	 * the error ntfs_loadlog_and_replay reduces to NTFS_FLAGS_NEED_REPLAY. */
	c->error_marked = log->set_dirty;
	c->replay_err = err;
	if (!err)
		return;
	if (c->staging || c->ovl_count)
		c->refuse_writes = true;
	c->staging = false;
	ciuki_ovl_drop(c);
}

/* ================== hibernation (CiukiOS, not ntfs3) ================== */
static bool ciuki_is_hiberfil(const struct ATTR_FILE_NAME *fname)
{
	static const char want[] = "hiberfil.sys";

	if (fname->name_len != sizeof(want) - 1)
		return false;
	for (u32 i = 0; i < sizeof(want) - 1; i++) {
		u16 ch = le16_to_cpu(fname->name[i]);

		if (ch >= 'A' && ch <= 'Z')
			ch += 'a' - 'A';
		if (ch != (u8)want[i])
			return false;
	}
	return true;
}

/* Entries of one index node: the reference of "hiberfil.sys", if named. */
static int ciuki_scan_entries(const struct INDEX_HDR *hdr, u32 bytes, struct MFT_REF *found)
{
	const struct NTFS_DE *e;
	u32 off = le32_to_cpu(hdr->de_off), used = le32_to_cpu(hdr->used);

	if (used > bytes || off >= used)
		return -EINVAL;
	for (;;) {
		u16 esize;

		if (off + sizeof(struct NTFS_DE) > used)
			return -EINVAL;
		e = Add2Ptr(hdr, off);
		esize = le16_to_cpu(e->size);
		if (esize < sizeof(struct NTFS_DE) || off + esize > used)
			return -EINVAL;
		if (de_is_last(e))
			return 0;
		if (le16_to_cpu(e->key_size) >= SIZEOF_ATTRIBUTE_FILENAME &&
		    sizeof(struct NTFS_DE) + le16_to_cpu(e->key_size) <= esize) {
			const struct ATTR_FILE_NAME *fname = (const void *)(e + 1);

			if (fname_full_size(fname) <= le16_to_cpu(e->key_size) &&
			    ciuki_is_hiberfil(fname))
				*found = e->ref;
		}
		off += esize;
	}
}

/* ntfs_ro.c mount_impl: hiberfil.sys in the root directory shorter than
 * 4096 bytes or with a nonzero byte in its first 4096 is an image. */
static int ciuki_hibernated(struct ntfs_sb_info *sbi, bool *hibernated)
{
	struct super_block *sb = sbi->sb;
	struct MFT_REF ref = { cpu_to_le32(MFT_REC_ROOT), 0, cpu_to_le16(MFT_REC_ROOT) };
	struct MFT_REF found = { 0, 0, 0 };
	struct inode *inode, *hiber;
	struct ntfs_inode *ni;
	struct ATTRIB *attr;
	const struct INDEX_ROOT *root;
	u8 *buf = NULL, *bitmap = NULL;
	u32 bsize, nblocks, bm_bytes = 0;
	int err;

	*hibernated = false;
	inode = ntfs_iget5(sb, &ref, NULL);
	if (IS_ERR(inode))
		return PTR_ERR(inode);
	ni = ntfs_i(inode);
	err = -EINVAL;
	if (!S_ISDIR(inode->i_mode))
		goto out;
	attr = ni_find_attr(ni, NULL, NULL, ATTR_ROOT, I30_NAME, ARRAY_SIZE(I30_NAME), NULL, NULL);
	root = attr ? resident_data_ex(attr, sizeof(struct INDEX_ROOT)) : NULL;
	if (!root)
		goto out;
	err = ciuki_scan_entries(&root->ihdr, le32_to_cpu(attr->res.data_size) -
				 offsetof(struct INDEX_ROOT, ihdr), &found);
	if (err)
		goto out;
	bsize = le32_to_cpu(root->index_block_size);
	nblocks = 0;
	if (ni->dir.alloc_run.count) {
		err = -EINVAL;
		if (bsize < SECTOR_SIZE || bsize > MAXIMUM_BYTES_PER_INDEX || !is_power_of_2(bsize))
			goto out;
		if (inode->i_size / bsize > 0x10000000u)   /* CiukiOS: review r1 L4, 2^28 index blocks: no real root */
			goto out;                          /* err is -EINVAL here */
		nblocks = (u32)(inode->i_size / bsize);
		attr = ni_find_attr(ni, NULL, NULL, ATTR_BITMAP, I30_NAME, ARRAY_SIZE(I30_NAME), NULL, NULL);
		if (!attr)
			goto out;
		bm_bytes = (u32)(((u64)nblocks + 7) / 8);
		bitmap = kzalloc(bm_bytes ? bm_bytes : 1, GFP_NOFS);
		buf = kmalloc(bsize, GFP_NOFS);
		err = -ENOMEM;
		if (!bitmap || !buf)
			goto out;
		if (!attr->non_res) {
			const u8 *data = resident_data(attr);
			u32 have = le32_to_cpu(attr->res.data_size);

			memcpy(bitmap, data, have < bm_bytes ? have : bm_bytes);
		} else {
			err = ntfs_read_run_nb(sbi, &ni->dir.bitmap_run, 0, bitmap, bm_bytes, NULL);
			if (err)
				goto out;
		}
	}
	for (u32 b = 0; b < nblocks; b++) {
		u64 vbo = (u64)b * bsize;
		struct INDEX_BUFFER *ib = (struct INDEX_BUFFER *)buf;

		if (!(bitmap[b >> 3] & (1u << (b & 7))))
			continue;
		err = ntfs_read_run_nb(sbi, &ni->dir.alloc_run, vbo, buf, bsize, NULL);
		if (err == -ENOENT) {
			err = attr_load_runs_vcn(ni, ATTR_ALLOC, I30_NAME, ARRAY_SIZE(I30_NAME),
						 &ni->dir.alloc_run, vbo >> sbi->cluster_bits);
			if (!err)
				err = ntfs_read_run_nb(sbi, &ni->dir.alloc_run, vbo, buf, bsize, NULL);
		}
		if (err)
			goto out;
		err = -EINVAL;
		if (ib->rhdr.sign != NTFS_INDX_SIGNATURE ||
		    ntfs_fix_post_read(&ib->rhdr, bsize, false) < 0)
			goto out;
		err = ciuki_scan_entries(&ib->ihdr, bsize - offsetof(struct INDEX_BUFFER, ihdr), &found);
		if (err)
			goto out;
	}
	err = 0;
	if (!found.low && !found.high)
		goto out;
	hiber = ntfs_iget5(sb, &found, NULL);
	if (IS_ERR(hiber)) {
		err = PTR_ERR(hiber);
		goto out;
	}
	if (hiber->i_size < 4096) {
		*hibernated = true;
	} else {
		struct ntfs_inode *hn = ntfs_i(hiber);
		u32 valid = hn->i_valid < 4096 ? (u32)hn->i_valid : 4096;
		u8 *page = kzalloc(4096, GFP_NOFS);

		err = -ENOMEM;
		if (page) {
			err = 0;
			if (hn->ni_flags & NI_FLAG_RESIDENT) {
				attr = ni_find_attr(hn, NULL, NULL, ATTR_DATA, NULL, 0, NULL, NULL);
				if (!attr || attr->non_res)
					err = -EINVAL;
				else
					memcpy(page, resident_data(attr), valid);
			} else if (valid) {
				err = ntfs_read_run_nb(sbi, &hn->file.run, 0, page, valid, NULL);
			}
			for (u32 i = 0; !err && i < 4096; i++)
				if (page[i])
					*hibernated = true;
			kfree(page);
		}
	}
	iput(hiber);
out:
	kfree(buf);
	kfree(bitmap);
	iput(inode);
	return err;
}

/* ============================ the entry ============================ */
/* super.c ntfs_init_from_boot lines 902-1150, the fields the replay uses. */
static int ciuki_init_from_boot(struct ntfs_sb_info *sbi, const struct NTFS_BOOT *boot)
{
	struct ciuki_fslog *c = sbi->ciuki;
	struct super_block *sb = sbi->sb;
	u32 boot_sector_size, sct_per_clst, record_size;
	u64 sectors, clusters;
	struct MFT_REC *rec;
	u16 fn, ao;

	if (memcmp(boot->system_id, "NTFS    ", sizeof("NTFS    ") - 1))
		return -EINVAL;
	boot_sector_size = ((u32)boot->bytes_per_sector[1] << 8) | boot->bytes_per_sector[0];
	if (boot_sector_size != c->sector)
		return -EINVAL;
	sct_per_clst = boot->sectors_per_clusters <= 0x80 ? boot->sectors_per_clusters :
		       (256 - boot->sectors_per_clusters < 25 ? 1u << (256 - boot->sectors_per_clusters) : 0);
	if (!is_power_of_2(sct_per_clst))
		return -EINVAL;
	sbi->cluster_size = boot_sector_size * sct_per_clst;
	sbi->cluster_bits = blksize_bits(sbi->cluster_size);
	sbi->cluster_mask = sbi->cluster_size - 1;
	sbi->cluster_mask_inv = ~(u64)sbi->cluster_mask;
	sectors = le64_to_cpu(boot->sectors_per_volume);
	if (!sectors || sectors > c->sectors)
		return -EINVAL;
	if (boot->record_size >= 0)
		record_size = (u32)boot->record_size << sbi->cluster_bits;
	else if (-boot->record_size <= MAXIMUM_SHIFT_BYTES_PER_MFT)
		record_size = 1u << (-boot->record_size);
	else
		return -EINVAL;
	if (record_size < SECTOR_SIZE || !is_power_of_2(record_size) ||
	    record_size > MAXIMUM_BYTES_PER_MFT)
		return -EINVAL;
	sbi->record_size = record_size;
	sbi->record_bits = blksize_bits(record_size);
	if (boot->index_size >= 0)
		sbi->index_size = (u32)boot->index_size << sbi->cluster_bits;
	else if (-boot->index_size <= MAXIMUM_SHIFT_BYTES_PER_INDEX)
		sbi->index_size = 1u << (-boot->index_size);
	else
		return -EINVAL;
	if (sbi->index_size < SECTOR_SIZE || !is_power_of_2(sbi->index_size) ||
	    sbi->index_size > MAXIMUM_BYTES_PER_INDEX)
		return -EINVAL;
	sbi->volume.size = sectors * boot_sector_size;
	sbi->mft.lbo = le64_to_cpu(boot->mft_clst) << sbi->cluster_bits;
	sbi->mft.lbo2 = le64_to_cpu(boot->mft2_clst) << sbi->cluster_bits;
	if (sbi->cluster_size < boot_sector_size)
		return -EINVAL;
	clusters = sbi->volume.size >> sbi->cluster_bits;
	if (clusters >> 32)
		return -EOPNOTSUPP;
	if (sbi->mft.lbo >= sbi->volume.size || sbi->mft.lbo2 >= sbi->volume.size)
		return -EINVAL;
	sbi->used.bitmap.nbits = clusters;

	rec = kzalloc(record_size, GFP_NOFS);
	if (!rec)
		return -ENOMEM;
	sbi->new_rec = rec;
	rec->rhdr.sign = NTFS_FILE_SIGNATURE;
	rec->rhdr.fix_off = cpu_to_le16(MFTRECORD_FIXUP_OFFSET);
	fn = (sbi->record_size >> SECTOR_SHIFT) + 1;
	rec->rhdr.fix_num = cpu_to_le16(fn);
	ao = ALIGN(MFTRECORD_FIXUP_OFFSET + sizeof(short) * fn, 8);
	rec->attr_off = cpu_to_le16(ao);
	rec->used = cpu_to_le32(ao + ALIGN(sizeof(enum ATTR_TYPE), 8));
	rec->total = cpu_to_le32(sbi->record_size);
	((struct ATTRIB *)Add2Ptr(rec, ao))->type = ATTR_END;

	sb->s_blocksize = min_t(u32, sbi->cluster_size, PAGE_SIZE);
	sb->s_blocksize_bits = blksize_bits(sb->s_blocksize);
	return 0;
}

/* The restart pages say whether a replay is needed: as ntfs_ro.c
 * log_clean, an empty log (first page all 0xFF) and two valid restart
 * pages with no client in use or the clean flag need none. Returns 1 to
 * replay, 0 when clean, NTFS_FSLOG_HIBERNATED for a version 2.0 log,
 * negative when the restart area is not readable. */
static int ciuki_log_state(struct ntfs_sb_info *sbi, struct ntfs_inode *ni)
{
	struct ciuki_fslog *c = sbi->ciuki;
	u8 *page = kmalloc(4096, GFP_NOFS);
	u32 psize, i;
	int err, unclean = 0, invalid = 0;

	if (!page)
		return -ENOMEM;
	if (ni->vfs_inode.i_size < 8192) {
		err = -EINVAL;
		goto out;
	}
	err = ntfs_read_run_nb(sbi, &ni->file.run, 0, page, 4096, NULL);
	if (err)
		goto out;
	for (i = 0; i < 4096 && page[i] == 0xFF; i++)
		;
	if (i == 4096) {
		err = 0;
		goto out;
	}
	psize = le32_to_cpu(((struct RESTART_HDR *)page)->sys_page_size);
	if (psize != 4096 && psize != 8192 && psize != 16384) {
		err = -EINVAL;
		goto out;
	}
	if (psize > 4096) {
		u8 *big = krealloc(page, psize, GFP_NOFS);

		if (!big) {
			err = -ENOMEM;
			goto out;
		}
		page = big;
	}
	c->log_bytes = 2 * psize;
	for (i = 0; i < 2; i++) {
		struct RESTART_HDR *rh = (struct RESTART_HDR *)page;
		const struct RESTART_AREA *ra;
		u16 ro;

		err = ntfs_read_run_nb(sbi, &ni->file.run, (u64)i * psize, page, psize, NULL);
		if (err)
			goto out;
		if (rh->rhdr.sign != NTFS_RSTR_SIGNATURE ||
		    ntfs_fix_post_read(&rh->rhdr, psize, false) ||
		    le32_to_cpu(rh->sys_page_size) != psize) {
			invalid++;
			continue;
		}
		if (le16_to_cpu(rh->major_ver) == 2 && !le16_to_cpu(rh->minor_ver)) {
			err = NTFS_FSLOG_HIBERNATED;
			goto out;
		}
		ro = le16_to_cpu(rh->ra_off);
		if (ro & 7 || ro + sizeof(struct RESTART_AREA) > psize) {
			invalid++;
			continue;
		}
		ra = Add2Ptr(rh, ro);
		if (ra->client_idx[1] != LFS_NO_CLIENT_LE && !(le16_to_cpu(ra->flags) & 2))
			unclean++;
	}
	err = unclean ? 1 : invalid ? -EINVAL : 0;
out:
	kfree(page);
	return err;
}

static int ciuki_replay(struct ciuki_fslog *c, struct ntfs_sb_info *sbi)
{
	struct super_block *sb = sbi->sb;
	struct ntfs_fslog_report *rep = c->report;
	struct MFT_REF ref;
	struct inode *inode, *log_inode;
	struct ntfs_inode *ni;
	struct ATTRIB *attr;
	struct VOLUME_INFO *info;
	bool hibernated;
	int err, state;
	u8 *boot = kmalloc(c->sector, GFP_NOFS);

	if (!boot)
		return -ENOMEM;
	err = ciuki_read_sectors(c, 0, 1, boot);
	if (!err)
		err = ciuki_init_from_boot(sbi, (const struct NTFS_BOOT *)boot);
	kfree(boot);
	if (err)
		return err;

	/* CiukiOS: hibernation first, with nothing written (sb read-only)
	 * and every inode it loaded dropped afterwards. */
	sb->s_flags |= SB_RDONLY;
	ref.low = cpu_to_le32(MFT_REC_MFT);
	ref.high = 0;
	ref.seq = cpu_to_le16(1);
	inode = ntfs_iget5(sb, &ref, NULL);
	if (IS_ERR(inode)) {
		u64 t64 = sbi->mft.lbo;

		sbi->mft.lbo = sbi->mft.lbo2;
		inode = ntfs_iget5(sb, &ref, NULL);
		sbi->mft.lbo = t64;
	}
	if (IS_ERR(inode))
		return PTR_ERR(inode);
	sbi->mft.ni = ntfs_i(inode);
	err = ni_load_all_mi(sbi->mft.ni);
	if (!err)
		err = ciuki_hibernated(sbi, &hibernated);
	iput(inode);
	sbi->mft.ni = NULL;
	ciuki_drop_cache(c);
	sb->s_flags &= ~SB_RDONLY;
	if (c->vol->read_only)
		sb->s_flags |= SB_RDONLY;
	if (err)
		return err;
	if (hibernated) {
		rep->outcome = NTFS_FSLOG_HIBERNATED;
		ciuki_message("hiberfil.sys holds a hibernation image");
		return 0;
	}

	/* super.c ntfs_fill_super lines 1252-1340: $Volume, $MFTMirr, $LogFile. */
	ref.low = cpu_to_le32(MFT_REC_VOL);
	ref.seq = cpu_to_le16(MFT_REC_VOL);
	inode = ntfs_iget5(sb, &ref, NULL);
	if (IS_ERR(inode)) {
		ntfs_err(sb, "Failed to load $Volume.");
		return PTR_ERR(inode);
	}
	ni = ntfs_i(inode);
	attr = ni_find_attr(ni, NULL, NULL, ATTR_VOL_INFO, NULL, 0, NULL, NULL);
	if (!attr || is_attr_ext(attr) ||
	    !(info = resident_data_ex(attr, SIZEOF_ATTRIBUTE_VOLUME_INFO))) {
		ntfs_err(sb, "$Volume is corrupted.");
		iput(inode);
		return -EINVAL;
	}
	sbi->volume.major_ver = info->major_ver;
	sbi->volume.minor_ver = info->minor_ver;
	sbi->volume.flags = info->flags;
	sbi->volume.ni = ni;
	if (info->flags & VOLUME_FLAG_DIRTY)
		sbi->volume.real_dirty = true;

	ref.low = cpu_to_le32(MFT_REC_MIRR);
	ref.seq = cpu_to_le16(MFT_REC_MIRR);
	inode = ntfs_iget5(sb, &ref, NULL);
	if (IS_ERR(inode)) {
		ntfs_err(sb, "Failed to load $MFTMirr.");
		return PTR_ERR(inode);
	}
	/* CiukiOS: review r1 L5, a real $MFTMirr is at most max(4 records, 1 cluster). */
	if (ntfs_up_cluster(sbi, inode->i_size) > max_t(u64, 4 * sbi->record_size, sbi->cluster_size)) {
		iput(inode);
		return -EINVAL;
	}
	sbi->mft.recs_mirr = ntfs_up_cluster(sbi, inode->i_size) >> sbi->record_bits;
	iput(inode);

	ref.low = cpu_to_le32(MFT_REC_LOG);
	ref.seq = cpu_to_le16(MFT_REC_LOG);
	log_inode = ntfs_iget5(sb, &ref, NULL);
	if (IS_ERR(log_inode)) {
		ntfs_err(sb, "Failed to load \x24LogFile.");
		return PTR_ERR(log_inode);
	}
	ni = ntfs_i(log_inode);

	/* CiukiOS: only an unclean log is replayed. */
	state = ciuki_log_state(sbi, ni);
	if (state <= 0 || state == NTFS_FSLOG_HIBERNATED) {
		iput(log_inode);
		if (state == NTFS_FSLOG_HIBERNATED) {
			rep->outcome = NTFS_FSLOG_HIBERNATED;
			ciuki_message("$LogFile version 2.0 (Windows fast startup)");
			return 0;
		}
		if (!state)
			rep->outcome = NTFS_FSLOG_CLEAN;
		return state;
	}

	err = ntfs_loadlog_and_replay(ni, sbi);
	iput(log_inode);
	if (err)
		return err;
	if (sbi->flags & NTFS_FLAGS_NEED_REPLAY) {
		if (sb_rdonly(sb)) {
			rep->outcome = NTFS_FSLOG_NEEDS_REPLAY;
			return 0;
		}
		ntfs_warn(sb, "failed to replay log file. Can't mount rw!");
		return c->replay_err < 0 ? c->replay_err : -EINVAL;
	}
	if (sb_rdonly(sb)) {
		/* Analysis found nothing to redo or undo. */
		rep->outcome = NTFS_FSLOG_CLEAN;
		return 0;
	}

	/* CiukiOS: the dirty flag this replay set is cleared last, unless
	 * ntfs3 marked the volume (an error, or dirty at the start). */
	if (c->marked_dirty && !sbi->volume.real_dirty && !c->error_marked) {
		/* $MFTMirr first: the $Volume record with the flag cleared is
		 * staged, copied to the mirror and made durable there, then
		 * written to $MFT. A cut leaves $MFT saying dirty (chkdsk),
		 * never a clean $MFT beside a mirror that says otherwise. */
		c->staging = true;
		err = ntfs_set_state(sbi, NTFS_DIRTY_CLEAR);
		c->staging = false;
		if (!err)
			err = ciuki_mirror(c, sbi);
		if (!err && c->ovl_count) {
			err = ciuki_ovl_commit(c);
			if (!err)
				err = sync_blockdev(c);
		}
		if (err) {
			/* $MFT may still say dirty: so does the report. */
			sbi->volume.flags |= VOLUME_FLAG_DIRTY;
			ciuki_ovl_drop(c);
			return err;
		}
	}
	rep->outcome = NTFS_FSLOG_REPLAYED;
	return 0;
}

int ntfs_fslog_replay(const struct ntfs_fslog_volume *vol, struct ntfs_fslog_report *report)
{
	static struct ciuki_fslog *busy;
	struct ciuki_fslog *expected = NULL;
	struct ciuki_fslog *c;
	struct ntfs_sb_info *sbi;
	struct super_block *sb;
	u32 budget;
	int err;

	if (!report)
		return -EINVAL;
	memset(report, 0, sizeof(*report));
	report->outcome = NTFS_FSLOG_FAILED;
	if (!vol || !vol->read || !vol->memory || !vol->memory->alloc || !vol->memory->release ||
	    vol->sector_size < 512 || vol->sector_size > 4096 || !is_power_of_2(vol->sector_size) ||
	    !vol->sectors || (!vol->read_only && (!vol->write || !vol->flush))) {
		report->error = -EINVAL;
		return report->error;
	}
	c = vol->memory->alloc(vol->memory->ctx, (sizeof(*c) + 4095) & ~4095u);
	if (!c) {
		report->error = -ENOMEM;
		return report->error;
	}
	memset(c, 0, sizeof(*c));
	if (!__atomic_compare_exchange_n(&busy, &expected, c, false, __ATOMIC_ACQUIRE,
					 __ATOMIC_RELAXED)) {
		vol->memory->release(vol->memory->ctx, c, (sizeof(*c) + 4095) & ~4095u);
		report->error = -EBUSY;
		return report->error;
	}
	ciuki_current = c;
	c->vol = vol;
	c->report = report;
	c->sector = vol->sector_size;
	c->sector_bits = (u8)blksize_bits(vol->sector_size);
	c->sectors = vol->sectors;
	c->seed = vol->seed ? vol->seed : 0x4e544653u;
	if (vol->memory->budget) {
		budget = vol->memory->budget(vol->memory->ctx);
		c->limit = (u64)budget * 4096;
		c->has_limit = true;
	}

	err = -ENOMEM;
	sbi = kzalloc(sizeof(*sbi), GFP_NOFS);
	sb = kzalloc(sizeof(*sb), GFP_NOFS);
	c->bounce = kmalloc(c->sector, GFP_NOFS);
	c->fill = kmalloc(FILL_BYTES, GFP_NOFS);
	if (sbi && sb && c->bounce && c->fill) {
		memset(c->fill, 0xFF, FILL_BYTES);
		sbi->sb = sb;
		sbi->ciuki = c;
		sb->s_fs_info = sbi;
		sb->s_bdev = c;
		if (vol->read_only)
			sb->s_flags |= SB_RDONLY;
		err = ciuki_replay(c, sbi);
	}
	if (err) {
		report->outcome = NTFS_FSLOG_FAILED;
		report->error = err;
	}
	if (sbi)
		report->volume_dirty = !!(sbi->volume.flags & VOLUME_FLAG_DIRTY);
	ciuki_ovl_drop(c);
	ciuki_drop_cache(c);
	report->peak_bytes = c->peak;
	ciuki_release_all(c);
	ciuki_current = NULL;
	__atomic_store_n(&busy, NULL, __ATOMIC_RELEASE);
	vol->memory->release(vol->memory->ctx, c, (sizeof(*c) + 4095) & ~4095u);
	return err;
}
