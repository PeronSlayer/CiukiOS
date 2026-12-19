/* /Programs/areatest --request=<id> [--channel-fd=N]: the area self-test
 * driver (docs/directives/fx-area-selftest.md, docs/design/area-selftest.md).
 *
 * The desktop starts it for a fresh trial request (areatest_desk.c); it
 * drives every check of /System/AreaTest/AREATEST.LST the way a user does:
 * it launches programs and Control Panel applets through the desktop's own
 * LAUNCH path, finds their window in the Task Manager window list, waits
 * until the window has drawn and stopped drawing (its data loaded) while it
 * answers the desktop, closes it with End Task (the window's cooperative
 * close) and checks that its process ended. It takes the Start menu census,
 * the frame and scroll timings, the volume/brightness keys and (when the
 * request allows it) Stand by through the desktop's AREATEST queries, and
 * marks every check in the kernel log for the SSH command's log predicates.
 * The report is /Documents/SelfTest/AREATEST.LOG, rewritten after every
 * check with a trailing RUNNING line.
 * fx-areashots: after a window has settled (and for every Start menu level)
 * the driver asks `ciuki-areatest wait|shots` (SSH lineage, the only one
 * allowed the panel capture) for a screenshot through shot.req/shot.ack
 * (shots.h) and lists each picture as a SHOT line of the report.
 * fx-gamecheck: kind game plays the owner's installed games from their Start
 * menu shortcuts (games.inc), with a heartbeat in the kernel log while a game
 * runs.
 * SPDX-License-Identifier: MIT */
#include "model.h"
#include "shots.h"
#include "../accessories/acc.h"
#include "../desktop/profile.h"      /* fx-gamecheck: the Start Menu folders of this session */
#include "../desktop/shell_link.h"   /* fx-gamecheck: the CiukiOS .lnk codec (desk_link_decode/encode) */
#include "../desktop/personal_dir.h" /* fx-rtfm: this user's recycle.cfg (desk_session_path) */
#include <ciuki/abi.h>
#include <ciuki/devices.h>
#include <ciuki/dosvm.h>
#include <ciuki/fileinfo.h>          /* fx-rtfm: attributes and the 8.3 alias of a scratch file */
#include <ciuki/input_abi.h>
#include <ciuki/media.h>
#include <ciuki/power.h>
#include <ciuki/proc.h>
#include <ciuki/raw.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#include "l10n.h"
#include "../../sdk/private/machine_folders.h" /* fx-folderids */

#ifndef CIUKI_DISPLAY_CAPTURE_ASLEEP
#define CIUKI_DISPLAY_CAPTURE_ASLEEP ENXIO   /* fx-areafix: an SDK copy of abi.h older than the constant */
#endif
#define WIN_W 480
#define WIN_H 196
#define ROWS_MAX 128u
#define MS 1000000ull
#define SETTLE_QUIET_MS 700u
#define SETTLE_PING_MS 1000u   /* fx-areafix1: the desktop pings every second; a longer wait means the loop is blocked */
#define FAMILY_MAX 8u
#define FIXTURES "/System/Win32/Fixtures/"

enum { ID_TITLE = 1, ID_STATUS, ID_COUNTS, ID_SCROLL };
struct win { uint32_t id, pid, flags; char title[DESK_TITLE_MAX + 1]; char path[DESK_ARG_MAX + 1]; };
struct app {
    struct du_window window; struct du_ui ui;
    struct at_manifest *m;
    struct at_request request;
    char run[16], build[48];
    uint64_t started_ns, started_unix;
    uint32_t serial, self;
    int closed,cleaning,animation_trace;
    /* fx-areafix item 4: why the run stopped early (the first cause), for
     * the SUMMARY's aborted=1 aborted_by=<check> abort_reason=<why>. */
    const char *stop;
    /* the pending request */
    uint32_t want, want_op; int got; int32_t result; unsigned payload_n; char payload[DESK_AT_PAYLOAD_MAX + 1];
    /* FRAMES answer */
    uint32_t frames_serial; int frames_armed, frames_got; char frames_text[DESK_AT_PAYLOAD_MAX + 1];
    /* window list */
    uint32_t list_serial; int list_done, list_error; unsigned list_count, list_received;
    struct win rows[ROWS_MAX]; uint8_t seen[ROWS_MAX];
    struct win snapshot[ROWS_MAX]; unsigned snapshot_count;
    /* fx-areafix1 (LIFE): the launched process and the processes it started
     * (Control Panel > Modems runs telephon.exe as its child): the task whose
     * window the launch opens, as Task Manager attributes it. */
    uint32_t family[FAMILY_MAX]; unsigned family_count;
};
static struct app app;

/* ---- kernel-log marks ----------------------------------------------------- */
static void mark(const char *verb, const char *id, const char *extra)
{
    char line[160];
    int n = snprintf(line, sizeof(line), AT_MARK_PREFIX "%s %s %s", verb, id, extra);
    if (n > 0 && (size_t)n < sizeof(line)) (void)ciuki_raw_debug_write((uint32_t)(uintptr_t)line, (uint32_t)n, 0, 0, 0, 0);
}

/* ---- window and loop ------------------------------------------------------ */
/* fx-gamecheck: the heartbeat of a running game (games.inc), written from the
 * window loop so every wait of the driver keeps it. */
static struct { int active; char id[AT_ID_MAX]; char phase[16]; uint32_t pid; uint64_t began, next; } beat;
static int process_alive(uint32_t pid);
static void heartbeat(uint64_t now)
{
    beat.next = now + (uint64_t)AT_GAME_HEARTBEAT_MS * 1000000ull;
    char extra[80];
    snprintf(extra, sizeof(extra), "phase=%s,t=%llu,pid=%u,alive=%d", beat.phase,
             (unsigned long long)((now - beat.began) / 1000000000ull), (unsigned)beat.pid, beat.pid ? process_alive(beat.pid) : -1);
    mark("heartbeat", beat.id, extra);
}
static void status(struct app *a, int id, const char *text)
{
    struct du_widget *w = du_get(&a->ui, id);
    if (w && strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(&a->ui, w->box); }
}
static void on_message(struct du_window *w, const struct desk_packet *p, void *ctx)
{
    (void)w; struct app *a = ctx;
    if (p->opcode == DESK_AREATEST_RESULT) {
        if (a->frames_armed && p->request == DESK_AT_FRAMES && p->serial == a->frames_serial) {
            snprintf(a->frames_text, sizeof(a->frames_text), "%s", p->argument); a->frames_got = 1; a->frames_armed = 0; return;
        }
        if (p->serial == a->want && p->request == a->want_op) {
            a->result = p->result; a->payload_n = p->count; memcpy(a->payload, p->argument, p->count); a->payload[p->count] = 0;
            a->got = 1;
        }
    } else if (p->opcode == DESK_TASK_RESULT) {
        if (p->request == DESK_WINDOWS_QUERY && p->serial == a->list_serial) { a->list_done = 1; a->list_error = p->result; }
        else if (p->serial == a->want && p->request == a->want_op) { a->result = p->result; a->got = 1; }
    } else if (p->opcode == DESK_WINDOW_INFO && p->serial == a->list_serial && !a->list_done) {
        if (!p->count) { a->list_count = 0; a->list_done = 1; return; }
        if (p->count > ROWS_MAX || p->index >= p->count) { a->list_error = -E2BIG; a->list_done = 1; return; }
        a->list_count = p->count;
        struct win *r = &a->rows[p->index];
        r->id = p->window_id; r->pid = p->pid; r->flags = p->flags;
        snprintf(r->title, sizeof(r->title), "%s", p->title); snprintf(r->path, sizeof(r->path), "%s", p->argument);
        if (!a->seen[p->index]) { a->seen[p->index] = 1; a->list_received++; }
        if (a->list_received == a->list_count) a->list_done = 1;
    }
}
/* fx-areafix item 4: stops the run, keeping the first reason. */
static void stop_run(struct app *a, const char *why) { if (!a->stop) a->stop = why; a->closed = 1; }
static int close_request(struct du_window *w, void *ctx) { (void)w; struct app *a=ctx;if(!a->cleaning)stop_run(a,"window_closed");return 1; }

typedef int (*done_fn)(struct app *);
static int got_reply(struct app *a) { return a->got; }
static int got_list(struct app *a) { return a->list_done; }
static int got_frames(struct app *a) { return a->frames_got; }
/* fx-sshchk item 6: `ciuki-areatest cancel` of this run (AT_CANCEL_PATH),
 * checked once a second: the run stops as if its window were closed. */
static int cancelled(struct app *a, uint64_t now)
{
    static uint64_t next;
    if (now < next || !a->request.id[0]) return 0;
    next = now + 1000 * MS;
    char text[AT_LINE_MAX], id[16], spelled[160];
    int fd = open(ciuki_settings_path(AT_CANCEL_PATH, spelled, sizeof(spelled)), O_RDONLY | O_CLOEXEC); /* fx-folderids */
    if (fd < 0) return 0;
    ssize_t n = read(fd, text, sizeof(text) - 1);
    close(fd);
    return n > 0 && !at_cancel_parse(text, (size_t)n, id) && !strcmp(id, a->request.id);
}
/* Runs the window glue until done() or the deadline; 0 when the window closed. */
static int pump(struct app *a, uint64_t deadline, done_fn done)
{
    for (;;) {
        if (!a->cleaning && !a->closed && cancelled(a, du_now())) { stop_run(a, "cancelled"); status(a, ID_STATUS, _("Canceled over SSH.")); }
        if (a->closed) return 0;
        if (done && done(a)) return 1;
        uint64_t now = du_now();
        if (beat.active && now >= beat.next) heartbeat(now);
        if (now >= deadline) return 1;
        if (du_window_turn(&a->window, now) <= 0) { stop_run(a, "desktop_gone"); return 0; }
        uint64_t next = now + 20 * MS;
        if (next > deadline) next = deadline;
        if (du_window_wait(&a->window, next)) { stop_run(a, "desktop_gone"); return 0; }
    }
}
static void sleep_ms(struct app *a, unsigned ms) { (void)pump(a, du_now() + (uint64_t)ms * MS, NULL); }
static uint32_t next_serial(struct app *a) { a->serial = a->serial + 1 ? a->serial + 1 : 1; return a->serial; }
static int queue(struct app *a, struct ciuki_message *m)
{
    for (unsigned k = 0; k < 50; k++) {
        if (!du_window_queue(&a->window, m)) return 0;
        sleep_ms(a, 10);
    }
    return -EAGAIN;
}
/* AREATEST request; returns the result (or -ETIMEDOUT), payload in a->payload. */
static int32_t at_call(struct app *a, uint32_t op, uint32_t x, uint32_t y, uint32_t z, unsigned timeout_ms)
{
    struct ciuki_message m;
    desk_message(&m, DESK_AREATEST, 24); m.data[0] = DESK_SHELL_VERSION;
    a->want = next_serial(a); a->want_op = op; a->got = 0; a->payload_n = 0;
    desk_put32(m.data + 4, a->want); desk_put32(m.data + 8, op);
    desk_put32(m.data + 12, x); desk_put32(m.data + 16, y); desk_put32(m.data + 20, z);
    if (queue(a, &m)) return -EAGAIN;
    pump(a, du_now() + (uint64_t)timeout_ms * MS, got_reply);
    return a->got ? a->result : -ETIMEDOUT;
}
static int windows(struct app *a)
{
    struct ciuki_message m;
    desk_message(&m, DESK_WINDOWS_QUERY, 8); m.data[0] = DESK_SHELL_VERSION;
    a->list_serial = next_serial(a); a->list_done = 0; a->list_error = 0; a->list_count = 0; a->list_received = 0;
    memset(a->seen, 0, sizeof(a->seen));
    desk_put32(m.data + 4, a->list_serial);
    if (queue(a, &m)) return -EAGAIN;
    pump(a, du_now() + 3000 * MS, got_list);
    if (!a->list_done) return -ETIMEDOUT;
    return a->list_error < 0 ? a->list_error : (int)a->list_count;
}
#include "launch.inc"
static int end_task(struct app *a, uint32_t window, uint32_t pid)
{
    struct ciuki_message m;
    desk_message(&m, DESK_END_TASK, 16); m.data[0] = DESK_SHELL_VERSION;
    a->want = next_serial(a); a->want_op = DESK_END_TASK; a->got = 0;
    desk_put32(m.data + 4, a->want); desk_put32(m.data + 8, window); desk_put32(m.data + 12, pid);
    if (queue(a, &m)) return -EAGAIN;
    pump(a, du_now() + 3000 * MS, got_reply);
    return a->got ? a->result : -ETIMEDOUT;
}
static const struct ciuki_proc_record *process_list(int *count)
{
    static uint8_t buffer[sizeof(struct ciuki_proc_system) + CIUKI_PROCESS_MAX * sizeof(struct ciuki_proc_record)];
    *count = ciuki_proc_list(buffer, (uint32_t)sizeof(buffer));
    return (const struct ciuki_proc_record *)(buffer + sizeof(struct ciuki_proc_system));
}
static int process_alive(uint32_t pid)
{
    int n; const struct ciuki_proc_record *r = process_list(&n);
    if (n < 0) return -1;
    for (int i = 0; i < n; i++) if (r[i].pid == pid) return 1;
    return 0;
}
#include "game_family.inc"
static int find_window(const struct app *a, uint32_t id)
{
    for (unsigned i = 0; i < a->list_count; i++) if (a->rows[i].id == id) return (int)i;
    return -1;
}
static int in_snapshot(const struct app *a, uint32_t id)
{
    for (unsigned i = 0; i < a->snapshot_count; i++) if (a->snapshot[i].id == id) return 1;
    return 0;
}
static void take_snapshot(struct app *a)
{
    a->snapshot_count = windows(a) > 0 ? a->list_count : 0;
    memcpy(a->snapshot, a->rows, a->snapshot_count * sizeof(a->rows[0]));
}
static unsigned elapsed_ms(uint64_t since) { return (unsigned)((du_now() - since) / MS); }


