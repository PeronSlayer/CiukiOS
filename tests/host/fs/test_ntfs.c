/* f4-04 T0: the production NTFS read-only path on the f4-03 fixtures.
 * Disk image (MBR, type 07h) -> storage_add_disk -> counted read-only view ->
 * shared block cache -> ntfs_fs adapter -> ntfs_ro library -> fs_ro views ->
 * VFS. Modes: tree, behavior <kind>, refusal, lifecycle, faults.
 * The disk descriptor is read-only and counts every write/flush request; it
 * reports no qualified flush, so the volume mounts read-only (fx-bc-ntfsw).
 * Mode rw (fx-bc-ntfsw) uses a writable, durable disk and drives every VFS
 * mutation path; the caller verifies the image with ntfs-3g.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "../boot_buffers_fixture.h"
#include <ciuki/storage.h>
#include <ciuki/sha256.h>
#include <ciuki/kernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

struct ciuki_boot_info g_boot;
void klog(const char *fmt, ...) { (void)fmt; }

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); failures++; } } while (0)
#define OK(x) CHECK((x)==0)

struct disk {
    struct blkdev dev; int fd;
    uint64_t reads, writes, flushes, read_number, fail_read_at;
    bool fail_all_reads;
};
static struct disk disk;
static int disk_read(struct blkdev *d, uint64_t lba, uint32_t n, void *buf)
{
    struct disk *x = d->ctx; int e = blkdev_range(d, lba, n); if (e) return e;
    for (uint32_t i = 0; i < n; i++) {
        x->reads++; x->read_number++;
        if (x->fail_all_reads || x->read_number == x->fail_read_at) return -FS_EIO;
        if (pread(x->fd, (uint8_t *)buf + i * 512, 512, (off_t)((lba + i) * 512)) != 512) return -FS_EIO;
    }
    return 0;
}
static int disk_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf)
{ (void)lba; (void)buf; ((struct disk *)d->ctx)->writes += n; return -FS_EROFS; }
static int disk_flush(struct blkdev *d) { ((struct disk *)d->ctx)->flushes++; return -FS_EROFS; }

static struct storage *storage;
/* Parser workspaces are temporary; the cache owns its separately budgeted
 * writeback buffer until storage_destroy. Count parser allocations only. */
static unsigned parser_allocations(void)
{
    return fs_host_contig_live-(storage && storage->cache.writeback_buffer ? 1u : 0u);
}
/* fx-bc-ntfsw round 3: a read-only mount holds three contiguous runs (the
 * adapter header with the ~20 KiB library core, and the 16 KiB attribute
 * list and index buffers); every other buffer is a single page. */
#define MOUNT_RUNS 3u
static struct vfs_table table;
static const char *image_path;
static struct storage *start(void)
{
    memset(&disk, 0, sizeof(disk));
    disk.fd = open(image_path, O_RDONLY); if (disk.fd < 0) { perror(image_path); exit(2); }
    struct stat st; if (fstat(disk.fd, &st)) exit(2);
    disk.dev = (struct blkdev){ .read = disk_read, .write = disk_write, .flush = disk_flush,
        .capacity = (uint64_t)st.st_size / 512, .sector_size = 512, .write_cache_state = BLKDEV_CACHE_UNKNOWN, .ctx = &disk };
    storage = storage_get();
    OK(storage_setup(storage, 0));
    OK(storage_add_disk(storage, 1, &disk.dev));
    return storage;
}
static void stop(void)
{
    if (table.vfs) vfs_table_destroy(&table);
    storage_destroy(storage); close(disk.fd);
}
static struct storage_ntfs *volume(void) { return &storage->ntfs[0]; }
static void tables(void) {
    CHECK(volume()->ro.volume_identity==0x4349554B494E5446ULL);
    OK(vfs_table_init(&storage->vfs, &table, 2));
}
static void zero_writes(void)
{
    struct storage_ntfs *n = volume();
    CHECK(!disk.writes && !disk.flushes && !n->writes && !n->flushes);
}

/* ---- tree ---------------------------------------------------------- */
static int digest(const char *path, uint64_t *size, char hex[65], unsigned chunk)
{
    int h = vfs_open(&table, path, VFS_READ, VFS_DENY_NONE, 0); if (h < 0) return h;
    struct sha256_ctx ctx; sha256_init(&ctx); *size = 0;
    uint8_t *buf = malloc(chunk); int e = 0; size_t n;
    for (;;) { e = vfs_read(&table, h, buf, chunk, &n); if (e || !n) break; sha256_update(&ctx, buf, n); *size += n; }
    free(buf); vfs_close(&table, h);
    uint8_t d[32]; sha256_final(&ctx, d); sha256_hex(d, hex); return e;
}
static void walk(struct fs_ro_volume *ro, unsigned drive, uint64_t dir, const char *prefix, unsigned depth)
{
    CHECK(depth < 8); if (depth >= 8) return;
    uint32_t cursor = 0; struct fs_ro_node n; int e;
    while (!(e = fs_ro_next(ro, dir, &cursor, &n))) {
        char path[FS_PATH_BYTES]; snprintf(path, sizeof(path), "%s/%s", prefix, n.name);
        char full[FS_PATH_BYTES + 3]; snprintf(full, sizeof(full), "%c:%s", 'A' + drive, path);
        if (n.attr & FS_RO_DIRECTORY) {
            printf("D\t%s\t%u\t%s\n", path, n.attr, n.alias);
            walk(ro, drive, n.id, path, depth + 1);
        } else if (n.status) {
            printf("S\t%s\t%d\n", path, n.status);
            int h = vfs_open(&table, full, VFS_READ, VFS_DENY_NONE, 0); CHECK(h == n.status);
            /* fx-ntfsbeta round 2: an EFS file or a reparse point is named
             * (stat, delete, rename) like on Windows; its content stays refused. */
            struct fat_entry st; CHECK(vfs_stat(&table, full, &st) == (n.status == -FS_EOPNOTSUPP ? 0 : n.status));
        } else if (n.size > UINT32_MAX) printf("L\t%s\t%llu\n", path, (unsigned long long)n.size);
        else {
            uint64_t size; char hex[65], again[65];
            e = digest(full, &size, hex, 517); CHECK(!e);
            uint64_t size2; CHECK(!digest(full, &size2, again, 4096) && !strcmp(hex, again) && size == size2);
            CHECK(size == n.size);
            printf("F\t%s\t%llu\t%s\t%u\t%s\n", path, (unsigned long long)size, hex, n.attr, n.alias);
        }
    }
    if (e != -FS_ENOENT) printf("E\t%s\t%d\n", prefix[0] ? prefix : "/", e);
}
static int mode_tree(void)
{
    start(); struct storage_ntfs *n = volume();
    CHECK(n->present);
    printf("M\t%d\t%s\t%u\t%u\n", n->error, n->ro.diagnostic ? n->ro.diagnostic : "", n->drive, n->ro.names_omitted);
    if (n->error) { stop(); return failures ? 1 : 0; }
    struct fs_ro_space space={0}; OK(n->ro.ops->space(&n->ro,&space));
    CHECK(space.cluster_bytes>=512 && space.total_clusters && space.free_clusters<=space.total_clusters);
    tables();
    struct fs_ro_node root; OK(n->ro.ops->root(&n->ro, &root));
    walk(&n->ro, n->drive, root.id, "", 0);
    zero_writes();
    printf("C\treads=%llu writes=%llu flushes=%llu io_writes=%llu io_flushes=%llu omitted=%u\n",
           (unsigned long long)disk.reads, (unsigned long long)disk.writes, (unsigned long long)disk.flushes,
           (unsigned long long)n->writes, (unsigned long long)n->flushes, n->ro.names_omitted);
    stop(); return failures ? 1 : 0;
}

