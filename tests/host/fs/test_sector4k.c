/* fx-usbstick round 2 (I1): USB disks with 4 KiB logical blocks, as Linux
 * v6.12 handles them (sd_read_capacity, block/partitions/msdos.c and efi.c,
 * fs/fat/inode.c fat_fill_super, fs/exfat/super.c exfat_calibrate_blocksize,
 * fs/ntfs3/super.c ntfs_init_from_boot). The device keeps 512-byte
 * addressing (struct blkdev: sector_size 512, capacity in 512-byte units)
 * and reports logical_block_size 4096; the partition tables count logical
 * blocks; a file system whose sector is smaller than the logical block is
 * refused (FAT, exFAT) or, for NTFS, whose cluster is.
 * Images (sector4k_run.sh): partition tables by sfdisk --sector-size 4096,
 * file systems by mkfs.fat -S, mkfs.exfat -s and mkntfs -s, test files by
 * mcopy and ntfscp; after the writes here, fsck.fat -n, fsck.exfat -n and
 * ntfs-3g's ntfscat check the partitions. Usage: test_sector4k DIR
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
#include "fat.h"
#include "partition.h"
#include "fake.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

static unsigned checks, failures;
static const char *dir;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "SECTOR4K line %d: %s\n", __LINE__, #x); failures++; } } while (0)
#define MUST(x) do { checks++; if (!(x)) { fprintf(stderr, "SECTOR4K fatal line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static const char hello[] = "hello from a 4 KiB-sector medium\n";
static const char written[] = "written by CiukiOS on a 4 KiB-block device\n";
void klog(const char *fmt, ...)
{
    if (!getenv("SECTOR4K_LOG")) return;
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr);
}
void klog_periodic(const char *fmt, ...) __attribute__((alias("klog")));
void klog_diag(const char *fmt, ...) { (void)fmt; }
static char *path(const char *name)
{
    static char p[4][512]; static unsigned n;
    char *r = p[n++ & 3]; snprintf(r, 512, "%s/%s", dir, name); return r;
}
static int sh(const char *cmd)
{
    int r = system(cmd);
    return WIFEXITED(r) ? WEXITSTATUS(r) : 255;
}
/* The bytes written below: a text head, then a pattern; 3 blocks + 123. */
static char big[3 * 4096 + 123];
static void fill_big(void)
{
    for (size_t i = 0; i < sizeof(big); i++) big[i] = (char)('a' + i % 26);
    memcpy(big, written, sizeof(written) - 1);
}
static void write_expected(void)
{
    FILE *x = fopen(path("expected.bin"), "wb");
    MUST(x && fwrite(big, 1, sizeof(big), x) == sizeof(big)); fclose(x);
}
/* Partition rows written by the runner from `sfdisk --sector-size 4096
 * --dump`: start and size in 4096-byte blocks, and the file system. */
struct row { uint64_t start, size; char fs[16]; };
static unsigned rows(const char *name, struct row *out, unsigned max)
{
    FILE *f = fopen(path(name), "r"); MUST(f);
    unsigned n = 0;
    while (n < max && fscanf(f, "%llu %llu %15s", (unsigned long long *)&out[n].start,
                             (unsigned long long *)&out[n].size, out[n].fs) == 3) n++;
    fclose(f);
    return n;
}
static void open4k(struct fake *f, const char *image, uint32_t lbs)
{
    MUST(!fake_open(f, path(image)));
    f->assert_io_unlocked = false;
    f->dev.logical_block_size = lbs;
}
/* dd the partition out (512-byte units) and run a checker on it. */
static int check_part(const char *image, uint64_t start, uint64_t count, const char *tool)
{
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "dd if='%s' of='%s' bs=512 skip=%llu count=%llu status=none && %s '%s' >'%s.log' 2>&1",
             path(image), path("part.bin"), (unsigned long long)start, (unsigned long long)count, tool,
             path("part.bin"), path("part.bin"));
    int r = sh(cmd);
    if (r) { snprintf(cmd, sizeof(cmd), "cat '%s.log' >&2", path("part.bin")); sh(cmd); }
    return r;
}

