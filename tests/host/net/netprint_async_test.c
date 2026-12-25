/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21: the print worker must not stall every queue on a dead server (apps/libprint/netprint_async.c, print.c cp_service_pass).
 * An authored inner provider blocks on one server ("\\dead\q") until the test releases it and answers another ("\\live\q") at once; the spooler's own
 * netprint.c and print.c run over the asynchronous adapter. Bounded: every wait has a deadline and the whole program is killed by the runner after 60 s. */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/libprint/print.h"
#include "../../../apps/libprint/provider.h"
#include "../../../apps/libprint/netprint.h"
#include "../../../apps/libprint/netprint_async.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int dead_released, dead_open_errno, dead_blocked_now;
static unsigned dead_opens, live_opens, aborts, closes, wakes, live_bytes, dead_bytes;
static unsigned char live_data[8192];
static int fail_write_errno;
static void bump(void) { pthread_mutex_lock(&lock); wakes++; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock); }
static void wake_cb(void *ctx) { (void)ctx; bump(); }
static int in_open(void *ctx, const char *target)
{
    (void)ctx;
    if (!strcmp(target, "\\\\dead\\q")) {
        pthread_mutex_lock(&lock); dead_opens++; dead_blocked_now++;
        while (!dead_released) pthread_cond_wait(&changed, &lock);
        dead_blocked_now--; int e = dead_open_errno; pthread_mutex_unlock(&lock);
        if (e) { errno = e; return -1; }
        return 20;
    }
    pthread_mutex_lock(&lock); live_opens++; pthread_mutex_unlock(&lock);
    return 10;
}
static int in_write(void *ctx, int h, const void *d, size_t n)
{
    (void)ctx;
    pthread_mutex_lock(&lock);
    if (fail_write_errno && h == 10) { errno = fail_write_errno; pthread_mutex_unlock(&lock); return -1; }
    if (h == 10) { assert(live_bytes + n <= sizeof(live_data)); memcpy(live_data + live_bytes, d, n); live_bytes += (unsigned)n; } else dead_bytes += (unsigned)n;
    pthread_mutex_unlock(&lock);
    return (int)n;
}
static int in_close(void *ctx, int h) { (void)ctx; (void)h; pthread_mutex_lock(&lock); closes++; pthread_mutex_unlock(&lock); return 0; }
static void in_abort(void *ctx, int h, const char *t, int lost) { (void)ctx; (void)h; (void)t; (void)lost; pthread_mutex_lock(&lock); aborts++; pthread_mutex_unlock(&lock); }
static const struct cp_net_backend inner = { NULL, in_open, in_write, in_close, in_abort };

