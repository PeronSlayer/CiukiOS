/* fx-reboot-busy: the "end every program" stage of the orderly REBOOT/OFF
 * (core/power.c power_sequence), before the final storage flush, and the
 * shutdown right that admits it.
 *
 * QEMU fx-ota end-to-end (image acaf5993): ciuki-reboot from a remote SSH
 * shell reached the storage preflight with the whole interactive session
 * (desktop and its programs) and every service still running; one of them
 * held an open file on C: and the preflight refused the restart ("[storage]
 * shutdown busy drive=C holder=identity"), once, for good.
 *
 * Windows 98/XP ExitWindowsEx model (docs/validation/fx-reboot-busy.md):
 * every application is asked to end (WM_QUERYENDSESSION/WM_ENDSESSION; here
 * SIGTERM, which the desktop turns into its own end-session sequence and
 * the registry and w32srv into a flush), within WaitToKillAppTimeout; one
 * still running HungAppTimeout later is "not responding" and is ended
 * (SIGKILL). Services follow (WaitToKillServiceTimeout), then the SSH
 * service. Applications first, system components last
 * (SetProcessShutdownParameters levels). A refused restart reopens process
 * creation and asks PID 1 to bring the console session back.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/process.h>
#include <ciuki/security.h>
#include <ciuki/signal.h>
#include <ciuki/storage.h>
#include <ciuki/vfs_hooks.h>
#include <ciuki/power_end.h>

void task_sleep_ms(uint32_t ms);
uint64_t deadline_after_ms(uint32_t ms);
bool deadline_passed(uint64_t deadline);
/* fs/mount.c, proc/secure_console.c, proc/security.c: weak for harnesses. */
#pragma weak storage_last_holder
#pragma weak secure_session_retained
#pragma weak security_sshd_lineage

#define POWER_END_POLL_MS 10u
#define LINEAGE_MAX 8u
#define SESSIONS_MAX 16u
/* The two budgets (power_end.h). The console's: its whole stage, every
 * attempt included, stays under the desktop's 15 s call timeout
 * (DESK_POWER_CALL_NS) with one storage preflight wait (5 s) to spare; the
 * desktop has closed its own programs politely before it asks. The remote
 * one: the Windows XP defaults, WaitToKillAppTimeout 20 s, HungAppTimeout
 * 5 s, WaitToKillServiceTimeout 20 s. */
const struct power_end_limits power_end_console = { .app_ms = 3000u, .hung_ms = 1000u, .service_ms = 2000u,
    .kill_ms = 500u, .drain_ms = 1500u, .budget_ms = 9000u };
const struct power_end_limits power_end_remote = { .app_ms = 20000u, .hung_ms = 5000u, .service_ms = 20000u,
    .kill_ms = 2000u, .drain_ms = 5000u, .budget_ms = 60000u };
const struct power_end_limits *power_end_limits_override; /* host tests */

static bool gate, console_restart;
static uint64_t budget_end;
static uint32_t ended_sessions[SESSIONS_MAX];
static unsigned ended_session_count;

bool power_spawn_refused(void) { return __atomic_load_n(&gate, __ATOMIC_ACQUIRE); }
bool power_console_restart_take(void) { return __atomic_exchange_n(&console_restart, false, __ATOMIC_ACQ_REL); }

static void name_copy(char out[CIUKI_PROC_NAME_MAX], const char *in)
{
    unsigned n = 0;
    while (in && in[n] && n + 1 < CIUKI_PROC_NAME_MAX) { char c = in[n]; out[n] = c > 32 && c < 127 ? c : '_'; n++; }
    out[n] = 0;
}
static const char *shown(const struct process *p) { return p->name[0] ? p->name : "-"; }

/* A refused or failed REBOOT/OFF: process creation reopens, PID 1 restarts
 * the services and the console session (LOGON's screen, or the bootstrap
 * desktop), and one record names why. */
