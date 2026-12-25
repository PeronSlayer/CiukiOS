/* fx-area-selftest: the desktop's part of the area self-test
 * (areatest_desk.h, docs/design/area-selftest.md).
 *
 * Why a request file: the SSH session runs under the administrator's
 * sessionless remote credential (ciukios-update.md D2) and the kernel only
 * connects the console session's own processes to its desktop
 * (proc/win32/service.c reconnect_desktop), so a remote command cannot drive
 * the desktop. The lead's ciuki-areatest writes /System/Settings/areatest.req
 * (PROGRAM class: administrators write, everyone reads); this desktop, only
 * when trial.cfg enables the SSH service, starts /Programs/areatest for each
 * fresh request, and that one client (`selftest`) gets Task Manager's window
 * requests plus the AREATEST queries below. Nothing here runs on a machine
 * without `ssh=1`.
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "areatest_desk.h"
extern unsigned desk_area_fault_pending(void) __attribute__((weak));
#include "selftest_frames.h"
#include "clipboard.h"
#pragma weak desk_clip_observe
#include "../areatest/model.h"
#include "../areatest/pointer.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../sdk/private/machine_folders.h" /* fx-folderids */

/* The MENU rows carry shell.h's action and flag numbers; the census of the
 * driver and the host test (apps/areatest/model.h AT_MENU_*) relies on these. */
_Static_assert(SH_ACT_SUBMENU == AT_MENU_ACT_SUBMENU && SH_ITEM_SEPARATOR == AT_MENU_ITEM_SEPARATOR && SH_ITEM_DISABLED == AT_MENU_ITEM_DISABLED && SH_MENU_DOCUMENTS == AT_MENU_KIND_DOCUMENTS, "AREATEST MENU numbers"); /* l10n-ignore: build check */
_Static_assert(DESK_HANG_NOT_RESPONDING == (int)DESK_AT_HANG_NOT_RESPONDING && DESK_HANG_DOS == (int)DESK_AT_HANG_DOS && DESK_AT_HANG_NOT_RESPONDING == 1u &&
               DESK_AT_HANG_DOS == 2u && DESK_AT_END_TASK_BYTES == AT_DIALOG_WORDS * 4u && DESK_AT_WINDOW_FOCUSED == AT_DIALOG_FOCUSED, "AREATEST END_TASK_DIALOG"); /* l10n-ignore: build check */
#define POLL_NS 2000000000ull
static struct {
    int checked, enabled, claim;
    uint64_t next_ns;
    /* fx-sshchk item 6: the durable run record (model.h AT_RUN_PATH), loaded
     * once per desktop instance; `mine` while the run it names was started by
     * this instance, `cancel_ns` when a cancel for it was honoured. */
    int loaded, mine;
    uint32_t deferred_pid;
    const char *deferred_reason;
    char deferred_id[16];
    struct at_run run;
    struct at_request pending;
    uint64_t cancel_ns, launch_ns;
    int frames_client;
    uint32_t frames_serial, frames_pid;
} watch = {.frames_client = -1};

static ssize_t read_small(const char *path, char *buffer, size_t cap)
{
    char spelled[160]; /* fx-folderids: trial.cfg, areatest.req/.cancel by folder ID */
    int fd = open(ciuki_settings_path(path, spelled, sizeof(spelled)), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t done = 0;
    while (done + 1 < cap) {
        ssize_t n = read(fd, buffer + done, cap - 1 - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += (size_t)n;
    }
    close(fd);
    buffer[done] = 0;
    return (ssize_t)done;
}

/* Writes the run record durably (temporary file, fsync, rename): 0 or -errno.
 * A request is started only after its record is on disk, so a restart or a
 * crash right after the launch never starts it again. */
static int run_store(const struct at_run *r)
{
    char text[AT_LINE_MAX];
    size_t n = at_run_format(text, sizeof(text), r);
    if (!n) return -EINVAL;
    (void)mkdir(AT_REPORT_DIR, 0777);
    int fd = open(AT_RUN_PATH ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return -errno;
    size_t done = 0; int e = 0;
    while (done < n) {
        ssize_t w = write(fd, text + done, n - done);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { e = w < 0 ? -errno : -EIO; break; }
        done += (size_t)w;
    }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e && rename(AT_RUN_PATH ".tmp", AT_RUN_PATH)) e = -errno;
    if (e) (void)unlink(AT_RUN_PATH ".tmp");
    return e;
}
static int pid_alive(uint32_t pid) { return pid && (!kill((pid_t)pid, 0) || errno != ESRCH); }
#define LAUNCH_WAIT_NS 60000000000ull   /* a queued launch (PID 0) has this long to connect */
/* Whether this desktop's driver still runs. A queued launch returns PID 0;
 * its PID is the `selftest` client's once it connects. */
static int driver_alive(struct desktop *d)
{
    if (!watch.mine || watch.run.state != AT_RUN_RUNNING) return 0;
    for (int i = 0; !watch.run.pid && i < DESK_CLIENTS; i++)
        if (d->clients[i].channel >= 0 && d->clients[i].selftest && d->clients[i].pid) watch.run.pid = d->clients[i].pid;
    if (watch.run.pid) return pid_alive(watch.run.pid);
    return d->now_ns - watch.launch_ns < LAUNCH_WAIT_NS;
}
static void run_set(unsigned state, uint64_t now)
{
    watch.run.state = state; watch.run.changed = now;
    int e = run_store(&watch.run);
    fprintf(stderr, "[desktop] areatest run id=%s state=%s pid=%u store=%d\n", watch.run.id, at_run_state_name(state), (unsigned)watch.run.pid, e);
}
/* The driver of the running request: ask its window to close (the driver stops
 * after the current step and writes its report), terminate it after the grace. */
static void run_cancel(struct desktop *d, uint64_t now)
{
    if (!watch.cancel_ns) {
        watch.cancel_ns = d->now_ns ? d->now_ns : 1;
        for (int i = 0; i < DESK_CLIENTS; i++)
            if (d->clients[i].channel >= 0 && d->clients[i].selftest && d->clients[i].window) desk_request_close(d, i);
        fprintf(stderr, "[desktop] areatest cancel id=%s pid=%u\n", watch.run.id, (unsigned)watch.run.pid);
        return;
    }
    if (watch.run.pid && d->now_ns - watch.cancel_ns >= (uint64_t)AT_CANCEL_GRACE_S * 1000000000ull && kill((pid_t)watch.run.pid, SIGTERM) == 0)
        fprintf(stderr, "[desktop] areatest cancel id=%s terminated after %u s\n", watch.run.id, AT_CANCEL_GRACE_S);
    (void)now;
}

/* fx-areafix item 2: the origin of a client. A Win32 transport accepted
 * before its launcher recorded the PID kept DESK_LAUNCH_SHELL (trial boot
 * 197); the live record says what started it, as desk_areatest_interrupted
 * already asked for the exclusive PID. */
static unsigned client_origin(const struct desktop *d, const struct desk_client *c)
{
    if (c->launch_origin==DESK_LAUNCH_SHELL && c->w32_client && c->pid && d->launch_pid_origin)
        return d->launch_pid_origin((struct desktop *)d,c->pid);
    return c->launch_origin;
}
/* 1 when the area self-test launched PID (a client's stored origin or the
 * launcher's record). */
static int selftest_pid(const struct desktop *d, uint32_t pid)
{
    if (!pid) return 0;
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (c->channel>=0 && !c->internal && c->pid==pid && client_origin(d,c)==DESK_LAUNCH_SELFTEST) return 1;
    }
    return d->launch_pid_origin && d->launch_pid_origin((struct desktop *)d,pid)==DESK_LAUNCH_SELFTEST;
}
const char *desk_areatest_busy(const struct desktop *d, uint32_t *pid)
{
    *pid=desk_fg_exclusive_pid(d);
    if (d->v3_lease_state) return "display-lease";
    if (d->sh.lowres.memory.fullscreen) return "dos-fullscreen";
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (c->channel<0 || c->internal || c->selftest || !c->pid) continue;
        /* Launch provenance is retained on anchors, including while a game
         * is minimized. A 3D/session client is a game candidate without
         * guessing from its title or a list of private executable names. */
        unsigned origin=client_origin(d,c);
        int user_origin=origin!=DESK_LAUNCH_SELFTEST && origin!=DESK_LAUNCH_SCHEDULE &&
            origin!=DESK_LAUNCH_STARTUP && origin!=DESK_LAUNCH_LOGON;
        /* w32_client also marks native clients accepted through the broker.
         * Their authenticated catalog identity must not turn Files or a
         * resident accessory into an unidentified external game. */
        int external=c->w32_client && !c->application[0];
        int started=user_origin && (c->fg_grant_ns || external || c->dosbox || origin==DESK_LAUNCH_GAME ||
            (d->launch_pid_granted && d->launch_pid_granted((struct desktop *)d,c->pid)));
        int native_game=!strcmp(c->application,"solitaire") || !strcmp(c->application,"freecell") ||
            !strcmp(c->application,"mines") || !strcmp(c->application,"hearts");
        if (started && (origin==DESK_LAUNCH_GAME || native_game ||
            c->dosbox || external || c->gpu_state || c->v3_lease_wanted)) {
            *pid=c->pid; return "user-session";
        }
    }
    *pid=0; return NULL;
}
/* The reason the self-test must stop driving the desktop (NULL: it may),
 * and the PID behind it. */