static void nap(void) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); }
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
/* waits until `cond` (read under the lock) holds or 5 s pass */
#define WAIT_FOR(cond) do { double end__ = now_s() + 5; pthread_mutex_lock(&lock); \
    while (!(cond)) { struct timespec ts__; clock_gettime(CLOCK_REALTIME, &ts__); ts__.tv_nsec += 20000000; if (ts__.tv_nsec >= 1000000000) { ts__.tv_sec++; ts__.tv_nsec -= 1000000000; } \
        pthread_cond_timedwait(&changed, &lock, &ts__); if (now_s() > end__) { pthread_mutex_unlock(&lock); fprintf(stderr, "%s:%d timeout: %s\n", __FILE__, __LINE__, #cond); exit(1); } } \
    pthread_mutex_unlock(&lock); } while (0)
static void reset(void)
{
    pthread_mutex_lock(&lock); dead_released = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);   /* (a helper stuck in the dead open would block the join) */
    cp_net_async_shutdown();                   /* every helper of the previous case has finished and counted */
    pthread_mutex_lock(&lock); dead_released = 0; dead_open_errno = 0; dead_opens = live_opens = aborts = closes = wakes = live_bytes = dead_bytes = 0; fail_write_errno = 0;
    pthread_mutex_unlock(&lock);
}
/* Retries `call` (a write or close of the adapter) until it stops answering CP_NET_PENDING. */
static int settle_write(const struct cp_net_backend *b, int h, const void *d, size_t n)
{
    double end = now_s() + 5;
    for (;;) { int r = b->write(b->ctx, h, d, n); if (r != CP_NET_PENDING) return r; assert(now_s() < end); nap(); }
}
static int settle_close(const struct cp_net_backend *b, int h)
{
    double end = now_s() + 5;
    for (;;) { int r = b->close(b->ctx, h); if (r != CP_NET_PENDING) return r; assert(now_s() < end); nap(); }
}

static void adapter_alone(void)
{
    const struct cp_net_backend *b = cp_net_async(&inner, wake_cb, NULL);
    unsigned char data[1024]; for (unsigned i = 0; i < sizeof(data); i++) data[i] = (unsigned char)(i * 7 + 3);
    reset();
    /* a dead server holds only its own connection: open and write answer at once, the live one finishes meanwhile */
    int dead = b->open(b->ctx, "\\\\dead\\q"); assert(dead >= 0);
    int live = b->open(b->ctx, "\\\\live\\q"); assert(live >= 0 && live != dead);
    assert(b->write(b->ctx, dead, data, sizeof(data)) == CP_NET_PENDING);                      /* the dead one is still connecting */
    int r = b->write(b->ctx, live, data, sizeof(data)); assert(r == CP_NET_PENDING || r == (int)sizeof(data));
    assert(settle_write(b, live, data, sizeof(data)) == (int)sizeof(data) || r == (int)sizeof(data));
    WAIT_FOR(live_bytes == sizeof(data));
    assert(b->write(b->ctx, dead, data, sizeof(data)) == CP_NET_PENDING && dead_blocked_now == 1 && cp_net_async_busy() >= 1);
    assert(settle_close(b, live) == 0);
    pthread_mutex_lock(&lock); assert(closes == 1 && !memcmp(live_data, data, sizeof(data)) && dead_bytes == 0); pthread_mutex_unlock(&lock);
    /* the dead server answers: the first write carries the open's result, here success and then the data */
    pthread_mutex_lock(&lock); dead_released = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);
    assert(settle_write(b, dead, data, sizeof(data)) == (int)sizeof(data));
    pthread_mutex_lock(&lock); assert(dead_bytes == sizeof(data)); pthread_mutex_unlock(&lock);
    assert(settle_close(b, dead) == 0 && b->write(b->ctx, dead, data, 1) == -1 && errno == EBADF);   /* the handle is gone after the close */
    puts("PASS async adapter: a blocked open holds only its connection, others complete meanwhile, results are the synchronous ones");
    /* an open that fails shows as the errno of the first write; the data is never claimed twice */
    reset(); pthread_mutex_lock(&lock); dead_open_errno = ETIMEDOUT; dead_released = 1; pthread_mutex_unlock(&lock);
    dead = b->open(b->ctx, "\\\\dead\\q"); assert(dead >= 0);
    assert(settle_write(b, dead, data, sizeof(data)) == -1 && errno == ETIMEDOUT);
    b->abort(b->ctx, dead, "\\\\dead\\q", 1);
    /* a write that is handed one buffer and asked again with other bytes is refused, never claimed */
    reset(); live = b->open(b->ctx, "\\\\live\\q");
    assert(b->write(b->ctx, live, data, 100) == CP_NET_PENDING);
    WAIT_FOR(live_opens == 1 && cp_net_async_busy() == 0);                                      /* connected */
    assert(b->write(b->ctx, live, data, 100) == CP_NET_PENDING);                                /* now the data is handed over */
    WAIT_FOR(live_bytes == 100);
    unsigned char other[100]; memset(other, 0x55, sizeof(other));
    double end = now_s() + 5; int w; do { w = b->write(b->ctx, live, other, 100); nap(); } while (w == CP_NET_PENDING && now_s() < end);
    assert(w == -1 && errno == EIO);
    b->abort(b->ctx, live, "\\\\live\\q", 0);
    /* an inner write failure is the write's errno */
    reset(); pthread_mutex_lock(&lock); fail_write_errno = ENOSPC; pthread_mutex_unlock(&lock);
    live = b->open(b->ctx, "\\\\live\\q"); assert(settle_write(b, live, data, 100) == -1 && errno == ENOSPC); b->abort(b->ctx, live, "\\\\live\\q", 0);
    puts("PASS async adapter errors: a failed open is the first write's errno, foreign data is never claimed, an inner write failure is passed on");
    /* abort never waits: an open still in flight finishes on its thread, which then abandons the inner handle */
    reset(); dead = b->open(b->ctx, "\\\\dead\\q"); WAIT_FOR(dead_blocked_now == 1);
    double t0 = now_s(); b->abort(b->ctx, dead, "\\\\dead\\q", 0); assert(now_s() - t0 < 0.5);
    pthread_mutex_lock(&lock); assert(aborts == 0); dead_released = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);
    WAIT_FOR(aborts == 1);
    /* slots: CP_ASYNC_SLOTS connections, then EBUSY, and a released slot is reusable */
    reset(); int h[CP_ASYNC_SLOTS + 1]; pthread_mutex_lock(&lock); dead_released = 1; pthread_mutex_unlock(&lock);
    for (unsigned i = 0; i < CP_ASYNC_SLOTS; i++) { h[i] = b->open(b->ctx, "\\\\live\\q"); assert(h[i] >= 0); }
    assert(b->open(b->ctx, "\\\\live\\q") == -1 && errno == EBUSY);
    b->abort(b->ctx, h[0], "\\\\live\\q", 0); WAIT_FOR(aborts == 1);
    int again; end = now_s() + 5; do { again = b->open(b->ctx, "\\\\live\\q"); if (again < 0) nap(); } while (again < 0 && now_s() < end); assert(again >= 0);
    for (unsigned i = 1; i < CP_ASYNC_SLOTS; i++) b->abort(b->ctx, h[i], "\\\\live\\q", 0);
    b->abort(b->ctx, again, "\\\\live\\q", 0);
    b->abort(b->ctx, 99, "x", 0); assert(b->write(b->ctx, 99, data, 1) == -1 && errno == EBADF && b->close(b->ctx, -1) == -1 && errno == EBADF);
    cp_net_async_shutdown();
    pthread_mutex_lock(&lock); assert(aborts == 1 + CP_ASYNC_SLOTS + 1 - 0 || aborts >= CP_ASYNC_SLOTS); pthread_mutex_unlock(&lock);
    puts("PASS async adapter lifetime: abort never waits and abandons the inner handle later, bounded slots (EBUSY) and reuse, shutdown joins every thread");
}

