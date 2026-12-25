/* fx-pagergrow: the cost of one 16 MiB swap file growth on a FAT32 volume
 * shaped as the T23's in boot 187 ([storage] clean_mount clusters=15599902
 * free=14112914, 4 KiB clusters; every [pager] grow mapped runs=1), on the
 * production pagefile adapter, VFS, FAT, cache and request pool over the
 * file-backed fake device. The same volume grows three extents by the
 * f0-49 path (64 durable 256 KiB vfs_pagefile_extend steps, then the map)
 * and three by the fx-pagergrow path (pagefile_backend.grow: 16
 * cache-accepted 1 MiB reservations, one commit barrier, the map). Each
 * growth reports device requests, sectors, barriers and host CPU, and the
 * T23 time they imply:
 *
 * - device time, from boot 187's [storage] barrier records: a 512-byte
 *   barrier of the pager manager took 1 ms (the mode of 186 records), a
 *   326,144-byte barrier 22 ms (14.8 MB/s): 0.2 ms per request, 32 us per
 *   sector (16 MB/s), 0.8 ms per device flush;
 * - the rest: boot 187's launch grew extents 2 and 3 in one VirtualAlloc
 *   of 1078 ms (539 ms per extent, the f0-49 path, no game I/O yet). What
 *   the device model leaves of it is split two ways. Upper bound: all of it
 *   is file system processor time, scaled to the new path by the host CPU
 *   ratio of the two paths on this volume. Split: boot 187's pagerman
 *   barrier records show a mean gap of 1.49 ms between the barriers inside
 *   one 256 KiB step (137 gaps: wake-up after a barrier, almost no file
 *   system work) and 3.38 ms between a step's last barrier and the next
 *   step's first one (8 gaps: the same wake-up plus the step's free-cluster
 *   search and chain writes). Scaled to the 539 ms, each barrier costs a
 *   wake-up w and each step w more of processor time per 1.27 w (3.38/1.49
 *   - 1); the new path pays one wake-up per flush and the step processor
 *   time scaled by the host CPU ratio.
 *
 * Every device call checks that no volume publication guard is held (the
 * fake also asserts that no FAT, cache or namespace lock is held), as the
 * f1-89 slow-transfer check. Volume prepared in place: the shell group
 * creates the sparse image with mkfs.fat; shape() writes the used chains,
 * their directory entries and FSInfo before the first mount.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "pagefile.h"
#include "fat.h"
#include "fake.h"
#include "scan.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL pagergrow:%d %s\n", __LINE__, #x); exit(1); } } while (0)
#define MIB (1024u * 1024u)
#define T23_CLUSTERS_FREE 14112914u   /* boot 187 clean_mount free= */
#define T23_EXTENT_MS 539u            /* boot 187 launch: 1078 ms for two extents (f0-49 path) */
#define T23_REQUEST_US 200u
#define T23_SECTOR_US 32u
#define T23_FLUSH_US 800u
#define T23_INNER_GAP_X100 149u      /* boot 187 pagerman: mean gap between barriers of one step (ms x 100) */
#define T23_STEP_GAP_X100 338u       /* boot 187 pagerman: mean gap between two steps (ms x 100) */
#define OLD_STEPS (PAGER_EXTENT_BYTES / OLD_STEP)
#define OLD_STEP (256u << 10)         /* f0-49 PAGER_GROW_STEP */
#define FILE_CLUSTERS 262143u         /* 1 GiB - 4 KiB: below the FAT32 file size limit */
#define EXTENTS 3u
#define GROW_MANY PAGER_GROW_MAX_EXTENTS /* fx-hlperf3: the most a growth adds beyond a waiter's need */
static unsigned checks;
static struct block_cache cache;
static struct fat_volume vol;
static struct vfs space;
static struct pagefile pf;
static struct fake f;

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { wr16(p, v); wr16(p + 2, v >> 16); }
static void raw(int fd, bool write, uint64_t offset, void *buf, size_t bytes)
{
    ssize_t n = write ? pwrite(fd, buf, bytes, (off_t)offset) : pread(fd, buf, bytes, (off_t)offset);
    CHECK(n == (ssize_t)bytes);
}
/* Used chains from cluster 3 (cluster 2 is the root directory), in files of
 * at most 1 GiB; the free count is the T23's, FSInfo's hint the first
 * cluster after them. The host mount scans the FAT and allocates from the
 * first free cluster: the free space there is contiguous, as at the T23's
 * allocation point (every boot-187 extent mapped as one run; a pager map
 * holds PAGER_RUNS runs and leaves the rest of a fragmented extent
 * unused, which this directive does not change). */
