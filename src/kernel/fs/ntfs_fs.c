/* NTFS adapter: ntfs_ro (f4-03) and its write engine (fx-bc-ntfsw) behind
 * the fs_ro interface (f4-04). Decisions and sources: docs/design/
 * f4-acceptance.md "## f4-04" and docs/validation/fx-bc-ntfsw.md.
 * All media bytes go through the shared block cache: reads by cache_read,
 * writes by cache_write, the library's ordering points by cache_barrier.
 * The adapter owns no block cache and keeps one bounded directory snapshot
 * inside its mount workspace. A read-write mount needs a clean volume and a
 * device with a qualified flush (blkdev_durable); otherwise the volume is
 * mounted read-only and the reason is logged and kept in ro_reason.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
#include <ciuki/ntfs_ro.h>
#include <ciuki/ntfs_rw.h>
#include <ciuki/ntfs_fslog.h>
#ifdef FS_HOST
#include <stdio.h>
#define ntfs_log(...) do { fprintf(stderr,__VA_ARGS__); fputc('\n',stderr); } while (0)
#else
#define ntfs_log klog
#endif

#define OMITTED_DIRS 32u                   /* directories whose omitted names were counted */
#define NO_NAME UINT32_MAX
#define METAFILES 24u                      /* MFT records 0-23 are NTFS system files */
#define READ_CHUNK (1024u * 1024u)         /* ntfs_ro_pread limit */
#define NS_POSIX 0u
#define NS_WIN32 1u
#define NS_DOS 2u

struct raw {
    uint64_t ref, size;
    uint64_t create_time, access_time, write_time;
    uint32_t name, alias, attrs;
    int32_t status;
    uint8_t ns, directory, keep;
};
/* One mount: this header, then the library core (ntfs_ro_core_size) in the
 * same contiguous allocation (page aligned; the library demands uint64
 * alignment). Round 3: the directory snapshot and every library buffer live
 * in 4 KiB pages (NORMAL zone, never ISA DMA memory) or 16 KiB runs, taken on
 * demand and returned at unmount. */
#define RAW_PER_PAGE (4096u / (uint32_t)sizeof(struct raw))
struct ntfs_fs {
    size_t bytes;
    struct ntfs_ro *lib;
    struct fs_ro_volume *volume;
    int io_error;
    uint32_t units; /* fx-usbstick r2 (I1): 512-byte units per library sector */
    uint32_t cluster_bytes; /* fx-ntfswrite round 3: compression needs clusters of 4 KB at most */
    /* Directories whose omitted names are counted in volume->names_omitted. */
    uint32_t counted_used;
    uint64_t counted[OMITTED_DIRS];
    /* Snapshot of one directory, rebuilt at cursor zero. fx-usbstick round
     * 2: any size. The index entries (64 bytes each), their UTF-8 names and
     * the listed order (uint32 per entry) go to pages taken as needed,
     * bounded by fs_ro_page_budget() (fs_ro.h) instead of an entry count,
     * and given back when the listing reaches its end or fails, when a
     * mutation makes it stale, at the next snapshot and at unmount. */
    uint64_t directory;
    bool valid;
    uint32_t raw_used, order_used, pool_used, budget;
    struct fs_ro_pages raw, pool, order;
};
static struct raw *RAW(struct ntfs_fs *s, uint32_t i) { return (struct raw *)s->raw.page[i / RAW_PER_PAGE] + i % RAW_PER_PAGE; }
static char *NAME(struct ntfs_fs *s, uint32_t off) { return (char *)s->pool.page[off >> 12] + (off & 4095u); }
static uint32_t *ORDER(struct ntfs_fs *s, uint32_t k) { return (uint32_t *)s->order.page[k >> 10] + (k & 1023u); }
static void snap_release(struct ntfs_fs *s)
{
    fs_ro_pages_free(&s->raw); fs_ro_pages_free(&s->pool); fs_ro_pages_free(&s->order);
    s->valid = false; s->raw_used = s->order_used = s->pool_used = 0;
}
/* Pages left to table t within the snapshot's budget (temp: a table that
 * is not one of the snapshot's own). */
static uint32_t room(const struct ntfs_fs *s, const struct fs_ro_pages *t, const struct fs_ro_pages *temp)
{
    uint32_t held = s->raw.count + s->pool.count + s->order.count + (temp ? temp->count : 0u);
    return held >= s->budget ? t->count : t->count + (s->budget - held);
}
/* Library page source: 4 KiB pages from the NORMAL zone, 16 KiB buffers as
 * short contiguous runs (NORMAL first). */
static void *pages_alloc(void *ctx, size_t bytes)
{ (void)ctx; return bytes == 4096 ? fs_normal_page_alloc() : fs_contig_alloc(bytes); }
static void pages_release(void *ctx, void *p, size_t bytes)
{ (void)ctx; if (bytes == 4096) fs_page_free(p); else fs_contig_free(p, bytes); }
/* fx-ntfswrite round 3: long run lists take pages beyond their first 1,036
 * runs within the same budget as directory snapshots (fs_ro.h). */
static uint32_t pages_budget(void *ctx) { (void)ctx; return fs_ro_page_budget(); }
static const struct ntfs_ro_pages library_pages = { pages_alloc, pages_release, 0, pages_budget };

static uint32_t workspace_offset(void) { return (uint32_t)((sizeof(struct ntfs_fs) + 63u) & ~63u); }

