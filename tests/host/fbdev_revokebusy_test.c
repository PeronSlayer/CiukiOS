/* fx-revokebusy: the production fbdev mode change (fbdev.c change_begin)
 * against a DRM client transaction in flight, on the fbdev_test.c fixture.
 * The console hooks are defined here so the admission reaches the
 * accelerator stop (the fixture leaves them weak and absent: -ENODEV), and
 * the device is windowed so the fixture's registry quiesces the frame.
 * Build: scripts/test/host_kernel_tests.sh (ASan/UBSan).
 * SPDX-License-Identifier: GPL-2.0-only */
#define main fbdev_fixture_main
#include "fbdev_test.c"
#undef main

static unsigned console_revokes;
void console_framebuffer_changed(const struct fb_device *d) { (void)d; }
void console_framebuffer_revoke(void) { console_revokes++; }

/* fx-revokebusy (trial upd12t boot 81, Quake III closed by Alt+F4): the
 * display worker's reap closed the game's DRM client while the lease revoke's
 * mode change ran. Its idle proof held accel_inflight (mode_inflight_wait
 * waited_ms=15), then its attempt END writes held the DRM lifetime exclusion
 * (drm.c drm_transactions) and the accelerator stop's render3d_close was
 * refused EBUSY: "[display] revoke_failed step=accel-stop ...
 * continuation=refused" until user32's retries. The model: drm_transactions
 * is the in-flight count drm.c keeps, and the accelerator's stop is refused
 * EBUSY while a transaction holds the exclusion, as render3d_close is. */
