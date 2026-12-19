/* Game quit and cleanup. SPDX-License-Identifier: MIT */
/* A failed quit never leaves a game in front of the next check. Use the
 * desktop's termination authority (native kill cannot cross process groups),
 * then observe the process list, including descendants with no windows.
 * Failure to prove cleanup stops the run. Cancellation still cleans up. */
static int game_cleanup(struct app *a, struct at_check *c)
{
    uint64_t began = du_now();
    int saved = a->cleaning, was_closed = a->closed, error = 0;
    a->cleaning = 1;
    a->closed = 0;
    unsigned killed = 0;
    for (;;) {
        int live = family_refresh(a);
        if (!live) break;
        if (live < 0) error = -EIO;
        for (unsigned i = killed; i < a->family_count; i++) {
            int r = at_call(a, DESK_AT_TERMINATE, a->family[i], 0, 0, 1000);
            /* Still attempt the other known members if an inventory read
             * or one termination failed; never claim complete cleanup. */
            if (r && r != -ESRCH && !error) error = r;
            killed = i + 1;
        }
        if (error) break;
        if (elapsed_ms(began) >= 5000) { error = -ETIMEDOUT; break; }
        sleep_ms(a, 100);
    }
    a->cleaning = saved;
    a->closed |= was_closed;
    at_figure(c->figures, sizeof(c->figures), "cleanup", error ? "failed" : "terminated");
    if (error) {
        at_figure_u(c->figures, sizeof(c->figures), "cleanup_error", (unsigned)-error);
        stop_run(a, "cleanup_failed");   /* fx-areafix item 4 */
    }
    mark("quit-cleanup", c->id, error ? "failed_stop_run" : "all_processes_exited");
    return error;
}
static void game_open_cleanup(struct app *a, struct at_check *c, uint32_t pid)
{
    if (pid) (void)game_cleanup(a,c); /* a failed launch can own a live, windowless process */
    else {
        /* No process identity was returned and no window identified it:
         * never terminate a previous family or continue past this launch. */
        stop_run(a,"unknown_process");
        mark("quit-cleanup",c->id,"unknown_process_stop_run");
    }
}
static void game_launch_cleanup(struct app *a, struct at_check *c, int result)
{
    /* A queued launch can start even though its reply misses our deadline.
     * Without its PID neither discovery nor family cleanup can be proved. */
    if (result==-ETIMEDOUT) {
        at_figure(c->figures,sizeof(c->figures),"cleanup","unknown_process");
        game_open_cleanup(a,c,0);
    }
}
/* fx-endtask: Alt+F4 to the game's focused window, as a user closes it (the
 * desktop's Alt+F4 is desk_user_close: WM_CLOSE through SC_CLOSE, the title
 * button's path). Never sent while no window of the game holds the focus:
 * Alt+F4 on the desktop opens Shut Down. -EACCES when the focus cannot be
 * given to the game, -ENOENT when it has no window. */
static int game_close_keys(struct app *a, struct opened *o)
{
    if (game_window(a, o)) return -ENOENT;
    for (unsigned attempt = 0;; attempt++) {
        int focused = 0;
        struct winstate s = {0};
        if (!window_state(a, o->window, &s) && (s.flags & DESK_AT_WINDOW_FOCUSED)) focused = 1;
        for (unsigned i = 0; i < a->list_count && !focused; i++) {
            struct winstate w = {0};
            if (family_has(a, a->rows[i].pid) && !window_state(a, a->rows[i].id, &w) && (w.flags & DESK_AT_WINDOW_FOCUSED)) focused = 1;
        }
        if (focused) break;
        if (attempt) return -EACCES;
        (void)switch_to(a, o->window); sleep_ms(a, 300);
        if (game_window(a, o)) return -ENOENT;
    }
    unsigned n = 0;
    return send_chords(a, KEY_ALT_F4, &n);
}
/* Half-Life first uses Esc (from play), the launcher's IDOK (Quit) and the
 * new confirmation's Enter. IDOK is language independent: the trial's
 * Italian button is Sm&etti, not &Quit. See fx-stwin32.md and fx-hlacc3.md.
 * Cleanup after a refused/timed-out menu quit always records and returns failure.
 * Other games retain the existing close sequence below.
 * The game is quit the way a user quits it (fx-endtask, trial d44cde08: the
 * driver's End Task armed the desktop's HungAppTimeout and a hidden window of
 * the ending process brought "This program is not responding"): Alt+F4 to
 * its focused window, Enter on a window the game opens to confirm (its
 * default button), until every process of the launch has ended. A game that
 * has not ended GAME_QUIT_KEYS_MS after Alt+F4 gets Close Program's End Task
 * (what a user does next); End Task alone when the keys cannot reach it.
 * fx-q3stab round 2: "This program is not responding" opened for the game
 * (End Task on a window still closing opens it at once; a game that stops
 * answering after Alt+F4 gets it after the HungAppTimeout) is answered with
 * its End Task, as a Windows 98 user does: the shell terminates the
 * process, so a game the self-test started always ends. The check still
 * fails on the report's reject of that dialog. Figure quit_via names the path
 * taken (`...,dialog_end_task`); dialog_error when the dialog could not be
 * answered (figures are AT_FIGURES_MAX bytes: no timing figure for it). */
