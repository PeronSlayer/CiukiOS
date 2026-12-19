/* fx-areafix: the desktop side of the area self-test fixes, through the
 * production saver (client.c) and request handler (areatest_desk.c):
 *  - item 1: while a run is active the idle monitor-off does not fire
 *    (ES_DISPLAY_REQUIRED); a driver request finding the monitor off wakes
 *    it before acting, so its key press is not consumed as the wake;
 *  - item 5: an INPUT that still met a sleeping display (the wake failed)
 *    replies DESK_AT_INPUT_CONSUMED, so the driver presses its chord again;
 *  - item 3: DESK_AT_WINDOW flags a window of the resident Files host;
 *  - item 2: under a user's session the driver may still release keys and
 *    read its own window, and nothing else.
 * Included by shell_launch_test.c after areatest_shots_test.h; run with
 * --areatest-launch.
 * SPDX-License-Identifier: MIT */
static int areafix_monitor_error;
static unsigned areafix_monitor_calls;
static int areafix_last_state;
static int areafix_monitor(int state)
{
    areafix_monitor_calls++; areafix_last_state = state; return areafix_monitor_error;
}
static void test_areafix_desktop(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d, &fake_ops, 1024, 768); desk_shell_enable(&d);
    d.sh.gate = 0; d.sh.user_gate = 0; d.screen_control = NULL; d.session_events = 1; d.saver_poll = UINT64_MAX;
    d.sh.cfg.saver_enabled = 0; d.sh.cfg.monitor_seconds = 1;
    d.monitor_power = areafix_monitor; areafix_monitor_error = 0; areafix_monitor_calls = 0;
    fake_channel(21); int driver = desk_add_client(&d, 21); assert(driver >= 0);
    d.clients[driver].selftest = 1; d.clients[driver].pid = 931; d.clients[driver].hello = 1;
    const uint8_t *payload; unsigned n;

    /* item 1: a connected driver keeps the idle monitor-off from firing ... */
    d.now_ns = 50000000000ull; d.saver_idle = d.now_ns - 2000000000ull;
    assert(desk_areatest_active(&d));
    assert(desk_saver_deadline(&d, d.now_ns) == UINT64_MAX);
    desk_saver_tick(&d); assert(!d.monitor_off && !areafix_monitor_calls);
    /* ... and without one it is due as before (window_model_test's G10 row
     * shows the tick firing; this harness has no scanout to blank) */
    d.clients[driver].selftest = 0; assert(!desk_areatest_active(&d));
    assert(desk_saver_deadline(&d, d.now_ns) == d.saver_idle + 1000000000ull);
    d.clients[driver].selftest = 1;
    d.monitor_off = 1;   /* the idle timer turned it off before the run */
    /* A run found the monitor off: its first request wakes it, then the key
     * press reaches the desktop as a key (payload 0, not consumed). */
    d.now_ns += 5000000000ull;
    assert(shots_ask(&d, driver, DESK_AT_INPUT, CIUKI_INPUT_KEY, DU_KEY_ESC, 1, &payload, &n) == 0 && n == 4);
    assert(!desk_get32(payload) && !d.monitor_off && areafix_monitor_calls == 1 && areafix_last_state == -1);
    assert(d.saver_idle == d.now_ns);   /* the request was activity */
    assert(shots_ask(&d, driver, DESK_AT_INPUT, CIUKI_INPUT_KEY, DU_KEY_ESC, 0, &payload, &n) == 0 && !desk_get32(payload));
    /* item 5: the wake fails (DPMS busy): the event is the wake, the desktop
     * releases held keys, and the reply says the press was consumed. */
    d.monitor_off = 1; areafix_monitor_error = -EBUSY;
    assert(shots_ask(&d, driver, DESK_AT_INPUT, CIUKI_INPUT_KEY, DU_KEY_ESC, 1, &payload, &n) == 0 && n == 4);
    assert(desk_get32(payload) == DESK_AT_INPUT_CONSUMED && d.monitor_off);
    areafix_monitor_error = 0;
    assert(shots_ask(&d, driver, DESK_AT_INPUT, CIUKI_INPUT_KEY, DU_KEY_ESC, 1, &payload, &n) == 0 && !desk_get32(payload) && !d.monitor_off);
    assert(shots_ask(&d, driver, DESK_AT_INPUT, CIUKI_INPUT_KEY, DU_KEY_ESC, 0, &payload, &n) == 0);
    puts("PASS fx-areafix display required: no idle monitor-off during a run, a request wakes the monitor before its key, a failed wake reports the key consumed");

    /* item 3: a window served by the resident Files host is flagged */
    fake_channel(22); int files = desk_add_client(&d, 22); assert(files >= 0);
    d.clients[files].window = 1; d.clients[files].window_id = 501; d.clients[files].pid = 940;
    d.clients[files].frame = (struct desk_box){100, 100, 300, 200};
    assert(!shots_ask(&d, driver, DESK_AT_WINDOW, 501, 0, 0, &payload, &n) && !(desk_get32(payload + 16) & DESK_AT_WINDOW_RESIDENT));
    d.files_host_on = 1; d.files_host_pid = 940;
    assert(!shots_ask(&d, driver, DESK_AT_WINDOW, 501, 0, 0, &payload, &n) && (desk_get32(payload + 16) & DESK_AT_WINDOW_RESIDENT));
    d.files_host_pid = 941;
    assert(!shots_ask(&d, driver, DESK_AT_WINDOW, 501, 0, 0, &payload, &n) && !(desk_get32(payload + 16) & DESK_AT_WINDOW_RESIDENT));
    puts("PASS fx-areafix resident Files: DESK_AT_WINDOW flags the windows of the resident Files host only");

    /* item 2: a user's game holds the desktop; the driver's own fixture window */
    d.clients[files].launch_origin = DESK_LAUNCH_SELFTEST; d.files_host_on = 0;
    struct desk_client *game = &d.clients[DESK_CLIENTS - 1];
    game->channel = 99; game->pid = 999; game->launch_origin = DESK_LAUNCH_GAME;
    game->window = 1; game->window_id = 777;
    assert(desk_areatest_interrupted(&d));
    assert(shots_ask(&d, driver, DESK_AT_INPUT, CIUKI_INPUT_KEY, DU_KEY_ESC, 1, NULL, NULL) == -EBUSY);   /* a press: no */
    assert(shots_ask(&d, driver, DESK_AT_INPUT, CIUKI_INPUT_KEY, DU_KEY_ESC, 0, NULL, NULL) == 0);        /* a release: yes */
    assert(shots_ask(&d, driver, DESK_AT_WINDOW, 501, 0, 0, NULL, NULL) == 0);       /* its own fixture window */
    assert(shots_ask(&d, driver, DESK_AT_WINDOW, 777, 0, 0, NULL, NULL) == -EBUSY);  /* the user's game */
    assert(shots_ask(&d, driver, DESK_AT_TERMINATE, 999, 0, 0, NULL, NULL) == -EBUSY);
    memset(game, 0, sizeof(*game)); game->channel = game->surface = -1;
    assert(!desk_areatest_interrupted(&d));
    puts("PASS fx-areafix cleanup under a user's session: key releases and the test's own window are admitted, a press and the user's game are refused");
    drop_all(&d); desk_render_release(&d); fake_reset();
}
