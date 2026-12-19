/* fx-area-selftest: the area self-test model shared by the on-target driver
 * (/Programs/areatest), the SSH command (ciuki-areatest in ciuki-shell) and
 * the host tests. Portable C, no desktop or kernel dependency.
 *
 * - The manifest (config/area-selftest.lst, staged as
 *   /System/AreaTest/AREATEST.LST): areas, checks and every inventory row of
 *   docs/design/os-feature-inventory.md with its area.
 * - The request file the SSH command writes and the desktop honours
 *   (/System/Settings/areatest.req, administrators only).
 * - The report (/Documents/SelfTest/AREATEST.LOG): one CHECK line per check,
 *   one ROW line per inventory row, a SUMMARY line.
 * - The log slice evaluation: the driver marks each check in the kernel log
 *   ("[areatest] begin <check> run=<run>"); the SSH command reads BOOT.LOG
 *   through the administrator log service and applies each check's
 *   expect/reject predicates to the lines between its markers.
 * Design: docs/design/area-selftest.md.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_MODEL_H
#define CIUKI_AREATEST_MODEL_H
#include <stddef.h>
#include <stdint.h>

#define AT_FORMAT 1u
#define AT_AREAS 9u            /* 0 core (outside the lanes) and fx-areas 1..8 */
#define AT_CHECKS_MAX 256u
#define AT_ROWS_MAX 448u
#define AT_CHECK_ROWS 12u
/* fx-wormsmatch round 2: 8 (games.worms.match rejects the covered game window's
 * unvalidated WM_PAINT), the most the 8-bit expect_hit/reject_hit masks of
 * struct at_slice hold; fx-t23verify 6 (the lease-revoke and Worms-route
 * records); fx-endtask had 4. */
#define AT_PREDICATES 8u
#define AT_ID_MAX 32u
#define AT_ROW_ID_MAX 12u
#define AT_TEXT_MAX 160u
#define AT_FIGURES_MAX 400u   /* fx-t23verify: a played game check carries its desktop, key and lease figures (240 before) */
#define AT_REASON_MAX 48u
#define AT_LINE_MAX 768u   /* fx-anim3d: the animate record grew past 450 bytes */
#define AT_STEPS_MAX 640u           /* fx-rtfm: a ui check's steps= text */
#define AT_MANIFEST_LINE_MAX 1024u  /* fx-rtfm: a manifest line (a ui check carries its steps) */

#define AT_MANIFEST_PATH "/System/AreaTest/AREATEST.LST"
#define AT_REQUEST_PATH "/System/Settings/areatest.req"
#define AT_REPORT_DIR "/Documents/SelfTest"
#define AT_REPORT_PATH "/Documents/SelfTest/AREATEST.LOG"
#define AT_FINAL_PATH "/Documents/SelfTest/AREAREPORT.TXT"
#define AT_MENU_PATH "/Documents/SelfTest/AREAMENU.TXT"   /* shell.menu: every census row (fx-areafix1) */
#define AT_REQUEST_MAX_AGE_S 600u   /* a request older than ten minutes is ignored */
#define AT_MARK_PREFIX "[areatest] "

enum at_kind {
    AT_KIND_NONE = 0,
    AT_KIND_PROGRAM,   /* launch through the desktop, window, settle, close */
    AT_KIND_MENU,      /* Start menu census: every entry resolves, icons distinct */
    AT_KIND_FRAMES,    /* the desktop's frame script: full frames and a window drag */
    AT_KIND_SCROLL,    /* the driver's own window scrolls through DESK_SCROLL */
    AT_KIND_GL,        /* a GL program with a full-screen lease (mode change) */
    AT_KIND_WIN32,     /* an authored Win32 fixture opened through the shell */
    AT_KIND_DOS,       /* a DOS Box running a program */
    AT_KIND_INSTALLER, /* install and uninstall through Add/Remove Programs */
    AT_KIND_STANDBY,   /* stand by and resume (only when the request allows it) */
    AT_KIND_KEYS,      /* volume and brightness keys through the desktop's handler */
    AT_KIND_KERNEL,    /* evidence of the T-boot self-test (SELFTEST.LOG) */
    AT_KIND_INPUT,     /* a key chord through the desktop's input path, then the window it opens */
    AT_KIND_FILES,     /* Files folder changes: open the parent, enter the folder by type-ahead, Up, Back (filesperf4) */
    AT_KIND_GAME,      /* fx-gamecheck: an installed game from its Start menu shortcut, driven by a recipe (arg=) */
    AT_KIND_LOGON,     /* fx-animfluid: the logon screen's transitions of this boot, from BOOT.LOG */
    AT_KIND_SESSION,   /* fx-animfluid: the session's start, stall and first-frame records of this boot, from BOOT.LOG */
    AT_KIND_UI,        /* fx-rtfm: a scripted user session (steps=) in a scratch folder the check creates and removes */
    AT_KIND_DESK,      /* fx-t23verify: the desktop shell itself driven by keys (arg=<recipe>: newfile) */
    AT_KIND_COUNT
};
enum at_status {
    AT_PENDING = 0, AT_PASS, AT_FAIL, AT_SKIP, AT_UNCHECKED, AT_KERNEL, AT_STATUS_COUNT
};

struct at_check {
    char id[AT_ID_MAX];
    unsigned kind, area, bound_ms;
    char program[96];                /* catalogue name, or an absolute path for WIN32 */
    char arg[AT_TEXT_MAX];           /* LAUNCH argument (spaces split into argv) */
    char kernel[AT_ID_MAX];          /* KERNEL: the SELFTEST.LOG check id */
    char steps[AT_STEPS_MAX];        /* UI: the scripted session (fx-rtfm, at_ui_parse) */
    char expect[AT_PREDICATES][96];  /* log lines that must appear in the check's slice */
    char reject[AT_PREDICATES][96];  /* log lines that must not appear */
    char rows[AT_CHECK_ROWS][AT_ROW_ID_MAX];
    unsigned row_count;
    /* results */
    unsigned status, ms;
    uint32_t pid;
    char figures[AT_FIGURES_MAX];
    char reason[AT_REASON_MAX];
    unsigned reason_failed;          /* fx-areafix item 4: reason is the check's first failure (at_fail_reason) */
};
struct at_row {
    char id[AT_ROW_ID_MAX];
    unsigned area;
    char gap[AT_REASON_MAX];   /* why no runtime check exists yet (manifest) */
    unsigned status;           /* aggregated */
};
struct at_manifest {
    unsigned format, area_count, check_count, row_count;
    char area_key[AT_AREAS][16];
    char area_name[AT_AREAS][72];
    struct at_check checks[AT_CHECKS_MAX];
    struct at_row rows[AT_ROWS_MAX];
    /* fx-areafix item 4: the driver stopped before the end of the manifest
     * (a failed cleanup left a fixture running, a cancel, the desktop gone):
     * the check it stopped after and why (SUMMARY aborted=1 aborted_by=<id>
     * abort_reason=<r>). */
    unsigned aborted;
    char aborted_by[AT_ID_MAX];
    char abort_reason[AT_REASON_MAX];
};