static int game_quit(struct app *a, struct at_check *c, struct opened *o)
{
    uint64_t t = du_now();
    take_snapshot(a);
    unsigned recipe = at_game_recipe(c->arg), sent = 0;
    int player = recipe == AT_GAME_HL || recipe == AT_GAME_HLNEW;
    char via[64] = "alt_f4";
    int e = 0, fallback = 0, escalated = 0, answered = 0, dialog_errors = 0, dialog_error = 0;
    if (player) {
        snprintf(via, sizeof(via), "menu_quit");
        if (recipe == AT_GAME_HLNEW) {
            e = game_window(a, o) ? -ENOENT : game_keys_to(a, o->window, "1", &sent);
            if (!e) sleep_ms(a, 1000);   /* Esc returns to the launcher menu */
        }
        take_snapshot(a);   /* only the Quit confirmation is new after this point */
        if (!e) {
            /* Address the shown launcher, not whichever game window happens
             * to hold focus (the engine has another Half-Life window). */
            e = game_launcher(a,o);
            if (!e) e = game_keys_to(a,o->window,"28",&sent); /* IDOK = Quit (dialog 144) */
        }
    } else e = game_window(a, o) ? -ESRCH : game_close_keys(a, o);
    if (!player && e && e != -ESRCH) {
        at_figure_u(c->figures, sizeof(c->figures), "keys_error", (unsigned long long)-e);
        snprintf(via, sizeof(via), "end_task");
        e = end_task(a, o->window, o->pid); escalated = 1;
    }
    unsigned next_enter = 4000, enters = 0;
    uint32_t entered[8] = {0}; unsigned entered_count = 0;
    int result = -ETIMEDOUT;
    unsigned close_at = GAME_QUIT_KEYS_MS;
    while (elapsed_ms(t) < GAME_QUIT_MS + (player ? GAME_QUIT_KEYS_MS : 0u) && !a->closed) {
        if (family_refresh(a) == 0) { result = 0; break; }
        if (player && !fallback && (e || elapsed_ms(t) >= GAME_QUIT_KEYS_MS)) {
            fallback = 1;
            mark("quit-fallback", c->id, "player_quit_failed");
            snprintf(via, sizeof(via), "menu_quit,alt_f4");
            e = game_close_keys(a, o);
            close_at = elapsed_ms(t) + GAME_QUIT_KEYS_MS;
            if (e) close_at = elapsed_ms(t);   /* keys refused: End Task */
        }
        if (!escalated && (!player || fallback) && elapsed_ms(t) >= close_at) {
            escalated = 1;
            snprintf(via, sizeof(via), "%s", player ? "menu_quit,alt_f4,end_task" : "alt_f4,end_task");
            e = game_window(a, o) ? -ESRCH : end_task(a, o->window, o->pid);
        }
        if ((!player || fallback) && !answered && dialog_errors < 3) {
            uint32_t kind = 0;
            int r = dialog_end_task(a, a->family, a->family_count, &kind);
            if (r == 1) {
                answered = 1;
                size_t n = strlen(via);
                snprintf(via + n, sizeof(via) - n, ",%s", dialog_via(kind));
                continue;   /* the next turn sees the processes end; no Enter meanwhile */
            }
            if (r < 0) { dialog_errors++; dialog_error = r; }
        }
        if (elapsed_ms(t) >= next_enter) {
            next_enter += 4000;
            if (windows(a) > 0)
                for (unsigned i = 0; i < a->list_count; i++) {
                    const struct win *r = &a->rows[i];
                    struct winstate state = {0};
                    if (!family_has(a, r->pid) || in_snapshot(a, r->id) ||
                        (r->flags & (DESK_WINDOW_HIDDEN | DESK_WINDOW_MINIMIZED)) ||
                        window_state(a, r->id, &state) || !(state.flags & DESK_AT_WINDOW_FOCUSED)) continue;
                    unsigned k = 0;
                    while (k < entered_count && entered[k] != r->id) k++;
                    if (k < entered_count || entered_count == 8) continue;
                    /* Do not refocus an older modal dialog or repeatedly
                     * accept a CD-retry/error prompt behind Quit. */
                    if (!press_enter(a, r->id)) { enters++; entered[entered_count++] = r->id; }
                    break;
                }
        }
        sleep_ms(a, 250);
    }
    at_figure_u(c->figures, sizeof(c->figures), "quit_ms", elapsed_ms(t));
    at_figure(c->figures, sizeof(c->figures), "quit_via", via);
    if (enters) at_figure_u(c->figures, sizeof(c->figures), "quit_keys", enters);
    if (e && e != -ESRCH && result) at_figure_u(c->figures, sizeof(c->figures), "end_task_error", (unsigned long long)-e);
    if (dialog_error) at_figure_u(c->figures, sizeof(c->figures), "dialog_error", (unsigned long long)-dialog_error);
    if (result) (void)game_cleanup(a, c);
    return result ? result : (fallback || escalated || answered) ? -EAGAIN : 0;
}