static uint32_t used_end, used_clusters, used_files;
static void shape(const char *path)
{
    int fd = open(path, O_RDWR); CHECK(fd >= 0);
    uint8_t bs[512]; raw(fd, false, 0, bs, sizeof(bs));
    uint32_t spc = bs[13], res = rd16(bs + 14), nf = bs[16], total = rd32(bs + 32), fsz = rd32(bs + 36);
    uint32_t root = rd32(bs + 44), fsi = rd16(bs + 48), backup = rd16(bs + 50);
    uint32_t data = res + nf * fsz, clusters = (total - data) / spc;
    CHECK(rd16(bs + 11) == 512 && spc == 8 && nf == 2 && root == 2 && fsi == 1 && backup == 6);
    CHECK(clusters > T23_CLUSTERS_FREE + 1);
    used_clusters = clusters - 1 - T23_CLUSTERS_FREE;
    used_end = 3 + used_clusters;
    size_t bytes = ((size_t)used_end * 4 + 511) / 512 * 512;
    uint32_t *fat = calloc(bytes / 4, 4); CHECK(fat);
    raw(fd, false, (uint64_t)res * 512, fat, 512);
    for (uint32_t i = 3; i < 128; i++) CHECK(!fat[i]);
    uint8_t dir[4096]; raw(fd, false, (uint64_t)data * 512, dir, sizeof(dir));
    uint32_t c = 3, left = used_clusters;
    while (left) {
        uint32_t n = left < FILE_CLUSTERS ? left : FILE_CLUSTERS, first = c, prev = 0;
        for (uint32_t k = 0; k < n; k++) {
            if (prev) fat[prev] = c;
            prev = c++;
        }
        fat[prev] = 0x0FFFFFFFu;
        uint8_t *e = dir + used_files * 32;
        CHECK(used_files < 16 && !e[0]);
        memcpy(e, "USED0   BIN", 11); e[4] = (uint8_t)('0' + used_files); e[11] = 0x20;
        wr16(e + 20, first >> 16); wr16(e + 26, first & 0xffff); wr32(e + 28, n * 4096u);
        used_files++; left -= n;
    }
    CHECK(c <= used_end);
    for (unsigned copy = 0; copy < nf; copy++) raw(fd, true, ((uint64_t)res + (uint64_t)copy * fsz) * 512, fat, bytes);
    raw(fd, true, (uint64_t)data * 512, dir, sizeof(dir));
    uint8_t info[512];
    for (uint32_t at = fsi; ; at = backup + fsi) {
        raw(fd, false, (uint64_t)at * 512, info, sizeof(info));
        CHECK(rd32(info) == 0x41615252u && rd32(info + 484) == 0x61417272u);
        wr32(info + 488, T23_CLUSTERS_FREE); wr32(info + 492, c);
        raw(fd, true, (uint64_t)at * 512, info, sizeof(info));
        if (at != fsi) break;
    }
    free(fat); CHECK(!close(fd));
    printf("TRACE fx-pagergrow volume clusters=%u (T23 15599902) free=%u used=%u in %u files, hint=%u\n",
           clusters, T23_CLUSTERS_FREE, used_clusters, used_files, c);
}

static void mount(size_t cache_bytes)
{
    memset(&cache, 0, sizeof(cache)); memset(&vol, 0, sizeof(vol));
    CHECK(!cache_init(&cache, cache_bytes));
    CHECK(!fat_mount(&vol, &cache, &f.dev, 0, f.dev.capacity, true) && !vol.readonly);
    vfs_init(&space); CHECK(!vfs_attach(&space, 2, &vol));
}
static void unmount(void) { CHECK(!vfs_detach(&space, 2)); vfs_destroy(&space); cache_destroy(&cache); }