void power_end_release(int error, const char *component)
{
    if (!__atomic_exchange_n(&gate, false, __ATOMIC_ACQ_REL)) return;
    struct vfs_holder h;
    bool storage = component && component[0] == 's';
    if (storage && storage_last_holder && storage_last_holder(&h))
        klog("[power] restart refused holder=%s drive=%c pid=%u process=%s file=%s error=%d; services and the console session restart",
             h.kind, 'A' + (h.drive < 26 ? h.drive : 25), h.pid, h.process[0] ? h.process : "-", h.file[0] ? h.file : "-", error);
    else
        klog("[power] restart refused holder=%s error=%d; services and the console session restart",
             component && component[0] ? component : "unknown", error);
    __atomic_store_n(&console_restart, true, __ATOMIC_RELEASE);
    proc_notify();
}

/* vfs_hooks.h: the process whose descriptor table holds this object (an
 * fd's object pointer is the description itself), else the pid hint. */
void proc_object_holder(const struct proc_object *o, uint32_t hint, uint32_t *pid, char name[32])
{
    *pid = 0; name[0] = 0;
    struct process *by_hint = 0;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        if (!p || p->state == PROC_ZOMBIE) continue;
        if (o && p->fds)
            for (unsigned fd = 0; fd < CIUKI_OPEN_MAX; fd++)
                if (p->fds[fd].object == o) { *pid = p->pid; name_copy(name, p->name); return; }
        if (hint && p->pid == hint) by_hint = p;
    }
    if (by_hint) { *pid = by_hint->pid; name_copy(name, by_hint->name); }
}

static struct process *find_pid(uint32_t pid)
{
    struct process *sup = proc_supervisor();
    if (sup && sup->pid == pid) return sup;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        if (p && p->pid == pid && p->state != PROC_ZOMBIE) return p;
    }
    return 0;
}
/* The requester and the chain it runs under: a remote shell's SSH
 * connection and the SSH service, the desktop's LOGON, PID 1. */
static unsigned lineage(struct process *caller, uint32_t out[LINEAGE_MAX])
{
    unsigned n = 0;
    struct process *sup = proc_supervisor();
    for (struct process *p = caller; p && n < LINEAGE_MAX;) {
        out[n++] = p->pid;
        if (p == sup || !p->ppid || p->ppid == p->pid) break;
        p = find_pid(p->ppid);
    }
    return n;
}
static int kept_at(const uint32_t *keep, unsigned n, uint32_t pid)
{
    for (unsigned i = 0; i < n; i++) if (keep[i] == pid) return (int)i;
    return -1;
}
static bool live_user_process(const struct process *p)
{ return p && p->published && p->state == PROC_LIVE && p != proc_supervisor(); }

/* ---- the shutdown right (Windows XP SeShutdownPrivilege) ----
 * The console's logon screen and Setup (SYSTEM) and administrators have it;
 * a standard user at the console has it only while no other user's session
 * or remote shell exists ("other people are logged on"); Guest never; a
 * remote caller only as an administrator (the SSH lineage rule). */
int power_shutdown_right(struct process *caller)
{
    if (!caller || security_system(caller) || security_admin(caller)) return 0;
    const struct ciuki_credential *c = security_credential(caller);
    if (!c) return -EPERM;
    bool guest = c->uid == CIUKI_UID_GUEST || (c->group_count && c->groups[0] == CIUKI_GID_GUESTS) ||
                 c->primary_gid == CIUKI_GID_GUESTS;
    if (guest) {
        klog("[power] restart refused: pid=%u process=%s uid=%u (Guest) has no shutdown right", caller->pid, shown(caller), c->uid);
        return -EPERM;
    }
    if (!c->session_id) {
        klog("[power] restart refused: pid=%u process=%s uid=%u is a remote non-administrator", caller->pid, shown(caller), c->uid);
        return -EPERM;
    }
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        if (!live_user_process(p) || security_system(p)) continue;
        const struct ciuki_credential *o = security_credential(p);
        if (o && (o->session_id != c->session_id || o->uid != c->uid)) {
            klog("[power] restart refused: other users are logged on (pid=%u process=%s uid=%u session=%u); requester pid=%u uid=%u is not an administrator",
                 p->pid, shown(p), o->uid, o->session_id, caller->pid, c->uid);
            return -EPERM;
        }
    }
    return 0;
}

