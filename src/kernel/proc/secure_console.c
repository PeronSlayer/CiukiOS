/* sec-k07: the real backend of the k01 secure-console coordinator.
 *
 * Research (recorded with links in docs/validation/sec-k07.md):
 * - Microsoft "Initializing Winlogon" / "Responsibilities of Winlogon":
 *   Winlogon registers Ctrl+Alt+Delete as the secure attention sequence
 *   before other processes can hook it and switches WinSta0 to its own
 *   Winlogon desktop, so logon/unlock UI is invisible to applications.
 * - WlxLoggedOnSAS / WlxWkstaLockedSAS: SAS while logged on opens the
 *   security options; SAS while locked leads to the unlock dialog only.
 * - "Logging Off" / ExitWindowsEx(EWX_LOGOFF): every process of the logon
 *   session is shut down before the user is logged off.
 * CiukiOS keeps the frozen call-101 ABI: security.c owns states, epochs and
 * cookies; this file only performs nonblocking device-domain transitions,
 * the deferred physical attention, the neutral frame and session drain.
 *
 * Descriptor layout (SESSION_LAUNCH): 0..2 and 3 are one private session
 * console (writes to the session log, reads EOF); the desktop gets a
 * suspended display/input pair, w32srv a kernel notification channel.
 * LOGON_UI gets the same console plus the trusted display/input pair.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/security.h>
#include <ciuki/desktop.h>
#include <ciuki/files.h>
#include "../fs/network_runtime.h"
#pragma weak network_session_restore
#pragma weak network_session_end
#pragma weak network_sessions_reap /* fx-sshfix: REMOTE sessions end without this drain */

extern int files_session_console(struct process *, int32_t *) __attribute__((weak));
extern unsigned dosvm_session_revoke(uint32_t) __attribute__((weak));
/* fx-sessionr3: VMs of a session not yet contained (dosvm_client.c). */
extern unsigned dosvm_session_running(uint32_t) __attribute__((weak));
extern unsigned w32_session_revoke(uint32_t) __attribute__((weak));
/* sec-user-04: a closing session's joystick preferences return to the
 * machine store (sec-user-05's per-user scope, drivers/joystick_settings.c). */
extern void joystick_settings_session_end(uint32_t) __attribute__((weak));
#pragma weak channel_kernel_endpoint
#pragma weak channel_kernel_notify

struct secure_record {
    uint32_t session, grant_generation, retained;
    uint32_t dos_retained, w32_retained; /* fx-sessionr3: the last pass's split */
    bool drained;
    struct proc_object *service; /* kernel end of the w32srv notification */
};
static struct secure_record records[CIUKI_SECURITY_SESSION_MAX];
static uint32_t attention_pending;
static int attention_result;
static uint64_t attention_handled, drain_passes;
/* fx-sessionr3 (contract "Forced session end and contained leftovers"):
 * one entry per session that went DEAD by a forced end with something
 * left; PID 1 repeats its drain until every count is zero. */
struct secure_leftover {
    uint32_t session, processes, dos_vms, win32_objects;
    uint64_t next_reinterrupt, next_record;   /* fx-sessionr3 E */
};
static struct secure_leftover leftovers[SECURE_LEFTOVER_SESSIONS];
static uint32_t forced_ends, leftovers_released, logon_refusals, logon_delays;
/* fx-sessionr3 D2: a forced end with leftovers found the table full. Its
 * leftovers are not tracked, so logons stay refused until restart. */
static bool leftover_overflow;
static uint64_t delay_logged;
#define LEFTOVER_REINTERRUPT_MS 5000u
#define LEFTOVER_RECORD_MS 60000u
static void leftover_sums(uint32_t *sessions, uint32_t *processes, uint32_t *vms, uint32_t *w32)
{
    *sessions = *processes = *vms = *w32 = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(leftovers); i++) {
        if (!leftovers[i].session) continue;
        ++*sessions; *processes += leftovers[i].processes;
        *vms += leftovers[i].dos_vms; *w32 += leftovers[i].win32_objects;
    }
}

static struct secure_record *record_for(uint32_t session, bool create)
{
    struct secure_record *free_slot = 0;
    if (!session) return 0;
    for (unsigned i = 0; i < ARRAY_SIZE(records); i++) {
        if (records[i].session == session) return &records[i];
        if (!records[i].session && !free_slot) free_slot = &records[i];
    }
    if (!create || !free_slot) return 0;
    *free_slot = (struct secure_record){ .session = session };
    return free_slot;
}

