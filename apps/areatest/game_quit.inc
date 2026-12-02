/* Game quit and cleanup. SPDX-License-Identifier: MIT */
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
            e = game_titled(a,"Half-Life",o);
            if (!e) e = game_keys_to(a,o->window,"28",&sent); /* IDOK = Quit (dialog 144) */
        }
    } else e = game_window(a, o) ? -ESRCH : game_close_keys(a, o);
    if (!player && e && e != -ESRCH) {
        at_figure_u(c->figures, sizeof(c->figures), "keys_error", (unsigned long long)-e);
        snprintf(via, sizeof(via), "end_task");
        e = end_task(a, o->window, o->pid); escalated = 1;
    }
    unsigned next_enter = 4000, enters = 0;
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
                    if (!family_has(a, r->pid) || in_snapshot(a, r->id)) continue;
                    if (!press_enter(a, r->id)) enters++;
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
    return result ? result : fallback ? -EAGAIN : 0;
}