/* ---- ending ---- */
enum { END_PROGRAMS, END_SERVICES, END_SSH, END_CLASSES };
static const char *const class_name[] = { "programs", "services", "ssh", "lineage", "holder" };
/* Applications first (every non-SYSTEM process: session programs, the
 * remote administrator's shell and what it runs, ciuki-update), then the
 * SYSTEM services, the SSH service last. */
static unsigned class_of(const struct process *p)
{
    if (!security_system(p)) return END_PROGRAMS;
    return security_role(p) == CIUKI_SECURITY_ROLE_SSHD ? END_SSH : END_SERVICES;
}
/* The console's shutdown screen (LOGON and its UI) stays up to show the
 * outcome; it is ended only when a refused preflight names it. */
static bool console_ui(const struct process *p)
{
    uint32_t role = security_system(p) ? security_role(p) : 0;
    return role == CIUKI_SECURITY_ROLE_LOGON || role == CIUKI_SECURITY_ROLE_LOGON_UI;
}
/* A session's shell: it ends its own programs first (the desktop's
 * end-session rules: Win32 programs after WM_ENDSESSION, review P1-2). */
static bool session_shell(const struct process *p)
{
    const struct ciuki_credential *c = security_credential(p);
    return c && c->session_id && security_role(p) == CIUKI_SECURITY_ROLE_DESKTOP;
}
static bool shell_alive_for(const struct process *p)
{
    const struct ciuki_credential *c = security_credential(p);
    if (!c || !c->session_id || session_shell(p)) return false;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *q = proc_reserved_at_slot(i);
        if (!q || q == p || !q->published || q->state == PROC_ZOMBIE || !session_shell(q)) continue;
        const struct ciuki_credential *s = security_credential(q);
        if (s && s->session_id == c->session_id) return true;
    }
    return false;
}

struct target { uint32_t pid; unsigned slot; bool termed, killed; };
static struct target targets[CIUKI_PROCESS_MAX]; /* power_running serializes callers */
static struct process *target_process(const struct target *t)
{
    struct process *p = proc_reserved_at_slot(t->slot);
    return p && p->pid == t->pid && p->state != PROC_ZOMBIE ? p : 0;
}
static uint64_t bounded(uint32_t ms)
{
    uint64_t d = deadline_after_ms(ms);
    return d < budget_end ? d : budget_end;
}
static void sleep_poll(unsigned *polls)
{
    proc_notify();                      /* PID 1 collects: descriptors and cwd close there */
    task_sleep_ms(POWER_END_POLL_MS);
    (*polls)++;
}
static unsigned alive(unsigned count)
{
    unsigned left = 0;
    for (unsigned i = 0; i < count; i++) left += target_process(&targets[i]) != 0;
    return left;
}
static unsigned wait_targets(unsigned count, uint64_t end, unsigned *polls)
{
    for (;;) {
        unsigned left = alive(count);
        if (!left || deadline_passed(end)) return left;
        sleep_poll(polls);
    }
}
static void terminate(struct target *t, const char *stage, unsigned attempt)
{
    struct process *p = target_process(t);
    if (!p || t->termed) return;
    t->termed = true;
    if (p->state != PROC_LIVE) return;
    klog("[power] end stage=%s pid=%u process=%s signal=TERM attempt=%u", stage, p->pid, shown(p), attempt);
    proc_signal_post(p, 0, SIGTERM, 0);   /* WM_ENDSESSION: a handler saves and exits; default ends it */
}
/* HungAppTimeout passed: still running is "not responding". */
static unsigned kill_rest(unsigned count, const char *stage, uint32_t kill_ms, unsigned *polls)
{
    for (unsigned i = 0; i < count; i++) {
        struct process *p = target_process(&targets[i]);
        if (!p || targets[i].killed) continue;
        targets[i].killed = true;
        klog("[power] end stage=%s pid=%u process=%s not responding: ended", stage, p->pid, shown(p));
        proc_stop(p, 0, SIGKILL);
    }
    unsigned left = wait_targets(count, deadline_after_ms(kill_ms), polls);
    for (unsigned i = 0; left && i < count; i++) {
        struct process *p = target_process(&targets[i]);
        if (p) klog("[power] end holdout stage=%s pid=%u process=%s state=%u", stage, p->pid, shown(p), (unsigned)p->state);
    }
    return left;
}