/* ---- fx-areashots: screenshots ---------------------------------------------
 * The driver may not capture the panel (DISPLAY_GET_CAPTURE is for the SSH
 * service lineage). It writes shot.req and waits up to AT_SHOT_WAIT_MS, while
 * answering the desktop, for the waiter's shot.ack; a missing ack never fails
 * a check (the figure `shot=none` says so), and after AT_SHOT_MISS_LIMIT
 * unanswered requests in a row the run stops asking. The time spent here is
 * not part of a check's `ms` (shot_ms carries it), so no timing measurement or
 * bound includes a shot. */
#define SHOT_LOG_MAX 512u
static struct {
    uint32_t serial;
    unsigned misses, off;                /* consecutive unanswered requests; 1 after AT_SHOT_MISS_LIMIT */
    unsigned acked, missing, failed;     /* of the running check */
    unsigned asleep;                     /* fx-areafix item 1: of those failed, the monitor slept */
    unsigned total;                      /* pictures of the run */
    uint64_t spent_ms;                   /* of the running check */
    struct { char check[AT_ID_MAX]; char file[AT_SHOT_FILE_MAX]; } log[SHOT_LOG_MAX];
    unsigned count;
} shots;
struct shot_rect { int full; int32_t x, y, w, h; };

static int write_small(const char *path, const char *text, size_t n)
{
    char temp[96];
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return -errno;
    size_t done = 0;
    while (done < n) { ssize_t w = write(fd, text + done, n - done); if (w <= 0) break; done += (size_t)w; }
    int e = done == n ? 0 : -EIO;
    if (!e && fsync(fd)) e = -errno;
    close(fd);
    if (!e && rename(temp, path)) { (void)unlink(path); if (rename(temp, path)) e = -errno; }
    if (e) (void)unlink(temp);
    return e;
}
static int read_small(const char *path, char *out, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0) return -EIO;
    out[n] = 0;
    return (int)n;
}
static int shot_logged(const char *file)
{
    for (unsigned i = 0; i < shots.count; i++) if (!strcmp(shots.log[i].file, file)) return 1;
    return 0;
}
static void shots_check_begin(void) { shots.acked = shots.missing = shots.failed = shots.asleep = 0; shots.spent_ms = 0; }
/* The figures of the finished check: shots=<n>, shot=none when a request got no ack, shot_error=<n> when the
 * waiter answered with a failure, shot_ms=<ms spent waiting>. */
static void shots_check_figures(struct at_check *c)
{
    if (shots.acked) at_figure_u(c->figures, sizeof(c->figures), "shots", shots.acked);
    if (shots.missing) at_figure(c->figures, sizeof(c->figures), "shot", "none");
    if (shots.failed) at_figure_u(c->figures, sizeof(c->figures), "shot_failed", shots.failed);
    if (shots.asleep) at_figure(c->figures, sizeof(c->figures), "shot_error", "monitor_asleep");   /* fx-areafix item 1 */
    if (shots.spent_ms) at_figure_u(c->figures, sizeof(c->figures), "shot_ms", (unsigned long long)shots.spent_ms);
}
/* Asks for the picture <check>-<label> of `rect` (NULL: the whole screen). Returns 0 with the file listed in
 * the report, or a negative errno (-ETIMEDOUT: no waiter answered). */
static int take_shot(struct app *a, struct at_check *c, const char *label, const struct shot_rect *rect)
{
    if (a->closed) return -ECANCELED;
    if (shots.off) { shots.missing++; return -ETIMEDOUT; }
    uint64_t began = du_now();
    struct at_shot_request r;
    memset(&r, 0, sizeof(r));
    char base[AT_SHOT_NAME_MAX];
    if (!at_shot_name(base, sizeof(base), c->id, label)) snprintf(base, sizeof(base), "shot");
    snprintf(r.name, sizeof(r.name), "%s", base);
    char file[AT_SHOT_FILE_MAX];
    snprintf(file, sizeof(file), "%s.bmp", r.name);
    for (unsigned k = 2; shot_logged(file) && k < 100; k++) {   /* the same name twice in one run */
        snprintf(r.name, sizeof(r.name), "%.*s-%u", (int)(sizeof(r.name) - 6), base, k);
        snprintf(file, sizeof(file), "%s.bmp", r.name);
    }
    r.serial = ++shots.serial ? shots.serial : ++shots.serial;
    r.time = (uint64_t)time(NULL);
    snprintf(r.run, sizeof(r.run), "%s", a->run);
    if (rect && !rect->full) { r.x = rect->x; r.y = rect->y; r.w = rect->w; r.h = rect->h; r.full = 0; } else r.full = 1;
    int result = -ETIMEDOUT;
    char text[AT_SHOT_LINE_MAX];
    size_t n = at_shot_request_format(text, sizeof(text), &r);
    (void)mkdir(AT_REPORT_DIR, 0777);
    if (!n) result = -EINVAL;
    else if (write_small(AT_SHOT_REQUEST_PATH, text, n)) result = -EIO;
    else {
        /* fx-testsgreen: a claim (the waiter is capturing and writing) extends the wait to AT_SHOT_SERVE_MS, so
         * the picture is complete before the next window opens and never shares the CPU with a measured
         * animation; without a claim the waiter is given up on after AT_SHOT_WAIT_MS. */
        uint64_t limit = (uint64_t)AT_SHOT_WAIT_MS * MS;
        while (!a->closed && du_now() - began < limit) {
            sleep_ms(a, 100);
            char ack_text[AT_SHOT_LINE_MAX]; struct at_shot_ack ack;
            int got = read_small(AT_SHOT_ACK_PATH, ack_text, sizeof(ack_text));
            if (got > 0 && !at_shot_ack_parse(&ack, ack_text, (size_t)got) && ack.serial == r.serial) {
                if (ack.result == AT_SHOT_CLAIMED) { limit = (uint64_t)AT_SHOT_SERVE_MS * MS; continue; }
                result = ack.result; break;
            }
        }
    }
    shots.spent_ms += (du_now() - began) / MS;
    /* fx-areafix2: the driver moves on; a waiter that reads the request
     * later, or finishes its capture now, finds it withdrawn (shots.h). */
    if (result == -ETIMEDOUT) (void)unlink(AT_SHOT_REQUEST_PATH);
    if (result == -ETIMEDOUT || result == -EINVAL || result == -EIO) {
        shots.missing++;
        if (result == -ETIMEDOUT && ++shots.misses >= AT_SHOT_MISS_LIMIT) shots.off = 1;
        return result;
    }
    shots.misses = 0;   /* a waiter is there, even when its capture failed */
    if (result == -CIUKI_DISPLAY_CAPTURE_ASLEEP) shots.asleep++;   /* fx-areafix item 1: not "no such device" */
    if (result) { shots.failed++; return result; }
    if (shots.count < SHOT_LOG_MAX) {
        snprintf(shots.log[shots.count].check, sizeof(shots.log[0].check), "%s", c->id);
        snprintf(shots.log[shots.count].file, sizeof(shots.log[0].file), "%s", file);
        shots.count++;
    }
    shots.acked++; shots.total++;
    return 0;
}
static void shots_report(char *text, size_t cap, size_t *n)
{
    for (unsigned i = 0; i < shots.count && *n < cap; i++) *n += at_report_shot(text + *n, cap - *n, shots.log[i].check, shots.log[i].file);
}

/* ---- report --------------------------------------------------------------- */
static void write_report(struct app *a, const char *running)
{
    static char text[AT_CHECKS_MAX * AT_LINE_MAX + AT_ROWS_MAX * 160 + 1024];
    size_t n = at_report_header(text, sizeof(text), a->run, a->request.id, a->build, a->started_unix);
    at_rows_aggregate(a->m);
    for (unsigned i = 0; i < a->m->check_count; i++) n += at_report_check(text + n, sizeof(text) - n, &a->m->checks[i]);
    shots_report(text, sizeof(text), &n);   /* fx-areashots: SHOT <check> <file> */
    if (running) n += (size_t)snprintf(text + n, sizeof(text) - n, "RUNNING %s\n", running);
    else {
        for (unsigned i = 0; i < a->m->row_count; i++) n += at_report_row(text + n, sizeof(text) - n, a->m, i);
        n += at_report_summary(text + n, sizeof(text) - n, a->m, (du_now() - a->started_ns) / MS);
    }
    (void)mkdir(AT_REPORT_DIR, 0777);
    char temp[] = AT_REPORT_PATH ".tmp";
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return;
    size_t done = 0;
    while (done < n) { ssize_t w = write(fd, text + done, n - done); if (w <= 0) break; done += (size_t)w; }
    (void)fsync(fd); close(fd);
    if (rename(temp, AT_REPORT_PATH)) { (void)unlink(AT_REPORT_PATH); (void)rename(temp, AT_REPORT_PATH); }
}

/* ---- checks --------------------------------------------------------------- */
/* internal (fx-deskopen): a window of the desktop itself (About, Run, ...): its row names the desktop's pid,
 * which never exits when the window closes. */
struct opened { uint32_t window, pid, launched, launcher_window, launcher_pid; int reused, internal; unsigned open_ms; uint64_t since_ns; };
/* Waits for the window of a launch: new since the snapshot (and of `pid`
 * when known), else an existing window of `pid` that the launch reused. */
static int path_is(const char *path, const char *program)
{
    size_t n = strlen(path), k = program ? strlen(program) : 0;
    return !k || (n > k && path[n - k - 1] == '/' && !strcmp(path + n - k, program));
}
/* fx-areafix1 (LIFE): with `pid`, a window of the launched process or of a
 * process it started (Windows 98 attributes rundll32's applet window to the
 * task the user started); -ESRCH when every process of the launch ended
 * without a window (two polls apart), so a program that exits at once is not
 * waited for until the bound. */
