/* fx-cdread: large files through the production ISO 9660 read path.
 *
 * T23 boot 63 (2026-11-23): `scp -O ...:/mnt/d/INSTALL.EXE` (625,753,278
 * bytes) from the StarCraft CD kept its full size, but from byte 359,497,728
 * (file sector 175,536) one 2048-byte sector repeats to the end. The disc
 * left the drive 343 MB into the copy; the kernel failed every later read
 * and Dropbear's scp sender re-sent its stale buffer (apps/sshd/patches/
 * 0004-ciukios-scp-read-error.patch, tests/host/test_sshd.py).
 *
 * This harness rules the kernel half out on a generated medium the size of a
 * BD (8,000,000 blocks): every 2048-byte block names its absolute LBA, so a
 * truncated LBA, a wrong extent mapping, a reused cache slot or a repeated
 * sector shows as a wrong byte. Production fs_port/blkreq/cache/fs_ro/
 * iso9660/vfs code reads, with the generation rules of the ATAPI driver
 * (ata.c media_changed, atapi_check_block). Cases:
 *   scp       the trial file read in 2048-byte chunks (scp's buffer), and in
 *             65,535-byte chunks; every byte compared;
 *   offsets   a 4 GiB - 2 KiB file sampled around 2^31 and 2^32 - 2048;
 *   multi     an ECMA-119 multi-extent file past 4 GiB, around the section
 *             boundary and 2^32;
 *   eject     the disc leaves after file sector 175,536 (removal noticed at
 *             the next medium check, as TEST UNIT READY does): every later
 *             read fails with EIO and done=0, the buffer is untouched, no
 *             read reaches the absent medium; the same disc inserted again
 *             needs a new mount, then reads from the failing offset match;
 *   eject-io  the same removal seen first by a failing READ(10) (no media
 *             check): read-ahead blocks already cached are the disc's own
 *             bytes, everything after is EIO, never an earlier block;
 *   badblock  an unrecovered read error on one block: EIO there and for a
 *             read-ahead run that reaches it (no retry, current contract),
 *             correct bytes around it, the failure is not cached;
 *   aliasing  random positions and lengths with a 128 KiB and a 4 MiB cache.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
#include "vfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %u: %s\n", __LINE__, #x); failures++; } } while (0)

#define BLOCK 2048u
#define MEDIUM_BLOCKS 8000000u
#define ROOT_LBA 18u
#define INSTALL_LBA 15000u
#define INSTALL_SIZE 625753278ull            /* the T23 INSTALL.EXE */
#define BIG_LBA 400000u
#define BIG_SIZE 0xfffff800ull               /* largest single extent of whole blocks */
#define MULTI_LBA1 2600000u
#define MULTI_LBA2 4800000u
#define MULTI_SIZE2 5000000ull
#define SMALL_LBA 30u
#define REMOVED_AFTER 175536u                /* last file sector read before the removal */

struct medium {
    struct blkdev dev;
    uint8_t descriptors[3][BLOCK];          /* LBA 16, 17, 18 */
    bool removed, noticed, removal_by_io, check_present;
    uint64_t reads, blocks, after_removal, bad_lba, bad_hits;
    uint32_t max_run;
};
static struct medium medium;
static bool trace_clock;
extern void iso_trace_host_drain(void) __attribute__((weak));
static uint32_t trace_ticks,trace_delay;
uint32_t fs_host_clock_ms(void)
{
    if(trace_clock)return trace_ticks;
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint32_t)((uint64_t)t.tv_sec*1000+(uint32_t)t.tv_nsec/1000000);
}

/* Block contents: LBA in bytes 0-3 and its complement in 4-7, then a
 * per-LBA xorshift stream. */