static const char *interrupted_by(const struct desktop *d, uint32_t *pid)
{
    *pid=0;
    const char *reason=desk_areatest_busy(d,pid);
    if (!reason) return NULL;
    /* A running battery may switch its own fullscreen fixture. It must
     * stop driving the shell as soon as the user starts a separate game. */
    if (*pid && desk_fg_exclusive_pid(d)==*pid && selftest_pid(d,*pid)) return NULL;
    return reason;
}
int desk_areatest_interrupted(const struct desktop *d)
{
    uint32_t pid=0;
    return interrupted_by(d,&pid)!=NULL;
}
/* fx-areafix item 2: every refusal says why ("[desktop] areatest refused
 * what=<request> reason=<r> pid=<p> origin=<o> target=<t>"). The driver
 * polls, so the same refusal repeated is counted and reported once with the
 * next different line or admission (repeated=N). */
static struct { char what[24]; const char *reason; uint32_t pid, target, repeated; } refusal;
static void refusal_flush(void)
{
    if (refusal.repeated) fprintf(stderr, "[desktop] areatest refused what=%s reason=%s pid=%u target=%u repeated=%u\n",
                                  refusal.what, refusal.reason, (unsigned)refusal.pid, (unsigned)refusal.target, (unsigned)refusal.repeated);
    refusal.repeated = 0;
}
static void refusal_log(const struct desktop *d, const char *what, const char *reason, uint32_t pid, uint32_t target)
{
    if (refusal.reason == reason && refusal.pid == pid && refusal.target == target && !strcmp(refusal.what, what)) { refusal.repeated++; return; }
    refusal_flush();
    unsigned origin = DESK_LAUNCH_SHELL; int pending = 0;
    for (int i = 0; i < DESK_CLIENTS; i++)
        if (d->clients[i].channel >= 0 && !d->clients[i].internal && pid && d->clients[i].pid == pid) {
            origin = client_origin(d, &d->clients[i]); pending = d->clients[i].launch_origin_pending; break;
        }
    fprintf(stderr, "[desktop] areatest refused what=%s reason=%s pid=%u origin=%u pending=%d target=%u\n",
            what, reason, (unsigned)pid, origin, pending, (unsigned)target);
    snprintf(refusal.what, sizeof(refusal.what), "%s", what);
    refusal.reason = reason; refusal.pid = pid; refusal.target = target;
}
int desk_areatest_admit(struct desktop *d, const char *what, uint32_t target, int cleanup)
{
    uint32_t pid = 0;
    const char *reason = interrupted_by(d, &pid);
    /* fx-areafix item 2: the self-test may still end and release what it
     * started itself (End Task or terminate of its own process, a key or
     * button release, a read-only query of its own window): a refusal there
     * left its fixture running and stopped the whole run (ui.inc). */
    if (reason && cleanup) reason = NULL;
    if (!reason) { refusal_flush(); return 0; }
    refusal_log(d, what, reason, pid, target);
    return -EBUSY;
}
int desk_areatest_selftest_pid(const struct desktop *d, uint32_t pid) { return selftest_pid(d, pid); }
int desk_areatest_active(const struct desktop *d)
{
    if (watch.mine && watch.run.state == AT_RUN_RUNNING) return 1;
    for (int i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].channel >= 0 && d->clients[i].selftest && d->clients[i].pid) return 1;
    return 0;
}
static int areatest_defer(struct desktop *d, const struct at_request *q)
{
    uint32_t pid=0;
    const char *reason=desk_areatest_busy(d,&pid);
    if (!reason) { watch.deferred_reason=NULL; watch.deferred_id[0]=0; return 0; }
    if (watch.deferred_reason!=reason || watch.deferred_pid!=pid || strcmp(watch.deferred_id,q->id)) {
        fprintf(stderr,"[desktop] areatest request id=%s deferred reason=%s pid=%u\n",q->id,reason,pid);
        watch.deferred_reason=reason; watch.deferred_pid=pid;
        snprintf(watch.deferred_id,sizeof(watch.deferred_id),"%s",q->id);
    }
    return 1;
}
void desk_areatest_poll(struct desktop *d)
{
    if (!watch.checked) {
        char trial[1024];
        ssize_t n = read_small("/System/Settings/trial.cfg", trial, sizeof(trial));
        watch.checked = 1;
        watch.enabled = n > 0 && at_trial_ssh_enabled(trial, (size_t)n);
        if (watch.enabled) fprintf(stderr, "[desktop] areatest watcher armed (trial.cfg ssh=1)\n");
    }
    if (!watch.enabled || d->now_ns < watch.next_ns) return;
    watch.next_ns = d->now_ns + POLL_NS;
    uint64_t now = (uint64_t)time(NULL);
    char request[AT_LINE_MAX], trial[1024], text[AT_LINE_MAX], cancel[16] = "";
    if (!watch.loaded) {
        /* fx-sshchk item 6: the record survives this desktop; a run an earlier
         * instance started has lost its desktop (restart, crash, reboot) */
        ssize_t k = read_small(AT_RUN_PATH, text, sizeof(text));
        if (k <= 0 || at_run_parse(&watch.run, text, (size_t)k)) memset(&watch.run, 0, sizeof(watch.run));
        watch.loaded = 1;
        if (at_run_adopt(&watch.run, now)) run_set(AT_RUN_INTERRUPTED, now);
    }
    ssize_t c = read_small(AT_CANCEL_PATH, text, sizeof(text));
    if (c <= 0 || at_cancel_parse(text, (size_t)c, cancel)) cancel[0] = 0;
    if (watch.mine && watch.run.state == AT_RUN_RUNNING) {
        if (!driver_alive(d)) { run_set(watch.cancel_ns ? AT_RUN_CANCELLED : AT_RUN_ENDED, now); watch.mine = 0; watch.cancel_ns = 0; }
        else if (cancel[0] && !strcmp(cancel, watch.run.id)) run_cancel(d, now);
    }
    ssize_t r = read_small(AT_REQUEST_PATH, request, sizeof(request));
    ssize_t t = read_small("/System/Settings/trial.cfg", trial, sizeof(trial));
    if (r<=0) { memset(&watch.pending,0,sizeof(watch.pending)); return; }
    if (t<=0) return;
    struct at_request q;
    int action = at_watch_decide_pending(&watch.pending,&watch.run, driver_alive(d), trial, (size_t)t, request, (size_t)r, cancel, now, &q);
    if (action == AT_WATCH_IDLE) return;
    if (action == AT_WATCH_REFUSE) {
        memset(&watch.pending,0,sizeof(watch.pending));
        /* one run at a time: the running one stays, the new one is consumed
         * as refused and ciuki-areatest reports it with the running id */
        snprintf(watch.run.refused, sizeof(watch.run.refused), "%s", q.id);
        watch.run.refused_time = now;
        int e = run_store(&watch.run);
        fprintf(stderr, "[desktop] areatest request id=%s refused running=%s store=%d\n", q.id, watch.run.id, e);
        return;
    }
    /* Do not consume the durable ID: cancellation still works, and the same
     * request is reconsidered when the user's session has ended. */
    if (action==AT_WATCH_LAUNCH && areatest_defer(d,&q)) { watch.pending=q; return; }
    memset(&watch.pending,0,sizeof(watch.pending));
    struct at_run next;
    memset(&next, 0, sizeof(next));
    snprintf(next.id, sizeof(next.id), "%s", q.id);
    next.started = next.changed = now;
    snprintf(next.refused, sizeof(next.refused), "%s", watch.run.refused);
    next.refused_time = watch.run.refused_time;
    next.state = action == AT_WATCH_CANCEL ? AT_RUN_CANCELLED : AT_RUN_RUNNING;
    int e = run_store(&next);
    if (e) {   /* not recorded, not started: a request runs at most once */
        fprintf(stderr, "[desktop] areatest request id=%s not started: run record %s: %d\n", q.id, AT_RUN_PATH, e);
        return;
    }
    watch.run = next; watch.mine = 0; watch.cancel_ns = 0;
    if (action == AT_WATCH_CANCEL) { fprintf(stderr, "[desktop] areatest request id=%s cancelled before start\n", q.id); return; }
    int pid = desk_areatest_start(d, &q);
    fprintf(stderr, "[desktop] areatest request id=%s only=%s standby=%d launch=%d\n", q.id, q.only[0] ? q.only : "-", q.standby, pid);
    if (pid < 0) { run_set(AT_RUN_FAILED, now); return; }
    watch.run.pid = (uint32_t)pid; watch.mine = 1; watch.launch_ns = d->now_ns;
    run_set(AT_RUN_RUNNING, now);
    (void)desk_saver_display_required(d);   /* fx-areafix item 1: a run found the monitor off (trial boot 197) */
}

