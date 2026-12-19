/* fx-fatchain: live FAT chains that ended in free entries while the swap
 * file grew (trial boot 193, Half-Life save: "[storage] readonly
 * reason=write_chain file=c0a0b.HL1 cluster=0").
 *
 *   test_fatchain interleave IMAGE
 *     Deterministic. The pager's cache-accepted reservation (FAT_TX_RESERVE
 *     flag, fx-pagergrow: metadata write-behind, four FAT sectors per
 *     chunk) runs with a guard whose suspend callback lets a game append
 *     run exactly while the pager has given the writer turn up. Before the
 *     fix the chunk publication inside writesec gave the turn up after the
 *     caller had read the next FAT sector, so the game's links in that
 *     sector were merged back to the pager's stale zeros (copy 0 only) and
 *     the pager then claimed the game's cluster again.
 *   test_fatchain stress IMAGE SEED SHRINK
 *     Bounded: pagefile_backend.grow (the production pager path) against
 *     a Half-Life style save writer (mkdir, delete, create, chunked
 *     appends) on the production VFS, FAT and cache with device jitter.
 *   test_fatchain readonly IMAGE
 *     A chain that runs into a free cluster during a session: one clear
 *     record naming the file, no further device writes, no hang at
 *     unmount; the next mount sees the damage; the ScanDisk engine truncates
 *     the file at its last valid cluster and saves the tail as a .CHK file.
 *   test_fatchain allocwin IMAGE (round 2)
 *     Deterministic. A truncate of a file over 1 MiB (replace -> allocate)
 *     passes allocate()'s 256-claim barrier, which gives the turn up while
 *     a save append runs; allocate() must not claim the cluster it read free
 *     before the barrier (cross-link before the fix).
 *   test_fatchain datayield IMAGE (round 2)
 *     A 1 MiB data write still gives the writer turn up while its owned
 *     data chunks wait for the cache (f1-89 A1 item 4).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "pagefile.h"
#include "fat.h"
#include "fake.h"
#include "scan.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <time.h>
/* The ABI header (via scandisk.h) redefines a few libc macros; include it
 * last, as tests/host/fs/scandisk_tool.c does. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "scandisk.h"
#pragma clang diagnostic pop
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL fatchain:%d %s\n", __LINE__, #x); exit(1); } } while (0)
#define MIB (1024u * 1024u)
static struct block_cache cache;
static struct fat_volume vol;
static struct fake f;
static atomic_uint readonly_records, delay_seed;
static char first_record[256];
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

void klog(const char *fmt, ...)
{
    if (strncmp(fmt, "[storage] readonly", 18)) return;
    char line[256]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    pthread_mutex_lock(&log_lock);
    unsigned n = atomic_fetch_add(&readonly_records, 1);
    if (!n) snprintf(first_record, sizeof(first_record), "%s", line);
    if (n < 4) fprintf(stderr, "TRACE fatchain klog %s\n", line);
    pthread_mutex_unlock(&log_lock);
}
static unsigned rnd(void)
{
    unsigned x = atomic_fetch_add(&delay_seed, 0x9e3779b9u);
    x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; return x;
}
static atomic_bool jitter_on;
void fs_host_service(void) { if (atomic_load(&jitter_on) && rnd() % 4 == 0) sched_yield(); }
static uint8_t pattern(unsigned file, unsigned round, uint32_t at) { return (uint8_t)(file * 31u + round * 7u + at * 13u + (at >> 9)); }

/* ---- direct transactions -------------------------------------------- */
static int nop_enter(void *c) { (void)c; return 0; }
static void nop_leave(void *c) { (void)c; }
static const struct fat_transaction_guard plain = { .enter = nop_enter, .leave = nop_leave, .retire = nop_leave };
static int call(struct fat_transaction_args a, const struct fat_transaction_guard *g)
{
    a.sequence = vol.mutation_sequence;
    return fat_transaction_run(&vol, &a, g);
}
static uint32_t cb;
static struct fat_entry game_file, page_file;
static uint8_t cluster_buf[64 * 1024];
static int append_cluster(unsigned index)
{
    for (uint32_t i = 0; i < cb; i++) cluster_buf[i] = pattern(1, index, i);
    size_t done = 0;
    int e = call((struct fat_transaction_args){ .op = FAT_TX_WRITE, .entry = &game_file, .position = game_file.size,
                                                .data = cluster_buf, .size = cb, .done = &done }, &plain);
    return e ? e : done == cb ? 0 : -FS_EIO;
}
static uint32_t chain_length(uint32_t first)
{
    uint32_t n = 0, c = first;
    while (c >= 2 && c < vol.clusters + 2 && n <= vol.clusters) {
        n++;
        uint32_t next; CHECK(!fat_get_cluster(&vol, c, &next));
        if (next >= 0x0ffffff8u) break;
        c = next;
    }
    return n;
}
static void mount_volume(void)
{
    CHECK(!cache_init(&cache, 2 * MIB));
    CHECK(!fat_mount(&vol, &cache, &f.dev, 0, f.dev.capacity, true));
    cb = (uint32_t)vol.spc * 512u;
    CHECK(cb <= sizeof(cluster_buf));
}
static void warm_fat(unsigned sectors)
{
    uint8_t b[512];
    for (unsigned copy = 0; copy < vol.fats; copy++)
        for (unsigned s = 0; s < sectors; s++)
            CHECK(!cache_read(&cache, &f.dev, vol.start + vol.reserved + (uint64_t)copy * vol.fat_sectors + s, b));
}
static void check_game_contents(unsigned clusters)
{
    struct fat_entry e; CHECK(!fat_lookup(&vol, vol.root, "c0a0b.HL1", &e));
    CHECK(e.size == clusters * cb);
    CHECK(chain_length(e.first) == clusters);
    for (unsigned k = 0; k < clusters; k++) {
        size_t done = 0;
        CHECK(!fat_read(&vol, &e, (uint64_t)k * cb, cluster_buf, cb, &done) && done == cb);
        for (uint32_t i = 0; i < cb; i++) CHECK(cluster_buf[i] == pattern(1, k, i));
    }
}

