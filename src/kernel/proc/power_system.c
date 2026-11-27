/* SPDX-License-Identifier: GPL-2.0-only
 * fx-sshfix round 2 (docs/design/ssh-admin.md 5.9, power-policy.md 22): the
 * system power manager's sleep request, call 73 CIUKI_POWER_SYSTEM (abi.h).
 *
 * On Windows a power transition belongs to the system, not to the
 * interactive desktop: before it sleeps the system "notifies applications
 * and drivers of the pending transition" (System power states), with
 * WM_POWERBROADCAST PBT_APMQUERYSUSPEND (an application may refuse; lParam
 * bit 0 clear: "the application must prepare without user interaction")
 * and PBT_APMSUSPEND, and it asks for the password when the computer
 * resumes (Windows 98 Resource Kit, "Prompt for password when computer goes
 * off standby"; Power Policy CSP RequirePasswordWhenComputerWakes*). An
 * administrator's SHUTDOWN /H or /STANDBY over SSH therefore works in every
 * console state:
 *  - a console session whose desktop runs (its own user or another, locked
 *    or not): the request is posted to that desktop, which claims it and
 *    runs its own Stand by sequence (query, suspend, the trusted resume
 *    gate, call 73 STANDBY/HIBERNATE, resume) and reports the outcome;
 *  - nobody logged on: the kernel sleeps itself (the logon screen stays);
 *  - a console session starting or ending: EBUSY, try again.
 * fx-sshfix round 3: CIUKI_POWER_SYSTEM_FORCE (SHUTDOWN /H /F, /STANDBY /F;
 * Windows shutdown /f "Forces running applications to close without
 * warning users") makes the desktop skip PBT_APMQUERYSUSPEND: no program is
 * asked or can refuse, every one still gets PBT_APMSUSPEND (Windows'
 * forced suspend, SetSystemPowerState's ForceFlag: the system "suspends
 * operation immediately" rather than "requests permission from all
 * applications and device drivers"; PBT_APMSUSPEND is "typically" sent
 * after the query). The kernel carries and logs the flag.
 * One request at a time; every request, claim, outcome and refusal is in
 * the kernel log ("[power] system ..."); the refusals any process can cause
 * are rate limited as the security audit is (10 lines per 5 s). */
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/process.h>
#include <ciuki/security.h>
#include <ciuki/security_device.h>
#include <ciuki/session_events.h>
#include <ciuki/uaddr.h>
#include <ciuki/power_system.h>

#define PSYS_RUNNING_MS 120000u   /* awake time a claimed request may take before it is given up */
#define PSYS_SLEPT_MS 30000u      /* after the desktop's own STANDBY/HIBERNATE returned */
#define PSYS_LIMIT_MS 5000u
#define PSYS_LIMIT_BURST 10u

static struct {
    uint32_t serial, state, route, action, flags;
    int32_t result;
    uint32_t requester_uid, requester_pid;
    uint32_t console_session, console_uid, console_state;
    uint32_t desktop_pid;
    uint64_t since;   /* g_ticks of the last transition */
    bool slept;
    int32_t sleep_result;
} psys;
static uint32_t psys_serial;
static struct { uint64_t begin; unsigned lines, suppressed; } psys_limit;

static const char *psys_action_name(uint32_t action) { return action == CIUKI_POWER_HIBERNATE ? "hibernate" : "standby"; }
static const char *psys_console_name(uint32_t state)
{ return state == CIUKI_SECURITY_CONSOLE_USER ? "unlocked" : state == CIUKI_SECURITY_CONSOLE_TRUSTED ? "locked" : "none"; }
static uint32_t psys_caller_uid(const struct process *p)
{ const struct ciuki_credential *c = p ? security_credential(p) : 0; return c ? c->uid : CIUKI_UID_INVALID; }
/* Linux ___ratelimit defaults, as security.c's audit_allowed. */
static int psys_refused(const struct process *p, uint32_t op, int error, const char *why)
{
    uint64_t now = g_ticks;
    if (psys_limit.lines && now - psys_limit.begin >= PSYS_LIMIT_MS) {
        if (psys_limit.suppressed)
            klog("[power] system request audit: %u lines suppressed in %u ms", psys_limit.suppressed, PSYS_LIMIT_MS);
        psys_limit.lines = psys_limit.suppressed = 0;
    }
    if (!psys_limit.lines) psys_limit.begin = now;
    if (psys_limit.lines < PSYS_LIMIT_BURST) {
        psys_limit.lines++;
        klog("[power] system request refused: op=%u uid=%u pid=%u error=%d: %s", op, psys_caller_uid(p), p ? p->pid : 0, error, why);
    } else if (psys_limit.suppressed != UINT32_MAX) psys_limit.suppressed++;
    return error;
}
static void psys_end(int32_t result, const char *why)
{
    psys.state = CIUKI_POWER_SYSTEM_ENDED; psys.result = result; psys.since = g_ticks;
    klog("[power] system %s request %u result=%d%s%s", psys_action_name(psys.action), psys.serial, result, why ? ": " : "", why ? why : "");
}
/* security_power_console plus the interim desktop of a bootstrap session
 * (no role: PID 1's desktop of that session, security_device_desktop); a
 * console session without a desktop is starting. */