/* Library block callback: whole sectors of the volume (its BPB bytes per
 * sector, s->units 512-byte units each), volume relative. The first device
 * error is remembered so it is reported as the device's error, never
 * mistaken for damaged NTFS metadata. */
static int lib_read(void *opaque, uint64_t lba, uint32_t count, void *buf)
{
    struct ntfs_fs *s = opaque; struct fs_ro_volume *v = s->volume; uint8_t *p = buf;
    lba *= s->units; count *= s->units;
    for (uint32_t i = 0; i < count; i++) {
        int e = cache_read(v->cache, v->dev, v->start + lba + i, p + ((size_t)i << 9));
        if (e) { if (!s->io_error) s->io_error = e; return -1; }
    }
    return 0;
}
static int result(struct ntfs_fs *s, int e)
{
    if (s->io_error) { e = s->io_error; s->io_error = 0; }
    return e;
}

static int probe(struct block_cache *cache, struct blkdev *dev, uint64_t start)
{
    if (dev->sector_size != 512 || start >= dev->capacity) return -FS_EINVAL;
    uint8_t boot[512]; int e = cache_read(cache, dev, start, boot);
    if (e) return e;
    return !memcmp(boot + 3, "NTFS    ", 8) && boot[510] == 0x55 && boot[511] == 0xaa ? 0 : -FS_EINVAL;
}
/* Library write callback: whole sectors into the shared cache (write-back).
 * The flush callback is the library's ordering point: every earlier write
 * of this volume reaches stable media (cache_barrier drains and flushes). */
static int lib_write(void *opaque, uint64_t lba, uint32_t count, const void *buf)
{
    struct ntfs_fs *s = opaque; struct fs_ro_volume *v = s->volume; const uint8_t *p = buf;
    lba *= s->units; count *= s->units;
    for (uint32_t i = 0; i < count; i++) {
        int e = cache_write(v->cache, v->dev, v->start + lba + i, p + ((size_t)i << 9));
        if (e) { if (!s->io_error) s->io_error = e; return -1; }
    }
    return 0;
}
static int lib_flush(void *opaque)
{
    struct ntfs_fs *s = opaque; struct fs_ro_volume *v = s->volume;
    int e = cache_barrier(v->cache, v->dev);
    if (e) { if (!s->io_error) s->io_error = e; return -1; }
    return 0;
}
/* fx-ntfslog: the $LogFile replay of Linux v6.12 ntfs3 (ntfs_fslog.c,
 * docs/validation/fx-ntfslog.md). Weak: host builds of this adapter that do
 * not link the replay keep the previous refusal; the kernel links it
 * (build_kernel.py check_weak_resolved). True when the log was replayed and
 * the read-write mount is worth trying again; otherwise the mount goes on
 * as before (read-only fallback with the library's reason). Memory comes
 * from the library's page source within the same budget. */
extern int ntfs_fslog_replay(const struct ntfs_fslog_volume *, struct ntfs_fslog_report *) __attribute__((weak));
static bool replay_log(struct ntfs_fs *s, uint32_t bps)
{
    if (!ntfs_fslog_replay || s->io_error) return false;
    struct ntfs_fslog_volume vol = { lib_read, lib_write, lib_flush, s, bps, s->volume->sectors / s->units, 0,
                                     (uint32_t)fs_filetime_now(), &library_pages };
    struct ntfs_fslog_report r;
    int e = ntfs_fslog_replay(&vol, &r);
    static const char *const outcome[] = { "clean", "replayed", "needs_replay", "hibernated", "failed" };
    ntfs_log("[ntfs] log replay: outcome=%s error=%d redo=%u undo=%u undone=%u staged=%u sectors=%u dirty=%u peak_kib=%u",
             outcome[r.outcome <= NTFS_FSLOG_FAILED ? r.outcome : NTFS_FSLOG_FAILED], e, (unsigned)r.redo_actions,
             (unsigned)r.undo_actions, (unsigned)r.transactions_undone, (unsigned)r.undo_staged,
             (unsigned)r.sectors_written, (unsigned)r.volume_dirty, (unsigned)(r.peak_bytes >> 10));
    if (r.message[0]) ntfs_log("[ntfs] log replay: %s", r.message);
    return !e && r.outcome == NTFS_FSLOG_REPLAYED;
}
static void release_state(struct ntfs_fs *s)
{
    snap_release(s);
    fs_contig_free(s, s->bytes);
}
static void unmount_ntfs(struct fs_ro_volume *v)
{
    struct ntfs_fs *s = v->state;
    if (!s) return;
    if (s->lib && v->writable) {
        /* Clears the dirty flag after everything else is durable. A failure
         * leaves it set: Windows runs chkdsk. */
        s->io_error = 0;
        int e = result(s, ntfs_rw_unmount(s->lib));
        if (e) ntfs_log("[ntfs] unmount: dirty flag left set (error %d)", e);
        v->writable = false;
    } else if (s->lib) ntfs_ro_unmount(s->lib);
    release_state(s); v->state = 0;
}
/* Refusal reasons are the library's: dirty, recovery-required, hibernated,
 * unsupported geometry/limits, otherwise malformed. Nothing is repaired.
 * A read-write mount is attempted first when the device has a qualified
 * flush; a dirty volume then stays read-only (chkdsk pending), as do Setup
 * media and devices without durable writes. */