static int wait_window_of(struct app *a, uint32_t pid, const char *program, uint64_t since, unsigned bound, struct opened *o)
{
    unsigned gone = 0;
    if (pid) { a->family[0] = pid; a->family_count = 1; }
    o->launched = pid;
    while (elapsed_ms(since) < bound && !a->closed) {
        int live = pid ? family_refresh(a) : 1;
        if (windows(a) > 0) {
            for (unsigned pass = 0; pass < (pid ? 2u : 1u); pass++)
                for (unsigned i = 0; i < a->list_count; i++) {
                    const struct win *r = &a->rows[i];
                    if (r->pid == a->self || in_snapshot(a, r->id) || !path_is(r->path, program)) continue;
                    if (pid && (pass ? !family_has(a, r->pid) : r->pid != pid)) continue;   /* the launched process first */
                    o->window = r->id; o->pid = r->pid; o->reused = 0; o->internal = (r->flags & DESK_WINDOW_INTERNAL) != 0; o->open_ms = elapsed_ms(since); return 0;
                }
            if (pid) for (unsigned i = 0; i < a->list_count; i++)
                if (family_has(a, a->rows[i].pid)) { o->window = a->rows[i].id; o->pid = a->rows[i].pid; o->reused = 1; o->open_ms = elapsed_ms(since); return 0; }
        }
        if (pid && live == 0) { if (++gone >= 2) return -ESRCH; }
        else gone = 0;
        sleep_ms(a, 150);
    }
    return -ETIMEDOUT;
}
static int wait_window(struct app *a, uint32_t pid, uint64_t since, unsigned bound, struct opened *o)
{ return wait_window_of(a, pid, NULL, since, bound, o); }
struct winstate {
    uint32_t pid, first_ms, idle_ms, frames, flags;
    int have_rect; int32_t x, y, w, h;          /* fx-areashots: the window's screenshot rectangle */
    uint32_t quiet_ms, carets, ping_ms;         /* fx-areafix1: caret blinks apart, the PING's wait */
    int have_cover; uint32_t over, over_id, over_pid;   /* fx-areafix2: unrelated windows covering it */
};
static int window_state(struct app *a, uint32_t window, struct winstate *s)
{
    int32_t r = at_call(a, DESK_AT_WINDOW, window, 0, 0, 2000);
    if (r < 0) return r;
    if (a->payload_n < 20) return -EPROTO;
    const uint8_t *b = (const uint8_t *)a->payload;
    s->pid = desk_get32(b); s->first_ms = desk_get32(b + 4); s->idle_ms = desk_get32(b + 8);
    s->frames = desk_get32(b + 12); s->flags = desk_get32(b + 16);
    s->have_rect = a->payload_n >= 36;   /* the window's rectangle follows the five words (fx-areashots) */
    if (s->have_rect) { s->x = (int32_t)desk_get32(b + 20); s->y = (int32_t)desk_get32(b + 24); s->w = (int32_t)desk_get32(b + 28); s->h = (int32_t)desk_get32(b + 32); }
    /* fx-areafix1: a desktop that tells caret blinks apart and the PING's wait follow the rectangle (protocol.h DESK_AT_WINDOW) */
    int extended = a->payload_n >= 48;
    s->quiet_ms = extended ? desk_get32(b + 36) : s->idle_ms;
    s->carets = extended ? desk_get32(b + 40) : 0;
    s->ping_ms = extended ? desk_get32(b + 44) : 0;
    s->have_cover = a->payload_n >= 60;   /* fx-areafix2: the covering windows follow */
    s->over = s->have_cover ? desk_get32(b + 48) : 0;
    s->over_id = s->have_cover ? desk_get32(b + 52) : 0;
    s->over_pid = s->have_cover ? desk_get32(b + 56) : 0;
    return 0;
}
/* fx-areafix2 item 1: the checked window, settled, must not be covered by
 * another program's window (trial upd12j: the AutoPlay prompt stayed above
 * every window opened after it). A new top-level window of the program the
 * user starts is activated and comes on top, as on Windows 98. */
static void check_cover(struct at_check *c, unsigned *status, const struct winstate *s)
{
    if (!s->have_cover || !s->over || (s->flags & DESK_AT_WINDOW_MINIMIZED)) return;
    at_figure_u(c->figures, sizeof(c->figures), "overlapped", s->over);
    at_figure_u(c->figures, sizeof(c->figures), "over_window", s->over_id);
    at_figure_u(c->figures, sizeof(c->figures), "over_pid", s->over_pid);
    if (*status == AT_PASS) { *status = AT_FAIL; at_fail_reason(c, "overlapped"); }
}
/* The picture of a window: its rectangle from the desktop, else the whole
 * screen; the same query checks that nothing unrelated covers it. */
static int shoot_window(struct app *a, struct at_check *c, uint32_t window, const char *program, unsigned *status)
{
    struct winstate s = {0};
    uint64_t t = du_now();
    int known = !window_state(a, window, &s);
    shots.spent_ms += (du_now() - t) / MS;
    if (known && status) check_cover(c, status, &s);
    if (shots.off) { shots.missing++; return -ETIMEDOUT; }   /* the run stopped asking for pictures */
    char label[AT_SHOT_NAME_MAX];
    at_shot_program_label(label, sizeof(label), program);
    struct shot_rect rect = {1, 0, 0, 0, 0};
    if (known && s.have_rect && s.w > 0 && s.h > 0 && !(s.flags & DESK_AT_WINDOW_MINIMIZED))
        rect = (struct shot_rect){0, s.x, s.y, s.w, s.h};
    return take_shot(a, c, label, &rect);
}
/* Settled: the program drew its first frame, has drawn nothing but its caret
 * for SETTLE_QUIET_MS (its data is loaded and painted) and its message loop
 * runs: the desktop's latest PING waited less than SETTLE_PING_MS (the
 * desktop pings every second). Windows 98's caret blinks on a system timer
 * without repainting the window, so a blinking caret is idle (caret_damage.h,
 * fx-areafix1); WaitForInputIdle likewise waits until the program waits for
 * input with nothing pending, which a program blocked in its loop is not, even
 * when it draws nothing. A DOS window (`animated`) shows a running program,
 * which legitimately draws all the time: it is settled once it has drawn its
 * first frame and has answered the desktop for SETTLE_QUIET_MS. */
static int wait_settled_as(struct app *a, struct at_check *c, uint32_t window, uint64_t since, struct winstate *s, int animated)
{
    unsigned unresponsive = 0; uint64_t answering = 0;
    while (elapsed_ms(since) < c->bound_ms && !a->closed) {
        int e = window_state(a, window, s);
        if (e == -ESRCH) return -ESRCH;   /* the window closed by itself */
        if (!e) {
            if (s->flags & DESK_AT_WINDOW_UNRESPONSIVE) { if (++unresponsive >= 3) return -EDEADLK; }
            else unresponsive = 0;
            int drawn = s->first_ms != UINT32_MAX, live = !(s->flags & DESK_AT_WINDOW_UNRESPONSIVE) && s->ping_ms < SETTLE_PING_MS;
            if (!animated && drawn && live && s->quiet_ms != UINT32_MAX && s->quiet_ms >= SETTLE_QUIET_MS) return 0;
            if (animated) {
                if (!drawn || !live) answering = 0;
                else if (!answering) answering = du_now();
                else if ((du_now() - answering) / MS >= SETTLE_QUIET_MS) return 0;
            }
        }
        sleep_ms(a, 200);
    }
    return -ETIMEDOUT;
}
static int wait_settled(struct app *a, struct at_check *c, uint32_t window, uint64_t since, struct winstate *s)
{ return wait_settled_as(a, c, window, since, s, 0); }
/* The figures of a settle wait: frames, caret blinks, and when it did not settle, why. */
static void settle_figures(struct at_check *c, const struct winstate *s, int e)
{
    at_figure_u(c->figures, sizeof(c->figures), "first_frame_ms", s->first_ms == UINT32_MAX ? 0 : s->first_ms);
    at_figure_u(c->figures, sizeof(c->figures), "frames", s->frames);
    if (s->carets) at_figure_u(c->figures, sizeof(c->figures), "caret_frames", s->carets);
    if (e == -ETIMEDOUT) {
        if (s->ping_ms) at_figure_u(c->figures, sizeof(c->figures), "ping_wait_ms", s->ping_ms);
        if (s->quiet_ms != UINT32_MAX) at_figure_u(c->figures, sizeof(c->figures), "quiet_ms", s->quiet_ms);
    }
}
static int dialog_end_task(struct app *a, const uint32_t *pids, unsigned count, uint32_t *kind);
static const char *dialog_via(uint32_t kind) { return kind == DESK_AT_HANG_DOS ? "dialog_yes" : "dialog_end_task"; }
/* Ends the window and its process; figures close_ms, exit_ms. fx-q3stab
 * round 2: End Task's "This program is not responding" (HungAppTimeout,
 * DESK_HUNG_NS) or the MS-DOS warning opened for the program is answered
 * with its End Task (Yes), as a user does, so no dialog outlives the check
 * and the program ends; the close still failed (close_timeout, figure
 * ended_by=dialog_end_task). */
static int close_program(struct app *a, struct at_check *c, const struct opened *o, unsigned bound_ms)
{
    /* fx-areafix item 3: a window the session's resident Files serves (as a
     * Windows 98 folder window in Explorer's process) closes; its process
     * stays for the next folder window: only the window is waited for. */
    struct winstate ws = {0};
    int resident = !o->internal && o->pid && !window_state(a, o->window, &ws) && (ws.flags & DESK_AT_WINDOW_RESIDENT);
    uint64_t t = du_now();
    int e = end_task(a, o->window, o->pid);
    if (e < 0 && e != -ESRCH) { at_figure_u(c->figures, sizeof(c->figures), "end_task_error", (unsigned long long)-e); return -EIO; }
    int gone = 0, answered = 0, dialog_errors = 0;
    const uint32_t pids[2] = {o->internal ? 0 : o->pid, o->launched};
    uint32_t kind = 0;
    while (elapsed_ms(t) < bound_ms && !a->closed) {
        if (windows(a) >= 0 && find_window(a, o->window) < 0) { gone = 1; break; }
        if (!answered && dialog_errors < 3) {
            int r = dialog_end_task(a, pids, 2, &kind);
            if (r == 1) { answered = 1; at_figure(c->figures, sizeof(c->figures), "ended_by", dialog_via(kind)); }
            else if (r < 0 && !dialog_errors++) at_figure_u(c->figures, sizeof(c->figures), "dialog_error", (unsigned long long)-r);
        }
        sleep_ms(a, 150);
    }
    at_figure_u(c->figures, sizeof(c->figures), "close_ms", elapsed_ms(t));
    if (answered && gone && o->pid && !o->internal) {   /* the termination: the process too, then the verdict */
        while (elapsed_ms(t) < bound_ms + 3000 && process_alive(o->pid) == 1) sleep_ms(a, 100);
        at_figure_u(c->figures, sizeof(c->figures), "exit_ms", elapsed_ms(t));
    }
    if (!gone || answered) return -ETIMEDOUT;
    if (o->reused || o->internal || !o->pid) return 0;
    if (resident) { at_figure(c->figures, sizeof(c->figures), "resident", "1"); return 0; }
    /* fx-areafix1: the launched process too when the window is its child's
     * (Control Panel waits for telephon.exe, then ends). */
    uint32_t launched = o->launched && o->launched != o->pid ? o->launched : 0;
    while (elapsed_ms(t) < bound_ms + 3000 && (process_alive(o->pid) == 1 || (launched && process_alive(launched) == 1))) sleep_ms(a, 100);
    int alive = process_alive(o->pid) == 1 || (launched && process_alive(launched) == 1);
    at_figure_u(c->figures, sizeof(c->figures), "exit_ms", elapsed_ms(t));
    return alive ? -EBUSY : 0;
}
static int wait_exit(struct app *a, uint32_t window, uint32_t pid, uint64_t since, unsigned bound)
{
    while (elapsed_ms(since) < bound && !a->closed) {
        if (windows(a) >= 0 && find_window(a, window) < 0 && (!pid || process_alive(pid) != 1)) return 0;
        sleep_ms(a, 250);
    }
    return -ETIMEDOUT;
}
static void fail(struct at_check *c, unsigned *status, const char *reason, int error)
{
    *status = AT_FAIL; at_fail_reason(c, reason);   /* fx-areafix item 4: the first failure stays the reason */
    if (error) at_figure_u(c->figures, sizeof(c->figures), "errno", (unsigned long long)(error < 0 ? -error : error));
}