const char *at_kind_name(unsigned kind);
unsigned at_kind_parse(const char *name);
const char *at_status_name(unsigned status);
unsigned at_status_parse(const char *name);

/* Parses the manifest text. Returns 0, or -1 with a "line N: ..." message. */
int at_manifest_parse(struct at_manifest *, const char *text, size_t length, char *error, size_t error_size);
int at_manifest_check_index(const struct at_manifest *, const char *id);
int at_manifest_row_index(const struct at_manifest *, const char *id);
/* Keep only the checks whose id starts with one of the comma-separated
 * prefixes (empty or NULL keeps all); the others become SKIP filtered. */
void at_manifest_filter(struct at_manifest *, const char *prefixes);

/* Row status from its checks: UNCHECKED without checks; FAIL if any FAIL;
 * UNCHECKED if a check never ran (PENDING); KERNEL while a T-boot check is
 * unresolved; PASS if at least one PASS and the rest PASS/SKIP; SKIP if every
 * check skipped. */
void at_rows_aggregate(struct at_manifest *);
struct at_counts { unsigned checks[AT_STATUS_COUNT], rows[AT_STATUS_COUNT]; };
void at_counts(const struct at_manifest *, struct at_counts *);

/* Report text. Lines end in "\n"; at most AT_LINE_MAX bytes each. Every
 * function returns the length written (0 when it did not fit). */
size_t at_report_header(char *out, size_t cap, const char *run, const char *request, const char *build, uint64_t started);
size_t at_report_check(char *out, size_t cap, const struct at_check *);
size_t at_report_row(char *out, size_t cap, const struct at_manifest *, unsigned row);
size_t at_report_summary(char *out, size_t cap, const struct at_manifest *, uint64_t ms);
/* Reads the CHECK lines of a report back into the manifest (statuses,
 * figures, reason, pid). Returns the number of checks updated, -1 on a bad
 * header. Unknown ids are ignored. `complete` is set when SUMMARY is present;
 * its aborted=1 aborted_by= abort_reason= fill the manifest's abort record. */
int at_report_load(struct at_manifest *, const char *text, size_t length, char *run, size_t run_size, int *complete);

/* key=value figure helpers (values: [A-Za-z0-9_:.,/+-], others become '_'). */
void at_figure(char *figures, size_t cap, const char *key, const char *value);
void at_figure_u(char *figures, size_t cap, const char *key, unsigned long long value);
void at_set_reason(struct at_check *, const char *reason);
/* fx-areafix item 4: a failure reason. The check keeps its first one (the
 * cause; trial boot 197 reported input.backspace's fourth, after its step 1
 * failed); each later different one is added as a figure then=<reason>. */
void at_fail_reason(struct at_check *, const char *reason);
/* Records that the driver stopped after check `id` for `reason` (the first
 * call wins). */
void at_manifest_abort(struct at_manifest *, const char *id, const char *reason);
/* Final status of a check from its measured bound: a check that took longer
 * than its bound fails with deadline_exceeded=1. */
void at_check_finish(struct at_check *, unsigned status, unsigned ms);

/* Request file: "areatest-request format=1 id=<hex8> time=<unix> only=<prefixes> standby=0|1". */
struct at_request { char id[16]; uint64_t time; char only[AT_TEXT_MAX]; int standby; };
size_t at_request_format(char *out, size_t cap, const struct at_request *);
int at_request_parse(struct at_request *, const char *text, size_t length);
/* The desktop-to-program handover on argv (atfix): four words, `--request=<id>
 * --time=<unix> --only=<csv|-> --standby=<0|1>`, written into `count` buffers
 * of `stride` bytes (stride >= AT_TEXT_MAX + 16). Returns the word count. */
#define AT_REQUEST_ARGC 4
int at_request_args(const struct at_request *, char *out, size_t stride, unsigned count);
/* Parses and removes those words from argv[0..argc) (argv[0] is the program
 * name); the other words go to rest[] (may be NULL), counted in *rest_count.
 * -1 when the id or the time is missing or any value is invalid. */
int at_request_from_args(struct at_request *, int argc, char *const *argv, char **rest, int *rest_count);
/* 1 when the request is fresh at `now` (not older than AT_REQUEST_MAX_AGE_S,
 * not more than 60 s in the future), else 0. */
int at_request_fresh(const struct at_request *, uint64_t now);
/* trial.cfg: the SSH service is enabled (`ssh=1`), the same rule as
 * system_ssh_parse (ciuki/system_settings.h). */
int at_trial_ssh_enabled(const char *text, size_t length);
/* The desktop's request watcher: 1 when trial.cfg enables the SSH service,
 * the request parses, is fresh at `now` and its id differs from `last_id`
 * (the request this desktop process already honoured); fills *out. */
int at_request_should_launch(const char *trial, size_t trial_length, const char *request, size_t request_length,
                             uint64_t now, const char *last_id, struct at_request *out);

/* fx-sshchk item 6: a request runs exactly once, one run at a time.
 * The run record (AT_RUN_PATH) is written by the desktop watcher, made
 * durable (fsync) BEFORE it starts /Programs/areatest and again when the run
 * ends; a request whose id is the record's run or refused id is consumed,
 * across desktop restarts, crashes and reboots within the request's
 * freshness window. ciuki-areatest reads it for `start` (refuses while a run
 * is running), `status` and `cancel`; `cancel` writes AT_CANCEL_PATH, which
 * the desktop (and the driver itself, between its waits) honour.
 *   "areatest-run format=1 id=<id|-> state=<s> pid=<n> started=<unix>
 *    changed=<unix> refused=<id|-> refused_time=<unix>"
 *   "areatest-cancel format=1 id=<id> time=<unix>" */
#define AT_RUN_PATH AT_REPORT_DIR "/AREATEST.RUN"
#define AT_CANCEL_PATH "/System/Settings/areatest.cancel"
#define AT_CANCEL_GRACE_S 60u   /* a cancelled driver that has not closed by then is terminated */
enum at_run_state {
    AT_RUN_NONE = 0,     /* no run recorded */
    AT_RUN_RUNNING,      /* started by the desktop instance that wrote it */
    AT_RUN_ENDED,        /* the driver exited */
    AT_RUN_CANCELLED,    /* cancelled before it started, or stopped by `cancel` */
    AT_RUN_INTERRUPTED,  /* the desktop that started it went away (restart, crash, reboot) */
    AT_RUN_FAILED,       /* the launch failed */
    AT_RUN_STATES
};
struct at_run {
    char id[16]; unsigned state; uint32_t pid; uint64_t started, changed;
    char refused[16]; uint64_t refused_time;
};
const char *at_run_state_name(unsigned state);
size_t at_run_format(char *out, size_t cap, const struct at_run *);
/* 0 and *run filled; -1 (and *run zeroed: no run) for anything else. */
int at_run_parse(struct at_run *, const char *text, size_t length);
size_t at_cancel_format(char *out, size_t cap, const char *id, uint64_t time);
/* 0 and the id (8 hex digits) of a cancel line; -1 otherwise. */
int at_cancel_parse(const char *text, size_t length, char id[16]);
/* 1 when `id` is the record's run or its last refused request. */
int at_run_consumed(const struct at_run *, const char *id);
/* Desktop start-up: a RUNNING record written by an earlier desktop instance
 * becomes INTERRUPTED (its driver lost that desktop). 1 when changed. */
