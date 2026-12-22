/* Read-only filesystem interface, F4. SPDX-License-Identifier: GPL-2.0-only
 *
 * Driver calls are serialized under the VFS namespace lock, may sleep and
 * use ONLY the supplied shared block cache. No private block cache or
 * driver-owned aliases; writes only through the optional write operations
 * below (fx-bc-ntfsw). IDs and sizes are 64-bit and
 * contain no implied cluster/LBA encoding. metadata() validates an ID.
 * readdir's cursor is opaque to the VFS, zero starts, and success advances
 * exactly one logical entry (all sections of a multi-extent file together).
 * Driver walks and storage are bounded, exhaustion is an explicit error.
 * Driver lookup uses long/supplied names; the VFS builds the complete bounded
 * directory view before resolving aliases or returning any entries.
 *
 * generation() observes readiness/media identity; it never retries a failed
 * read. mount_generation is captured only after mount succeeds. A mismatch
 * or media loss invalidates cache, alias views, nodes/cwd/search identities,
 * removes the drive letter, and leaves every old open description failing
 * EIO. The caller must invalidate before reusing the mount/letter. unmount
 * releases parser state only; old nodes carry a VFS mount generation, never
 * a pointer into driver workspace. No public native ABI is defined here.
 *
 * f4-04 additions. A node may carry status: a negative FS_E* error (for
 * example EOPNOTSUPP for compressed, encrypted or reparse content, EIO for a
 * damaged record) that every lookup of that name returns. The entry is still
 * listed by readdir, so the file is visible but never opened with wrong
 * bytes. Drivers may declare FS_RO_STREAM_SYNTAX (a ':' in a lookup component
 * is alternate-data-stream syntax: EOPNOTSUPP, not ENOENT) and
 * FS_RO_DRIVER_COLLATION (the driver's lookup() implements the volume's own
 * case folding; the VFS falls back to it when its folding finds no name and
 * maps the answer back onto the view entry with the same id; fx-ntfsbeta:
 * for a name whose node it cannot open, the driver's lookup() returns that
 * status with out->id set, so fs_ro_lookup_entry still finds it). Entries whose
 * names the VFS cannot represent are omitted by the driver and counted in
 * the volume's names_omitted.
 */
#ifndef CIUKI_FS_RO_H
#define CIUKI_FS_RO_H
#include "../../fs/cache.h"
#include "../../fs/path.h"
#define FS_RO_DIRECTORY 16u
#define FS_RO_READONLY 1u
/* fx-usbstick round 2: no directory has an entry limit (Windows lists any
 * size: FastFAT's FatQueryDirectory and Linux readdir read entries from an
 * offset). A directory view, and a driver's enumeration snapshot, takes
 * 4 KiB pages as the directory is read, up to fs_ro_page_budget() pages
 * fixed when its build starts: a quarter of the free physical pages, never
 * fewer than FS_RO_VIEW_MIN_PAGES. Past that the directory fails with
 * -FS_ENOMEM, never a truncated listing. A volume keeps at most
 * FS_RO_VIEW_CACHE views and, beyond its two most recently used ones, about
 * an eighth of the free pages; the least recently used views are released
 * first. Views are caches: a rebuilt view has the same order and aliases. */
#define FS_RO_VIEW_MIN_PAGES 64u
#define FS_RO_VIEW_CACHE 64u
/* fx-ntfsbeta round 2: the longest label a mounted volume holds, UTF-8 with
 * its NUL (an NTFS label of 32 UTF-16 units: 96 bytes). */
#define FS_RO_LABEL_BYTES 100u
/* fx-usbstick round 5: a UTF-8 label into a smaller buffer (size > 0): the
 * whole characters that fit in size-1 bytes, then NUL, never a broken
 * sequence (an exFAT label is up to 33 bytes, many label records hold 11 or
 * 32). Returns the bytes copied. */
