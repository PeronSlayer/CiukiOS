/* fx-diskresize host harness: the production resize glue (fs/fatresize.c)
 * and GNU parted 3.6's FAT resizer on a file-backed whole-disk image, with
 * the production ScanDisk engine as the pre-check and a power-cut model.
 *
 *   fatresize_tool IMAGE query START COUNT
 *   fatresize_tool IMAGE run TABLE SLOT OLD_START OLD_COUNT NEW_START NEW_COUNT [cut=N] [drop|keep] [cancel=N]
 *   fatresize_tool IMAGE schedule TABLE SLOT OLD_START OLD_COUNT NEW_START NEW_COUNT
 *   fatresize_tool IMAGE boot [cut=N] [drop|keep]
 *   fatresize_tool IMAGE pending | cancel
 *
 * cut=N: the Nth device write and every later write or flush fails (power
 * lost). With "drop" every write since the last completed flush is undone
 * as well (a volatile write cache that lost its contents), "keep" leaves
 * them (the cache reached the media), "torn" also writes the first half of
 * the interrupted multi-sector command. "norecords" runs without the
 * production record services (fx-resizeowner, resize_records.c): the
 * resizer as it was before them, for negative controls. Prints key=value
 * lines.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "../../../src/kernel/fs/fatresize.h"
#include "../../../src/kernel/fs/scandisk.h"
#include "../../../src/kernel/fs/resize_records.h"

extern unsigned fs_host_contig_live; /* fs_port.c */
void fs_host_memory_configure(unsigned normal_pages, unsigned dma_pages);
static int fd;
/* The kernel log of the record services (resize_records.c), one line each. */
void klog(const char *format, ...)
{
    va_list ap; va_start(ap, format); printf("klog: "); vprintf(format, ap); putchar('\n'); va_end(ap);
}
static unsigned long long writes, flushes, cut_at, cancel_at, progress_calls;
static int cut, drop, torn, norecords;
struct undo { unsigned long long lba; unsigned count; unsigned char *old; };
static struct undo *undo; static size_t undo_n, undo_cap;

static int rd(struct blkdev *d, uint64_t lba, uint32_t n, void *b)
{
    if (blkdev_range(d, lba, n)) return -FS_EINVAL;
    return pread(fd, b, (size_t)n * 512, (off_t)(lba * 512)) == (ssize_t)n * 512 ? 0 : -FS_EIO;
}
static int wr(struct blkdev *d, uint64_t lba, uint32_t n, const void *b)
{
    if (blkdev_range(d, lba, n)) return -FS_EINVAL;
    writes++;
    if (cut || (cut_at && writes >= cut_at)) {
        /* torn: the interrupted command wrote its first half. */
        if (!cut && torn && n > 1 &&
            pwrite(fd, b, (size_t)(n / 2) * 512, (off_t)(lba * 512)) != (ssize_t)(n / 2) * 512) return -FS_EIO;
        cut = 1; return -FS_EIO;
    }
    if (undo_n == undo_cap) { undo_cap = undo_cap ? undo_cap * 2 : 64; undo = realloc(undo, undo_cap * sizeof(*undo)); }
    unsigned char *old = malloc((size_t)n * 512);
    if (!undo || !old || pread(fd, old, (size_t)n * 512, (off_t)(lba * 512)) != (ssize_t)n * 512) return -FS_EIO;
    undo[undo_n++] = (struct undo){ lba, n, old };
    return pwrite(fd, b, (size_t)n * 512, (off_t)(lba * 512)) == (ssize_t)n * 512 ? 0 : -FS_EIO;
}
static void undo_forget(void)
{
    for (size_t i = 0; i < undo_n; i++) free(undo[i].old);
    undo_n = 0;
}
static int fl(struct blkdev *d)
{
    (void)d;
    if (cut) return -FS_EIO;
    flushes++;
    undo_forget();
    return 0;
}
struct view { struct blkdev dev; struct blkdev *disk; uint64_t start; };
static int view_read(struct blkdev *d, uint64_t lba, uint32_t n, void *b)
{
    struct view *v = d->ctx;
    if (lba + n > d->capacity) return -FS_EINVAL;
    return v->disk->read(v->disk, v->start + lba, n, b);
}
/* The production ScanDisk engine, read-only, on a partition view. */
static int precheck(void *ctx, struct blkdev *disk, uint64_t start, uint64_t count)
{
    (void)ctx;
    struct view v = { .disk = disk, .start = start };
    v.dev.capacity = count; v.dev.sector_size = 512; v.dev.write_cache_state = BLKDEV_CACHE_ENABLED;
    v.dev.ctx = &v; v.dev.read = view_read;
    struct ciuki_scandisk r; memset(&r, 0, sizeof(r)); r.drive = 3;
    int e = scandisk_run(&v.dev, &r);
    printf("precheck_result=%d\nprecheck_flags=%u\nprecheck_problem=%s\n", e, (unsigned)r.flags, r.first_problem);
    return e || (r.flags & CIUKI_SCANDISK_ERRORS) ? -1 : 0;
}
static unsigned last_percent = 0;
static void report(void *ctx, unsigned percent, const char *phase)
{
    (void)ctx; (void)phase;
    if (percent < last_percent) { printf("progress_regressed=%u<%u\n", percent, last_percent); }
    last_percent = percent; progress_calls++;
}
static bool cancelled(void *ctx) { (void)ctx; return cancel_at && progress_calls >= cancel_at; }