/* ---- device accounting ---- */
struct cost { uint64_t reads, read_sectors, writes, write_sectors, flushes, cpu_ns, wall_ns; };
static struct cost meter;
static int (*base_read)(struct blkdev *, uint64_t, uint32_t, void *);
static int (*base_write)(struct blkdev *, uint64_t, uint32_t, const void *);
static int (*base_flush)(struct blkdev *);
static void unguarded(void) { CHECK(!((space.mutating | space.reserved) & (1u << 2))); }
static int meter_read(struct blkdev *d, uint64_t lba, uint32_t n, void *buf)
{ unguarded(); meter.reads++; meter.read_sectors += n; return base_read(d, lba, n, buf); }
static int meter_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf)
{ unguarded(); meter.writes++; meter.write_sectors += n; return base_write(d, lba, n, buf); }
static int meter_flush(struct blkdev *d) { unguarded(); meter.flushes++; return base_flush(d); }
static uint64_t clock_ns(clockid_t id)
{ struct timespec t; CHECK(!clock_gettime(id, &t)); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
static uint64_t device_us(const struct cost *c)
{
    return (c->reads + c->writes) * T23_REQUEST_US + (c->read_sectors + c->write_sectors) * T23_SECTOR_US +
           c->flushes * T23_FLUSH_US;
}
static uint32_t mapped(const struct pager_map *m)
{ uint32_t n = 0; for (uint32_t r = 0; r < m->runs; r++) n += m->run[r].count; return n; }

/* One extent by either path; the map is part of both. */
static struct cost grow(uint32_t extent, bool old_path, struct pager_map *map)
{
    memset(&meter, 0, sizeof(meter));
    uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID), wall = clock_ns(CLOCK_MONOTONIC);
    if (old_path) {
        for (uint32_t size = extent * PAGER_EXTENT_BYTES; size < (extent + 1) * PAGER_EXTENT_BYTES; size += OLD_STEP)
            CHECK(!vfs_pagefile_extend(&pf.table, pf.handle, size + OLD_STEP));
    }
    CHECK(!pagefile_backend.grow(&pf, extent, map));
    meter.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu;
    meter.wall_ns = clock_ns(CLOCK_MONOTONIC) - wall;
    CHECK(mapped(map) == PAGER_EXTENT_SLOTS);
    return meter;
}
/* fx-hlperf3: count extents behind one barrier (pagefile_backend.reserve),
 * then their maps, which take no barrier of their own. */
static struct cost grow_many(uint32_t first, uint32_t count, struct pager_map *map, uint64_t *map_flushes)
{
    memset(&meter, 0, sizeof(meter));
    uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID), wall = clock_ns(CLOCK_MONOTONIC);
    uint64_t commits = pf.commits;
    CHECK(!pagefile_backend.reserve(&pf, first + count));
    CHECK(pf.commits == commits + 1 && !pf.uncommitted);
    uint64_t flushes = meter.flushes;
    for (uint32_t i = 0; i < count; i++) {
        CHECK(!pagefile_backend.grow(&pf, first + i, &map[i]));
        CHECK(mapped(&map[i]) == PAGER_EXTENT_SLOTS && map[i].runs == 1);
    }
    CHECK(pf.commits == commits + 1);
    *map_flushes = meter.flushes - flushes;
    meter.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu;
    meter.wall_ns = clock_ns(CLOCK_MONOTONIC) - wall;
    return meter;
}
static void add(struct cost *sum, const struct cost *c)
{
    sum->reads += c->reads; sum->read_sectors += c->read_sectors; sum->writes += c->writes;
    sum->write_sectors += c->write_sectors; sum->flushes += c->flushes; sum->cpu_ns += c->cpu_ns; sum->wall_ns += c->wall_ns;
}
static void report(const char *name, uint32_t extent, const struct cost *c, const struct pager_map *m)
{
    printf("TRACE fx-pagergrow %s extent=%u runs=%u reads=%llu/%llu writes=%llu/%llu (requests/sectors) flushes=%llu "
           "device_model_ms=%.1f host_cpu_ms=%.2f\n", name, extent, m->runs,
           (unsigned long long)c->reads, (unsigned long long)c->read_sectors, (unsigned long long)c->writes,
           (unsigned long long)c->write_sectors, (unsigned long long)c->flushes, (double)device_us(c) / 1000.0,
           (double)c->cpu_ns / 1e6);
}

/* fx-pagergrow round 2 (directive item 7, review r1 finding 4): the cost of
 * a growth's one durability barrier while a writer streams. The barrier
 * (FAT_TX_COMMIT, cache_barrier_record) drains every dirty block of the
 * volume's device, then flushes it, with write admission frozen meanwhile
 * (cache.c barrier_run, s->barrier_active). Here a game file is appended
 * before each growth (pending write-behind of 0-4 MiB, cache 16 MiB as on
 * the T23 class of machine) and the growth's device requests are counted.
 * A writer's own writes wait for the barrier (admission frozen): its
 * device time below is how long they wait. */