/* ---- interleave --------------------------------------------------------- */
static unsigned suspensions, appended, append_errors, game_clusters, append_limit = 8;
static void *game_append(void *arg)
{
    (void)arg;
    int e = append_cluster(game_clusters);
    if (e) { append_errors++; fprintf(stderr, "TRACE fatchain interleaved append e=%d\n", e); }
    else { appended++; game_clusters++; }
    return 0;
}
/* The pager gives the writer turn up: another writer (a thread, as on the
 * machine) appends one cluster to the save file before it resumes. */
static void turn_suspend(void *ctx)
{
    (void)ctx;
    suspensions++;
    if (appended + append_errors >= append_limit) return;
    pthread_t t; CHECK(!pthread_create(&t, 0, game_append, 0)); CHECK(!pthread_join(t, 0));
}
static void turn_resume(void *ctx) { (void)ctx; }
static int turn_try_resume(void *ctx) { (void)ctx; return 1; }

static int interleave(const char *image)
{
    CHECK(!fake_open(&f, image));
    mount_volume();
    CHECK(!vol.readonly && vol.type == 32 && vol.fats == 2 && vol.spc == 8);
    /* The save file holds two clusters near the start of the FAT. */
    CHECK(!call((struct fat_transaction_args){ .op = FAT_TX_CREATE, .directory = vol.root, .name = "c0a0b.HL1", .entry = &game_file }, &plain));
    for (game_clusters = 0; game_clusters < 2; game_clusters++) CHECK(!append_cluster(game_clusters));
    CHECK(!call((struct fat_transaction_args){ .op = FAT_TX_CREATE, .directory = vol.root, .name = "PAGEFILE.SWP", .entry = &page_file }, &plain));
    CHECK(!fat_commit(&vol));
    /* Resident FAT sectors: every image of the reservation has its base
     * (the merging publication the machine runs) and no cold read gives
     * the turn up early. */
    warm_fat(16);
    /* One 1 MiB pager step (256 clusters, vfs.c pagefile_extend) from
     * cluster 576: FAT sectors 4, 5 and 6 of both copies, six images, so
     * writesec publishes a four-sector chunk when it reaches sector 6 of
     * copy 0 (cost CACHE_HINT, limit 4). The game's next cluster is the
     * first unclaimed free one, in that same sector. */
    vol.next_free = 576;
    const struct fat_transaction_guard pager = { .enter = nop_enter, .leave = nop_leave, .retire = nop_leave,
        .suspend = turn_suspend, .resume = turn_resume, .try_resume = turn_try_resume };
    int e = call((struct fat_transaction_args){ .op = FAT_TX_RESERVE, .entry = &page_file,
                                                .capacity = 256u * cb, .flag = true }, &pager);
    printf("TRACE fatchain interleave reserve=%d suspensions=%u appended=%u append_errors=%u readonly=%d records=%u\n",
           e, suspensions, appended, append_errors, vol.readonly, atomic_load(&readonly_records));
    CHECK(!e && !append_errors && appended >= 1);
    CHECK(page_file.size == 256u * cb);
    CHECK(!fat_commit(&vol));
    /* The save goes on: the next append walks the chain to its tail
     * (write_chain on the machine when a link had been lost). */
    CHECK(!append_cluster(game_clusters)); game_clusters++;
    CHECK(!fat_commit(&vol));
    CHECK(!vol.readonly && !atomic_load(&readonly_records));
    CHECK(chain_length(page_file.first) == 256);
    CHECK(!fat_unmount(&vol)); cache_destroy(&cache);
    struct scan_result r = independent_scan(f.fd, 0), r1 = independent_scan(f.fd, 1);
    printf("TRACE fatchain interleave scan crosslinks=%u corrupt=%u lost=%u divergent=%u dirty=%u files=%u copy1_corrupt=%u\n",
           r.crosslinks, r.corrupt, r.lost, r.divergent, r.dirty, r.files, r1.corrupt);
    CHECK(!r.crosslinks && !r.corrupt && !r.lost && !r.divergent && !r.dirty && !r1.corrupt);
    /* A fresh mount reads the save back intact and stays writable. */
    mount_volume(); CHECK(!vol.readonly);
    check_game_contents(game_clusters);
    struct fat_entry p; CHECK(!fat_lookup(&vol, vol.root, "PAGEFILE.SWP", &p)); CHECK(chain_length(p.first) == 256);
    CHECK(!fat_unmount(&vol)); cache_destroy(&cache);
    fake_close(&f);
    printf("PASS fatchain interleave (pager chunk publication against a save append; %u suspension(s), %u interleaved append(s))\n",
           suspensions, appended);
    return 0;
}