/* fx-ntfsbeta: what GetVolumeInformation and the shell show of a mounted
 * volume. The label is $Volume's $VOLUME_NAME (Windows 2000/XP show it in
 * Explorer and VOL); a malformed one reads as none, a device error fails the
 * mount (fs_ro_mount then unmounts). The flags: case-preserved Unicode names, FILE_FILE_COMPRESSION
 * (0x10: compressed files are read, and written on a writable volume; as
 * libntfs-3g, only with clusters up to 4 KiB, MAX_COMPRESSION_CLUSTER_SIZE)
 * and FILE_READ_ONLY_VOLUME (0x80000, Windows XP's flag for a volume mounted
 * read-only, as iso9660.c reports it). Windows XP also reports ACLs,
 * quotas, sparse files, reparse points, object ids, encryption and named
 * streams (0x700FF); CiukiOS keeps those structures as they are but offers
 * no API for them, so it does not claim them. */
static int volume_details(struct fs_ro_volume *v, struct ntfs_fs *s)
{
    s->io_error = 0;
    int e = ntfs_ro_label(s->lib, v->volume_label, sizeof(v->volume_label));
    if (s->io_error) return result(s, e); /* fs_ro_mount unmounts */
    if (e) v->volume_label[0] = 0;
    v->filesystem_flags = 2u | 4u | (s->cluster_bytes && s->cluster_bytes <= 4096u ? 0x10u : 0u) |
                          (v->writable ? 0u : 0x80000u);
    return 0;
}
static int mount_ntfs(struct fs_ro_volume *v)
{
    v->filesystem_flags = 2u | 4u; /* case-preserved Unicode names */
    v->diagnostic = "ntfs_malformed"; v->writable = false; v->ro_reason = 0;
    if (v->dev->sector_size != 512) { v->diagnostic = "ntfs_sector_size"; return -FS_EINVAL; }
    /* fx-usbstick round 2 (I1): the library works in the volume's own
     * sectors (BPB bytes per sector, 512 to 4096: ntfs_ro mount_impl), each
     * s->units 512-byte units of the block cache. As Linux v6.12
     * fs/ntfs3/super.c ntfs_init_from_boot, a boot sector size different
     * from the device's logical block is accepted (a warning there) and a
     * cluster smaller than the device's logical block is refused. */
    uint8_t bpb[512];
    int e = cache_read(v->cache, v->dev, v->start, bpb);
    if (e) return e;
    uint32_t bps = fs_rd16(bpb + 11);
    if ((bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) || v->sectors < bps / 512u) {
        v->diagnostic = "ntfs_sector_size"; return -FS_EINVAL;
    }
    if (bpb[13] && bpb[13] < 128 && bps * bpb[13] < blkdev_logical_block_size(v->dev)) {
        ntfs_log("[ntfs] mount: cluster %u bytes below the device's logical block %u", (unsigned)(bps * bpb[13]),
                 (unsigned)blkdev_logical_block_size(v->dev));
        v->diagnostic = "ntfs_cluster_below_device_block"; return -FS_EINVAL;
    }
    size_t ws = ntfs_ro_core_size(), total = workspace_offset() + ws;
    struct ntfs_fs *s = fs_contig_alloc(total);
    if (!s) { v->diagnostic = "ntfs_workspace"; return -FS_ENOMEM; }
    s->bytes = total; s->volume = v; v->state = s; s->units = bps / 512u;
    /* BPB sectors per cluster: 1-128, or 2^(256-n) above 0x80 (Linux ntfs_init_from_boot). */
    s->cluster_bytes = bpb[13] <= 0x80 ? bps * bpb[13] : (256u - bpb[13] < 25u ? bps << (256u - bpb[13]) : 0);
    enum ntfs_ro_reason reason = NTFS_RO_INVALID;
    void *workspace = (uint8_t *)s + workspace_offset();
    bool durable = blkdev_durable(v->dev);
    if (durable) {
        e = ntfs_rw_mount_paged(workspace, ws, &library_pages, lib_read, lib_write, lib_flush, s, bps, v->sectors / s->units,
                                fs_filetime_now(), &s->lib, &reason);
        /* fx-ntfslog: an unclean $LogFile is replayed, then mounted again. */
        if (e && reason == NTFS_RO_RECOVERY_REQUIRED && replay_log(s, bps))
            e = ntfs_rw_mount_paged(workspace, ws, &library_pages, lib_read, lib_write, lib_flush, s, bps,
                                    v->sectors / s->units, fs_filetime_now(), &s->lib, &reason);
        if (!e) {
            v->writable = true;
            uint8_t boot[512];
            e=cache_read(v->cache,v->dev,v->start,boot); if (e) return e;
            v->volume_identity=fs_rd32(boot+72)|(uint64_t)fs_rd32(boot+76)<<32;
            if ((e = volume_details(v, s))) return e;
            ntfs_log("[ntfs] mount: read-write core_bytes=%u", (unsigned)total);
            v->diagnostic = "ntfs"; return 0;
        }
        e = result(s, e); s->lib = 0;
        if (reason == NTFS_RO_DIRTY) v->ro_reason = "ntfs_dirty";
        else if (reason == NTFS_RO_UNSUPPORTED) v->ro_reason = "ntfs_unsupported_for_write";
        else if (reason != NTFS_RO_OK && reason != NTFS_RO_INVALID) {
            /* fx-ntfsbeta round 2: a journal to replay or a hibernated
             * Windows mounts read-only below (libntfs-3g's fallback). */
            v->ro_reason = reason == NTFS_RO_HIBERNATED ? "ntfs_hibernated" : "ntfs_recovery_required";
        } else if (e == -FS_EIO || e == -FS_EQUARANTINED) {
            /* A device error, not a format refusal: report it as such. */
            release_state(s); v->state = 0; return e;
        } else v->ro_reason = "ntfs_rw_refused";
    } else v->ro_reason = v->dev->write ? "ntfs_device_flush_unqualified" : "ntfs_device_read_only";
    e = ntfs_ro_mount_paged(workspace, ws, &library_pages, lib_read, s, bps, v->sectors / s->units, &s->lib, &reason);
    if (!e) {
        uint8_t boot[512];
        e=cache_read(v->cache,v->dev,v->start,boot); if (e) return e;
        v->volume_identity=fs_rd32(boot+72)|(uint64_t)fs_rd32(boot+76)<<32;
        if ((e = volume_details(v, s))) return e;
        /* fx-ntfsbeta review L1: the Windows state of the volume names the reason
         * even when the device itself could not be written. */
        if (reason == NTFS_RO_HIBERNATED) v->ro_reason = "ntfs_hibernated";
        else if (reason == NTFS_RO_RECOVERY_REQUIRED) v->ro_reason = "ntfs_recovery_required";
        else if (reason == NTFS_RO_DIRTY && !durable) v->ro_reason = "ntfs_dirty";
        if (reason==NTFS_RO_DIRTY) ntfs_log("[ntfs] dirty flag: accepted read-only after clean journal and hibernation checks");
        else if (reason==NTFS_RO_RECOVERY_REQUIRED)
            ntfs_log("[ntfs] journal needs replay or chkdsk: accepted read-only, not replayed");
        else if (reason==NTFS_RO_HIBERNATED) ntfs_log("[ntfs] Windows hibernated or cached the volume: accepted read-only");
        ntfs_log("[ntfs] mount: read-only reason=%s", v->ro_reason ? v->ro_reason : "unknown");
        v->diagnostic = "ntfs"; return 0;
    }
    e = result(s, e);
    /* The read-only mount reports DIRTY only on success (fx-ntfsbeta round
     * 2). RECOVERY_REQUIRED and HIBERNATED on a refusal (fx-ntfslogmerge)
     * mean the metadata Windows left behind failed a check before any
     * replay: chkdsk or Windows, as fx-ntfslog's round 1 refusal. Otherwise a
     * refusal is malformed, unsupported or a device error. */
    if (reason == NTFS_RO_UNSUPPORTED) { v->diagnostic = "ntfs_unsupported"; return -FS_EOPNOTSUPP; }
    if (reason == NTFS_RO_RECOVERY_REQUIRED) { v->diagnostic = "ntfs_recovery_required"; return -FS_EUCLEAN; }
    if (reason == NTFS_RO_HIBERNATED) { v->diagnostic = "ntfs_hibernated"; return -FS_EUCLEAN; }
    return e ? e : -FS_EIO;
}
static uint32_t generation(struct fs_ro_volume *v)
{
    if (v->dev->media_check && v->dev->media_check(v->dev)) return UINT32_MAX;
    return v->dev->media_generation;
}