int at_run_adopt(struct at_run *, uint64_t now);
/* What the watcher does with the request file's content (NULL: none):
 * IDLE nothing (no, stale, consumed request or SSH not enabled), LAUNCH,
 * REFUSE (a run is still running: record the id as refused) or CANCEL (the
 * request was cancelled before it started: record it as cancelled). */
enum at_watch_action { AT_WATCH_IDLE = 0, AT_WATCH_LAUNCH, AT_WATCH_REFUSE, AT_WATCH_CANCEL };
int at_watch_decide(const struct at_run *, int running, const char *trial, size_t trial_length, const char *request,
                    size_t request_length, const char *cancel_id, uint64_t now, struct at_request *out);
/* A request accepted while fresh may wait for a user session longer than
 * the freshness window. A replacement discards that pending acceptance. */
int at_watch_decide_pending(struct at_request *pending, const struct at_run *, int running,
    const char *trial, size_t trial_length, const char *request, size_t request_length,
    const char *cancel_id, uint64_t now, struct at_request *out);

/* Kernel-log slice evaluation. Feed BOOT.LOG lines in order; the evaluator
 * follows "[areatest] begin <id> run=<run>", "[areatest] pid <id> <pid>" and
 * "[areatest] end <id> run=<run>" marks of the given run (the kernel prefixes
 * them with "[user <pid>] "). Within a check's slice each expect predicate
 * that matches is recorded and any reject predicate that matches fails the
 * check. A predicate is a substring with "%PID%" replaced by the check's pid,
 * '*' matching any run of bytes and (filesperf4) "{<=N}", "{>=N}", "{<N}" or
 * "{>N}" matching a run of decimal digits whose value satisfies the bound
 * (the timing predicates of a Files folder change, FM-39). */
/* fx-deskopen: how each window a check opened reached the screen, from the
 * desktop's records inside the check's slice (docs/design/window-animations.md
 * section 9): "[desktop] first-show pid=<pid> window=<id> zoom=<0|1>
 * zoom_to_show_ms=<ms> partial_frames=<n> placeholder=<0|1>
 * click_to_show_ms=<ms>" (one per window, resolved by the check's pid when
 * the slice is applied: the line precedes the driver's pid mark) and
 * "[desktop] animate kind=<open|sheet|restore|...> ... fps=<n>
 * frame_max_us=<us> ... over_window=<0|1>" (every window animation in the
 * slice; over_window: an opening zoom played while its window was already
 * on the screen). */
#define AT_SHOWS 4u
#define AT_OPEN_FPS_MIN 50u          /* directive fx-deskopen: >= 50 fps on the T23 */
#define AT_OPEN_FRAME_MAX_US 20000u  /* and every animation frame under 20 ms */
#define AT_SHOW_TARGET_MS 250u       /* a typical program's complete window within ~250 ms (figure only) */
struct at_show { uint32_t pid, show_ms, partial, zoom, zoom_to_show_ms, placeholder; };
/* fx-gamecheck (docs/design/area-selftest.md section 9): the owner's games,
 * launched as their Start menu shortcut launches them and driven by a recipe,
 * the first word of the check's arg=:
 * - q3menu: Quake III Arena (demo 1.11) to its main menu, its console log on;
 * - q3demo: Quake III's timedemo of the demo's own demo001/demo002 in a loop
 *   for at least AT_GAME_RUN_MS, then quit (End Task: WM_CLOSE runs "quit");
 * - hl: Half-Life through its intro videos with key presses (fx-ghl) to the
 *   launcher menu, then quit;
 * - worms: Worms Armageddon, its intro (DirectDraw) and main menu, then quit.
 * The program= is the installed executable (absolute path); a check whose
 * executable is absent is SKIP not_installed. */
/* fx-t23verify (docs/design/area-selftest.md section 11):
 * - q3keys: Alt+Tab once on the desktop (the trigger of fx-q3keys), then a
 *   Quake III match (+map) whose keys Space, S, M, Tab and W are pressed and
 *   released through the desktop's input entry; Quake III's own button
 *   state is probed after each key (cl_input.c IN_KeyDown "Three keys down
 *   for a button!", see AT_Q3_PROBE_TEXT);
 * - hlnew: Half-Life's launcher, New Game, Easy, the first map rendered by
 *   the GL path for AT_GAME_PLAY_S seconds, then quit;
 * - wormsmatch: Worms Armageddon from its front end to a match on the
 *   authored DirectDraw (the key route is the check's arg after the recipe
 *   word: keys=<chords>), AT_GAME_PLAY_S seconds, then quit;
 * - scinstall: the StarCraft installer from the CD (D:\SETUP.EXE) up to its
 *   install-directory dialog (fx-scinst "exp1"), then ended. */
enum at_game { AT_GAME_NONE = 0, AT_GAME_Q3MENU, AT_GAME_Q3DEMO, AT_GAME_HL, AT_GAME_WORMS, AT_GAME_Q3KEYS, AT_GAME_HLNEW,
               AT_GAME_WORMSMATCH, AT_GAME_SCINSTALL, AT_GAME_COUNT };
#define AT_GAME_NAMES {"none", "q3menu", "q3demo", "hl", "worms", "q3keys", "hlnew", "wormsmatch", "scinstall"}
unsigned at_game_recipe(const char *arg);          /* AT_GAME_NONE when the first word names no recipe */
const char *at_game_recipe_name(unsigned recipe);
#define AT_GAME_RUN_MS 120000u       /* q3demo: at least two minutes of play */
#define AT_GAME_HEARTBEAT_MS 5000u   /* the driver's "[areatest] heartbeat" while a game runs */
/* fx-t23verify: seconds a played map or match must be rendered after the
 * driver's "play" phase mark (hlnew: "[3d] second" records at 2 fps or more;
 * wormsmatch: presented DirectDraw frames, at least one per second). */
#define AT_GAME_PLAY_S 30u
/* q3keys: the five keys of fx-q3keys (set 1: Space, S, M, Tab, W) and the
 * three probe keys bound with them to one Quake III button (J, K, L). */
#define AT_Q3_KEYS {57u, 31u, 50u, 15u, 17u}
#define AT_Q3_KEY_NAMES {"space", "s", "m", "tab", "w"}
#define AT_Q3_PROBE_TEXT "Three keys down for a button!"
/* The Quake III command line of q3keys: the console log, the probe's
 * bindings from an exec file the driver writes (AT_Q3_KEYS_CFG in the game
 * folder, removed afterwards) and a match on a map of the demo. */
#define AT_Q3_KEYS_CFG "areatest-keys.cfg"
#define AT_Q3_KEYS_MAP "q3dm1"
/* The q3keys exec file: every tested and probe key bound to +moveup
 * (cl_keys.c Key_SetBinding; one button, so a key whose release was lost
 * keeps a slot of it). Returns the length. */
