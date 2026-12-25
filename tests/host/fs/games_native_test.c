/* Games-only logical paths on a native Base: production boot probe and VFS.
 * argv: image, followed by (logical path, physical path, expected host file).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fake.h"
#include "vfs.h"
#include "native_namespace.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

static struct fake disk;
static struct block_cache cache;
static struct fat_volume volume;
static struct vfs vfs;
static struct vfs_table table;

static void check_file(const char *logical, const char *physical, const char *expected)
{
    char path[FS_PATH_BYTES], target[FS_PATH_BYTES];
    CHECK(snprintf(path, sizeof(path), "C:%s", logical) < (int)sizeof(path));
    CHECK(snprintf(target, sizeof(target), "C:%s", physical) < (int)sizeof(target));
    struct fat_entry logical_entry, physical_entry;
    CHECK(!vfs_stat(&table, path, &logical_entry));
    CHECK(!vfs_stat(&table, target, &physical_entry));
    CHECK(logical_entry.first == physical_entry.first);
    CHECK(logical_entry.parent == physical_entry.parent);
    CHECK(logical_entry.index == physical_entry.index);
    int fd = vfs_open(&table, path, VFS_READ, VFS_DENY_NONE, 0);
    CHECK(fd >= 0);
    FILE *source = fopen(expected, "rb");
    CHECK(source);
    for (;;) {
        unsigned char actual[512], wanted[512];
        size_t n = 0;
        CHECK(!vfs_read(&table, fd, actual, sizeof(actual), &n));
        CHECK(n <= sizeof(actual));
        CHECK(fread(wanted, 1, n, source) == n);
        CHECK(!memcmp(actual, wanted, n));
        if (!n) break;
    }
    CHECK(fgetc(source) == EOF && !ferror(source));
    CHECK(!fclose(source));
    CHECK(!vfs_close(&table, fd));
}

int main(int argc, char **argv)
{
    CHECK(argc >= 5 && (argc - 2) % 3 == 0);
    CHECK(!fake_open(&disk, argv[1]));
    CHECK(!cache_init(&cache, 0));
    vfs_init(&vfs);
    CHECK(disk.dev.capacity > 2048);
    CHECK(!fat_mount(&volume, &cache, &disk.dev, 2048, disk.dev.capacity - 2048, true));
    CHECK(!vfs_attach(&vfs, 2, &volume));
    CHECK(native_layout_probe(&vfs, 2) == 1 && native_layout_active());
    CHECK(!vfs_table_init(&vfs, &table, 2));
    for (int i = 2; i < argc; i += 3)
        check_file(argv[i], argv[i + 1], argv[i + 2]);
    vfs_table_destroy(&table);
    native_layout_release(&vfs);
    CHECK(!native_layout_active());
    CHECK(!vfs_detach(&vfs, 2));
    vfs_destroy(&vfs);
    cache_destroy(&cache);
    fake_close(&disk);
    puts("Games native: logical shortcuts and notices reach their physical files PASS");
    return 0;
}
