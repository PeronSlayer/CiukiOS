/* fx-reboot-busy: the "end every program" stage of the orderly REBOOT/OFF
 * (core/power.c power_sequence), before the final storage flush.
 *
 * QEMU fx-ota end-to-end (image acaf5993): ciuki-reboot from a remote SSH
 * shell reached the storage preflight with the whole interactive session
 * (desktop and its programs) and every service still running; one of them
 * held an open file on C: and the preflight refused the restart ("[storage]
 * shutdown busy drive=C holder=identity"), once, for good. The power path
 * itself ended nothing: only the desktop's own Restart closed its files and
 * LOGON ended the session before asking.
 *
 * Windows 98 model (docs/validation/fx-reboot-busy.md): ExitWindowsEx asks
 * every application to end (WM_QUERYENDSESSION/WM_ENDSESSION), waits a
 * bounded time, forces hung programs ("Force standby or shutdown even if a
 * program stops responding", Resource Kit wrkc30_4), ends services, then
 * flushes; the order is applications first and system components last
 * (SetProcessShutdownParameters levels). A process that is about to be ended
 * never refuses the restart. CiukiOS has no end-session message for native
 * programs: the desktop's own Restart keeps closing its programs politely
 * first; this stage ends whatever is left.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/process.h>
#include <ciuki/security.h>
#include <ciuki/storage.h>
#include <ciuki/vfs_hooks.h>
#include <ciuki/power_end.h>

void task_sleep_ms(uint32_t ms);
uint64_t deadline_after_ms(uint32_t ms);
bool deadline_passed(uint64_t deadline);
/* fs/mount.c; weak for harnesses without the storage stack. */
#pragma weak storage_last_holder

uint32_t power_end_wait_ms = 5000u;
#define POWER_END_POLL_MS 10u
#define LINEAGE_MAX 8u
#define SESSIONS_MAX 16u
static bool gate;

bool power_spawn_refused(void) { return __atomic_load_n(&gate, __ATOMIC_ACQUIRE); }
void power_end_release(void)
{
    if (__atomic_exchange_n(&gate, false, __ATOMIC_ACQ_REL))
        klog("[power] end released: new programs may start again");
}

static void name_copy(char out[CIUKI_PROC_NAME_MAX], const char *in)
{
    unsigned n = 0;
    while (in && in[n] && n + 1 < CIUKI_PROC_NAME_MAX) { char c = in[n]; out[n] = c > 32 && c < 127 ? c : '_'; n++; }
    out[n] = 0;
}
static const char *shown(const struct process *p) { return p->name[0] ? p->name : "-"; }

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

enum { END_PROGRAMS, END_SERVICES, END_SSH, END_CLASSES };
static const char *const class_name[] = { "programs", "services", "ssh", "lineage", "holder" };
/* The console's shutdown screen (LOGON and its UI) stays up to show the
 * outcome, as Windows 98's shutdown screen does; it is ended only when a
 * refused preflight names it as the holder. */
static bool console_ui(const struct process *p)
{
    uint32_t role = security_system(p) ? security_role(p) : 0;
    return role == CIUKI_SECURITY_ROLE_LOGON || role == CIUKI_SECURITY_ROLE_LOGON_UI;
}
/* Applications first (every non-SYSTEM process: session programs, the
 * remote administrator's shell and what it runs, ciuki-update), then the
 * SYSTEM services, the SSH service last. */
static unsigned class_of(const struct process *p)
{
    if (!security_system(p)) return END_PROGRAMS;
    return security_role(p) == CIUKI_SECURITY_ROLE_SSHD ? END_SSH : END_SERVICES;
}