static int k07_prepare(struct process *child, uint32_t purpose, struct ciuki_security_launch *l)
{
    const struct ciuki_credential *c = security_credential(child);
    if (!child || child->published || child->state != PROC_PREPARING || !c || !c->session_id ||
        c->session_id != l->session_id) return -EACCES;
    if (purpose != CIUKI_SECURITY_LAUNCH_DESKTOP && purpose != CIUKI_SECURITY_LAUNCH_W32SRV) return -EINVAL;
    struct secure_record *r = record_for(c->session_id, true);
    if (!r) return -EAGAIN;
    if(network_session_restore && child->cwd) {
        struct px_node *cwd=child->cwd;
        int restore=network_session_restore(cwd->space->vfs,child->subject);
        if(restore && restore!=-ENODEV) klog("[net] logon restore errno=%d",restore);
    }
    int32_t console = -1;
    int err = files_session_console ? files_session_console(child, &console) : -EIO;
    if (err) return err;
    l->child_console_fd = console;
    if (purpose == CIUKI_SECURITY_LAUNCH_DESKTOP) {
        int32_t fds[2];
        err = grants_install_session(child, c->session_id, fds);
        if (!err) { l->child_display_fd = fds[0]; l->child_input_fd = fds[1]; }
        return err;
    }
    struct proc_object *end = 0;
    int32_t fd = -1;
    err = channel_kernel_endpoint ? channel_kernel_endpoint(child, &fd, &end) : -EIO;
    if (err) return err;
    if (r->service) r->service->release(r->service);
    r->service = end;
    l->child_service_fd = fd;
    return 0;
}
static int k07_conceal(uint32_t session, uint32_t grant_generation)
{
    struct secure_record *r = record_for(session, false);
    if (r && grant_generation > r->grant_generation) r->grant_generation = grant_generation;
    return grants_console_conceal(session);
}
static int k07_activate(uint32_t session, uint32_t grant_generation)
{
    struct secure_record *r = record_for(session, false);
    if (!r) return -ESRCH;
    if (grant_generation <= r->grant_generation) return -EAGAIN; /* fresh lease generation only */
    int err = grants_console_activate(session);
    if (!err) r->grant_generation = grant_generation;
    return err;
}
static void k07_release(uint32_t session)
{
    grants_console_release(session);
    struct secure_record *r = record_for(session, false);
    if (!r) return;
    struct proc_object *service = r->service;
    *r = (struct secure_record){ 0 };
    if (service) service->release(service);
}
static int k07_trusted(struct process *p)
{
    int32_t console = -1, fds[2];
    int err = files_session_console ? files_session_console(p, &console) : -EIO;
    return err ? err : grants_install_trusted(p, fds);
}
const struct security_grant_ops secure_console_ops = {
    k07_prepare, k07_conceal, k07_activate, k07_release, k07_trusted
};

/* Producer side (merged input queue). Armed only once a kernel LOGON role
 * has been registered (sticky for the boot); the interim desktop keeps its
 * Task Manager behaviour. Never blocks: PID 1 performs the transition. */
bool security_attention_armed(void) { return security_roles_active(); }
extern void display_present_attention(void) __attribute__((weak));
void security_attention_physical(void)
{
    /* fx-q3front: a full-screen present lease ends on the secure attention
     * (display worker, not PID 1): Ctrl+Alt+Delete always reaches the
     * trusted console even while a game holds the display. */
    if (display_present_attention) display_present_attention();
    uint32_t f = irq_save();
    if (attention_pending != UINT32_MAX) attention_pending++;
    irq_restore(f);
    proc_notify();
}
/* sec-k08 (lead decision U4-3): a firmware-initiated suspend or resume
 * (core/power_source.c) conceals the session through the same deferred
 * entry as Ctrl+Alt+Delete; LOGON's watch sees the moved gate and the call-73
 * resume count, then locks (an owner with a password) or restores. Armed
 * only once LOGON is registered; the interim desktop keeps its own path. */
static uint32_t resume_pending;
static uint64_t resume_handled;
void security_attention_resume(void)
{
    if (!security_attention_armed()) return;
    uint32_t f = irq_save();
    if (resume_pending != UINT32_MAX) resume_pending++;
    irq_restore(f);
    proc_notify();
}
/* COLLECT keeps a session CLOSING until a PID 1 pass found no DOS VM or
 * Win32 session object left. Nonblocking; registers a CLOSING session only.
 * fx-sessionr3 (review finding 6): power_end.c asks about the sessions it
 * ended, DEAD ones included; a record created for a DEAD session was never
 * released (k07_release runs at the DEAD transition only) and the four
 * records then refused every later logoff's drain ("1": retained for ever). */