static inline size_t fs_ro_label_copy(char *out, size_t size, const char *label)
{
    size_t n = 0;
    while (n + 1 < size && label[n]) n++;
    if (label[n] && n) while (n && ((unsigned char)label[n] & 0xc0u) == 0x80u) n--;
    for (size_t i = 0; i < n; i++) out[i] = label[i];
    out[n] = 0;
    return n;
}
static inline uint32_t fs_ro_page_budget(void)
{
    uint32_t pages = fs_free_pages() / 4u;
    return pages > FS_RO_VIEW_MIN_PAGES ? pages : FS_RO_VIEW_MIN_PAGES;
}
/* A growable table of zeroed NORMAL-zone pages (views, driver snapshots):
 * fs_ro_pages_add appends one page (-FS_ENOMEM once count reaches limit or
 * memory runs out); fs_ro_pages_free returns every page and the spine. */
struct fs_ro_pages { void **page; uint32_t count, capacity; };
int fs_ro_pages_add(struct fs_ro_pages *, uint32_t limit);
void fs_ro_pages_free(struct fs_ro_pages *);
struct fs_ro_cursor { uint64_t opaque[4]; };
struct fs_ro_node {
    uint64_t id, parent, size;
    /* Provider UTC FILETIMEs; zero means unavailable. Internal VFS metadata. */
    uint64_t create_time, access_time, write_time;
    uint8_t attr;
    /* fx-ntfswrite round 3: FS_RO_EXT_* (ALLOCATED and COMPRESSIBLE from
     * metadata() only; round 4: COMPRESSED, SPARSE and ENCRYPTED from every
     * NTFS lookup, listing and metadata; zero for other providers). */
    uint8_t ext;
    char name[FS_NAME_BYTES], alias[40];
    int32_t status; /* 0 or negative FS_E*: lookup fails with it (see above) */
    uint64_t allocated; /* bytes on disk when ext has FS_RO_EXT_ALLOCATED */
};
/* FILE_ATTRIBUTE_COMPRESSED (NTFS), and a valid `allocated`. */
#define FS_RO_EXT_COMPRESSED 1u
#define FS_RO_EXT_ALLOCATED 2u
#define FS_RO_EXT_COMPRESSIBLE 4u /* the provider compresses this object (set_compression) */
/* fx-ntfswrite round 4: FILE_ATTRIBUTE_SPARSE_FILE and _ENCRYPTED (NTFS);
 * FS_RO_EXT_FILE_ATTRIBUTES are the bits the Win32 attributes report. */
#define FS_RO_EXT_SPARSE 8u
#define FS_RO_EXT_ENCRYPTED 16u
/* fx-ntfsbeta: FILE_ATTRIBUTE_REPARSE_POINT (an NTFS junction or symbolic
 * link, listed and found by fs_ro_lookup_entry, never opened). */
#define FS_RO_EXT_REPARSE 32u
#define FS_RO_EXT_FILE_ATTRIBUTES (FS_RO_EXT_COMPRESSED | FS_RO_EXT_SPARSE | FS_RO_EXT_ENCRYPTED | FS_RO_EXT_REPARSE)
struct fs_ro_volume;
/* fx-ntfswrite round 4: one bounded step of a compression change (ntfs_rw.h
 * ntfs_rw_set_compression_step): position in/out (byte offset of the next
 * step, 0 first), units in (at most, 0 all), total and done out. */
struct fs_ro_cstep { uint64_t position, total; uint32_t units; bool done; };
struct fs_ro_space {
    uint32_t cluster_bytes;
    uint64_t total_clusters, free_clusters;
};
#define FS_RO_STREAM_SYNTAX 1u
#define FS_RO_DRIVER_COLLATION 2u
/* Driver-supplied aliases are hints (ISO 9660 PVD names): an alias the view
 * refuses (not 8.3, or colliding) is dropped and a NAME~n alias generated,
 * instead of failing the directory with EIO. */