static uint32_t stream_barrier(uint32_t extent)
{
    pagefile_close(&pf);
    unmount();
    mount(16 * MIB);
    uint32_t existing = 0;
    CHECK(!pagefile_init(&pf, &space, 2, "C:/PAGEFILE.SWP", &f.dev));
    CHECK(!pagefile_backend.open(&pf, &existing) && existing == extent);
    struct pager_map m;
    for (uint32_t i = 0; i < existing; i++) CHECK(!pagefile_backend.grow(&pf, i, &m));
    struct vfs_table game; CHECK(!vfs_table_init(&space, &game, 2));
    int h = vfs_open(&game, "C:/GAME.SAV", VFS_READ | VFS_WRITE | VFS_CREATE, VFS_DENY_NONE, 0); CHECK(h >= 0);
    static uint8_t chunk[64u << 10];
    /* New data (an autosave) and overwrites in place (a file rewritten).
     * Pending new data stays below 1 MiB: the cache writes initialized data
     * out at its 1 MiB boundary (fat-metadata-write-behind.md), so a growth
     * never finds more than that of it, plus the 1 s age of the rest. */
    static const struct { uint32_t kib; bool overwrite; } load[] = {
        { 0, false }, { 256, false }, { 512, false }, { 960, false },
        { 960, true }, { 2048, true }, { 4096, true },
    };
    double base_ms = 0, per_mib = 0, worst_ms = 0;
    uint64_t base_sectors = 0, most_sectors = 0;
    f.dev.read = meter_read; f.dev.write = meter_write; f.dev.flush = meter_flush;
    for (unsigned k = 0; k < sizeof(load) / sizeof(load[0]); k++, extent++) {
        uint64_t position;
        if (load[k].overwrite) CHECK(!vfs_seek(&game, h, 0, VFS_SEEK_SET, &position) && !position);
        for (uint32_t done = 0; done < load[k].kib << 10; done += sizeof(chunk)) {
            memset(chunk, (int)(k * 16 + done / sizeof(chunk)), sizeof(chunk));
            size_t wrote; CHECK(!vfs_write(&game, h, chunk, sizeof(chunk), &wrote) && wrote == sizeof(chunk));
        }
        if (load[k].overwrite) CHECK(!vfs_seek(&game, h, 0, VFS_SEEK_END, &position));
        struct cache_stats st; cache_stats(&cache, &st);
        uint32_t dirty = st.dirty_bytes;
        struct cost c = grow(extent, false, &m);
        double ms = (double)device_us(&c) / 1000.0;
        printf("TRACE fx-pagergrow barrier with %u KiB of %s pending (dirty %u KiB): writes=%llu/%llu flushes=%llu "
               "device_model_ms=%.1f\n", load[k].kib, load[k].overwrite ? "overwrites" : "new game data", dirty >> 10,
               (unsigned long long)c.writes, (unsigned long long)c.write_sectors, (unsigned long long)c.flushes, ms);
        CHECK(m.runs == 1 && c.flushes <= 8);
        /* Every pending sector goes out in the growth's barrier. */
        CHECK(c.write_sectors >= (uint64_t)dirty / 512);
        if (!k) { base_ms = ms; base_sectors = c.write_sectors; }
        else if (c.write_sectors > most_sectors) {
            /* The slope from the largest pending load. */
            most_sectors = c.write_sectors;
            per_mib = (ms - base_ms) * 2048.0 / (double)(c.write_sectors - base_sectors);
            worst_ms = ms;
        }
    }
    f.dev.read = base_read; f.dev.write = base_write; f.dev.flush = base_flush;
    printf("TRACE fx-pagergrow T23 barrier model: %.1f ms with nothing pending, +%.1f ms per MiB of pending writes, "
           "%.1f ms at most here (the cache writes pending data out at 1 MiB; a writer's writes wait as long as the "
           "barrier: admission is frozen)\n", base_ms, per_mib, worst_ms);
    /* Deterministic counts: the drain is the pending data, nothing more. */
    CHECK(per_mib > 50.0 && per_mib < 90.0 && worst_ms < 100.0);
    CHECK(!vfs_commit(&game, h) && !vfs_close(&game, h));
    vfs_table_destroy(&game);
    return extent;
}