/* ---- allocwin (round 2) ---------------------------------------------------- */
/* allocate() at its 256-claim barrier: SetEndOfFile on a file over 1 MiB
 * (FAT_TX_TRUNCATE, fat_truncate -> replace -> allocate, also the boot-log
 * reserve) copies the file into a new chain. The barrier's merging
 * publication gives the writer turn up and a save append runs. Before the
 * fix allocate() then claimed the cluster it had read free before the
 * barrier, which the append had just taken: the two files shared clusters
 * and the truncated file was cut at exactly 256 clusters. */
static struct fat_entry big_file;
static uint8_t big_buf[100 * 8 * 512];
static void check_big_contents(uint32_t clusters)
{
    struct fat_entry e; CHECK(!fat_lookup(&vol, vol.root, "BIG.DAT", &e));
    CHECK(e.size == clusters * cb && chain_length(e.first) == clusters);
    for (uint32_t k = 0; k < clusters; k++) {
        size_t done = 0;
        CHECK(!fat_read(&vol, &e, (uint64_t)k * cb, cluster_buf, cb, &done) && done == cb);
        for (uint32_t i = 0; i < cb; i++) CHECK(cluster_buf[i] == 0x5a);
    }
}
static int allocwin(const char *image)
{
    CHECK(!fake_open(&f, image));
    mount_volume();
    CHECK(!vol.readonly && vol.type == 32 && vol.spc == 8);
    CHECK(sizeof(big_buf) == 100u * cb);
    CHECK(!call((struct fat_transaction_args){ .op = FAT_TX_CREATE, .directory = vol.root, .name = "c0a0b.HL1", .entry = &game_file }, &plain));
    for (game_clusters = 0; game_clusters < 2; game_clusters++) CHECK(!append_cluster(game_clusters));
    CHECK(!call((struct fat_transaction_args){ .op = FAT_TX_CREATE, .directory = vol.root, .name = "BIG.DAT", .entry = &big_file }, &plain));
    memset(big_buf, 0x5a, sizeof(big_buf));
    for (unsigned k = 0; k < 3; k++) {
        size_t done = 0;
        CHECK(!call((struct fat_transaction_args){ .op = FAT_TX_WRITE, .entry = &big_file, .position = big_file.size,
                                                   .data = big_buf, .size = sizeof(big_buf), .done = &done }, &plain));
        CHECK(done == sizeof(big_buf));
    }
    CHECK(big_file.size == 300u * cb);
    CHECK(!fat_commit(&vol));
    warm_fat(16);
    const struct fat_transaction_guard g = { .enter = nop_enter, .leave = nop_leave, .retire = nop_leave,
        .suspend = turn_suspend, .resume = turn_resume, .try_resume = turn_try_resume };
    /* 290 > 256 clusters: replace() -> allocate(290) passes the barrier. */
    int e = call((struct fat_transaction_args){ .op = FAT_TX_TRUNCATE, .entry = &big_file, .position = 290u * cb }, &g);
    int commit = fat_commit(&vol);
    printf("TRACE fatchain allocwin truncate=%d commit=%d suspensions=%u appended=%u append_errors=%u readonly=%d records=%u\n",
           e, commit, suspensions, appended, append_errors, vol.readonly, atomic_load(&readonly_records));
    int unmount = fat_unmount(&vol); cache_destroy(&cache);
    struct scan_result r = independent_scan(f.fd, 0);
    printf("TRACE fatchain allocwin scan crosslinks=%u corrupt=%u lost=%u divergent=%u dirty=%u files=%u\n",
           r.crosslinks, r.corrupt, r.lost, r.divergent, r.dirty, r.files);
    CHECK(!e && !commit && !unmount && !append_errors && appended >= 1);
    CHECK(!r.crosslinks && !r.corrupt && !r.lost && !r.divergent && !r.dirty);
    CHECK(big_file.size == 290u * cb);
    /* Both files read back intact from a fresh mount. */
    mount_volume(); CHECK(!vol.readonly);
    check_game_contents(game_clusters);
    check_big_contents(290);
    CHECK(!fat_unmount(&vol)); cache_destroy(&cache);
    fake_close(&f);
    printf("PASS fatchain allocwin (allocate's 256-claim barrier against a save append; %u suspension(s), %u interleaved append(s))\n",
           suspensions, appended);
    return 0;
}

