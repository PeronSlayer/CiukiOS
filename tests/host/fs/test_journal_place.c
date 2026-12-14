/* fx-accextend: the resize journal's placement and replay across several runs.
 *
 * fs/fatresize.c is included whole, so its statics (journal_place, replay,
 * held_sector) run exactly as built into the kernel, over a libparted seam
 * (bridge.h) replaced by two bitmaps. Cases:
 *  - a long free run after hundreds of small holes: one run, at the long one
 *    (first-fit spent a run per hole and refused a resize with 50 GB free);
 *  - no run long enough: the longest runs, longest first, lengths adding to
 *    the need, never a cluster an old structure uses;
 *  - 46 runs exactly fit, one sector more is refused (the header's limit);
 *  - replay of a committed journal laid out over several runs (the loader's
 *    resize_replay does the same walk, tests/host/test_loader_resize.py).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#define journal_place journal_place_impl
#include "../../../src/kernel/fs/fatresize.c"
#undef journal_place

#define CLUSTERS 6000u
static uint8_t new_free[CLUSTERS + 4], old_used[CLUSTERS + 4];
static uint8_t old_bits[(CLUSTERS + 7) / 8], new_bits[(CLUSTERS + 7) / 8];
int resize_program_run(struct blkdev *d, struct ciuki_block_job *j, resize_program_io call, void *ctx)
{ (void)d; (void)j; (void)call; (void)ctx; return -FS_EIO; }
static int journal_place(struct fr_io *io, const struct resize_layout *nl, uint32_t need, struct header *h)
{
    memset(old_bits, 0, sizeof(old_bits)); memset(new_bits, 0, sizeof(new_bits));
    for (unsigned c = 0; c < CLUSTERS; c++) {
        if (old_used[c]) old_bits[c / 8] |= (uint8_t)(1u << (c % 8));
        if (!new_free[c + 2]) new_bits[c / 8] |= (uint8_t)(1u << (c % 8));
    }
    io->old_used = old_bits; io->new_used = new_bits;
    return journal_place_impl(io, nl, need, h);
}

static struct fr_io io;
static struct resize_layout nl;

static void setup(void)
{
    memset(new_free, 0, sizeof(new_free)); memset(old_used, 0, sizeof(old_used));
    memset(&io, 0, sizeof(io));
    io.old_start = io.new_start = 2048;
    io.old_count = io.new_count = 8 * CLUSTERS + 2000;
    io.old = (struct resize_layout){ .fat_type = 32, .cluster_sectors = 8, .cluster_count = CLUSTERS, .cluster_offset = 1000 };
    nl = io.old;
}
static void make_free(uint32_t first, uint32_t count) { for (uint32_t c = first; c < first + count; c++) new_free[c] = 1; }
static uint32_t cluster_of(uint32_t lba) { return (lba - io.new_start - (uint32_t)nl.cluster_offset) / 8 + 2; }
/* Every run is free, unused by the old file system, inside its sector count, and disjoint. */
static uint64_t check_runs(const struct header *h)
{
    uint64_t total = 0;
    for (unsigned i = 0; i < h->run_count; i++) {
        assert(h->runs[i].count && h->runs[i].lba >= io.new_start + nl.cluster_offset);
        uint32_t first = cluster_of(h->runs[i].lba), last = cluster_of(h->runs[i].lba + h->runs[i].count - 1);
        assert((h->runs[i].lba - io.new_start - nl.cluster_offset) % 8 == 0);
        for (uint32_t c = first; c <= last; c++) assert(new_free[c] && !old_used[c - 2]);
        for (unsigned k = 0; k < i; k++) {
            uint32_t f2 = cluster_of(h->runs[k].lba), l2 = cluster_of(h->runs[k].lba + h->runs[k].count - 1);
            assert(last < f2 || first > l2);
        }
        total += h->runs[i].count;
    }
    return total;
}