/* Starts /Programs/areatest for a request this desktop honours and hands it
 * the whole request on argv. desk_task_launch's single `argument` is dropped
 * for a program that takes neither a file nor a page (desktop.c
 * launch_prepare), so the vector launcher carries it. */
int desk_areatest_start(struct desktop *d, const struct at_request *q)
{
    if (areatest_defer(d,q)) return -EBUSY;
    char words[AT_REQUEST_ARGC][AT_TEXT_MAX + 16];
    const char *args[AT_REQUEST_ARGC];
    if (at_request_args(q, &words[0][0], sizeof(words[0]), AT_REQUEST_ARGC) != AT_REQUEST_ARGC) return -EINVAL;
    for (unsigned i = 0; i < AT_REQUEST_ARGC; i++) args[i] = words[i];
    d->launch_request.origin=DESK_LAUNCH_SELFTEST;
    watch.claim = 1;
    int pid = desk_task_launch_args(d, "areatest", args, AT_REQUEST_ARGC);
    if (pid < 0) watch.claim = 0;
    return pid;
}

int desk_areatest_claim(const char *program)
{
    if (!program || strcmp(program, "areatest") || !watch.claim) return 0;
    watch.claim = 0;
    return 1;
}

int desk_areatest_launch(struct desktop *d, const char *program, const char *argument)
{
    if (d->power.state) return -EBUSY;
    if (desk_areatest_admit(d, "launch", 0, 0)) return -EBUSY;
    (void)desk_saver_display_required(d);
    d->launch_request.origin=DESK_LAUNCH_SELFTEST;
    if (!strcmp(program, "shell-open")) return d->open_path ? d->open_path(d, argument) : -ENOSYS;
    if (!argument || !argument[0]) return desk_task_launch(d, program, NULL);
    if (!strchr(argument, ' ')) return desk_task_launch(d, program, argument);
    static char words[DESK_ARG_MAX + 1];
    const char *args[CIUKI_ARGV_MAX];
    unsigned count = 0;
    snprintf(words, sizeof(words), "%s", argument);
    for (char *p = words; *p && count < CIUKI_ARGV_MAX;) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        args[count++] = p;
        while (*p && *p != ' ') p++;
    }
    return count ? desk_task_launch_args(d, program, (const char *const *)args, count) : desk_task_launch(d, program, NULL);
}