static bool writable(const struct fs_ro_volume *v) { return v->writable; }
/* A read-only mount shows every node read-only; a writable one the node's
 * own $STANDARD_INFORMATION bits (read-only, hidden, system, archive).
 * fx-ntfswrite round 4: compressed, sparse and encrypted as FS_RO_EXT_*
 * (Win32 FILE_ATTRIBUTE_COMPRESSED, _SPARSE_FILE, _ENCRYPTED); fx-ntfsbeta:
 * a reparse point (0x400, _REPARSE_POINT) from its listed flags. */
static void fill_mode(struct fs_ro_node *out, uint64_t id, uint64_t parent, uint64_t size, bool directory, uint32_t flags, bool rw)
{
    memset(out, 0, sizeof(*out));
    out->id = id; out->parent = parent; out->size = directory ? 0 : size;
    out->attr = (uint8_t)((rw ? (flags & 0x27) : FS_RO_READONLY | (flags & 0x26)) | (directory ? FS_RO_DIRECTORY : 0));
    out->ext = (uint8_t)((flags & 0x800u ? FS_RO_EXT_COMPRESSED : 0) | (flags & 0x200u ? FS_RO_EXT_SPARSE : 0) |
                         (flags & 0x4000u ? FS_RO_EXT_ENCRYPTED : 0) | (flags & 0x400u ? FS_RO_EXT_REPARSE : 0));
}
static void fill(struct fs_ro_node *out, uint64_t id, uint64_t parent, uint64_t size, bool directory, uint32_t flags)
{ fill_mode(out, id, parent, size, directory, flags, false); }
static int root_node(struct fs_ro_volume *v, struct fs_ro_node *out)
{
    struct ntfs_fs *s = v->state; struct ntfs_ro_node n;
    if (!s) return -FS_EIO;
    s->io_error = 0;
    int e = result(s, ntfs_ro_root(s->lib, &n)); if (e) return e;
    fill(out, n.reference, n.reference, 0, true, 0); memcpy(out->name, "/", 2);
    out->create_time=n.create_time; out->access_time=n.access_time; out->write_time=n.write_time;
    return 0;
}
/* Validates an id (sequence number included) and reports its authoritative
 * size; unsupported or damaged content returns its error here.
 * fx-ntfsreparse (review L9): content the library does not open (an EFS
 * file, a reparse point) still fills out from its record (ntfs_ro_entry)
 * with status EOPNOTSUPP, returned as the error: fs_ro_refresh_entry. */