static void psys_console(struct power_console *c)
{
    security_power_console(c);
    if (!c->desktop && c->bootstrap) {
        struct process *d = proc_find(supervisor_desktop_pid());
        if (d && d->state == PROC_LIVE && security_device_desktop(d) && security_credential(d)->session_id == c->session) c->desktop = d;
    }
    if (c->session && !c->desktop) c->changing = true;
}
static bool psys_desktop_current(void)
{
    struct power_console c; psys_console(&c);
    return c.desktop && c.desktop->pid == psys.desktop_pid;
}
/* A request whose desktop is gone, or that outlived its bound, ends here. */
static void psys_settle(void)
{
    if (psys.route != CIUKI_POWER_SYSTEM_DESKTOP) return;
    uint64_t age = g_ticks - psys.since;
    if (psys.state == CIUKI_POWER_SYSTEM_POSTED) {
        if (!psys_desktop_current()) psys_end(-EPIPE, "the console desktop ended before it took the request");
        else if (age >= CIUKI_POWER_SYSTEM_CLAIM_MS) psys_end(-ETIMEDOUT, "the console desktop did not take the request");
    } else if (psys.state == CIUKI_POWER_SYSTEM_RUNNING) {
        if (!psys_desktop_current()) psys_end(psys.slept ? psys.sleep_result : -EPIPE, "the console desktop ended during its sequence");
        else if (psys.slept && age >= PSYS_SLEPT_MS) psys_end(psys.sleep_result, "the console desktop did not report the end of its sequence");
        else if (!psys.slept && age >= PSYS_RUNNING_MS) psys_end(-ETIMEDOUT, "the console desktop did not finish its sequence");
    }
}
static void psys_fill(struct ciuki_power_system *r)
{
    r->action = psys.action; r->serial = psys.serial; r->state = psys.state; r->route = psys.route; r->result = psys.result;
    r->console_session = psys.console_session; r->console_uid = psys.console_uid; r->console_state = psys.console_state;
    r->requester_uid = psys.requester_uid; r->requester_pid = psys.requester_pid;
    r->flags = psys.flags;
}
/* The SSH service's lineage: every hop a live administrator or SYSTEM
 * process reaching the service (security_sshd_lineage, power.c's
 * REBOOT/OFF route); a REMOTE member whose session is closing is not live. */
