/* fx-ntfslog: host harness running the $LogFile replay (src/kernel/fs/
 * ntfs_fslog.c) on a file-backed volume image, with the power-cut model of
 * ntfs_rw_harness.c. SPDX-License-Identifier: GPL-2.0-only
 *
 *   ntfs_fslog_harness IMAGE [--ro] [--cut N | --cutflush N] [--lost none|all|last|first|odd]
 *                      [--failwrite N] [--failread N] [--failalloc N] [--budget PAGES]
 *                      [--sector BYTES] [--reenter N] [--twice] [--seed N]
 *
 * Write requests are buffered until the replay flushes (the unflushed
 * window); a request is atomic. --cut N loses power at the N-th write
 * request: the --lost subset of the open window reaches the media and every
 * later request fails. --cutflush N loses power during the N-th flush.
 * --failwrite N / --failread N fail only that request (a transient device
 * error). --failalloc N makes the N-th allocation of the page source fail;
 * --budget gives the source a budget of PAGES pages. --sector passes a
 * sector size other than the image's BPB. --reenter N starts a second replay
 * from inside the N-th read (it must refuse with -EBUSY). --twice replays
 * again after a successful replay (the second finds a clean log). --ro
 * replays on a read-only volume (no write callback): nothing may change.
 *
 * Output: OUTCOME name error=E redo=R undo=U undone=T staged=G sectors=S
 * dirty=D peak_kib=K, MESSAGE text, REENTER outcome error, CUT n, WRITES n FLUSHES n,
 * PAGES held peak ALLOCS calls (the page source's pages still held after
 * the call must be 0). Exit status 0 unless the harness itself failed. */
#define _POSIX_C_SOURCE 200809L
#include <ciuki/ntfs_fslog.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

struct pending { uint64_t lba; uint32_t count; uint8_t *data; };
static struct { int fd; uint32_t sector; uint64_t sectors; uint64_t writes, flushes, reads, cut_at, cutflush,
    fail_at, failread_at, reenter_at; bool cut; const char *lost; struct pending *window; size_t count, cap; } disk;

static struct ntfs_fslog_volume volume;
static const char *const names[] = { "clean", "replayed", "needs_replay", "hibernated", "failed" };

static int read_blocks(void *o, uint64_t lba, uint32_t n, void *buf);

static void reenter(void)
{
    struct ntfs_fslog_report r;
    int e = ntfs_fslog_replay(&volume, &r);
    printf("REENTER %s %d\n", names[r.outcome], e); fflush(stdout);
}

static int read_blocks(void *o, uint64_t lba, uint32_t n, void *buf)
{
    (void)o;
    disk.reads++;
    if (disk.reenter_at && disk.reads == disk.reenter_at) reenter();
    if (disk.failread_at && disk.reads == disk.failread_at) { printf("FAILEDREAD %llu\n", (unsigned long long)disk.reads); return -1; }
    if (lba + n > disk.sectors || lba + n < lba) { fprintf(stderr, "read beyond the volume: %llu+%u\n", (unsigned long long)lba, n); return -1; }
    for (uint32_t i = 0; i < n; i++) {
        uint8_t *p = (uint8_t *)buf + (size_t)i * disk.sector; bool hit = false; uint64_t s = lba + i;
        for (size_t k = disk.count; k > 0 && !hit; k--) {
            const struct pending *w = &disk.window[k - 1];
            if (s >= w->lba && s - w->lba < w->count) { memcpy(p, w->data + (s - w->lba) * disk.sector, disk.sector); hit = true; }
        }
        if (!hit && pread(disk.fd, p, disk.sector, (off_t)(s * disk.sector)) != (ssize_t)disk.sector) return -1;
    }
    return 0;
}

/* Applies the window to the image: every request, or a power-loss subset. */
static void apply_window(const char *mode)
{
    for (size_t k = 0; k < disk.count; k++) {
        const struct pending *w = &disk.window[k];
        bool keep = !strcmp(mode, "none") || (!strcmp(mode, "last") && k + 1 < disk.count) ||
                    (!strcmp(mode, "odd") && !(k & 1)) || (!strcmp(mode, "first") && k);
        size_t bytes = (size_t)w->count * disk.sector;
        if (keep && pwrite(disk.fd, w->data, bytes, (off_t)(w->lba * disk.sector)) != (ssize_t)bytes) { perror("pwrite"); exit(3); }
        free(w->data);
    }
    disk.count = 0;
}

static int write_blocks(void *o, uint64_t lba, uint32_t n, const void *buf)
{
    (void)o;
    if (lba + n > disk.sectors || lba + n < lba) { fprintf(stderr, "write beyond the volume: %llu+%u\n", (unsigned long long)lba, n); return -1; }
    if (disk.cut) return -1;
    disk.writes++;
    if (disk.fail_at && disk.writes == disk.fail_at) { printf("FAILED %llu\n", (unsigned long long)disk.writes); fflush(stdout); return -1; }
    if (disk.cut_at && disk.writes == disk.cut_at) {
        disk.cut = true; apply_window(disk.lost);
        printf("CUT %llu\n", (unsigned long long)disk.writes); fflush(stdout);
        return -1;
    }
    if (disk.count == disk.cap) {
        disk.cap = disk.cap ? disk.cap * 2 : 1024;
        disk.window = realloc(disk.window, disk.cap * sizeof(*disk.window));
        if (!disk.window) exit(3);
    }
    struct pending *w = &disk.window[disk.count++];
    w->lba = lba; w->count = n; w->data = malloc((size_t)n * disk.sector); if (!w->data) exit(3);
    memcpy(w->data, buf, (size_t)n * disk.sector);
    return 0;
}