/* ---- datayield (round 2) ---------------------------------------------------- */
/* f1-89 Amendment 1 item 4: a data write gives the writer turn up while its
 * owned data chunks wait for the cache. The round 1 fix held the turn for
 * every chunk (6 yields per 1 MiB write instead of 134); only a chunk
 * published before a shared (non-fill) image arrives keeps it. One 1 MiB
 * FAT_TX_WRITE (256 clusters, 2048 data sectors in chunks of at most
 * FAT_TX_SECTORS = 16) must yield at least once per two chunks. */
#define DATAYIELD_MIN 64u
static int datayield(const char *image)
{
    CHECK(!fake_open(&f, image));
    mount_volume();
    CHECK(!vol.readonly && vol.type == 32 && vol.spc == 8);
    struct fat_entry data_file;
    CHECK(!call((struct fat_transaction_args){ .op = FAT_TX_CREATE, .directory = vol.root, .name = "DATA.BIN", .entry = &data_file }, &plain));
    CHECK(!fat_commit(&vol));
    warm_fat(16);
    static uint8_t mib[MIB];
    for (uint32_t i = 0; i < MIB; i++) mib[i] = pattern(2, 0, i);
    append_limit = 0; /* count the yields only */
    const struct fat_transaction_guard g = { .enter = nop_enter, .leave = nop_leave, .retire = nop_leave,
        .suspend = turn_suspend, .resume = turn_resume, .try_resume = turn_try_resume };
    size_t done = 0;
    int e = call((struct fat_transaction_args){ .op = FAT_TX_WRITE, .entry = &data_file, .position = 0,
                                                .data = mib, .size = MIB, .done = &done }, &g);
    printf("TRACE fatchain datayield write=%d done=%zu suspensions=%u min=%u\n", e, done, suspensions, DATAYIELD_MIN);
    CHECK(!e && done == MIB && data_file.size == MIB);
    CHECK(suspensions >= DATAYIELD_MIN);
    CHECK(!fat_commit(&vol));
    CHECK(!fat_unmount(&vol)); cache_destroy(&cache);
    struct scan_result r = independent_scan(f.fd, 0);
    CHECK(!r.crosslinks && !r.corrupt && !r.lost && !r.divergent && !r.dirty);
    mount_volume(); CHECK(!vol.readonly);
    struct fat_entry back; CHECK(!fat_lookup(&vol, vol.root, "DATA.BIN", &back));
    CHECK(back.size == MIB && chain_length(back.first) == MIB / cb);
    static uint8_t check[MIB];
    done = 0; CHECK(!fat_read(&vol, &back, 0, check, MIB, &done) && done == MIB && !memcmp(check, mib, MIB));
    CHECK(!fat_unmount(&vol)); cache_destroy(&cache);
    fake_close(&f);
    printf("PASS fatchain datayield (a 1 MiB data write gives the writer turn up %u times)\n", suspensions);
    return 0;
}