static uint32_t txn_live, txn_started;
uint32_t drm_transactions(uint32_t *started) { if (started) *started = txn_started; return txn_live; }
static unsigned rb_sleeps, rb_job_end_at, rb_close_end_at, rb_stops, rb_stop_pending, rb_job_pending;
static unsigned rb_close_refused, rb_close_pin_refused, rb_close_pending, rb_close_samples, rb_lock_errors;
static int revoke_stop_op(void *ctx)
{
    (void)ctx; CHECK(locks == 1 && changing);
    rb_stops++; rb_stop_pending += fbdev_change_pending();
    return txn_live ? -EBUSY : 0;   /* render3d_close: drm_exclusive held by the closer */
}
static void revoke_hook(void)
{
    rb_sleeps++;
    rb_lock_errors += locks != 0;   /* no display lock across a wait slice */
    if (accel_inflight) rb_job_pending += fbdev_change_pending();   /* the job wait: the reap may still close */
    else if (txn_live) {
        /* The close wait: the closer's heap return is refused (deferred to the
         * stop), new jobs too, and the reap's next close is left to the stop. */
        rb_close_samples++;
        rb_close_refused += fbdev_render3d_enter(7) == -EBUSY;
        rb_close_pin_refused += fbdev_render3d_prepare(7) == -EBUSY;
        rb_close_pending += fbdev_change_pending();
    }
    if (rb_job_end_at && rb_sleeps == rb_job_end_at) {
        /* The closer's idle proof ends (fbdev_render3d_leave); its attempt END
         * writes start, holding the DRM exclusion. */
        accel_inflight = false; inflight_owner = 0; drawing = 0;
        if (rb_close_end_at) { txn_live = 1; txn_started++; }
    }
    if (rb_close_end_at && rb_sleeps == rb_close_end_at) txn_live = 0;   /* the close ends */
}
static void revoke_fixture(struct accel_ops *ops)
{
    struct fb_device d = {.present = true, .width = 16, .height = 12, .pitch = 64, .bpp = 32};
    device = d; device.handle = 0; device.generation = 7; device.present = true; initialized = true;
    device.windowed = true; windowed_fixture = true;   /* the fixture's registry quiesce; no device window */
    reservation = (struct resource){.state = RS_ACTIVE, .generation = 7};
    acceleration = ops; changing = power_stopped = false; drawing = 0;   /* new boot: no terminal latch */
    rb_sleeps = rb_job_end_at = rb_close_end_at = rb_stops = rb_stop_pending = rb_job_pending = 0;
    rb_close_refused = rb_close_pin_refused = rb_close_pending = rb_close_samples = rb_lock_errors = 0;
    inflight_log[0] = close_log[0] = revoke_log[0] = 0; revoke_logs = 0;
}
static void revokebusy_tests(void)
{
    unsigned before = failures;
    struct accel_ops ops = {.stop = revoke_stop_op, .sync = copy_sync, .cpu_ready = copy_cpu_ready};
    uint32_t failed0, refused0, retried0;   /* fbdev's stop evidence (fbdev_selftest) */
    CHECK(!fbdev_change_pending());
    /* 1. The trial's order: the closer's idle proof in flight (15 ms), then
     * its attempt END writes with the exclusion held (250 ms). The change
     * waits for both and its stop is clean: no revoke_failed, no refusal. */
    revoke_fixture(&ops); failed0 = evidence.stop_failures; refused0 = evidence.stop_refused;
    accel_inflight = true; inflight_owner = &marker_worker; drawing = PRESENT_BUSY;
    rb_job_end_at = 15; rb_close_end_at = 15 + 250; unsigned serial = txn_started;
    sleep_hook = revoke_hook; uint64_t start = g_ticks;
    int e = fbdev_change_begin();
    sleep_hook = 0;
    CHECK(!e && changing && g_ticks - start == 265 && rb_stops == 1 && rb_stop_pending == 1 && !rb_lock_errors);
    CHECK(!revoke_logs && !revoke_log[0] && evidence.stop_failures == failed0 && evidence.stop_refused == refused0);
    CHECK(strstr(inflight_log, "waited_ms=15 ") && strstr(inflight_log, "result=drained"));
    CHECK(strstr(close_log, "waited_ms=250 ") && strstr(close_log, " transactions=0 ") && strstr(close_log, "result=finished"));
    CHECK(txn_started == serial + 1 && !txn_live);
    CHECK(!rb_job_pending && rb_close_samples == 250 && rb_close_pending == 250);
    CHECK(rb_close_refused == 250 && rb_close_pin_refused == 250);
    CHECK(!render3d_draining && !fbdev_change_pending() && !fbdev_render3d_interrupted() && !locks);
    /* 2. A close in flight with no job (the reap already past its idle proof):
     * only the close wait, under the same refusals. */
    revoke_fixture(&ops);
    txn_live = 1; txn_started++; rb_close_end_at = 40;
    sleep_hook = revoke_hook; start = g_ticks;
    e = fbdev_change_begin();
    sleep_hook = 0;
    CHECK(!e && changing && g_ticks - start == 40 && rb_stops == 1 && !revoke_logs && !inflight_log[0]);
    CHECK(strstr(close_log, "waited_ms=40 ") && strstr(close_log, "result=finished") && rb_close_refused == 40);
    CHECK(!render3d_draining && !fbdev_change_pending() && !locks);
    /* 3. A consumer stuck past the bound is still a fault, as today: the
     * wait ends at FBDEV_CLOSE_BOUND_MS, the stop is refused EBUSY and
     * recorded (revoke_failed ... continuation=refused), nothing latched. */
    revoke_fixture(&ops);
    failed0 = evidence.stop_failures; refused0 = evidence.stop_refused; retried0 = evidence.stop_retried;
    txn_live = 1; txn_started++; serial = txn_started;
    sleep_hook = revoke_hook; start = g_ticks;
    e = fbdev_change_begin();
    sleep_hook = 0;
    CHECK(e == -EBUSY && g_ticks - start == FBDEV_CLOSE_BOUND_MS && rb_stops == 1 && !changing);
    CHECK(strstr(close_log, " transactions=1 ") && strstr(close_log, "result=timeout"));
    CHECK(revoke_logs == 1 && strstr(revoke_log, "step=accel-stop ") && strstr(revoke_log, "error=-16 continuation=refused"));
    CHECK(evidence.stop_failures == failed0 + 1 && evidence.stop_refused == refused0 + 1 && evidence.stop_retried == retried0);
    CHECK(acceleration == &ops && !accel_blocked && !render3d_draining && !fbdev_change_pending() && !locks);
    /* 3b. The change's retries meet the same transaction: no second wait,
     * refused and recorded again. */
    close_log[0] = 0; start = g_ticks;
    CHECK(fbdev_change_begin() == -EBUSY && g_ticks == start && rb_stops == 2 && revoke_logs == 2);
    CHECK(strstr(close_log, "waited_ms=0 ") && strstr(close_log, "result=stuck") && !render3d_draining && !locks);
    /* 3c. The transaction ends: the next retry stops cleanly and settles the refusals. */
    txn_live = 0; close_log[0] = 0; start = g_ticks;
    e = fbdev_change_begin();
    CHECK(!e && changing && g_ticks == start && rb_stops == 3 && revoke_logs == 2 && !close_log[0]);
    CHECK(evidence.stop_retried == evidence.stop_refused && evidence.stop_refused == refused0 + 2);
    /* 3d. A later transaction (another number) is waited for again. */
    revoke_fixture(&ops);
    txn_live = 1; txn_started++; rb_close_end_at = 5; start = g_ticks;
    sleep_hook = revoke_hook; e = fbdev_change_begin(); sleep_hook = 0;
    CHECK(!e && g_ticks - start == 5 && strstr(close_log, "result=finished") && txn_started == serial + 1);
    /* 4. No accelerator to stop: nothing to wait for. */
    revoke_fixture(0);
    txn_live = 1; start = g_ticks;
    e = fbdev_change_begin();
    CHECK(!e && g_ticks == start && !close_log[0] && !rb_stops && !render3d_draining && !fbdev_change_pending() && !locks);
    txn_live = 0; changing = false;
    /* 5. The claim's own task (inside its yield) with a close in flight:
     * refused at once by the admission, no wait. */
    revoke_fixture(&ops);
    accel_inflight = true; inflight_owner = g_current; drawing = PRESENT_BUSY; txn_live = 1; start = g_ticks;
    CHECK(fbdev_change_begin() == -EBUSY && g_ticks == start && !close_log[0] && !rb_stops && !locks);
    /* 6. A job that never ends (the job wait times out): refused at once
     * after it, no close wait on top. */
    revoke_fixture(&ops);
    accel_inflight = true; inflight_owner = &marker_worker; drawing = PRESENT_BUSY; txn_live = 1; txn_started++;
    sleep_hook = revoke_hook; start = g_ticks;
    CHECK(fbdev_change_begin() == -EBUSY && g_ticks - start == FBDEV_INFLIGHT_BOUND_MS && !close_log[0] && !rb_stops);
    sleep_hook = 0;
    CHECK(strstr(inflight_log, "result=timeout") && !rb_job_pending && !render3d_draining && !fbdev_change_pending() && !locks);
    accel_inflight = false; inflight_owner = 0; drawing = 0; txn_live = 0;
    acceleration = 0; initialized = changing = false; drawing = 0; windowed_fixture = false;
    memset(&device, 0, sizeof(device)); memset(&reservation, 0, sizeof(reservation));
    printf("fx-revokebusy: a mode change waits (bounded %u ms, no display lock) for the DRM client transaction in flight after the 3D job "
           "(the trial's reap close: stop clean, no revoke_failed); stuck past the bound refused and recorded as before, its retries not "
           "waiting again; no wait without an accelerator or with the caller's own claim: %s\n",
           FBDEV_CLOSE_BOUND_MS, failures == before ? "PASS" : "FAIL");
}

