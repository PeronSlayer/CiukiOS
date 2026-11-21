/* fx-gamecheck: the owner's games, played by the area self-test (kind game,
 * docs/design/area-selftest.md section 9). Included by areatest_main.c.
 *
 * A game check launches the installed executable the way its Start menu
 * shortcut launches it: the shortcut is found in the user's and the common
 * Start Menu (a CiukiOS .lnk whose target is the executable) and opened through
 * the shell (`shell-open`, the same fm_launch_resolve + Win32 shell launch the
 * Start menu runs, so the same working directory and the loader's own shims).
 * A recipe that needs command-line switches (Quake III's console log and
 * timedemo) opens a copy of that shortcut, /Documents/SelfTest/gamecheck.lnk,
 * with the switches appended; without a shortcut the executable is opened as a
 * double-click opens it (figure via=exe). Keys go through the desktop's own
 * input entry (AREATEST INPUT) to the focused window, as keyboard keys do.
 * While a game runs the driver writes "[areatest] heartbeat <check>
 * phase=<p>,t=<s>,pid=<pid>,alive=<0|1>" to the kernel log every
 * AT_GAME_HEARTBEAT_MS, and "[areatest] phase <check> <p>" at every phase
 * change, so a hang of the whole machine still names the game and its phase
 * in the copy the netlog receiver keeps. The records the driver cannot read
 * (BOOT.LOG is the administrators' log) are evaluated by `ciuki-areatest
 * report` (model.c slice_game and the manifest predicates).
 * SPDX-License-Identifier: MIT */

#define GAME_LINK_PATH AT_REPORT_DIR "/gamecheck.lnk"
#define GAME_OPEN_MS 90000u        /* launch to the game's first window */
#define GAME_QUIT_MS 30000u        /* the quit request to the end of every process of the game */
#define GAME_QUIT_KEYS_MS 15000u   /* fx-endtask: Alt+F4 unanswered this long: Close Program's End Task, as a user does next */
#define KEY_ALT_F4 "56+62"         /* Alt (0x38) + F4 (0x3E), PC/AT set 1 */
#define GAME_SCAN_DEPTH 4u
#define GAME_SCAN_ENTRIES 3000u
#define GAME_UNRESPONSIVE_POLLS 5u /* about five seconds without an answer to the desktop's PING */
#define KEY_ESCAPE_CODE 1u
#define KEY_Z_CODE 44u             /* no mnemonic of the Half-Life launcher menu (fx-ghl, acc-hl) */
#define Q3_LOG_MAX (1024u * 1024u)

/* The Quake III switches (id Software Quake III Arena source, GPL release:
 * qcommon/common.c Com_ParseCommandLine splits on '+' outside quotes and a
 * "set" line does not skip the id logo; cmd.c Cbuf_Execute splits on ';'
 * outside quotes; cvar.c Cvar_Set_f joins the words after the name;
 * client/cl_main.c CL_DemoCompleted prints the timedemo line and runs
 * "nextdemo"). logfile 2 writes qconsole.log unbuffered in the game folder.
 * The timedemo plays the demo's own demo001 and demo002 in turn until the
 * driver ends the game; WM_CLOSE (End Task) runs "quit" (win32/win_wndproc.c). */
#define Q3_MENU_ARGS "+set logfile 2"
#define Q3_DEMO_ARGS "+set logfile 2 +set timedemo 1 +set gc_a \"demo demo001; set nextdemo vstr gc_b\"" \
                     " +set gc_b \"demo demo002; set nextdemo vstr gc_a\" +vstr gc_a"

static struct desk_launch_record game_found, game_scratch;   /* 2 KiB each: static, not on the stack */
static uint8_t game_bytes[DESK_LINK_BYTES];

/* by_name (fx-endtask): match the shortcut target's file name, not the whole
 * path, and only a target that exists (the configured install path is absent). */
