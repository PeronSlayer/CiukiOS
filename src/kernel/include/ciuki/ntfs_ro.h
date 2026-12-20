/* Independent NTFS read subset. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NTFS_RO_H
#define CIUKI_NTFS_RO_H
#include <stddef.h>
#include <stdint.h>

/* Negative errors use the filesystem/Linux numbers, independent of libc. */
enum ntfs_ro_error {
    NTFS_RO_ENOENT=2, NTFS_RO_EIO=5, NTFS_RO_ENOMEM=12,
    NTFS_RO_ENOTDIR=20, NTFS_RO_EISDIR=21, NTFS_RO_EINVAL=22,
    NTFS_RO_ENAMETOOLONG=36, NTFS_RO_EILSEQ=84, NTFS_RO_EOPNOTSUPP=95
};
enum ntfs_ro_reason {
    NTFS_RO_OK, NTFS_RO_INVALID, NTFS_RO_UNSUPPORTED,
    /* On a successful read-only mount UNSUPPORTED (journal geometry), DIRTY,
     * RECOVERY_REQUIRED and HIBERNATED say why the volume cannot be written
     * (fx-ntfsbeta round 2: as libntfs-3g's read-only fallback); the
     * read-write mount refuses them. Check the return code. A failed mount
     * keeps RECOVERY_REQUIRED or HIBERNATED when the journal said so before
     * a later metadata check failed (fx-ntfslogmerge: the log is replayed
     * first, as Linux ntfs3 does); a device read error is INVALID. */
    NTFS_RO_DIRTY, NTFS_RO_RECOVERY_REQUIRED, NTFS_RO_HIBERNATED
};
/* Reads only; writes go through ntfs_rw.h on the same context. Success means
 * every requested byte was read. LBAs are relative to the containing volume, not the disk. */
typedef int (*ntfs_ro_read_blocks)(void *, uint64_t lba, uint32_t count, void *);
struct ntfs_ro;
struct ntfs_ro_node {
    uint64_t reference, size;
    uint32_t directory;
    uint32_t attributes;                           /* $STANDARD_INFORMATION flags (fx-bc-ntfsw) */
    uint64_t create_time, access_time, write_time; /* authoritative $STANDARD_INFORMATION */
    uint64_t allocated;                            /* fx-ntfswrite round 3: bytes on disk of $DATA ("size on disk") */
};
struct ntfs_ro_entry {
    uint64_t reference, size;
    uint32_t directory, name_space; /* 2 = DOS alias of the same reference */
    char name[1021];               /* at most 255 UTF-16 units, UTF-8 */
    uint32_t file_attributes;      /* FILE_NAME flags (f4-04): 1 RO, 2 hidden, 4 system, 0x20 archive */
};
typedef int (*ntfs_ro_emit)(void *, const struct ntfs_ro_entry *);

/* Caller reserves/charges this workspace (alignment of uint64_t) before
 * mount. No private block cache or global state. Serialize calls on a
 * context; callbacks must not reenter it. Entries expire on return.
 * Invalidate handles/context on media replacement before any further call.
 *
 * Memory (fx-bc-ntfsw round 3). ntfs_ro_mount takes everything from the
 * workspace (ntfs_ro_workspace_size bytes: state plus an arena for the worst
 * case). ntfs_ro_mount_paged needs only ntfs_ro_core_size() contiguous bytes;
 * buffers, $UpCase and long run lists come from the page source: alloc(ctx,
 * bytes) returns zeroed memory of 4096 bytes or a 16384-byte buffer (any
 * address the caller maps), release returns it. Allocation happens at mount
 * and on demand (a run list past 16 fragments, a resident value); all of it
 * is released by unmount, or by a failed mount. fx-ntfswrite round 3: run
 * lists have no length limit on a paged mount; the pages a long run list
 * takes beyond its first 1,036 runs are counted against budget(ctx) (the
 * most such pages the mount may hold at once; null: none but the source's
 * own) and refused past it with ENOMEM. They go back to the source at the
 * next call once their stream is no longer needed. The classic workspace
 * keeps its fixed budget (EOPNOTSUPP past 1,036 runs, 16 KiB lists). */