/* fx-gtad3d round 3 (item 3): every accelerator stop runs its task at
 * SCHED_BOOST_CAP (fbdev.c accel_stop) and gives the task its own class and
 * level back. The recorder stands in for task.c task_set_base. T23 boot 187:
 * the display worker (P_NORMAL) stopped the Savage in 8.7 s beside a game's
 * movie decoder at 10-11; tests/host/scheduler_priorities_test.c replays the
 * scheduling side. */
static unsigned base_sets, raise_stops;
static int raise_stop_result;
static uint8_t raise_seen_level;
static enum task_prio raise_seen_prio;
void task_set_base(struct task *t, enum task_prio prio, unsigned level)
{
    t->prio = prio; t->configured_priority = (uint8_t)level; base_sets++;
}
static int raise_stop_op(void *ctx)
{
    (void)ctx; raise_stops++;
    CHECK(fbdev_stop_task());
    raise_seen_level = g_current->configured_priority; raise_seen_prio = g_current->prio;
    return raise_stop_result;
}
static void stop_raise_tests(void)
{
    unsigned before = failures;
    struct task *saved = g_current;
    struct task worker = {.prio = P_NORMAL}, thread = {.prio = P_NORMAL, .configured_priority = 10};
    struct task device_task = {.prio = P_DEVICE}, raised = {.prio = P_NORMAL, .configured_priority = SCHED_BOOST_CAP};
    struct accel_ops ops = {.stop = raise_stop_op, .sync = copy_sync, .cpu_ready = copy_cpu_ready};
    /* 1. The revoke's mode change on the display worker (the trial's case). */
    g_current = &worker; revoke_fixture(&ops); base_sets = raise_stops = 0;
    CHECK(!fbdev_change_begin() && raise_stops == 1 && raise_seen_level == SCHED_BOOST_CAP && raise_seen_prio == P_NORMAL);
    CHECK(base_sets == 2 && !worker.configured_priority && worker.prio == P_NORMAL && !locks);
    fbdev_change_end();
    /* 2. A program thread with its own SetThreadPriority level gets it back. */
    g_current = &thread; revoke_fixture(&ops); base_sets = 0;
    CHECK(!fbdev_change_begin() && raise_seen_level == SCHED_BOOST_CAP && thread.configured_priority == 10 && base_sets == 2);
    fbdev_change_end();
    /* 3. A refused stop (EBUSY) restores the level as well. */
    g_current = &worker; revoke_fixture(&ops); base_sets = 0; raise_stop_result = -EBUSY;
    CHECK(fbdev_change_begin() == -EBUSY && raise_seen_level == SCHED_BOOST_CAP && !worker.configured_priority && base_sets == 2);
    raise_stop_result = 0; changing = false;
    /* 4. Device service is above the raise; an already raised task (a stop
     * inside a stop's recovery) keeps the outer level: no change either way. */
    g_current = &device_task; revoke_fixture(&ops); base_sets = 0;
    CHECK(!fbdev_change_begin() && !raise_seen_level && raise_seen_prio == P_DEVICE && !base_sets);
    fbdev_change_end();
    g_current = &raised; revoke_fixture(&ops); base_sets = 0;
    CHECK(!fbdev_change_begin() && raise_seen_level == SCHED_BOOST_CAP && raised.configured_priority == SCHED_BOOST_CAP && !base_sets);
    fbdev_change_end();
    /* 5. The restart's terminal stop (fbdev_power_stop) uses the same path. */
    g_current = &worker; revoke_fixture(&ops); base_sets = raise_stops = 0; raise_seen_level = 0;
    CHECK(!fbdev_power_stop(100) && raise_stops == 1 && raise_seen_level == SCHED_BOOST_CAP && !worker.configured_priority && base_sets == 2);
    CHECK(!fbdev_stop_task() && !fbdev_change_stopping());
    render3d_shutdown = false;
    /* Recovery admission keeps the narrow ordinary-mode flag false, but
     * still identifies its own presenter-held accelerator stop. */
    g_current=&worker;revoke_fixture(&ops);base_sets=raise_stops=0;
    CHECK(!fbdev_change_recover_begin() && raise_stops==1 && !mode_stop && !fbdev_stop_task());
    fbdev_change_end();
    g_current = saved;
    acceleration = 0; initialized = changing = false; drawing = 0; windowed_fixture = false;
    memset(&device, 0, sizeof(device)); memset(&reservation, 0, sizeof(reservation));
    printf("fx-gtad3d stop raise: every accelerator stop (mode change, refused stop, restart stop) runs its task at %u and restores "
           "its class and level; device service and an already raised stop unchanged: %s\n",
           SCHED_BOOST_CAP, failures == before ? "PASS" : "FAIL");
}

int main(void)
{
    revokebusy_tests();
    CHECK(console_revokes == 5);   /* the five admitted changes (1, 2, 3c, 3d, 4) quiesced their frame */
    stop_raise_tests();
    printf("fbdev revoke-busy host tests: %s (%u failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