unsigned secure_session_retained(uint32_t session)
{
    struct secure_record *r = record_for(session, false);
    if (!r) {
        uint32_t state = 0;
        if (!session || security_session_query(proc_supervisor(), session, &state) ||
            state != CIUKI_SECURITY_SESSION_CLOSING) return 0;
        r = record_for(session, true);
    }
    if (!r) return 1;
    if (r->drained) return 0;
    proc_notify();
    return r->retained ? r->retained : 1;
}
void secure_service_notify(uint32_t session)
{
    struct secure_record *r = record_for(session, false);
    if (!r || !r->service || !channel_kernel_notify) return;
    const uint32_t words[4] = { 1, 1, session, 0 }; /* version, ACCEPT_PENDING, session */
    (void)channel_kernel_notify(r->service, words, sizeof(words));
}
/* fx-sessionr3 review finding 2: a forced end must not wait for an owner
 * call that never returns, but no VM of the ended session may keep running
 * or keep the screen or the input focus. Nonblocking. */
unsigned secure_session_uncontained(uint32_t session)
{
    return dosvm_session_running ? dosvm_session_running(session) : 0;
}
void secure_session_leaked(uint32_t session, unsigned processes)
{
    struct secure_record *r = record_for(session, false);
    uint32_t vms = r ? r->dos_retained : 0, w32 = r ? r->w32_retained : 0;
    forced_ends++;
    if (!processes && !vms && !w32) {
        klog("[security] session %u forced end: nothing left forced_ends=%u", session, forced_ends);
        return;
    }
    struct secure_leftover *slot = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(leftovers) && !slot; i++)
        if (!leftovers[i].session || leftovers[i].session == session) slot = &leftovers[i];
    if (slot) *slot = (struct secure_leftover){ session, processes, vms, w32,
                                                g_ticks + LEFTOVER_REINTERRUPT_MS, g_ticks + LEFTOVER_RECORD_MS };
    else leftover_overflow = true;   /* sticky: refuses logons until restart */
    uint32_t n, sp, sv, sw; leftover_sums(&n, &sp, &sv, &sw);
    klog("[security] session %u ended with leftovers processes=%u dos_vms=%u win32_objects=%u kept=%d "
         "outstanding sessions=%u processes=%u dos_vms=%u win32_objects=%u forced_ends=%u overflow=%d",
         session, processes, vms, w32, slot != 0, n, sp, sv, sw, forced_ends, (int)leftover_overflow);
}
/* fx-sessionr3: a DEAD session whose record a leftover entry may keep. */
bool secure_session_leftover(uint32_t session)
{
    if (!session) return false;
    for (unsigned i = 0; i < ARRAY_SIZE(leftovers); i++) if (leftovers[i].session == session) return true;
    return false;
}
/* fx-sessionr3 (re-review C): restart required only when leftovers are the
 * cause. A table filled by DEAD records that ordinary holders still
 * reference (a DOS identity, a channel peer, a settings store) answers
 * EBUSY: those references go away by themselves and LOGON retries. */
int secure_session_admit(unsigned free_slots, unsigned transient_held)
{
    uint32_t n, sp, sv, sw; leftover_sums(&n, &sp, &sv, &sw);
    const char *why = leftover_overflow ? "leftover-table-overflow" :
        n >= SECURE_LEFTOVER_SESSIONS ? "leftover-table-full" :
        sp >= SECURE_LEFTOVER_PROCESSES ? "leftover-processes" :
        sv >= SECURE_LEFTOVER_DOS_VMS ? "leftover-dos-vms" :
        sw >= SECURE_LEFTOVER_WIN32 ? "leftover-win32-objects" : 0;
    if (!why && !free_slots) {
        if (transient_held) {
            logon_delays++;
            if (!delay_logged || g_ticks - delay_logged >= 1000) {
                delay_logged = g_ticks ? g_ticks : 1;
                klog("[security] logon delayed: session records still referenced held=%u leftover_sessions=%u delays=%u",
                     transient_held, n, logon_delays);
            }
            return -EBUSY;
        }
        why = "leftover-session-records";
    }
    if (!why) return 0;
    logon_refusals++;
    klog("[security] logon refused: restart required reason=%s free_slots=%u leftover_sessions=%u processes=%u "
         "dos_vms=%u win32_objects=%u refusals=%u", why, free_slots, n, sp, sv, sw, logon_refusals);
    return -ENOSPC;
}
void secure_console_stats(struct secure_console_stats *out)
{
    uint32_t f = irq_save();
    uint32_t n, sp, sv, sw; leftover_sums(&n, &sp, &sv, &sw);
    *out = (struct secure_console_stats){ .attention_pending = attention_pending,
        .attention_handled = attention_handled, .drain_passes = drain_passes,
        .attention_result = attention_result, .forced_ends = forced_ends, .leftover_sessions = n,
        .leftover_processes = sp, .leftover_dos_vms = sv, .leftover_win32_objects = sw,
        .leftovers_released = leftovers_released, .logon_refusals = logon_refusals,
        .logon_delays = logon_delays, .leftover_overflow = leftover_overflow };
    irq_restore(f);
}
/* PID 1: repeat the drain of every leftover entry; clear it once nothing
 * of that session is left (the stuck call unwound, the VM was destroyed,
 * the last Win32 handle was closed). May yield (dosvm_session_revoke). */
