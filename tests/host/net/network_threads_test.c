/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 22: the SMB redirector (the router of src/kernel/fs/network_provider.c in front of a provider model) used from several threads of one
 * session at once, as the spooler's per-connection helper threads (apps/libprint/netprint_async.c) use it through open(2)/write(2)/close(2) of device-less printer
 * connections. Two things are measured:
 *   1. safety: N threads open, write and close their own print connections (and one shared one) concurrently; no handle crosses to another thread, no byte is lost or
 *      duplicated, every connection the router made is released, nothing leaks. This is the property the router's single lock guarantees, checked under
 *      ASan/UBSan and, run the same way, ThreadSanitizer.
 *   2. isolation: while one thread is inside the provider's connect for a server that does not answer, how long does an open, a write and a close on another server's
 *      printer wait? The router takes its lock before it calls into a provider and keeps it across connect/open/io/close (network_provider.c lookup/ready/np_io), so
 *      the live printer waits for the dead server's call to return. The test prints the measured wait; it asserts only the guaranteed part (both finish once the dead
 *      call returns, nothing is lost) unless CIUKI_NP_REQUIRE_ISOLATION=1, which turns the isolation into an assertion (for the day the lock is dropped across
 *      provider calls). The wait is bounded in production by the request budget of the print path, not by the router.
 * Output is a few lines; nothing is accumulated. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../../../src/kernel/fs/network_provider.h"
#include "../../../src/kernel/fs/vfs_network.h"

static atomic_uint allocations;
void *fs_contig_alloc(size_t n) { void *p = calloc(1, n); if (p) atomic_fetch_add(&allocations, 1); return p; }
void fs_contig_free(void *p, size_t n) { (void)n; if (p) { assert(atomic_load(&allocations)); atomic_fetch_sub(&allocations, 1); } free(p); }

#define LIVE_THREADS 8u
#define ROUNDS 20u
#define CHUNK 64u
struct provider { atomic_uint connects, disconnects, opens, closes; atomic_ulong bytes; atomic_int dead_waiting, dead_release; pthread_mutex_t m; pthread_cond_t c; };
static struct provider P;
struct connection { atomic_int in_call; unsigned long written[64]; unsigned fid_next; };
static int accepts(const char *unc) { return unc[0] == '\\' && unc[1] == '\\'; }
static int connect_provider(void *ctx, const struct np_mapping *m, const char *password, void **out)
{
    (void)ctx; (void)password;
    if (!strncmp(m->target, "\\\\dead\\", 7)) {                 /* the server that never answers: this call stays here until the test releases it */
        pthread_mutex_lock(&P.m); atomic_store(&P.dead_waiting, 1);
        while (!atomic_load(&P.dead_release)) pthread_cond_wait(&P.c, &P.m);
        atomic_store(&P.dead_waiting, 2); pthread_mutex_unlock(&P.m);
        return -ETIMEDOUT;
    }
    struct connection *c = calloc(1, sizeof(*c)); assert(c); *out = c; atomic_fetch_add(&P.connects, 1); return 0;
}
static void disconnect_provider(void *ctx) { assert(ctx); atomic_fetch_add(&P.disconnects, 1); free(ctx); }
static int stat_provider(void *ctx, const char *path, struct np_info *i) { (void)ctx; (void)path; *i = (struct np_info){0}; return 0; }
static int list_provider(void *ctx, const char *path, np_emit emit, void *arg) { (void)ctx; (void)path; (void)emit; (void)arg; return -EIO; }
static int open_provider(void *ctx, const char *path, unsigned flags, uint32_t *fid, struct np_info *info)
{
    struct connection *c = ctx; (void)path; (void)flags;
    assert(atomic_fetch_add(&c->in_call, 1) == 0);               /* one call at a time into a connection, the contract of every provider op */
    *fid = ++c->fid_next; assert(*fid < 64); *info = (struct np_info){0}; atomic_fetch_add(&P.opens, 1);
    atomic_fetch_sub(&c->in_call, 1); return 0;
}
static int close_provider(void *ctx, uint32_t fid)
{
    struct connection *c = ctx; assert(fid && fid < 64 && atomic_fetch_add(&c->in_call, 1) == 0);
    atomic_fetch_add(&P.closes, 1); atomic_fetch_sub(&c->in_call, 1); return 0;
}
static int io_provider(void *ctx, uint32_t fid, uint64_t off, void *data, unsigned n, bool write)
{
    struct connection *c = ctx; (void)data; assert(fid && fid < 64 && write && atomic_fetch_add(&c->in_call, 1) == 0);
    assert(off == c->written[fid]);                              /* the sequential job file: every write continues where the previous one ended */
    struct timespec t = {0, 20000}; nanosleep(&t, NULL);         /* a slow wire, to let the other threads interleave */
    c->written[fid] += n; atomic_fetch_add(&P.bytes, n);
    atomic_fetch_sub(&c->in_call, 1); return (int)n;
}
static int flush_provider(void *ctx, uint32_t fid) { (void)ctx; (void)fid; return 0; }
static int truncate_provider(void *ctx, uint32_t fid, uint64_t n) { (void)n; return flush_provider(ctx, fid); }
static int mutate_provider(void *ctx, unsigned op, const char *a, const char *b, const struct np_info *i) { (void)ctx; (void)op; (void)a; (void)b; (void)i; return -EIO; }
static int lock_provider(void *ctx, uint32_t fid, uint64_t a, uint64_t n, bool x, bool u) { (void)a; (void)n; (void)x; (void)u; return flush_provider(ctx, fid); }
static int volume_provider(void *ctx, struct np_volume *v) { (void)ctx; memset(v, 0, sizeof(*v)); return 0; }
static uint32_t occupied(void *ctx) { (void)ctx; return 0; }
static int save_provider(void *ctx, struct np_identity who, const struct np_mapping *maps, unsigned n) { (void)ctx; (void)who; (void)maps; (void)n; return 0; }
static int save_cache_provider(void *ctx, struct np_identity who, const struct np_cached *list, unsigned n) { (void)ctx; (void)who; (void)list; (void)n; return 0; }
static const struct np_ops ops = { "SMB", accepts, connect_provider, disconnect_provider, stat_provider, list_provider, open_provider, close_provider,
    io_provider, flush_provider, truncate_provider, mutate_provider, lock_provider, volume_provider, 0 };