struct target { uint32_t pid; unsigned slot; };
static struct target targets[CIUKI_PROCESS_MAX]; /* power_running serializes callers */
static bool target_alive(const struct target *t)
{
    struct process *p = proc_reserved_at_slot(t->slot);
    return p && p->pid == t->pid && p->state != PROC_ZOMBIE;
}
static unsigned wait_targets(unsigned count, uint64_t end, unsigned *polls)
{
    for (;;) {
        unsigned left = 0;
        for (unsigned i = 0; i < count; i++) left += target_alive(&targets[i]);
        if (!left || deadline_passed(end)) return left;
        proc_notify();                  /* PID 1 collects: descriptors and cwd close there */
        task_sleep_ms(POWER_END_POLL_MS);
        (*polls)++;
    }
}
static void holdouts(const char *stage, unsigned count)
{
    for (unsigned i = 0; i < count; i++) if (target_alive(&targets[i])) {
        struct process *p = proc_reserved_at_slot(targets[i].slot);
        klog("[power] end holdout stage=%s pid=%u process=%s state=%u", stage, p->pid, shown(p), (unsigned)p->state);
    }
}
static unsigned add_target(unsigned count, struct process *p, unsigned slot, const char *stage, unsigned attempt)
{
    if (p->state == PROC_LIVE) {
        klog("[power] end stage=%s pid=%u process=%s attempt=%u", stage, p->pid, shown(p), attempt);
        proc_stop(p, 0, SIGKILL);
    }
    targets[count] = (struct target){ p->pid, slot };
    return count + 1;
}

/* Interactive sessions with no lineage member end as LOGON would end them
 * (security_session_end: their processes stop; PID 1 drains their DOS VMs
 * and Win32 session objects, which hold VFS handles of their own). The
 * requester's own session (the desktop's) keeps its orderly path. */
static unsigned end_sessions(const uint32_t *keep, unsigned kept)
{
    uint32_t sessions[SESSIONS_MAX], kept_sessions[LINEAGE_MAX];
    unsigned ended = 0;
    for (unsigned i = 0; i < kept; i++) {
        struct process *p = find_pid(keep[i]);
        const struct ciuki_credential *c = p ? security_credential(p) : 0;
        kept_sessions[i] = c ? c->session_id : 0;
    }
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX && ended < SESSIONS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        if (!p || !p->published || p->state != PROC_LIVE || kept_at(keep, kept, p->pid) >= 0) continue;
        const struct ciuki_credential *c = security_credential(p);
        uint32_t id = c ? c->session_id : 0;
        if (!id || kept_at(kept_sessions, kept, id) >= 0 || kept_at(sessions, ended, id) >= 0) continue;
        uint32_t state = 0;
        int e = security_session_end(id, true, &state);
        klog("[power] end session=%u state=%u result=%d", id, state, e);
        sessions[ended++] = id;
    }
    return ended;
}

unsigned power_end_applications(struct process *caller, unsigned attempt)
{
    __atomic_store_n(&gate, true, __ATOMIC_RELEASE);
    uint32_t keep[LINEAGE_MAX];
    unsigned kept = lineage(caller, keep);
    struct process *sup = proc_supervisor();
    uint64_t end = deadline_after_ms(power_end_wait_ms);
    unsigned polls = 0, ended = 0, left = 0;
    unsigned sessions = end_sessions(keep, kept);
    for (unsigned cls = 0; cls < END_CLASSES; cls++) {
        unsigned count = 0;
        for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
            struct process *p = proc_reserved_at_slot(i);
            if (!p || p == sup || !p->published || kept_at(keep, kept, p->pid) >= 0) continue;
            /* A process already stopping (a session end above) is waited
             * for with the programs; no class test on a revoked subject. */
            bool match = p->state == PROC_LIVE ? class_of(p) == cls && !console_ui(p) :
                         p->state == PROC_STOPPING && cls == END_PROGRAMS;
            if (match) count = add_target(count, p, i, class_name[cls], attempt);
        }
        ended += count;
        unsigned still = wait_targets(count, end, &polls);
        if (still) holdouts(class_name[cls], count);
        left += still;
    }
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
                    if (proc_reserved_at_slot(i) == p) { count = add_target(count, p, i, stage, attempt); break; }
            }
            ended += count;
            unsigned still = wait_targets(count, deadline_after_ms(power_end_wait_ms), &polls);
            if (still) holdouts(stage, count);
            left += still;
        }
    }
    klog("[power] end attempt=%u requester=%u sessions=%u ended=%u left=%u waited_ms=%u",
         attempt, caller ? caller->pid : 0, sessions, ended, left, polls * POWER_END_POLL_MS);
    return left;
}