struct ntfs_ro_pages {
    void *(*alloc)(void *ctx, size_t bytes);
    void (*release)(void *ctx, void *p, size_t bytes);
    void *ctx;
    uint32_t (*budget)(void *ctx);
};
size_t ntfs_ro_workspace_size(void);
size_t ntfs_ro_core_size(void);
int ntfs_ro_mount(void *workspace, size_t bytes, ntfs_ro_read_blocks, void *opaque,
                  uint32_t sector_size, uint64_t volume_sectors,
                  struct ntfs_ro **out, enum ntfs_ro_reason *reason);
int ntfs_ro_mount_paged(void *workspace, size_t bytes, const struct ntfs_ro_pages *, ntfs_ro_read_blocks,
                        void *opaque, uint32_t sector_size, uint64_t volume_sectors,
                        struct ntfs_ro **out, enum ntfs_ro_reason *reason);
void ntfs_ro_unmount(struct ntfs_ro *);
/* Count the allocated bits in the volume's $Bitmap, excluding padding bits.
 * Serialized like other parser calls; outputs change only on success. */
int ntfs_ro_space(struct ntfs_ro *, uint32_t *cluster_bytes,
                  uint64_t *total_clusters, uint64_t *free_clusters);
/* fx-ntfsbeta: the volume label ($Volume's $VOLUME_NAME) in UTF-8, cut at a
 * whole character to fit cap bytes with its NUL; "" when there is none.
 * Round 2: at most the first NTFS_RO_LABEL_UNITS UTF-16 units, as Windows'
 * volume parameter block holds them (MAXIMUM_VOLUME_LABEL_LENGTH, 32 WCHARs);
 * libntfs-3g writes up to 128. Control characters read as '?'. 97 bytes
 * hold any shown label. */
#define NTFS_RO_LABEL_UNITS 32u
int ntfs_ro_label(struct ntfs_ro *, char *out, size_t cap);
int ntfs_ro_root(struct ntfs_ro *, struct ntfs_ro_node *);
int ntfs_ro_open(struct ntfs_ro *, uint64_t reference, struct ntfs_ro_node *);
/* fx-ntfsreparse: the node of an object whose content ntfs_ro_open refuses
 * (EOPNOTSUPP: an EFS-encrypted file, a reparse point): times, flags and
 * size from its base record, nothing of its content read. Only for the
 * name operations' reports (attributes, times, listing), never to read. */
int ntfs_ro_entry(struct ntfs_ro *, uint64_t reference, struct ntfs_ro_node *);
/* Lookup accepts one UTF-8 component (up to 255 UTF-16 units). No ADS or
 * separators. Long names and DOS aliases identify the same MFT reference.
 * fx-ntfsbeta: a name whose node is not opened (EOPNOTSUPP: EFS content, a
 * reparse point) sets only out->reference. */
int ntfs_ro_lookup(struct ntfs_ro *, const struct ntfs_ro_node *directory,
                   const char *component, struct ntfs_ro_node *);
/* Emits on-disk names, including explicitly marked aliases. Return 0 from
 * emit to continue, a negative error to abort. A partial listing on failure
 * must be discarded. Directory traversal validates the entire index. */
int ntfs_ro_list(struct ntfs_ro *, const struct ntfs_ro_node *, ntfs_ro_emit, void *);
/* Offset stays 64-bit; n is bounded to 1 MiB per operation. On error *read
 * is zero and the caller must discard buffer contents. No close I/O needed. */
int ntfs_ro_pread(struct ntfs_ro *, const struct ntfs_ro_node *, uint64_t offset,
                  void *buffer, size_t n, size_t *read);
/* fx-ntfsreparse: the raw $REPARSE_POINT value of reference (tag, length,
 * reserved, data: Microsoft REPARSE_DATA_BUFFER), at most
 * NTFS_RO_REPARSE_MAX bytes; ENOENT without one. Serialized like reads. */
#define NTFS_RO_REPARSE_MAX 16384u
int ntfs_ro_reparse(struct ntfs_ro *, uint64_t reference, void *buffer, size_t cap, size_t *length);
#endif