/* fx-hlperf3: one growth of GROW_MANY extents (128 MiB, the cap beyond a
 * waiter's own extents) behind one barrier, against one-extent growths on
 * the same mount. The barrier count is per growth; each extent adds its
 * share of reservation steps and FAT writes. With a cache whose dirty
 * budget (an eighth of the cache, at most 1 MiB: cache.c) is smaller than
 * the growth's FAT updates, write-behind runs during the reservation and
 * adds flushes of its own. Returns the next extent index. */
static uint64_t many_flushes; /* the last grow_many_case: flushes and T23 ms behind game I/O */
static double many_io_ms;
static uint32_t grow_many_case(uint32_t extent, size_t cache_bytes, double wake, double step_cpu)
{
    pagefile_close(&pf);
    unmount();
    mount(cache_bytes);
    uint32_t existing = 0;
    CHECK(!pagefile_init(&pf, &space, 2, "C:/PAGEFILE.SWP", &f.dev));
    CHECK(!pagefile_backend.open(&pf, &existing) && existing == extent);
    struct pager_map m, again;
    for (uint32_t i = 0; i < existing; i++) CHECK(!pagefile_backend.grow(&pf, i, &m));
    uint64_t free0, free1, capacity;
    CHECK(!pagefile_backend.space(&pf, &free0, &capacity));
    f.dev.read = meter_read; f.dev.write = meter_write; f.dev.flush = meter_flush;
    struct cost one = grow(extent, false, &m);
    extent++;
    static struct pager_map maps[GROW_MANY];
    uint64_t map_flushes = 0;
    struct cost many = grow_many(extent, GROW_MANY, maps, &map_flushes);
    f.dev.read = base_read; f.dev.write = base_write; f.dev.flush = base_flush;
    /* The maps equal a walk from the first cluster (no carried cursor). */
    memset(&pf.cursor, 0, sizeof(pf.cursor));
    for (uint32_t i = 0; i < GROW_MANY; i++) {
        CHECK(!pagefile_backend.grow(&pf, extent + i, &again) && !memcmp(&again, &maps[i], sizeof(again)));
        if (i) CHECK(maps[i].run[0].lba == maps[i - 1].run[0].lba + (uint64_t)PAGER_EXTENT_BYTES / 512);
    }
    extent += GROW_MANY;
    CHECK(!pagefile_backend.space(&pf, &free1, &capacity));
    CHECK(free1 == free0 - (uint64_t)(GROW_MANY + 1) * PAGER_EXTENT_BYTES);
    /* T23 time from counts (as above): device, a wake-up per flush, the
     * f0-49 per-extent processor share; and every flush behind 200 ms of
     * game I/O (fx-hlperf2: the trial's 506-960 ms per growth). */
    double io = 200.0 - T23_FLUSH_US / 1000.0;
    double many_ms = (double)device_us(&many) / 1000.0 + (double)many.flushes * wake + step_cpu * GROW_MANY;
    double one_ms = (double)device_us(&one) / 1000.0 + (double)one.flushes * wake + step_cpu;
    double many_io = many_ms + (double)many.flushes * io, ones_io = GROW_MANY * (one_ms + (double)one.flushes * io);
    printf("TRACE fx-hlperf3 cache %u MiB: one growth of %u extents writes=%llu/%llu (requests/sectors) flushes=%llu "
           "(maps %llu) device_model_ms=%.1f host_cpu_ms=%.2f; one extent writes=%llu/%llu flushes=%llu "
           "device_model_ms=%.1f\n", (unsigned)(cache_bytes >> 20), GROW_MANY, (unsigned long long)many.writes,
           (unsigned long long)many.write_sectors, (unsigned long long)many.flushes,
           (unsigned long long)map_flushes, (double)device_us(&many) / 1000.0, (double)many.cpu_ns / 1e6,
           (unsigned long long)one.writes, (unsigned long long)one.write_sectors, (unsigned long long)one.flushes,
           (double)device_us(&one) / 1000.0);
    printf("TRACE fx-hlperf3 cache %u MiB, T23 from counts: one growth of %u extents %.1f ms, %.1f ms with every flush "
           "behind 200 ms of game I/O; %u one-extent growths %.1f ms, %.1f ms\n", (unsigned)(cache_bytes >> 20),
           GROW_MANY, many_ms, many_io, GROW_MANY, GROW_MANY * one_ms, ones_io);
    /* The maps take no flush. With the T23-class cache the growth takes no
     * more flushes than one extent's; with any cache, fewer than separate
     * growths, and less time behind game I/O. */
    CHECK(!map_flushes && many.flushes < GROW_MANY * one.flushes && many_io < ones_io);
    if (cache_bytes >= 16 * MIB) CHECK(many.flushes <= one.flushes && many_io * 3 < ones_io);
    many_flushes = many.flushes; many_io_ms = many_io;
    printf("PASS fx-hlperf3 cache %u MiB: %u extents in one growth (one commit barrier), %llu flushes (one extent: %llu), "
           "maps none\n",
           (unsigned)(cache_bytes >> 20), GROW_MANY, (unsigned long long)many.flushes, (unsigned long long)one.flushes);
    return extent;
}
/* fx-hlperf3 review r1 (finding 3): a cap derived from the cache's live
 * ordered budget instead of PAGER_GROW_MAX_EXTENTS. A 2 MiB cache (dirty
 * budget 256 KiB, ordered limit 512 KiB) holds the FAT updates of about two
 * extents; here the same GROW_MANY extents are reserved in chunks of two
 * (one barrier each) on the same mount kind as grow_many_case's one
 * reservation. The cache drains at its ordered limit either way, so the
 * smaller chunks add barriers without removing drains. */