static int flush_blocks(void *o)
{
    (void)o;
    if (disk.cut) return -1;
    if (disk.cutflush && disk.flushes + 1 == disk.cutflush) {
        disk.cut = true; apply_window(disk.lost);
        printf("CUT FLUSH %llu\n", (unsigned long long)disk.cutflush); fflush(stdout);
        return -1;
    }
    disk.flushes++; apply_window("none");
    return fsync(disk.fd) ? -1 : 0;
}

/* The page source: whole 4 KiB pages, counted, with a budget and a fault. */
static struct { uint32_t budget; long held, peak, calls, fail_at; } pages;
static void *page_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    if (++pages.calls == pages.fail_at) return NULL;
    size_t n = (bytes + 4095) / 4096; void *p = aligned_alloc(4096, n * 4096);
    if (p) { memset(p, 0x5a, n * 4096); pages.held += (long)n; if (pages.held > pages.peak) pages.peak = pages.held; }
    return p;
}
static void page_release(void *ctx, void *p, size_t bytes)
{
    (void)ctx;
    if (p) { free(p); pages.held -= (long)((bytes + 4095) / 4096); }
}
static uint32_t page_budget(void *ctx) { (void)ctx; return pages.budget; }
static struct ntfs_ro_pages source = { page_alloc, page_release, 0, 0 };

static int replay_once(void)
{
    struct ntfs_fslog_report r;
    int e = ntfs_fslog_replay(&volume, &r);
    printf("OUTCOME %s error=%d redo=%u undo=%u undone=%u staged=%u sectors=%llu dirty=%d peak_kib=%llu\n",
           names[r.outcome], r.error, r.redo_actions, r.undo_actions, r.transactions_undone, r.undo_staged,
           (unsigned long long)r.sectors_written, r.volume_dirty, (unsigned long long)(r.peak_bytes / 1024));
    if (r.message[0]) printf("MESSAGE %s\n", r.message);
    if (e != r.error) { printf("MISMATCH return %d error %d\n", e, r.error); return -1; }
    if (pages.held) { printf("LEAK %ld pages\n", pages.held); return -1; }
    return r.outcome == NTFS_FSLOG_REPLAYED ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage\n"); return 2; }
    disk.lost = "none"; int i = 2; bool ro = false, twice = false; uint32_t sector = 0, seed = 1;
    while (i < argc && !strncmp(argv[i], "--", 2)) {
        const char *o = argv[i]; const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(o, "--ro")) { ro = true; i++; continue; }
        if (!strcmp(o, "--twice")) { twice = true; i++; continue; }
        if (!v) { fprintf(stderr, "option %s needs a value\n", o); return 2; }
        if (!strcmp(o, "--cut")) disk.cut_at = strtoull(v, 0, 10);
        else if (!strcmp(o, "--cutflush")) disk.cutflush = strtoull(v, 0, 10);
        else if (!strcmp(o, "--lost")) disk.lost = v;
        else if (!strcmp(o, "--failwrite")) disk.fail_at = strtoull(v, 0, 10);
        else if (!strcmp(o, "--failread")) disk.failread_at = strtoull(v, 0, 10);
        else if (!strcmp(o, "--reenter")) disk.reenter_at = strtoull(v, 0, 10);
        else if (!strcmp(o, "--failalloc")) pages.fail_at = strtol(v, 0, 10);
        else if (!strcmp(o, "--budget")) { pages.budget = (uint32_t)strtoul(v, 0, 10); source.budget = page_budget; }
        else if (!strcmp(o, "--sector")) sector = (uint32_t)strtoul(v, 0, 10);
        else if (!strcmp(o, "--seed")) seed = (uint32_t)strtoul(v, 0, 10);
        else { fprintf(stderr, "bad option %s\n", o); return 2; }
        i += 2;
    }
    disk.fd = open(argv[1], ro ? O_RDONLY : O_RDWR); if (disk.fd < 0) { perror(argv[1]); return 2; }
    struct stat st; if (fstat(disk.fd, &st)) return 2;
    uint8_t boot[512];
    if (pread(disk.fd, boot, 512, 0) != 512) return 2;
    disk.sector = sector ? sector : (uint32_t)(boot[11] | boot[12] << 8);
    if (disk.sector < 512 || disk.sector > 4096 || (disk.sector & (disk.sector - 1))) disk.sector = 512;
    disk.sectors = (uint64_t)st.st_size / disk.sector;
    volume = (struct ntfs_fslog_volume){ read_blocks, ro ? NULL : write_blocks, ro ? NULL : flush_blocks, NULL,
                                         disk.sector, disk.sectors, ro, seed, &source };
    int rc = 0;
    int r = replay_once();
    if (r < 0) rc = 1;
    if (twice && r > 0 && !disk.cut) { if (replay_once() < 0) rc = 1; }
    if (!disk.cut) apply_window("none");
    printf("WRITES %llu FLUSHES %llu\n", (unsigned long long)disk.writes, (unsigned long long)disk.flushes);
    printf("PAGES %ld %ld ALLOCS %ld\n", pages.held, pages.peak, pages.calls);
    if (!ro) fsync(disk.fd);
    close(disk.fd);
    for (size_t k = 0; k < disk.count; k++) free(disk.window[k].data);
    free(disk.window);
    return rc;
}