size_t at_q3_keys_cfg(char *out, size_t cap);
/* qconsole.log lines that hold AT_Q3_PROBE_TEXT. */
unsigned at_q3_probe_count(const char *text, size_t length);
/* fx-q3tab: the window of a running game that gets the driver's keys, its
 * Alt+F4 and Switch To. One row per window of the desktop's list: its id,
 * whether it belongs to the launch's processes, holds the focus, and is
 * hidden by its program (DESK_WINDOW_HIDDEN). The desktop never activates a
 * hidden window (Switch To answers -EACCES), so a game whose first window is
 * hidden is driven through a shown one: trial upd12r, games.q3.keys, kept
 * Quake III's hidden console ("Q3 WinConsole", created before the game
 * window) as the game's window, and its Switch To showed the console over
 * the full-screen game and took the keys and Alt+F4 from it. The shown
 * window of the launch that holds the focus comes first (keys go to the
 * focus; Quake III's carrier, a shown 32x32 NOTASK popup off the screen,
 * holds it for a second while the mode is set and must not be kept after
 * the game window takes it), then the current window while it is listed and
 * shown, then the launch's first shown window, then the current one even
 * hidden, then any window of the launch. Returns the row index, or -1. */
struct at_game_row { uint32_t id; unsigned member : 1, focused : 1, hidden : 1; };
int at_game_window_pick(const struct at_game_row *rows, unsigned n, uint32_t current);
/* The Worms route of a wormsmatch arg ("wormsmatch keys=<chords>", chords as
 * send_chords takes them, '_' for a space between chords). 0 and the decimal
 * chords, -1 without a valid keys= word. */
int at_game_route(const char *arg, char *chords, size_t cap);
/* Quake III frame-rate floor (frames per second). The best earlier T23 session
 * in the netlog archive (legacy/local/physical/unknown/net/boot-000030-da2b6d17,
 * 129 s in a match) ran at median 19.7 fps, 10th percentile 12.0 fps: a run
 * whose timedemo average or in-game median falls below that session's 10th
 * percentile is a regression. */
#define AT_GAME_FPS_FLOOR 12u
/* C:\Dir\x.exe, c:/dir/x.exe, D:\x (/mnt/d/x) and /Dir/x.exe name
 * the same file when equal ignoring case (FAT), as desk_w32_native_path maps a
 * shortcut's target. at_game_posix_path returns 0 or -1 (not a path). */
int at_game_posix_path(const char *path, char *out, size_t cap);
int at_game_path_equal(const char *a, const char *b);
/* fx-endtask: the same executable file name in two paths (last component,
 * case ignored): a Start menu shortcut found by name when the manifest's
 * install path is absent (Worms in "C:\Team17\Worms Armageddon", the list
 * said Worms_Armageddon). 0 for a path without a file name. */
int at_game_same_executable(const char *a, const char *b);
/* fx-q3stab (trial d44cde08: four Quake III instances, two leaked by the
 * old quit): a process list entry (ciuki_proc_record.name, the image's file
 * name as proc_set_name keeps it, at most 31 characters) is an instance of the
 * game's executable `program` (DOS or POSIX path): the file names are equal,
 * case ignored, or the entry is the executable's name cut at 31 characters. */
int at_game_process_is(const char *program, const char *process_name);
/* fx-q3stab round 2: what the driver does with the shell's End Task dialog,
 * from the DESK_AT_END_TASK_DIALOG payload (`words`, AT_DIALOG_WORDS u32:
 * kind, session, pid, target, dialog window, flags, key, button x, y, w, h)
 * and the processes the check started (`pids`, zeros ignored).
 * AT_DIALOG_IGNORE: a short payload, an unknown kind, the end of the
 * session's question, a dialog without a window (the session-end card) or one
 * for another process: never answered. AT_DIALOG_FOCUS: ours but without the
 * focus (Switch To first, keys go to the focused window). AT_DIALOG_PRESS:
 * ours and focused: press the key words[6]. AT_DIALOG_NO_KEY: ours, no key. */
#define AT_DIALOG_WORDS 11u
#define AT_DIALOG_FOCUSED 8u          /* DESK_AT_WINDOW_FOCUSED (checked in areatest_desk.c) */
enum { AT_DIALOG_IGNORE, AT_DIALOG_FOCUS, AT_DIALOG_PRESS, AT_DIALOG_NO_KEY };
int at_dialog_action(const uint32_t *words, unsigned count, const uint32_t *pids, unsigned npids);
/* fx-endtask: a figure computed as the difference of two reads of a counter
 * that must not go backwards. Returns after - before, or 0 with *went_back
 * set when after < before (an unsigned difference would read 2^64-n: trial
 * d44cde08 "desk_frames=18446744073709551598"). */
uint64_t at_counter_delta(uint64_t before, uint64_t after, int *went_back);
/* Quake III's console log (qconsole.log with +set logfile 2): the timedemo
 * result lines ("%i frames, %3.1f seconds: %3.1f fps", cl_main.c
 * CL_DemoCompleted), the UI and cgame VMs loaded, and the first ERROR line. */
struct at_timedemo {
    unsigned lines, runs, frames, tenths;   /* last run's frames and seconds (tenths) */
    unsigned fps10_min, fps10_last, fps10_sum;   /* frames per second times ten */
    int ui_loaded, cgame_loaded;
    char error[64];
};
int at_timedemo_line(const char *line, size_t n, unsigned *frames, unsigned *tenths, unsigned *fps10);
void at_timedemo_scan(struct at_timedemo *, const char *text, size_t length);
/* Per game check, from its BOOT.LOG slice: the Savage DRM's per-second
 * "[3d] second pid=<pid> ... frames=<n>" records of the game (histogram of
 * whole frames per second, 0..63, seconds under 2 fps not counted: loading),
 * the 2D lease's "[display] present at=... frames=<n>" count (DirectDraw),
 * the first MessageBox text of the game and its shims. The whole log also
 * gives the last "[3d] probe ... result=" (blocked: no hardware 3D). */