struct game_find { const char *program; int found, by_name; unsigned seen, links; char path[260]; };
static int game_target_exists(const char *target)
{
    char posix[260]; struct stat st;
    return !at_game_posix_path(target, posix, sizeof(posix)) && !stat(posix, &st) && S_ISREG(st.st_mode);
}
static int game_link_read(const char *path, struct desk_launch_record *out)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    ssize_t n = read(fd, game_bytes, sizeof(game_bytes));
    close(fd);
    return n > 0 && desk_link_decode(game_bytes, (unsigned)n, out) ? 0 : -EINVAL;
}
/* Every .lnk below `dir` whose target is the program; the shortcut with the
 * fewest arguments wins (the plain "Play" shortcut, not a variant). */
static void game_scan(struct game_find *f, const char *dir, unsigned depth)
{
    if (depth > GAME_SCAN_DEPTH || f->seen > GAME_SCAN_ENTRIES) return;
    DIR *d = opendir(dir);
    if (!d) return;
    for (struct dirent *e; (e = readdir(d)) && f->seen <= GAME_SCAN_ENTRIES;) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        f->seen++;
        char path[260];
        int w = snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (w <= 0 || (size_t)w >= sizeof(path)) continue;
        size_t n = strlen(e->d_name);
        if (n > 4 && !strcasecmp(e->d_name + n - 4, ".lnk")) {
            f->links++;
            if (game_link_read(path, &game_scratch)) continue;
            if (f->by_name ? !at_game_same_executable(game_scratch.target, f->program) || !game_target_exists(game_scratch.target)
                           : !at_game_path_equal(game_scratch.target, f->program)) continue;
            if (f->found && strlen(game_scratch.arguments) >= strlen(game_found.arguments)) continue;
            game_found = game_scratch; f->found = 1;
            snprintf(f->path, sizeof(f->path), "%s", path);
            continue;
        }
        struct stat st;
        if (!stat(path, &st) && S_ISDIR(st.st_mode)) game_scan(f, path, depth + 1);
    }
    closedir(d);
}
/* The user's Start Menu (contract folder 12, CSIDL_STARTMENU) and the common
 * one (35, CSIDL_COMMON_STARTMENU; /Windows/Start Menu on layout 0), as the
 * Start menu shows both (customize_io.h sh_snapshot_load_user). */
static int game_find_shortcut_as(const char *program, struct game_find *f, int by_name)
{
    char user[260];
    const char *roots[2] = {profile_location(12, user, sizeof(user)), profile_machine_folder(35, "/Windows/Start Menu")};
    memset(f, 0, sizeof(*f));
    f->program = program; f->by_name = by_name;
    for (unsigned k = 0; k < 2; k++) if (roots[k] && (!k || !roots[0] || strcasecmp(roots[0], roots[k]))) game_scan(f, roots[k], 0);
    return f->found;
}
static int game_find_shortcut(const char *program, struct game_find *f) { return game_find_shortcut_as(program, f, 0); }
/* fx-endtask: the manifest's install path is absent (the game was installed
 * elsewhere: Worms in "C:\Team17\Worms Armageddon", the list once said
 * Worms_Armageddon). The game is found as a user finds it, from its Start
 * menu shortcut: a shortcut whose target has the same executable file name
 * and exists. The check then plays that executable (figure installed=). App
 * Paths (HKLM\...\CurrentVersion\App Paths) lives in the Win32 registry
 * store, which this native driver does not read: not consulted. */
static int game_find_installed(struct at_check *c)
{
    static struct game_find f;
    char posix[260];
    if (!game_find_shortcut_as(c->program, &f, 1) || at_game_posix_path(game_found.target, posix, sizeof(posix)) ||
        strlen(posix) >= sizeof(c->program)) return -ENOENT;
    snprintf(c->program, sizeof(c->program), "%s", posix);
    at_figure(c->figures, sizeof(c->figures), "installed", "start_menu");
    return 0;
}
/* The path to open: the shortcut itself, or a copy of it (or of the
 * executable's double-click) with `extra` appended to its arguments. */