/* ---- stress -------------------------------------------------------------- */
static struct vfs space;
static struct pagefile pf;
static atomic_bool stop;
static atomic_uint pager_grows, pager_shrinks, pager_errors, game_writes, game_errors;
static unsigned shrink_mode, rounds_limit = 12;
static int (*base_read)(struct blkdev *, uint64_t, uint32_t, void *);
static int (*base_write)(struct blkdev *, uint64_t, uint32_t, const void *);
static void jitter(void)
{
    unsigned r = rnd() % 8;
    if (r < 3) sched_yield();
    else if (r < 5) { struct timespec t = { 0, (long)(rnd() % 200) * 1000 }; nanosleep(&t, 0); }
}
static int slow_read(struct blkdev *d, uint64_t lba, uint32_t n, void *buf) { jitter(); return base_read(d, lba, n, buf); }
static int slow_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf) { jitter(); return base_write(d, lba, n, buf); }
static void *pager(void *arg)
{
    (void)arg;
    struct pager_map m;
    uint32_t extent = 1;
    while (!atomic_load(&stop)) {
        int e = pagefile_backend.grow(&pf, extent, &m);
        if (e) { if (atomic_fetch_add(&pager_errors, 1) < 4) fprintf(stderr, "TRACE fatchain pager grow extent=%u e=%d\n", extent, e); break; }
        atomic_fetch_add(&pager_grows, 1);
        if (++extent < 9) continue;
        if (!shrink_mode) break;
        e = pagefile_backend.shrink(&pf, 1);
        if (e) { atomic_fetch_add(&pager_errors, 1); fprintf(stderr, "TRACE fatchain pager shrink e=%d\n", e); break; }
        atomic_fetch_add(&pager_shrinks, 1);
        extent = 1;
    }
    return 0;
}
static void *game(void *arg)
{
    (void)arg;
    struct vfs_table t; CHECK(!vfs_table_init(&space, &t, 2));
    static uint8_t buf[96 * 1024];
    int e = vfs_mkdir(&t, "C:/VALVE", 0); CHECK(!e || e == -FS_EEXIST);
    for (unsigned round = 0; round < rounds_limit && !atomic_load(&stop); round++) {
        e = vfs_mkdir(&t, "C:/VALVE/SAVE", 0); /* Half-Life: CreateDirectory, error 183 after the first */
        if (e && e != -FS_EEXIST) { fprintf(stderr, "TRACE fatchain game mkdir e=%d\n", e); atomic_fetch_add(&game_errors, 1); break; }
        char path[96];
        for (unsigned k = 1; k <= 3; k++) {
            snprintf(path, sizeof(path), "C:/VALVE/SAVE/c0a0b.HL%u", k);
            e = vfs_delete(&t, path);
            if (e && e != -FS_ENOENT) { fprintf(stderr, "TRACE fatchain game delete e=%d\n", e); atomic_fetch_add(&game_errors, 1); goto out; }
        }
        for (unsigned k = 1; k <= 3; k++) {
            snprintf(path, sizeof(path), "C:/VALVE/SAVE/c0a0b.HL%u", k);
            int h = vfs_open(&t, path, VFS_CREATE | VFS_WRITE | VFS_READ | VFS_TRUNCATE, VFS_DENY_NONE, 0);
            if (h < 0) { fprintf(stderr, "TRACE fatchain game open %s e=%d\n", path, h); atomic_fetch_add(&game_errors, 1); goto out; }
            uint32_t total = 64 * 1024 + rnd() % (900 * 1024), at = 0;
            while (at < total) {
                uint32_t chunk = 512 + rnd() % (sizeof(buf) - 512);
                if (chunk > total - at) chunk = total - at;
                for (uint32_t i = 0; i < chunk; i++) buf[i] = pattern(k, round, at + i);
                size_t done = 0;
                e = vfs_write(&t, h, buf, chunk, &done);
                if (e || done != chunk) {
                    fprintf(stderr, "TRACE fatchain game write %s at=%u e=%d done=%zu\n", path, at, e, done);
                    atomic_fetch_add(&game_errors, 1); (void)vfs_close(&t, h); goto out;
                }
                at += chunk; atomic_fetch_add(&game_writes, 1);
            }
            e = vfs_close(&t, h);
            if (e) { fprintf(stderr, "TRACE fatchain game close e=%d\n", e); atomic_fetch_add(&game_errors, 1); goto out; }
        }
    }
out:
    vfs_table_destroy(&t);
    return 0;
}
static int stress(const char *image, unsigned seed, unsigned shrink)
{
    atomic_store(&delay_seed, seed); shrink_mode = shrink; atomic_store(&jitter_on, true);
    CHECK(!fake_open(&f, image));
    base_read = f.dev.read; base_write = f.dev.write;
    f.dev.read = slow_read; f.dev.write = slow_write;
    mount_volume(); CHECK(!vol.readonly);
    vfs_init(&space); CHECK(!vfs_attach(&space, 2, &vol));
    uint32_t existing = 0;
    CHECK(!pagefile_init(&pf, &space, 2, "C:/PAGEFILE.SWP", &f.dev));
    CHECK(!pagefile_backend.open(&pf, &existing));
    struct pager_map m; CHECK(!pagefile_backend.grow(&pf, 0, &m));
    pthread_t p, g;
    CHECK(!pthread_create(&p, 0, pager, 0));
    CHECK(!pthread_create(&g, 0, game, 0));
    CHECK(!pthread_join(g, 0));
    atomic_store(&stop, true);
    CHECK(!pthread_join(p, 0));
    printf("TRACE fatchain stress seed=%u shrink=%u grows=%u shrinks=%u pager_errors=%u game_writes=%u game_errors=%u records=%u readonly=%d\n",
           seed, shrink, atomic_load(&pager_grows), atomic_load(&pager_shrinks), atomic_load(&pager_errors),
           atomic_load(&game_writes), atomic_load(&game_errors), atomic_load(&readonly_records), vol.readonly);
    if (atomic_load(&readonly_records)) printf("TRACE fatchain first %s\n", first_record);
    pagefile_close(&pf);
    (void)vfs_detach(&space, 2); vfs_destroy(&space); cache_destroy(&cache);
    struct scan_result r = independent_scan(f.fd, 0);
    printf("TRACE fatchain stress scan crosslinks=%u corrupt=%u lost=%u divergent=%u files=%u\n", r.crosslinks, r.corrupt, r.lost, r.divergent, r.files);
    fake_close(&f);
    CHECK(atomic_load(&pager_grows) >= 4 && atomic_load(&game_writes) >= 8);
    CHECK(!atomic_load(&readonly_records) && !atomic_load(&game_errors) && !atomic_load(&pager_errors));
    CHECK(!r.crosslinks && !r.corrupt && !r.lost && !r.divergent);
    printf("PASS fatchain stress seed=%u shrink=%u (%u pager steps, %u save writes)\n", seed, shrink,
           atomic_load(&pager_grows), atomic_load(&game_writes));
    return 0;
}