#define AT_GAME_SLOTS 12u   /* fx-t23verify: 8 game checks in the manifest, every one gets a slot */
#define AT_GAME_HIST 64u
struct at_game_slice {
    int16_t check;
    uint16_t gl_seconds, hist[AT_GAME_HIST];
    uint32_t presents, start_pid;   /* start_pid: the "[win32] start" record's (it precedes the pid mark) */
    char dialog[40], shims[24];
    /* fx-t23verify: after the driver's "[areatest] phase <check> play" mark */
    uint8_t play_marked;
    uint16_t play_seconds;          /* "[3d] second" records of the game at 2 fps or more */
    uint32_t play_presents_from;    /* the 2D lease's frame count at the mark */
    /* "[input] lease keys holder=<pid> presses= releases= held=" (kernel) and
     * "[desktop] lease keys pid=<pid> ... released= owed=" (desktop) */
    uint8_t lk_seen, dk_seen;
    uint32_t lk_presses, lk_releases, lk_held, dk_released, dk_owed;
    uint16_t revokes, file_fails;   /* "[win32] display lease=revoke pid=<pid>", "[win32] file-fail" (any process) */
    uint8_t disc_not_ready;        /* GetVolumeInformation error 21 on this check's prepared disc */
    int32_t revoke_result;          /* the last revoke's result= */
    char cd_track[8], cd_path[8];   /* the first "[winmm] cdaudio ... track=" of the slice */
    char box[40];                   /* scinstall: the first MessageBox text of any process of the slice */
};
struct at_slice {
    char run[16];
    int current;                 /* check index inside begin..end, or -1 */
    unsigned seen_begin, seen_end;
    uint32_t pid[AT_CHECKS_MAX];
    uint8_t marked[AT_CHECKS_MAX];               /* bit0 begin, bit1 end */
    uint8_t expect_hit[AT_CHECKS_MAX];           /* bit i: expect[i] matched */
    uint8_t reject_hit[AT_CHECKS_MAX];
    struct at_show show[AT_CHECKS_MAX][AT_SHOWS];   /* fx-deskopen */
    uint8_t shows[AT_CHECKS_MAX];
    uint16_t anims[AT_CHECKS_MAX], anim_fps_min[AT_CHECKS_MAX], anims_unheld[AT_CHECKS_MAX];
    uint32_t anim_frame_max_us[AT_CHECKS_MAX];
    /* fx-animfluid: animations whose record names its planned duration
     * (duration_ms=) and that drew fewer frames than it allows; the fewest
     * frames of such a record and the lowest scale cap (permille, 1000 = none). */
    uint16_t anims_timed[AT_CHECKS_MAX], anims_short[AT_CHECKS_MAX], anim_frames_min[AT_CHECKS_MAX], anim_cap_min[AT_CHECKS_MAX];
    /* fx-animfluid round 4: records of a close or minimise whose box went to off-screen
     * memory (ring_rows > 0) but drew no image (image=0: the window was not carried), and
     * the largest part of a box one frame showed by engine copies (ring_px_max). */
    uint16_t anims_ring_noimage[AT_CHECKS_MAX];
    uint32_t anim_ring_px_max[AT_CHECKS_MAX];
    /* fx-anim3d: records of a close or minimise that drew no image although the
     * 3D path should have carried it (gpu= slow, memory, late, fault, disabled,
     * unavailable or uncalibrated: the maximised window was not carried on an
     * adapter whose 3D the desktop uses), the records the 3D engine carried (gpu=on) and their
     * longest 3D frame (gpu_us_max). */
    uint16_t anims_gpu_noimage[AT_CHECKS_MAX], anims_gpu[AT_CHECKS_MAX];
    uint32_t anim_gpu_us_max[AT_CHECKS_MAX];
    /* fx-anim3d round 2: the longest click-to-first-move (start_us) of the
     * records whose window image moved (image=1). */
    uint32_t anim_start_us_max[AT_CHECKS_MAX];
    struct at_game_slice game[AT_GAME_SLOTS];   /* fx-gamecheck */
    unsigned games;
    int probe_blocked;
    char probe_reason[24];
    /* fx-animfluid: every "[logon] transition" record of the boot (outside
     * the slices: the logon's screens precede the run). */
    uint16_t logon_transitions, logon_short, logon_frames_min;
    uint32_t logon_frame_max_us, logon_first_us_max, logon_response_us_max;
    /* fx-animfluid: every "[desktop] reveal" record (the hand-off from the
     * logon's screen to the desktop): the fewest frames, the longest reveal
     * and the worst frame time or interval. */
    uint16_t reveals, reveal_frames_min;
    uint32_t reveal_ms_max, reveal_worst_us;
    uint32_t reveal_precomposed_min;   /* fx-animfluid round 5: the least precomposed_px= of the reveals (0: one came cold) */
    /* fx-animfluid: the session records of the boot (kind session), outside
     * the slices. */
    struct at_session_slice {
        uint16_t stalls_idle, stalls_startup, stalls_other;   /* "[desktop] stall" records by kind */
        uint32_t stall_max_ms;
        uint16_t starts, first_frames, menus, files, controls, wallpapers, dailies, dailies_blocking;
        uint32_t start_ms, first_frame_ms, menu_ms_max, files_ms_max, control_ms_max, wallpaper_ms_max, daily_ms_max;
        char wallpaper[12];          /* the last wallpaper record's source */
        /* fx-animfluid round 4 (lead decision 5): Files and Control Panel starts whose image the
         * kernel read from the disk ("[launch-stage] name= pid= ... disk_bytes=" above 0, joined to
         * the desktop's "first-frame name= pid=" by pid) are figures apart; files_slow and
         * control_slow judge the warm starts only. */
        uint32_t cold_pid[8]; uint8_t cold_next;
        uint16_t files_cold, controls_cold;
        uint32_t files_cold_ms_max, control_cold_ms_max;
    } session;
};
_Static_assert(AT_PREDICATES <= 8u, "expect_hit/reject_hit hold one bit per predicate");
/* fx-animfluid (docs/design/window-animations.md section 11): the logon's
 * screen-change dissolves on the trial machine. A complete dissolve has
 * 12-14 frames; a frame interval of 20 ms or more is a visible stall. */
#define AT_LOGON_FRAMES_MIN 12u
#define AT_LOGON_FRAME_MAX_US 20000u
/* A screen change's first frame (the response to the key or click) within
 * three 60 Hz refreshes. */
#define AT_LOGON_RESPONSE_US 50000u
/* The desktop's reveal after LOGON's screen: about 13 frames over 216 ms;
 * fewer than 10, or a frame or interval of 20 ms or more, is visible. */
#define AT_REVEAL_FRAMES_MIN 10u
#define AT_REVEAL_FRAME_MAX_US 20000u
/* fx-animfluid: a window animation whose record carries duration_ms= draws
 * one frame a 60 Hz refresh: at least duration_ms*60/1000 - 1 frames (11 of
 * 200 ms, 6 of 120 ms). */
#define AT_ANIM_FRAMES_MIN(duration_ms) ((duration_ms) * 60u / 1000u > 1u ? (duration_ms) * 60u / 1000u - 1u : 0u)
/* fx-animfluid, screens load at once. The Start menu is drawn from the
 * snapshot in memory: its first frame within 0.1 s of the click or key.
 * Source, fetched 2026-11-21: J. Nielsen, "Response Times: The 3 Important
 * Limits" (1 January 1993, from Usability Engineering chapter 5, an update
 * added 2014; the advice cited there from [Miller 1968; Card et al. 1991]),
 * https://www.nngroup.com/articles/response-times-3-important-limits/ :
 * "0.1 second is about the limit for having the user feel that the system
 * is reacting instantaneously" and "1.0 second is about the limit for the
 * user's flow of thought to stay uninterrupted, even though the user will
 * notice the delay". A program's window (Files, Control Panel) is complete
 * on the screen within 0.5 s of the click: half of the second limit (lead
 * decision 2026-11-21, fx-animfluid round 3; it was 1 s, which the trial
 * machine's boot 47 met with Files at 937 ms, a delay the owner reported). */