static int game_target(struct at_check *c, const char *extra, char *path, size_t cap, char *directory, size_t dir_cap)
{
    static struct game_find f;
    int shortcut = game_find_shortcut(c->program, &f);
    at_figure(c->figures, sizeof(c->figures), "via", shortcut ? "shortcut" : "exe");
    if (!shortcut) at_figure_u(c->figures, sizeof(c->figures), "links", f.links);
    /* the working directory: the shortcut's, else the executable's folder (a double-click) */
    const char *slash = strrchr(c->program, '/');
    int own = shortcut && game_found.directory[0] && !at_game_posix_path(game_found.directory, directory, dir_cap);
    if (!own) snprintf(directory, dir_cap, "%.*s", (int)(slash ? slash - c->program : 0), c->program);
    if (!extra && (!shortcut || strlen(f.path) <= DESK_ARG_MAX)) {   /* the Start menu opens the shortcut file itself */
        snprintf(path, cap, "%s", shortcut ? f.path : c->program);
        return 0;
    }
    if (!extra) { extra = ""; at_figure(c->figures, sizeof(c->figures), "lnk", "copy"); }   /* a path too long for LAUNCH: an identical copy */
    struct desk_launch_record *r = &game_scratch;
    if (shortcut) *r = game_found;
    else {
        memset(r, 0, sizeof(*r));
        snprintf(r->label, sizeof(r->label), "%s", slash ? slash + 1 : c->program);
        snprintf(r->target, sizeof(r->target), "%s", c->program);
        snprintf(r->directory, sizeof(r->directory), "%s", directory);
        r->show = 1;
    }
    size_t used = strlen(r->arguments);
    int w = snprintf(r->arguments + used, sizeof(r->arguments) - used, "%s%s", used && *extra ? " " : "", extra);
    if (w < 0 || (size_t)w >= sizeof(r->arguments) - used) return -E2BIG;
    r->target_ino = r->target_size = 0; r->target_modified = 0; r->target_dev = r->target_type = 0;   /* a v3 copy: no identity */
    unsigned n = desk_link_encode(r, game_bytes, sizeof(game_bytes));
    if (!n) return -EINVAL;
    (void)mkdir(AT_REPORT_DIR, 0777);
    int e = write_small(GAME_LINK_PATH, (const char *)game_bytes, n);
    if (e) return e;
    snprintf(path, cap, "%s", GAME_LINK_PATH);
    return 0;
}
/* ---- phases and liveness ---------------------------------------------------- */
static void game_phase(struct app *a, struct at_check *c, const char *phase)
{
    snprintf(beat.phase, sizeof(beat.phase), "%s", phase);
    mark("phase", c->id, phase);
    beat.next = 0;   /* a heartbeat at once names the new phase */
    char text[96]; snprintf(text, sizeof(text), "%s (%s)", c->id, phase);
    status(a, ID_STATUS, text);
}
static void game_beat_begin(struct at_check *c)
{
    memset(&beat, 0, sizeof(beat));
    snprintf(beat.id, sizeof(beat.id), "%s", c->id);
    snprintf(beat.phase, sizeof(beat.phase), "launch");
    beat.began = du_now();
    beat.active = 1;
}
/* The game's main window: the one found at launch, else any window of the
 * launch's processes (the game may replace its first window). */