static bool psys_requester(const struct process *p) { return p && security_sshd_lineage(p); }
static bool psys_console_desktop(const struct process *p)
{
    struct power_console c; psys_console(&c);
    return p && c.desktop == p && security_device_desktop(p);
}
static int psys_request(struct process *p, struct ciuki_power_system *r)
{
    if (!psys_requester(p)) return psys_refused(p, r->op, -EPERM, "not an administrator of the SSH service");
    if (r->action != CIUKI_POWER_STANDBY && r->action != CIUKI_POWER_HIBERNATE)
        return psys_refused(p, r->op, -EINVAL, "the action is neither stand by nor hibernate");
    if (r->flags & ~CIUKI_POWER_SYSTEM_FORCE) return psys_refused(p, r->op, -EINVAL, "unknown request flags");
    psys_settle();
    if (psys.state == CIUKI_POWER_SYSTEM_POSTED || psys.state == CIUKI_POWER_SYSTEM_RUNNING)
        return psys_refused(p, r->op, -EBUSY, "another system power request is running");
    uint32_t can = power_sleep_capabilities ? power_sleep_capabilities() : 0;
    if (!(can & (r->action == CIUKI_POWER_HIBERNATE ? CIUKI_POWER_CAN_HIBERNATE : CIUKI_POWER_CAN_STANDBY)))
        return psys_refused(p, r->op, -ENOTSUP, r->action == CIUKI_POWER_HIBERNATE ? "hibernation is not supported by this computer" :
                       "stand by is not supported by this computer");
    struct power_console c; psys_console(&c);
    if (c.changing) return psys_refused(p, r->op, -EBUSY, "the console session is starting or ending");
    uint32_t flags = irq_save();
    if (psys.state == CIUKI_POWER_SYSTEM_POSTED || psys.state == CIUKI_POWER_SYSTEM_RUNNING) {
        irq_restore(flags);
        return psys_refused(p, r->op, -EBUSY, "another system power request is running");
    }
    if (!++psys_serial) ++psys_serial;
    psys.serial = psys_serial; psys.action = r->action; psys.flags = r->flags; psys.result = 0; psys.slept = false; psys.sleep_result = 0;
    psys.requester_uid = psys_caller_uid(p); psys.requester_pid = p->pid;
    psys.console_session = c.session; psys.console_uid = c.uid; psys.console_state = c.state;
    psys.since = g_ticks;
    psys.route = c.desktop ? CIUKI_POWER_SYSTEM_DESKTOP : CIUKI_POWER_SYSTEM_DIRECT;
    psys.state = c.desktop ? CIUKI_POWER_SYSTEM_POSTED : CIUKI_POWER_SYSTEM_RUNNING;
    psys.desktop_pid = c.desktop ? c.desktop->pid : 0;
    irq_restore(flags);
    if (c.desktop) {
        klog("[power] system %s request %u by uid=%u pid=%u: console session=%u uid=%u %s, asked the console desktop pid=%u%s",
             psys_action_name(psys.action), psys.serial, psys.requester_uid, p->pid, c.session, c.uid, psys_console_name(c.state), psys.desktop_pid,
             (psys.flags & CIUKI_POWER_SYSTEM_FORCE) ? " (forced: programs are not asked)" : "");
        if (session_event_signal) session_event_signal(SESSION_POWER);   /* the desktop's power poll runs now */
    } else {
        klog("[power] system %s request %u by uid=%u pid=%u: nobody is logged on at the console, the kernel sleeps%s",
             psys_action_name(psys.action), psys.serial, psys.requester_uid, p->pid,
             (psys.flags & CIUKI_POWER_SYSTEM_FORCE) ? " (forced)" : "");
        psys_end(power_sleep_now ? power_sleep_now(psys.action) : -ENOSYS, 0);
    }
    psys_fill(r);
    return 0;
}
static int psys_status(struct process *p, struct ciuki_power_system *r, bool cancel)
{
    if (!psys_requester(p)) return psys_refused(p, r->op, -EPERM, "not an administrator of the SSH service");
    psys_settle();
    if (!r->serial || r->serial != psys.serial) return -ENOENT;
    if (psys_caller_uid(p) != psys.requester_uid) return psys_refused(p, r->op, -EPERM, "not the requester");
    if (cancel) {
        if (psys.state == CIUKI_POWER_SYSTEM_RUNNING) return -EBUSY;
        if (psys.state != CIUKI_POWER_SYSTEM_POSTED) return -EALREADY;   /* it ended first: STATUS tells how */
        psys_end(-ECANCELED, "cancelled by the requester");
    }
    psys_fill(r);
    return 0;
}
static int psys_claim(struct process *p, struct ciuki_power_system *r)
{
    if (!psys_console_desktop(p)) {
        if (security_device_desktop(p)) return -ENOENT;   /* a desktop not at the console: nothing for it */
        return psys_refused(p, r->op, -EPERM, "not the console session's desktop");
    }
    psys_settle();
    if (psys.state != CIUKI_POWER_SYSTEM_POSTED || psys.route != CIUKI_POWER_SYSTEM_DESKTOP || psys.desktop_pid != p->pid) return -ENOENT;
    psys.state = CIUKI_POWER_SYSTEM_RUNNING; psys.since = g_ticks;
    klog("[power] system %s request %u taken by the console desktop pid=%u", psys_action_name(psys.action), psys.serial, p->pid);
    psys_fill(r);
    return 0;
}
static int psys_done(struct process *p, struct ciuki_power_system *r)
{
    if (!psys_console_desktop(p)) return security_device_desktop(p) ? -ENOENT : psys_refused(p, r->op, -EPERM, "not the console session's desktop");
    if (r->result > 0 || r->result < -4095) return -EINVAL;
    psys_settle();
    if (psys.state != CIUKI_POWER_SYSTEM_RUNNING || psys.route != CIUKI_POWER_SYSTEM_DESKTOP || psys.desktop_pid != p->pid ||
        r->serial != psys.serial) return -ENOENT;
    psys_end(r->result, "reported by the console desktop");
    psys_fill(r);
    return 0;
}
int power_system_op(struct process *p, struct ciuki_power_system *r)
{
    switch (r->op) {
    case CIUKI_POWER_SYSTEM_REQUEST: return psys_request(p, r);
    case CIUKI_POWER_SYSTEM_STATUS: return psys_status(p, r, false);
    case CIUKI_POWER_SYSTEM_CANCEL: return psys_status(p, r, true);
    case CIUKI_POWER_SYSTEM_CLAIM: return psys_claim(p, r);
    case CIUKI_POWER_SYSTEM_DONE: return psys_done(p, r);
    default: return -EINVAL;
    }
}
void power_system_slept(const struct process *p, uint32_t action, int32_t result)
{
    if (!p || psys.state != CIUKI_POWER_SYSTEM_RUNNING || psys.route != CIUKI_POWER_SYSTEM_DESKTOP || p->pid != psys.desktop_pid) return;
    psys.slept = true; psys.sleep_result = result; psys.since = g_ticks;
    klog("[power] system %s request %u: the console desktop pid=%u called %s result=%d", psys_action_name(psys.action), psys.serial, p->pid,
         psys_action_name(action), result);
}
int32_t power_system_call(uint32_t address, uint32_t bytes)
{
    struct ciuki_power_system r;
    if (bytes != sizeof(r)) return -EINVAL;
    int e = copy_from_user(&r, address, sizeof(r));
    if (e) return e;
    if (r.version != CIUKI_POWER_SYSTEM_VERSION || r.size != sizeof(r) || r.reserved[0] || r.reserved[1]) return -EINVAL;
    e = power_system_op(proc_current(), &r);
    return e ? e : copy_to_user(address, &r, sizeof(r));
}