/* Milliseconds from `at` to the service turn's clock; UINT32_MAX for none.
 * A frame stamped by the live clock after this turn began is 0 ms old. */
static uint32_t since_ms(const struct desktop *d, uint64_t at)
{
    if (!at) return UINT32_MAX;
    if (d->now_ns < at) return 0;
    uint64_t ms = (d->now_ns - at) / 1000000ull;
    return ms >= UINT32_MAX ? UINT32_MAX - 1 : (uint32_t)ms;
}
static void reply(struct desktop *d, int i, uint32_t serial, uint32_t op, int32_t result, const void *payload, size_t n)
{
    struct ciuki_message m;
    if (n > DESK_AT_PAYLOAD_MAX) n = DESK_AT_PAYLOAD_MAX;
    desk_message(&m, DESK_AREATEST_RESULT, (unsigned)(20 + n));
    m.data[0] = DESK_SHELL_VERSION;
    desk_put32(m.data + 4, serial); desk_put32(m.data + 8, op);
    desk_put32(m.data + 12, (uint32_t)result); desk_put32(m.data + 16, (uint32_t)n);
    if (n) memcpy(m.data + 20, payload, n);
    desk_queue(d, i, &m);
}
static void put64(uint8_t *p, uint64_t v) { desk_put32(p, (uint32_t)v); desk_put32(p + 4, (uint32_t)(v >> 32)); }
/* fx-areafix2 item 1: whether window j belongs with window k: the same
 * process (its other windows, dialogs, menus and tooltips), or a window in
 * k's owner chain or owned by k (the shell's own dialogs have no process). */
static int related(const struct desktop *d, int k, int j)
{
    const struct desk_client *a = &d->clients[k], *b = &d->clients[j];
    if (a->pid && a->pid == b->pid && !a->internal == !b->internal) return 1;
    for (int x = j, n = 0; x >= 0 && n < DESK_CLIENTS && d->clients[x].owner_id; n++) {
        x = desk_window_slot(d, d->clients[x].owner_id);
        if (x == k) return 1;
    }
    for (int x = k, n = 0; x >= 0 && n < DESK_CLIENTS && d->clients[x].owner_id; n++) {
        x = desk_window_slot(d, d->clients[x].owner_id);
        if (x == j) return 1;
    }
    return 0;
}
/* The unrelated windows shown above window k that overlap it (what a user
 * would see covering the window the check opened, trial upd12j's AutoPlay
 * prompt): their count, and the topmost one's window id and process. */
static uint32_t covering(const struct desktop *d, int k, uint32_t *top_id, uint32_t *top_pid)
{
    const struct desk_client *c = &d->clients[k];
    uint32_t count = 0; int top = -1; struct desk_box overlap;
    *top_id = *top_pid = 0;
    if (!desk_scene_visible(d, c)) return 0;
    for (int j = 0; j < DESK_CLIENTS; j++) {
        const struct desk_client *o = &d->clients[j];
        if (j == k || !desk_scene_visible(d, o) || o->selftest || !desk_layer_above(o, c) || related(d, k, j) ||
            !desk_intersect(desk_outer(o), desk_outer(c), &overlap)) continue;
        count++;
        if (top < 0 || desk_layer_above(o, &d->clients[top])) top = j;
    }
    if (top >= 0) { *top_id = d->clients[top].window_id; *top_pid = d->clients[top].internal ? d->self_pid : d->clients[top].pid; }
    return count;
}

static const char *request_name(uint32_t op)
{
    static const char *const names[] = {"-", "stats", "menu", "frames", "window", "key", "standby", "input", "menu_show", "end_task_dialog",
                                        "desktop", "pointer", "target", "observe", "reload", "scope", "terminate"};
    return op < sizeof(names) / sizeof(names[0]) ? names[op] : "unknown";
}
/* fx-areafix item 2: what the self-test may do while a user's session holds
 * the desktop: end or release what it started, and read its own state. */