/* ---- FAT (fat.c): logical sectors scaled to 512-byte units --------------- */
static void fat_case(const char *image, uint64_t start, uint64_t count, uint32_t lbs, bool expect_mount, bool sector4k)
{
    struct fake f; open4k(&f, image, lbs);
    struct block_cache c; MUST(!cache_init(&c, 4u << 20));
    struct fat_volume v; int e = fat_mount(&v, &c, &f.dev, start, count, true);
    if (!expect_mount) {
        CHECK(e == -FS_EINVAL && v.diagnostic && !strcmp(v.diagnostic, "BPB sector size below the device's logical block"));
        cache_destroy(&c); fake_close(&f); return;
    }
    if (e) fprintf(stderr, "fat mount %s at %llu: %d (%s)\n", image, (unsigned long long)start, e, v.diagnostic ? v.diagnostic : "");
    MUST(!e && !v.readonly);
    /* A 4096-byte BPB sector is eight 512-byte units everywhere. */
    if (sector4k) CHECK(v.spc % 8 == 0 && v.reserved % 8 == 0 && v.fat_sectors % 8 == 0 && v.data_sector % 8 == 0);
    struct fat_entry h; CHECK(!fat_lookup(&v, v.root, "HELLO.TXT", &h));
    char text[128] = {0}; size_t n = 0;
    CHECK(!fat_read(&v, &h, 0, text, sizeof(text), &n) && n == sizeof(hello) - 1 && !memcmp(text, hello, n));
    struct fat_entry w; MUST(!fat_create(&v, v.root, "Written by CiukiOS.txt", 0, &w));
    /* Larger than a cluster and not block aligned: partial 4 KiB blocks. */
    fill_big();
    CHECK(!fat_write(&v, &w, 0, big, sizeof(big), &n) && n == sizeof(big));
    CHECK(!fat_unmount(&v));
    cache_destroy(&c); fake_close(&f);
    CHECK(!check_part(image, start, count, "fsck.fat -n"));
    write_expected();
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "mcopy -n -o -i '%s' '::Written by CiukiOS.txt' '%s' && cmp -s '%s' '%s'",
             path("part.bin"), path("got.bin"), path("got.bin"), path("expected.bin"));
    CHECK(!sh(cmd));
    printf("fat %s at %llu (lbs %u): mounted, read, written, fsck.fat clean, mtools reads the file\n", image,
           (unsigned long long)start, lbs);
}

/* ---- exFAT and NTFS (fs_ro) --------------------------------------------- */
static uint64_t root_of(struct fs_ro_volume *v) { struct fs_ro_node n; MUST(!v->ops->root(v, &n)); return n.id; }
static void ro_case(const struct fs_ro_ops *ops, const char *image, uint64_t start, uint64_t count, uint32_t lbs,
                    const char *refusal, const char *hello_name)
{
    struct fake f; open4k(&f, image, lbs);
    struct block_cache c; MUST(!cache_init(&c, 8u << 20));
    struct fs_ro_volume v; memset(&v, 0, sizeof(v));
    int e = fs_ro_mount(&v, ops, &c, &f.dev, start, count);
    if (refusal) {
        CHECK(e == -FS_EINVAL && v.diagnostic && !strcmp(v.diagnostic, refusal));
        if (!e) fs_ro_unmount(&v);
        cache_destroy(&c); fake_close(&f);
        printf("%s %s at %llu (lbs %u): refused (%s)\n", ops->name, image, (unsigned long long)start, lbs, refusal);
        return;
    }
    if (e) fprintf(stderr, "%s mount %s at %llu: %d (%s)\n", ops->name, image, (unsigned long long)start, e, v.diagnostic ? v.diagnostic : "");
    MUST(!e);
    MUST(v.writable);
    uint64_t root = root_of(&v);
    struct fs_ro_node n;
    if (hello_name) {
        CHECK(!fs_ro_lookup(&v, root, hello_name, &n));
        char text[128] = {0}; size_t got = 0;
        CHECK(!fs_ro_read(&v, n.id, 0, text, sizeof(text), &got) && got == sizeof(hello) - 1 && !memcmp(text, hello, got));
    }
    MUST(!fs_ro_create(&v, root, "written.txt", 0, false, &n));
    fill_big();
    size_t done = 0;
    CHECK(!fs_ro_write(&v, n.id, 0, big, sizeof(big), &done) && done == sizeof(big));
    /* Overwrite inside one 4 KiB block (a 512-byte unit in its middle). */
    CHECK(!fs_ro_write(&v, n.id, 4096 + 1000, "XYZ", 3, &done) && done == 3);
    big[4096 + 1000] = 'X'; big[4096 + 1001] = 'Y'; big[4096 + 1002] = 'Z';
    static char back[sizeof(big)];
    CHECK(!fs_ro_read(&v, n.id, 0, back, sizeof(back), &done) && done == sizeof(back) && !memcmp(back, big, sizeof(big)));
    CHECK(!fs_ro_sync(&v));
    fs_ro_unmount(&v);
    cache_destroy(&c); fake_close(&f);
    if (!strcmp(ops->name, "exfat")) {
        CHECK(!check_part(image, start, count, "fsck.exfat -n"));
    } else {
        char cmd[1024];
        snprintf(cmd, sizeof(cmd), "dd if='%s' of='%s' bs=512 skip=%llu count=%llu status=none && "
                 "ntfscat '%s' written.txt 2>/dev/null | cmp -s - '%s'",
                 path(image), path("part.bin"), (unsigned long long)start, (unsigned long long)count,
                 path("part.bin"), path("expected.bin"));
        write_expected();
        CHECK(!sh(cmd));
    }
    printf("%s %s at %llu (lbs %u): mounted read-write, read, written (partial blocks), checked by the Linux tools\n",
           ops->name, image, (unsigned long long)start, lbs);
}