#define AT_SESSION_MENU_MS 100u
#define AT_SESSION_WINDOW_MS 500u
void at_slice_begin(struct at_slice *, const char *run);
void at_slice_line(struct at_slice *, const struct at_manifest *, const char *line, size_t length);
/* Applies the slice to the checks: a PASS check with an unmatched expect or a
 * matched reject becomes FAIL (reason log_expect_missing / log_reject_seen,
 * figures log_expect=<mask> log_reject=<mask>); a check whose marks were not
 * found gets log_marks=0 (and fails only if it has predicates). Returns the
 * number of checks changed.
 * fx-deskopen: every check that opens a window (PROGRAM, INPUT, FILES, WIN32,
 * DOS, INSTALLER) gets the figures show_ms (click to the complete window on
 * the screen), partial (frames that showed it before that), zoom and
 * zoom_to_show_ms (its zoom ended before it appeared, and how long before),
 * and for its window animations anim=<count> anim_fps=<lowest>
 * anim_frame_max_us=<highest>. It fails with partial_frame (a frame showed
 * the window before its first complete frame; its placeholder after 3 s is
 * not one), zoom_over_window (an open, restore or maximise zoom played while
 * the window was already on the screen: over_window=1), anim_fps_low (< 50 fps),
 * anim_frame_slow (a frame of 20 ms or more) or (fx-animfluid, records with
 * duration_ms=) anim_frames_low (fewer than AT_ANIM_FRAMES_MIN frames), with
 * the figures anim_frames=<fewest> and anim_cap=<lowest scale cap, 1000 none>.
 * fx-anim3d: a large close or minimise that drew no image although the 3D path
 * should have carried it (gpu= slow, memory, late, fault, disabled, unavailable,
 * uncalibrated)
 * fails anim_3d_no_image; the figures anim_gpu=<records the 3D engine carried>
 * and anim_gpu_us=<their longest 3D frame>; round 2: anim_start_us=<the longest
 * time from the click to the first frame that moved a window image> (gpu=start,
 * a window round 4 moved sooner than the 3D path would have, is no failure:
 * its record has round 4's image). Such records are judged as every
 * window animation (fps, frame time, frames): the thresholds apply to maximised
 * windows too.
 * fx-gamecheck: every game check gets gl_s (seconds with a "[3d] second"
 * record), gl_fps and gl_p10 (median and 10th percentile of the seconds at
 * 2 fps or more), presents, shims and dialog; a Quake III recipe fails with
 * probe_blocked, no_3d_frames or fps_low (median under AT_GAME_FPS_FLOOR),
 * Worms with no_presents (fewer than two presented frames: a black lease)
 * and any game with error_dialog when it showed a MessageBox, except
 * Worms' "Please insert the Worms Armageddon CD" box: the CD is a missing
 * fixture, the check is SKIP cd_absent (fx-testsgreen). */
int at_slice_apply(const struct at_slice *, struct at_manifest *);
/* fx-animfluid: a logon check (kind logon) gets the figures transitions,
 * frames_min, frame_max_us, response_ms (the slowest first frame of a screen
 * change after its key or click) and show_ms (the slowest first frame of a
 * screen shown when the console came back: boot, lock, log off) from every
 * "[logon] transition kind=<show|screen> ... frames=<n> ... frame_max_us=<us>
 * ... first_us=<us> interrupted=<0|1>" record of BOOT.LOG. It fails with
 * no_transitions (none recorded: the logon screen never animated),
 * logon_frames_low (a complete dissolve under AT_LOGON_FRAMES_MIN frames),
 * logon_frame_slow (a frame interval of AT_LOGON_FRAME_MAX_US or more) or
 * logon_response_slow (a screen change's first frame AT_LOGON_RESPONSE_US or
 * later); an interrupted dissolve counts only for the frame interval and the
 * response. show_ms is a figure only: the boot's first screen shares the CPU
 * with the services starting.
 * Each "[desktop] reveal frames=<n> ms=<ms> frame_max_us=<us>
 * interval_max_us=<us> refused=<n> screen=WxH" record (one per hand-off from
 * LOGON's screen to the desktop) adds the figures reveal_frames (the fewest)
 * and reveal_ms (the longest) and the failures reveal_frames_low (fewer than
 * AT_REVEAL_FRAMES_MIN frames) and reveal_frame_slow (frame_max_us or
 * interval_max_us of AT_REVEAL_FRAME_MAX_US or more). No record, no verdict:
 * animations may be off. */
/* fx-animfluid: a session check (kind session) reads, from the whole
 * BOOT.LOG: "[desktop] stall stage=<stage> ... input_pending=<n> ..."
 * (stalls=<idle records with no input pending and the display not refused>,
 * stalls_startup, stalls_other, stall_max_ms), "[desktop] startup ...
 * total_ms=" (start_ms), "[desktop] session first-frame ms=" (first_frame_ms),
 * "[desktop] wallpaper source=<preload|cache|decode|miss> ms=" (wallpaper,
 * wallpaper_ms), "[desktop] registry-daily ms= ... thread=<worker|none>"
 * (daily_ms), "[desktop] start-menu first-frame ms=" (menu_ms, the slowest)
 * and "[desktop] first-frame name=<files|control> ... total_ms=" (files_ms,
 * control_ms, the slowest). It fails with no_session_records (no startup
 * record: an image older than these records), idle_stall (the desktop owed a
 * frame for 500 ms while idle with no input: must never happen),
 * startup_blocked (its start blocked for 500 ms with the first frame owed),
 * daily_on_desktop (the Registry Checker request not on its worker),
 * start_menu_slow (a first frame AT_SESSION_MENU_MS or later), files_slow or
 * control_slow (a window AT_SESSION_WINDOW_MS or later). Records of screens
 * that were not opened leave no figure and no verdict. */
/* fx-t23verify: a game check also gets, from its slice: revokes and
 * revoke (the last "[win32] display lease=revoke pid=<pid> ... result=");
 * keys_p/keys_r/keys_held (the kernel's lease key record of the game) and
 * keys_owed/keys_released (the desktop's); cd_track/cd_path (the first CD
 * audio play); file_fails (failing Win32 file calls of any process). Verdicts:
 * q3keys fails keys_unbalanced (kernel presses != releases or a key held at
 * the lease's end) or keys_released (the desktop had to release a key the
 * game held at the end); hlnew fails play_frames_low (fewer than
 * AT_GAME_PLAY_S seconds at 2 fps or more after the "play" mark), wormsmatch
 * play_presents_low (fewer than AT_GAME_PLAY_S presented frames after it),
 * scinstall exp1_error (a MessageBox text beginning "exp1:", fx-scinst). */
/* Pattern match used by the slice ('*' wildcard, %PID% substitution). */
int at_match(const char *pattern, const char *line, size_t length, uint32_t pid);

/* KERNEL checks: applies SELFTEST.LOG result lines ("PASS id ...",
 * "FAIL id ...", "SKIP id ...") to the checks naming that id. Returns the
 * number of checks resolved. */
int at_kernel_apply(struct at_manifest *, const char *text, size_t length);