#define FS_RO_ALIAS_ADVISORY 4u
/* fx-bc-ntfsw: optional mutation of a mounted volume (NTFS). The driver
 * sets fs_ro_volume.writable only for a read-write mount (clean volume,
 * device with a qualified flush); otherwise ro_reason names why it stayed
 * read-only and every mutation is EROFS. Calls are serialized under the VFS
 * namespace lock like the read operations, write only through the shared
 * block cache (cache_write) and order durability with cache_barrier.
 * Names are single long-name components as the view shows them; attr uses
 * the FAT bits (1 read-only, 2 hidden, 4 system, 0x20 archive); times are
 * UTC FILETIMEs, zero leaving a time unchanged. remove() refuses a
 * non-empty directory (ENOTEMPTY). Use the fs_ro_* wrappers below: they
 * keep the VFS name views coherent. */
struct fs_ro_write_ops {
    int (*create)(struct fs_ro_volume *, uint64_t dir, const char *name, uint8_t attr, bool directory, struct fs_ro_node *out);
    int (*write)(struct fs_ro_volume *, uint64_t id, uint64_t offset, const void *, size_t, size_t *done);
    int (*resize)(struct fs_ro_volume *, uint64_t id, uint64_t size);
    int (*remove)(struct fs_ro_volume *, uint64_t dir, const char *name);
    int (*rename)(struct fs_ro_volume *, uint64_t from_dir, const char *from, uint64_t to_dir, const char *to);
    int (*set_attr)(struct fs_ro_volume *, uint64_t id, uint8_t attr);
    int (*set_times)(struct fs_ro_volume *, uint64_t id, uint64_t create, uint64_t access, uint64_t write);
    int (*sync)(struct fs_ro_volume *);
    int (*free_space)(struct fs_ro_volume *, uint64_t *bytes, uint32_t *cluster_bytes);
    /* fx-ntfswrite round 3: FSCTL_SET_COMPRESSION (NTFS); null elsewhere
     * (EOPNOTSUPP). force compresses a file already flagged again. Round 4:
     * step null converts the whole object; otherwise one bounded step
     * (struct fs_ro_cstep). */
    int (*set_compression)(struct fs_ro_volume *, uint64_t id, bool compressed, bool force, struct fs_ro_cstep *step);
    /* fx-ntfsbeta round 2: the volume label (UTF-8, NUL-terminated, ""
     * removes it) under the filesystem's own rules (EINVAL otherwise); on
     * success volume_label holds the label as read back. Null where CiukiOS
     * does not write labels (EROFS). */
    int (*set_label)(struct fs_ro_volume *, const char *label);
};
struct fs_ro_ops {
    const char *name;
    int (*probe)(struct block_cache *, struct blkdev *, uint64_t start);
    int (*mount)(struct fs_ro_volume *);
    void (*unmount)(struct fs_ro_volume *);
    int (*root)(struct fs_ro_volume *, struct fs_ro_node *);
    int (*lookup)(struct fs_ro_volume *, uint64_t directory, const char *, struct fs_ro_node *);
    int (*readdir)(struct fs_ro_volume *, uint64_t directory, struct fs_ro_cursor *, struct fs_ro_node *);
    int (*read)(struct fs_ro_volume *, uint64_t id, uint64_t offset, void *, size_t, size_t *done);
    int (*metadata)(struct fs_ro_volume *, uint64_t id, struct fs_ro_node *);
    uint32_t (*generation)(struct fs_ro_volume *);
    uint32_t flags; /* FS_RO_* */
    int (*space)(struct fs_ro_volume *, struct fs_ro_space *);
    const struct fs_ro_write_ops *write; /* fx-bc-ntfsw: optional, see below */
    /* fx-ntfsreparse: optional; the raw reparse data (REPARSE_DATA_BUFFER)
     * of id into buf (cap bytes, *length set); -FS_ENOENT when id is not a
     * reparse point, null where the filesystem has none. */
    int (*reparse)(struct fs_ro_volume *, uint64_t id, void *buf, size_t cap, size_t *length);
};
struct fs_ro_view;
/* fx-gap61 w32r4: directory change notification (FindFirstChangeNotification)
 * for writable fs_ro volumes (NTFS). Every mutation wrapper below reports one
 * event after it changed the volume, from the mutating task, under VFS_IO
 * (the namespace lock released). The hook (fs_ro_volume.changed, set by the
 * VFS when the volume is attached, null otherwise) must not block or do I/O.
 * classes are the FILE_NOTIFY_CHANGE_* bits. dir is the parent directory id
 * of the changed entry; to_dir differs only for a move; id is the entry when
 * known. A data change of an id (write, resize, attributes, times) names the
 * directories whose name views list the id; when none is cached, or more
 * than FS_RO_CHANGE_PARENTS do, `anywhere` asks the VFS to signal every watch
 * of the volume (a spurious signal, never a lost one). For remove and rename
 * `known` says whether the entry was found in the cached view of its
 * directory (its kind and id are then exact). */