static void test_long_run_after_many_holes(void)
{
    setup();
    for (uint32_t c = 10; c < 10 + 200 * 5; c += 5) make_free(c, 3);   /* 200 holes of 3 clusters */
    make_free(3000, 2000);                                             /* the long run */
    struct header h; memset(&h, 0, sizeof(h));
    assert(journal_place(&io, &nl, 3000, &h) == 0);                    /* 375 clusters */
    assert(h.run_count == 1 && cluster_of(h.runs[0].lba) == 3000 && h.runs[0].count == 3000);
    assert(check_runs(&h) == 3000);
    printf("PASS journal: one run at the long free run behind 200 holes (first-fit needed 201)\n");
}
static void test_longest_runs(void)
{
    setup();
    for (uint32_t k = 0; k < 60; k++) make_free(10 + k * 20, 10);      /* 60 runs of 10 clusters */
    for (uint32_t k = 0; k < 5; k++) make_free(2000 + k * 100, 40);    /* 5 runs of 40 */
    struct header h; memset(&h, 0, sizeof(h));
    assert(journal_place(&io, &nl, 600, &h) == 0);                     /* 75 clusters: two 40-cluster runs */
    assert(h.run_count == 2 && h.runs[0].count == 320 && h.runs[1].count == 280);
    assert(check_runs(&h) == 600);
    /* the old file system's own used cluster inside a free-in-new run is never taken */
    old_used[2000 - 2 + 5] = 1;
    memset(&h, 0, sizeof(h));
    assert(journal_place(&io, &nl, 600, &h) == 0);
    check_runs(&h);
    for (unsigned i = 0; i < h.run_count; i++) {
        uint32_t first = cluster_of(h.runs[i].lba), last = cluster_of(h.runs[i].lba + h.runs[i].count - 1);
        assert(!(first <= 2005 && last >= 2005));
    }
    printf("PASS journal: the longest runs, longest first, never an old cluster\n");
}
static void test_run_limit(void)
{
    setup();
    for (uint32_t k = 0; k < 100; k++) make_free(10 + k * 10, 4);      /* 100 runs of 4 clusters */
    struct header h; memset(&h, 0, sizeof(h));
    assert(journal_place(&io, &nl, FATRESIZE_RUNS * 4 * 8, &h) == 0 && h.run_count == FATRESIZE_RUNS);
    assert(check_runs(&h) == FATRESIZE_RUNS * 4 * 8);
    memset(&h, 0, sizeof(h));
    assert(journal_place(&io, &nl, FATRESIZE_RUNS * 4 * 8 + 1, &h) == -FS_ENOSPC);
    printf("PASS journal: %u runs fit exactly, one sector more is refused\n", FATRESIZE_RUNS);
}

/* ---- replay over several runs ------------------------------------------------------------- */
#define DISK_SECTORS 20000u
static uint8_t disk[DISK_SECTORS * 512];
static int mem_read(struct blkdev *d, uint64_t lba, uint32_t n, void *b) { (void)d; memcpy(b, disk + lba * 512, (size_t)n * 512); return 0; }
static int mem_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *b) { (void)d; memcpy(disk + lba * 512, b, (size_t)n * 512); return 0; }
static int mem_flush(struct blkdev *d) { (void)d; return 0; }

