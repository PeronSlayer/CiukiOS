/* fx-animfluid: Registry Checker's backup of the day never runs on the
 * desktop's thread. On the trial machine the request held the desktop for
 * 1005 ms before its first turn (two "[desktop] stall ... wait=unknown"
 * records at the session start). The stand-in below blocks for 300 ms.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/recovery.c"
#include <assert.h>

static pthread_t caller;
static volatile int daily_calls, daily_on_caller, daily_done;
int ciuki_update(struct ciuki_update_job *j) { (void)j; return -1; }
int desk_task_launch(struct desktop *d, const char *app, const char *arg) { (void)d; (void)app; (void)arg; return 0; }
void desk_focus(struct desktop *d, int i) { (void)d; (void)i; }
void desk_minimize(struct desktop *d, int i) { (void)d; (void)i; }
void desk_shell_notify_system(struct desktop *d, int k, int u, const char *t, const char *x, const char *key, const char *l)
{ (void)d; (void)k; (void)u; (void)t; (void)x; (void)key; (void)l; }
int rc_status(const char *r, struct rc_status *s) { (void)r; (void)s; return -1; }
int rc_daily(const char *r, int64_t n, int o, int *m)
{
    (void)r; (void)n; (void)o;
    daily_calls++; if (pthread_equal(pthread_self(), caller)) daily_on_caller = 1;
    struct timespec nap = {0, 300000000}; nanosleep(&nap, NULL);
    *m = 1; daily_done = 1;
    return 0;
}
int ciuki_recovery_status(struct ciuki_recovery_status *s) { (void)s; return -1; }
int ciuki_system_job(unsigned k, uint32_t *a) { (void)k; (void)a; return -1; }
int ciuki_scandisk_report(unsigned dr, struct ciuki_scandisk *r) { (void)dr; (void)r; return -1; }
/* fx-hangdiag2: recovery.c reads the previous session's hang report;
 * no report here, as on a session without a recorded hang. */
int ciuki_hang_report(struct ciuki_hang_report *r) { (void)r; return -1; }
void desk_shell_notice_class(struct desktop *d, const char *t, const char *x, int i) { (void)d; (void)t; (void)x; (void)i; }
void desk_shell_notify(struct desktop *d, const char *t, const char *x, int i, int k) { (void)d; (void)t; (void)x; (void)i; (void)k; }
void desk_zoom(struct desktop *d, int i) { (void)d; (void)i; }

static void nap_ms(long ms) { struct timespec n = {ms / 1000, (ms % 1000) * 1000000}; nanosleep(&n, NULL); }
static uint64_t wall_ms(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u; }
int main(void)
{
    struct desktop *d = calloc(1, sizeof(*d)); assert(d);
    caller = pthread_self();
    d->now_ns = 1000000000ull;
    uint64_t t0 = wall_ms();
    desk_recovery_start(d);
    unsigned start_ms = (unsigned)(wall_ms() - t0);
    /* The start asks for nothing that waits for the broker's backup. */
    assert(!daily_calls && start_ms < 100);
    /* No frame yet (the session is still behind the logon screen): nothing. */
    for (int k = 0; k < 20; k++) { d->now_ns += 1000000000ull; desk_recovery_tick(d); }
    assert(!daily_calls);
    /* The first frame was presented: the request waits DESK_DAILY_DELAY_NS. */
    d->presents = 1; desk_recovery_tick(d);
    d->now_ns += DESK_DAILY_DELAY_NS - 1; desk_recovery_tick(d); assert(!daily_calls);
    /* A full-screen program's lease postpones it. */
    d->now_ns += 2; d->v3_lease_state = 1; desk_recovery_tick(d); assert(!daily_calls);
    d->v3_lease_state = 0;
    t0 = wall_ms(); desk_recovery_tick(d);
    unsigned tick_ms = (unsigned)(wall_ms() - t0);
    assert(tick_ms < 100);   /* the turn that starts the worker does not wait for it */
    for (int k = 0; k < 400 && !daily_done; k++) nap_ms(5);
    assert(daily_done && daily_calls == 1 && !daily_on_caller);
    /* Once a session. */
    for (int k = 0; k < 20; k++) { d->now_ns += 1000000000ull; desk_recovery_tick(d); }
    nap_ms(50); assert(daily_calls == 1);
    printf("PASS fx-animfluid registry-daily: start_ms=%u tick_ms=%u blocked_ms=0 worker_calls=%d (old: 300 ms inside desk_recovery_start)\n",
           start_ms, tick_ms, daily_calls);
    free(d);
    return 0;
}