/* program, gl, win32, dos and installer: one launch, its window, its end. */
static unsigned check_launch(struct app *a, struct at_check *c, uint64_t t0)
{
    unsigned status = AT_PASS;
    char program[AT_ID_MAX], argument[AT_TEXT_MAX];
    if (c->program[0] == '/') {
        /* An absolute path opens through the shell, as a double-click in
         * Files does: a Win32 program, an installer or a DOS program. */
        snprintf(program, sizeof(program), "%s", "shell-open");
        snprintf(argument, sizeof(argument), "%s", c->program);
        struct stat st;
        if (stat(c->program, &st)) { at_set_reason(c, "fixture_absent"); return AT_SKIP; }
    } else { snprintf(program, sizeof(program), "%s", c->program); snprintf(argument, sizeof(argument), "%s", c->arg); }
    take_snapshot(a);
    int pid = launch(a, program, argument);
    at_figure_u(c->figures, sizeof(c->figures), "launch_ms", elapsed_ms(t0));
    if (pid < 0) { fail(c, &status, "launch_refused", pid); return status; }
    struct opened o = {0};
    char text[16];
    /* fx-areafix1: a self-ending Win32 fixture (FIXTURES) may be a console
     * program that shows no window (wabclient.exe, w32core.exe in trial run
     * d040c98b exited before any window); its log predicates decide, on the
     * launched process id. Any other program must open a window. */
    int fixture = c->kind == AT_KIND_WIN32 && !strncasecmp(c->program, FIXTURES, sizeof(FIXTURES) - 1);
    int waited = wait_window(a, (uint32_t)pid, t0, c->bound_ms, &o);
    if (waited) {
        c->pid = (uint32_t)pid; snprintf(text, sizeof(text), "%u", (unsigned)pid); mark("pid", c->id, text);
        if (waited == -ESRCH && fixture) {
            at_figure(c->figures, sizeof(c->figures), "window", "none");
            at_figure_u(c->figures, sizeof(c->figures), "run_ms", elapsed_ms(t0));
            return status;
        }
        fail(c, &status, waited == -ESRCH ? "exited_without_window" : "no_window", 0); return status;
    }
    c->pid = o.pid;
    snprintf(text, sizeof(text), "%u", (unsigned)o.pid); mark("pid", c->id, text);
    at_figure_u(c->figures, sizeof(c->figures), "open_ms", o.open_ms);
    if (o.reused) at_figure(c->figures, sizeof(c->figures), "reused", "1");
    if (o.pid != (uint32_t)pid) at_figure_u(c->figures, sizeof(c->figures), "window_pid", o.pid);
    struct winstate s = {0};
    /* A benchmark or a fixture ends by itself; an interactive Win32 program
     * (CD Player, Phone Dialer) is settled and closed like any program, as
     * docs/design/area-selftest.md section 3 says ("others are settled and
     * closed"): run d040c98b waited 20 s for them to exit by themselves. */
    if (c->kind == AT_KIND_GL || fixture) {
        /* A benchmark or fixture ends by itself: its frames, then its exit. */
        int e = wait_exit(a, o.window, o.pid, t0, c->bound_ms);
        at_figure_u(c->figures, sizeof(c->figures), "run_ms", elapsed_ms(t0));
        if (e) {
            if (close_program(a, c, &o, 8000)) fail(c, &status, "close_failed", 0);
            else if (c->kind == AT_KIND_GL) fail(c, &status, "did_not_finish", 0);
            else at_figure(c->figures, sizeof(c->figures), "ended_by", "end_task");
        }
        return status;
    }
    int e = wait_settled_as(a, c, o.window, t0, &s, c->kind == AT_KIND_DOS);
    if (!e || e == -ETIMEDOUT) settle_figures(c, &s, e);
    if (c->kind == AT_KIND_DOS && e == -ESRCH) return status;   /* the DOS program ended and its window closed */
    if (e == -ESRCH) { fail(c, &status, "window_closed_itself", 0); return status; }
    if (e == -EDEADLK) fail(c, &status, "not_responding", 0);
    else if (e) fail(c, &status, "not_settled", 0);
    else at_figure_u(c->figures, sizeof(c->figures), "settled_ms", elapsed_ms(t0));
    (void)shoot_window(a, c, o.window, c->program, &status);   /* fx-areashots: after the measurements, before the close */
    if (c->kind == AT_KIND_DOS) {   /* the program runs to its end; the box then closes or returns to the prompt */
        if (wait_exit(a, o.window, 0, du_now(), 20000) == 0) return status;
    }
    if (o.reused) return status;
    int closed = close_program(a, c, &o, 8000);
    if (closed == -ETIMEDOUT) fail(c, &status, "close_timeout", 0);
    else if (closed == -EBUSY) fail(c, &status, "process_lingers", 0);
    else if (closed) fail(c, &status, "close_failed", closed);
    return status;
}

/* fx-areafix1: a setup program and its uninstaller driven as a user does
 * (Windows 98 Resource Kit Ch. 25, "Using Add/Remove Programs with
 * Win32-based Applications", wrkc25_2.htm: a setup program not named
 * Install or Setup is started by double-clicking it; Setup registers what
 * to delete when the application is removed). program= is the setup
 * (shell-open), arg= the uninstaller it registers (its folder is the
 * installation). Every page is answered with Enter, the key of its default
 * button (Next, Install, Uninstall, Close): a wizard page changes the
 * window title, a progress page has no enabled default button, so Enter is
 * repeated only once the window has settled, until the window closes. The
 * removal runs the registered uninstaller itself rather than Add/Remove
 * Programs' Remove: the driver cannot read which entry Add/Remove has
 * selected, and a type-ahead that landed on another program would remove
 * it (the QEMU acceptance case acc-t23 drives that route with the
 * "[control] programs select" record as its guard). */
#define KEY_ENTER_CODE 28u
#define PAGE_MS 15000u
static int send_chords(struct app *a, const char *text, unsigned *keys);
/* wait_settled within `ms` instead of the check's whole bound (a progress
 * page that keeps drawing must not hold the check). */
static int settle_within(struct app *a, struct at_check *c, uint32_t window, unsigned ms)
{
    struct winstate s;
    unsigned bound = c->bound_ms;
    c->bound_ms = ms;
    int e = wait_settled(a, c, window, du_now(), &s);
    c->bound_ms = bound;
    return e;
}
/* Task Manager's Switch To. */
static int switch_to(struct app *a, uint32_t window)
{
    struct ciuki_message m;
    desk_message(&m, DESK_SWITCH_TO, 12); m.data[0] = DESK_SHELL_VERSION;
    a->want = next_serial(a); a->want_op = DESK_SWITCH_TO; a->got = 0;
    desk_put32(m.data + 4, a->want); desk_put32(m.data + 8, window);
    if (queue(a, &m)) return -EAGAIN;
    pump(a, du_now() + 3000 * MS, got_reply);
    return a->got ? a->result : -ETIMEDOUT;
}
/* Enter for `window` only: keys go to the focused window, so a window that
 * lost the focus is brought back with Switch To once, and no key is sent
 * when it still is not focused (-EACCES) or is gone (-ENOENT). */
static int press_enter(struct app *a, uint32_t window)
{
    struct winstate s;
    for (unsigned attempt = 0;; attempt++) {
        int e = window_state(a, window, &s);
        if (e == -ESRCH) return -ENOENT;
        if (e) return e;
        if (s.flags & DESK_AT_WINDOW_FOCUSED) break;
        if (attempt) return -EACCES;
        (void)switch_to(a, window);
        sleep_ms(a, 300);
    }
    unsigned keys = 0;
    char enter[8]; snprintf(enter, sizeof(enter), "%u", KEY_ENTER_CODE);
    return send_chords(a, enter, &keys);
}
/* fx-q3stab round 2: the shell's End Task dialog (protocol.h
 * DESK_AT_END_TASK_DIALOG). */
static int hang_dialog(struct app *a, uint32_t words[AT_DIALOG_WORDS])
{
    int32_t r = at_call(a, DESK_AT_END_TASK_DIALOG, 0, 0, 0, 2000);
    if (r < 0) return r;
    if (a->payload_n < DESK_AT_END_TASK_BYTES) return -EPROTO;
    for (unsigned k = 0; k < AT_DIALOG_WORDS; k++) words[k] = desk_get32((const uint8_t *)a->payload + 4 * k);
    return 0;
}
/* "This program is not responding" (or the MS-DOS program warning) open for
 * one of `pids` is answered as a Windows 98 user who wants the program
 * closed answers it (RK Ch. 25, wrkc25_5.htm: Close Program closes the
 * unresponsive application; Microsoft TerminateProcess): the dialog is
 * brought to the front when it lost the focus (Switch To, once), then its
 * End Task (Yes) button's mnemonic key, which the shell takes as that
 * button (a Win32 dialog does the same: Microsoft, Dialog Box Keyboard
 * Interface, BM_CLICK). Never a dialog of the end of the session or of
 * another program. 1 pressed and the dialog closed (*kind its
 * DESK_AT_HANG_*), 0 no such dialog (or it closed by itself), -EACCES it
 * cannot get the focus, -ENXIO it has no key, -EIO it stayed after the
 * key, or the call's error. */
static int dialog_end_task(struct app *a, const uint32_t *pids, unsigned count, uint32_t *kind)
{
    uint32_t h[AT_DIALOG_WORDS];
    int e = hang_dialog(a, h);
    if (e == -ENOENT) return 0;
    if (e) return e;
    int action = at_dialog_action(h, AT_DIALOG_WORDS, pids, count);
    if (action == AT_DIALOG_IGNORE) return 0;
    if (action == AT_DIALOG_NO_KEY) return -ENXIO;
    const uint32_t window = h[4];
    if (action == AT_DIALOG_FOCUS) {
        (void)switch_to(a, window);
        sleep_ms(a, 300);
        e = hang_dialog(a, h);
        if (e == -ENOENT || (!e && h[4] != window)) return 0;   /* closed meanwhile: its process ended */
        if (e) return e;
        action = at_dialog_action(h, AT_DIALOG_WORDS, pids, count);
        if (action != AT_DIALOG_PRESS) return action == AT_DIALOG_FOCUS ? -EACCES : action == AT_DIALOG_NO_KEY ? -ENXIO : 0;
    }
    *kind = h[0];
    char key[12]; snprintf(key, sizeof(key), "%u", (unsigned)h[6]);
    unsigned keys = 0;
    e = send_chords(a, key, &keys);
    if (e) return e;
    for (unsigned k = 0; k < 10; k++) {
        e = hang_dialog(a, h);
        if (e == -ENOENT || (!e && h[4] != window)) return 1;
        sleep_ms(a, 100);
    }
    return -EIO;
}
static int window_title(struct app *a, uint32_t window, char *out, size_t n)
{
    int count = windows(a);
    if (count < 0) return count;
    int row = find_window(a, window);
    if (row < 0) return -ENOENT;
    snprintf(out, n, "%s", a->rows[row].title);
    return 0;
}
/* Enter, then the next page: the title changes (0), the window closes
 * (-ENOENT) or neither within PAGE_MS (-ETIMEDOUT). */
static int next_page(struct app *a, struct at_check *c, uint32_t window, char *title, size_t n)
{
    char now[DESK_TITLE_MAX + 1];
    int e = press_enter(a, window);
    if (e) return e;
    uint64_t t = du_now();
    while (elapsed_ms(t) < PAGE_MS && !a->closed) {
        e = window_title(a, window, now, sizeof(now));
        if (e == -ENOENT) return -ENOENT;
        if (!e && strcmp(now, title)) {
            snprintf(title, n, "%s", now);
            e = settle_within(a, c, window, PAGE_MS);
            return e == -ESRCH ? -ENOENT : 0;
        }
        sleep_ms(a, 100);
    }
    return -ETIMEDOUT;
}
/* Progress, then the last page: Enter on the settled window (Close, or
 * nothing while the progress page has no enabled button) until the window
 * and its process are gone. 0, -ETIMEDOUT, or press_enter's error. */