static void leftovers_poll(void)
{
    for (unsigned i = 0; i < ARRAY_SIZE(leftovers); i++) {
        uint32_t session = leftovers[i].session;
        if (!session) continue;
        unsigned vms = dosvm_session_revoke ? dosvm_session_revoke(session) : 0;
        unsigned w32 = w32_session_revoke ? w32_session_revoke(session) : 0;
        unsigned processes = security_session_members(session);
        if (leftovers[i].session != session) continue; /* changed while the drain yielded */
        leftovers[i].processes = processes; leftovers[i].dos_vms = vms; leftovers[i].win32_objects = w32;
        /* fx-sessionr3 E: a stuck member's wake-up can be lost again; the
         * interruption is repeated about every 5 s, recorded once a minute. */
        if (processes && g_ticks >= leftovers[i].next_reinterrupt) {
            leftovers[i].next_reinterrupt = g_ticks + LEFTOVER_REINTERRUPT_MS;
            unsigned stopping = 0, threads = security_session_reinterrupt(session, &stopping);
            if (g_ticks >= leftovers[i].next_record) {
                leftovers[i].next_record = g_ticks + LEFTOVER_RECORD_MS;
                klog("[security] session %u leftover re-interrupted processes=%u threads_in_call=%u",
                     session, stopping, threads);
            }
        }
        if (processes || vms || w32) continue;
        leftovers[i] = (struct secure_leftover){ 0 };
        leftovers_released++;
        klog("[security] session %u leftovers released released=%u", session, leftovers_released);
    }
}
/* PID 1 only (supervisor_poll): may yield, never under a security lock. */
void secure_console_poll(void)
{
    uint32_t f = irq_save();
    uint32_t pending = attention_pending;
    attention_pending = 0;
    irq_restore(f);
    if (pending) {
        attention_result = security_console_attention(CIUKI_SECURITY_SECURE_ATTENTION);
        attention_handled++;
        klog("[security] secure attention source=keyboard result=%d", attention_result);
    }
    f = irq_save(); pending = resume_pending; resume_pending = 0; irq_restore(f);   /* sec-k08 */
    if (pending) {
        int r = security_console_attention(CIUKI_SECURITY_SECURE_ATTENTION);
        resume_handled++;
        klog("[security] secure attention source=resume result=%d handled=%llu", r, (unsigned long long)resume_handled);
    }
    (void)grants_console_neutral();
    for (unsigned i = 0; i < ARRAY_SIZE(records); i++) {
        uint32_t session = records[i].session, state = 0;
        if (!session) continue;
        /* fx-sessionr3: a record whose session is gone (DEAD, or a record
         * left by an older path) is released here instead of holding one of
         * the four slots for the rest of the boot. */
        if (security_session_query(proc_supervisor(), session, &state) ||
            state == CIUKI_SECURITY_SESSION_DEAD) {
            if (records[i].session == session) k07_release(session);
            continue;
        }
        if (records[i].drained || state != CIUKI_SECURITY_SESSION_CLOSING) continue;
        unsigned retained = 0, dos = 0, w32 = 0;
        if (dosvm_session_revoke) dos = dosvm_session_revoke(session);
        if (w32_session_revoke) w32 = w32_session_revoke(session);
        retained = dos + w32;
        if (network_session_end) network_session_end(session);
        if (joystick_settings_session_end) joystick_settings_session_end(session); /* sec-user-04 */
        drain_passes++;
        /* The record may have been released while the drain yielded. */
        if (records[i].session != session) continue;
        records[i].retained = retained;
        records[i].dos_retained = dos; records[i].w32_retained = w32;
        records[i].drained = !retained;
        if (!retained) klog("[security] session drained session=%u passes=%llu", session, drain_passes);
    }
    leftovers_poll();
    if (network_sessions_reap) network_sessions_reap();
}
