/* exFAT adapter (fx-usbstick): the Linux v6.12 exFAT driver, unmodified in
 * third_party/linux-exfat/fs/exfat and driven through linux_port.c, behind
 * the fs_ro interface with its write operations.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * All media bytes go through the shared block cache: reads by cache_read /
 * cache_read_ahead (metadata) / cache_read_run (file data), writes by
 * cache_write, ordering points (REQ_PREFLUSH/REQ_FUA of the VolumeDirty
 * update, sync_blockdev) by cache_barrier. A read-write mount needs a volume
 * whose VolumeDirty flag is clear (exFAT specification 3.1.13.2) and a
 * device with a qualified flush (blkdev_durable); otherwise the volume is
 * mounted read-only and ro_reason says why, as ntfs_fs.c does. The driver
 * sets VolumeDirty before its first change and clears it on sync and at
 * unmount (exfat_set_volume_dirty / exfat_clear_volume_dirty in super.c).
 * Sources: https://learn.microsoft.com/en-us/windows/win32/fileio/exfat-specification
 * and https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/exfat?h=v6.12 */
#include <ciuki/fs_ro.h>
#include "exfat_bridge.h"
#ifdef FS_HOST
#include <stdio.h>
#define exfat_log(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
#else
#define exfat_log klog
#endif

#define VOLUME_DIRTY 0x0002u      /* VolumeFlags bit 1 (boot sector offset 106) */
#define METADATA_AHEAD 16u        /* sectors of cache read-ahead per metadata miss */
#define OMITTED_DIRS 32u          /* directories whose omitted names were counted */

/* ---- platform services for linux_port.c ---------------------------------- */
struct exfat_fs;
void *exfat_platform_alloc(exfat_size_t bytes)
{
    if (bytes <= KHEAP_MAX_REQUEST) {
        void *p = fs_alloc(bytes);
        if (p) memset(p, 0, bytes);
        return p;
    }
    return fs_contig_alloc(bytes); /* zeroed */
}
void exfat_platform_free(void *p, exfat_size_t bytes)
{
    if (!p) return;
    if (bytes <= KHEAP_MAX_REQUEST) fs_free(p); else fs_contig_free(p, bytes);
}
void *exfat_platform_page(void) { return fs_normal_page_alloc(); }
void exfat_platform_page_free(void *p) { fs_page_free(p); }
uint64_t exfat_platform_filetime(void) { return fs_filetime_now(); }
void exfat_platform_log(const char *line) { exfat_log("[exfat] %s", line); }
void exfat_platform_service(void) { fs_service(); }
void exfat_platform_panic(const char *line) { exfat_log("[exfat] %s", line); fs_panic(line); __builtin_unreachable(); }

/* fx-usbstick round 2: a directory of any size. One snapshot per mount:
 * exfat_port_list walks the directory once in on-disk order (Linux
 * exfat_iterate); records and their UTF-8 names go to pages taken as
 * needed, bounded by fs_ro_page_budget() (fs_ro.h) instead of an entry
 * count, and given back when the listing reaches its end or fails, when a
 * mutation makes it stale, at the next snapshot and at unmount. The fs_ro
 * view reads it once per build. 48 bytes per entry plus its name. */
struct snap { uint64_t id, size, create_time, access_time, write_time; uint32_t name; uint8_t attr; };
#define SNAP_PER_PAGE (4096u / (uint32_t)sizeof(struct snap))
struct exfat_fs {
    struct fs_ro_volume *volume;
    struct exfat_port *port;
    /* One directory snapshot, rebuilt at cursor zero (as ntfs_fs.c). */
    uint64_t directory;
    bool valid;
    uint32_t count, pool_used, omitted, budget;
    struct fs_ro_pages snap, pool;
    /* Directories whose omitted names are counted in volume->names_omitted. */
    uint32_t counted_used;
    uint64_t counted[OMITTED_DIRS];
};
static struct snap *SNAP(struct exfat_fs *s, uint32_t i) { return (struct snap *)s->snap.page[i / SNAP_PER_PAGE] + i % SNAP_PER_PAGE; }
static char *NAME(struct exfat_fs *s, uint32_t off) { return (char *)s->pool.page[off >> 12] + (off & 4095u); }
static void snap_release(struct exfat_fs *s)
{
    fs_ro_pages_free(&s->snap); fs_ro_pages_free(&s->pool);
    s->valid = false; s->count = s->pool_used = 0;
}

