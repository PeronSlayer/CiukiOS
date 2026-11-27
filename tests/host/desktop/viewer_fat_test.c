/* Viewer publication through production native FAT32. The sparse block device
 * and libc-to-FAT adapter are faked; no image or guest build.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "viewer.h"
#define main mount_budget_fixture_main
#include "../fs/test_mount_budget.c"
#undef main
#include <errno.h>

static struct media media;
static struct fat_volume volume;
static struct block_cache cache;
enum { NORMAL, BACKUP_RENAME, PUBLISH_RENAME, BACKUP_REMOVE, LATE_REMOVE, LATE_PUBLISH, LATE_BACKUP };
static int fault;
static bool unlinked, failed_write;
static unsigned rename_calls, remove_calls, replacements;
static const char original[] = "original destination must retain its name and bytes";
static uint8_t encoded[16384];
static size_t encoded_size;
static char mirror_backup[1024];
static char stage_path[1024];
static unsigned creates;

static const char *base(const char *path)
{ const char *p = strrchr(path, '/'); return p ? p + 1 : path; }

static int failing_write(struct blkdev *dev, uint64_t lba, uint32_t n, const void *bytes)
{
    if (unlinked) { failed_write = true; return -FS_EIO; }
    return write_blocks(dev, lba, n, bytes);
}

static void publication(void *ctx, uint64_t group, enum fat_publication_stage stage, char event, int error)
{
    (void)ctx; (void)group; (void)error;
    /* A real, durable short-entry deletion precedes the persistent EIO. */
    if (stage == FAT_P_DELETE && event == 'B') unlinked = true;
}

static void arm(void)
{
    volume.publication_observer = publication;
    media.dev.write = failing_write;
}

int __real_mkstemp(char *);
int __wrap_mkstemp(char *path)
{
    int fd = __real_mkstemp(path);
    if (++creates == 1 && fd >= 0) snprintf(stage_path, sizeof(stage_path), "%s", path);
    return fd;
}

static void import_stage(void)
{
    FILE *f = fopen(stage_path, "rb"); assert(f);
    encoded_size = fread(encoded, 1, sizeof(encoded), f);
    assert(encoded_size && encoded_size < sizeof(encoded) && !ferror(f));
    assert(!fclose(f));
    struct fat_entry stage; size_t done;
    assert(!fat_create(&volume, 0, base(stage_path), FAT_ATTR_ARCHIVE, &stage));
    assert(!fat_write(&volume, &stage, 0, encoded, encoded_size, &done) && done == encoded_size);
    assert(!fat_commit(&volume));
}

int __real_rename(const char *, const char *);
int __wrap_rename(const char *from, const char *to)
{
    rename_calls++;
    /* Match the real ordering: encoded stage is durable before the original
     * is moved to its backup, even when that first rename is injected to fail. */
    if (rename_calls == 1) import_stage();
    if (strstr(base(to), ".bak.")) snprintf(mirror_backup, sizeof(mirror_backup), "%s", to);
    if ((fault == BACKUP_RENAME && rename_calls == 1) ||
        (fault == PUBLISH_RENAME && rename_calls == 2)) { errno = EACCES; return -1; }
    struct fat_entry source, dest;
    int e = fat_lookup(&volume, 0, base(from), &source);
    if (e) { errno = -e; return -1; }
    e = fat_lookup(&volume, 0, base(to), &dest);
    assert(!e || e == -FS_ENOENT);
    if (!e) {
        /* Retain the original regression: old single-rename publication hits
         * a persistent device failure after deleting the destination. */
        replacements++;
        arm();
    }
    if (fault == LATE_PUBLISH && rename_calls == 2) arm();
    if (fault == LATE_BACKUP && rename_calls == 1) arm();
    e = fat_rename_replace(&volume, &source, e ? NULL : &dest, 0, base(to), false);
    if (!e) e = fat_commit(&volume);
    if (e) { errno = -e; return -1; }
    return __real_rename(from, to);
}