#define FS_RO_CHANGE_FILE_NAME 0x001u
#define FS_RO_CHANGE_DIR_NAME 0x002u
#define FS_RO_CHANGE_ATTRIBUTES 0x004u
#define FS_RO_CHANGE_SIZE 0x008u
#define FS_RO_CHANGE_LAST_WRITE 0x010u
#define FS_RO_CHANGE_LAST_ACCESS 0x020u
#define FS_RO_CHANGE_CREATION 0x040u
#define FS_RO_CHANGE_PARENTS 4u
#define FS_RO_PARENT_CACHE 16u
enum fs_ro_change_kind { FS_RO_CHANGE_CREATE, FS_RO_CHANGE_REMOVE, FS_RO_CHANGE_RENAME, FS_RO_CHANGE_DATA };
struct fs_ro_change {
    uint64_t dir, to_dir, id;
    uint32_t classes;
    enum fs_ro_change_kind kind;
    bool directory, known, anywhere;
};
struct fs_ro_volume {
    const struct fs_ro_ops *ops;
    struct block_cache *cache;
    struct blkdev *dev;
    uint64_t start, sectors;
    uint32_t mount_generation, view_count, names_omitted;
    uint32_t view_builds, lookups, lookup_ticks; /* cumulative since mount */
    uint64_t volume_identity; /* ISO PVD identity, not the mount generation */
    uint32_t volume_serial;   /* Windows 9x ISO checksum; zero is valid. */
    bool volume_serial_valid;
    uint32_t filesystem_flags; /* Win32 FILE_* volume capabilities, supplied by the mounted driver. */
    /* fx-usbstick round 5: an exFAT label's 33 UTF-8 bytes and NUL;
     * fx-ntfsbeta round 2: an NTFS label of 32 UTF-16 units, up to 96 bytes. */
    char volume_label[FS_RO_LABEL_BYTES];
    bool mounted;
    void *state;
    struct fs_ro_view *views; /* host VFS names, never cached media blocks */
    const char *diagnostic;
    bool writable;            /* fx-bc-ntfsw: read-write mount (ops->write set) */
    const char *ro_reason;    /* why a writable driver mounted read-only */
    /* fx-gap61 w32r4: change hook (above); set after mount by the VFS. */
    void (*changed)(void *, struct fs_ro_volume *, const struct fs_ro_change *);
    void *changed_ctx;
    /* Recent (id, parent directory) pairs from lookups and creations, so a
     * data change of an open file names its directory without I/O after its
     * view was dropped. A remove or rename of an entry not found in the
     * cached view clears it (a stale pair could name the wrong directory). */
    struct { uint64_t id, dir; } parent_cache[FS_RO_PARENT_CACHE];
    unsigned parent_next;
    /* fx-usbstick round 2: mutation wrapper calls that reached the driver,
     * whatever their result (a failed call may have written). The storage
     * writer's quick removal (storage.h STORAGE_QUIET_MS) syncs a removable
     * volume once this count stops changing. Zeroed by fs_ro_mount. */
    uint64_t mutations;
};
/* fx-scrun: the volume serial number Windows reports for a read-only
 * provider (GetVolumeInformation, GetFileInformationByHandle, INT 21h
 * 71A6h): an ISO 9660 disc's Windows 9x checksum, else the low half of the
 * provider's identity (the NTFS and exFAT boot-sector serial). */