/* ---- read-only reaction --------------------------------------------------- */
static uint64_t fat_lba(unsigned copy, uint32_t c) { return vol.start + vol.reserved + (uint64_t)copy * vol.fat_sectors + c / 128u; }
static int readonly_reaction(const char *image)
{
    CHECK(!fake_open(&f, image));
    mount_volume(); CHECK(!vol.readonly);
    CHECK(!call((struct fat_transaction_args){ .op = FAT_TX_CREATE, .directory = vol.root, .name = "c0a0b.HL1", .entry = &game_file }, &plain));
    for (game_clusters = 0; game_clusters < 4; game_clusters++) CHECK(!append_cluster(game_clusters));
    CHECK(!call((struct fat_transaction_args){ .op = FAT_TX_CREATE, .directory = vol.root, .name = "PAGEFILE.SWP", .entry = &page_file }, &plain));
    CHECK(!fat_commit(&vol));
    /* The machine's damage, as the lost update leaves it: the entries of
     * the save's last two clusters (appended while the pager held a stale
     * image of their FAT sector) read free again in copy 0 only. */
    uint32_t c[4]; c[0] = game_file.first;
    for (unsigned k = 1; k < 4; k++) CHECK(!fat_get_cluster(&vol, c[k - 1], &c[k]) && c[k] >= 2 && c[k] < vol.clusters + 2);
    CHECK(c[3] == c[2] + 1 && c[2] / 128u == c[3] / 128u);
    uint8_t b[512];
    CHECK(!cache_read(&cache, &f.dev, fat_lba(0, c[2]), b));
    for (unsigned k = 2; k < 4; k++) { memset(b + (c[k] % 128u) * 4u, 0, 3); b[(c[k] % 128u) * 4u + 3] &= 0xf0; }
    CHECK(!cache_write(&cache, &f.dev, fat_lba(0, c[2]), b));
    CHECK(!cache_barrier(&cache, &f.dev)); /* written back, as the cache's writer does */
    unsigned before = f.writes;
    /* The next save append walks from its tail into a free entry. */
    int e = append_cluster(game_clusters);
    printf("TRACE fatchain readonly append=%d readonly=%d reason=%s file=%s records=%u\n", e, vol.readonly,
           vol.readonly_reason ? vol.readonly_reason : "-", vol.readonly_file, atomic_load(&readonly_records));
    CHECK(e == -FS_EUCLEAN && vol.readonly);
    CHECK(vol.readonly_reason && !strcmp(vol.readonly_reason, "write_chain") && !strcmp(vol.readonly_file, "c0a0b.HL1"));
    /* One record for one event, naming the file (fat_revoke_adopt); as on
     * the machine, cluster= is the bad link value (0: free). */
    CHECK(atomic_load(&readonly_records) == 1 && strstr(first_record, "reason=write_chain file=c0a0b.HL1 cluster=0"));
    CHECK(f.writes == before);
    /* Nothing more is written: the pager, the game, a new file, commit. */
    CHECK(call((struct fat_transaction_args){ .op = FAT_TX_RESERVE, .entry = &page_file, .capacity = 256u * cb, .flag = true }, &plain) == -FS_EROFS);
    CHECK(call((struct fat_transaction_args){ .op = FAT_TX_RESERVE, .entry = &page_file, .capacity = 64u * cb }, &plain) == -FS_EROFS);
    CHECK(append_cluster(game_clusters) == -FS_EROFS);
    struct fat_entry other;
    CHECK(call((struct fat_transaction_args){ .op = FAT_TX_CREATE, .directory = vol.root, .name = "SAVE", .attr = FAT_ATTR_DIR, .entry = &other }, &plain) == -FS_EROFS);
    CHECK(fat_commit(&vol) == -FS_EROFS);
    /* Shutdown: the unmount refuses the clean flag and returns at once. */
    CHECK(fat_unmount(&vol) == -FS_EROFS);
    CHECK(f.writes == before && atomic_load(&readonly_records) == 1);
    fat_commit_unmount(&vol); cache_destroy(&cache);
    /* The next start: the volume is dirty and its chain is damaged. */
    struct scan_result r = independent_scan(f.fd, 0);
    printf("TRACE fatchain readonly disk dirty=%u corrupt=%u divergent=%u lost=%u\n", r.dirty, r.corrupt, r.divergent, r.lost);
    CHECK(r.dirty && r.corrupt && r.divergent);
    mount_volume();
    printf("TRACE fatchain readonly remount readonly=%d reasons=0x%x reason=%s\n", vol.readonly, vol.ro_reasons,
           fat_readonly_reason(&vol));
    CHECK(vol.readonly && (vol.ro_reasons & FAT_RO_DIRTY) && (vol.ro_reasons & (FAT_RO_CORRUPT | FAT_RO_COPIES)));
    fat_commit_unmount(&vol); cache_destroy(&cache);
    /* boot_scandisk (mount.c): the ScanDisk engine with FIX before any
     * write session ends the chain at the first cluster whose entry reads
     * free and fixes the size; the mirror is rewritten from copy 0. The
     * last cluster reads free in copy 0, so nothing is left to save as a
     * .CHK file (test_scandisk.py covers a cut-off live tail). */
    struct ciuki_scandisk sd; memset(&sd, 0, sizeof(sd));
    sd.drive = 2; sd.flags = CIUKI_SCANDISK_FIX | CIUKI_SCANDISK_AT_START;
    e = scandisk_run(&f.dev, &sd);
    printf("TRACE fatchain scandisk result=%d invalid=%u sizes=%u lost=%u/%u chk=%u mirror=%u flags=0x%x\n", e, sd.invalid_chains,
           sd.size_mismatches, sd.lost_chains, sd.lost_clusters, sd.salvaged_files, sd.fat_mismatches, sd.flags);
    CHECK(!e && sd.invalid_chains == 1 && sd.size_mismatches == 1 && !sd.lost_chains && !sd.salvaged_files &&
          sd.fat_mismatches >= 1 && (sd.flags & CIUKI_SCANDISK_FIXED));
    /* ScanDisk leaves FAT[1]'s clean bit to the FAT layer (its own test):
     * the repaired volume mounts with at most the dirty reason left. */
    mount_volume();
    printf("TRACE fatchain repaired remount readonly=%d reasons=0x%x\n", vol.readonly, vol.ro_reasons);
    CHECK(!(vol.ro_reasons & ~(uint32_t)FAT_RO_DIRTY));
    if (vol.readonly) CHECK(!fat_enable_write(&vol));
    CHECK(!vol.readonly);
    check_game_contents(3);
    uint32_t value; CHECK(!fat_get_cluster(&vol, c[3], &value) && !value);
    CHECK(!fat_unmount(&vol)); cache_destroy(&cache);
    r = independent_scan(f.fd, 0);
    CHECK(!r.crosslinks && !r.corrupt && !r.lost && !r.divergent && !r.dirty);
    fake_close(&f);
    printf("PASS fatchain readonly (one record, no further writes, unmount returns, next mount sees it, ScanDisk repairs)\n");
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(argc >= 3);
    if (!strcmp(argv[1], "interleave")) return interleave(argv[2]);
    if (!strcmp(argv[1], "stress") && argc >= 5) return stress(argv[2], (unsigned)atoi(argv[3]), (unsigned)atoi(argv[4]));
    if (!strcmp(argv[1], "readonly")) return readonly_reaction(argv[2]);
    if (!strcmp(argv[1], "allocwin")) return allocwin(argv[2]);
    if (!strcmp(argv[1], "datayield")) return datayield(argv[2]);
    fprintf(stderr, "usage: test_fatchain interleave|readonly|allocwin|datayield IMAGE | stress IMAGE SEED SHRINK\n");
    return 2;
}