static int metadata(struct fs_ro_volume *v, uint64_t id, struct fs_ro_node *out)
{
    struct ntfs_fs *s = v->state; struct ntfs_ro_node n;
    if (!s) return -FS_EIO;
    s->io_error = 0;
    int e = result(s, ntfs_ro_open(s->lib, id, &n));
    if (e == -FS_EOPNOTSUPP && !s->io_error) {
        int x = result(s, ntfs_ro_entry(s->lib, id, &n)); if (x) return x;
        fill_mode(out, id, 0, n.size, n.directory, n.attributes, writable(v));
        out->create_time=n.create_time; out->access_time=n.access_time; out->write_time=n.write_time;
        out->status = e; return e;
    }
    if (e) return e;
    fill_mode(out, id, 0, n.size, n.directory, n.attributes, writable(v));
    out->create_time=n.create_time; out->access_time=n.access_time; out->write_time=n.write_time;
    /* fx-ntfswrite round 3: the size on disk, and whether compression works. */
    out->ext |= (uint8_t)((n.directory ? 0 : FS_RO_EXT_ALLOCATED) |
                          (writable(v) && s->cluster_bytes && s->cluster_bytes <= 4096u && !(n.attributes & 0x4000u) ? FS_RO_EXT_COMPRESSIBLE : 0));
    out->allocated = n.allocated;
    return 0;
}

static int emit_raw(void *opaque, const struct ntfs_ro_entry *e)
{
    struct ntfs_fs *s = opaque; int err;
    if (!(s->raw_used & 15u)) fs_service(); /* any number of index entries */
    size_t length = strlen(e->name) + 1;
    if (length > 4096) return -FS_EIO; /* cannot happen: 255 UTF-16 units */
    /* A name never straddles two pool pages. */
    if ((s->pool_used & 4095u) + length > 4096) s->pool_used = (s->pool_used + 4095u) & ~4095u;
    if ((s->pool_used >> 12) >= s->pool.count && (err = fs_ro_pages_add(&s->pool, room(s, &s->pool, 0)))) return err;
    if (s->raw_used / RAW_PER_PAGE >= s->raw.count && (err = fs_ro_pages_add(&s->raw, room(s, &s->raw, 0)))) return err;
    struct raw *r = RAW(s, s->raw_used++);
    memset(r, 0, sizeof(*r));
    r->ref = e->reference; r->size = e->size; r->alias = NO_NAME;
    r->attrs = e->file_attributes; r->ns = (uint8_t)e->name_space; r->directory = e->directory != 0; r->keep = 1;
    memcpy(NAME(s, s->pool_used), e->name, length);
    r->name = s->pool_used; s->pool_used += (uint32_t)length;
    return 0;
}
/* Each DOS-namespace index entry is an alias of exactly one long name of the
 * same MFT reference. An orphan is damage; two candidates cannot be told
 * apart from the index alone (hard links in one directory) and fail closed.
 * fx-usbstick round 2: the long names are counted per reference in a
 * temporary open-addressing table (load <= 1/2, pages of the snapshot's
 * budget, released before returning): O(n) instead of the pairwise scan,
 * with its pairs and its first error in index order. */
struct pair { uint64_t ref; uint32_t partner, count; };
#define PAIR_PER_PAGE (4096u / (uint32_t)sizeof(struct pair))
static struct pair *pair_slot(struct fs_ro_pages *t, uint32_t mask, uint64_t ref)
{
    uint32_t h = ((uint32_t)ref ^ (uint32_t)(ref >> 32)) * 0x9e3779b1u; h ^= h >> 15;
    for (uint32_t i = h & mask;; i = (i + 1u) & mask) {
        struct pair *p = (struct pair *)t->page[i / PAIR_PER_PAGE] + i % PAIR_PER_PAGE;
        if (!p->count || p->ref == ref) return p;
    }
}
static int pair_aliases(struct ntfs_fs *s)
{
    uint32_t dos = 0, names = 0;
    for (uint32_t i = 0; i < s->raw_used; i++) {
        uint8_t ns = RAW(s, i)->ns;
        dos += ns == NS_DOS; names += ns == NS_WIN32 || ns == NS_POSIX;
    }
    if (!dos) return 0;
    uint32_t slots = 16u; while (slots < 2u * names) slots *= 2u;
    struct fs_ro_pages table = { 0 }; int e = 0;
    while (!e && table.count * PAIR_PER_PAGE < slots) e = fs_ro_pages_add(&table, room(s, &table, &table));
    for (uint32_t j = 0; !e && j < s->raw_used; j++) {
        if (!(j & 255u)) fs_service();
        struct raw *r = RAW(s, j);
        if (r->ns != NS_WIN32 && r->ns != NS_POSIX) continue;
        struct pair *p = pair_slot(&table, slots - 1u, r->ref);
        p->ref = r->ref; p->partner = j; p->count++;
    }
    for (uint32_t i = 0; !e && i < s->raw_used; i++) {
        if (!(i & 255u)) fs_service();
        struct raw *r = RAW(s, i);
        if (r->ns != NS_DOS) continue;
        struct pair *p = pair_slot(&table, slots - 1u, r->ref);
        if (!p->count) e = -FS_EIO;
        else if (p->count > 1) e = -FS_EOPNOTSUPP;
        else { RAW(s, p->partner)->alias = r->name; r->keep = 0; }
    }
    fs_ro_pages_free(&table);
    return e;
}
static bool counted(struct ntfs_fs *s, uint64_t directory)
{
    for (uint32_t i = 0; i < s->counted_used; i++) if (s->counted[i] == directory) return true;
    if (s->counted_used < OMITTED_DIRS) s->counted[s->counted_used++] = directory;
    return false;
}
/* Names the VFS cannot hold (outside the BMP, characters it forbids, trailing
 * dot or space) are never shown wrongly: a valid DOS alias becomes the name,
 * otherwise the entry is omitted and counted in names_omitted, once per
 * directory for the life of the mount. DOS aliases the view would refuse are
 * dropped (the VFS then generates its own). */