static inline uint32_t fs_ro_volume_serial(const struct fs_ro_volume *v)
{
    return v->volume_serial_valid ? v->volume_serial : (uint32_t)v->volume_identity;
}
extern const struct fs_ro_ops iso9660_ops;
extern const struct fs_ro_ops ntfs_ops;
extern const struct fs_ro_ops exfat_ops;
/* Valid VFS 8.3 alias syntax (uppercase CP437 in UTF-8, one dot); out receives the
 * canonical form. Drivers use it to drop on-media aliases the view refuses. */
bool fs_ro_short_name(const char *name, char out[40]);
int fs_ro_mount(struct fs_ro_volume *, const struct fs_ro_ops *, struct block_cache *,
                struct blkdev *, uint64_t start, uint64_t sectors);
void fs_ro_unmount(struct fs_ro_volume *);
int fs_ro_check(struct fs_ro_volume *);
int fs_ro_lookup(struct fs_ro_volume *, uint64_t dir, const char *, struct fs_ro_node *);
/* fx-ntfsbeta: the lookup of a name operation (stat, delete, rename): an
 * entry listed with status EOPNOTSUPP (content the driver does not open: an
 * NTFS EFS-encrypted file, a junction or a symbolic link) is found, with
 * out->status set, as Windows deletes, renames and reports the attributes of
 * those without the key or the target. Any other status still fails. The
 * caller must never read, list, enter or create inside such a node. */
int fs_ro_lookup_entry(struct fs_ro_volume *, uint64_t dir, const char *, struct fs_ro_node *);
int fs_ro_next(struct fs_ro_volume *, uint64_t dir, uint32_t *cursor, struct fs_ro_node *);
int fs_ro_read(struct fs_ro_volume *, uint64_t id, uint64_t offset, void *, size_t, size_t *);
/* fx-bc-ntfsw mutation wrappers: EROFS unless the volume is writable. */
int fs_ro_writable(struct fs_ro_volume *);
int fs_ro_create(struct fs_ro_volume *, uint64_t dir, const char *name, uint8_t attr, bool directory, struct fs_ro_node *out);
int fs_ro_write(struct fs_ro_volume *, uint64_t id, uint64_t offset, const void *, size_t, size_t *done);
int fs_ro_resize(struct fs_ro_volume *, uint64_t id, uint64_t size);
int fs_ro_remove(struct fs_ro_volume *, uint64_t dir, const char *name);
int fs_ro_rename(struct fs_ro_volume *, uint64_t from_dir, const char *from, uint64_t to_dir, const char *to);
int fs_ro_set_attr(struct fs_ro_volume *, uint64_t id, uint8_t attr);
int fs_ro_set_times(struct fs_ro_volume *, uint64_t id, uint64_t create, uint64_t access, uint64_t write);
int fs_ro_set_compression(struct fs_ro_volume *, uint64_t id, bool compressed, bool force, struct fs_ro_cstep *step);
int fs_ro_set_label(struct fs_ro_volume *, const char *label); /* fx-ntfsbeta round 2 */
int fs_ro_sync(struct fs_ro_volume *);
int fs_ro_free_space(struct fs_ro_volume *, uint64_t *bytes, uint32_t *cluster_bytes);
/* Fresh metadata of id (size, times, attributes) for a changed open file. */
int fs_ro_refresh(struct fs_ro_volume *, uint64_t id, struct fs_ro_node *out);
/* fx-ntfsreparse (review L9): the same for a name operation's entry: a
 * driver whose metadata() refuses content it does not open (EOPNOTSUPP: an
 * NTFS EFS file, a reparse point) may still fill out from the object's
 * record, with out->id and out->status = -FS_EOPNOTSUPP; that answers 0 here
 * (times, attributes, size; out->status kept). Never a licence to read. */