static int game_window(struct app *a, struct opened *o)
{
    if (windows(a) < 0) return -EIO;
    if (find_window(a, o->window) >= 0) return 0;
    (void)family_refresh(a);
    for (unsigned i = 0; i < a->list_count; i++)
        if (family_has(a, a->rows[i].pid)) { o->window = a->rows[i].id; o->pid = a->rows[i].pid; return 0; }
    return -ENOENT;
}
/* A window of the game whose title starts with `prefix` (case ignored). */
static int game_titled(struct app *a, const char *prefix, struct opened *o)
{
    if (windows(a) <= 0) return -ENOENT;
    (void)family_refresh(a);
    size_t k = strlen(prefix);
    for (unsigned i = 0; i < a->list_count; i++) {
        const struct win *r = &a->rows[i];
        if (family_has(a, r->pid) && !strncasecmp(r->title, prefix, k)) { o->window = r->id; o->pid = r->pid; return 0; }
    }
    return -ENOENT;
}
/* Watches the running game for `ms` (or until done() says so): every
 * process of the launch gone (-ESRCH), the desktop's PING unanswered for
 * GAME_UNRESPONSIVE_POLLS polls in a row (-EDEADLK), an error message box of
 * the game (-EPIPE: a window titled "Error"). 0 at the end of the time. */
typedef int (*game_done_fn)(struct app *, struct at_check *, void *);
static int game_watch(struct app *a, struct at_check *c, struct opened *o, unsigned ms, game_done_fn done, void *ctx)
{
    uint64_t t = du_now();
    unsigned unresponsive = 0;
    while (!a->closed) {
        if (family_refresh(a) == 0) return -ESRCH;
        struct opened e = *o;
        if (!game_titled(a, "Error", &e)) { *o = e; return -EPIPE; }
        if (!game_window(a, o)) {
            struct winstate s = {0};
            if (!window_state(a, o->window, &s) && ((s.flags & DESK_AT_WINDOW_UNRESPONSIVE) || s.ping_ms >= SETTLE_PING_MS * 3u)) {
                if (++unresponsive >= GAME_UNRESPONSIVE_POLLS) { at_figure_u(c->figures, sizeof(c->figures), "ping_wait_ms", s.ping_ms); return -EDEADLK; }
            } else unresponsive = 0;
        }
        if (done && done(a, c, ctx)) return 1;
        if (elapsed_ms(t) >= ms) return 0;
        sleep_ms(a, 1000);
    }
    return -ECANCELED;
}
static void game_watch_fail(struct at_check *c, unsigned *status, int e, const char *phase)
{
    char reason[AT_REASON_MAX];
    const char *what = e == -ESRCH ? "exited" : e == -EDEADLK ? "not_responding" : e == -EPIPE ? "error_dialog" : "stopped";
    snprintf(reason, sizeof(reason), "%s_%s", what, phase);
    fail(c, status, e == -EPIPE ? "error_dialog" : reason, 0);
    at_figure(c->figures, sizeof(c->figures), "phase", phase);
}
/* Keys to the game: its window must hold the focus (Switch To once). */
static int game_keys(struct app *a, struct at_check *c, struct opened *o, unsigned code, unsigned count, unsigned gap_ms, unsigned *sent)
{
    struct winstate s = {0};
    if (game_window(a, o)) return -ENOENT;
    if (!window_state(a, o->window, &s) && !(s.flags & DESK_AT_WINDOW_FOCUSED)) {
        int focused = 0;   /* another window of the game may hold it (a video window) */
        for (unsigned i = 0; i < a->list_count && !focused; i++) {
            struct winstate w = {0};
            if (family_has(a, a->rows[i].pid) && !window_state(a, a->rows[i].id, &w) && (w.flags & DESK_AT_WINDOW_FOCUSED)) focused = 1;
        }
        if (!focused) { (void)switch_to(a, o->window); sleep_ms(a, 300); }
    }
    char key[8]; snprintf(key, sizeof(key), "%u", code);
    for (unsigned k = 0; k < count && !a->closed; k++) {
        unsigned n = 0;
        int e = send_chords(a, key, &n);
        if (e) { at_figure_u(c->figures, sizeof(c->figures), "key_error", (unsigned long long)-e); return e; }
        *sent += n;
        if (gap_ms) sleep_ms(a, gap_ms);
    }
    return 0;
}
/* The whole screen while the game shows it; a lease that does not allow the
 * capture is recorded with the waiter's error (shot_err), not failed. */