static void print_result(const struct fatresize_result *r)
{
    printf("error=%d\nreason=%s\ndeferred=%u\njournal=%u\ndirect=%u\nrecords=%u\nruns=%u\nstate=%u\nreplayed=%u\nran=%u\n",
           r->error, r->reason, r->deferred_sectors, r->journal_sectors, r->direct_writes, r->records, r->runs,
           r->state, r->replayed, r->ran);
    printf("elapsed_ms=%u\npeak_kib=%u\nlow_free_kib=%u\n", r->elapsed_ms, r->peak_kib, r->low_free_kib);
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    /* FATRESIZE_NORMAL_PAGES / FATRESIZE_DMA_PAGES: the physical memory model of the guest
     * (qemu-t23: 126816 free NORMAL pages and about 2200 DMA pages after the kernel started). */
    if (getenv("FATRESIZE_NORMAL_PAGES"))
        fs_host_memory_configure((unsigned)strtoul(getenv("FATRESIZE_NORMAL_PAGES"), 0, 0),
                                 getenv("FATRESIZE_DMA_PAGES") ? (unsigned)strtoul(getenv("FATRESIZE_DMA_PAGES"), 0, 0) : 0);
    fd = open(argv[1], O_RDWR);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) { perror(argv[1]); return 2; }
    struct blkdev dev = { .read = rd, .write = wr, .flush = fl, .capacity = (uint64_t)st.st_size / 512,
                          .sector_size = 512, .write_cache_state = BLKDEV_CACHE_ENABLED };
    const char *cmd = argv[2];
    int first_opt = 3;
    struct fatresize_request q = { 0 };
    if (!strcmp(cmd, "run") || !strcmp(cmd, "schedule")) {
        if (argc < 9) return 2;
        q = (struct fatresize_request){ (uint32_t)strtoul(argv[3], 0, 0), (uint32_t)strtoul(argv[4], 0, 0),
                                         strtoull(argv[5], 0, 0), strtoull(argv[6], 0, 0),
                                         strtoull(argv[7], 0, 0), strtoull(argv[8], 0, 0) };
        first_opt = 9;
    } else if (!strcmp(cmd, "query")) first_opt = 5;
    for (int i = first_opt; i < argc; i++) {
        if (!strncmp(argv[i], "cut=", 4)) cut_at = strtoull(argv[i] + 4, 0, 0);
        else if (!strncmp(argv[i], "cancel=", 7)) cancel_at = strtoull(argv[i] + 7, 0, 0);
        else if (!strcmp(argv[i], "drop")) drop = 1;
        else if (!strcmp(argv[i], "keep")) drop = 0;
        else if (!strcmp(argv[i], "torn")) { drop = 0; torn = 1; }
        else if (!strcmp(argv[i], "norecords")) norecords = 1;
        else return 2;
    }
    struct fatresize_services svc = { NULL, precheck, report, cancelled, resize_records_check, resize_records_relocate };
    if (norecords) svc.check_records = svc.relocate_records = NULL;
    struct fatresize_result r; memset(&r, 0, sizeof(r));
    int e = 0;
    if (!strcmp(cmd, "query")) {
        struct fatresize_info info;
        e = fatresize_query(&dev, strtoull(argv[3], 0, 0), strtoull(argv[4], 0, 0), &info, &r);
        printf("fat_type=%u\ncluster_bytes=%u\nmin_sectors=%llu\nused_sectors=%llu\nclean=%u\n", info.fat_type,
               info.cluster_bytes, (unsigned long long)info.min_sectors, (unsigned long long)info.used_sectors, info.clean);
    } else if (!strcmp(cmd, "run")) e = fatresize_run(&dev, &q, &svc, &r);
    else if (!strcmp(cmd, "schedule")) e = fatresize_schedule(&dev, &q, &r);
    else if (!strcmp(cmd, "boot")) e = fatresize_boot(&dev, &svc, &r);
    else if (!strcmp(cmd, "cancel")) e = fatresize_cancel(&dev);
    else if (!strcmp(cmd, "pending")) {
        uint32_t state = 0; int32_t error = 0;
        e = fatresize_pending(&dev, &state, &q, &error);
        printf("pending_state=%u\npending_error=%d\npending_new=%llu+%llu\n", state, error,
               (unsigned long long)q.new_start, (unsigned long long)q.new_count);
    } else return 2;
    if (cut && drop) {
        /* The volatile cache lost every write since the last flush. */
        for (size_t i = undo_n; i-- > 0;)
            if (pwrite(fd, undo[i].old, (size_t)undo[i].count * 512, (off_t)(undo[i].lba * 512)) != (ssize_t)undo[i].count * 512) return 3;
    }
    undo_forget(); free(undo);
    printf("result=%d\n", e);
    print_result(&r);
    printf("writes=%llu\nflushes=%llu\npower_cut=%d\nleak=%u\n", writes, flushes, cut, fs_host_contig_live);
    close(fd);
    return 0;
}