static void fill(uint32_t lba, uint8_t *out)
{
    uint32_t x = lba * 0x9e3779b1u ^ 0x5bd1e995u;
    if (!x) x = 1;
    for (unsigned i = 0; i < BLOCK; i += 4) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        uint32_t w = x + lba + i;
        memcpy(out + i, &w, 4);
    }
    uint32_t tag[2] = { lba, ~lba };
    memcpy(out, tag, sizeof(tag));
}
static void both16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void both32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; i++) { p[i] = (uint8_t)(v >> (8 * i)); p[7 - i] = (uint8_t)(v >> (8 * i)); }
}
/* ECMA-119 9.1 directory record; returns its length. */
static unsigned record(uint8_t *p, uint32_t extent, uint32_t bytes, uint8_t flags, const char *name, unsigned name_length)
{
    unsigned length = 33 + name_length + !(name_length & 1);
    memset(p, 0, length);
    p[0] = (uint8_t)length;
    both32(p + 2, extent); both32(p + 10, bytes);
    const uint8_t date[7] = { 98, 11, 23, 10, 46, 0, 4 };
    memcpy(p + 18, date, sizeof(date));
    p[25] = flags; both16(p + 28, 1); p[32] = (uint8_t)name_length;
    memcpy(p + 33, name, name_length);
    return length;
}
static void master(void)
{
    uint8_t *pvd = medium.descriptors[0], *end = medium.descriptors[1], *root = medium.descriptors[2];
    memset(medium.descriptors, 0, sizeof(medium.descriptors));
    pvd[0] = 1; memcpy(pvd + 1, "CD001", 5); pvd[6] = 1;
    memset(pvd + 8, ' ', 64); memcpy(pvd + 40, "CDREAD_LARGE", 12);
    both32(pvd + 80, MEDIUM_BLOCKS); both16(pvd + 120, 1); both16(pvd + 124, 1); both16(pvd + 128, BLOCK);
    record(pvd + 156, ROOT_LBA, BLOCK, 2, "\0", 1);
    pvd[881] = 1;
    end[0] = 255; memcpy(end + 1, "CD001", 5); end[6] = 1;
    unsigned at = 0;
    at += record(root + at, ROOT_LBA, BLOCK, 2, "\0", 1);
    at += record(root + at, ROOT_LBA, BLOCK, 2, "\1", 1);
    at += record(root + at, BIG_LBA, (uint32_t)BIG_SIZE, 0, "BIG.BIN;1", 9);
    at += record(root + at, INSTALL_LBA, (uint32_t)INSTALL_SIZE, 0, "INSTALL.EXE;1", 13);
    at += record(root + at, MULTI_LBA1, (uint32_t)BIG_SIZE, 0x80, "MULTI.BIN;1", 11);
    at += record(root + at, MULTI_LBA2, (uint32_t)MULTI_SIZE2, 0, "MULTI.BIN;1", 11);
    at += record(root + at, SMALL_LBA, 100, 0, "SMALL.TXT;1", 11);
    CHECK(at <= BLOCK);
}
/* The removal as ata.c media_changed() records it: new generation, no
 * capacity. Bound to the first command that meets the empty drive. */
static void notice_removal(struct blkdev *d)
{
    if (medium.noticed) return;
    medium.noticed = true; d->media_generation++; d->capacity = 0;
}
static int medium_read(struct blkdev *d, uint64_t lba, uint32_t n, void *b)
{
    if (medium.removed) { medium.after_removal++; notice_removal(d); return -FS_EIO; }
    int e = blkdev_range(d, lba, n); if (e) return e;
    /* One READ(10): 32-bit LBA, at most ATAPI_MAX_BYTES. */
    CHECK(lba <= UINT32_MAX && n && n <= 65536u / BLOCK);
    medium.reads++; medium.blocks += n; if (n > medium.max_run) medium.max_run = n;
    if(trace_clock&&lba>ROOT_LBA)trace_ticks+=trace_delay;
    for (uint32_t i = 0; i < n; i++) {
        if (lba + i == medium.bad_lba) { medium.bad_hits++; return -FS_EIO; } /* 03/11/00 */
        uint8_t *out = (uint8_t *)b + (size_t)i * BLOCK;
        if (lba + i >= 16 && lba + i <= ROOT_LBA) memcpy(out, medium.descriptors[lba + i - 16], BLOCK);
        else fill((uint32_t)(lba + i), out);
    }
    return 0;
}
/* atapi_check_block: TEST UNIT READY before trusting the mount. */
static int medium_check(struct blkdev *d)
{
    if (!medium.removed) return 0;
    notice_removal(d); return -FS_EIO;
}
static int no_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *b) { (void)d; (void)lba; (void)n; (void)b; return -FS_EROFS; }
static int no_flush(struct blkdev *d) { (void)d; return -FS_EROFS; }

static struct vfs vfs;
static struct vfs_table table;
static struct fs_ro_volume volume;
static struct block_cache cache;
static uint8_t expect[65536 + BLOCK], got[65536 + 2];