static void game_shot(struct app *a, struct at_check *c, const char *label)
{
    int e = take_shot(a, c, label, NULL);
    if (e && e != -ETIMEDOUT && !strstr(c->figures, "shot_err=")) at_figure_u(c->figures, sizeof(c->figures), "shot_err", (unsigned long long)(e < 0 ? -e : e));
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
/* The game is quit the way a user quits it (fx-endtask, trial d44cde08: the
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
    char via[48] = "alt_f4";
    int e = game_window(a, o) ? -ESRCH : game_close_keys(a, o), escalated = 0, answered = 0, dialog_errors = 0, dialog_error = 0;
    if (e && e != -ESRCH) {
        at_figure_u(c->figures, sizeof(c->figures), "keys_error", (unsigned long long)-e);
        snprintf(via, sizeof(via), "end_task");
        e = end_task(a, o->window, o->pid); escalated = 1;
    }
    unsigned next_enter = 4000, enters = 0;
    int result = -ETIMEDOUT;
    while (elapsed_ms(t) < GAME_QUIT_MS && !a->closed) {
        if (family_refresh(a) == 0) { result = 0; break; }
        if (!escalated && elapsed_ms(t) >= GAME_QUIT_KEYS_MS) {
            escalated = 1; snprintf(via, sizeof(via), "alt_f4,end_task");
            e = game_window(a, o) ? -ESRCH : end_task(a, o->window, o->pid);
        }
        if (!answered && dialog_errors < 3) {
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
    return result;
}
/* The desktop shows itself again after the game: it composes a frame for a
 * change of this program's window (a lease never released, or a desktop that
 * never took the screen back, composes nothing). fx-endtask: the counters are
 * the desktop's totals since it started (DESK_AT_STATS, desk_stats_total);
 * a count that goes backwards is no evidence either way and is reported as
 * stats_went_back, never as an underflowed figure. */
static int game_desktop_back(struct app *a, struct at_check *c)
{
    static unsigned serial;
    struct stats before, after;
    sleep_ms(a, 1000);
    if (read_stats(a, &before)) return -EIO;
    char text[48]; snprintf(text, sizeof(text), "Desktop check %u", ++serial);
    status(a, ID_COUNTS, text);
    sleep_ms(a, 1500);
    if (read_stats(a, &after)) return -EIO;
    int back = 0;
    uint64_t frames = at_counter_delta(before.frames, after.frames, &back);
    if (back) { at_figure(c->figures, sizeof(c->figures), "desk_frames", "went_back"); return -ERANGE; }
    at_figure_u(c->figures, sizeof(c->figures), "desk_frames", frames);
    return frames ? 0 : -EAGAIN;
}

/* ---- Quake III's console log ----------------------------------------------- */
/* qconsole.log below the working directory (fs_homepath on Windows is the
 * folder it starts in) or the executable's folder: demoq3 for the demo, baseq3
 * for the full game; the newest one written since the launch. */
static int q3_log(const char *directory, const char *program, uint64_t since_unix, struct at_timedemo *td)
{
    static const char *const games[2] = {"demoq3", "baseq3"};
    char base[2][260], best[300] = "";
    long long newest = -1;
    const char *slash = strrchr(program, '/');
    snprintf(base[0], sizeof(base[0]), "%s", directory);
    snprintf(base[1], sizeof(base[1]), "%.*s", (int)(slash ? slash - program : 0), program);
    for (unsigned b = 0; b < 2; b++)
        for (unsigned g = 0; g < 2; g++) {
            char path[300]; struct stat st;
            snprintf(path, sizeof(path), "%s/%s/qconsole.log", base[b], games[g]);
            if (stat(path, &st) || (uint64_t)st.st_mtime + 2u < since_unix) continue;
            if ((long long)st.st_mtime > newest) { newest = (long long)st.st_mtime; snprintf(best, sizeof(best), "%s", path); }
        }
    if (!best[0]) { memset(td, 0, sizeof(*td)); return -ENOENT; }
    char *text = NULL; size_t length = 0;
    int e = read_text(best, &text, &length);
    if (e == -EFBIG) return e;
    if (e) { memset(td, 0, sizeof(*td)); return e; }
    at_timedemo_scan(td, text, length);
    free(text);
    return 0;
}
struct q3_wait { const char *directory, *program; uint64_t since_unix, last_ns; struct at_timedemo td; int log; int want; };
/* done() of game_watch: the console log (read every 3 s) shows the UI (want 0)
 * or a timedemo result (want 1). */
static int q3_progress(struct app *a, struct at_check *c, void *ctx)
{
    (void)a; (void)c;
    struct q3_wait *w = ctx;
    if (w->last_ns && du_now() - w->last_ns < 3000ull * MS) return 0;
    w->last_ns = du_now();
    w->log = q3_log(w->directory, w->program, w->since_unix, &w->td);
    return w->want ? w->td.runs > 0 : w->td.ui_loaded;
}
static void q3_figures(struct at_check *c, const struct q3_wait *w)
{
    if (w->log) { at_figure(c->figures, sizeof(c->figures), "qlog", w->log == -ENOENT ? "none" : "unreadable"); return; }
    at_figure_u(c->figures, sizeof(c->figures), "qlog_lines", w->td.lines);
    if (w->td.runs) {
        char v[24];
        snprintf(v, sizeof(v), "%u.%u", w->td.fps10_sum / w->td.runs / 10u, w->td.fps10_sum / w->td.runs % 10u);
        at_figure_u(c->figures, sizeof(c->figures), "td_runs", w->td.runs);
        at_figure(c->figures, sizeof(c->figures), "td_fps", v);
        snprintf(v, sizeof(v), "%u.%u", w->td.fps10_min / 10u, w->td.fps10_min % 10u);
        at_figure(c->figures, sizeof(c->figures), "td_min", v);
        at_figure_u(c->figures, sizeof(c->figures), "td_frames", w->td.frames);
    }
    if (w->td.error[0]) at_figure(c->figures, sizeof(c->figures), "q3_error", w->td.error);
}

/* ---- the check -------------------------------------------------------------- */
static unsigned check_game(struct app *a, struct at_check *c, uint64_t t0)
{
    unsigned status = AT_PASS, recipe = at_game_recipe(c->arg), keys = 0;
    struct stat st;
    if (stat(c->program, &st) && game_find_installed(c)) { at_set_reason(c, "not_installed"); return AT_SKIP; }
    int q3 = recipe == AT_GAME_Q3MENU || recipe == AT_GAME_Q3DEMO;
    char path[300], directory[260];
    int e = 0;
    if (q3) e = game_target(c, recipe == AT_GAME_Q3DEMO ? Q3_DEMO_ARGS : Q3_MENU_ARGS, path, sizeof(path), directory, sizeof(directory));
    else e = game_target(c, NULL, path, sizeof(path), directory, sizeof(directory));
    if (e) { fail(c, &status, "shortcut_unusable", e); return status; }
    /* fx-q3stab (trial d44cde08): a game whose earlier instance is still
     * running is not started again (two leaked Quake III kept the display
     * lease from the next ones and filled the machine): the check fails and
     * names the running pid; ending it is the trial's next step. */
    {
        int n; const struct ciuki_proc_record *r = process_list(&n);
        for (int i = 0; i < n; i++) if (at_game_process_is(c->program, r[i].name)) {
            at_figure_u(c->figures, sizeof(c->figures), "running_pid", r[i].pid);
            fail(c, &status, "previous_instance_running", 0);
            return status;
        }
    }
    game_beat_begin(c);
    uint64_t launched_unix = (uint64_t)time(NULL);
    take_snapshot(a);
    int pid = -EBUSY;
    for (unsigned attempt = 0; attempt < 3 && pid == -EBUSY && !a->closed; attempt++) {   /* the shell's launch worker is busy */
        if (attempt) sleep_ms(a, 1000);
        pid = launch(a, "shell-open", path);
    }
    at_figure_u(c->figures, sizeof(c->figures), "launch_ms", elapsed_ms(t0));
    if (pid < 0) { beat.active = 0; fail(c, &status, "launch_refused", pid); return status; }
    beat.pid = (uint32_t)pid;
    struct opened o = {0};
    char text[16];
    if (wait_window(a, (uint32_t)pid, t0, GAME_OPEN_MS, &o)) {
        c->pid = (uint32_t)pid; snprintf(text, sizeof(text), "%u", (unsigned)pid); mark("pid", c->id, text);
        beat.active = 0; fail(c, &status, "no_window", 0); return status;
    }
    if (!pid) { a->family[0] = o.pid; a->family_count = 1; beat.pid = o.pid; }
    c->pid = pid ? (uint32_t)pid : o.pid;
    snprintf(text, sizeof(text), "%u", (unsigned)c->pid); mark("pid", c->id, text);
    at_figure_u(c->figures, sizeof(c->figures), "open_ms", o.open_ms);
    struct q3_wait w = {directory, c->program, launched_unix, 0, {0}, -ENOENT, 0};
    int quit = 1;   /* end the game at the end (not after it exited by itself) */
    switch (recipe) {
    case AT_GAME_Q3MENU: {
        /* the id logo, then the main menu (the UI VM loads; the console log says so) */
        game_phase(a, c, "intro");
        w.want = 0;
        e = game_watch(a, c, &o, 60000, q3_progress, &w);
        if (e == 1) {
            game_phase(a, c, "menu");
            at_figure_u(c->figures, sizeof(c->figures), "menu_ms", elapsed_ms(t0));
            e = game_watch(a, c, &o, 15000, NULL, NULL);
            if (!e) game_shot(a, c, "menu");
        } else if (!e) { (void)q3_progress(a, c, &w); if (!w.td.ui_loaded) fail(c, &status, w.log ? "no_console_log" : "no_menu", 0); }
        if (e < 0) { game_watch_fail(c, &status, e, "menu"); quit = e != -ESRCH; }
        w.last_ns = 0; (void)q3_progress(a, c, &w);
        q3_figures(c, &w);
        break;
    }
    case AT_GAME_Q3DEMO: {
        /* the timedemo loop for at least AT_GAME_RUN_MS and one result; the
         * check's bound leaves a minute for the quit */
        game_phase(a, c, "timedemo");
        unsigned limit = c->bound_ms > 60000u + AT_GAME_RUN_MS ? c->bound_ms - 60000u : AT_GAME_RUN_MS;
        int shot = 0;
        w.want = 1;
        for (;;) {
            e = game_watch(a, c, &o, 5000, NULL, NULL);
            if (e < 0) break;
            w.last_ns = 0; (void)q3_progress(a, c, &w);
            if (!shot && w.td.cgame_loaded && elapsed_ms(t0) >= 60000u) { game_shot(a, c, "ingame"); shot = 1; }
            if (w.td.error[0]) { e = -EPIPE; break; }
            unsigned ran = elapsed_ms(t0);
            if (ran >= AT_GAME_RUN_MS && w.td.runs) { e = 0; break; }
            if (ran >= limit) { e = -ETIMEDOUT; break; }
        }
        at_figure_u(c->figures, sizeof(c->figures), "run_ms", elapsed_ms(t0));
        if (e == -EPIPE && w.td.error[0]) fail(c, &status, "q3_error", 0);
        else if (e == -ETIMEDOUT) fail(c, &status, w.log ? "no_console_log" : "no_timedemo", 0);
        else if (e < 0) { game_watch_fail(c, &status, e, "timedemo"); quit = e != -ESRCH; }
        q3_figures(c, &w);
        if (status == AT_PASS && w.td.runs && w.td.fps10_min < AT_GAME_FPS_FLOOR * 10u) fail(c, &status, "fps_low", 0);
        break;
    }
    case AT_GAME_HL: {
        /* the launcher plays media\sierra.avi and media\valve.avi; a user presses
         * keys meanwhile (fx-ghl: upd12j dropped the connection and never showed
         * the menu), then the launcher's Half-Life window with its menu */
        game_phase(a, c, "intro");
        sleep_ms(a, 2000);
        e = game_keys(a, c, &o, KEY_Z_CODE, 48, 60, &keys);
        if (!e) { sleep_ms(a, 1500); e = game_keys(a, c, &o, KEY_Z_CODE, 48, 60, &keys); }
        at_figure_u(c->figures, sizeof(c->figures), "keys", keys);
        game_phase(a, c, "menu-wait");
        struct opened menu = o;
        uint64_t t = du_now(); e = -ETIMEDOUT;
        while (elapsed_ms(t) < 90000u && !a->closed) {
            int watched = game_watch(a, c, &o, 1000, NULL, NULL);
            if (watched < 0) { e = watched; break; }
            if (!game_titled(a, "Half-Life", &menu)) {
                struct winstate s = {0};
                unsigned bound = c->bound_ms; c->bound_ms = 30000;   /* wait_settled counts from now */
                int settled = wait_settled_as(a, c, menu.window, du_now(), &s, 1);   /* drawn and answering: an owner-drawn menu may animate */
                c->bound_ms = bound;
                if (!settled) { e = 0; break; }
                if (settled == -EDEADLK) { e = -EDEADLK; break; }
            }
        }
        if (e) { if (e == -ETIMEDOUT) fail(c, &status, "no_menu", 0); else { game_watch_fail(c, &status, e, "menu"); quit = e != -ESRCH; } break; }
        game_phase(a, c, "menu");
        at_figure_u(c->figures, sizeof(c->figures), "menu_ms", elapsed_ms(t0));
        o = menu;
        (void)shoot_window(a, c, menu.window, "menu", NULL);   /* fx-testsgreen: the merge with fx-areafix2 left the old arity; no cover verdict for a game window */
        e = game_watch(a, c, &o, 5000, NULL, NULL);
        if (e < 0) { game_watch_fail(c, &status, e, "menu"); quit = e != -ESRCH; }
        break;
    }
    case AT_GAME_WORMS: {
        /* the intro (DirectDraw, full screen), Escape to the main menu, the menu */
        game_phase(a, c, "intro");
        e = game_watch(a, c, &o, 20000, NULL, NULL);
        if (!e) {
            game_shot(a, c, "intro");
            e = game_keys(a, c, &o, KEY_ESCAPE_CODE, 2, 1500, &keys);
            at_figure_u(c->figures, sizeof(c->figures), "keys", keys);
            if (!e) {
                game_phase(a, c, "menu");
                e = game_watch(a, c, &o, 15000, NULL, NULL);
                if (!e) game_shot(a, c, "menu");
            }
        }
        if (e == -EPIPE) {   /* "Please insert the Worms Armageddon CD" and the like: report-side dialog= names it */
            fail(c, &status, "error_dialog", 0);
            (void)press_enter(a, o.window);
        } else if (e < 0) { game_watch_fail(c, &status, e, beat.phase); quit = e != -ESRCH; }
        break;
    }
    default:
        fail(c, &status, "unknown_recipe", 0);
        break;
    }
    if (quit) {
        game_phase(a, c, "quit");
        if (game_quit(a, c, &o)) { if (status == AT_PASS) fail(c, &status, "quit_timeout", 0); }
    }
    game_phase(a, c, "desktop");
    beat.active = 0;
    int back = game_desktop_back(a, c);
    if (back && status == AT_PASS) fail(c, &status, back == -ERANGE ? "stats_went_back" : back == -EIO ? "stats_refused" : "desktop_not_restored", 0);
    mark("phase", c->id, "done");
    return status;
}