static int finish_pages(struct app *a, struct at_check *c, uint32_t window, uint32_t pid, unsigned bound)
{
    uint64_t t = du_now();
    while (elapsed_ms(t) < bound && !a->closed) {
        if (!wait_exit(a, window, pid, du_now(), 3000)) return 0;
        if (settle_within(a, c, window, 5000)) continue;   /* closing, or the progress page still drawing */
        int e = press_enter(a, window);
        if (e && e != -ENOENT) return e;
    }
    return -ETIMEDOUT;
}
/* A window opened since the snapshot by any process but this one whose
 * title starts with `prefix` (the uninstaller runs as a copy of itself in
 * another process: NSIS's Au_.exe). */
static int wait_window_titled(struct app *a, const char *prefix, uint64_t since, unsigned bound, struct opened *o)
{
    size_t k = strlen(prefix);
    while (elapsed_ms(since) < bound && !a->closed) {
        if (windows(a) > 0)
            for (unsigned i = 0; i < a->list_count; i++) {
                const struct win *r = &a->rows[i];
                if (r->pid == a->self || in_snapshot(a, r->id) || strncmp(r->title, prefix, k)) continue;
                o->window = r->id; o->pid = r->pid; o->reused = 0; o->open_ms = elapsed_ms(since); return 0;
            }
        sleep_ms(a, 150);
    }
    return -ETIMEDOUT;
}
static unsigned folder_files(const char *path)
{
    DIR *d = opendir(path);
    if (!d) return 0;
    unsigned n = 0;
    for (struct dirent *e; (e = readdir(d));) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) n++;
    closedir(d);
    return n;
}
static void end_window(struct app *a, struct at_check *c, const struct opened *o)
{
    if (windows(a) >= 0 && find_window(a, o->window) >= 0) (void)close_program(a, c, o, 8000);
}
static unsigned check_installer(struct app *a, struct at_check *c, uint64_t t0)
{
    unsigned status = AT_PASS;
    char folder[AT_TEXT_MAX];
    struct stat st;
    const char *slash = strrchr(c->arg, '/');
    if (c->program[0] != '/' || c->arg[0] != '/' || !slash || slash == c->arg) { fail(c, &status, "bad_arg", 0); return status; }
    snprintf(folder, sizeof(folder), "%.*s", (int)(slash - c->arg), c->arg);
    if (stat(c->program, &st)) { at_set_reason(c, "fixture_absent"); return AT_SKIP; }
    /* Never remove an installation this run did not make. */
    if (!stat(folder, &st)) { at_set_reason(c, "fixture_preinstalled"); return AT_SKIP; }
    take_snapshot(a);
    int pid = launch(a, "shell-open", c->program);
    at_figure_u(c->figures, sizeof(c->figures), "launch_ms", elapsed_ms(t0));
    if (pid < 0) { fail(c, &status, "launch_refused", pid); return status; }
    struct opened o = {0};
    if (wait_window(a, (uint32_t)pid, t0, c->bound_ms, &o)) { fail(c, &status, "no_window", 0); return status; }
    c->pid = o.pid;
    char text[16]; snprintf(text, sizeof(text), "%u", (unsigned)o.pid); mark("pid", c->id, text);
    at_figure_u(c->figures, sizeof(c->figures), "open_ms", o.open_ms);
    struct winstate s = {0};
    int e = wait_settled(a, c, o.window, t0, &s);
    at_figure_u(c->figures, sizeof(c->figures), "first_frame_ms", s.first_ms == UINT32_MAX ? 0 : s.first_ms);
    if (e == -ESRCH) { fail(c, &status, "window_closed_itself", 0); return status; }
    if (e) { fail(c, &status, e == -EDEADLK ? "not_responding" : "not_settled", 0); end_window(a, c, &o); return status; }
    at_figure_u(c->figures, sizeof(c->figures), "settled_ms", elapsed_ms(t0));
    /* The product name: the setup's title up to " Setup" (NSIS "$(^Name) Setup: <page>"); its uninstaller's title
     * starts with it. */
    char title[DESK_TITLE_MAX + 1] = "", product[DESK_TITLE_MAX + 1];
    (void)window_title(a, o.window, title, sizeof(title));
    snprintf(product, sizeof(product), "%s", title);
    char *setup = strstr(product, " Setup");
    if (setup) *setup = 0;
    /* First page (Components) -> Installation Folder; Install; the setup closes by itself or on Close. */
    uint64_t t = du_now();
    e = next_page(a, c, o.window, title, sizeof(title));
    if (e) {
        fail(c, &status, e == -ENOENT ? "install_window_gone" : e == -EACCES ? "install_not_focused" : "install_page_stuck", 0);
        end_window(a, c, &o); return status;
    }
    at_figure_u(c->figures, sizeof(c->figures), "page_ms", elapsed_ms(t));
    t = du_now();
    e = finish_pages(a, c, o.window, o.pid, 60000);
    at_figure_u(c->figures, sizeof(c->figures), "install_ms", elapsed_ms(t));
    if (e) { fail(c, &status, e == -EACCES ? "install_not_focused" : "install_not_finished", 0); end_window(a, c, &o); return status; }
    unsigned files = folder_files(folder);
    at_figure_u(c->figures, sizeof(c->figures), "installed_files", files);
    if (stat(c->arg, &st) || files < 2) { fail(c, &status, "install_incomplete", 0); return status; }
    /* The registered uninstaller: Confirmation, Uninstall, Close. */
    take_snapshot(a);
    t = du_now();
    pid = launch(a, "shell-open", c->arg);
    if (pid < 0) { fail(c, &status, "uninstall_launch_refused", pid); return status; }
    struct opened u = {0};
    if (wait_window_titled(a, product, t, 30000, &u)) { fail(c, &status, "uninstall_no_window", 0); return status; }
    at_figure_u(c->figures, sizeof(c->figures), "uninstall_open_ms", u.open_ms);
    e = settle_within(a, c, u.window, PAGE_MS);
    if (e == -ESRCH) { fail(c, &status, "uninstall_window_gone", 0); return status; }
    if (e) { fail(c, &status, e == -EDEADLK ? "uninstall_not_responding" : "uninstall_not_settled", 0); end_window(a, c, &u); return status; }
    (void)window_title(a, u.window, title, sizeof(title));
    t = du_now();
    e = next_page(a, c, u.window, title, sizeof(title));
    if (e && e != -ENOENT) { fail(c, &status, e == -EACCES ? "uninstall_not_focused" : "uninstall_page_stuck", 0); end_window(a, c, &u); return status; }
    if (!e) e = finish_pages(a, c, u.window, u.pid, 60000);
    else e = wait_exit(a, u.window, u.pid, du_now(), 10000);
    at_figure_u(c->figures, sizeof(c->figures), "uninstall_ms", elapsed_ms(t));
    if (e) { fail(c, &status, e == -EACCES ? "uninstall_not_focused" : "uninstall_not_finished", 0); end_window(a, c, &u); return status; }
    t = du_now();
    while (!stat(folder, &st) && elapsed_ms(t) < 3000) sleep_ms(a, 100);
    if (!stat(folder, &st)) {
        at_figure_u(c->figures, sizeof(c->figures), "left_files", folder_files(folder));
        fail(c, &status, "uninstall_incomplete", 0);
    }
    return status;
}

/* fx-areashots: one picture of the whole screen per Start menu level, the menu opened by the desktop as a user
 * opens it (DESK_AT_MENU_SHOW: Start, then each SUBMENU entry of the chain). Runs after the census, so no
 * figure or verdict of the census depends on it; a level deeper than the request's four entries, or one the live
 * menu no longer has, is skipped (figure menu_shot_skipped). */
#define MENU_SHOW_DEPTH 4u
#define MENU_SHOW_CLOSE 0xffu
#define MENU_SETTLE_MS 700u   /* the menu's open animation and a folder menu's scan */
static void menu_shots(struct app *a, struct at_check *c, unsigned nk, const int *kinds, const unsigned char *parent,
                       const uint16_t *parent_index, char (*menu_label)[24])
{
    unsigned skipped = 0;
    for (unsigned k = 0; k < nk && !a->closed && !shots.off; k++) {
        uint16_t path[MENU_SHOW_DEPTH] = {0}; unsigned depth = 0, chain[MENU_SHOW_DEPTH + 1];
        char label[AT_SHOT_NAME_MAX]; label[0] = 0;
        for (unsigned at = k; at; at = parent[at]) {
            if (depth == MENU_SHOW_DEPTH) { depth = MENU_SHOW_DEPTH + 1; break; }
            chain[depth++] = at;
        }
        if (depth > MENU_SHOW_DEPTH) { skipped++; continue; }
        for (unsigned d = 0; d < depth; d++) path[d] = parent_index[chain[depth - 1 - d]];
        snprintf(label, sizeof(label), "menu-start");
        for (unsigned d = 0; d < depth; d++) {
            size_t n = strlen(label);
            snprintf(label + n, sizeof(label) - n, "-%s", menu_label[chain[depth - 1 - d]]);
        }
        uint32_t b = path[0] | (depth > 1 ? (uint32_t)path[1] << 16 : 0u), cc = (depth > 2 ? path[2] : 0u) | (depth > 3 ? (uint32_t)path[3] << 16 : 0u);
        uint64_t t = du_now();   /* opening, settling and closing the menu are shot time too: take_shot counts its own wait */
        int r = at_call(a, DESK_AT_MENU_SHOW, depth | ((uint32_t)kinds[k] << 8), depth ? b : 0, cc, 3000);
        if (r >= 0) sleep_ms(a, MENU_SETTLE_MS);
        shots.spent_ms += (du_now() - t) / MS;
        if (r < 0) { skipped++; continue; }
        (void)take_shot(a, c, label, NULL);
        t = du_now();
        (void)at_call(a, DESK_AT_MENU_SHOW, MENU_SHOW_CLOSE, 0, 0, 3000);
        shots.spent_ms += (du_now() - t) / MS;
    }
    if (skipped) at_figure_u(c->figures, sizeof(c->figures), "menu_shot_skipped", skipped);
}

/* Start menu census: every menu the user can open from Start, every entry's
 * icon resolved as the menu draws it; launchable entries need an icon and no
 * two different entries may show the same picture (model.h at_menu_census_row,
 * the rule the host test applies to the seeded menus too). Every row also goes
 * to AT_MENU_PATH, so a failure names all its entries, not only the figures'. */
static void census_write(const char *text, size_t n)
{
    (void)mkdir(AT_REPORT_DIR, 0777);
    char temp[] = AT_MENU_PATH ".tmp";
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return;
    size_t done = 0;
    while (done < n) { ssize_t w = write(fd, text + done, n - done); if (w <= 0) break; done += (size_t)w; }
    (void)fsync(fd); close(fd);
    if (rename(temp, AT_MENU_PATH)) { (void)unlink(AT_MENU_PATH); (void)rename(temp, AT_MENU_PATH); }
}
/* One census pass over every menu reachable from Start; returns the number
 * of menus opened (-errno when Start itself is refused) and an FNV-1a
 * signature of all rows, so the caller can repeat the pass until the
 * pictures stop changing. */
#define MENU_PASSES 4u
#define MENU_PASS_GAP_MS 1500u
/* The menus of the latest pass and how each level is opened (fx-areashots
 * menu_shots: its parent menu and entry index, and its label). */