static struct np_router *router;
static const struct np_identity who = { 1000, 5 };
static uint64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u; }
/* One print job as the spooler's helper does it: open the queue for writing, write the document in chunks, close. */
static int print_job(const char *target, unsigned chunks)
{
    struct np_info info; int h = np_open(router, who, target, O_WRONLY | O_CREAT | O_TRUNC, &info);
    if (h < 0) return h;
    unsigned char data[CHUNK]; memset(data, 'p', sizeof(data));
    for (unsigned i = 0; i < chunks; i++) { int k = np_io(router, who, h, (uint64_t)i * CHUNK, data, CHUNK, true); if (k != (int)CHUNK) { (void)np_close(router, who, h); return k < 0 ? k : -EIO; } }
    return np_close(router, who, h);
}
struct worker { unsigned id; unsigned shared; int result; };
static void *live_thread(void *v)
{
    struct worker *w = v; char target[64];
    for (unsigned r = 0; r < ROUNDS && !w->result; r++) {
        /* Alternating a printer of its own and one every thread uses: handles never cross, the shared connection's calls stay sequential. */
        if (w->shared && (r & 1)) snprintf(target, sizeof(target), "\\\\live\\shared");
        else snprintf(target, sizeof(target), "\\\\live\\p%u", w->id);
        /* sequential writes on one handle: the shared queue's handles each own a file position, the provider checks it */
        w->result = print_job(target, 3);
        if (w->result == -ENFILE || w->result == -EMFILE) w->result = 0;       /* the router's bounds (connection or handle table full) are a refusal, not a defect */
    }
    return NULL;
}
static atomic_int live_finished;
struct timing { const char *target; int result; uint64_t waited_ms; };
static void *timed_job(void *v)
{ struct timing *t = v; uint64_t b = now_ms(); t->result = print_job(t->target, 3); t->waited_ms = now_ms() - b; atomic_store(&live_finished, 1); return NULL; }
static void *dead_open(void *v)
{ struct timing *t = v; struct np_info info; uint64_t b = now_ms(); t->result = np_open(router, who, t->target, O_WRONLY | O_CREAT | O_TRUNC, &info); t->waited_ms = now_ms() - b; return NULL; }