static int select_entries(struct ntfs_fs *s, uint64_t directory)
{
    uint32_t omitted = 0; uint16_t units[256]; unsigned length;
    s->order_used = 0;
    for (uint32_t i = 0; i < s->raw_used; i++) {
        if (!(i & 15u)) fs_service();
        struct raw *r = RAW(s, i);
        if (!r->keep || (r->ref & UINT64_C(0x0000ffffffffffff)) < METAFILES) continue;
        const char *name = NAME(s, r->name);
        if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]))) continue;
        char alias[40]; bool have_alias = false;
        if (r->alias != NO_NAME) have_alias = fs_ro_short_name(NAME(s, r->alias), alias);
        if (path_validate_name(name, units, &length)) {
            if (!have_alias) { omitted++; continue; }
            memcpy(NAME(s, r->alias), alias, strlen(alias) + 1); /* canonical, same length */
            r->name = r->alias; r->alias = NO_NAME;
        } else if (have_alias) memcpy(NAME(s, r->alias), alias, strlen(alias) + 1);
        else r->alias = NO_NAME;
        if (s->order_used >> 10 >= s->order.count) {
            int e = fs_ro_pages_add(&s->order, room(s, &s->order, 0)); if (e) return e;
        }
        *ORDER(s, s->order_used++) = i;
    }
    if (omitted && !counted(s, directory)) s->volume->names_omitted += omitted;
    return 0;
}
/* Authoritative sizes come from the node (the index copy may be stale). An
 * unsupported or damaged node stays listed with a status that its lookup
 * returns; a failing device aborts the whole snapshot. */
static int resolve_nodes(struct ntfs_fs *s)
{
    for (uint32_t k = 0; k < s->order_used; k++) {
        fs_service(); /* one MFT record per entry, any number of entries */
        struct raw *r = RAW(s, *ORDER(s, k)); struct ntfs_ro_node n;
        s->io_error = 0;
        int e = ntfs_ro_open(s->lib, r->ref, &n);
        if (s->io_error) return result(s, e);
        if (!e) {
            r->size=n.size; r->directory=n.directory!=0; r->status=0;
            r->attrs=n.attributes; /* $STANDARD_INFORMATION; index copies may lag */
            r->create_time=n.create_time; r->access_time=n.access_time; r->write_time=n.write_time;
        }
        else { r->size = 0; r->status = e; }
        /* fx-ntfsreparse (review L9): an EFS file or a reparse point is
         * listed with its own times, flags and size (Windows' FindFirstFile
         * reports them; the content stays unopened). */
        if (e == -NTFS_RO_EOPNOTSUPP && !ntfs_ro_entry(s->lib, r->ref, &n)) {
            r->size=n.size; r->directory=n.directory!=0; r->attrs=n.attributes;
            r->create_time=n.create_time; r->access_time=n.access_time; r->write_time=n.write_time;
        }
        if (s->io_error) return result(s, -NTFS_RO_EIO);
    }
    return 0;
}
static int snapshot(struct fs_ro_volume *v, uint64_t directory)
{
    struct ntfs_fs *s = v->state; struct ntfs_ro_node dir = { .reference = directory, .directory = 1 };
    if (!s) return -FS_EIO;
    snap_release(s); s->io_error = 0; s->budget = fs_ro_page_budget();
    int e = result(s, ntfs_ro_list(s->lib, &dir, emit_raw, s));
    if (!e) e = pair_aliases(s);
    if (!e) e = select_entries(s, directory);
    if (!e) e = resolve_nodes(s);
    if (e) { snap_release(s); return e; }
    s->directory = directory; s->valid = true;
    return 0;
}
/* The cursor is an index into the snapshot of the directory, rebuilt whenever
 * enumeration starts (cursor zero) or the cached directory differs. */
static int readdir_ntfs(struct fs_ro_volume *v, uint64_t directory, struct fs_ro_cursor *c, struct fs_ro_node *out)
{
    struct ntfs_fs *s = v->state; if (!s) return -FS_EIO;
    uint64_t index = c->opaque[0];
    if (!index || !s->valid || s->directory != directory) {
        int e = snapshot(v, directory); if (e) return e;
    }
    if (index >= s->order_used) { c->opaque[0] = s->order_used; snap_release(s); return -FS_ENOENT; } /* listed: pages back */
    struct raw *r = RAW(s, *ORDER(s, (uint32_t)index));
    fill_mode(out, r->ref, directory, r->size, r->directory, r->attrs, writable(v));
    out->create_time=r->create_time; out->access_time=r->access_time; out->write_time=r->write_time;
    size_t length = strlen(NAME(s, r->name)) + 1;
    if (length > sizeof(out->name)) return -FS_ENAMETOOLONG;
    memcpy(out->name, NAME(s, r->name), length);
    if (r->alias != NO_NAME) memcpy(out->alias, NAME(s, r->alias), strlen(NAME(s, r->alias)) + 1);
    out->status = r->status;
    c->opaque[0] = index + 1;
    return 0;
}
/* Volume-folding lookup ($UpCase) used by the VFS when its own folding finds
 * no entry (FS_RO_DRIVER_COLLATION). Long names and DOS aliases both match.
 * fx-ntfsbeta: a name whose node the library does not open (EOPNOTSUPP: EFS
 * content, a reparse point) still answers its id, for fs_ro_lookup_entry. */