static struct {
    unsigned nk;
    int kinds[48];
    unsigned char parent[48]; uint16_t parent_index[48]; char label[48][24];
} menu_tree;
static int menu_pass(struct app *a, struct at_menu_census *census, char *text, size_t cap, size_t *used, uint32_t *signature)
{
    static const char *const verdict[] = AT_MENU_ROW_NAMES;
    int *const kinds = menu_tree.kinds;
    unsigned char *const parent = menu_tree.parent; uint16_t *const parent_index = menu_tree.parent_index;
    unsigned nk = 1, menus = 0;
    kinds[0] = 0; parent[0] = 0; parent_index[0] = 0; snprintf(menu_tree.label[0], sizeof(menu_tree.label[0]), "start");
    menu_tree.nk = 1; *used = 0; *signature = AT_FNV_SEED;
    at_menu_census_init(census);
    *used += (size_t)snprintf(text, cap, "CiukiOS Start menu census run=%s\n", a->run);
    for (unsigned k = 0; k < nk && !a->closed; k++) {
        int count = at_call(a, DESK_AT_MENU, (uint32_t)kinds[k], 0, 0, 3000);
        if (count < 0) { if (!k) return count; continue; }
        menus++;
        for (int i = 0; i < count && !a->closed; i++) {
            if (at_call(a, DESK_AT_MENU, (uint32_t)kinds[k], (uint32_t)i, 0, 3000) < 0) continue;
            *signature = at_fnv1a(a->payload, a->payload_n, *signature);
            char row[DESK_AT_PAYLOAD_MAX + 1]; snprintf(row, sizeof(row), "%s", a->payload);
            int submenu = 0, other = -1;
            int v = at_menu_census_row(census, kinds[k], a->payload, &submenu, &other);
            if (v == AT_MENU_ROW_SUBMENU) {
                int known = 0;
                for (unsigned q = 0; q < nk; q++) if (kinds[q] == submenu) known = 1;
                if (!known && nk < sizeof(menu_tree.kinds) / sizeof(*menu_tree.kinds)) {
                    parent[nk] = (unsigned char)k; parent_index[nk] = (uint16_t)i;   /* fx-areashots */
                    size_t label = strcspn(row, "\t");
                    snprintf(menu_tree.label[nk], sizeof(menu_tree.label[nk]), "%.*s", (int)label, row);
                    kinds[nk++] = submenu; menu_tree.nk = nk;
                }
            }
            for (char *t = row; *t; t++) if (*t == '\t') *t = '|';
            if (*used < cap) {
                int w = snprintf(text + *used, cap - *used, "ROW menu=%d %s %s%s%s\n", kinds[k], verdict[v], row,
                                 other >= 0 ? " | same=" : "", other >= 0 ? census->items[other].label : "");
                if (w > 0) *used += (size_t)w;
            }
        }
    }
    if (*used > cap) *used = cap;
    return (int)menus;
}
/* Opening a menu starts the icon worker for a shortcut's own icon (a
 * program's executable icon, fileicon.c); until it has extracted it the row
 * shows its type's icon, and the menu repaints when the worker is done. The
 * census measures the menu the user then sees: it repeats the pass until two
 * passes agree (at most MENU_PASSES), and reports the last. */
static unsigned check_menu(struct app *a, struct at_check *c)
{
    static struct at_menu_census census; static char text[AT_MENU_ENTRIES_MAX * 2 * 200];
    size_t used = 0; uint32_t signature = 0, previous = 0; int menus = 0, stable = 0; unsigned passes = 0;
    for (; passes < MENU_PASSES && !a->closed && !stable; passes++) {
        if (passes) sleep_ms(a, MENU_PASS_GAP_MS);
        menus = menu_pass(a, &census, text, sizeof(text), &used, &signature);
        if (menus < 0) { unsigned s = AT_PASS; fail(c, &s, "menu_refused", menus); return s; }
        stable = passes && signature == previous;
        previous = signature;
    }
    census_write(text, used);
    at_figure_u(c->figures, sizeof(c->figures), "menus", (unsigned)menus);
    at_figure_u(c->figures, sizeof(c->figures), "entries", census.entries);
    at_figure_u(c->figures, sizeof(c->figures), "distinct_icons", census.count);
    at_figure_u(c->figures, sizeof(c->figures), "duplicates", census.duplicates);
    at_figure_u(c->figures, sizeof(c->figures), "missing_icons", census.missing);
    at_figure_u(c->figures, sizeof(c->figures), "generic_icons", census.generic);
    if (census.shared) at_figure_u(c->figures, sizeof(c->figures), "shared_icons", census.shared);   /* fx-areafix item 6 */
    at_figure_u(c->figures, sizeof(c->figures), "passes", passes);
    if (!stable) at_figure(c->figures, sizeof(c->figures), "icons_stable", "0");
    if (census.same[0]) at_figure(c->figures, sizeof(c->figures), "same_icon", census.same);
    if (census.noicon[0]) at_figure(c->figures, sizeof(c->figures), "no_icon", census.noicon);
    unsigned s = AT_PASS;
    if (census.duplicates) fail(c, &s, "icons_not_distinct", 0);
    else if (census.missing) fail(c, &s, "entry_without_icon", 0);
    menu_shots(a, c, menu_tree.nk, menu_tree.kinds, menu_tree.parent, menu_tree.parent_index, menu_tree.label);   /* fx-areashots */
    return s;
}

static unsigned long long figure_value(const char *text, const char *key)
{
    size_t k = strlen(key);
    for (const char *p = text; (p = strstr(p, key)); p += k)
        if ((p == text || p[-1] == ' ') && p[k] == '=') return strtoull(p + k + 1, NULL, 10);
    return 0;
}
/* The desktop's frame-test script over the program's window: full-screen
 * damage frames and a 16-step window drag, from the compositor's counters.
 * Thresholds of fx-selftest2 (docs/validation/fx-selftest2.md): a move frame
 * within one 60 Hz frame, a full frame under 393 ms (0.5 us per pixel at
 * 1024x768, which separates the software path). */
static unsigned check_frames(struct app *a, struct at_check *c, uint64_t t0)
{
    unsigned status = AT_PASS;
    take_snapshot(a);
    int pid = launch(a, c->program, c->arg);
    if (pid < 0) { fail(c, &status, "launch_refused", pid); return status; }
    struct opened o = {0}; struct winstate s;
    if (wait_window(a, (uint32_t)pid, t0, c->bound_ms, &o)) { fail(c, &status, "no_window", 0); return status; }
    (void)wait_settled(a, c, o.window, t0, &s);
    a->frames_got = 0; a->frames_armed = 0;
    int32_t r = at_call(a, DESK_AT_FRAMES, 0, 0, 0, 3000);
    a->frames_serial = a->want;
    if (r < 0) fail(c, &status, "frames_refused", r);
    else {
        a->frames_armed = 1;   /* the script's answer follows with the same serial */
        pump(a, du_now() + 15000 * MS, got_frames);
        if (!a->frames_got) fail(c, &status, "no_answer", 0);
        else {
            const char *t = a->frames_text;
            unsigned long long full = figure_value(t, "full_composite_us") + figure_value(t, "full_present_us");
            unsigned long long move = figure_value(t, "move_composite_us") + figure_value(t, "move_present_us");
            at_figure_u(c->figures, sizeof(c->figures), "full_frames", figure_value(t, "full"));
            at_figure_u(c->figures, sizeof(c->figures), "full_frame_us", full);
            at_figure_u(c->figures, sizeof(c->figures), "move_frames", figure_value(t, "move"));
            at_figure_u(c->figures, sizeof(c->figures), "move_frame_us", move);
            at_figure_u(c->figures, sizeof(c->figures), "move_copies", figure_value(t, "move_copies"));
            at_figure_u(c->figures, sizeof(c->figures), "move_bytes", figure_value(t, "move_bytes"));
            if (!strstr(t, "complete=")) fail(c, &status, "answer_incomplete", 0);   /* fx-areafix1: never a cut line again */
            else if (!figure_value(t, "complete")) fail(c, &status, "script_incomplete", 0);
            else if (figure_value(t, "move") && move > 16667) fail(c, &status, "drag_frame_slow", 0);
            else if (full > 393000) fail(c, &status, "full_frame_slow", 0);
        }
    }
    (void)shoot_window(a, c, o.window, c->program, &status);   /* fx-areashots */
    if (!o.reused && close_program(a, c, &o, 8000) && status == AT_PASS) fail(c, &status, "close_failed", 0);
    return status;
}

struct stats { uint64_t frames, composite_ns, present_ns, copies, bytes; };
static int read_stats(struct app *a, struct stats *s)
{
    if (at_call(a, DESK_AT_STATS, 0, 0, 0, 2000) < 0 || a->payload_n < 40) return -EIO;
    const uint8_t *b = (const uint8_t *)a->payload;
    uint64_t v[5];
    for (unsigned k = 0; k < 5; k++) v[k] = (uint64_t)desk_get32(b + k * 8) | (uint64_t)desk_get32(b + k * 8 + 4) << 32;
    s->frames = v[0]; s->composite_ns = v[1]; s->present_ns = v[2]; s->copies = v[3]; s->bytes = v[4];
    return 0;
}
/* Scrolling through du_scroll (ScrollWindowEx): the window glue sends the
 * DESK_SCROLL hint and the desktop moves the pixels it shows. */
static unsigned check_scroll(struct app *a, struct at_check *c)
{
    unsigned status = AT_PASS;
    struct du_widget *w = du_get(&a->ui, ID_SCROLL);
    struct stats before, after;
    if (!w || read_stats(a, &before)) { fail(c, &status, "stats_refused", 0); return status; }
    const unsigned steps = 16;
    for (unsigned k = 0; k < steps && !a->closed; k++) {
        char line[64]; snprintf(line, sizeof(line), "Scroll test line %u", k);
        du_scroll(&a->ui, w->box, 0, -8);
        du_set_text(w, line);
        sleep_ms(a, 40);
    }
    sleep_ms(a, 100);
    if (read_stats(a, &after)) { fail(c, &status, "stats_refused", 0); return status; }
    /* fx-endtask: differences of counters that must not go backwards
     * (at_counter_delta); a backward step is reported, never underflowed. */
    int back = 0;
    uint64_t frames = at_counter_delta(before.frames, after.frames, &back);
    uint64_t spent = at_counter_delta(before.composite_ns, after.composite_ns, &back) + at_counter_delta(before.present_ns, after.present_ns, &back);
    uint64_t per = frames ? spent / frames / 1000u : 0;
    uint64_t copies = at_counter_delta(before.copies, after.copies, &back), bytes = at_counter_delta(before.bytes, after.bytes, &back);
    at_figure_u(c->figures, sizeof(c->figures), "steps", steps);
    at_figure_u(c->figures, sizeof(c->figures), "frames", frames);
    at_figure_u(c->figures, sizeof(c->figures), "frame_us", per);
    at_figure_u(c->figures, sizeof(c->figures), "copies", copies);
    at_figure_u(c->figures, sizeof(c->figures), "bytes", bytes);
    if (back) fail(c, &status, "stats_went_back", 0);
    else if (!frames) fail(c, &status, "no_frames", 0);
    else if (per > 16667) fail(c, &status, "scroll_frame_slow", 0);
    return status;
}

/* Volume and brightness keys through the desktop's consumer-key handler;
 * every change is undone by the opposite key. */
static unsigned check_keys(struct app *a, struct at_check *c)
{
    unsigned status = AT_PASS, ran = 0;
    uint32_t v[7];
    #define KEY(action) (at_call(a, DESK_AT_KEY, (action), 0, 0, 2000))
    #define WORDS() do { for (unsigned k = 0; k < 7; k++) v[k] = a->payload_n >= 28 ? desk_get32((const uint8_t *)a->payload + k * 4) : 0; } while (0)
    int r = KEY(CIUKI_CONSUMER_VOLUME_UP); WORDS();
    if (r == 0 && v[6] == 2) {
        ran++;
        int up = v[3] == (v[0] < 100 ? v[0] + 1 : 100);
        r = KEY(CIUKI_CONSUMER_VOLUME_DOWN); WORDS();
        int down = r == 0 && (v[0] == 100 || v[3] + 1 == v[0] || v[3] == v[0] - 1);
        at_figure_u(c->figures, sizeof(c->figures), "volume", v[3]);
        if (!up || !down) fail(c, &status, "volume_key", 0);
        r = KEY(CIUKI_CONSUMER_MUTE); WORDS();
        int toggled = r == 0 && v[4] != v[1];
        r = KEY(CIUKI_CONSUMER_MUTE); WORDS();
        if (!toggled || r != 0 || v[4] == v[1]) fail(c, &status, "mute_key", 0);
    } else at_figure(c->figures, sizeof(c->figures), "volume", r == 0 ? "no_mixer" : "refused");
    r = KEY(CIUKI_CONSUMER_BRIGHTNESS_DOWN); WORDS();
    if (r == 0 && v[2] != UINT32_MAX && (int32_t)v[2] >= 0) {
        ran++;
        int moved = v[5] != v[2];
        uint32_t first = v[2];
        r = KEY(CIUKI_CONSUMER_BRIGHTNESS_UP); WORDS();   /* undo the step down, or step up from the lowest level */
        if (!moved) { moved = v[5] != v[2]; if (moved) { r = KEY(CIUKI_CONSUMER_BRIGHTNESS_DOWN); WORDS(); } }
        at_figure_u(c->figures, sizeof(c->figures), "brightness", first);
        if (!moved || v[5] != first) fail(c, &status, "brightness_key", 0);
    } else at_figure(c->figures, sizeof(c->figures), "brightness", "not_settable");
    #undef KEY
    #undef WORDS
    if (!ran && status == AT_PASS) { at_set_reason(c, "no_mixer_no_backlight"); return AT_SKIP; }
    return status;
}