/* ---- behavior ------------------------------------------------------ */
static const char *volume_path(char out[FS_PATH_BYTES + 3], const char *p)
{ snprintf(out, FS_PATH_BYTES + 3, "%c:%s", 'A' + volume()->drive, p); return out; }
static int read_all(const char *path, uint8_t *out, size_t cap, size_t *got)
{
    int h = vfs_open(&table, path, VFS_READ, VFS_DENY_NONE, 0); if (h < 0) return h;
    int e = vfs_read(&table, h, out, cap, got); vfs_close(&table, h); return e;
}
static void mutations(const char *file)
{
    char p[FS_PATH_BYTES + 3]; volume_path(p, file);
    struct fat_times times = { 0 }; size_t done; uint64_t pos; uint8_t b[1] = { 0 };
    int h = vfs_open(&table, p, VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    struct fs_ro_node provider,root; struct fat_entry st,by_handle; uint64_t position;
    OK(volume()->ro.ops->root(&volume()->ro,&root));
    OK(fs_ro_lookup(&volume()->ro,root.id,"resident.txt",&provider));
    CHECK(provider.create_time==116444736000000000ULL && provider.access_time==116444736000000000ULL &&
          provider.write_time==116444736000000000ULL);
    OK(vfs_stat(&table,p,&st)); OK(vfs_handle_stat(&table,h,&by_handle,&position));
    CHECK(st.times.write_date==0x21 && !st.times.write_time && st.times.create_date==0x21 && st.times.access_date==0x21);
    CHECK(st.create_filetime==provider.create_time && st.access_filetime==provider.access_time && st.write_filetime==provider.write_time);
    CHECK(!memcmp(&st.times,&by_handle.times,sizeof(st.times)));
    CHECK(vfs_open(&table, p, VFS_WRITE, VFS_DENY_NONE, 0) == -FS_EROFS);
    /* fx-redsd D1: OPEN_ALWAYS with read access opens the existing file
     * (status 1, opened); create-new of it stays EROFS. */
    unsigned status = 0;
    int again = vfs_open_claim(&table, p, VFS_READ | VFS_CREATE, VFS_DENY_NONE, 0, 255, &status);
    CHECK(again >= 0 && again != h && status == 1); CHECK(!vfs_close(&table, again));
    CHECK(vfs_open(&table, p, VFS_READ | VFS_CREATE | VFS_EXCLUSIVE, VFS_DENY_NONE, 0) == -FS_EROFS);
    CHECK(vfs_open(&table, p, VFS_READ | VFS_WRITE | VFS_CREATE, VFS_DENY_NONE, 0) == -FS_EROFS);
    CHECK(vfs_open(&table, p, VFS_WRITE | VFS_TRUNCATE, VFS_DENY_NONE, 0) == -FS_EROFS);
    char missing[FS_PATH_BYTES + 3]; volume_path(missing, "/does-not-exist");
    CHECK(vfs_open(&table, missing, VFS_READ | VFS_CREATE, VFS_DENY_NONE, 0) == -FS_EROFS);
    CHECK(vfs_write(&table, h, b, 1, &done) == -FS_EROFS && !done);
    CHECK(vfs_truncate(&table, h, 0) == -FS_EROFS);
    CHECK(vfs_attrib(&table, p, 0) == -FS_EROFS && vfs_times(&table, p, &times) == -FS_EROFS);
    CHECK(vfs_rename(&table, p, missing) == -FS_EROFS && vfs_delete(&table, p) == -FS_EROFS);
    CHECK(vfs_mkdir(&table, missing, 0) == -FS_EROFS && vfs_rmdir(&table, p) == -FS_EROFS);
    /* fx-redsd: an existing name is refused as EROFS too, before the lookup
     * (F4 contract; NT CDFS refuses FILE_CREATE before the name walk). */
    CHECK(vfs_mkdir(&table, p, 0) == -FS_EROFS);
    char root_path[FS_PATH_BYTES + 3]; CHECK(vfs_mkdir(&table, volume_path(root_path, "/"), 0) == -FS_EROFS);
    CHECK(!vfs_seek(&table, h, 0, VFS_SEEK_SET, &pos) && !vfs_commit(&table, h));
    uint64_t free_bytes; uint32_t unit;
    struct fs_ro_space space={0}; OK(volume()->ro.ops->space(&volume()->ro,&space));
    CHECK(!vfs_free_space(&table, volume()->drive, &free_bytes, &unit) &&
          free_bytes==space.free_clusters*space.cluster_bytes && unit==space.cluster_bytes);
    CHECK(!vfs_close(&table, h));
}
static void expect_file(const char *path, const char *bytes, size_t length)
{
    char p[FS_PATH_BYTES + 3]; uint8_t data[4096]; size_t got = 0; volume_path(p, path);
    CHECK(!read_all(p, data, sizeof(data), &got) && got == length && !memcmp(data, bytes, length));
}
static unsigned count_find(const char *pattern, uint8_t mask)
{
    char p[FS_PATH_BYTES + 3]; struct vfs_find find; struct fat_entry e; unsigned count = 0;
    int r = vfs_find_first(&table, volume_path(p, pattern), mask, &find, &e);
    while (!r) { count++; r = vfs_find_next(&table, &find, &e); }
    CHECK(r == -FS_ENOENT); return count;
}
static void check_names(void)
{
    char p[FS_PATH_BYTES + 3]; struct fat_entry st;
    expect_file("/\xe1\xbe\x80.txt", "greek collation\n", 16);
    /* U+1F88 folds to the stored U+1F80 only in NTFS's $UpCase table, not in the
     * VFS case map: the driver-collation fallback finds the same node. */
    expect_file("/\xe1\xbe\x88.TXT", "greek collation\n", 16);
    CHECK(vfs_stat(&table, volume_path(p, "/\xe1\xbe\x88-missing.txt"), &st) == -FS_ENOENT);
    expect_file("/plain ascii.txt", "ascii\n", 6); expect_file("/PLAIN ASCII.TXT", "ascii\n", 6);
    /* A name outside the BMP with a DOS alias is shown by the alias; one
     * without is omitted and counted. */
    expect_file("/SMILE~1.TXT", "alias names the file\n", 21);
    CHECK(vfs_stat(&table, volume_path(p, "/\xf0\x9f\x98\x80 plain.txt"), &st) < 0);
    CHECK(count_find("/*.*", 0) == 3);        /* directories need the directory mask bit */
    CHECK(count_find("/*.*", 16) == 4);
    CHECK(volume()->ro.names_omitted == 1);
    CHECK(count_find("/*.TXT", 0) == 3 && count_find("/S*.*", 0) == 1);
    /* Directories: nested resolution, per-directory views, generated aliases. */
    expect_file("/Sub dir/inner.txt", "inside a directory\n", 19);
    expect_file("/sub DIR/MIXED case.txt", "mixed case\n", 11);
    expect_file("\\Sub dir\\deeper\\leaf.txt", "two levels down\n", 16);
    expect_file("/SUBDIR~1/inner.txt", "inside a directory\n", 19);   /* alias of a directory with a space */
    expect_file("/Sub dir/../Sub dir/./deeper/../inner.txt", "inside a directory\n", 19);
    CHECK(!vfs_stat(&table, volume_path(p, "/Sub dir"), &st) && (st.attr & FS_RO_DIRECTORY) && !st.size);
    CHECK(vfs_open(&table, volume_path(p, "/Sub dir"), VFS_READ, VFS_DENY_NONE, 0) == -FS_EISDIR);
    CHECK(vfs_stat(&table, volume_path(p, "/Sub dir/missing.txt"), &st) == -FS_ENOENT);
    CHECK(vfs_stat(&table, volume_path(p, "/Sub dir/inner.txt/x"), &st) == -FS_ENOTDIR);
    CHECK(count_find("/Sub dir/*.*", 0) == 2 && count_find("/Sub dir/*.*", 16) == 3 && count_find("/Sub dir/deeper/*.*", 16) == 1);
    CHECK(count_find("/Sub dir/m*.txt", 0) == 1);
    OK(vfs_chdir(&table, volume_path(p, "/Sub dir"))); OK(vfs_set_drive(&table, volume()->drive));
    char cwd[FS_PATH_BYTES]; OK(vfs_getcwd(&table, volume()->drive, cwd)); CHECK(!strcmp(cwd, "/Sub dir"));
    CHECK(!vfs_stat(&table, "inner.txt", &st) && st.size == 19);
    CHECK(!vfs_stat(&table, "deeper\\leaf.txt", &st) && st.size == 16);
    CHECK(!vfs_stat(&table, "..\\plain ascii.txt", &st) && st.size == 6);
    OK(vfs_chdir(&table, "deeper")); OK(vfs_getcwd(&table, volume()->drive, cwd)); CHECK(!strcmp(cwd, "/Sub dir/deeper"));
    OK(vfs_chdir(&table, "..\\..")); OK(vfs_getcwd(&table, volume()->drive, cwd)); CHECK(!strcmp(cwd, "/"));
    CHECK(vfs_chdir(&table, "plain ascii.txt") == -FS_ENOTDIR && vfs_chdir(&table, "nowhere") == -FS_ENOENT);
    /* Walking by interface ids agrees with names: parents identify directories. */
    struct fs_ro_node root, sub, inner; OK(volume()->ro.ops->root(&volume()->ro, &root));
    OK(fs_ro_lookup(&volume()->ro, root.id, "Sub dir", &sub)); CHECK(sub.parent == root.id && (sub.attr & FS_RO_DIRECTORY));
    OK(fs_ro_lookup(&volume()->ro, sub.id, "INNER.TXT", &inner)); CHECK(inner.parent == sub.id && inner.size == 19);
    struct fs_ro_node meta; OK(volume()->ro.ops->metadata(&volume()->ro, inner.id, &meta)); CHECK(meta.size == 19 && meta.id == inner.id);
    CHECK(volume()->ro.ops->metadata(&volume()->ro, inner.id ^ (1ull << 48), &meta) == -FS_EIO);   /* stale sequence */
}
static void check_attributes(void)
{
    char p[FS_PATH_BYTES + 3]; struct fat_entry st;
    OK(vfs_stat(&table, volume_path(p, "/resident.txt"), &st)); CHECK((st.attr & 7) == (FS_RO_READONLY | 2));
    OK(vfs_stat(&table, volume_path(p, "/empty.bin"), &st)); CHECK((st.attr & 7) == (FS_RO_READONLY | 4));
    OK(vfs_stat(&table, volume_path(p, "/allocated.bin"), &st)); CHECK((st.attr & 7) == FS_RO_READONLY);
    /* DOS masks: hidden and system files appear only when asked for. */
    CHECK(count_find("/*.*", 0) == 3);   /* allocated, Long filename, the 240-unit name */
    CHECK(count_find("/*.*", 2) == 4);
    CHECK(count_find("/*.*", 4) == 4);
    CHECK(count_find("/*.*", 6) == 5);
    expect_file("/resident.txt", "Ciuki NTFS resident\n", 20);   /* hidden files stay readable */
}
static void check_clean(void)
{
    char p[FS_PATH_BYTES + 3], q[FS_PATH_BYTES + 3];
    CHECK(volume()->ro.mounted && !volume()->error && !strcmp(volume()->ro.diagnostic, "ntfs"));
    expect_file("/resident.txt", "Ciuki NTFS resident\n", 20);
    expect_file("/Long filename with spaces.txt", "one node, two names\n", 20);
    expect_file("/LONGFI~1.TXT", "one node, two names\n", 20);     /* DOS alias of the same node */
    expect_file("/long FILENAME with SPACES.TXT", "one node, two names\n", 20);
    expect_file("/Resident.TXT", "Ciuki NTFS resident\n", 20);      /* case folding */
    expect_file("\\resident.txt", "Ciuki NTFS resident\n", 20);
    struct fat_entry a, b;
    OK(vfs_stat(&table, volume_path(p, "/LONGFI~1.TXT"), &a)); OK(vfs_stat(&table, volume_path(q, "/long filename with spaces.txt"), &b));
    CHECK(a.size == 20 && b.size == 20 && !strcmp(a.name, b.name) && !strcmp(a.alias, "LONGFI~1.TXT"));
    CHECK((a.attr & FS_RO_READONLY) && !(a.attr & FS_RO_DIRECTORY));
    struct fat_entry e; OK(vfs_stat(&table, volume_path(p, "/empty.bin"), &e)); CHECK(!e.size);
    uint8_t data[4096]; size_t got = 99; CHECK(!read_all(p, data, sizeof(data), &got) && !got);
    /* 240-unit name, up to the VFS limit. */
    char longname[300]; strcpy(longname, "/"); memset(longname + 1, 'n', 240); strcpy(longname + 241, ".txt");
    expect_file(longname, "long component\n", 15);
    /* allocated.bin: bytes(range(256))*257, read across cluster boundaries. */
    int h = vfs_open(&table, volume_path(p, "/allocated.bin"), VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    uint64_t pos; static uint8_t big[70000]; size_t total = 0;
    for (;;) { size_t n; int r = vfs_read(&table, h, big + total, 1000, &n); CHECK(!r); if (!n) break; total += n; }
    CHECK(total == 65792); for (size_t i = 0; i < total; i++) if (big[i] != (uint8_t)i) { CHECK(0); break; }
    OK(vfs_seek(&table, h, 4093, VFS_SEEK_SET, &pos)); size_t n; OK(vfs_read(&table, h, data, 10, &n));
    CHECK(n == 10 && !memcmp(data, big + 4093, 10));
    OK(vfs_seek(&table, h, -1, VFS_SEEK_END, &pos)); CHECK(pos == 65791);
    OK(vfs_seek(&table, h, 0, VFS_SEEK_END, &pos)); OK(vfs_read(&table, h, data, 10, &n)); CHECK(!n);
    OK(vfs_seek(&table, h, 1 << 20, VFS_SEEK_SET, &pos)); OK(vfs_read(&table, h, data, 10, &n)); CHECK(!n);
    OK(vfs_close(&table, h));
    /* Alternate stream syntax, system files and non-BMP names. */
    struct fat_entry st;
    CHECK(vfs_stat(&table, volume_path(p, "/resident.txt:stream"), &st) == -FS_EOPNOTSUPP);
    CHECK(vfs_open(&table, volume_path(p, "/resident.txt:$DATA"), VFS_READ, VFS_DENY_NONE, 0) == -FS_EOPNOTSUPP);
    CHECK(vfs_stat(&table, volume_path(p, "/$MFT"), &st) == -FS_ENOENT);
    CHECK(vfs_stat(&table, volume_path(p, "/$Extend"), &st) == -FS_ENOENT);
    CHECK(vfs_stat(&table, volume_path(p, "/no-such-file"), &st) == -FS_ENOENT);
    CHECK(vfs_stat(&table, volume_path(p, "/resident.txt/child"), &st) == -FS_ENOTDIR);
    CHECK(vfs_stat(&table, volume_path(p, "/caff\xc3\xa8-\xe7\x8a\xac-\xf0\x9f\x98\x80.txt"), &st) < 0);
    CHECK(volume()->ro.names_omitted == 1);   /* the one name outside the BMP; counted once */
    /* Enumeration hides system files and honors attribute masks. */
    struct vfs_find find; unsigned count = 0;
    int r = vfs_find_first(&table, volume_path(p, "/*.*"), 0, &find, &e);
    while (!r) { count++; CHECK(!(e.attr & FS_RO_DIRECTORY)); r = vfs_find_next(&table, &find, &e); }
    CHECK(r == -FS_ENOENT && count == 5);     /* six files minus the non-BMP name */
    count = 0; r = vfs_find_first(&table, volume_path(p, "/L*.TXT"), 0, &find, &e);
    while (!r) { count++; CHECK(!strcmp(e.alias, "LONGFI~1.TXT")); r = vfs_find_next(&table, &find, &e); }
    CHECK(r == -FS_ENOENT && count == 1);
    count = 0; r = vfs_find_first(&table, volume_path(p, "/LONGFI~1.TXT"), 0, &find, &e);
    while (!r) { count++; r = vfs_find_next(&table, &find, &e); }
    CHECK(count == 1);
    /* Sharing: bidirectional, per open description. */
    volume_path(p, "/resident.txt");
    int one = vfs_open(&table, p, VFS_READ, VFS_DENY_READ, 0); CHECK(one >= 0);
    CHECK(vfs_open(&table, p, VFS_READ, VFS_DENY_NONE, 0) == -FS_EACCES);
    CHECK(!vfs_close(&table, one));
    one = vfs_open(&table, p, VFS_READ, VFS_DENY_NONE, 0); CHECK(one >= 0);
    CHECK(vfs_open(&table, p, VFS_READ, VFS_DENY_READ, 0) == -FS_EACCES);
    int two = vfs_open(&table, p, VFS_READ, VFS_DENY_WRITE, 0); CHECK(two >= 0);
    CHECK(!vfs_close(&table, one) && !vfs_close(&table, two));
    /* cwd and relative names. */
    OK(vfs_chdir(&table, volume_path(p, "/"))); OK(vfs_set_drive(&table, volume()->drive));
    char cwd[FS_PATH_BYTES]; OK(vfs_getcwd(&table, volume()->drive, cwd)); CHECK(!strcmp(cwd, "/"));
    CHECK(!vfs_stat(&table, "resident.txt", &st) && st.size == 20);
    CHECK(vfs_chdir(&table, volume_path(p, "/resident.txt")) == -FS_ENOTDIR);
    mutations("/resident.txt");
}
static void check_unsupported(const char *file, int expected, const char *neighbour, int neighbour_error)
{
    char p[FS_PATH_BYTES + 3]; struct fat_entry st; uint8_t data[64]; size_t got;
    CHECK(volume()->ro.mounted && !volume()->error);
    /* fx-ntfsbeta round 2: stat names an EFS file or a reparse point
     * (GetFileAttributes on Windows); opening its content is refused. */
    CHECK(vfs_stat(&table, volume_path(p, file), &st) == (expected == -FS_EOPNOTSUPP ? 0 : expected));
    CHECK(vfs_open(&table, p, VFS_READ, VFS_DENY_NONE, 0) == expected);
    CHECK(vfs_open(&table, p, VFS_WRITE, VFS_DENY_NONE, 0) == expected || vfs_open(&table, p, VFS_WRITE, VFS_DENY_NONE, 0) == -FS_EROFS);
    /* Still listed, with the same status through the interface. */
    uint32_t cursor = 0; struct fs_ro_node n; bool listed = false; int e;
    struct fs_ro_node root; OK(volume()->ro.ops->root(&volume()->ro, &root));
    while (!(e = fs_ro_next(&volume()->ro, root.id, &cursor, &n))) if (!strcmp(n.name, file + 1)) { listed = true; CHECK(n.status == expected); }
    CHECK(listed && e == -FS_ENOENT);
    if (neighbour) CHECK(read_all(volume_path(p, neighbour), data, sizeof(data), &got) == neighbour_error);
}
/* fx-ntfswrite round 2: an LZNT1-compressed file (ntfscp on a mkntfs -C
 * volume) is listed, opened and read like any other file. */
static void check_compressed(void)
{
    char p[FS_PATH_BYTES + 3]; struct fat_entry st; static uint8_t data[120001]; size_t got = 0;
    CHECK(volume()->ro.mounted && !volume()->error);
    CHECK(!vfs_stat(&table, volume_path(p, "/compressed.bin"), &st) && st.size == 120000);
    CHECK(!read_all(p, data, sizeof(data), &got) && got == 120000);
    for (size_t i = 0; i < got; i++) if (data[i] != (uint8_t)"compress me\n"[i % 12]) { CHECK(0); break; }
    uint32_t cursor = 0; struct fs_ro_node n, root; bool listed = false; int e;
    OK(volume()->ro.ops->root(&volume()->ro, &root));
    while (!(e = fs_ro_next(&volume()->ro, root.id, &cursor, &n))) if (!strcmp(n.name, "compressed.bin")) { listed = true; CHECK(!n.status); }
    CHECK(listed && e == -FS_ENOENT);
}
static void check_sparse(void)
{
    char p[FS_PATH_BYTES + 3]; struct fat_entry st;
    /* The 32-bit legacy API refuses sizes above 4 GiB explicitly; the driver
     * reads the sparse hole as zeros at 64-bit offsets. */
    CHECK(vfs_stat(&table, volume_path(p, "/huge.bin"), &st) == -FS_EFBIG);
    CHECK(vfs_open(&table, p, VFS_READ, VFS_DENY_NONE, 0) == -FS_EFBIG);
    struct fs_ro_node root, node; OK(volume()->ro.ops->root(&volume()->ro, &root));
    OK(fs_ro_lookup(&volume()->ro, root.id, "huge.bin", &node));
    CHECK(node.size == (1ull << 32) + 65537);
    uint8_t buf[100]; size_t got; memset(buf, 0xee, sizeof(buf));
    OK(fs_ro_read(&volume()->ro, node.id, (1ull << 32) + 17, buf, 33, &got));
    uint8_t zero[33] = { 0 }; CHECK(got == 33 && !memcmp(buf, zero, 33));
    OK(fs_ro_read(&volume()->ro, node.id, 0, buf, 19, &got));
    CHECK(got == 19 && !memcmp(buf, "initialized prefix\n", 19));
    OK(fs_ro_read(&volume()->ro, node.id, node.size - 5, buf, 100, &got)); CHECK(got == 5);
    OK(fs_ro_read(&volume()->ro, node.id, node.size, buf, 100, &got)); CHECK(!got);
    OK(fs_ro_read(&volume()->ro, node.id, UINT64_MAX, buf, 100, &got)); CHECK(!got);
    /* A large read assembled from many 1 MiB library calls stays zero. */
    uint8_t *window = malloc(3u << 20); memset(window, 0xee, 3u << 20);
    OK(fs_ro_read(&volume()->ro, node.id, 1ull << 30, window, 3u << 20, &got));
    bool zeros = got == (3u << 20); for (size_t i = 0; zeros && i < got; i++) zeros = !window[i]; CHECK(zeros);
    free(window);
}
static void check_large(void)
{
    char p[FS_PATH_BYTES + 3]; struct fat_entry st;
    /* fx-usbstick round 2: no directory entry limit (the f4-04 view refused
     * this 2048-entry directory with ENOSPC). Every entry is listed by the
     * long-name and the DOS search, the first, middle and last resolve, and
     * the root stays usable. */
    CHECK(count_find("/many/*.*", 16) == 2048);
    CHECK(count_find("/many/*.*", 16 | VFS_FIND_DOS) == 2048);
    static const char *const names[] = { "/many/entry-00000.txt", "/many/entry-01024.txt", "/many/entry-02047.txt" };
    for (unsigned i = 0; i < 3; i++) {
        CHECK(!vfs_stat(&table, volume_path(p, names[i]), &st) && !(st.attr & FS_RO_DIRECTORY) && st.size == 12);
        char alias[FS_PATH_BYTES + 3]; snprintf(alias, sizeof(alias), "/many/%s", st.alias);
        struct fat_entry by_alias; CHECK(!vfs_stat(&table, volume_path(p, alias), &by_alias) && !strcmp(by_alias.name, st.name));
        char want[16]; snprintf(want, sizeof(want), "entry %05u\n", i == 0 ? 0u : i == 1 ? 1024u : 2047u);
        expect_file(names[i], want, 12);
    }
    CHECK(vfs_stat(&table, volume_path(p, "/many/entry-02048.txt"), &st) == -FS_ENOENT);
    CHECK(!vfs_stat(&table, volume_path(p, "/many"), &st) && (st.attr & FS_RO_DIRECTORY));
}
static void check_damaged(const char *file, int expected)
{
    char p[FS_PATH_BYTES + 3]; struct fat_entry st;
    CHECK(volume()->ro.mounted && !volume()->error);
    CHECK(vfs_stat(&table, volume_path(p, file), &st) == expected);
    CHECK(vfs_open(&table, p, VFS_READ, VFS_DENY_NONE, 0) == expected);
    CHECK(volume()->ro.mounted);                /* a damaged node never unmounts the volume */
}
static int mode_behavior(const char *kind)
{
    start(); struct storage_ntfs *n = volume(); CHECK(n->present);
    if (n->error) { fprintf(stderr, "mount refused %d %s\n", n->error, n->ro.diagnostic); stop(); return 1; }
    tables();
    if (!strcmp(kind, "clean")) check_clean();
    else if (!strcmp(kind, "compressed")) check_compressed();
    else if (!strcmp(kind, "encrypted") || !strcmp(kind, "reparse")) check_unsupported("/allocated.bin", -FS_EOPNOTSUPP, "/resident.txt", 0);
    else if (!strcmp(kind, "runlist")) check_unsupported("/allocated.bin", -FS_EIO, "/resident.txt", 0);
    else if (!strcmp(kind, "attribute-list")) check_damaged("/fragment.bin", -FS_EIO);
    else if (!strcmp(kind, "names")) check_names();
    else if (!strcmp(kind, "attributes")) check_attributes();
    else if (!strcmp(kind, "sparse")) check_sparse();
    else if (!strcmp(kind, "large")) check_large();
    else if (!strcmp(kind, "index-cycle")) {
        char p[FS_PATH_BYTES + 3]; struct fat_entry st;
        CHECK(vfs_stat(&table, volume_path(p, "/many/entry-00000.txt"), &st) == -FS_EIO && n->ro.mounted);
    } else { fprintf(stderr, "unknown kind %s\n", kind); stop(); return 2; }
    zero_writes();
    stop(); printf("PASS behavior %s checks=%u failures=%u\n", kind, checks, failures);
    return failures ? 1 : 0;
}

/* ---- refusal ------------------------------------------------------- */
static int mode_refusal(void)
{
    start(); struct storage_ntfs *n = volume();
    CHECK(n->present && n->error && !n->ro.mounted && !storage->vfs.ro_volumes[n->drive] && !vfs_drive_present(&storage->vfs, n->drive));
    CHECK(!n->ro.state && n->ro.diagnostic);
    printf("R\t%d\t%s\n", n->error, n->ro.diagnostic ? n->ro.diagnostic : "");
    extern unsigned fs_host_contig_live; CHECK(!parser_allocations());
    zero_writes();
    stop(); return failures ? 1 : 0;
}

/* ---- lifecycle ----------------------------------------------------- */
static uint64_t tree_hash_all(void)
{
    struct fs_ro_node root, n; uint32_t cursor = 0; int e; uint64_t sum = 0;
    OK(volume()->ro.ops->root(&volume()->ro, &root));
    while (!(e = fs_ro_next(&volume()->ro, root.id, &cursor, &n))) sum = sum * 1099511628211ull + n.id + n.size;
    CHECK(e == -FS_ENOENT); return sum;
}
static int mode_lifecycle(void)
{
    extern unsigned fs_host_contig_live;
    start(); struct storage_ntfs *n = volume(); CHECK(n->present && !n->error && n->ro.mounted);
    unsigned drive = n->drive; CHECK(drive == 3 && parser_allocations() == MOUNT_RUNS);
    tables(); char p[FS_PATH_BYTES + 3];
    uint32_t generation = storage->vfs.generation[drive]; uint64_t before = tree_hash_all();
    /* Open files and a cwd pin refuse unmount; closing releases it. */
    int h = vfs_open(&table, volume_path(p, "/resident.txt"), VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    CHECK(storage_ntfs_unmount(storage, 0) == -FS_EBUSY && n->ro.mounted && vfs_drive_present(&storage->vfs, drive));
    uint8_t data[64]; size_t got; OK(vfs_read(&table, h, data, 20, &got)); CHECK(got == 20);
    OK(vfs_close(&table, h));
    OK(vfs_chdir(&table, volume_path(p, "/")));
    OK(storage_ntfs_unmount(storage, 0));
    CHECK(!n->ro.mounted && !vfs_drive_present(&storage->vfs, drive) && storage->vfs.generation[drive] > generation);
    CHECK(parser_allocations() == 0 && !n->ro.state);
    struct fat_entry st; CHECK(vfs_stat(&table, volume_path(p, "/resident.txt"), &st) < 0);
    CHECK(!strcmp(table.cwd[drive], "/"));
    /* Remount: the same letter, a new VFS generation, identical content. */
    uint64_t reads = disk.reads; generation = storage->vfs.generation[drive];
    CHECK(storage_ntfs_mount(storage, 0) == (int)drive && parser_allocations() == MOUNT_RUNS);
    CHECK(storage->vfs.generation[drive] > generation && disk.reads > reads);   /* cache was invalidated */
    CHECK(tree_hash_all() == before);
    expect_file("/resident.txt", "Ciuki NTFS resident\n", 20);
    CHECK(storage_ntfs_mount(storage, 0) == -FS_EBUSY);
    /* A stale handle never reads from the next mount of the same volume. */
    h = vfs_open(&table, volume_path(p, "/resident.txt"), VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    struct fat_entry find_entry; struct vfs_find find;
    CHECK(!vfs_find_first(&table, volume_path(p, "/*.*"), 0, &find, &find_entry));
    OK(vfs_chdir(&table, volume_path(p, "/")));
    disk.dev.quarantined = true;                       /* media loss: quarantine of the disk */
    CHECK(vfs_read(&table, h, data, 20, &got) == -FS_EIO && !got);
    CHECK(!vfs_drive_present(&storage->vfs, drive) && !n->ro.mounted && parser_allocations() == 0);
    CHECK(vfs_find_next(&table, &find, &find_entry) == -FS_EIO && !strcmp(table.cwd[drive], "/"));
    CHECK(storage_ntfs_mount(storage, 0) < 0);         /* refused while quarantined */
    disk.dev.quarantined = false;
    CHECK(storage_ntfs_mount(storage, 0) == (int)drive);
    CHECK(vfs_read(&table, h, data, 20, &got) == -FS_EIO && !got);   /* old handle, new mount */
    CHECK(vfs_seek(&table, h, 0, VFS_SEEK_SET, &(uint64_t){ 0 }) == -FS_EIO);
    CHECK(vfs_find_next(&table, &find, &find_entry) == -FS_EIO);
    expect_file("/resident.txt", "Ciuki NTFS resident\n", 20);
    OK(vfs_close(&table, h));
    /* Counters: not one block write or flush reached the disk or the view. */
    zero_writes();
    OK(storage_ntfs_unmount(storage, 0)); CHECK(parser_allocations() == 0);
    CHECK(storage_ntfs_unmount(storage, 0) == 0);      /* idempotent */
    zero_writes();
    stop(); CHECK(parser_allocations() == 0);
    printf("PASS lifecycle checks=%u failures=%u\n", checks, failures);
    return failures ? 1 : 0;
}

/* ---- failure injection ---------------------------------------------- */
static void open_disk(void)
{
    memset(&disk, 0, sizeof(disk));
    disk.fd = open(image_path, O_RDONLY); if (disk.fd < 0) { perror(image_path); exit(2); }
    struct stat st; if (fstat(disk.fd, &st)) exit(2);
    disk.dev = (struct blkdev){ .read = disk_read, .write = disk_write, .flush = disk_flush,
        .capacity = (uint64_t)st.st_size / 512, .sector_size = 512, .write_cache_state = BLKDEV_CACHE_UNKNOWN, .ctx = &disk };
}
static unsigned list_root(struct fs_ro_node *root, unsigned *statuses, int *error)
{
    struct storage_ntfs *n = volume(); struct fs_ro_node node; uint32_t cursor = 0; unsigned count = 0;
    int e; *statuses = 0;
    e = n->ro.ops->root(&n->ro, root); if (e) { *error = e; return 0; }
    while (!(e = fs_ro_next(&n->ro, root->id, &cursor, &node))) { count++; *statuses += node.status != 0; }
    *error = e == -FS_ENOENT ? 0 : e; return count;
}
static int mode_faults(void)
{
    extern unsigned fs_host_contig_fail, fs_host_contig_live;
    /* Allocation failure: explicit ENOMEM, no letter, nothing leaked. */
    fs_host_contig_fail = 2; start(); struct storage_ntfs *n = volume();
    CHECK(n->present && n->error == -FS_ENOMEM && !n->ro.mounted && !strcmp(n->ro.diagnostic, "ntfs_workspace") && !parser_allocations());
    CHECK(!vfs_drive_present(&storage->vfs, n->drive));
    CHECK(storage_ntfs_mount(storage, 0) == (int)n->drive && parser_allocations() == MOUNT_RUNS);
    stop(); CHECK(!parser_allocations());
    /* Count the device reads of a good mount, then fail each one in turn. */
    start(); uint64_t mount_reads = disk.reads; CHECK(volume()->ro.mounted); stop();
    CHECK(mount_reads > 20);
    for (uint64_t at = 1; at <= mount_reads + 1; at++) {
        open_disk(); disk.fail_read_at = at;
        storage = storage_get(); OK(storage_setup(storage, 0));
        int e = storage_add_disk(storage, 1, &disk.dev); n = volume();
        bool failed = e < 0 || (n->present && n->error);
        CHECK(failed == (at <= mount_reads));
        if (failed) {
            CHECK(!parser_allocations() && !n->ro.mounted && (!n->present || !vfs_drive_present(&storage->vfs, n->drive)));
            if (n->present) {
                CHECK(n->error == -FS_EIO);
                disk.fail_read_at = 0; CHECK(storage_ntfs_mount(storage, 0) == (int)n->drive && parser_allocations() == MOUNT_RUNS);
            }
        } else CHECK(n->present && n->ro.mounted && parser_allocations() == MOUNT_RUNS);
        CHECK(!disk.writes && !disk.flushes && !n->writes && !n->flushes);
        storage_destroy(storage); close(disk.fd); CHECK(!parser_allocations());
    }
    /* A device error while a directory view is built is returned as that
     * error, never recorded as a per-file status; the next attempt succeeds. */
    start(); n = volume(); CHECK(n->ro.mounted); tables();
    struct fs_ro_node root; unsigned statuses, good; int e;
    cache_invalidate(&storage->cache, &n->io, false);   /* the view must come from the disk */
    uint64_t before = disk.reads; good = list_root(&root, &statuses, &e);
    uint64_t view_reads = disk.reads - before; CHECK(!e && !statuses && good == 5 && view_reads > 10);
    unsigned failed_views = 0;
    for (uint64_t k = 1; k <= view_reads + 1; k++) {
        OK(storage_ntfs_unmount(storage, 0)); CHECK(storage_ntfs_mount(storage, 0) == (int)n->drive);
        cache_invalidate(&storage->cache, &n->io, false);
        disk.fail_read_at = disk.read_number + k;
        unsigned count = list_root(&root, &statuses, &e);
        disk.fail_read_at = 0;
        CHECK(!statuses);
        if (e) { failed_views++; CHECK(e == -FS_EIO && !count); count = list_root(&root, &statuses, &e); }
        CHECK(!e && count == 5 && !statuses);
    }
    CHECK(failed_views >= 10);
    CHECK(!disk.writes && !disk.flushes && !n->writes && !n->flushes);
    stop(); CHECK(!parser_allocations());
    printf("PASS faults mount_reads=%llu view_reads=%llu failed_views=%u checks=%u failures=%u\n",
           (unsigned long long)mount_reads, (unsigned long long)view_reads, failed_views, checks, failures);
    return failures ? 1 : 0;
}

/* ---- rw (fx-bc-ntfsw) ----------------------------------------------
 * A writable disk with a qualified flush (fsync). --cut N: the N-th write
 * request and every later one fail (power loss); nothing after it reaches
 * the image. */
static uint64_t rw_cut, rw_writes;
static int rw_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf)
{
    struct disk *x = d->ctx; int e = blkdev_range(d, lba, n); if (e) return e;
    x->writes += n; rw_writes++;
    if (rw_cut && rw_writes >= rw_cut) return -FS_EIO;
    return pwrite(x->fd, buf, (size_t)n * 512, (off_t)(lba * 512)) == (ssize_t)n * 512 ? 0 : -FS_EIO;
}
static int rw_flush(struct blkdev *d)
{
    struct disk *x = d->ctx; x->flushes++;
    if (rw_cut && rw_writes >= rw_cut) return -FS_EIO;
    return fsync(x->fd) ? -FS_EIO : 0;
}
static bool rw_noflush;
static void rw_start(void)
{
    memset(&disk, 0, sizeof(disk));
    disk.fd = open(image_path, O_RDWR); if (disk.fd < 0) { perror(image_path); exit(2); }
    struct stat st; if (fstat(disk.fd, &st)) exit(2);
    disk.dev = (struct blkdev){ .read = disk_read, .write = rw_write, .flush = rw_flush,
        .capacity = (uint64_t)st.st_size / 512, .sector_size = 512,
        .write_cache_state = rw_noflush ? BLKDEV_CACHE_UNKNOWN : BLKDEV_CACHE_ENABLED, .ctx = &disk };
    storage = storage_get(); OK(storage_setup(storage, 0)); OK(storage_add_disk(storage, 1, &disk.dev));
}
/* Execute the exact writable helper used by f4:ntfs-ro through production
 * storage/VFS, with a real durable host disk under ASan/UBSan. */
#include "../../../src/kernel/probes/ntfs_media_mutations.h"
static void media_record(unsigned operation, int result)
{ printf("P\t%u\t%d\n",operation,result); }
static int mode_media(void)
{
    rw_start(); struct storage_ntfs *n=volume();
    printf("M\t%d\t%u\t%s\n",n->error,n->ro.writable,n->ro.ro_reason ? n->ro.ro_reason : "none");
    /* fx-ntfsbeta: GetVolumeInformation's flags and label of the mount. */
    if (!n->error) printf("V\t%x\t%s\n",(unsigned)n->ro.filesystem_flags,n->ro.volume_label);
    zero_writes();
    if (!n->error) {
        tables();
        if (n->ro.writable) {
            CHECK(ntfs_media_mutations(&table,n->drive,media_record));
            char path[FS_PATH_BYTES+3]; volume_path(path,"/CIUKIRW.DAT");
            struct fat_entry st; OK(vfs_stat(&table,path,&st));
            CHECK(st.attr==0x22 && !memcmp(&st.times,&ntfs_media_times,sizeof(st.times)));
            expect_file("/CIUKIRW.DAT",NTFS_MEDIA_PAYLOAD,sizeof(NTFS_MEDIA_PAYLOAD)-1);
            OK(storage_ntfs_unmount(storage,0));
            uint64_t writes=n->writes;
            CHECK(storage_ntfs_mount(storage,0)==(int)n->drive && n->ro.writable);
            expect_file("/CIUKIRW.DAT",NTFS_MEDIA_PAYLOAD,sizeof(NTFS_MEDIA_PAYLOAD)-1);
            CHECK(n->writes==writes); /* remount and read alone do not write */
        } else { mutations("/resident.txt"); zero_writes(); }
    }
    stop(); return failures ? 1 : 0;
}

static uint8_t rw_byte(uint64_t off, unsigned seed) { return (uint8_t)((off * 131 + seed) & 0xff); }
static int rw_put(const char *path, unsigned flags, uint64_t at, uint64_t bytes, unsigned seed, unsigned chunk)
{
    char p[FS_PATH_BYTES + 3]; volume_path(p, path);
    int h = vfs_open(&table, p, flags, VFS_DENY_NONE, 0); if (h < 0) return h;
    uint64_t pos; int e = vfs_seek(&table, h, (int64_t)at, VFS_SEEK_SET, &pos);
    uint8_t *buf = malloc(chunk);
    for (uint64_t done = 0; !e && done < bytes;) {
        size_t n = bytes - done < chunk ? (size_t)(bytes - done) : chunk, wrote = 0;
        for (size_t i = 0; i < n; i++) buf[i] = rw_byte(at + done + i, seed);
        e = vfs_write(&table, h, buf, n, &wrote); if (!e && wrote != n) e = -FS_EIO;
        done += wrote;
    }
    free(buf); int c = vfs_close(&table, h); return e ? e : c;
}
static void rw_manifest(const char *path)
{
    char p[FS_PATH_BYTES + 3]; volume_path(p, path); uint64_t size; char hex[65];
    int e = digest(p, &size, hex, 4096);
    printf("F\t%s\t%d\t%llu\t%s\n", path, e, (unsigned long long)size, hex);
}
static int mode_rw(const char *cut)
{
    rw_noflush = cut && !strcmp(cut, "noflush");
    rw_cut = cut && !rw_noflush ? strtoull(cut, 0, 10) : 0;
    rw_start(); struct storage_ntfs *n = volume();
    printf("M\t%d\t%s\t%d\t%s\n", n->error, n->ro.diagnostic ? n->ro.diagnostic : "", n->ro.writable,
           n->ro.ro_reason ? n->ro.ro_reason : "");
    if (n->error || !n->ro.writable) { stop(); return 3; }
    OK(vfs_table_init(&storage->vfs, &table, 2));
    char p[FS_PATH_BYTES + 3], q[FS_PATH_BYTES + 3]; int e;
    /* Directories, a long name, a chunked write through the shared cache. */
    e = vfs_mkdir(&table, volume_path(p, "/Program Files"), 0); printf("R\tmkdir\t%d\n", e);
    e = vfs_mkdir(&table, volume_path(p, "/Program Files/Game"), 0); printf("R\tmkdir2\t%d\n", e);
    /* fx-redsd: a writable NTFS volume reports an existing name (EEXIST,
     * CreateDirectory's ERROR_ALREADY_EXISTS), never EROFS. */
    e = vfs_mkdir(&table, volume_path(p, "/Program Files"), 0); printf("R\tmkdir_exists\t%d\n", e);
    e = rw_put("/Program Files/Game/Saved Game 01.sav", VFS_WRITE | VFS_CREATE, 0, 100000, 1, 517); printf("R\tcreate\t%d\n", e);
    e = rw_put("/Program Files/Game/Saved Game 01.sav", VFS_WRITE, 4000, 3000, 2, 4096); printf("R\toverwrite\t%d\n", e);
    /* Extension past the end leaves zeros; truncation by handle. */
    e = rw_put("/SPARSE.DAT", VFS_WRITE | VFS_CREATE, 50000, 10, 3, 512); printf("R\tgap\t%d\n", e);
    int h = vfs_open(&table, volume_path(p, "/Program Files/Game/Saved Game 01.sav"), VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0);
    e = h < 0 ? h : vfs_truncate(&table, h, 70000); printf("R\ttruncate\t%d\n", e);
    if (h >= 0) { struct fat_entry st; uint64_t pos; CHECK(!vfs_handle_stat(&table, h, &st, &pos) && st.size == 70000); vfs_close(&table, h); }
    /* Replace by an open with truncation, then a commit. */
    e = rw_put("/README.TXT", VFS_WRITE | VFS_CREATE, 0, 5000, 4, 1000); printf("R\treadme\t%d\n", e);
    e = rw_put("/README.TXT", VFS_WRITE | VFS_TRUNCATE, 0, 20, 5, 1000); printf("R\treplace\t%d\n", e);
    h = vfs_open(&table, volume_path(p, "/README.TXT"), VFS_READ, VFS_DENY_NONE, 0);
    e = h < 0 ? h : vfs_commit(&table, h); if (h >= 0) vfs_close(&table, h); printf("R\tcommit\t%d\n", e);
    /* Rename across directories, by its generated or stored alias too. */
    e = rw_put("/move me.txt", VFS_WRITE | VFS_CREATE, 0, 300, 6, 300); printf("R\tmovesrc\t%d\n", e);
    e = vfs_rename(&table, volume_path(p, "/move me.txt"), volume_path(q, "/Program Files/moved.txt")); printf("R\trename\t%d\n", e);
    e = vfs_rename(&table, volume_path(p, "/README.TXT"), volume_path(q, "/SPARSE.DAT")); printf("R\trename_exists\t%d\n", e);
    /* Attributes and times; a read-only file refuses deletion and writing. */
    e = vfs_attrib(&table, volume_path(p, "/Program Files/moved.txt"), FAT_ATTR_RO | FAT_ATTR_HIDDEN); printf("R\tattrib\t%d\n", e);
    e = vfs_delete(&table, p); printf("R\tdelete_ro\t%d\n", e);
    e = vfs_open(&table, p, VFS_WRITE, VFS_DENY_NONE, 0); printf("R\topen_ro\t%d\n", e < 0 ? e : 0); if (e >= 0) vfs_close(&table, e);
    struct fat_entry st; e = vfs_stat(&table, p, &st); printf("R\tstat_attr\t%d\t%u\n", e, st.attr & 0x27);
    struct fat_times times = { .create_date = (uint16_t)((2001 - 1980) << 9 | 8 << 5 | 24), .create_time = (uint16_t)(12 << 11),
        .access_date = (uint16_t)((2002 - 1980) << 9 | 1 << 5 | 2), .write_date = (uint16_t)((2003 - 1980) << 9 | 3 << 5 | 4),
        .write_time = (uint16_t)(5 << 11 | 6 << 5 | 7) };
    e = vfs_times(&table, volume_path(p, "/SPARSE.DAT"), &times); printf("R\ttimes\t%d\n", e);
    e = vfs_stat(&table, p, &st); printf("R\tstat_times\t%d\t%u\t%u\n", e, st.times.write_date, st.times.write_time);
    /* Delete, rmdir of a non-empty and of an empty directory. */
    e = rw_put("/doomed.bin", VFS_WRITE | VFS_CREATE, 0, 40000, 7, 4096); printf("R\tdoomed\t%d\n", e);
    e = vfs_delete(&table, volume_path(p, "/doomed.bin")); printf("R\tdelete\t%d\n", e);
    e = vfs_rmdir(&table, volume_path(p, "/Program Files")); printf("R\trmdir_full\t%d\n", e);
    e = vfs_mkdir(&table, volume_path(p, "/Empty"), 0); printf("R\tmkdir3\t%d\n", e);
    e = vfs_rmdir(&table, p); printf("R\trmdir\t%d\n", e);
    /* An open file is busy for delete and rename. */
    h = vfs_open(&table, volume_path(p, "/SPARSE.DAT"), VFS_READ, VFS_DENY_NONE, 0);
    e = vfs_delete(&table, p); printf("R\tdelete_open\t%d\n", e); if (h >= 0) vfs_close(&table, h);
    /* Searches see the new names, sizes and attributes. */
    struct vfs_find f; struct fat_entry fe; unsigned found = 0;
    for (e = vfs_find_first(&table, volume_path(p, "/Program Files/Game/*"), 0x37, &f, &fe); !e; e = vfs_find_next(&table, &f, &fe))
        if (!strcmp(fe.name, "Saved Game 01.sav") && fe.size == 70000) found++;
    printf("R\tfind\t%u\n", found);
    uint64_t free_bytes; uint32_t unit; e = vfs_free_space(&table, n->drive, &free_bytes, &unit);
    printf("R\tfree\t%d\t%d\t%u\n", e, free_bytes > 0, unit);
    e = vfs_flush_drive(&table, n->drive); printf("R\tflush\t%d\n", e);
    rw_manifest("/Program Files/Game/Saved Game 01.sav"); rw_manifest("/SPARSE.DAT"); rw_manifest("/README.TXT");
    rw_manifest("/Program Files/moved.txt");
    printf("C\twrites=%llu flushes=%llu requests=%llu checks=%u failures=%u\n", (unsigned long long)disk.writes,
           (unsigned long long)disk.flushes, (unsigned long long)rw_writes, checks, failures);
    stop(); return failures ? 1 : 0;
}

/* fx-ntfsbeta round 2: an EFS-encrypted file, a directory junction and a
 * file symbolic link (the caller's fixture: test_ntfs_write_paths.py
 * opaque_entries) through the VFS, the path of DOS INT 21h and the native
 * callers. Their names answer (stat, find) without opening them; the EFS
 * file's content does not (EOPNOTSUPP), while fx-ntfsreparse follows the
 * symbolic link (open_link 0) and the junction, whose "E:" target is not
 * mounted in this fixture (through_junction ENOTDIR, path not found); they are
 * renamed by name and deleted (the junction with rmdir, its target kept), as
 * Windows does without the key or the target. Fails on 1254b3c26 (every
 * name operation stopped at the entry). */
static int mode_opaque(void)
{
    rw_start(); struct storage_ntfs *n = volume();
    if (n->error || !n->ro.writable) { stop(); return 3; }
    OK(vfs_table_init(&storage->vfs, &table, 2));
    char p[FS_PATH_BYTES + 3], q[FS_PATH_BYTES + 3]; struct fat_entry st;
    CHECK(!vfs_stat(&table, volume_path(p, "/Opaque/secret.doc"), &st) && !(st.attr & FAT_ATTR_DIR));
    CHECK(!vfs_stat(&table, volume_path(p, "/Opaque/Junction"), &st) && (st.attr & FAT_ATTR_DIR));
    CHECK(!vfs_stat(&table, volume_path(p, "/Opaque/link.txt"), &st) && !(st.attr & FAT_ATTR_DIR));
    struct vfs_find f; struct fat_entry found;
    CHECK(!vfs_find_first(&table, volume_path(p, "/Opaque/*.*"), FAT_ATTR_DIR, &f, &found));
    int e = vfs_open(&table, volume_path(p, "/Opaque/secret.doc"), VFS_READ, VFS_DENY_NONE, 0);
    printf("O\topen_efs\t%d\n", e < 0 ? e : 0); if (e >= 0) vfs_close(&table, e);
    e = vfs_open(&table, volume_path(p, "/Opaque/link.txt"), VFS_READ, VFS_DENY_NONE, 0);
    printf("O\topen_link\t%d\n", e < 0 ? e : 0); if (e >= 0) vfs_close(&table, e);
    e = vfs_stat(&table, volume_path(p, "/Opaque/Junction/inside.txt"), &st); printf("O\tthrough_junction\t%d\n", e);
    e = vfs_rename(&table, volume_path(p, "/Opaque/secret.doc"), volume_path(q, "/Opaque/Target/Moved secret.doc")); printf("O\trename_efs\t%d\n", e);
    e = vfs_rename(&table, volume_path(p, "/Opaque/link.txt"), volume_path(q, "/Opaque/Renamed link.txt")); printf("O\trename_link\t%d\n", e);
    e = vfs_rename(&table, volume_path(p, "/Opaque/Junction"), volume_path(q, "/Opaque/Renamed Junction")); printf("O\trename_junction\t%d\n", e);
    e = vfs_rename(&table, volume_path(p, "/Opaque/Target/kept.txt"), volume_path(q, "/Opaque/Renamed link.txt")); printf("O\trename_onto_link\t%d\n", e);
    e = vfs_stat(&table, volume_path(p, "/Opaque/secret.doc"), &st); printf("O\told_name\t%d\n", e);
    e = vfs_delete(&table, volume_path(p, "/Opaque/Renamed Junction")); printf("O\tdelete_junction\t%d\n", e);
    e = vfs_delete(&table, volume_path(p, "/Opaque/Target/Moved secret.doc")); printf("O\tdelete_efs\t%d\n", e);
    e = vfs_delete(&table, volume_path(p, "/Opaque/Renamed link.txt")); printf("O\tdelete_link\t%d\n", e);
    e = vfs_rmdir(&table, volume_path(p, "/Opaque/Renamed Junction")); printf("O\trmdir_junction\t%d\n", e);
    e = vfs_stat(&table, volume_path(p, "/Opaque/Target/kept.txt"), &st); printf("O\ttarget\t%d\t%u\n", e, (unsigned)st.size);
    stop(); return failures ? 1 : 0;
}
/* fx-ntfsreparse: junctions and symbolic links followed by the legacy
 * tables (vfs.c: DOS INT 21h, Win16, the kernel), on a disk of two NTFS
 * partitions mounted by storage (D: the links, E: a hibernated volume,
 * read-only with its reason). The caller's fixture
 * (tests/host/test_ntfs_reparse.py) holds a junction on the same volume, one
 * to E:, one to E:'s volume GUID through D:'s mount manager database (E:'s
 * unique ID is the MBR signature and its partition offset, set by mount.c),
 * absolute and relative symbolic links, a loop, a chain of 63 junctions and
 * one of 64, a junction to an unmounted letter and one to an unknown GUID.
 * Each row prints the error and, for content, the size and SHA-256. Fails on
 * 25273361b: every link stopped the walk with EOPNOTSUPP (-95). */
static void reparse_read(const char *name, const char *path)
{
    char p[FS_PATH_BYTES + 3]; snprintf(p, sizeof(p), "D:%s", path);
    uint64_t size = 0; char hex[65] = "-"; int e = digest(p, &size, hex, 4096);
    printf("L\t%s\t%d\t%llu\t%s\n", name, e, (unsigned long long)(e ? 0 : size), e ? "-" : hex);
}
static int mode_reparse(void)
{
    rw_start();
    struct storage_ntfs *d = &storage->ntfs[0], *t = &storage->ntfs[1];
    printf("M\t%c\t%d\t%d\t%c\t%d\t%d\t%s\n", 'A' + d->drive, d->error, d->ro.writable, 'A' + t->drive, t->error,
           t->ro.writable, t->ro.ro_reason ? t->ro.ro_reason : "");
    if (d->error || !d->ro.writable || d->drive != 3 || t->drive != 4) { stop(); return 3; }
    OK(vfs_table_init(&storage->vfs, &table, 3));
    reparse_read("junction_same", "/Junction/kept.txt");
    reparse_read("junction_same_deep", "/Junction/Sub/deep.txt");
    reparse_read("junction_other", "/Other/far.txt");
    reparse_read("junction_guid", "/ByGuid/far.txt");
    reparse_read("guid_unknown", "/BadGuid/far.txt");
    reparse_read("unmounted", "/Gone/far.txt");
    reparse_read("symlink_absolute", "/abs.txt");
    reparse_read("symlink_relative", "/rel.txt");
    reparse_read("symlink_dotdot", "/Target/Sub/up.txt");
    reparse_read("symlink_dir", "/SubLink/deep.txt");
    reparse_read("loop", "/Loop1/far.txt");
    reparse_read("chain63", "/c01/kept.txt");
    reparse_read("chain64", "/c00/kept.txt");
    char p[FS_PATH_BYTES + 3], q[FS_PATH_BYTES + 3]; struct fat_entry st; int e;
    /* Name operations act on the link itself. */
    e = vfs_stat(&table, "D:/Junction", &st); printf("L\tstat_junction\t%d\t%u\n", e, e ? 0u : (unsigned)(st.attr & FAT_ATTR_DIR));
    e = vfs_stat(&table, "D:/abs.txt", &st); printf("L\tstat_symlink\t%d\t%u\n", e, e ? 0u : (unsigned)st.size);
    e = vfs_stat(&table, "D:/Junction/kept.txt", &st); printf("L\tstat_through\t%d\t%u\n", e, e ? 0u : (unsigned)st.size);
    /* A search through a junction lists its target. */
    struct vfs_find f; struct fat_entry fe; unsigned listed = 0;
    for (e = vfs_find_first(&table, "D:/Junction/*", 0x37, &f, &fe); !e; e = vfs_find_next(&table, &f, &fe))
        if (!strcmp(fe.name, "kept.txt") || !strcmp(fe.name, "Sub")) listed++;
    printf("L\tfind_through\t%u\n", listed);
    /* The current directory entered through a junction keeps its text; a
     * relative name continues there (and '..' returns beside the link). */
    e = vfs_chdir(&table, "D:/Junction/Sub"); printf("L\tchdir\t%d\n", e);
    uint64_t size = 0; char hex[65];
    e = digest("deep.txt", &size, hex, 4096); printf("L\tchdir_relative\t%d\t%llu\n", e, (unsigned long long)(e ? 0 : size));
    e = digest("../kept.txt", &size, hex, 4096); printf("L\tchdir_parent\t%d\t%llu\n", e, (unsigned long long)(e ? 0 : size));
    OK(vfs_chdir(&table, "D:/"));
    /* The target volume keeps its read-only state through a link. */
    e = vfs_open(&table, "D:/Other/new.txt", VFS_WRITE | VFS_CREATE, VFS_DENY_NONE, 0);
    printf("L\tcreate_readonly_target\t%d\n", e < 0 ? e : 0); if (e >= 0) vfs_close(&table, e);
    e = vfs_mkdir(&table, "D:/Other/New Folder", 0); printf("L\tmkdir_readonly_target\t%d\n", e);
    /* A writable target through a junction: create and delete there. */
    e = rw_put("/Junction/made.txt", VFS_WRITE | VFS_CREATE, 0, 900, 8, 512); printf("L\tcreate_through\t%d\n", e);
    e = vfs_stat(&table, "D:/Target/made.txt", &st); printf("L\tcreated_in_target\t%d\t%u\n", e, e ? 0u : (unsigned)st.size);
    e = vfs_delete(&table, "D:/Junction/made.txt"); printf("L\tdelete_through\t%d\n", e);
    /* Rename and delete of the links never touch their targets. */
    e = vfs_rename(&table, volume_path(p, "/rel.txt"), volume_path(q, "/renamed.txt")); printf("L\trename_symlink\t%d\n", e);
    e = vfs_rename(&table, volume_path(p, "/Junction"), volume_path(q, "/Renamed Junction")); printf("L\trename_junction\t%d\n", e);
    reparse_read("renamed_symlink", "/renamed.txt");
    reparse_read("renamed_junction", "/Renamed Junction/kept.txt");
    e = vfs_delete(&table, "D:/renamed.txt"); printf("L\tdelete_symlink\t%d\n", e);
    e = vfs_delete(&table, "D:/abs.txt"); printf("L\tdelete_absolute\t%d\n", e);
    e = vfs_rmdir(&table, "D:/Renamed Junction"); printf("L\trmdir_junction\t%d\n", e);
    e = vfs_rmdir(&table, "D:/Other"); printf("L\trmdir_other\t%d\n", e);
    reparse_read("target_kept", "/Target/kept.txt");
    reparse_read("target_deep", "/Target/Sub/deep.txt");
    e = vfs_stat(&table, "E:/Data/far.txt", &st); printf("L\tother_kept\t%d\t%u\n", e, e ? 0u : (unsigned)st.size);
    stop(); return failures ? 1 : 0;
}
/* Round 3: 2048 appends of 512 bytes (1 MiB) through the VFS, as a DOS
 * program writes a file; device flushes and write requests are counted. */
static int mode_appends(void)
{
    rw_start(); struct storage_ntfs *n = volume();
    if (n->error || !n->ro.writable) { stop(); return 3; }
    OK(vfs_table_init(&storage->vfs, &table, 2));
    char p[FS_PATH_BYTES + 3]; volume_path(p, "/APPEND.LOG");
    int h = vfs_open(&table, p, VFS_WRITE | VFS_CREATE, VFS_DENY_NONE, 0); CHECK(h >= 0);
    uint64_t flushes = disk.flushes, writes = disk.writes; uint8_t buf[512];
    for (unsigned i = 0; i < 2048 && h >= 0; i++) {
        for (unsigned k = 0; k < sizeof(buf); k++) buf[k] = rw_byte((uint64_t)i * 512 + k, 9);
        size_t done; CHECK(!vfs_write(&table, h, buf, sizeof(buf), &done) && done == sizeof(buf));
    }
    if (h >= 0) CHECK(!vfs_close(&table, h));
    printf("A\tflushes=%llu sectors=%llu\n", (unsigned long long)(disk.flushes - flushes), (unsigned long long)(disk.writes - writes));
    stop(); return failures ? 1 : 0;
}

/* ---- fx-usbstick round 2: a 10,000-entry directory --------------------
 * LIST holds the names ntfs-3g wrote into /many, one per line ("A\tname\t
 * DOSNAME" for the ones it gave a stored DOS name). Mode bigdir (read-only
 * disk): every name listed exactly once by fs_ro_next in byte order, unique
 * aliases, the stored DOS names kept, the long-name and DOS searches count
 * them all, the first/middle/last name and alias resolve. Mode bigdir-rw
 * (writable copy): a listing continues while files are created and removed
 * through the VFS; the caller reads the result back with ntfsls. */
struct big_name { char *name, *dos; };
static struct big_name *big; static unsigned big_count;
static int big_cmp(const void *a, const void *b) { return strcmp(((const struct big_name *)a)->name, ((const struct big_name *)b)->name); }
static void big_load(const char *list)
{
    FILE *f = fopen(list, "r"); if (!f) { perror(list); exit(2); }
    char line[1024]; unsigned cap = 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0; if (!line[0]) continue;
        if (big_count == cap) { cap = cap ? cap * 2 : 1024; big = realloc(big, cap * sizeof(*big)); if (!big) exit(2); }
        char *tab = strchr(line, '\t');
        if (line[0] == 'A' && tab) { char *name = tab + 1, *dos = strchr(name, '\t'); if (!dos) exit(2); *dos++ = 0;
            big[big_count].name = strdup(name); big[big_count].dos = strdup(dos); }
        else { big[big_count].name = strdup(line); big[big_count].dos = 0; }
        big_count++;
    }
    fclose(f); qsort(big, big_count, sizeof(*big), big_cmp);
}
static int big_text_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int big_find(const char *name)
{
    struct big_name key = { (char *)name, 0 };
    struct big_name *hit = bsearch(&key, big, big_count, sizeof(*big), big_cmp);
    return hit ? (int)(hit - big) : -1;
}
static uint64_t big_directory(void)
{
    struct fs_ro_node root, many; OK(volume()->ro.ops->root(&volume()->ro, &root));
    OK(fs_ro_lookup(&volume()->ro, root.id, "many", &many)); CHECK(many.attr & FS_RO_DIRECTORY);
    return many.id;
}
static int mode_bigdir(const char *list)
{
    big_load(list); start(); struct storage_ntfs *n = volume();
    if (n->error) { fprintf(stderr, "mount refused %d %s\n", n->error, n->ro.diagnostic); stop(); return 1; }
    OK(vfs_table_init(&storage->vfs, &table, 2)); /* not a normalized f4 fixture: no fixed serial */
    uint64_t dir = big_directory();
    unsigned *seen = calloc(big_count, sizeof(unsigned)); char **aliases = calloc(big_count + 1, sizeof(char *));
    uint32_t cursor = 0; struct fs_ro_node e; unsigned k = 0, dos_kept = 0, other = 0; int r; char prev[FS_NAME_BYTES] = "";
    while (!(r = fs_ro_next(&n->ro, dir, &cursor, &e))) {
        int i = big_find(e.name);
        if (i < 0) { other++; continue; }
        seen[i]++; CHECK(strcmp(prev, e.name) < 0); snprintf(prev, sizeof(prev), "%s", e.name);
        if (k < big_count) aliases[k++] = strdup(e.alias);
        if (big[i].dos) { dos_kept += !strcmp(e.alias, big[i].dos); }
    }
    if (r != -FS_ENOENT) printf("B\tlisting ended with %d after %u names\n", r, k);
    CHECK(r == -FS_ENOENT && !other);
    unsigned once = 0, dos = 0; for (unsigned i = 0; i < big_count; i++) { once += seen[i] == 1; dos += big[i].dos != 0; }
    CHECK(once == big_count && k == big_count && dos_kept == dos);
    qsort(aliases, k, sizeof(char *), big_text_cmp);
    unsigned dup = 0; for (unsigned i = 1; i < k; i++) dup += !strcmp(aliases[i - 1], aliases[i]);
    for (unsigned i = 0; i < k; i++) free(aliases[i]);
    CHECK(!dup);
    printf("B\tlisted=%u once=%u dos_kept=%u/%u unique_aliases=%u\n", k, once, dos_kept, dos, k - dup);
    CHECK(count_find("/many/*.*", 0x37) == big_count);
    CHECK(count_find("/many/*.*", 0x37 | VFS_FIND_DOS) == big_count);
    char p[FS_PATH_BYTES + 3], q[FS_PATH_BYTES + 3]; struct fat_entry st, by_alias;
    unsigned probes[3] = { 0, big_count / 2, big_count - 1 };
    for (unsigned j = 0; j < 3; j++) {
        snprintf(q, sizeof(q), "/many/%s", big[probes[j]].name);
        CHECK(!vfs_stat(&table, volume_path(p, q), &st) && !strcmp(st.name, big[probes[j]].name));
        snprintf(q, sizeof(q), "/many/%s", st.alias);
        CHECK(!vfs_stat(&table, volume_path(p, q), &by_alias) && !strcmp(by_alias.name, st.name));
        printf("B\tlookup %s alias %s\n", st.name, st.alias);
    }
    expect_file("/many/DSC00000.JPG", "entry 00000\n", 12);
    zero_writes(); free(seen); free(aliases);
    stop(); printf("PASS bigdir checks=%u failures=%u\n", checks, failures);
    return failures ? 1 : 0;
}
static int mode_bigdir_rw(const char *list)
{
    big_load(list); rw_start(); struct storage_ntfs *n = volume();
    if (n->error || !n->ro.writable) { stop(); return 3; }
    OK(vfs_table_init(&storage->vfs, &table, 2)); uint64_t dir = big_directory();
    unsigned *seen = calloc(big_count, sizeof(unsigned)); uint32_t cursor = 0; struct fs_ro_node e;
    char p[FS_PATH_BYTES + 3], q[FS_PATH_BYTES + 3]; int r;
    /* Creations and removals ahead of the cursor: every name exactly once. */
    for (unsigned k = 0; k < 4000; k++) { OK(fs_ro_next(&n->ro, dir, &cursor, &e)); int i = big_find(e.name); CHECK(i >= 0); if (i >= 0) seen[i]++; }
    for (unsigned k = 0; k < 50; k++) {
        snprintf(q, sizeof(q), "/many/zz new %02u.txt", k);
        int h = vfs_open(&table, volume_path(p, q), VFS_WRITE | VFS_CREATE, VFS_DENY_NONE, 0); CHECK(h >= 0); if (h >= 0) OK(vfs_close(&table, h));
        if (h < 0 && !k) printf("W\tcreate in the big folder failed with %d\n", h);
        snprintf(q, sizeof(q), "/many/%s", big[6000 + k].name); OK(vfs_delete(&table, volume_path(p, q)));
    }
    unsigned added = 0, removed = 0;
    while (!(r = fs_ro_next(&n->ro, dir, &cursor, &e))) {
        if (!strncmp(e.name, "zz new ", 7)) { added++; continue; }
        int i = big_find(e.name); CHECK(i >= 0); if (i < 0) continue;
        seen[i]++; removed += i >= 6000 && i < 6050;
    }
    unsigned once = 0, twice = 0; for (unsigned i = 0; i < big_count; i++) { once += seen[i] == 1; twice += seen[i] > 1; }
    CHECK(r == -FS_ENOENT && added == 50 && !removed && once == big_count - 50 && !twice);
    printf("W\tahead once=%u added=%u removed_listed=%u\n", once, added, removed);
    /* Removals behind the cursor shift the rebuilt view (today's index
     * cursor): no error and no name twice. */
    memset(seen, 0, big_count * sizeof(unsigned)); cursor = 0;
    for (unsigned k = 0; k < 3000; k++) { OK(fs_ro_next(&n->ro, dir, &cursor, &e)); int i = big_find(e.name); if (i >= 0) seen[i]++; }
    for (unsigned k = 0; k < 50; k++) { snprintf(q, sizeof(q), "/many/%s", big[100 + k].name); OK(vfs_delete(&table, volume_path(p, q))); }
    while (!(r = fs_ro_next(&n->ro, dir, &cursor, &e))) { int i = big_find(e.name); if (i >= 0) seen[i]++; }
    twice = 0; for (unsigned i = 0; i < big_count; i++) twice += seen[i] > 1;
    CHECK(r == -FS_ENOENT && !twice);
    unsigned total = 0; cursor = 0; while (!fs_ro_next(&n->ro, dir, &cursor, &e)) total++;
    CHECK(total == big_count - 100 + 50);
    printf("W\tbehind twice=%u total=%u\n", twice, total);
    OK(vfs_flush_drive(&table, n->drive)); free(seen);
    stop(); printf("PASS bigdir-rw checks=%u failures=%u\n", checks, failures);
    return failures ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: test_ntfs image tree|behavior kind|refusal|lifecycle|faults\n"); return 2; }
    image_path = argv[1];
    if (!strcmp(argv[2], "tree")) return mode_tree();
    if (!strcmp(argv[2], "behavior") && argc == 4) return mode_behavior(argv[3]);
    if (!strcmp(argv[2], "refusal")) return mode_refusal();
    if (!strcmp(argv[2], "lifecycle")) return mode_lifecycle();
    if (!strcmp(argv[2], "faults")) return mode_faults();
    if (!strcmp(argv[2], "media")) return mode_media();
    if (!strcmp(argv[2], "rw")) return mode_rw(argc == 4 ? argv[3] : 0);
    if (!strcmp(argv[2], "appends")) return mode_appends();
    if (!strcmp(argv[2], "opaque")) return mode_opaque();
    if (!strcmp(argv[2], "reparse")) return mode_reparse();
    if (!strcmp(argv[2], "bigdir") && argc == 4) return mode_bigdir(argv[3]);
    if (!strcmp(argv[2], "bigdir-rw") && argc == 4) return mode_bigdir_rw(argv[3]);
    return 2;
}