static void insert(void)
{
    medium.removed = medium.noticed = false;
    medium.dev.capacity = MEDIUM_BLOCKS; medium.dev.media_generation++;
}
static int mount_all(size_t cache_bytes, bool check)
{
    medium.dev = (struct blkdev){ .read = medium_read, .write = no_write, .flush = no_flush, .sector_size = BLOCK,
                                  .capacity = MEDIUM_BLOCKS, .media_generation = 1, .media_check = check ? medium_check : 0,
                                  .ctx = &medium };
    medium.removed = medium.noticed = false; medium.bad_lba = UINT64_MAX;
    if (cache_init(&cache, cache_bytes)) return -1;
    vfs_init(&vfs);
    int e = fs_ro_mount(&volume, &iso9660_ops, &cache, &medium.dev, 0, MEDIUM_BLOCKS);
    if (!e) e = vfs_attach_ro(&vfs, 3, &volume);
    if (!e) e = vfs_table_init(&vfs, &table, 2);
    return e;
}
static void unmount_all(void)
{
    vfs_table_destroy(&table); (void)vfs_detach(&vfs, 3); vfs_destroy(&vfs); cache_destroy(&cache);
}
/* Expected bytes of [pos, pos+n) of a file of `sections` (extent, bytes). */
struct section { uint32_t extent; uint64_t bytes; };
static void expected(const struct section *s, unsigned count, uint64_t pos, size_t n, uint8_t *out)
{
    uint8_t block[BLOCK];
    while (n) {
        unsigned k = 0; uint64_t base = 0;
        while (k < count && pos >= base + s[k].bytes) base += s[k++].bytes;
        if (k == count) { CHECK(!"expected past end"); return; }
        uint64_t within = pos - base;
        fill((uint32_t)(s[k].extent + within / BLOCK), block);
        size_t take = BLOCK - (size_t)(within % BLOCK);
        if (take > n) take = n;
        if (take > s[k].bytes - within) take = (size_t)(s[k].bytes - within);
        memcpy(out, block + within % BLOCK, take);
        out += take; pos += take; n -= take;
    }
}
static bool read_at(int h, const struct section *s, unsigned count, uint64_t pos, size_t n)
{
    uint64_t at = 0; size_t done = 0;
    if (vfs_seek(&table, h, (int64_t)pos, VFS_SEEK_SET, &at) || at != pos) return false;
    if (vfs_read(&table, h, got, n, &done) || done != n) return false;
    expected(s, count, pos, n, expect);
    return !memcmp(got, expect, n);
}

static const struct section install[1] = { { INSTALL_LBA, INSTALL_SIZE } };
static const struct section big[1] = { { BIG_LBA, BIG_SIZE } };
static const struct section multi[2] = { { MULTI_LBA1, BIG_SIZE }, { MULTI_LBA2, MULTI_SIZE2 } };

/* Sequential read of the whole trial file in `chunk` bytes, every byte compared. */
static void whole_file(size_t chunk)
{
    int h = vfs_open(&table, "D:/INSTALL.EXE", VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0); if (h < 0) return;
    uint64_t pos = 0, mismatches = 0; size_t done = 0; int e = 0;
    for (;;) {
        e = vfs_read(&table, h, got, chunk, &done);
        if (e || !done) break;
        expected(install, 1, pos, done, expect);
        if (memcmp(got, expect, done)) { if (!mismatches) fprintf(stderr, "first mismatch at %llu\n", (unsigned long long)pos); mismatches++; }
        pos += done;
    }
    CHECK(!e && pos == INSTALL_SIZE && !mismatches);
    CHECK(!vfs_close(&table, h));
}

static void case_scp(void)
{
    CHECK(!mount_all(4u << 20, true));
    uint64_t before = medium.blocks;
    whole_file(BLOCK);
    /* Read-ahead runs, not one READ(10) per block; no block read twice
     * more than the bounded cache allows. */
    CHECK(medium.max_run > 1 && medium.max_run <= 32);
    CHECK(medium.blocks - before >= (INSTALL_SIZE + BLOCK - 1) / BLOCK);
    whole_file(65535);
    unmount_all();
    printf("PASS fx-cdread scp: %llu bytes in 2048- and 65,535-byte reads, LBA %u..%llu, runs<=%u blocks\n",
           (unsigned long long)INSTALL_SIZE, INSTALL_LBA, (unsigned long long)(INSTALL_LBA + (INSTALL_SIZE - 1) / BLOCK), medium.max_run);
}