/* Chords of decimal key codes as the desktop receives them (PC/AT set 1 with 0x100 for E0-prefixed keys: "347+18" is
 * Win+E; chords separated by spaces), pressed and released through the desktop's own input entry. 0, -EINVAL for a
 * malformed chord, or the refused call's error; *keys counts the key presses. */
static int text_refused;   /* fx-t23verify: the desktop takes no TEXT through INPUT */
static unsigned chord_wakes;   /* fx-areafix item 5: presses the display's wake consumed (figure woke) */
static int send_chords(struct app *a, const char *text, unsigned *keys)
{
    char chords[AT_TEXT_MAX];
    snprintf(chords, sizeof(chords), "%s", text);
    for (char *chord = strtok(chords, " "); chord; chord = strtok(NULL, " ")) {
        uint32_t code[6]; unsigned n = 0;
        for (char *p = chord; *p && n < 6;) {
            char *end; unsigned long v = strtoul(p, &end, 10);
            if (end == p || !v || v > 767) return -EINVAL;
            code[n++] = (uint32_t)v;
            p = *end == '+' ? end + 1 : end;
            if (*end && *end != '+') return -EINVAL;
        }
        for (unsigned k = 0, again = 0; k < n; k++) {
            int r = at_call(a, DESK_AT_INPUT, CIUKI_INPUT_KEY, code[k], 1, 2000);
            if (r < 0) return r;
            /* fx-areafix item 5 (trial boot 197 shell.win_e): the press met a
             * sleeping display, woke it and reached no program, and the
             * desktop released every held key. No key of this chord is held
             * any more, and none is released here: an unmatched Win release
             * would open the Start menu. The chord is pressed again from its
             * first key, at most twice. */
            if (a->payload_n >= 4 && desk_get32((const uint8_t *)a->payload) == DESK_AT_INPUT_CONSUMED) {
                chord_wakes++;
                if (++again > 2) return -EAGAIN;
                sleep_ms(a, 300);
                k = (unsigned)-1;
                continue;
            }
            /* fx-t23verify: the TEXT a keyboard's press is followed by (i8042.c key_emit; model.c at_kernel_text):
             * without it a Win32/Win16 edit got no letters from the self-test. A desktop older than this refuses
             * the TEXT (-EINVAL): it is not sent again in this run. */
            unsigned ch = at_kernel_text(code[k]);
            if (ch && !text_refused && at_call(a, DESK_AT_INPUT, CIUKI_INPUT_TEXT, ch, 0, 2000) == -EINVAL) text_refused = 1;
            (*keys)++; sleep_ms(a, 40);
        }
        for (unsigned k = n; k-- > 0;) { (void)at_call(a, DESK_AT_INPUT, CIUKI_INPUT_KEY, code[k], 0, 2000); sleep_ms(a, 40); }
    }
    return 0;
}

/* A keyboard shortcut through the desktop's input path (arg: chords, see send_chords), then
 * the window of `program` it must open, settled and closed. */
static unsigned check_input(struct app *a, struct at_check *c, uint64_t t0)
{
    unsigned status = AT_PASS, keys = 0;
    take_snapshot(a);
    chord_wakes = 0;
    int sent = send_chords(a, c->arg, &keys);
    if (chord_wakes) at_figure_u(c->figures, sizeof(c->figures), "woke", chord_wakes);
    if (sent == -EINVAL) { fail(c, &status, "bad_chord", 0); return status; }
    if (sent < 0) { fail(c, &status, "input_refused", sent); return status; }
    at_figure_u(c->figures, sizeof(c->figures), "keys", keys);
    struct opened o = {0}; struct winstate s = {0};
    if (wait_window_of(a, 0, c->program, t0, c->bound_ms, &o)) { fail(c, &status, "no_window", 0); return status; }
    c->pid = o.pid;
    char text[16]; snprintf(text, sizeof(text), "%u", (unsigned)o.pid); mark("pid", c->id, text);
    at_figure_u(c->figures, sizeof(c->figures), "open_ms", o.open_ms);
    int e = wait_settled(a, c, o.window, t0, &s);
    if (e == -EDEADLK) fail(c, &status, "not_responding", 0);
    else if (e) fail(c, &status, "not_settled", 0);
    if (e != -ESRCH) (void)shoot_window(a, c, o.window, c->program, &status);   /* fx-areashots */
    if (!o.reused) {
        int closed = close_program(a, c, &o, 8000);
        if (closed && status == AT_PASS) fail(c, &status, closed == -EBUSY ? "process_lingers" : "close_failed", closed);
    }
    return status;
}

/* filesperf4, FM-39: folder changes through the production Files path (arg=/<parent>/<child>, e.g.
 * /WINDOWS/SYSTEM). Files opens on the parent; the child is entered as a user does, by typing its name in the
 * focused list (type-ahead) and pressing Enter (a folder not visited before: a cold read); Alt+Up goes to the
 * parent (a folder the window kept: the cached path) and Alt+Left (Back) returns to the child, now cached. Each
 * step waits for the window title to name the folder and for the window to settle. Files writes one
 * "[files] folder pid=<pid> rows=<n> cached=<0|1> loading_shown=<0|1> click_to_rows_us=<us>" line per change; the
 * check's log predicates bound those lines (cold: 100 ms, cached: one 60 Hz frame, no Loading state). The
 * figures here are the driver's own key-to-title times (polled, so about 25 ms coarse). */
#define FILES_STEP_MS 8000u
#define KEY_ENTER 28u
#define KEY_ALT 56u
#define KEY_UP 328u      /* E0 48 */
#define KEY_LEFT 331u    /* E0 4B */
static int letter_code(char ch)
{
    static const unsigned char letters[26] = {30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44};
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    if (ch >= 'A' && ch <= 'Z') return letters[ch - 'A'];
    if (ch >= '1' && ch <= '9') return 2 + (ch - '1');
    return ch == '0' ? 11 : -1;
}
static int title_names(const char *title, const char *folder)
{
    size_t n = strlen(title), k = strlen(folder);
    return n >= k + 3 && !strcasecmp(title + n - k, folder) && !memcmp(title + n - k - 3, " - ", 3);
}
/* Sends `chords`, then waits (polling the window list) for the Files window `window` to be titled for `folder` and
 * to settle. Returns 0, -ENOENT (the window left), -ETIMEDOUT (the title never named the folder) or the key error. */
static int files_step(struct app *a, struct at_check *c, uint32_t window, const char *chords, const char *folder, const char *figure)
{
    unsigned keys = 0;
    int sent = send_chords(a, chords, &keys);
    if (sent) return sent;
    uint64_t t = du_now();
    char title[DESK_TITLE_MAX + 1] = "";
    for (;;) {
        if (windows(a) > 0) {
            int row = find_window(a, window);
            if (row < 0) return -ENOENT;
            snprintf(title, sizeof(title), "%s", a->rows[row].title);
            if (title_names(title, folder)) break;
        }
        if (elapsed_ms(t) >= FILES_STEP_MS || a->closed) {
            /* fx-areafix1: say what the window showed and whether its loop ran (the trial's
             * no_navigation: Files was not answering for 15 s and then opened another folder). */
            struct winstate s = {0};
            at_figure(c->figures, sizeof(c->figures), "title", title);
            if (!window_state(a, window, &s) && ((s.flags & DESK_AT_WINDOW_UNRESPONSIVE) || s.ping_ms >= SETTLE_PING_MS)) {
                at_figure_u(c->figures, sizeof(c->figures), "ping_wait_ms", s.ping_ms);
                return -EDEADLK;
            }
            return -ETIMEDOUT;
        }
        sleep_ms(a, 25);
    }
    at_figure_u(c->figures, sizeof(c->figures), figure, elapsed_ms(t));
    struct winstate s = {0};
    int e = wait_settled(a, c, window, du_now(), &s);
    return e == -ESRCH ? -ENOENT : e;
}
static unsigned check_files(struct app *a, struct at_check *c, uint64_t t0)
{
    unsigned status = AT_PASS;
    char parent_path[AT_TEXT_MAX], child[AT_TEXT_MAX];
    const char *slash = strrchr(c->arg, '/');
    if (!slash || slash == c->arg || !slash[1]) { fail(c, &status, "bad_arg", 0); return status; }
    snprintf(parent_path, sizeof(parent_path), "%.*s", (int)(slash - c->arg), c->arg);
    snprintf(child, sizeof(child), "%s", slash + 1);
    const char *parent = strrchr(parent_path, '/') + 1;
    if (!*parent || !strcmp(child, parent)) { fail(c, &status, "bad_arg", 0); return status; }
    /* The child's type-ahead chords, then Enter. */
    char enter[AT_TEXT_MAX + 8]; size_t used = 0;
    for (const char *p = child; *p; p++) {
        int code = letter_code(*p);
        if (code < 0 || used + 6 >= sizeof(enter)) { fail(c, &status, "bad_arg", 0); return status; }
        used += (size_t)snprintf(enter + used, sizeof(enter) - used, "%d ", code);
    }
    snprintf(enter + used, sizeof(enter) - used, "%u", KEY_ENTER);
    char up[32], back[32];
    snprintf(up, sizeof(up), "%u+%u", KEY_ALT, KEY_UP);
    snprintf(back, sizeof(back), "%u+%u", KEY_ALT, KEY_LEFT);
    take_snapshot(a);
    int pid = launch(a, "files", parent_path);
    at_figure_u(c->figures, sizeof(c->figures), "launch_ms", elapsed_ms(t0));
    if (pid < 0) { fail(c, &status, "launch_refused", pid); return status; }
    struct opened o = {0};
    if (wait_window(a, (uint32_t)pid, t0, c->bound_ms, &o)) { fail(c, &status, "no_window", 0); return status; }
    c->pid = o.pid;
    char text[16]; snprintf(text, sizeof(text), "%u", (unsigned)o.pid); mark("pid", c->id, text);
    at_figure_u(c->figures, sizeof(c->figures), "open_ms", o.open_ms);
    at_figure(c->figures, sizeof(c->figures), "folder", child);
    if (o.reused) { at_set_reason(c, "files_window_reused"); return AT_SKIP; }   /* never drive a window someone else is using */
    struct winstate s = {0};
    int e = wait_settled(a, c, o.window, t0, &s);
    if (e == -EDEADLK) fail(c, &status, "not_responding", 0);
    else if (e) fail(c, &status, "not_settled", 0);
    static const char *const step_name[3] = {"enter_ms", "up_ms", "back_ms"};
    for (unsigned step = 0; status == AT_PASS && step < 3; step++) {
        e = files_step(a, c, o.window, step == 0 ? enter : step == 1 ? up : back, step == 1 ? parent : child, step_name[step]);
        if (e == -EINVAL) fail(c, &status, "bad_chord", 0);
        else if (e == -ENOENT) fail(c, &status, "window_gone", 0);
        else if (e == -ETIMEDOUT) fail(c, &status, step == 0 ? "no_navigation" : "wrong_folder", 0);
        else if (e == -EDEADLK) fail(c, &status, "not_responding", 0);
        else if (e) fail(c, &status, "input_refused", e);
    }
    (void)shoot_window(a, c, o.window, c->program, &status);   /* fx-areashots: after the three folder changes */
    int closed = close_program(a, c, &o, 8000);
    if (closed && status == AT_PASS) fail(c, &status, closed == -EBUSY ? "process_lingers" : "close_failed", closed);
    return status;
}