/* Start menu census (check shell.menu, fx-areafix1). The driver feeds every
 * MENU row ("label\ticon\taction\targ\tflags\thash16\thash32", protocol.h
 * DESK_AT_MENU) of every menu reachable from Start; the host test
 * (tests/host/desktop/iconaudit_menu_test.c) feeds the same rows from the
 * production census of a seeded Start menu, so both apply one rule:
 * - a SUBMENU row names a further menu (folders share the folder picture, as
 *   in Windows 98); separators and disabled rows are not entries;
 * - the Documents menu, and a row of class "document" (a document or an
 *   Internet shortcut in a Start menu folder such as Favorites), show each
 *   file's type icon (repeats by design, as in Windows 98);
 * - the same entry or program reached twice (same label, or same action and
 *   argument) counts once;
 * - a class icon (AT_MENU_CLASS_ICONS: the bundled DOS games' MS-DOS game
 *   icon, the approved Ciuki portrait of the identity entries) may repeat;
 * - a row of class "generic" (an 8th field: the picture is the default
 *   program icon, which Windows 98 shows for every executable without an
 *   icon of its own) is counted apart (figure generic_icons), not compared;
 * - fx-areafix item 6: two shortcuts whose pictures come from one icon
 *   location (a 9th field: the hash of "<file>,<index>", the shortcut's
 *   IconLocation or else its target's own icon) show one picture on Windows
 *   98 too (Microsoft, Shell Links, "Shortcut icons": the shortcut's icon is
 *   its object's): SHARED, counted apart (figure shared_icons), not compared;
 * - otherwise two entries whose 16 or 32 px pictures are equal (FNV-1a of the
 *   pixels; a size without a picture is never "equal") are a duplicate, and
 *   a launchable entry without any picture is missing. */
#define AT_MENU_ENTRIES_MAX 400u
#define AT_MENU_KIND_DOCUMENTS 4         /* shell.h SH_MENU_DOCUMENTS */
#define AT_MENU_ACT_SUBMENU 1u           /* shell.h SH_ACT_SUBMENU */
#define AT_MENU_ITEM_SEPARATOR 1u        /* shell.h SH_ITEM_SEPARATOR */
#define AT_MENU_ITEM_DISABLED 2u         /* shell.h SH_ITEM_DISABLED */
#define AT_MENU_CLASS_ICONS {"tango-dos-game", "ciuki"}
struct at_menu_entry { char label[44]; char icon[48]; uint32_t hash16, hash32, source; unsigned action; int arg; };
struct at_menu_census {
    unsigned entries, duplicates, missing, generic, count;
    unsigned shared;                 /* fx-areafix item 6: rows sharing a shortcut's icon location (figure shared_icons) */
    char same[AT_FIGURES_MAX];       /* "a=b,..." pairs (figure same_icon) */
    char noicon[96];                 /* labels without a picture (figure no_icon) */
    struct at_menu_entry items[AT_MENU_ENTRIES_MAX];   /* the distinct entries */
};
enum { AT_MENU_ROW_IGNORED = 0, AT_MENU_ROW_SUBMENU, AT_MENU_ROW_DISTINCT, AT_MENU_ROW_REPEAT, AT_MENU_ROW_DUPLICATE,
       AT_MENU_ROW_MISSING, AT_MENU_ROW_GENERIC, AT_MENU_ROW_BAD, AT_MENU_ROW_SHARED };
#define AT_MENU_ROW_NAMES {"ignored", "submenu", "distinct", "repeat", "duplicate", "missing", "generic", "bad", "shared"}
void at_menu_census_init(struct at_menu_census *);
/* Applies one MENU row of menu `kind` (the row is split in place). Returns
 * an AT_MENU_ROW_* verdict; *submenu gets the SUBMENU's kind, *other the
 * index in items[] of the entry a DUPLICATE or REPEAT matched (else -1). */
int at_menu_census_row(struct at_menu_census *, int kind, char *row, int *submenu, int *other);

/* fx-areafix1: the frame-test answer for the driver. The desktop's script
 * line ("desktop_frames full=... move_bytes=... window=WxH step=S
 * complete=C", selftest_frames.c) is up to ~185 bytes and an AREATEST_RESULT
 * payload holds DESK_AT_PAYLOAD_MAX (160): the trial run lost "complete=1"
 * off its end and reported script_incomplete for a finished script. The
 * compact form drops the leading "[selftest] desktop_frames" words and the
 * window and step figures (the driver does not use them), and puts
 * "complete=" first so it survives any cut. Returns the length written. */
size_t at_frames_compact(const char *line, size_t length, char *out, size_t cap);

/* fx-rtfm (docs/design/area-selftest.md section 10): a ui check is a short
 * script of what a user does, run in AT_SCRATCH_DIR, which the driver creates
 * empty before the first step and removes after the last (a leftover of an
 * interrupted run is removed first: the folder belongs to the self-test).
 * steps= is a list of `verb[:operand]` separated by ';':
 *   setup     mkdir:<rel>  mkfile:<rel>[=<bytes>]  mktext:<rel>=<text> (round 3: \n in the
 *             text is a line break, CR LF; \\ a backslash; any other '\' is itself)
 *             binpolicy (SKIP when this user's Recycle Bin deletes at once
 *             or does not confirm: the Delete and Undo steps would mean
 *             something else)
 *   session   open:<program>[ <argument>] (a catalogue name, %S = the scratch
 *             folder), settle, close (End Task, the process must end),
 *             run:<program>[ <argument>] (round 3: a program without a window,
 *             launched as open: launches it, that must end within the step
 *             time; its work is proved by the result steps after it)
 *   input     keys:<chord> ... (ctrl+c, shift+del, alt+up, f2, enter, esc,
 *             tab, ...; fx-t23verify: kp0..kp9 the keypad digits, numlock), type:<text> (letters, digits, '.', ' '; preceded by
 *             1.1 s, so a list's type-ahead run starts afresh),
 *             alt:<domain>|<context>|<label> (Alt + the access key of the
 *             label translated as the program translates it: a menu bar or
 *             a dialog control), letter:<domain>|<context>|<label> (the
 *             access key alone: an item of the open menu)
 *   windows   dialog[:~<text>|:@<domain>|<context>|<msgid>] (a new window of
 *             the session's process: without a title it must hold the focus;
 *             ~ the title contains the text; @ the title starts with the
 *             translated msgid), gone (that dialog closed),
 *             title:<folder>|title:@<domain>|<context>|<msgid> (the session
 *             window's title names the folder, then it settles), shot
 *   results   exists:<rel> absent:<rel> size:<rel>=<n> text:<rel>=<text>
 *             readonly:<rel> writable:<rel> count:<rel>=<n> dirs:<rel>=<n>
 *             link:<rel> (a CiukiOS shortcut in that folder) alias:<rel>
 *             (an 8.3 alias other than the name), wait:<ms>,
 *             contains:<rel>=<text> (round 3: the file's first 64 KiB hold the
 *             text), same:<rel>=<rel> (round 3: two files byte for byte),
 *             media:floppy|ntfs (first step only: optional mounted media scratch).
 * mktext decodes \\n as CR LF, \\\\ as backslash and \\q as a quote.
 * <rel> is relative to the scratch folder ("." is the folder itself): no
 * leading '/', no "..", letters, digits, ' ', '.', '_', '-' and '/'. Every
 * result step polls until it holds or AT_UI_STEP_MS passed. */