static void disk(const char *image, const char *rows_name)
{
    struct row r[8]; unsigned nr = rows(rows_name, r, 8);
    MUST(nr == 3);
    /* With the device's 4 KiB logical block the table addresses blocks. */
    struct fake f; open4k(&f, image, 4096);
    struct partition_table t;
    int e = partition_scan_removable(&f.dev, &t);
    if (e) fprintf(stderr, "partition_scan_removable %s: %d\n", image, e);
    MUST(!e && t.count == nr);
    for (unsigned i = 0; i < nr; i++) CHECK(t.entries[i].start == r[i].start * 8 && t.entries[i].count == r[i].size * 8);
    /* The same bytes read as a 512-byte device do not give these extents:
     * the scaling is what finds the volumes. */
    f.dev.logical_block_size = 0;
    struct partition_table wrong;
    e = partition_scan_removable(&f.dev, &wrong);
    CHECK(e || wrong.count != nr || wrong.entries[0].start != t.entries[0].start);
    fake_close(&f);
    for (unsigned i = 0; i < nr; i++) {
        uint64_t s = t.entries[i].start, n = t.entries[i].count;
        if (!strcmp(r[i].fs, "fat")) fat_case(image, s, n, 4096, true, true);
        else if (!strcmp(r[i].fs, "exfat")) ro_case(&exfat_ops, image, s, n, 4096, NULL, NULL);
        else if (!strcmp(r[i].fs, "ntfs")) ro_case(&ntfs_ops, image, s, n, 4096, NULL, "hello.txt");
        else MUST(0);
    }
    printf("%s: %u partitions at 4 KiB-block LBAs\n", image, nr);
}

int main(int argc, char **argv)
{
    MUST(argc == 2); dir = argv[1];
    disk("gpt4k.img", "gpt4k.rows");
    disk("mbr4k.img", "mbr4k.rows");
    /* Superfloppies (no table) on a 4 KiB-block device: a sector smaller
     * than the block is refused like Linux; NTFS only refuses a cluster
     * smaller than the block (ntfs3 warns about the sector size). */
    struct fake f; open4k(&f, "fat512.part", 4096); uint64_t cap = f.dev.capacity; fake_close(&f);
    fat_case("fat512.part", 0, cap, 4096, false, false);
    fat_case("fat512.part", 0, cap, 512, true, false);          /* the same volume on a 512-byte device */
    open4k(&f, "exfat512.part", 4096); cap = f.dev.capacity; fake_close(&f);
    ro_case(&exfat_ops, "exfat512.part", 0, cap, 4096, "exfat_sector_below_device_block", NULL);
    open4k(&f, "ntfs512c512.part", 4096); cap = f.dev.capacity; fake_close(&f);
    ro_case(&ntfs_ops, "ntfs512c512.part", 0, cap, 4096, "ntfs_cluster_below_device_block", NULL);
    open4k(&f, "ntfs512c4k.part", 4096); cap = f.dev.capacity; fake_close(&f);
    ro_case(&ntfs_ops, "ntfs512c4k.part", 0, cap, 4096, NULL, "hello.txt");
    /* 4 KiB-sector volumes on an ordinary 512-byte device mount too
     * (Linux raises its block size to the volume's sector). */
    open4k(&f, "exfat4k.part", 512); cap = f.dev.capacity; fake_close(&f);
    ro_case(&exfat_ops, "exfat4k.part", 0, cap, 512, NULL, NULL);
    open4k(&f, "fat32_4k.part", 512); cap = f.dev.capacity; fake_close(&f);
    fat_case("fat32_4k.part", 0, cap, 512, true, true);
    if (failures) { fprintf(stderr, "sector4k: %u of %u checks failed\n", failures, checks); return 1; }
    printf("sector4k: %u checks passed\n", checks);
    return 0;
}