int exfat_platform_read(void *host, uint64_t sector, uint32_t count, void *buf, bool metadata)
{
    struct exfat_fs *s = host; struct fs_ro_volume *v = s->volume; uint8_t *p = buf;
    if (sector >= v->sectors || count > v->sectors - sector) return -FS_EIO;
    uint64_t lba = v->start + sector;
    if (count == 1) {
        uint64_t left = v->sectors - sector;
        if (metadata && left > 1) return cache_read_ahead(v->cache, v->dev, lba, left < METADATA_AHEAD ? (uint32_t)left : METADATA_AHEAD, p);
        return cache_read(v->cache, v->dev, lba, p);
    }
    while (count) {
        uint32_t n = count < BLKDEV_READ_SECTORS ? count : BLKDEV_READ_SECTORS;
        int e = cache_read_run(v->cache, v->dev, lba, n, p);
        if (e) return e;
        lba += n; p += (size_t)n << 9; count -= n;
    }
    return 0;
}
int exfat_platform_write(void *host, uint64_t sector, uint32_t count, const void *buf)
{
    struct exfat_fs *s = host; struct fs_ro_volume *v = s->volume; const uint8_t *p = buf;
    if (sector >= v->sectors || count > v->sectors - sector) return -FS_EIO;
    for (uint32_t i = 0; i < count; i++) {
        int e = cache_write(v->cache, v->dev, v->start + sector + i, p + ((size_t)i << 9));
        if (e) return e;
    }
    return 0;
}
int exfat_platform_flush(void *host)
{
    struct exfat_fs *s = host;
    return cache_barrier(s->volume->cache, s->volume->dev);
}

/* Linux errno -> FS_E*; the numbers that agree pass through, as do the
 * FS_E* errors of the platform services. */
static int map(int e)
{
    if (e >= 0) return e;
    switch (-e) {
    case 1: return -FS_EACCES;                                         /* EPERM */
    case 7: case 14: case 25: case 29: case 34: case 519: return -FS_EINVAL; /* E2BIG EFAULT ENOTTY ESPIPE ERANGE ENOPARAM */
    case 10: case 19: case 61: case 512: return -FS_EIO;               /* ECHILD ENODEV ENODATA ERESTARTSYS */
    case 23: return -FS_EMFILE;                                        /* ENFILE */
    case 31: return -FS_ENOSPC;                                        /* EMLINK */
    case 38: return -FS_EOPNOTSUPP;                                    /* ENOSYS */
    case 75: return -FS_EFBIG;                                         /* EOVERFLOW */
    default: return e;
    }
}