struct census { unsigned usb, sound; };
static void device_census(struct census *k)
{
    static struct ciuki_devices_info info;
    memset(k, 0, sizeof(*k));
    info.version = CIUKI_DEVICES_VERSION; info.size = sizeof(info);
    if (ciuki_devices(&info)) return;
    for (unsigned i = 0; i < info.count && i < CIUKI_DEVICES_MAX; i++) {
        const struct ciuki_device_record *d = &info.devices[i];
        if (d->state != CIUKI_DEVICE_READY) continue;
        if (d->bus_type == CIUKI_BUS_USB) k->usb++;
        if (d->class_id == CIUKI_DEVICE_SOUND) k->sound++;
    }
}
/* Stand by from the Shut Down dialog's path; resume is the machine's wake
 * (key, lid or power button: no timed wake is implemented). USB devices and
 * the sound device must be back after resume. Runs only when the request
 * says standby=1, because someone must wake the machine. */
static unsigned check_standby(struct app *a, struct at_check *c, uint64_t t0)
{
    if (!a->request.standby) { at_set_reason(c, "standby_not_requested"); return AT_SKIP; }
    unsigned status = AT_PASS;
    struct census before, after;
    struct ciuki_power_events e0, e1;
    memset(&e0, 0, sizeof(e0)); memset(&e1, 0, sizeof(e1));
    device_census(&before);
    if (ciuki_power_events(&e0)) { fail(c, &status, "power_events", errno); return status; }
    int r = at_call(a, DESK_AT_STANDBY, 0, 0, 0, 3000);
    if (r == -ENOTSUP) { at_set_reason(c, "cannot_stand_by"); return AT_SKIP; }
    if (r < 0) { fail(c, &status, "standby_refused", r); return status; }
    while (elapsed_ms(t0) < c->bound_ms && !a->closed) {
        if (!ciuki_power_events(&e1) && e1.resumes > e0.resumes) break;
        sleep_ms(a, 500);
    }
    if (e1.resumes <= e0.resumes) { fail(c, &status, "no_resume", 0); return status; }
    at_figure_u(c->figures, sizeof(c->figures), "resume_ms", elapsed_ms(t0));
    sleep_ms(a, 5000);   /* devices settle after the resume transaction */
    device_census(&after);
    at_figure_u(c->figures, sizeof(c->figures), "usb_before", before.usb);
    at_figure_u(c->figures, sizeof(c->figures), "usb_after", after.usb);
    at_figure_u(c->figures, sizeof(c->figures), "sound_before", before.sound);
    at_figure_u(c->figures, sizeof(c->figures), "sound_after", after.sound);
    if (after.usb < before.usb) fail(c, &status, "usb_lost", 0);
    else if (after.sound < before.sound) fail(c, &status, "audio_lost", 0);
    return status;
}

static int read_text(const char *path, char **out, size_t *length);
#include "games.inc"   /* fx-gamecheck */
#include "ui.inc"      /* fx-rtfm: scripted user sessions (kind ui) */
#include "desk.inc"    /* fx-t23verify: the desktop shell driven by keys (kind desk) */

static void run_check(struct app *a, struct at_check *c)
{
    char text[96];
    snprintf(text, sizeof(text), "%s (%s)", c->id, at_kind_name(c->kind));
    status(a, ID_STATUS, text);
    write_report(a, c->id);
    char extra[24]; snprintf(extra, sizeof(extra), "run=%s", a->run);
    mark("begin", c->id, extra);
    uint64_t t0 = du_now();
    unsigned s;
    c->figures[0] = 0; c->reason[0] = 0;
    shots_check_begin();
    switch (c->kind) {
    case AT_KIND_PROGRAM: case AT_KIND_GL: case AT_KIND_WIN32: case AT_KIND_DOS: s = check_launch(a, c, t0); break;
    case AT_KIND_INSTALLER: s = check_installer(a, c, t0); break;
    case AT_KIND_MENU: s = check_menu(a, c); break;
    case AT_KIND_FRAMES: s = check_frames(a, c, t0); break;
    case AT_KIND_SCROLL: s = check_scroll(a, c); break;
    case AT_KIND_KEYS: s = check_keys(a, c); break;
    case AT_KIND_STANDBY: s = check_standby(a, c, t0); break;
    case AT_KIND_INPUT: s = check_input(a, c, t0); break;
    case AT_KIND_FILES: s = check_files(a, c, t0); break;
    case AT_KIND_GAME: s = check_game(a, c, t0); break;
    case AT_KIND_UI: s = check_ui(a, c, t0); break;
    case AT_KIND_DESK: s = check_desk(a, c, t0); break;
    default: s = AT_SKIP; at_set_reason(c, "unknown_kind"); break;
    }
    shots_check_figures(c);   /* fx-areashots: the check's own time excludes the shots' */
    at_check_finish(c, s, elapsed_ms(t0) > shots.spent_ms ? elapsed_ms(t0) - (unsigned)shots.spent_ms : 0);
    /* Window/process disappearance precedes the desktop's closing motion.
     * Keep the existing repaint grace inside the log slice, so its close
     * record is judged with the check that caused it. Timing figures above
     * still end at the same point; no delay or threshold is added. */
    sleep_ms(a, 300);
    mark("end", c->id, extra);
}

static int read_text(const char *path, char **out, size_t *length)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    struct stat st;
    if (fstat(fd, &st) || st.st_size <= 0 || st.st_size > 1024 * 1024) { close(fd); return -EFBIG; }
    char *b = malloc((size_t)st.st_size + 1);
    if (!b) { close(fd); return -ENOMEM; }
    size_t done = 0;
    while (done < (size_t)st.st_size) { ssize_t n = read(fd, b + done, (size_t)st.st_size - done); if (n <= 0) break; done += (size_t)n; }
    close(fd);
    b[done] = 0; *out = b; *length = done;
    return 0;
}

int main(int argc, char **argv)
{
    struct app *a = &app;
    char *rest[16]; int count = 0;
    /* the request the desktop honoured arrives on argv (areatest_desk.c); a
     * launch without it is refused below, and the desktop refuses the
     * AREATEST queries of any program it did not start for a request */
    int have_request = at_request_from_args(&a->request, argc > 16 ? 16 : argc, argv, rest, &count) == 0;
    int channel, test; const char *path;
    if (acc_args(count, rest, "areatest", &channel, &test, &path) || path || test) return 2;
    a->self = (uint32_t)getpid();
    a->m = calloc(1, sizeof(*a->m));
    if (!a->m) return 1;
    if (du_window_open(&a->window, &a->ui, channel, WIN_W, WIN_H, _("CiukiOS Area Self-Test"))) return 1;
    a->window.user = a; a->window.message = on_message; a->window.close_request = close_request;
    du_add(&a->ui, DU_LABEL, ID_TITLE, (struct du_rect){12, 10, WIN_W - 24, 18}, _("Checking every area of CiukiOS. Please do not use the computer."));
    du_add(&a->ui, DU_LABEL, ID_STATUS, (struct du_rect){12, 40, WIN_W - 24, 18}, _("Starting..."));
    du_add(&a->ui, DU_LABEL, ID_COUNTS, (struct du_rect){12, 66, WIN_W - 24, 18}, "");
    du_add(&a->ui, DU_LABEL, ID_SCROLL, (struct du_rect){12, 100, WIN_W - 24, 80}, "");
    int exit_code = 0;
    /* the request this desktop honoured, and the manifest */
    char *text = NULL; size_t length = 0; char error[96];
    int e;
    if (!have_request) {
        status(a, ID_STATUS, _("No self-test request for this run."));
        exit_code = 2; goto out;
    }
    e = read_text(AT_MANIFEST_PATH, &text, &length);
    if (e || at_manifest_parse(a->m, text, length, error, sizeof(error))) {
        char line[128]; snprintf(line, sizeof(line), _("Manifest unreadable: %s"), e ? strerror(-e) : error);
        status(a, ID_STATUS, line); free(text); exit_code = 3; goto out;
    }
    free(text); text = NULL;
    if (at_call(a, DESK_AT_STATS, 0, 0, 0, 3000) < 0) {
        status(a, ID_STATUS, _("The desktop did not start this program for a self-test request."));
        exit_code = 2; goto out;
    }
    struct utsname u;
    snprintf(a->build, sizeof(a->build), "%s", uname(&u) == 0 ? u.release : "-");
    a->started_ns = du_now(); a->started_unix = (uint64_t)time(NULL);
    snprintf(a->run, sizeof(a->run), "%08x", (unsigned)(at_fnv1a(&a->started_ns, sizeof(a->started_ns), AT_FNV_SEED) ^ (uint32_t)a->started_unix));
    at_manifest_filter(a->m, a->request.only);
    /* KERNEL and (fx-animfluid) LOGON and SESSION checks are evaluated from
     * the system logs by ciuki-areatest report, not run by the driver. */
    for (unsigned i = 0; i < a->m->check_count; i++)
        if (a->m->checks[i].kind == AT_KIND_KERNEL || a->m->checks[i].kind == AT_KIND_LOGON || a->m->checks[i].kind == AT_KIND_SESSION)
            a->m->checks[i].status = AT_KERNEL;
    char started[64]; snprintf(started, sizeof(started), "request=%s", a->request.id);
    mark("start", a->run, started);
    (void)unlink(AT_SHOT_REQUEST_PATH); (void)unlink(AT_SHOT_ACK_PATH);   /* fx-areashots: no stale request or ack */
    shots.serial = at_fnv1a(a->run, strlen(a->run), AT_FNV_SEED) >> 1;
    /* A capture armed from SSH tags only its own run. The ordinary check
     * loop issues no extra per-check requests when tracing is disabled. */
    if (!at_call(a,DESK_AT_OBSERVE,10,UINT32_MAX,0,3000) && a->payload_n==4)
        a->animation_trace=desk_get32((const uint8_t *)a->payload)!=0;
    for (unsigned i = 0; i < a->m->check_count && !a->closed; i++) {
        struct at_check *c = &a->m->checks[i];
        if (c->kind == AT_KIND_KERNEL || c->kind == AT_KIND_LOGON || c->kind == AT_KIND_SESSION || c->status == AT_SKIP) continue;
        if (a->animation_trace) (void)at_call(a,DESK_AT_OBSERVE,11,at_fnv1a(c->id,strlen(c->id),AT_FNV_SEED),0,3000);
        run_check(a, c);
        if (a->closed) at_manifest_abort(a->m, c->id, a->stop ? a->stop : "stopped");   /* fx-areafix item 4 */
        if (a->animation_trace) (void)at_call(a,DESK_AT_OBSERVE,11,at_fnv1a(c->id,strlen(c->id),AT_FNV_SEED),1,3000);
        struct at_counts k; at_counts(a->m, &k);
        char line[96]; snprintf(line, sizeof(line), _("%u passed, %u failed, %u skipped"), k.checks[AT_PASS], k.checks[AT_FAIL], k.checks[AT_SKIP]);
        status(a, ID_COUNTS, line);
    }
    write_report(a, NULL);
    char finish[24 + AT_ID_MAX + AT_REASON_MAX];
    if (a->m->aborted) snprintf(finish, sizeof(finish), "aborted=1,by=%s,reason=%s", a->m->aborted_by, a->m->abort_reason);
    else snprintf(finish, sizeof(finish), "%s", a->closed ? "aborted=1" : "aborted=0");
    mark("finish", a->run, finish);
    status(a, ID_STATUS, a->closed ? _("Stopped.") : _("Done. The report is in My Documents\\SelfTest\\AREATEST.LOG."));
    if (!a->closed) sleep_ms(a, 3000);
out:
    if (exit_code && !a->closed) sleep_ms(a, 5000);
    du_window_destroy(&a->window);
    free(a->m);
    return exit_code;
}
