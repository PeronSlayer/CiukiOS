/* fx-logonstall: a drive C turn holder waiting for another task's cache
 * barrier livelocked the T23 logon (boot 194, upd14i): netshare kept drive
 * C's writer turn in cache_reserve_ordered (cache.c:1744 on that kernel),
 * pagerman and the session queued behind the turn, and the storage writer,
 * parked in cache_reservation_wait with the boot log's reservation, was
 * woken over three million times without progress.
 *
 *   test_logonstall turnwait IMAGE
 *     Deterministic, production VFS/FAT/cache/pagefile code on a small
 *     (128 KiB) cache. A barrier owner X runs cache_barrier on C and is held
 *     in its device flush (the T23's barrier owner was never named). The
 *     pager's RESERVE step (FAT_TX_RESERVE, the fx-pagergrow path) is held
 *     after its first chunk until X is in the flush, then publishes its next
 *     chunk of shared FAT sectors from writesec: a nosuspend chunk, so it
 *     keeps C's turn (fx-fatchain). The storage writer drains the boot log
 *     (vfs_log_write, no request, no turn) and parks in
 *     cache_reservation_wait. For a 300 ms window it checks:
 *       - the pager holds C's turn and is waiting (its request pauses);
 *       - the writer is woken at most 4 times (the c->changed events that
 *         reach it); before the fix the turn holder's reserve/release poll
 *         woke it about once a millisecond;
 *       - both waiters name the barrier's owner (FS_DEPEND_CACHE edges), so
 *         the owner inherits their priority; before the fix neither did.
 *     Then the flush completes, the pager's step finishes (its later chunks
 *     run short of spare slots and credits on the small cache and drain the
 *     debt themselves: a flush issued from the pager's own thread), the boot
 *     log continues, and the volume scans clean.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "pagefile.h"
#include "fat.h"
#include "fake.h"
#include "scan.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL logonstall:%d %s\n", __LINE__, #x); exit(1); } } while (0)
#define MIB (1024u * 1024u)
static struct block_cache cache;
static struct fat_volume vol;
static struct fake f;
static struct vfs space;
static struct pagefile pf;
void klog(const char *fmt, ...) { (void)fmt; }

static void sleep_us(long us) { struct timespec t = { us / 1000000, (us % 1000000) * 1000 }; nanosleep(&t, 0); }
static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }
/* Every wait of the test is bounded: a missed state fails, never hangs. */
#define WAIT_FOR(cond, ms) do { uint64_t until_ = now_us() + (uint64_t)(ms) * 1000u; \
    while (!(cond)) { if (now_us() > until_) { fprintf(stderr, "FAIL logonstall:%d timeout waiting for %s\n", __LINE__, #cond); exit(1); } sleep_us(200); } } while (0)

/* The barrier owner's device flush is held closed (the T23's unnamed owner). */
static atomic_bool gate_closed, in_flush;
static atomic_uintptr_t pager_token, writer_token, owner_token;
static atomic_uint pager_flushes, writer_flushes, other_flushes;
static int (*base_flush)(struct blkdev *);
static int gated_flush(struct blkdev *d)
{
    if (fs_task_token() == atomic_load(&pager_token)) atomic_fetch_add(&pager_flushes, 1);
    else if (fs_task_token() == atomic_load(&writer_token)) atomic_fetch_add(&writer_flushes, 1);
    else atomic_fetch_add(&other_flushes, 1);
    if (atomic_load(&gate_closed) && fs_task_token() == atomic_load(&owner_token)) {
        atomic_store(&in_flush, true);
        while (atomic_load(&gate_closed)) sleep_us(200);
    }
    return base_flush(d);
}

/* FS_DEPEND_CACHE edges that name the barrier owner, per waiter. */
static atomic_uint pager_edges, writer_edges;
void fs_host_depend(uintptr_t holder, const void *object, unsigned reason)
{
    (void)object;
    uintptr_t owner = atomic_load(&owner_token), self = fs_task_token();
    if (!owner || holder != owner || reason != FS_DEPEND_CACHE) return;
    if (self == atomic_load(&pager_token)) atomic_fetch_add(&pager_edges, 1);
    if (self == atomic_load(&writer_token)) atomic_fetch_add(&writer_edges, 1);
}

/* The pager is held after one of its publications until the owner's
 * barrier is in its flush; its next publication then meets the active
 * barrier. Publications that give the turn up (allocate()'s 256-claim
 * barrier, the final one) are skipped by the caller's retry: only a
 * publication that keeps the turn (writesec's nosuspend chunk) counts. */
static atomic_bool pager_armed, pager_held, pager_release;
static void observer(void *ctx, uint64_t group, enum fat_publication_stage stage, char kind, int e)
{
    (void)ctx; (void)group; (void)stage; (void)e;
    if (kind != 'G' || fs_task_token() != atomic_load(&pager_token)) return;
    bool armed = true;
    if (!atomic_compare_exchange_strong(&pager_armed, &armed, false)) return;
    atomic_store(&pager_held, true);
    while (!atomic_load(&pager_release)) sleep_us(200);
    atomic_store(&pager_release, false); atomic_store(&pager_held, false);
}

static atomic_uint pager_pauses;
static uint64_t req_now(void *a) { (void)a; return now_us(); }
static void pager_pause(void *a) { (void)a; atomic_fetch_add(&pager_pauses, 1); sleep_us(1000); }
static atomic_int pager_result = 1;
static atomic_bool pager_done;
static void *pager(void *arg)
{
    (void)arg;
    atomic_store(&pager_token, fs_task_token());
    struct vfs_request request = { .now = req_now, .pause = pager_pause, .deadline = UINT64_MAX,
        .task = { "pagerman", 6 }, .operation = "reserve", .site = "pager" };
    struct fs_request_scope scope; fs_request_enter(&scope, &request);
    /* One RESERVE step of 16 MiB past the first extent: 4096 claims, so
     * sixteen 256-claim barriers and writesec chunks (four shared FAT
     * sectors each) published under nosuspend between them. */
    atomic_store(&pager_result, vfs_pagefile_reserve(&pf.table, pf.handle, 32 * MIB, &pf.cursor));
    atomic_store(&pager_done, true);
    fs_request_leave(&scope);
    return 0;
}

static atomic_bool writer_stop;
static atomic_uint log_writes, log_errors;
static struct vfs_table log_table; static int log_handle;
static void *writer(void *arg)
{
    (void)arg;
    atomic_store(&writer_token, fs_task_token());
    static uint8_t buf[2048];
    uint32_t pos = 0;
    while (!atomic_load(&writer_stop)) {
        uint32_t n = 512u * (1 + atomic_load(&log_writes) % 4);
        if (pos + n > 256 * 1024) pos = 0;
        memset(buf, 'a' + (int)(atomic_load(&log_writes) % 26), n);
        size_t done = 0;
        int e = vfs_log_write(&log_table, log_handle, buf, n, pos + n > 256 * 1024 ? 256 * 1024 : pos + n, &done);
        if (e || done != n) { atomic_fetch_add(&log_errors, 1); fprintf(stderr, "TRACE logonstall log_write e=%d done=%zu\n", e, done); }
        else pos += n;
        atomic_fetch_add(&log_writes, 1);
        /* Only the boot log: as on the T23, the writer parked in its log
         * write does no lazy write-back, so the pager's own ordered
         * reservations run short of spare slots and drain the debt. */
        sleep_us(1000);
    }
    return 0;
}

static atomic_int owner_result = 1;
static void *owner(void *arg)
{
    (void)arg;
    atomic_store(&owner_token, fs_task_token());
    atomic_store(&owner_result, cache_barrier(&cache, &f.dev));
    return 0;
}

static int turnwait(const char *image)
{
    CHECK(!fake_open(&f, image));
    base_flush = f.dev.flush; f.dev.flush = gated_flush;
    CHECK(!cache_init(&cache, 128 * 1024));
    CHECK(!fat_mount(&vol, &cache, &f.dev, 0, f.dev.capacity, true));
    CHECK(!vol.readonly);
    vfs_init(&space); CHECK(!vfs_attach(&space, 2, &vol));
    uint32_t existing = 0;
    CHECK(!pagefile_init(&pf, &space, 2, "C:/PAGEFILE.SWP", &f.dev));
    CHECK(!pagefile_backend.open(&pf, &existing));
    struct pager_map m; CHECK(!pagefile_backend.grow(&pf, 0, &m));
    CHECK(!vfs_table_init(&space, &log_table, 2));
    log_handle = vfs_open(&log_table, "C:/BOOTLOG.TXT", VFS_CREATE | VFS_READ | VFS_WRITE, VFS_DENY_WRITE, 0);
    CHECK(log_handle >= 0);
    CHECK(!vfs_log_reserve(&log_table, log_handle, 256 * 1024));
    CHECK(!cache_barrier(&cache, &f.dev));
    vol.publication_observer = observer; vol.publication_ctx = 0;

    pthread_t w, p, x;
    CHECK(!pthread_create(&w, 0, writer, 0));
    WAIT_FOR(atomic_load(&log_writes) >= 4, 5000);
    atomic_store(&pager_armed, true);
    CHECK(!pthread_create(&p, 0, pager, 0));
    unsigned attempts = 0, seq_delta = 0, logged = 0;
    for (bool caught = false; !caught;) {
        CHECK(++attempts <= 64);
        WAIT_FOR(atomic_load(&pager_held) || atomic_load(&pager_done), 20000);
        CHECK(!atomic_load(&pager_done)); /* the step ended before a turn-held wait was caught */
        atomic_store(&gate_closed, true); atomic_store(&in_flush, false);
        atomic_store(&owner_token, 0);
        /* A parked writer names the owner when it starts to wait and is not
         * woken again, so its edges are counted from the attempt's start. */
        unsigned wedges_start = atomic_load(&writer_edges);
        CHECK(!pthread_create(&x, 0, owner, 0));
        WAIT_FOR(atomic_load(&in_flush), 10000);
        unsigned before = atomic_load(&pager_pauses);
        atomic_store(&pager_release, true);
        WAIT_FOR(!atomic_load(&pager_held), 10000);
        /* The pager now waits for the barrier (its request pauses). */
        WAIT_FOR(atomic_load(&pager_pauses) >= before + 20 || atomic_load(&pager_done), 10000);
        caught = !atomic_load(&pager_done) && space.turn_depth[2] == 1 && space.turn_owner[2] == atomic_load(&pager_token);
        if (caught) {
            /* The writer parks behind the barrier too. */
            unsigned parked = atomic_load(&log_writes);
            sleep_us(50 * 1000);
            CHECK(atomic_load(&log_writes) == parked);
            unsigned pauses0 = atomic_load(&pager_pauses), pedges0 = atomic_load(&pager_edges);
            uint32_t seq0 = __atomic_load_n(&cache.changed.sequence, __ATOMIC_ACQUIRE);
            sleep_us(300 * 1000);
            seq_delta = __atomic_load_n(&cache.changed.sequence, __ATOMIC_ACQUIRE) - seq0;
            unsigned pauses = atomic_load(&pager_pauses) - pauses0;
            unsigned turn = space.turn_depth[2], held = space.turn_owner[2] == atomic_load(&pager_token);
            logged = atomic_load(&log_writes);
            unsigned pedges = atomic_load(&pager_edges) - pedges0, wedges = atomic_load(&writer_edges) - wedges_start;
            printf("TRACE logonstall window attempt=%u ms=300 writer_wakeups=%u pager_pauses=%u turn_depth=%u pager_holds_turn=%u "
                   "writer_progress=%u pager_owner_edges=%u writer_owner_edges=%u pager_done=%d\n",
                   attempts, seq_delta, pauses, turn, held, logged - parked, pedges, wedges, (int)atomic_load(&pager_done));
            /* Release first, so a failed check below still lets every thread
             * end. The writer finishes its parked log write and stops: the
             * pager's remaining chunks then find no other checkpointer. */
            atomic_store(&writer_stop, true);
            atomic_store(&gate_closed, false);
            CHECK(turn == 1 && held && !atomic_load(&pager_done) && pauses >= 50);
            CHECK(logged == parked);
            CHECK(seq_delta <= 4);
            CHECK(pedges > 0 && wedges > 0);
        } else {
            atomic_store(&pager_armed, true); /* hold the next publication */
            atomic_store(&gate_closed, false);
        }
        CHECK(!pthread_join(x, 0)); CHECK(!atomic_load(&owner_result));
    }
    atomic_store(&pager_armed, false);
    CHECK(!pthread_join(p, 0)); CHECK(!atomic_load(&pager_result));
    CHECK(!pthread_join(w, 0));
    CHECK(!atomic_load(&log_errors) && atomic_load(&log_writes) == logged + 1);
    CHECK(!vfs_log_publish(&log_table, log_handle, true)); /* trims the reserved tail */
    CHECK(!vfs_commit(&log_table, log_handle));
    CHECK(!vfs_pagefile_commit(&pf.table, pf.handle));
    printf("TRACE logonstall after pager_flushes=%u writer_flushes=%u other_flushes=%u phase_peak=%u log_writes=%u\n",
           atomic_load(&pager_flushes), atomic_load(&writer_flushes), atomic_load(&other_flushes), cache.phase_peak, atomic_load(&log_writes));
    /* The step's later chunks ran short on the small cache (dirty bytes and
     * phase images past twice the dirty budget) and drained the debt from
     * the pager's own thread. */
    CHECK(atomic_load(&pager_flushes) > 0);
    CHECK(!vfs_close(&log_table, log_handle));
    vfs_table_destroy(&log_table);
    pagefile_close(&pf);
    (void)vfs_detach(&space, 2); vfs_destroy(&space); cache_destroy(&cache);
    struct scan_result r = independent_scan(f.fd, 0);
    printf("TRACE logonstall scan crosslinks=%u corrupt=%u lost=%u divergent=%u files=%u\n", r.crosslinks, r.corrupt, r.lost, r.divergent, r.files);
    fake_close(&f);
    CHECK(!r.crosslinks && !r.corrupt && !r.lost && !r.divergent);
    printf("PASS logonstall turnwait (turn holder in a nosuspend chunk waits for a held barrier: writer woken %u times in 300 ms, owner named by both waiters)\n",
           seq_delta);
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(argc >= 3);
    if (!strcmp(argv[1], "turnwait")) return turnwait(argv[2]);
    fprintf(stderr, "usage: test_logonstall turnwait IMAGE\n");
    return 2;
}