static int probe(struct block_cache *cache, struct blkdev *dev, uint64_t start)
{
    if (dev->sector_size != 512 || start >= dev->capacity) return -FS_EINVAL;
    uint8_t boot[512]; int e = cache_read(cache, dev, start, boot);
    if (e) return e;
    if (memcmp(boot + 3, "EXFAT   ", 8) || boot[510] != 0x55 || boot[511] != 0xaa) return -FS_EINVAL;
    unsigned shift = exfat_port_sector_shift(boot);
    if (shift < 9 || shift > 12) return -FS_EINVAL;
    uint32_t bytes = 12u << shift, sectors = bytes >> 9;
    if (sectors > dev->capacity - start) return -FS_EINVAL;
    uint8_t *region = fs_contig_alloc(bytes);
    if (!region) return -FS_ENOMEM;
    e = cache_read_run(cache, dev, start, sectors, region);
    if (!e) e = exfat_port_check_boot(region, 1u << shift) ? -FS_EINVAL : 0;
    fs_contig_free(region, bytes);
    return e;
}
static void release_state(struct exfat_fs *s)
{
    snap_release(s);
    fs_free(s);
}
static void unmount_exfat(struct fs_ro_volume *v)
{
    struct exfat_fs *s = v->state;
    if (!s) return;
    /* exfat_port_unmount syncs (VolumeDirty cleared after everything else
     * is durable); a failure leaves the flag set: chkdsk/fsck runs. */
    if (s->port) exfat_port_unmount(s->port);
    v->writable = false;
    release_state(s); v->state = 0;
}
static int mount_exfat(struct fs_ro_volume *v)
{
    v->filesystem_flags = 2u | 4u; /* case-preserved Unicode names */
    v->diagnostic = "exfat_malformed"; v->writable = false; v->ro_reason = 0;
    if (v->dev->sector_size != 512) { v->diagnostic = "exfat_sector_size"; return -FS_EINVAL; }
    struct exfat_fs *s = fs_alloc(sizeof(*s));
    if (!s) { v->diagnostic = "exfat_workspace"; return -FS_ENOMEM; }
    memset(s, 0, sizeof(*s)); s->volume = v; v->state = s;
    uint8_t boot[512];
    int e = cache_read(v->cache, v->dev, v->start, boot);
    if (e) { release_state(s); v->state = 0; return e; }
    /* fx-usbstick round 2 (I1): a volume sector smaller than the device's
     * logical block is refused, as Linux v6.12.118 exfat_calibrate_blocksize
     * ("logical sector size too small for device"); named here so it is not
     * reported as the I/O error the driver returns for it. */
    uint32_t lbs = blkdev_logical_block_size(v->dev);
    unsigned shift = exfat_port_sector_shift(boot); /* 9-12 checked by the driver */
    if (shift >= 9 && shift <= 12 && (1u << shift) < lbs) {
        exfat_log("[exfat] mount: sector %u bytes below the device's logical block %u", 1u << shift, (unsigned)lbs);
        v->diagnostic = "exfat_sector_below_device_block"; release_state(s); v->state = 0; return -FS_EINVAL;
    }
    bool rw = false;
    if (fs_rd16(boot + 106) & VOLUME_DIRTY) v->ro_reason = "exfat_dirty";
    else if (!blkdev_durable(v->dev)) v->ro_reason = v->dev->write ? "exfat_device_flush_unqualified" : "exfat_device_read_only";
    else rw = true;
    e = exfat_port_mount(s, v->sectors, lbs, !rw, &s->port);
    if (e) {
        e = map(e); s->port = 0;
        if (e == -FS_ENOMEM) v->diagnostic = "exfat_workspace";
        release_state(s); v->state = 0;
        return e == -FS_EINVAL || e == -FS_EUCLEAN ? -FS_EINVAL : e;
    }
    v->writable = rw;
    v->volume_identity = exfat_port_serial(s->port);
    exfat_port_label(s->port, v->volume_label, sizeof(v->volume_label));
    if (rw) exfat_log("[exfat] mount: read-write serial=%08x", (unsigned)v->volume_identity);
    else exfat_log("[exfat] mount: read-only reason=%s", v->ro_reason);
    v->diagnostic = "exfat";
    return 0;
}
static uint32_t generation(struct fs_ro_volume *v)
{
    if (v->dev->media_check && v->dev->media_check(v->dev)) return UINT32_MAX;
    return v->dev->media_generation;
}
/* A read-only mount shows every node read-only; a writable one the entry's
 * own read-only, hidden, system and archive bits. */
static void to_node(const struct fs_ro_volume *v, uint64_t id, uint64_t parent, uint64_t size, uint8_t attr,
                    uint64_t ct, uint64_t at, uint64_t wt, struct fs_ro_node *out)
{
    bool directory = attr & EXFAT_PORT_DIRECTORY;
    memset(out, 0, sizeof(*out));
    out->id = id; out->parent = parent; out->size = directory ? 0 : size;
    out->attr = (uint8_t)((v->writable ? (attr & 0x27) : FS_RO_READONLY | (attr & 0x26)) | (directory ? FS_RO_DIRECTORY : 0));
    out->create_time = ct; out->access_time = at; out->write_time = wt;
}
static void port_node(const struct fs_ro_volume *v, const struct exfat_port_node *n, uint64_t parent, struct fs_ro_node *out)
{ to_node(v, n->id, parent, n->size, n->attr, n->create_time, n->access_time, n->write_time, out); }
static int root_node(struct fs_ro_volume *v, struct fs_ro_node *out)
{
    struct exfat_fs *s = v->state; struct exfat_port_node n;
    if (!s) return -FS_EIO;
    int e = map(exfat_port_root(s->port, &n));
    if (e) return e;
    port_node(v, &n, n.id, out); memcpy(out->name, "/", 2);
    return 0;
}
static int metadata(struct fs_ro_volume *v, uint64_t id, struct fs_ro_node *out)
{
    struct exfat_fs *s = v->state; struct exfat_port_node n;
    if (!s) return -FS_EIO;
    int e = map(exfat_port_metadata(s->port, id, &n));
    if (!e) port_node(v, &n, 0, out);
    return e;
}
/* Volume folding: exFAT's own up-case table decides (FS_RO_DRIVER_COLLATION). */
static int lookup_exfat(struct fs_ro_volume *v, uint64_t directory, const char *name, struct fs_ro_node *out)
{
    struct exfat_fs *s = v->state; struct exfat_port_node n;
    if (!s) return -FS_EIO;
    int e = map(exfat_port_lookup(s->port, directory, name, &n));
    if (!e) port_node(v, &n, directory, out);
    return e;
}
static bool counted(struct exfat_fs *s, uint64_t directory)
{
    for (uint32_t i = 0; i < s->counted_used; i++) if (s->counted[i] == directory) return true;
    if (s->counted_used < OMITTED_DIRS) s->counted[s->counted_used++] = directory;
    return false;
}
/* Pages left to table t within the snapshot's budget. */
static uint32_t room(const struct exfat_fs *s, const struct fs_ro_pages *t)
{
    uint32_t held = s->snap.count + s->pool.count;
    return held >= s->budget ? t->count : t->count + (s->budget - held);
}
/* Names the VFS cannot hold (outside the BMP, characters it forbids, trailing
 * dot or space) are omitted and counted once per directory per mount. */