static int request_cleanup(const struct desktop *d, const struct desk_packet *p, uint32_t *target)
{
    *target = 0;
    switch (p->request) {
    case DESK_AT_TERMINATE: *target = p->values[0]; return selftest_pid(d, p->values[0]);
    case DESK_AT_INPUT: return p->values[0] == CIUKI_INPUT_KEY && !p->values[2];                 /* a key release */
    case DESK_AT_POINTER: return p->values[0] >= 1 && p->values[0] <= 2 && !p->values[1];        /* a button release */
    case DESK_AT_OBSERVE: return p->values[0] == 9;                                               /* crash writer idle */
    case DESK_AT_SCOPE: return p->values[0] == 2;                                                 /* end its scope */
    case DESK_AT_END_TASK_DIALOG: *target = d->end_task.pid; return selftest_pid(d, d->end_task.pid);
    case DESK_AT_WINDOW: {
        int k = desk_window_slot(d, p->values[0]);
        *target = k >= 0 ? d->clients[k].pid : 0;
        return k >= 0 && !d->clients[k].internal && selftest_pid(d, d->clients[k].pid);
    }
    default: return 0;
    }
}
void desk_areatest_request(struct desktop *d, int i, const struct desk_packet *p)
{
    const struct desk_client *c = &d->clients[i];
    uint8_t payload[DESK_AT_PAYLOAD_MAX];
    if (!c->selftest) { reply(d, i, p->serial, p->request, -EPERM, NULL, 0); return; }
    if (desk_areatest_interrupted(d)) {
        uint32_t target = 0;
        int cleanup = request_cleanup(d, p, &target);
        uint32_t pid = 0; const char *reason = interrupted_by(d, &pid);
        if (!cleanup) { refusal_log(d, request_name(p->request), reason ? reason : "-", pid, target); reply(d,i,p->serial,p->request,-EBUSY,NULL,0); return; }
    } else refusal_flush();
    /* fx-areafix item 1: the driver's request is activity; a sleeping
     * monitor wakes now, before an INPUT below can be taken as the wake. */
    (void)desk_saver_display_required(d);
    switch (p->request) {
    case DESK_AT_TERMINATE: {
        uint32_t pid = p->values[0];
        int r;
        if (pid <= 1 || pid == d->self_pid || pid == c->pid || p->values[1] || p->values[2]) r = -EINVAL;
        else if (!d->terminate) r = -ENOSYS;
        else {
            errno = 0;
            r = d->terminate(pid, SIGKILL); /* kernel checks the target and credentials */
            if (r < 0) r = -(errno ? errno : EIO);
        }
        fprintf(stderr, "[desktop] areatest cleanup pid=%u result=%d\n", pid, r);
        reply(d, i, p->serial, p->request, r, NULL, 0);
        return;
    }
    case DESK_AT_STATS: {
        /* fx-endtask: totals since the desktop started (desk_stats_total),
         * not the 2 s sample window that performance_sample zeroes: the
         * driver subtracts two reads (game_desktop_back, check_scroll). */
        struct desk_frame_stats total;
        desk_stats_total(d, &total);
        const struct desk_frame_stats *s = &total;
        uint64_t v[7] = {s->frames, s->composite_ns, s->present_ns, s->accel_copies, s->lfb_bytes, s->damage_px, s->copy_bytes};
        for (unsigned k = 0; k < 7; k++) put64(payload + k * 8, v[k]);
        reply(d, i, p->serial, p->request, 0, payload, sizeof(v));
        return;
    }
    case DESK_AT_MENU: {
        char row[DESK_AT_PAYLOAD_MAX];
        int r = desk_shell_areatest_menu(d, (int)p->values[0], p->values[1], row, sizeof(row));
        reply(d, i, p->serial, p->request, r, row, r >= 0 ? strlen(row) : 0);
        return;
    }
    case DESK_AT_FRAMES:
        if (desk_selftest_kind()) { reply(d, i, p->serial, p->request, -EBUSY, NULL, 0); return; }
        watch.frames_client = i; watch.frames_serial = p->serial; watch.frames_pid = c->pid;
        desk_selftest_begin(d, DESK_SELFTEST_FRAMES, d->now_ns);
        reply(d, i, p->serial, p->request, 0, NULL, 0);
        return;
    case DESK_AT_WINDOW: {
        for (int k = 0; k < DESK_CLIENTS; k++) {
            const struct desk_client *w = &d->clients[k];
            if (!w->window || w->window_id != p->values[0]) continue;
            uint32_t first = w->damage_ns && w->launched_ns && w->damage_ns >= w->launched_ns ?
                (uint32_t)((w->damage_ns - w->launched_ns) / 1000000ull) : UINT32_MAX;
            uint32_t idle = since_ms(d, w->last_damage_ns);
            uint32_t flags = (w->unresponsive ? DESK_AT_WINDOW_UNRESPONSIVE : 0) | (w->minimized ? DESK_AT_WINDOW_MINIMIZED : 0) |
                             (w->closing ? DESK_AT_WINDOW_CLOSING : 0) | (d->focus == k ? DESK_AT_WINDOW_FOCUSED : 0) |
                             (w->zoomed ? DESK_AT_WINDOW_MAXIMIZED : 0) |
                             ((w->v3_style & DESK_V3_TOPMOST) ? DESK_AT_WINDOW_TOPMOST : 0) |
                             (desk_modal_target(d, k) != k ? DESK_AT_WINDOW_BLOCKED : 0) |
                             (w->minimized == 2 ? DESK_AT_WINDOW_HIDDEN : 0) |   /* fx-q3tab */
                             /* fx-areafix item 3: the session's resident Files serves the window; it outlives it */
                             (!w->internal && w->pid && d->files_host_on && w->pid == d->files_host_pid ? DESK_AT_WINDOW_RESIDENT : 0);
            const struct desk_box shot = desk_outer(w);   /* fx-areashots: the rectangle of the window's screenshot */
            /* fx-areafix1: ms since the latest frame that was not a caret blink
             * (caret_damage.h; until the first one, since the first frame),
             * the caret blinks, and how long the desktop's latest PING has
             * waited for its answer (0 answered). */
            uint32_t content = w->content_damage_ns ? since_ms(d, w->content_damage_ns) : idle;
            uint32_t ping = w->ping_pending ? since_ms(d, w->ping_sent_ns) : 0;
            if (ping == UINT32_MAX) ping = 0;
            /* fx-areafix2: then the unrelated windows covering it (count, topmost id and process). */
            uint32_t over_id, over_pid, over = covering(d, k, &over_id, &over_pid);
            uint32_t v[15] = {w->internal && !w->console_view ? d->self_pid : w->pid, first, idle, w->damages, flags,
                              (uint32_t)shot.x, (uint32_t)shot.y, (uint32_t)shot.w, (uint32_t)shot.h,
                              content, w->caret_damages, ping, over, over_id, over_pid};
            for (unsigned n = 0; n < 15; n++) desk_put32(payload + n * 4, v[n]);
            reply(d, i, p->serial, p->request, 0, payload, sizeof(v));
            return;
        }
        reply(d, i, p->serial, p->request, -ESRCH, NULL, 0);
        return;
    }
    case DESK_AT_KEY: {
        uint32_t v[7] = {0};
        int r = desk_shell_areatest_key(d, p->values[0], v);
        for (unsigned n = 0; n < 7; n++) desk_put32(payload + n * 4, v[n]);
        reply(d, i, p->serial, p->request, r, payload, sizeof(v));
        return;
    }
    case DESK_AT_STANDBY:
        reply(d, i, p->serial, p->request, desk_shell_areatest_standby(d), NULL, 0);
        return;
    case DESK_AT_INPUT: {
        /* fx-t23verify: the TEXT a keyboard's press is followed by (i8042.c key_emit), so a Win32/Win16 edit
         * gets its characters through the desktop's layout pass exactly as from the keyboard */
        int text = p->values[0] == CIUKI_INPUT_TEXT;
        if (text ? !p->values[1] || p->values[1] > 127 || p->values[2] :
                   p->values[0] != CIUKI_INPUT_KEY || !p->values[1] || p->values[1] > 767 || p->values[2] > 2) {
            reply(d, i, p->serial, p->request, -EINVAL, NULL, 0); return;
        }
        struct ciuki_input_event e;
        memset(&e, 0, sizeof(e));
        e.type = text ? CIUKI_INPUT_TEXT : CIUKI_INPUT_KEY; e.code = (int32_t)p->values[1]; e.value = text ? 0 : (int32_t)p->values[2];
        e.monotonic_ns = d->now_ns;
        /* fx-areafix item 5: an event that still met a sleeping display (the
         * wake above failed) is the wake and reaches no program, and the
         * desktop releases every held key (desk_saver_input): the payload
         * says so, and the driver presses its chord again. */
        uint32_t consumed = (d->saver_active || d->monitor_off) ? DESK_AT_INPUT_CONSUMED : 0;
        desk_input(d, &e);
        desk_put32(payload, consumed);
        reply(d, i, p->serial, p->request, 0, payload, 4);
        return;
    }
    case DESK_AT_POINTER: {
        struct ciuki_input_event e={.monotonic_ns=d->now_ns};
        int error=0;
        if (!p->values[0]) {
            int x=(int32_t)p->values[1],y=(int32_t)p->values[2];
            if(x<0 || y<0 || x>=(int)d->width || y>=(int)d->height) error=-ERANGE;
            else {
                e.type=CIUKI_INPUT_ABSOLUTE;
                /* route_input uses floor; ceil maps a pixel back exactly. */
                e.value=d->width>1 ? (int32_t)(((int64_t)x*65535+d->width-2)/(d->width-1)):0;
                e.value2=d->height>1 ? (int32_t)(((int64_t)y*65535+d->height-2)/(d->height-1)):0;
            }
        } else if(p->values[0]<=2 && p->values[1]<=1 && !p->values[2]) {
            e.type=CIUKI_INPUT_BUTTON; e.code=(int32_t)p->values[0]; e.value=(int32_t)p->values[1];
            if(d->shell && d->sh.cfg.mouse_swap) e.code=e.code==1 ? 2:1;
        } else error=-EINVAL;
        if(!error) desk_input(d,&e);
        reply(d,i,p->serial,p->request,error,NULL,0); return;
    }
    case DESK_AT_TARGET: {
        unsigned target=p->values[0];
        int k=desk_window_slot(d,p->values[1]);
        struct desk_box b={0}; int e=0,x=0,y=0;
        if(target>=ATP_NETWORK && target!=ATP_CLIENT && target!=ATP_CLOSE) e=desk_shell_areatest_point(d,target,p->values[1],&b);
        else if(k<0 || !d->clients[k].window) e=-ENOENT;
        else {
            const struct desk_client *w=&d->clients[k]; b=w->frame;
            if(target==ATP_CAPTION) { b=w->frame; b.x+=b.w/3; b.y+=DESK_TITLE/2; b.w=b.h=1; }
            else if(target==ATP_CLOSE) b=desk_close_box(w);
            else if(target==ATP_TASK) b=desk_task_button(d,k);
            else if(target==ATP_CLIENT) {
                b=desk_content(w); x=(int)(p->values[2]&65535u); y=(int)(p->values[2]>>16);
                if(x>=b.w || y>=b.h) e=-ERANGE;
                else { b.x+=x; b.y+=y; b.w=b.h=1; }
            } else if(target>=ATP_N && target<=ATP_NW) {
                x=(target==ATP_NE || target==ATP_E || target==ATP_SE) ? b.w-1:
                  (target==ATP_SW || target==ATP_W || target==ATP_NW) ? 0:b.w/2;
                y=(target==ATP_SE || target==ATP_S || target==ATP_SW) ? b.h-1:
                  (target==ATP_N || target==ATP_NE || target==ATP_NW) ? 0:b.h/2;
                b.x+=x; b.y+=y; b.w=b.h=1;
            } else e=-EINVAL;
        }
        if(!e && (b.w<=0 || b.h<=0)) e=-ENOENT;
        /* A fixture point covered by an owner's window must fail before
         * input can click, resize or close that unrelated window. */
        if(!e && (target<=ATP_NW || target==ATP_CLIENT || target==ATP_CLOSE) &&
           desk_hit(d,b.x+b.w/2,b.y+b.h/2)!=k)e=-EBUSY;
        desk_put32(payload,(uint32_t)(b.x+b.w/2)); desk_put32(payload+4,(uint32_t)(b.y+b.h/2));
        desk_put32(payload+8,d->width);desk_put32(payload+12,d->height);
        reply(d,i,p->serial,p->request,e,payload,e ? 0:16); return;
    }
    case DESK_AT_SCOPE: {
        unsigned action=p->values[0];
        int e=0;
        if(!action) {
            if(d->areatest_scope.owner_pid) e=-EBUSY;
            else {d->areatest_scope.owner_pid=c->pid;d->areatest_scope.owner_slot=i;d->areatest_scope.saved=d->arrange;}
        } else if(d->areatest_scope.owner_pid!=c->pid || d->areatest_scope.owner_slot!=i) e=-EPERM;
        else if(action==2) desk_areatest_scope_end(d);
        else if(action==1) {
            int k=desk_window_slot(d,p->values[1]);
            if(k<0 || !d->clients[k].window || d->clients[k].selftest || d->areatest_scope.count==8) e=-EINVAL;
            else d->areatest_scope.windows[d->areatest_scope.count++]=p->values[1];
        } else e=-EINVAL;
        reply(d,i,p->serial,p->request,e,NULL,0);return;
    }
    case DESK_AT_RELOAD:
        if((desk_areatest_settings_idle && !desk_areatest_settings_idle(d)) || d->sh.want_save || d->sh.want_reload) { reply(d,i,p->serial,p->request,-EBUSY,NULL,0); return; }
        if(p->values[0]) d->sh.want_reload|=1;
        reply(d,i,p->serial,p->request,0,NULL,0);return;
    case DESK_AT_OBSERVE: {
        /* Authorized self-test channel only (checked above this switch).
         * 10 arms N animations, 11 tags the stream with a test id/phase. */
        if(p->values[0]==10) {
            if (p->values[1]==UINT32_MAX) {
                desk_put32(payload,desk_trace_remaining(d));
                reply(d,i,p->serial,p->request,0,payload,4);return;
            }
            int e=desk_trace_arm(d,p->values[1]);
            reply(d,i,p->serial,p->request,e,NULL,0);return;
        }
        if(p->values[0]==11) {
            DESK_TRACE(d,DT_CHECK,p->values[1],p->values[2]);
            reply(d,i,p->serial,p->request,0,NULL,0);return;
        }
        if(p->values[0]==9) {
            unsigned pending=desk_area_fault_pending ? desk_area_fault_pending():0;
            int n=snprintf((char *)payload,sizeof(payload),"faultio=%u",pending);
            reply(d,i,p->serial,p->request,0,payload,(size_t)n);return;
        }
        if(p->values[0]==8) {
            int n=snprintf((char *)payload,sizeof(payload),"sticky=%u filter=%u toggle=%u mouse=%u contrast=%u",
                d->sh.cfg.access.sticky&1,d->sh.cfg.access.filter&1,d->sh.cfg.access.toggle&1,d->sh.cfg.access.mouse&1,d->sh.cfg.access.contrast&1);
            reply(d,i,p->serial,p->request,0,payload,(size_t)n);return;
        }
        if(p->values[0]==6) {
            unsigned mask=0;
            for(int j=0;d->shell && j<d->sh.icon_count;j++) {
                const struct sh_icon *icon=&d->sh.icons[j];
                if(!icon->icon || !icon->label || !*icon->label || !icon->argument || icon->box.w<=0 || icon->box.h<=0)continue;
                const uint32_t *pixels=desk_shell_icon(icon->icon,32);
                int ink=0,variation=0;
                if(pixels)for(unsigned px=0;px<32*32;px++) {ink|=pixels[px]!=0;variation|=pixels[px]!=pixels[0];}
                if(!ink || !variation)continue;
                if(!strcmp(icon->program,"files") && !strcmp(icon->argument,"Computer") && !strcmp(icon->icon,"ciuki-computer"))mask|=1;
                if(j==1 && !strcmp(icon->program,"files") && (!strcmp(icon->icon,"folder") || !strcmp(icon->icon,"user-home")))mask|=2;
                if(!strcmp(icon->program,"files") && !strcmp(icon->argument,"Recycle Bin") && (!strcmp(icon->icon,"user-trash") || !strcmp(icon->icon,"user-trash-full") || !strcmp(icon->icon,"edit-delete")))mask|=4;
                if(!strcmp(icon->program,"netshare") && !strcmp(icon->argument,"browse:") && !strcmp(icon->icon,"network-workgroup"))mask|=8;
            }
            int n=snprintf((char *)payload,sizeof(payload),"systemicons=%d iconmask=%u",mask==15,mask);
            reply(d,i,p->serial,p->request,0,payload,(size_t)n);return;
        }
        if(p->values[0]==7) {
            const struct sh_dnd *g=&d->sh.dnd;
            int n=snprintf((char *)payload,sizeof(payload),"effect=%u dragimage=%d",g->effect,
                g->active && g->image.w>0 && g->image.h>0 && !g->menu);
            reply(d,i,p->serial,p->request,0,payload,(size_t)n);return;
        }
        if(p->values[0]==4) {
            int k=desk_window_slot(d,p->values[1]);
            if(k<0 || !d->clients[k].window) {reply(d,i,p->serial,p->request,-ENOENT,NULL,0);return;}
            const struct desk_client *w=&d->clients[k];struct desk_box content=desk_content(w);
            int minimum=!w->minimized && !w->zoomed && content.w==(int)w->min_width && content.h==(int)w->min_height;
            int maximum=!w->minimized && !w->zoomed && content.w==(int)w->max_width && content.h==(int)w->max_height;
            int n=snprintf((char *)payload,sizeof(payload),"at_min=%d at_max=%d bounded=%d",minimum,maximum,
                w->min_width>1 && w->min_height>1 && w->max_width>w->min_width && w->max_height>w->min_height && w->max_width<1024 && w->max_height<768);
            reply(d,i,p->serial,p->request,0,payload,(size_t)n);return;
        }
        if(p->values[0]==5) {
            int placed=0;
            if(d->areatest_scope.owner_pid==c->pid && d->areatest_scope.count==2) {
                int a=desk_window_slot(d,d->areatest_scope.windows[0]),b=desk_window_slot(d,d->areatest_scope.windows[1]);
                if(a>=0 && b>=0) {
                    int dx=d->clients[b].frame.x-d->clients[a].frame.x,dy=d->clients[b].frame.y-d->clients[a].frame.y;
                    placed=dx==dy && (dx==18 || dx==-126);
                }
            }
            int n=snprintf((char *)payload,sizeof(payload),"placement=%d",placed);
            reply(d,i,p->serial,p->request,0,payload,(size_t)n);return;
        }
        if(p->values[0]==1) {
            unsigned n=0;int e=desk_clip_observe ? desk_clip_observe(d,payload,sizeof(payload),&n):-ENOSYS;
            reply(d,i,p->serial,p->request,e,payload,e?0:n);return;
        }
        if(p->values[0]==3) {
            int n=snprintf((char *)payload,sizeof(payload),"networkopen=%d poweropen=%d mediaopen=%d powertip=%d mediatip=%d dragmenu=%d dragactive=%d",d->sh.network_open,d->sh.power_open,d->sh.media_open,d->sh.tooltip==6,d->sh.tooltip==4,d->sh.dnd.menu,d->sh.dnd.active);
            reply(d,i,p->serial,p->request,0,payload,(size_t)n);return;
        }
        if(p->values[0]==2) {
            int n=snprintf((char *)payload,sizeof(payload),"wallmode=%d pattern=%d scratchwall=%d",d->sh.cfg.wallpaper_mode,d->sh.cfg.wallpaper_pattern,
                !strncmp(d->sh.cfg.wallpaper,"/Documents/SelfTest/AreaTest/",sizeof("/Documents/SelfTest/AreaTest/")-1));
            reply(d,i,p->serial,p->request,0,payload,(size_t)n);return;
        }
        if(p->values[0]) {reply(d,i,p->serial,p->request,-EINVAL,NULL,0);return;}
        int k=desk_window_slot(d,p->values[1]);
        int start=d->shell && d->sh.levels && d->sh.menus[0].kind==SH_MENU_START;
        int flash=k>=0 && (d->clients[k].flash || d->clients[k].tray_flash);
        char tip[160]="";
        if(d->shell && d->sh.tooltip) desk_shell_tooltip_text(d,tip,sizeof(tip));
        unsigned own_min=0;struct desk_box pair[2];unsigned pairs=0;
        for(unsigned j=0;j<d->areatest_scope.count;j++) {
            int slot=desk_window_slot(d,d->areatest_scope.windows[j]);
            if(slot<0)continue;
            const struct desk_client *w=&d->clients[slot];own_min+=!!w->minimized;
            if(pairs<2)pair[pairs++]=w->frame;
            fprintf(stderr,"[desktop] areatest layout window=%u x=%d y=%d w=%d h=%d minimized=%d\n",w->window_id,w->frame.x,w->frame.y,w->frame.w,w->frame.h,w->minimized);
        }
        int layout=0;
        if(pairs==2) {
            int dx=abs(pair[1].x-pair[0].x),dy=abs(pair[1].y-pair[0].y);
            if(d->arrange.kind==DESK_ARRANGE_CASCADE)layout=dx==DESK_TITLE && dy==DESK_TITLE;
            if(d->arrange.kind==DESK_ARRANGE_TILE_H)layout=!dx && dy>=pair[0].h-1;
            if(d->arrange.kind==DESK_ARRANGE_TILE_V)layout=!dy && dx>=pair[0].w-1;
            if(d->arrange.kind==DESK_ARRANGE_MINIMIZE_ALL)layout=own_min==2;
        }
        int fault=k>=0 && d->v3_dialog_kind==1 && d->v3_dialog_pid==d->clients[k].pid;
        int n=snprintf((char *)payload,sizeof(payload),"start=%d taskbar=%d cursor=%u flash=%d tasktip=%d networktip=%d traytip=%d arrange=%d layout=%d own_min=%u fault=%d details=%d",start,
            d->shell ? !!d->sh.taskbar_key:0,d->cursor_shape,flash,
            d->shell && k>=0 && d->sh.tooltip==16+k && !strcmp(tip,d->clients[k].title),d->shell && d->sh.tooltip==2,
            d->shell && d->sh.tooltip>=256 && d->sh.tooltip<256+SH_PROGRAM_TRAY && d->sh.program_tray[d->sh.tooltip-256].window==p->values[1],d->arrange.kind,layout,own_min,fault,fault && d->v3_details_open && d->v3_details[0]);
        fprintf(stderr,"[desktop] areatest observe pid=%u window=%u %s tip_bytes=%u\n",c->pid,p->values[1],payload,(unsigned)strlen(tip));
        reply(d,i,p->serial,p->request,0,payload,(size_t)n); return;
    }
    case DESK_AT_END_TASK_DIALOG: {   /* fx-q3stab round 2: the driver presses End Task as a user does */
        uint32_t v[DESK_AT_END_TASK_BYTES / 4];
        int r = desk_shell_areatest_end_task(d, v);
        for (unsigned n = 0; n < DESK_AT_END_TASK_BYTES / 4; n++) desk_put32(payload + n * 4, v[n]);
        reply(d, i, p->serial, p->request, r, payload, r ? 0 : DESK_AT_END_TASK_BYTES);
        return;
    }
    case DESK_AT_DESKTOP: {   /* fx-t23verify: desk.newfile */
        if (p->values[0] > 1) { reply(d, i, p->serial, p->request, -EINVAL, NULL, 0); return; }
        unsigned n = 0;
        int r = desk_shell_areatest_desktop(d, p->values[0], payload, sizeof(payload), &n);
        reply(d, i, p->serial, p->request, r, payload, r ? 0 : n);
        return;
    }
    case DESK_AT_MENU_SHOW: {   /* fx-areashots */
        uint16_t path[AT_SHOW_DEPTH];
        for (unsigned k = 0; k < AT_SHOW_DEPTH; k++) path[k] = (uint16_t)(p->values[1 + k / 2] >> (16 * (k & 1)));
        int r = desk_shell_areatest_menu_show(d, p->values[0] & 0xffu, (int)(p->values[0] >> 8), path);
        reply(d, i, p->serial, p->request, r, NULL, 0);
        return;
    }
    default:
        reply(d, i, p->serial, p->request, -EINVAL, NULL, 0);
    }
}