static char root[128];
static int job_exists(int id) { struct cp_job j; return !cp_job_read(root, (unsigned)id, &j); }
static int job_state(int id) { struct cp_job j; return cp_job_read(root, (unsigned)id, &j) ? -1 : (int)j.state; }
/* One worker iteration as apps/printers/spool.c: a pass, and when nothing is runnable but a provider is working, sleep until it rings. */
static void pass(unsigned *offline, unsigned *pending)
{
    unsigned seen; pthread_mutex_lock(&lock); seen = wakes; pthread_mutex_unlock(&lock);
    int r = cp_service_pass(root, offline, pending); assert(r >= 0);
    if (r == 0 && *pending) {
        pthread_mutex_lock(&lock);
        if (wakes == seen) { struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_nsec += 30000000; if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; } pthread_cond_timedwait(&changed, &lock, &ts); }
        pthread_mutex_unlock(&lock);
    }
}
static void spooler(void)
{
    char tmp[] = "/tmp/ciuki-async-XXXXXX"; assert(mkdtemp(tmp)); snprintf(root, sizeof(root), "%s", tmp);
    assert(!cp_init(root));
    cp_network_backend(cp_net_async(&inner, wake_cb, NULL));
    unsigned dead_printer, live_printer;
    assert(!cp_add_printer(root, "Dead", "\\\\dead\\q", CP_TEXT, &dead_printer) && !cp_add_printer(root, "Live", "\\\\live\\q", CP_TEXT, &live_printer) && dead_printer != live_printer);
    unsigned char doc[3000]; for (unsigned i = 0; i < sizeof(doc); i++) doc[i] = (unsigned char)(i * 13 + 5);
    reset();
    int dead_job = cp_submit_raw(root, dead_printer, "to dead", doc, sizeof(doc), NULL, NULL);
    int live_job = cp_submit_raw(root, live_printer, "to live", doc, sizeof(doc), NULL, NULL);
    int dead_job2 = cp_submit_raw(root, dead_printer, "to dead 2", doc, 100, NULL, NULL);
    assert(dead_job > 0 && live_job > 0 && dead_job2 > 0);
    unsigned offline = 0, pending = 0; double end = now_s() + 10;
    while (job_exists(live_job)) { pass(&offline, &pending); assert(now_s() < end); }
    /* the live printer finished while the dead server still had not answered */
    pthread_mutex_lock(&lock); assert(dead_blocked_now == 1 && dead_opens == 1 && live_bytes == sizeof(doc) && !memcmp(live_data, doc, sizeof(doc)) && closes == 1); pthread_mutex_unlock(&lock);
    assert(job_exists(dead_job) && job_state(dead_job) != CP_OFFLINE && job_state(dead_job) != CP_ERROR);
    for (unsigned i = 0; i < 20; i++) pass(&offline, &pending);                                 /* a second document for the same dead queue opens nothing */
    pthread_mutex_lock(&lock); assert(dead_opens == 1); pthread_mutex_unlock(&lock);
    assert(job_state(dead_job2) == CP_QUEUED);
    /* the server answers with a refusal: the first job goes Offline, the second waits behind it, still without a second connection */
    pthread_mutex_lock(&lock); dead_open_errno = ETIMEDOUT; dead_released = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);
    end = now_s() + 10;
    while (job_state(dead_job) != CP_OFFLINE) { pass(&offline, &pending); assert(now_s() < end); }
    pass(&offline, &pending); assert(job_state(dead_job2) == CP_QUEUED);
    /* the server comes back: the retry delivers the first document and then the second, one connection at a time */
    pthread_mutex_lock(&lock); dead_open_errno = 0; unsigned opens_before = dead_opens; pthread_mutex_unlock(&lock);
    end = now_s() + 10;
    while (job_exists(dead_job) || job_exists(dead_job2)) { pass(&offline, &pending); assert(now_s() < end); }
    pthread_mutex_lock(&lock); assert(dead_bytes == sizeof(doc) + 100 && dead_opens == opens_before + 2); pthread_mutex_unlock(&lock);
    puts("PASS spooler over the adapter: the live printer prints while a dead server is still connecting, one job and one connection per printer, offline retry, then both documents delivered");
    cp_network_backend(NULL);
    cp_net_async_shutdown();
    char cmd[200]; snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp); assert(!system(cmd));
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    adapter_alone();
    spooler();
    puts("PASS P3 async network print");
    return 0;
}