static int lookup_ntfs(struct fs_ro_volume *v, uint64_t directory, const char *name, struct fs_ro_node *out)
{
    struct ntfs_fs *s = v->state; struct ntfs_ro_node dir = { .reference = directory, .directory = 1 }, n = { 0 };
    if (!s) return -FS_EIO;
    s->io_error = 0;
    int e = result(s, ntfs_ro_lookup(s->lib, &dir, name, &n));
    if (e == -FS_EOPNOTSUPP && n.reference) { memset(out, 0, sizeof(*out)); out->id = n.reference; out->status = e; }
    if (e) return e;
    fill_mode(out, n.reference, directory, n.size, n.directory, n.attributes, writable(v));
    return 0;
}
static int read_file(struct fs_ro_volume *v, uint64_t id, uint64_t position, void *buf, size_t bytes, size_t *done)
{
    struct ntfs_fs *s = v->state; struct ntfs_ro_node node = { .reference = id }; uint8_t *out = buf;
    *done = 0; if (!s) return -FS_EIO;
    while (bytes) {
        size_t chunk = bytes > READ_CHUNK ? READ_CHUNK : bytes, got = 0;
        s->io_error = 0;
        int e = result(s, ntfs_ro_pread(s->lib, &node, position, out, chunk, &got));
        if (e) { *done = 0; return e; }
        *done += got; out += got; position += got; bytes -= got;
        if (got < chunk) break; /* end of file */
    }
    return 0;
}
static int ntfs_space(struct fs_ro_volume *v, struct fs_ro_space *out)
{
    struct ntfs_fs *s=v->state;
    return result(s,ntfs_ro_space(s->lib,&out->cluster_bytes,&out->total_clusters,&out->free_clusters));
}
/* ---- fx-bc-ntfsw: mutations (namespace lock held by the VFS) ---------- */
static struct ntfs_fs *rw_state(struct fs_ro_volume *v)
{
    struct ntfs_fs *s = v->state;
    if (!s || !s->lib || !v->writable) return 0;
    s->io_error = 0; snap_release(s); /* the directory snapshot is stale */
    ntfs_rw_clock(s->lib, fs_filetime_now());
    return s;
}
static int node_of(struct ntfs_fs *s, uint64_t id, struct ntfs_ro_node *n)
{ return result(s, ntfs_ro_open(s->lib, id, n)); }
static int create_ntfs(struct fs_ro_volume *v, uint64_t dir, const char *name, uint8_t attr, bool directory, struct fs_ro_node *out)
{
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    struct ntfs_ro_node d, n; int e = node_of(s, dir, &d); if (e) return e;
    e = result(s, ntfs_rw_create(s->lib, &d, name, attr & NTFS_RW_ATTR_MASK, directory, &n)); if (e) return e;
    fill_mode(out, n.reference, dir, 0, directory, n.attributes, true);
    out->create_time = n.create_time; out->access_time = n.access_time; out->write_time = n.write_time;
    size_t length = strlen(name) + 1;
    if (length <= sizeof(out->name)) memcpy(out->name, name, length);
    return 0;
}
static int write_ntfs(struct fs_ro_volume *v, uint64_t id, uint64_t offset, const void *buf, size_t bytes, size_t *done)
{
    struct ntfs_fs *s = rw_state(v); *done = 0; if (!s) return -FS_EROFS;
    struct ntfs_ro_node n = { .reference = id }; const uint8_t *p = buf;
    while (bytes) {
        size_t chunk = bytes > READ_CHUNK ? READ_CHUNK : bytes, wrote = 0;
        int e = result(s, ntfs_rw_pwrite(s->lib, &n, offset, p, chunk, &wrote));
        if (e) return e;
        *done += wrote; p += wrote; offset += wrote; bytes -= wrote;
    }
    return 0;
}
static int resize_ntfs(struct fs_ro_volume *v, uint64_t id, uint64_t size)
{
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    struct ntfs_ro_node n = { .reference = id };
    return result(s, ntfs_rw_truncate(s->lib, &n, size));
}
static int remove_ntfs(struct fs_ro_volume *v, uint64_t dir, const char *name)
{
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    struct ntfs_ro_node d; int e = node_of(s, dir, &d); if (e) return e;
    return result(s, ntfs_rw_remove(s->lib, &d, name));
}
static int rename_ntfs(struct fs_ro_volume *v, uint64_t from_dir, const char *from, uint64_t to_dir, const char *to)
{
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    struct ntfs_ro_node a, b; int e = node_of(s, from_dir, &a); if (!e) e = node_of(s, to_dir, &b); if (e) return e;
    return result(s, ntfs_rw_rename(s->lib, &a, from, &b, to));
}
static int attr_ntfs(struct fs_ro_volume *v, uint64_t id, uint8_t attr)
{
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    struct ntfs_ro_node n = { .reference = id };
    return result(s, ntfs_rw_set_attributes(s->lib, &n, attr & NTFS_RW_ATTR_MASK));
}
static int times_ntfs(struct fs_ro_volume *v, uint64_t id, uint64_t create, uint64_t access, uint64_t write)
{
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    struct ntfs_ro_node n = { .reference = id };
    return result(s, ntfs_rw_set_times(s->lib, &n, create, access, write));
}
static int sync_ntfs(struct fs_ro_volume *v)
{
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    /* fx-usbstick round 2: removable media (a nonzero media generation;
     * blkdev.h: zero for fixed disks) are left clean by every sync, so the
     * storage writer's quick-removal sync makes a pulled stick need no
     * chkdsk (Linux ntfs_sync_fs). Fixed disks keep the per-file sync: the
     * flag stays set until unmount, without two more ordered MFT writes and
     * flushes per FlushFileBuffers/fsync cycle. */
    if (v->dev->media_generation) return result(s, ntfs_rw_sync_volume(s->lib));
    return result(s, ntfs_rw_sync(s->lib));
}
static int free_ntfs(struct fs_ro_volume *v, uint64_t *bytes, uint32_t *cluster)
{
    struct ntfs_fs *s = v->state; if (!s || !s->lib || !v->writable) return -FS_EROFS;
    s->io_error = 0;
    return result(s, ntfs_rw_free_space(s->lib, bytes, cluster));
}
static int compression_ntfs(struct fs_ro_volume *v, uint64_t id, bool compressed, bool force, struct fs_ro_cstep *step)
{
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    struct ntfs_ro_node n = { .reference = id };
    /* fx-ntfswrite round 4: one bounded step, or the whole object. */
    struct ntfs_rw_cstep st = { .position = step ? step->position : 0, .units = step ? step->units : 0 };
    int e = result(s, ntfs_rw_set_compression_step(s->lib, &n, compressed, force, &st));
    if (step) { step->position = st.position; step->total = st.total; step->done = st.done != 0; }
    return e;
}
/* fx-ntfsbeta round 2: SetVolumeLabel / LABEL. The label (UTF-8, RFC 3629)
 * is stored as UTF-16 with its case: at most 32 UTF-16 units, a character
 * above U+FFFF counting two (Microsoft's LABEL reference: "An NTFS volume
 * label can be up to 32 characters in length, including spaces";
 * SetVolumeLabelW: "The maximum volume label length is 32 characters";
 * the VPB's MAXIMUM_VOLUME_LABEL_LENGTH, 32 WCHARs). Microsoft lists no
 * forbidden character for NTFS, and libntfs-3g (ntfs_volume_rename) and
 * Linux ntfs3 (ntfs_set_label) accept any; control characters (below 20h,
 * 7Fh) are refused here, as CiukiOS shows them as '?' when reading. ""
 * leaves no label. volume_label is read back from the volume afterwards. */