/* Interactive sessions with no lineage member, noted before their programs
 * are asked to end and ended through security_session_end once they are
 * gone, so PID 1 drains their DOS VMs and Win32 session objects (they hold
 * VFS handles of their own). */
static void note_sessions(const uint32_t *keep, unsigned kept)
{
    uint32_t kept_sessions[LINEAGE_MAX];
    for (unsigned i = 0; i < kept; i++) {
        struct process *p = find_pid(keep[i]);
        const struct ciuki_credential *c = p ? security_credential(p) : 0;
        kept_sessions[i] = c ? c->session_id : 0;
    }
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX && ended_session_count < SESSIONS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        if (!p || !p->published || p->state == PROC_ZOMBIE || kept_at(keep, kept, p->pid) >= 0) continue;
        const struct ciuki_credential *c = security_credential(p);
        uint32_t id = c ? c->session_id : 0;
        if (!id || kept_at(kept_sessions, kept, id) >= 0 || kept_at(ended_sessions, ended_session_count, id) >= 0) continue;
        ended_sessions[ended_session_count++] = id;
    }
}
static void end_sessions(unsigned from)
{
    for (unsigned i = from; i < ended_session_count; i++) {
        uint32_t state = 0;
        int e = security_session_end(ended_sessions[i], true, &state);
        klog("[power] end session=%u state=%u result=%d", ended_sessions[i], state, e);
    }
}
/* PID 1 drains the ended sessions' DOS VMs between attempts: a console DOS
 * game holds its VFS table until then (the "open" holder). Bounded. */
static unsigned drain_sessions(uint32_t drain_ms, unsigned *polls)
{
    if (!secure_session_retained || !ended_session_count) return 0;
    uint64_t end = bounded(drain_ms);
    for (;;) {
        unsigned retained = 0;
        for (unsigned i = 0; i < ended_session_count; i++) retained += secure_session_retained(ended_sessions[i]) != 0;
        if (!retained) return 0;
        if (deadline_passed(end)) {
            for (unsigned i = 0; i < ended_session_count; i++)
                if (secure_session_retained(ended_sessions[i]))
                    klog("[power] end session=%u not drained: DOS VMs or Win32 session objects remain", ended_sessions[i]);
            return retained;
        }
        sleep_poll(polls);
    }
}

static const struct power_end_limits *limits_for(struct process *caller)
{
    if (power_end_limits_override) return power_end_limits_override;
    bool remote = caller && security_sshd_lineage && security_sshd_lineage(caller);
    return remote ? &power_end_remote : &power_end_console;
}
static unsigned collect_class(unsigned cls, const uint32_t *keep, unsigned kept)
{
    unsigned count = 0;
    struct process *sup = proc_supervisor();
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        if (!p || p == sup || !p->published || kept_at(keep, kept, p->pid) >= 0) continue;
        bool match = p->state == PROC_LIVE ? class_of(p) == cls && !console_ui(p) :
                     p->state == PROC_STOPPING && cls == END_PROGRAMS;
        if (match) targets[count++] = (struct target){ p->pid, i, p->state != PROC_LIVE, false };
    }
    return count;
}
/* One class: SIGTERM, the grace, SIGTERM to programs whose session shell is
 * gone (the shell ended them itself first), HungAppTimeout, SIGKILL. */