static int emit(void *ctx, const char *name, const struct exfat_port_node *n)
{
    struct exfat_fs *s = ctx; uint16_t units[256]; unsigned length; int e;
    if (!name || path_validate_name(name, units, &length)) { s->omitted++; return 0; }
    size_t bytes = strlen(name) + 1;
    if ((s->pool_used & 4095u) + bytes > 4096) s->pool_used = (s->pool_used + 4095u) & ~4095u; /* never straddle pages */
    if ((s->pool_used >> 12) >= s->pool.count && (e = fs_ro_pages_add(&s->pool, room(s, &s->pool)))) return e;
    if (s->count / SNAP_PER_PAGE >= s->snap.count && (e = fs_ro_pages_add(&s->snap, room(s, &s->snap)))) return e;
    struct snap *r = SNAP(s, s->count++);
    r->id = n->id; r->size = n->size; r->attr = n->attr;
    r->create_time = n->create_time; r->access_time = n->access_time; r->write_time = n->write_time;
    memcpy(NAME(s, s->pool_used), name, bytes);
    r->name = s->pool_used; s->pool_used += (uint32_t)bytes;
    return 0;
}
static int snapshot(struct fs_ro_volume *v, uint64_t directory)
{
    struct exfat_fs *s = v->state;
    snap_release(s); s->omitted = 0; s->budget = fs_ro_page_budget();
    int e = map(exfat_port_list(s->port, directory, emit, s));
    if (e) { snap_release(s); return e; }
    if (s->omitted && !counted(s, directory)) v->names_omitted += s->omitted;
    s->directory = directory; s->valid = true;
    return 0;
}
static int readdir_exfat(struct fs_ro_volume *v, uint64_t directory, struct fs_ro_cursor *c, struct fs_ro_node *out)
{
    struct exfat_fs *s = v->state; if (!s) return -FS_EIO;
    uint64_t index = c->opaque[0];
    if (!index || !s->valid || s->directory != directory) {
        int e = snapshot(v, directory); if (e) return e;
    }
    if (index >= s->count) { c->opaque[0] = s->count; snap_release(s); return -FS_ENOENT; } /* listed: pages back */
    struct snap *r = SNAP(s, (uint32_t)index);
    to_node(v, r->id, directory, r->size, r->attr, r->create_time, r->access_time, r->write_time, out);
    size_t bytes = strlen(NAME(s, r->name)) + 1;
    if (bytes > sizeof(out->name)) return -FS_ENAMETOOLONG;
    memcpy(out->name, NAME(s, r->name), bytes);
    c->opaque[0] = index + 1;
    return 0;
}
static int read_file(struct fs_ro_volume *v, uint64_t id, uint64_t position, void *buf, size_t bytes, size_t *done)
{
    struct exfat_fs *s = v->state; *done = 0;
    if (!s) return -FS_EIO;
    exfat_size_t got = 0;
    int e = map(exfat_port_read(s->port, id, position, buf, bytes, &got));
    *done = e ? 0 : got;
    return e;
}
static int space(struct fs_ro_volume *v, struct fs_ro_space *out)
{
    struct exfat_fs *s = v->state; if (!s) return -FS_EIO;
    return map(exfat_port_space(s->port, &out->cluster_bytes, &out->total_clusters, &out->free_clusters));
}
/* ---- mutations (namespace lock held by the VFS) ------------------------ */
static struct exfat_fs *rw_state(struct fs_ro_volume *v)
{
    struct exfat_fs *s = v->state;
    if (!s || !s->port || !v->writable) return 0;
    snap_release(s); /* the directory snapshot is stale */
    return s;
}
/* errors=remount-ro: a volume error found by the driver ends writing. */
static int after(struct fs_ro_volume *v, struct exfat_fs *s, int e)
{
    if (v->writable && exfat_port_read_only(s->port)) {
        v->writable = false; v->ro_reason = "exfat_error";
        exfat_log("[exfat] volume error: remounted read-only");
    }
    return map(e);
}
static int create_exfat(struct fs_ro_volume *v, uint64_t dir, const char *name, uint8_t attr, bool directory, struct fs_ro_node *out)
{
    struct exfat_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    struct exfat_port_node n;
    int e = after(v, s, exfat_port_create(s->port, dir, name, attr, directory, &n));
    if (e) return e;
    port_node(v, &n, dir, out);
    size_t length = strlen(name) + 1;
    if (length <= sizeof(out->name)) memcpy(out->name, name, length);
    return 0;
}
static int write_exfat(struct fs_ro_volume *v, uint64_t id, uint64_t offset, const void *buf, size_t bytes, size_t *done)
{
    struct exfat_fs *s = rw_state(v); *done = 0; if (!s) return -FS_EROFS;
    exfat_size_t wrote = 0;
    int e = after(v, s, exfat_port_write(s->port, id, offset, buf, bytes, &wrote));
    *done = wrote;
    return e;
}
static int resize_exfat(struct fs_ro_volume *v, uint64_t id, uint64_t size)
{
    struct exfat_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    return after(v, s, exfat_port_resize(s->port, id, size));
}
static int remove_exfat(struct fs_ro_volume *v, uint64_t dir, const char *name)
{
    struct exfat_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    return after(v, s, exfat_port_remove(s->port, dir, name));
}
static int rename_exfat(struct fs_ro_volume *v, uint64_t from_dir, const char *from, uint64_t to_dir, const char *to)
{
    struct exfat_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    return after(v, s, exfat_port_rename(s->port, from_dir, from, to_dir, to));
}
static int attr_exfat(struct fs_ro_volume *v, uint64_t id, uint8_t attr)
{
    struct exfat_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    return after(v, s, exfat_port_set_attr(s->port, id, attr));
}
static int times_exfat(struct fs_ro_volume *v, uint64_t id, uint64_t create, uint64_t access, uint64_t write)
{
    struct exfat_fs *s = rw_state(v); if (!s) return -FS_EROFS;
    return after(v, s, exfat_port_set_times(s->port, id, create, access, write));
}
static int sync_exfat(struct fs_ro_volume *v)
{
    struct exfat_fs *s = v->state; if (!s || !s->port || !v->writable) return -FS_EROFS;
    return after(v, s, exfat_port_sync(s->port));
}
static int free_exfat(struct fs_ro_volume *v, uint64_t *bytes, uint32_t *cluster)
{
    struct exfat_fs *s = v->state; if (!s || !s->port || !v->writable) return -FS_EROFS;
    uint64_t total = 0, free_clusters = 0;
    int e = map(exfat_port_space(s->port, cluster, &total, &free_clusters));
    if (!e) *bytes = free_clusters * *cluster;
    return e;
}
static const struct fs_ro_write_ops exfat_write_ops = { create_exfat, write_exfat, resize_exfat, remove_exfat,
    rename_exfat, attr_exfat, times_exfat, sync_exfat, free_exfat, 0 /* exFAT has no compression */,
    0 /* fx-ntfsbeta round 2: the label is not written (EROFS) */ };
const struct fs_ro_ops exfat_ops = { "exfat", probe, mount_exfat, unmount_exfat, root_node, lookup_exfat,
    readdir_exfat, read_file, metadata, generation, FS_RO_DRIVER_COLLATION, space, &exfat_write_ops, 0 };