static void test_replay_over_runs(void)
{
    struct blkdev dev = { .read = mem_read, .write = mem_write, .flush = mem_flush, .capacity = DISK_SECTORS,
                          .sector_size = 512, .write_cache_state = BLKDEV_CACHE_ENABLED };
    memset(disk, 0, sizeof(disk));
    struct header h; memset(&h, 0, sizeof(h));
    h.state = FATRESIZE_STATE_COMMITTED; h.table_lba = 0; h.slot = 0;
    h.old_start = 2048; h.old_count = 8000; h.new_start = 2048; h.new_count = 16000;
    uint8_t old_entry[16] = { 0x80, 0xfe, 0xff, 0xff, 0x0c, 0xfe, 0xff, 0xff }, new_entry[16];
    wr32(old_entry + 8, 2048); wr32(old_entry + 12, 8000);
    memcpy(new_entry, old_entry, 16); wr32(new_entry + 12, 16000);
    memcpy(h.old_entry, old_entry, 16); memcpy(h.new_entry, new_entry, 16);
    disk[510] = 0x55; disk[511] = 0xaa; memcpy(disk + 446, old_entry, 16);
    /* Four held extents of 3, 128, 1 and 7 sectors; the journal: 1 record sector, then 139 data
     * sectors spread over three runs (60 + 50 + 30 sectors, out of order on the disk). */
    const uint32_t targets[4] = { 2200, 4000, 9000, 12000 }, counts[4] = { 3, 128, 1, 7 };
    h.records = 4; h.record_sectors = 1; h.journal_sectors = 1 + 139; h.run_count = 3;
    h.runs[0] = (struct run){ 15000, 60 }; h.runs[1] = (struct run){ 11000, 50 }; h.runs[2] = (struct run){ 13000, 30 };
    uint8_t journal[(1 + 139) * 512]; memset(journal, 0, sizeof(journal));
    uint32_t at = 1;
    for (unsigned i = 0; i < 4; i++) {
        wr32(journal + i * RECORD_BYTES, targets[i]); wr32(journal + i * RECORD_BYTES + 4, counts[i]);
        wr32(journal + i * RECORD_BYTES + 8, at);
        for (uint32_t s = 0; s < counts[i]; s++) memset(journal + (size_t)(at + s) * 512, (int)(0x10 + i * 0x20 + (s & 7)), 512);
        at += counts[i];
    }
    uint32_t crc = crc32_step(~0u, journal, sizeof(journal));
    h.journal_crc = ~crc;
    uint32_t offset = 0;
    for (unsigned i = 0; i < h.run_count; i++) {
        memcpy(disk + (size_t)h.runs[i].lba * 512, journal + (size_t)offset * 512, (size_t)h.runs[i].count * 512);
        offset += h.runs[i].count;
    }
    uint8_t sector[512]; header_encode(&h, sector); memcpy(disk + (size_t)FATRESIZE_HEADER_LBA * 512, sector, 512);
    /* boot-time path: header read, decode, replay */
    struct fatresize_result r; memset(&r, 0, sizeof(r));
    assert(fatresize_boot(&dev, NULL, &r) == 0 && r.replayed);
    for (unsigned i = 0; i < 4; i++)
        for (uint32_t s = 0; s < counts[i]; s++)
            for (unsigned b = 0; b < 512; b += 127) assert(disk[(size_t)(targets[i] + s) * 512 + b] == 0x10 + i * 0x20 + (s & 7));
    assert(!memcmp(disk + 446, new_entry, 16));
    uint8_t zero[512] = { 0 }; assert(!memcmp(disk + (size_t)FATRESIZE_HEADER_LBA * 512, zero, 512));
    /* a flipped bit in the middle run is caught by the journal CRC before anything is written */
    memset(disk, 0, 512); disk[510] = 0x55; disk[511] = 0xaa; memcpy(disk + 446, old_entry, 16);
    offset = 0;
    for (unsigned i = 0; i < h.run_count; i++) {
        memcpy(disk + (size_t)h.runs[i].lba * 512, journal + (size_t)offset * 512, (size_t)h.runs[i].count * 512);
        offset += h.runs[i].count;
    }
    disk[(size_t)h.runs[1].lba * 512 + 7] ^= 0x01;
    memset(disk + 2200 * 512, 0, 3 * 512);
    memcpy(disk + (size_t)FATRESIZE_HEADER_LBA * 512, sector, 512);
    memset(&r, 0, sizeof(r));
    assert(fatresize_boot(&dev, NULL, &r) != 0 && !r.replayed);
    assert(disk[2200 * 512] == 0 && !memcmp(disk + 446, old_entry, 16));
    printf("PASS replay: a journal over three out-of-order runs is applied; a damaged middle run is refused\n");
}

int main(void)
{
    test_long_run_after_many_holes();
    test_longest_runs();
    test_run_limit();
    test_replay_over_runs();
    return 0;
}