#define AT_SCRATCH_DIR AT_REPORT_DIR "/AreaTest"
#define AT_UI_STEPS 48u
#define AT_UI_OPERAND 112u
#define AT_UI_STEP_MS 10000u
#define AT_UI_TYPE_GAP_MS 1100u      /* the list type-ahead run ends after 1 s (libdeskui list.c list_find) */
#define AT_UI_MKFILE_MAX (64u * 1024u * 1024u)
enum at_ui_verb {
    AT_UI_NONE = 0, AT_UI_MKDIR, AT_UI_MKFILE, AT_UI_MKTEXT, AT_UI_BINPOLICY, AT_UI_OPEN, AT_UI_SETTLE, AT_UI_CLOSE,
    AT_UI_KEYS, AT_UI_TYPE, AT_UI_ALT, AT_UI_LETTER, AT_UI_DIALOG, AT_UI_GONE, AT_UI_TITLE, AT_UI_SHOT,
    AT_UI_EXISTS, AT_UI_ABSENT, AT_UI_SIZE, AT_UI_TEXT, AT_UI_READONLY, AT_UI_WRITABLE, AT_UI_COUNT, AT_UI_DIRS,
    AT_UI_LINK, AT_UI_ALIAS, AT_UI_WAIT, AT_UI_RUN, AT_UI_CONTAINS, AT_UI_SAME, AT_UI_MEDIA,
    AT_UI_REMEMBER, AT_UI_STATE, AT_UI_ENDED, AT_UI_CLIPEMPTY, AT_UI_CLIPTEXT, AT_UI_POINTER, AT_UI_SHELLKEYS, AT_UI_OBSERVE, AT_UI_SETTINGS, AT_UI_CLIPFORMATS, AT_UI_CLIPIMAGE, AT_UI_ANCHOR, AT_UI_DROPTO, AT_UI_SCOPE, AT_UI_PEER, AT_UI_SHELLLETTER, AT_UI_UISTATE, AT_UI_HOLD, AT_UI_FIXTURE, AT_UI_PATH, AT_UI_PRINTQUEUE,
    AT_UI_WATCH, AT_UI_ADOPT, AT_UI_USE, AT_UI_SELECTED, AT_UI_MARQUEE, AT_UI_MODIFIERS, AT_UI_ALLENDED,
    AT_UI_DRAGTO, AT_UI_DRAGEND, AT_UI_FILESVIEW, AT_UI_VERBS
};
struct at_ui_step {
    unsigned verb;
    char operand[AT_UI_OPERAND];   /* path (before '='), program and argument, chords, text, title */
    char value[AT_UI_OPERAND];     /* after '=': text, or the number as written */
    unsigned long long number;     /* bytes, count or milliseconds */
};
const char *at_ui_verb_name(unsigned verb);
/* Parses and validates steps=. Returns the step count, or -1 with a
 * "step N: ..." message (unknown verb, bad operand, a window step outside an
 * open session, gone without a dialog, open while one is open, no open). */
int at_ui_parse(const char *steps, struct at_ui_step *out, unsigned cap, char *error, size_t error_size);
/* fx-cxrtw32dos: read-only observations, never refocus the window to make an
 * assertion pass. Flags mirror the internal DESK_AT_WINDOW reply. */
#define AT_UI_MINIMIZED 2u
#define AT_UI_FOCUSED 8u
#define AT_UI_MAXIMIZED 16u
#define AT_UI_TOPMOST 32u
#define AT_UI_BLOCKED 64u
int at_ui_state_valid(const char *);
int at_ui_state_matches(const char *, unsigned flags, const int32_t *rect, const int32_t *saved);
/* Symbolic chords ("ctrl+c shift+del alt+up f2") to the decimal chords the
 * desktop's input entry takes (PC/AT set 1, 0x100 for E0 keys: "29+46
 * 42+339 56+328 60"). Returns the length, -1 for an unknown key. */
int at_key_chords(const char *symbolic, char *decimal, size_t cap);
/* Text to one chord per character (letters, digits, '.', ' '); -1 otherwise. */
int at_type_chords(const char *text, char *decimal, size_t cap);
/* The set-1 code of a character, -1 when it has none here (US/IT/DE letter
 * and digit rows agree; punctuation other than '.' and ' ' does not). */
int at_char_code(int ch);
/* fx-t23verify: the TEXT character the kernel's keyboard path sends after a
 * key's press (src/kernel/drivers/i8042.c key_emit: input_unshifted, the US
 * unshifted table of set-1 codes 0x00..0x58; Backspace '\b', Tab '\t', Enter
 * '\r'), 0 for none (Esc, the keypad, E0 keys). The driver sends it after each
 * press, as a keyboard does, so a Win32/Win16 edit gets its characters. */
unsigned at_kernel_text(unsigned code);
/* The access key of a menu or control label ("Paste &Shortcut" -> 's',
 * "&&" is a literal '&'), folded to lower case; 0 when it has none. */
unsigned at_label_mnemonic(const char *label);
/* The label without its '&' markers ("&&" stays one '&'). */
void at_label_plain(const char *label, char *out, size_t cap);
/* The Recycle Bin preferences of recycle.cfg (apps/files/recycle.inc
 * rb_policy_save) for `drive`: *confirm (default 1), *nuke (delete at once,
 * default 0; per drive when independent=1). */
void at_bin_policy(const char *text, size_t length, char drive, int *confirm, int *nuke);
/* A saved text file holds `expected`: an UTF-8 byte order mark and trailing
 * CR/LF are ignored. */
int at_text_equal(const char *data, size_t length, const char *expected);

/* fx-t23verify: desk.newfile (kind desk, recipe newfile). The desktop's own
 * New > Text file makes "<New Text Document>.txt" in the user's Desktop
 * folder and opens the inline name editor on it; the driver types
 * AT_DESK_NEWFILE_TYPING (symbolic keys, two Backspace corrections) and
 * Enter, and the file must then be AT_DESK_NEWFILE_NAME plus the created
 * file's extension. at_desk_typed applies letters, digits and backspace of a
 * symbolic key list to an empty name (what the editor holds after the typing
 * replaced its selection); -1 for any other key. */
#define AT_DESK_RECIPES {"none", "newfile"}
enum { AT_DESK_NONE = 0, AT_DESK_NEWFILE, AT_DESK_COUNT };
unsigned at_desk_recipe(const char *arg);
#define AT_DESK_NEWFILE_TYPING "q n e w f x backspace i l x backspace e c h e c k"
#define AT_DESK_NEWFILE_NAME "qnewfilecheck"
int at_desk_typed(const char *symbolic, char *out, size_t cap);

/* fx-rtfm round 2: the argument the driver puts before a session program's
 * own (open:<program> ...): "--areatest-undo" for files, whose operations then
 * go to a private Undo context (apps/files/operations.h fm_undo_private), so
 * the user's Undo history is never changed by a check. CiukNote's --areatest
 * suppresses scratch-file Recent Documents writes; NULL for any other.
 * Files' non-GUI --extract-zip command keeps its exact normal argv. */
const char *at_ui_private_argument(const char *program, const char *argument);

/* FNV-1a 32-bit. */
uint32_t at_fnv1a(const void *data, size_t length, uint32_t seed);
#define AT_FNV_SEED 2166136261u
#endif