int __real_remove(const char *);
int __wrap_remove(const char *path)
{
    if (strstr(base(path), ".bak.")) {
        remove_calls++;
        if (fault == BACKUP_REMOVE && remove_calls == 2) { errno = EACCES; return -1; }
        if (fault == LATE_REMOVE && remove_calls == 2) arm();
    }
    struct fat_entry file;
    int e = fat_lookup(&volume, 0, base(path), &file);
    if (!e) {
        e = fat_remove(&volume, &file, false);
        if (!e) e = fat_commit(&volume);
        if (e) { errno = -e; return -1; }
    } else assert(e == -FS_ENOENT);
    return __real_remove(path);
}

static void expect(const char *name, const void *want, size_t length)
{
    struct fat_entry file; uint8_t bytes[sizeof(encoded)]; size_t done;
    assert(!fat_lookup(&volume, 0, name, &file));
    assert(file.size == length);
    assert(!fat_read(&volume, &file, 0, bytes, sizeof(bytes), &done));
    assert(done == length && !memcmp(bytes, want, length));
}

static void run(const char *path, int injected)
{
    fault = injected;
    unlinked = failed_write = false;
    rename_calls = remove_calls = replacements = 0;
    creates = 0;
    mirror_backup[0] = 0;
    init(&media, 1, 8);
    assert(!cache_init(&cache, 65536));
    assert(!fat_mount(&volume, &cache, &media.dev, 0, media.dev.capacity, true));
    struct fat_entry dest; size_t done;
    assert(!fat_create(&volume, 0, base(path), FAT_ATTR_ARCHIVE, &dest));
    assert(!fat_write(&volume, &dest, 0, original, sizeof(original), &done) && done == sizeof(original));
    assert(!fat_commit(&volume));
    FILE *f = fopen(path, "wb"); assert(f);
    assert(fwrite(original, 1, sizeof(original), f) == sizeof(original) && !fclose(f));
    uint32_t pixels[] = {0xff0000, 0x00ff00, 0x0000ff, 0xffffff, 0x112233, 0xaabbcc};
    struct viewer_image image = {.width=2, .height=3};
    image.pixels = malloc(sizeof(pixels)); assert(image.pixels);
    memcpy(image.pixels, pixels, sizeof(pixels));
    assert(!viewer_rotate(&image, 1));
    uint32_t rotated[6]; memcpy(rotated, image.pixels, sizeof(rotated));
    int error = viewer_export(&image, path, VIEWER_PNG, 90);
    assert(image.width == 3 && image.height == 2 && !memcmp(rotated, image.pixels, sizeof(rotated)));
    assert(!replacements); /* Every rename targets an absent native name. */
    if (fault == NORMAL || fault == LATE_REMOVE) {
        assert(fault == NORMAL ? !error : error < 0);
        expect(base(path), encoded, encoded_size);
        if (fault == LATE_REMOVE) assert(unlinked && failed_write && volume.readonly);
    } else if (fault == LATE_PUBLISH || fault == LATE_BACKUP) {
        /* Qualification boundary, invoked separately: native write revocation
         * makes application rollback impossible. Keep the name assertion red. */
        assert(error < 0 && unlinked && failed_write && volume.readonly);
        if (fault == LATE_PUBLISH) expect(base(mirror_backup), original, sizeof(original));
        else expect(base(stage_path), encoded, encoded_size);
        fprintf(stderr, "native late %s: durable deletion, persistent EIO, readonly=%d; rollback could not restore destination\n",
                fault == LATE_PUBLISH ? "publication" : "backup rename", volume.readonly);
        expect(base(path), original, sizeof(original));
    } else {
        assert(error < 0);
        expect(base(path), original, sizeof(original));
    }
    viewer_free(&image);
    cache_destroy(&cache);
    assert(!blk_request_pool_host_cleanup() && !fs_host_contig_live);
    /* A native late error can leave the host adapter mirror stale. Native
     * assertions above, not these mirror files, are the storage evidence. */
    if (*mirror_backup) (void)__real_remove(mirror_backup);
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    if (argc == 3) run(argv[1], !strcmp(argv[2], "backup") ? LATE_BACKUP : LATE_PUBLISH);
    else for (int fault = NORMAL; fault <= LATE_REMOVE; fault++) run(argv[1], fault);
    puts("PASS native FAT Viewer: recoverable faults retain original; late backup deletion retains complete new file");
    return 0;
}
