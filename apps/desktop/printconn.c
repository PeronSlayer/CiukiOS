/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: see printconn.h and printconn_exec.h. */
#include "printconn.h"
#include "printconn_exec.h"
#include "worker_role.h"
#include "desktop.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

uint32_t desk_w32_exchange(const void *input, uint32_t n, void *output, uint32_t cap, uint32_t *used);
int desk_task_launch_args(struct desktop *, const char *, const char *const *, unsigned);
void desk_launch_origin(struct desktop *, unsigned origin, const char *label);

static struct {
    struct pcx x;
    pthread_mutex_t lock;
    pthread_cond_t changed;
    pthread_t thread;
    int started, failed, stopping, wake;
    struct desktop *desktop;
} g = { .lock = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER };

static uint32_t exchange_cb(void *ctx, const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used)
{ (void)ctx; return desk_w32_exchange(in, n, out, cap, used); }
static void record_cb(void *ctx, const char *event, uint32_t value)
{ (void)ctx; fprintf(stderr, "%s value=%u\n", event, value); }
/* Frame thread: Printers on the requested target, through the launcher every program starts with. A launch the launcher defers
 * answers later (desk_launch_completed), as the task scheduler's does. */
static int launch_cb(void *ctx, const char *target)
{
    struct desktop *d = ctx;
    char network[W32R_PC_PATH + 16];
    if (snprintf(network, sizeof(network), "--network=%s", target) >= (int)sizeof(network)) return -ENAMETOOLONG;
    const char *args[] = { "--relay", network };
    desk_launch_origin(d, DESK_LAUNCH_PRINTCONN, NULL);
    int result = desk_task_launch_args(d, "printers", args, 2);
    return !result && !d->launch_deferred ? -EIO : result;
}
static void poke(void)
{
    pthread_mutex_lock(&g.lock);
    g.wake = 1;
    pthread_cond_signal(&g.changed);
    pthread_mutex_unlock(&g.lock);
}
static void *worker(void *unused)
{
    (void)unused;
    desk_worker_role("printconn");
    pthread_mutex_lock(&g.lock);
    int first = 1;
    while (!g.stopping) {
        if (!g.wake && !first) {
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            /* a result the service could not take is retried soon; otherwise the slow safety look */
            unsigned ms = pcx_state(&g.x) == PCX_FINISHED ? DESK_PRINTCONN_RETRY_MS : DESK_PRINTCONN_SAFETY_MS;
            until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000L;
            if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
            (void)pthread_cond_timedwait(&g.changed, &g.lock, &until);
        }
        first = 0; g.wake = 0;
        if (g.stopping) break;
        pthread_mutex_unlock(&g.lock);
        for (unsigned i = 0; i < 16; i++) {                  /* bounded: one pass reports and takes what is ready */
            int r = pcx_report(&g.x);
            int t = pcx_take(&g.x);
            if (t > 0 && g.desktop) desk_wake(g.desktop);   /* the frame thread starts it */
            if (r <= 0 && t <= 0) break;
            if (r < 0) break;                                /* unreachable service: the timed wait retries */
        }
        pthread_mutex_lock(&g.lock);
    }
    pthread_mutex_unlock(&g.lock);
    return NULL;
}
void desk_printconn_tick(struct desktop *d)
{
    if (!d) return;
    if (!g.started && !g.failed) {
        struct pcx_io io = { d, exchange_cb, launch_cb, record_cb };
        g.desktop = d;
        pcx_init(&g.x, &io);
        if (pthread_create(&g.thread, NULL, worker, NULL)) { pcx_destroy(&g.x); g.failed = 1; return; }
        g.started = 1;
    }
    if (!g.started) return;
    if (d->power.state) return;                              /* nothing new starts while the session ends */
    if (pcx_launch(&g.x) && pcx_state(&g.x) == PCX_FINISHED) poke();   /* refused before it ran: report it */
    if (desk_w32_printconn_event()) poke();
}
void desk_printconn_completed(struct desktop *d, int result)
{
    (void)d;
    if (!g.started) return;
    pcx_started(&g.x, result);
    if (pcx_state(&g.x) == PCX_FINISHED) poke();
}
void desk_printconn_exited(struct desktop *d, uint32_t pid, int status)
{
    (void)d;
    if (!g.started || !pid) return;
    pcx_exited(&g.x, (int)pid, status);
    if (pcx_state(&g.x) == PCX_FINISHED) poke();
}
void desk_printconn_stop(struct desktop *d)
{
    (void)d;
    if (!g.started) return;
    pthread_mutex_lock(&g.lock);
    g.stopping = 1;
    pthread_cond_signal(&g.changed);
    pthread_mutex_unlock(&g.lock);
    pthread_join(g.thread, NULL);
    pcx_destroy(&g.x);
    g.started = 0;
}