static void case_offsets(void)
{
    CHECK(!mount_all(4u << 20, true));
    int h = vfs_open(&table, "D:/BIG.BIN", VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    struct fat_entry entry; uint64_t position = 1;
    CHECK(!vfs_handle_stat(&table, h, &entry, &position) && entry.size == BIG_SIZE && !position);
    const uint64_t at[] = { 0, 1, 2047, 0x7ffff000ull, 0x7fffffffull - 3000, 0x80000000ull - 1, 0x80000000ull,
                            0x80000000ull + 2047, 0xc0000001ull, BIG_SIZE - 65535, BIG_SIZE - 4097 };
    const size_t len[] = { 4096, 65535, 517, 8192, 6001, 2, 65535, 1, 3000, 65535, 4097 };
    for (unsigned i = 0; i < sizeof(at) / sizeof(at[0]); i++) CHECK(read_at(h, big, 1, at[i], len[i]));
    size_t done = 1; uint64_t pos;
    CHECK(!vfs_seek(&table, h, (int64_t)BIG_SIZE, VFS_SEEK_SET, &pos) && !vfs_read(&table, h, got, 10, &done) && !done);
    CHECK(!vfs_close(&table, h));
    unmount_all();
    puts("PASS fx-cdread offsets: 4 GiB - 2 KiB extent read around 2^31 and its last 64 KiB, EOF read 0");
}

static void case_multi(void)
{
    CHECK(!mount_all(4u << 20, true));
    struct fs_ro_node root, node;
    CHECK(!volume.ops->root(&volume, &root) && !fs_ro_lookup(&volume, root.id, "MULTI.BIN", &node));
    CHECK(node.size == BIG_SIZE + MULTI_SIZE2);
    /* fs_ro directly: positions past 2^32 address the second section. */
    const uint64_t at[] = { BIG_SIZE - 3000, BIG_SIZE - 1, BIG_SIZE, 0x100000000ull - 1, 0x100000000ull,
                            0x100000000ull + 123457, BIG_SIZE + MULTI_SIZE2 - 4096 };
    const size_t len[] = { 6000, 2, 2048, 2, 65535, 9000, 4096 };
    for (unsigned i = 0; i < sizeof(at) / sizeof(at[0]); i++) {
        size_t done = 0;
        CHECK(!fs_ro_read(&volume, node.id, at[i], got, len[i], &done) && done == len[i]);
        expected(multi, 2, at[i], len[i], expect);
        CHECK(!memcmp(got, expect, len[i]));
    }
    size_t done = 1;
    CHECK(!fs_ro_read(&volume, node.id, BIG_SIZE + MULTI_SIZE2, got, 10, &done) && !done);
    /* The native handle: the bytes it serves are the file's own, whatever
     * limit the 32-bit FAT-style VFS entry applies past 4 GiB. */
    int h = vfs_open(&table, "D:/MULTI.BIN", VFS_READ, VFS_DENY_NONE, 0);
    if (h >= 0) {
        CHECK(read_at(h, multi, 2, BIG_SIZE - 3000, 6000));
        uint64_t pos = 0; int e = vfs_seek(&table, h, (int64_t)0x100000000ull, VFS_SEEK_SET, &pos);
        if (!e && pos == 0x100000000ull) {
            e = vfs_read(&table, h, got, 4096, &done);
            if (!e && done) { expected(multi, 2, pos, done, expect); CHECK(!memcmp(got, expect, done)); }
        }
        printf("INFO fx-cdread multi: native handle past 2^32 seek=%d\n", e);
        CHECK(!vfs_close(&table, h));
    } else printf("INFO fx-cdread multi: native open of a file past 4 GiB result=%d\n", h);
    unmount_all();
    puts("PASS fx-cdread multi: two-section file past 4 GiB, section boundary and 2^32 map to the right extent");
}

/* Reads `chunk` bytes until file sector `stop` has been returned. */
static uint64_t read_until(int h, uint32_t stop)
{
    uint64_t pos = 0; size_t done = 0;
    while (pos < ((uint64_t)stop + 1) * BLOCK) {
        if (vfs_read(&table, h, got, BLOCK, &done) || done != BLOCK) { CHECK(!"read before removal"); break; }
        expected(install, 1, pos, done, expect);
        if (memcmp(got, expect, done)) { CHECK(!"bytes before removal"); break; }
        pos += done;
    }
    return pos;
}
static void case_eject(void)
{
    CHECK(!mount_all(4u << 20, true));
    int h = vfs_open(&table, "D:/INSTALL.EXE", VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    uint64_t pos = read_until(h, REMOVED_AFTER);
    CHECK(pos == ((uint64_t)REMOVED_AFTER + 1) * BLOCK);
    uint32_t generation = medium.dev.media_generation; uint64_t reads = medium.reads;
    medium.removed = true;
    for (unsigned i = 0; i < 64; i++) {
        size_t done = 77; memset(got, 0x5a, sizeof(got));
        CHECK(vfs_read(&table, h, got, BLOCK, &done) == -FS_EIO && !done);
        CHECK(got[0] == 0x5a && got[BLOCK - 1] == 0x5a && got[BLOCK] == 0x5a);
    }
    CHECK(medium.noticed && medium.dev.media_generation == generation + 1 && medium.reads == reads && !medium.after_removal);
    /* The failed drive left the namespace (test_optical.c, the binder's
     * detach). The same disc again: the old handle stays failed, a new
     * mount serves the same bytes. */
    CHECK(!vfs_drive_present(&vfs, 3));
    insert();
    size_t done = 1;
    CHECK(vfs_read(&table, h, got, BLOCK, &done) == -FS_EIO && !done);
    CHECK(!fs_ro_mount(&volume, &iso9660_ops, &cache, &medium.dev, 0, MEDIUM_BLOCKS));
    CHECK(!vfs_attach_ro(&vfs, 3, &volume));
    done = 1; CHECK(vfs_read(&table, h, got, BLOCK, &done) == -FS_EIO && !done);
    CHECK(!vfs_close(&table, h));
    h = vfs_open(&table, "D:/INSTALL.EXE", VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    CHECK(read_at(h, install, 1, pos, BLOCK) && read_at(h, install, 1, pos - BLOCK, 3 * BLOCK));
    CHECK(read_at(h, install, 1, INSTALL_SIZE - 1214, 1214));
    CHECK(!vfs_close(&table, h));
    unmount_all();
    puts("PASS fx-cdread eject: removal after file sector 175,536 -> EIO, done=0, buffer untouched, no READ to the empty drive; remount reads the same offsets");
}
static void case_eject_io(void)
{
    CHECK(!mount_all(4u << 20, false));
    int h = vfs_open(&table, "D:/INSTALL.EXE", VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    uint64_t pos = read_until(h, REMOVED_AFTER);
    medium.removed = true;
    uint64_t served = 0; int e = 0; size_t done = 0;
    for (unsigned i = 0; i < 200; i++) {
        memset(got, 0x5a, sizeof(got));
        e = vfs_read(&table, h, got, BLOCK, &done);
        if (e) { CHECK(e == -FS_EIO && !done && got[0] == 0x5a); break; }
        CHECK(done == BLOCK); expected(install, 1, pos, done, expect);
        CHECK(!memcmp(got, expect, done)); /* a cached read-ahead block of this disc */
        pos += done; served++;
    }
    CHECK(e == -FS_EIO && served < 32 && medium.after_removal == 1 && medium.noticed);
    for (unsigned i = 0; i < 16; i++) { done = 3; CHECK(vfs_read(&table, h, got, BLOCK, &done) == -FS_EIO && !done); }
    CHECK(read_at(h, install, 1, 0, BLOCK) == false); /* nothing of the old generation is served */
    CHECK(!vfs_close(&table, h));
    unmount_all();
    printf("PASS fx-cdread eject-io: removal seen by READ(10): %llu cached read-ahead blocks of the disc, then EIO only\n",
           (unsigned long long)served);
}
static void case_badblock(void)
{
    CHECK(!mount_all(4u << 20, true));
    int h = vfs_open(&table, "D:/INSTALL.EXE", VFS_READ, VFS_DENY_NONE, 0); CHECK(h >= 0);
    const uint32_t sector = 200000;
    medium.bad_lba = INSTALL_LBA + sector;
    uint64_t pos = 0; size_t done = 7;
    CHECK(!vfs_seek(&table, h, (int64_t)sector * BLOCK, VFS_SEEK_SET, &pos));
    memset(got, 0x5a, sizeof(got));
    CHECK(vfs_read(&table, h, got, BLOCK, &done) == -FS_EIO && !done && got[0] == 0x5a);
    uint64_t hits = medium.bad_hits, reads = medium.reads;
    done = 7; CHECK(!vfs_seek(&table, h, (int64_t)sector * BLOCK, VFS_SEEK_SET, &pos));
    CHECK(vfs_read(&table, h, got, BLOCK, &done) == -FS_EIO && !done);
    /* Not cached. fx-ataerr round 2 (docs/design/ata-error-handling.md, Read-ahead and item 14): the
     * demanded block and its read-ahead go out as one failfast command; after its device error the
     * demanded block is read alone with the full budget (Linux __bread_slow): two commands per demand. */
    CHECK(medium.bad_hits == hits + 2 && medium.reads == reads + 2);
    /* fx-ataerr round 2 decided this file's former "decision 2": a block whose read-ahead run reaches
     * the bad block no longer fails with it. The failfast run fails at the bad block, then the
     * demanded block is read alone and served (Linux filemap_read_folio / __bread_slow). */
    reads = medium.reads; hits = medium.bad_hits;
    CHECK(read_at(h, install, 1, ((uint64_t)sector - 1) * BLOCK, BLOCK));
    CHECK(medium.reads == reads + 2 && medium.bad_hits == hits + 1);
    /* Runs that end before it, or start after it, read correctly. */
    CHECK(read_at(h, install, 1, ((uint64_t)sector - 64) * BLOCK, 4 * BLOCK));
    CHECK(read_at(h, install, 1, ((uint64_t)sector + 1) * BLOCK, 3 * BLOCK));
    done = 7; CHECK(!vfs_seek(&table, h, (int64_t)((uint64_t)sector * BLOCK - 100), VFS_SEEK_SET, &pos));
    CHECK(vfs_read(&table, h, got, 200, &done) == -FS_EIO && !done);
    /* The drive reads it again (a cleaned disc): nothing failed was cached. */
    medium.bad_lba = UINT64_MAX;
    CHECK(read_at(h, install, 1, (uint64_t)sector * BLOCK, BLOCK));
    CHECK(read_at(h, install, 1, ((uint64_t)sector - 1) * BLOCK, 2 * BLOCK));
    CHECK(!vfs_close(&table, h));
    unmount_all();
    puts("PASS fx-cdread badblock: EIO at the block, a block whose read-ahead run reaches it read alone (fx-ataerr round 2), failure not cached, runs before/after correct, readable once the drive returns it");
}
static void case_aliasing(size_t cache_bytes)
{
    CHECK(!mount_all(cache_bytes, true));
    int hi = vfs_open(&table, "D:/INSTALL.EXE", VFS_READ, VFS_DENY_NONE, 0), hb = vfs_open(&table, "D:/BIG.BIN", VFS_READ, VFS_DENY_NONE, 0);
    CHECK(hi >= 0 && hb >= 0);
    uint64_t x = 88172645463325252ull; unsigned bad = 0;
    for (unsigned i = 0; i < 6000; i++) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        bool b = x & 1; uint64_t size = b ? BIG_SIZE : INSTALL_SIZE;
        size_t n = 1 + (size_t)((x >> 8) % 65535u);
        uint64_t pos = (x >> 24) % (size - n);
        /* A quarter of the reads revisit a block 2^k blocks away. */
        if (!(i & 3)) { uint64_t delta = (uint64_t)BLOCK << ((x >> 40) % 20); pos = pos >= delta ? pos - delta : pos + delta; if (pos > size - n) pos = size - n; }
        if (!read_at(b ? hb : hi, b ? big : install, 1, pos, n)) bad++;
    }
    CHECK(!bad);
    CHECK(!vfs_close(&table, hi) && !vfs_close(&table, hb));
    unmount_all();
    printf("PASS fx-cdread aliasing: 6000 random reads, cache %zu KiB, no block served for another LBA\n", cache_bytes / 1024);
}

static void case_trace(void)
{
    trace_clock=true;trace_ticks=1000;trace_delay=500;
    CHECK(!mount_all(4u<<20,true));
    struct fs_ro_node node;
    CHECK(!volume.ops->lookup(&volume,ROOT_LBA*BLOCK,"INSTALL.EXE",&node));
    printf("TRACE_ID install=%llu\n",(unsigned long long)(node.id+1));
    size_t done=0;
    CHECK(!volume.ops->read(&volume,node.id,0,got,65536,&done)&&done==65536);
    expected(install,1,0,65536,expect);CHECK(!memcmp(got,expect,65536));
    uint64_t reads=medium.reads;
    CHECK(!volume.ops->read(&volume,node.id,0,got,65536,&done)&&done==65536);
    CHECK(medium.reads==reads); /* warm cache: no slow record or media read */
    trace_delay=0;medium.bad_lba=INSTALL_LBA+64;
    CHECK(volume.ops->read(&volume,node.id,64u*BLOCK,got,BLOCK,&done)==-FS_EIO&&!done);
    medium.bad_lba=UINT64_MAX;
    CHECK(!volume.ops->lookup(&volume,ROOT_LBA*BLOCK,"MULTI.BIN",&node));
    printf("TRACE_ID multi=%llu\n",(unsigned long long)(node.id+1));
    trace_delay=150;
    CHECK(!volume.ops->read(&volume,node.id,BIG_SIZE-512,got,1024,&done)&&done==1024);
    const struct section sections[]={{MULTI_LBA1,BIG_SIZE},{MULTI_LBA2,MULTI_SIZE2}};
    expected(sections,2,BIG_SIZE-512,1024,expect);CHECK(!memcmp(got,expect,1024));
    /* No data-block attempt on invalid metadata; diagnostic uses sentinels. */
    CHECK(volume.ops->read(&volume,node.id+1,0,got,1,&done)<0&&!done);
    unmount_all();
    /* Interleaving: the endpoints must follow the actual gap calculation. */
    unsigned at=0;uint8_t *root=medium.descriptors[2];
    while(at<BLOCK&&root[at]&&memcmp(root+at+33,"INSTALL.EXE;1",13))at+=root[at];
    CHECK(at<BLOCK&&root[at]);root[at+26]=1;root[at+27]=1;
    trace_ticks=UINT32_MAX-100; /* elapsed and endpoints survive timer wrap */
    CHECK(!mount_all(4u<<20,true));
    CHECK(!volume.ops->lookup(&volume,ROOT_LBA*BLOCK,"INSTALL.EXE",&node));
    CHECK(!volume.ops->read(&volume,node.id,0,got,2*BLOCK,&done)&&done==2*BLOCK);
    fill(INSTALL_LBA,expect);fill(INSTALL_LBA+2,expect+BLOCK);CHECK(!memcmp(got,expect,2*BLOCK));
    unmount_all();if(iso_trace_host_drain)iso_trace_host_drain();trace_clock=false;
    puts("PASS gtasd ISO read trace: cold/warm, failed, multi-extent, interleaved, wrap; exact bytes");
}
static void case_trace_budget(void)
{
    trace_clock=true;trace_ticks=1000;trace_delay=0;
    CHECK(!mount_all(4u<<20,true));struct fs_ro_node node;
    CHECK(!volume.ops->lookup(&volume,ROOT_LBA*BLOCK,"INSTALL.EXE",&node));
    medium.bad_lba=INSTALL_LBA+64;size_t done;
    for(unsigned i=0;i<100;i++)CHECK(volume.ops->read(&volume,node.id,64u*BLOCK,got,BLOCK,&done)==-FS_EIO&&!done);
    /* No FS/volume pointers survive unmount. The worker owns copied lines. */
    unmount_all();if(iso_trace_host_drain)iso_trace_host_drain();trace_clock=false;
    puts("PASS gtasd ISO read budget: 100 unchanged EIO results, deferred copied evidence after unmount");
}

int main(int argc, char **argv)
{
    master();
    const char *only = argc > 1 ? argv[1] : 0;
#define RUN(name, call) do { if (!only || !strcmp(only, name)) call; } while (0)
    RUN("scp", case_scp());
    RUN("offsets", case_offsets());
    RUN("multi", case_multi());
    RUN("eject", case_eject());
    RUN("eject-io", case_eject_io());
    RUN("badblock", case_badblock());
    RUN("aliasing", (case_aliasing(128u * 1024u), case_aliasing(4u << 20)));
    RUN("gtasd",case_trace());
    RUN("gtasd-budget",case_trace_budget());
    printf("COUNTERS\treads=%llu\tblocks=%llu\tafter_removal=%llu\n", (unsigned long long)medium.reads,
           (unsigned long long)medium.blocks, (unsigned long long)medium.after_removal);
    return failures ? 1 : 0;
}