int fs_ro_refresh_entry(struct fs_ro_volume *, uint64_t id, struct fs_ro_node *out);

/* ---- fx-ntfsreparse: junctions and symbolic links -----------------------
 * The two name-surrogate reparse points Windows' I/O manager follows while
 * it opens a path (Microsoft Learn "Reparse Point Tags", WIN32_FIND_DATA
 * dwReserved0): IO_REPARSE_TAG_MOUNT_POINT (junctions and volume mount
 * points, Windows 2000/XP) and IO_REPARSE_TAG_SYMLINK (Vista and later,
 * absolute or SYMLINK_FLAG_RELATIVE). Any other tag stays an entry that is
 * listed, renamed and deleted but never opened (fx-ntfsbeta). A path
 * crosses at most FS_RO_LINK_HOPS of them ("There is a limit of 63 reparse
 * points on any given path", Microsoft Learn "Reparse Points"); the 64th,
 * and any loop, ends the walk with ELOOP (Win32 ERROR_CANT_RESOLVE_FILENAME,
 * 1921). */
#define FS_RO_TAG_MOUNT_POINT 0xA0000003u
#define FS_RO_TAG_SYMLINK 0xA000000Cu
#define FS_RO_SYMLINK_RELATIVE 1u
#define FS_RO_LINK_HOPS 63u
#define FS_RO_REPARSE_BYTES 16384u /* MAXIMUM_REPARSE_DATA_BUFFER_SIZE */
enum fs_ro_link_kind {
    FS_RO_LINK_DRIVE = 1, /* \??\X:\path: drive letter X (drive 0-25) */
    FS_RO_LINK_VOLUME,    /* \??\Volume{GUID}\path: volume (GUID text) */
    FS_RO_LINK_UNC,       /* \??\UNC\server\share\path (symbolic links) */
    FS_RO_LINK_RELATIVE,  /* relative symbolic link: from the link's folder */
    FS_RO_LINK_ROOTED     /* relative "\path": the root of the link's volume */
};
struct fs_ro_link {
    uint32_t tag;
    uint8_t kind, drive;
    /* "\??\Volume{...}" as the mount manager names the volume (its remote
     * database keys), without the trailing separator; FS_RO_LINK_VOLUME. */
    char volume[64];
    /* UTF-8, '/' separated: "/a/b" (DRIVE, VOLUME, ROOTED; "/" the root),
     * "a/../b" (RELATIVE), "/server/share/a" (UNC). */
    char path[FS_PATH_BYTES];
    /* Shown to the user (Properties, dir): the PrintName, else the
     * substitute name without its \??\ prefix; '\' separated. */
    char print[FS_PATH_BYTES];
};
/* Parses a REPARSE_DATA_BUFFER (Microsoft Learn "REPARSE_DATA_BUFFER";
 * libntfs-3g reparse.c valid_reparse_data, Linux fs/ntfs3 inode.c
 * ntfs_readlink_hlp): the substitute name decides, as Windows resolves it.
 * -FS_EOPNOTSUPP for another tag or a substitute Windows would not follow
 * from a local volume; -FS_EINVAL for a malformed buffer. Pure. */
int fs_ro_link_parse(const void *data, size_t length, struct fs_ro_link *out);
/* The reparse point id's tag and parsed target (ops->reparse); tag set
 * even when the target is refused (EOPNOTSUPP), 0 on other errors. */
int fs_ro_link(struct fs_ro_volume *, uint64_t id, struct fs_ro_link *out);
#endif
