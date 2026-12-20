/* fx-ntfslog: the production mount path of an unclean NTFS volume.
 * Disk image (MBR, type 07h) -> storage_add_disk (a writable host disk with
 * a durable flush) -> shared block cache -> ntfs_fs.c, which replays the
 * $LogFile (src/kernel/fs/ntfs_fslog.c) when the read-write mount reports
 * recovery-required -> ntfs_ro -> VFS. Prints, after the first mount,
 *   M <error> <writable> <reason> <sectors written> <flushes>
 * and, when the volume is writable, writes /REPLAYED.TXT, unmounts, mounts
 * again (no replay: the log is clean) and reads the file back:
 *   R <error> <writable> <reason> <sectors written by the remount> <file ok>
 * The caller checks the image with tests/host/ntfs_chkdsk.py and ntfs-3g.
 * Built by tests/host/test_ntfs_fslog.py with the sources of
 * tests/host/test_ntfs_vfs.py.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "../boot_buffers_fixture.h"
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

struct ciuki_boot_info g_boot;
void klog(const char *fmt, ...) { (void)fmt; }

struct disk { struct blkdev dev; int fd; uint64_t writes, flushes; };
static struct disk disk;
static struct storage *storage;
static struct vfs_table table;
static const char payload[] = "fx-ntfslog: written after the replay\r\n";

static int disk_read(struct blkdev *d, uint64_t lba, uint32_t n, void *buf)
{
    struct disk *x = d->ctx; int e = blkdev_range(d, lba, n); if (e) return e;
    return pread(x->fd, buf, (size_t)n * 512, (off_t)(lba * 512)) == (ssize_t)n * 512 ? 0 : -FS_EIO;
}
static int disk_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf)
{
    struct disk *x = d->ctx; int e = blkdev_range(d, lba, n); if (e) return e;
    x->writes += n;
    return pwrite(x->fd, buf, (size_t)n * 512, (off_t)(lba * 512)) == (ssize_t)n * 512 ? 0 : -FS_EIO;
}
static int disk_flush(struct blkdev *d) { struct disk *x = d->ctx; x->flushes++; return fsync(x->fd) ? -FS_EIO : 0; }

static const char *path(char out[FS_PATH_BYTES + 3], const char *p)
{ snprintf(out, FS_PATH_BYTES + 3, "%c:%s", 'A' + storage->ntfs[0].drive, p); return out; }

static int write_file(void)
{
    char p[FS_PATH_BYTES + 3]; size_t done = 0;
    int h = vfs_open(&table, path(p, "/REPLAYED.TXT"), VFS_WRITE | VFS_CREATE, VFS_DENY_NONE, 0);
    if (h < 0) return h;
    int e = vfs_write(&table, h, payload, sizeof(payload) - 1, &done);
    int c = vfs_close(&table, h);
    if (!e && done != sizeof(payload) - 1) e = -FS_EIO;
    if (!e) e = c;
    if (!e) e = vfs_flush_drive(&table, storage->ntfs[0].drive);
    return e;
}
static int file_ok(void)
{
    char p[FS_PATH_BYTES + 3], buf[sizeof(payload) + 16]; size_t got = 0;
    int h = vfs_open(&table, path(p, "/REPLAYED.TXT"), VFS_READ, VFS_DENY_NONE, 0);
    if (h < 0) return 0;
    int e = vfs_read(&table, h, buf, sizeof(buf), &got); vfs_close(&table, h);
    return !e && got == sizeof(payload) - 1 && !memcmp(buf, payload, got);
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: ntfs_fslog_mount disk.img\n"); return 2; }
    disk.fd = open(argv[1], O_RDWR); if (disk.fd < 0) { perror(argv[1]); return 2; }
    struct stat st; if (fstat(disk.fd, &st)) return 2;
    disk.dev = (struct blkdev){ .read = disk_read, .write = disk_write, .flush = disk_flush,
        .capacity = (uint64_t)st.st_size / 512, .sector_size = 512,
        .write_cache_state = BLKDEV_CACHE_ENABLED, .ctx = &disk };
    storage = storage_get();
    if (storage_setup(storage, 0) || storage_add_disk(storage, 1, &disk.dev)) { fprintf(stderr, "storage setup failed\n"); return 2; }
    struct storage_ntfs *n = &storage->ntfs[0];
    printf("M\t%d\t%u\t%s\t%llu\t%llu\n", n->error, n->ro.writable, n->ro.ro_reason ? n->ro.ro_reason : "none",
           (unsigned long long)disk.writes, (unsigned long long)disk.flushes);
    int rc = 0;
    if (!n->error && n->ro.writable) {
        if (vfs_table_init(&storage->vfs, &table, 2)) { fprintf(stderr, "vfs table failed\n"); return 2; }
        int e = write_file();
        printf("W\t%d\n", e); if (e) rc = 1;
        e = storage_ntfs_unmount(storage, 0); if (e) rc = 1;
        uint64_t before = disk.writes;
        int d = storage_ntfs_mount(storage, 0);
        printf("R\t%d\t%u\t%s\t%llu\t%d\n", d < 0 ? d : n->error, n->ro.writable, n->ro.ro_reason ? n->ro.ro_reason : "none",
               (unsigned long long)(disk.writes - before), file_ok());
        vfs_table_destroy(&table);
    }
    storage_destroy(storage); close(disk.fd);
    return rc;
}