int main(void)
{
    pthread_mutex_init(&P.m, NULL); pthread_cond_init(&P.c, NULL);
    struct vfs *v = calloc(1, sizeof(*v)); assert(v);
    assert(!vfs_network_register(v, &ops, &P, (struct np_host){ &P, occupied, save_provider, save_cache_provider }));
    router = v->network; assert(router);
    /* 1. safety */
    pthread_t th[LIVE_THREADS]; struct worker w[LIVE_THREADS];
    for (unsigned i = 0; i < LIVE_THREADS; i++) { w[i] = (struct worker){ i, i & 1, 0 }; assert(!pthread_create(&th[i], NULL, live_thread, &w[i])); }
    for (unsigned i = 0; i < LIVE_THREADS; i++) { assert(!pthread_join(th[i], NULL)); assert(!w[i].result); }
    assert(atomic_load(&P.opens) == atomic_load(&P.closes) && atomic_load(&P.opens) >= LIVE_THREADS * ROUNDS / 2);
    assert(atomic_load(&P.bytes) == (unsigned long)atomic_load(&P.opens) * 3u * CHUNK);       /* every byte of every job arrived once */
    printf("PASS redirector from %u threads: %u print jobs, %lu bytes, sequential file offsets, one call at a time per connection\n",
           LIVE_THREADS, atomic_load(&P.opens), atomic_load(&P.bytes));
    /* 2. a server that does not answer, and a printer that does */
    struct timing dead = { "\\\\dead\\q", 0, 0 }, live = { "\\\\live\\p0", 0, 0 };
    pthread_t t_dead, t_live;
    assert(!pthread_create(&t_dead, NULL, dead_open, &dead));
    for (unsigned spin = 0; spin < 5000 && !atomic_load(&P.dead_waiting); spin++) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); }
    assert(atomic_load(&P.dead_waiting) == 1);                                                  /* the dead server's connect is in progress */
    assert(!pthread_create(&t_live, NULL, timed_job, &live));
    uint64_t begin = now_ms();
    while (now_ms() - begin < 1500 && !atomic_load(&live_finished)) { struct timespec t = {0, 2000000}; nanosleep(&t, NULL); }
    uint64_t during = now_ms() - begin;
    int live_done_while_dead_blocked = atomic_load(&live_finished) && atomic_load(&P.dead_waiting) == 1;
    /* release the dead server's call; both threads must finish and nothing may be lost */
    pthread_mutex_lock(&P.m); atomic_store(&P.dead_release, 1); pthread_cond_broadcast(&P.c); pthread_mutex_unlock(&P.m);
    assert(!pthread_join(t_dead, NULL) && !pthread_join(t_live, NULL));
    assert(dead.result == -ETIMEDOUT && !live.result);
    assert(atomic_load(&P.opens) == atomic_load(&P.closes) && atomic_load(&P.bytes) == (unsigned long)atomic_load(&P.opens) * 3u * CHUNK);
    printf("%s redirector with a dead server mid-connect: a live printer's job %s (waited %llu ms of %llu ms observed; the dead call returned after the release; nothing lost)\n",
           live_done_while_dead_blocked ? "PASS" : "LIMITATION", live_done_while_dead_blocked ? "finished while the dead connect was still running" : "waited for the dead connect (the router lock is held across provider calls)",
           (unsigned long long)live.waited_ms, (unsigned long long)during);
    if (getenv("CIUKI_NP_REQUIRE_ISOLATION") && !live_done_while_dead_blocked) { fprintf(stderr, "isolation required and not provided\n"); return 1; }
    /* afterwards the router is as before: the dead server's slot is gone, the live printer still prints, everything unwinds */
    assert(!print_job("\\\\live\\p0", 2));
    for (unsigned i = 0; i < LIVE_THREADS; i++) { char n[64]; snprintf(n, sizeof(n), "\\\\live\\p%u", i); (void)np_cancel_name(router, who, n, NP_FORCE); }
    (void)np_cancel_name(router, who, "\\\\live\\shared", NP_FORCE);
    np_logoff(router, who);
    vfs_network_destroy(v); free(v);
    assert(atomic_load(&P.connects) == atomic_load(&P.disconnects) && !atomic_load(&allocations));
    puts("PASS redirector teardown: every connection released, nothing leaked");
    return 0;
}