int desk_areatest_frames_pending(void) { return watch.frames_client >= 0; }

void desk_areatest_frames_answer(struct desktop *d, const char *line, size_t length)
{
    int i = watch.frames_client;
    watch.frames_client = -1;
    if (i < 0 || i >= DESK_CLIENTS) return;
    const struct desk_client *c = &d->clients[i];
    if (c->channel < 0 || !c->selftest || c->pid != watch.frames_pid) return;   /* the driver has gone */
    /* fx-areafix1: the script's line is longer than a payload; the compact form keeps every figure the
     * driver reads, "complete=" first (model.h at_frames_compact). */
    char compact[DESK_AT_PAYLOAD_MAX + 1];
    size_t n = at_frames_compact(line, length, compact, sizeof(compact));
    reply(d, i, watch.frames_serial, DESK_AT_FRAMES, 0, compact, n);
}

int desk_areatest_scope_allows(const struct desktop *d,int i)
{
    if(!d->areatest_scope.owner_pid) return 1;
    int owner=d->areatest_scope.owner_slot;
    if(owner<0 || owner>=DESK_CLIENTS || !d->clients[owner].selftest || d->clients[owner].pid!=d->areatest_scope.owner_pid) return 1;
    if(i<0 || i>=DESK_CLIENTS) return 0;
    for(unsigned k=0;k<d->areatest_scope.count;k++) if(d->areatest_scope.windows[k]==d->clients[i].window_id) return 1;
    return 0;
}
void desk_areatest_scope_end(struct desktop *d)
{
    if(!d->areatest_scope.owner_pid) return;
    d->arrange=d->areatest_scope.saved;
    memset(&d->areatest_scope,0,sizeof(d->areatest_scope));
}