static uint32_t grow_chunked_case(uint32_t extent, size_t cache_bytes, uint32_t chunk, double wake, double step_cpu)
{
    pagefile_close(&pf);
    unmount();
    mount(cache_bytes);
    uint32_t existing = 0;
    CHECK(!pagefile_init(&pf, &space, 2, "C:/PAGEFILE.SWP", &f.dev));
    CHECK(!pagefile_backend.open(&pf, &existing) && existing == extent);
    struct pager_map m;
    for (uint32_t i = 0; i < existing; i++) CHECK(!pagefile_backend.grow(&pf, i, &m));
    uint64_t commits = pf.commits, reservations = 0;
    memset(&meter, 0, sizeof(meter));
    f.dev.read = meter_read; f.dev.write = meter_write; f.dev.flush = meter_flush;
    for (uint32_t done = 0; done < GROW_MANY; ) {
        uint32_t n = GROW_MANY - done < chunk ? GROW_MANY - done : chunk;
        CHECK(!pagefile_backend.reserve(&pf, extent + done + n));
        reservations++;
        for (uint32_t i = 0; i < n; i++) {
            CHECK(!pagefile_backend.grow(&pf, extent + done + i, &m));
            CHECK(mapped(&m) == PAGER_EXTENT_SLOTS && m.runs == 1);
        }
        done += n;
    }
    f.dev.read = base_read; f.dev.write = base_write; f.dev.flush = base_flush;
    struct cost c = meter;
    CHECK(pf.commits == commits + reservations && !pf.uncommitted);
    double io = 200.0 - T23_FLUSH_US / 1000.0;
    double ms = (double)device_us(&c) / 1000.0 + (double)c.flushes * wake + step_cpu * GROW_MANY;
    double with_io = ms + (double)c.flushes * io;
    printf("TRACE fx-hlperf3 review r1 cache %u MiB: %u extents in %llu reservations of at most %u: flushes=%llu "
           "(one reservation: %llu), T23 from counts %.1f ms behind game I/O (one reservation: %.1f ms)\n",
           (unsigned)(cache_bytes >> 20), GROW_MANY, (unsigned long long)reservations, chunk,
           (unsigned long long)c.flushes, (unsigned long long)many_flushes, with_io, many_io_ms);
    CHECK(c.flushes >= many_flushes && with_io >= many_io_ms);
    printf("PASS fx-hlperf3 review r1 cache %u MiB: reservations of %u (the cap its live budget gives) take %llu "
           "flushes, no fewer than one reservation of %u (%llu)\n", (unsigned)(cache_bytes >> 20), chunk,
           (unsigned long long)c.flushes, GROW_MANY, (unsigned long long)many_flushes);
    return extent + GROW_MANY;
}
int main(int argc, char **argv)
{
    CHECK(argc == 2);
    shape(argv[1]);
    CHECK(!fake_open(&f, argv[1]));
    mount(2 * MIB);
    uint64_t free0, capacity;
    uint32_t existing = 9;
    CHECK(!pagefile_init(&pf, &space, 2, "C:/PAGEFILE.SWP", &f.dev));
    CHECK(!pagefile_backend.open(&pf, &existing) && !existing && pf.cluster_bytes == 4096);
    struct pager_map m;
    int first = pagefile_backend.grow(&pf, 0, &m);
    printf("TRACE fx-pagergrow first extent result=%d runs=%u first_lba=%llu\n", first, m.runs, (unsigned long long)m.run[0].lba);
    CHECK(!first && m.runs == 1); /* boot 187: existing=1 */
    CHECK(!pagefile_backend.space(&pf, &free0, &capacity));
    CHECK(free0 == ((uint64_t)T23_CLUSTERS_FREE - PAGER_EXTENT_BYTES / 4096) * 4096);
    base_read = f.dev.read; base_write = f.dev.write; base_flush = f.dev.flush;
    f.dev.read = meter_read; f.dev.write = meter_write; f.dev.flush = meter_flush;
    struct cost old = { 0 }, now = { 0 };
    uint32_t extent = 1;
    for (unsigned i = 0; i < EXTENTS; i++, extent++) {
        struct cost c = grow(extent, true, &m); report("f0-49", extent, &c, &m);
        CHECK(m.runs == 1); add(&old, &c);
    }
    uint64_t commits = pf.commits, worst_new_us = 0;
    for (unsigned i = 0; i < EXTENTS; i++, extent++) {
        struct cost c = grow(extent, false, &m); report("fx-pagergrow", extent, &c, &m);
        CHECK(m.runs == 1); add(&now, &c);
        if (device_us(&c) > worst_new_us) worst_new_us = device_us(&c);
    }
    f.dev.read = base_read; f.dev.write = base_write; f.dev.flush = base_flush;
    CHECK(pf.commits == commits + EXTENTS && !pf.uncommitted);
    /* The map cursor: a walk from the first cluster maps the same runs the
     * carried cursor mapped; it stays on the last cluster and moves to the
     * chain generation a reservation stamps; a stale one is never carried. */
    struct pager_map last = m, again;
    memset(&pf.cursor, 0, sizeof(pf.cursor));
    CHECK(!pagefile_backend.grow(&pf, extent - 1, &again) && !memcmp(&again, &last, sizeof(again)));
    struct fat_entry entry; CHECK(!vfs_handle_stat(&pf.table, pf.handle, &entry, 0));
    struct vfs_pagefile_cursor at = pf.cursor, stale;
    CHECK(at.cluster && at.index == extent * (PAGER_EXTENT_BYTES / 4096) - 1 && at.generation == entry.chain_generation);
    CHECK(!vfs_pagefile_reserve(&pf.table, pf.handle, extent * PAGER_EXTENT_BYTES + PAGER_GROW_STEP, &pf.cursor));
    CHECK(!vfs_handle_stat(&pf.table, pf.handle, &entry, 0));
    CHECK(entry.chain_generation != at.generation && pf.cursor.generation == entry.chain_generation &&
          pf.cursor.index == at.index && pf.cursor.cluster == at.cluster);
    stale = at;
    CHECK(!vfs_pagefile_reserve(&pf.table, pf.handle, extent * PAGER_EXTENT_BYTES + 2 * PAGER_GROW_STEP, &stale));
    CHECK(!memcmp(&stale, &at, sizeof(at)));
    CHECK(!vfs_pagefile_commit(&pf.table, pf.handle));
    CHECK(!vfs_pagefile_trim(&pf.table, pf.handle, extent * PAGER_EXTENT_BYTES));
    CHECK(!vfs_handle_stat(&pf.table, pf.handle, &entry, 0) && entry.size == extent * PAGER_EXTENT_BYTES);
    CHECK(!pagefile_backend.grow(&pf, extent - 1, &again) && !memcmp(&again, &last, sizeof(again)));
    uint64_t free1; CHECK(!pagefile_backend.space(&pf, &free1, &capacity));
    CHECK(free1 == free0 - (uint64_t)2 * EXTENTS * PAGER_EXTENT_BYTES);
    /* Per extent, averaged over three. */
    double old_dev = (double)device_us(&old) / 1000.0 / EXTENTS, new_dev = (double)device_us(&now) / 1000.0 / EXTENTS;
    double old_cpu = (double)old.cpu_ns / 1e6 / EXTENTS, new_cpu = (double)now.cpu_ns / 1e6 / EXTENTS;
    double old_flushes = (double)old.flushes / EXTENTS, new_flushes = (double)now.flushes / EXTENTS;
    double rest = (double)T23_EXTENT_MS - old_dev, ratio = new_cpu / old_cpu;
    CHECK(rest > 0 && old_cpu > 0);
    /* Upper bound: the whole rest is processor time of the file system. */
    double upper = new_dev + rest * ratio;
    /* Split: rest = flushes * w + steps * k * w, k = step gap / inner gap - 1. */
    double k = (double)T23_STEP_GAP_X100 / T23_INNER_GAP_X100 - 1.0;
    double wake = rest / (old_flushes + OLD_STEPS * k), step_cpu = OLD_STEPS * k * wake;
    double split = new_dev + new_flushes * wake + step_cpu * ratio;
    printf("TRACE fx-pagergrow per 16 MiB extent: f0-49 %.1f flushes, %.1f write requests, device %.1f ms, host CPU %.2f ms; "
           "fx-pagergrow %.1f flushes, %.1f write requests, device %.1f ms, host CPU %.2f ms (x%.3f)\n",
           old_flushes, (double)old.writes / EXTENTS, old_dev, old_cpu, new_flushes, (double)now.writes / EXTENTS, new_dev, new_cpu, ratio);
    printf("TRACE fx-pagergrow T23 f0-49: %u ms measured = %.1f ms device + %.1f ms rest (split: %.0f wake-ups of %.2f ms, "
           "%.1f ms file system processor time)\n", T23_EXTENT_MS, old_dev, rest, old_flushes, wake, step_cpu);
    printf("TRACE fx-pagergrow T23 fx-pagergrow: split %.1f ms (device %.1f + %.0f wake-ups %.1f + processor %.1f); "
           "upper bound %.1f ms (device %.1f + processor %.1f)\n", split, new_dev, new_flushes, new_flushes * wake,
           step_cpu * ratio, upper, new_dev, rest * ratio);
    /* With game I/O queued in front of each new-path flush (boot 187's
     * slowest pager barrier during the level load: 200 ms), an extent pays
     * that a few times, the f0-49 path up to 256 times. */
    printf("TRACE fx-pagergrow T23 with every new-path flush behind 200 ms of game I/O: %.1f ms\n",
           split + new_flushes * (200.0 - T23_FLUSH_US / 1000.0));
    /* fx-pagergrow round 2 (review r1 finding 6): the assertions are
     * deterministic counts. The host processor-time ratio (ratio, split,
     * upper above) depends on host load and the ASan build, so it is only
     * reported. The counted bound credits the new path with no processor
     * saving at all: the old path's whole step processor time, plus one
     * wake-up per new-path flush, plus the new path's device time. */
    double counted = new_dev + new_flushes * wake + step_cpu;
    printf("TRACE fx-pagergrow T23 fx-pagergrow, counts only (no processor saving credited): %.1f ms "
           "(device %.1f + %.0f wake-ups %.1f + processor %.1f)\n", counted, new_dev, new_flushes, new_flushes * wake,
           step_cpu);
    CHECK(new_flushes <= 8 && old_flushes >= 4 * OLD_STEPS && (double)now.writes / EXTENTS <= 64);
    CHECK((double)now.write_sectors / EXTENTS <= 128 && now.reads <= old.reads);
    CHECK(new_dev * 10 < old_dev);              /* device time: a tenth of the f0-49 path or less */
    CHECK(counted < 150.0);                     /* fx-pagergrow target, on the boot-187 split, from counts */
    extent = stream_barrier(extent);
    /* fx-hlperf3: one growth of GROW_MANY extents against one-extent
     * growths, with the T23-class 16 MiB cache and the 2 MiB one above. */
    extent = grow_many_case(extent, 16 * MIB, wake, step_cpu);
    extent = grow_many_case(extent, 2 * MIB, wake, step_cpu);
    extent = grow_chunked_case(extent, 2 * MIB, 2, wake, step_cpu); /* fx-hlperf3 review r1 */
    pagefile_close(&pf);
    unmount();
    struct scan_result r = independent_scan(f.fd, 0);
    CHECK(!r.crosslinks && !r.corrupt && !r.lost && !r.divergent);
    fake_close(&f);
    CHECK(!blk_request_pool_host_cleanup());
    printf("PASS fx-pagergrow T23-shaped growth: %.1f ms per 16 MiB extent from counts (%.1f ms with the host "
           "processor ratio, upper bound %.1f ms; f0-49: %u ms measured), %.1f flushes instead of %.1f, worst device "
           "share %.1f ms, checks=%u\n", counted, split, upper, T23_EXTENT_MS, new_flushes, old_flushes,
           (double)worst_new_us / 1000.0, checks);
    return 0;
}