static int label_ntfs(struct fs_ro_volume *v, const char *label)
{
    uint16_t units[NTFS_RO_LABEL_UNITS]; uint32_t n = 0;
    for (const uint8_t *p = (const uint8_t *)label; *p;) {
        uint32_t c = *p, len = 1;
        if (c >= 0x80) {
            len = c >= 0xf0 && c <= 0xf4 ? 4 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xc2 && c < 0xe0 ? 2 : 0;
            if (!len) return -FS_EINVAL;
            c &= 0x7fu >> len;
            for (uint32_t j = 1; j < len; j++) { if ((p[j] & 0xc0) != 0x80) return -FS_EINVAL; c = c << 6 | (p[j] & 0x3fu); }
            if ((len == 3 && c < 0x800) || (len == 4 && (c < 0x10000 || c > 0x10ffff)) || (c >= 0xd800 && c <= 0xdfff))
                return -FS_EINVAL;
        }
        if (c < 0x20 || c == 0x7f) return -FS_EINVAL;
        if (n + (c > 0xffff ? 2u : 1u) > NTFS_RO_LABEL_UNITS) return -FS_EINVAL;
        if (c > 0xffff) { c -= 0x10000; units[n++] = (uint16_t)(0xd800 | c >> 10); units[n++] = (uint16_t)(0xdc00 | (c & 0x3ff)); }
        else units[n++] = (uint16_t)c;
        p += len;
    }
    struct ntfs_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    int e = result(s, ntfs_rw_set_label(s->lib, units, n));
    if (!e) {
        /* Review L11: the label is written; a failed read-back only clears the cached copy. */
        if (result(s, ntfs_ro_label(s->lib, v->volume_label, sizeof(v->volume_label)))) v->volume_label[0] = 0;
    }
    return e;
}
/* fx-ntfsreparse: the $REPARSE_POINT value of a junction or symbolic link
 * (ntfs_ro_reparse), for fs_ro_link. */
static int reparse_ntfs(struct fs_ro_volume *v, uint64_t id, void *buf, size_t cap, size_t *length)
{
    struct ntfs_fs *s = v->state; if (!s) return -FS_EIO;
    s->io_error = 0;
    return result(s, ntfs_ro_reparse(s->lib, id, buf, cap, length));
}
static const struct fs_ro_write_ops ntfs_write_ops = { create_ntfs, write_ntfs, resize_ntfs, remove_ntfs,
    rename_ntfs, attr_ntfs, times_ntfs, sync_ntfs, free_ntfs, compression_ntfs, label_ntfs };
const struct fs_ro_ops ntfs_ops = { "ntfs", probe, mount_ntfs, unmount_ntfs, root_node, lookup_ntfs,
    readdir_ntfs, read_file, metadata, generation, FS_RO_STREAM_SYNTAX | FS_RO_DRIVER_COLLATION, ntfs_space, &ntfs_write_ops,
    reparse_ntfs };