static unsigned end_class(unsigned cls, const uint32_t *keep, unsigned kept, const struct power_end_limits *l,
                          unsigned attempt, unsigned *ended, unsigned *polls)
{
    unsigned count = collect_class(cls, keep, kept);
    if (!count) return 0;
    *ended += count;
    const char *stage = class_name[cls];
    for (unsigned i = 0; i < count; i++) {
        struct process *p = target_process(&targets[i]);
        if (p && (cls != END_PROGRAMS || !shell_alive_for(p))) terminate(&targets[i], stage, attempt);
    }
    uint64_t grace = bounded(cls == END_PROGRAMS ? l->app_ms : l->service_ms);
    for (;;) {
        if (!alive(count) || deadline_passed(grace)) break;
        for (unsigned i = 0; i < count; i++) {
            struct process *p = target_process(&targets[i]);
            if (p && !targets[i].termed && !shell_alive_for(p)) terminate(&targets[i], stage, attempt);
        }
        sleep_poll(polls);
    }
    unsigned late = 0;
    for (unsigned i = 0; i < count; i++)
        if (target_process(&targets[i]) && !targets[i].termed) { terminate(&targets[i], stage, attempt); late++; }
    if (late) (void)wait_targets(count, bounded(l->hung_ms), polls);
    return alive(count) ? kill_rest(count, stage, l->kill_ms, polls) : 0;
}

unsigned power_end_applications(struct process *caller, unsigned attempt)
{
    __atomic_store_n(&gate, true, __ATOMIC_RELEASE);
    const struct power_end_limits *l = limits_for(caller);
    if (attempt <= 1) { budget_end = deadline_after_ms(l->budget_ms); ended_session_count = 0; }
    uint32_t keep[LINEAGE_MAX];
    unsigned kept = lineage(caller, keep);
    struct process *sup = proc_supervisor();
    unsigned polls = 0, ended = 0, left = 0;
    unsigned known = ended_session_count;
    note_sessions(keep, kept);
    for (unsigned cls = 0; cls < END_CLASSES; cls++) {
        left += end_class(cls, keep, kept, l, attempt, &ended, &polls);
        if (cls == END_PROGRAMS) end_sessions(known);
    }
    unsigned retained = drain_sessions(l->drain_ms, &polls);
    /* A refused preflight named a process kept so far: one of the
     * requester's own chain (ended nearest first: the remote shell's SSH
     * connection, then the SSH service last) or the console's shutdown
     * screen. The requester is never ended: its own open file is the one
     * legitimate refusal left, named for the log. */
    struct vfs_holder h;
    if (attempt > 1 && storage_last_holder && storage_last_holder(&h) && h.pid) {
        int at = kept_at(keep, kept, h.pid);
        if (at == 0) {
            klog("[power] end refused: the requester pid=%u process=%s holds %s on drive %c",
                 h.pid, h.process[0] ? h.process : "-", h.file[0] ? h.file : "-", 'A' + (h.drive < 26 ? h.drive : 25));
        } else {
            /* at > 0: the chain from the requester's parent up to the holder;
             * at < 0: the named process alone (the console UI, a latecomer). */
            const char *stage = class_name[at > 0 ? END_CLASSES : END_CLASSES + 1];
            uint32_t chain[LINEAGE_MAX];
            unsigned links = 0, count = 0;
            if (at > 0) for (int k = 1; k <= at; k++) chain[links++] = keep[k];
            else chain[links++] = h.pid;
            for (unsigned k = 0; k < links; k++) {
                struct process *p = find_pid(chain[k]);
                if (!p || p == sup || p->state != PROC_LIVE) continue;
                for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++)
                    if (proc_reserved_at_slot(i) == p) { targets[count++] = (struct target){ p->pid, i, false, false }; break; }
            }
            ended += count;
            for (unsigned i = 0; i < count; i++) terminate(&targets[i], stage, attempt);
            if (alive(count)) (void)wait_targets(count, bounded(l->service_ms), &polls);
            if (alive(count)) left += kill_rest(count, stage, l->kill_ms, &polls);
        }
    }
    klog("[power] end attempt=%u requester=%u sessions=%u ended=%u left=%u retained=%u waited_ms=%u",
         attempt, caller ? caller->pid : 0, ended_session_count, ended, left, retained, polls * POWER_END_POLL_MS);
    return left + retained;
}
/* power.c: another flush attempt fits the budget (one preflight wait). */
bool power_end_may_retry(uint32_t preflight_ms)
{
    return !deadline_passed(budget_end) && deadline_after_ms(preflight_ms) <= budget_end;
}
