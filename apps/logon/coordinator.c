/* SPDX-License-Identifier: MIT
 * LOGON coordinator (logon.h): trusted gate, authenticated session start,
 * lock/unlock, secure attention, Log Off collection and the logon screen's
 * power requests. Contract: docs/design/user-security-contract.md 4.1-4.4,
 * user-security-kernel.md "Sessions and logoff", A1-2 and the A2-3 table.
 *
 * Research (recorded with links in docs/validation/sec-user03.md): Windows XP
 * Winlogon owns the secure desktop, starts the shell only after the user's
 * profile is loaded (MSGINA WlxActivateUserShell), returns to the Welcome
 * screen after logoff, and shows the Windows Security options for
 * Ctrl+Alt+Del while logged on (WlxLoggedOnSAS) and only the unlock dialog
 * while locked (WlxWkstaLockedSAS). Log Off asks the user's programs first
 * (ExitWindowsEx EWX_LOGOFF, WM_QUERYENDSESSION/ENDSESSION_LOGOFF): here the
 * session's desktop runs that query/veto and then tells LOGON.
 */
#include "logon.h"
#include "../accounts/wire.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define NO_LINK 0xffffffffu
#define WATCH_MS 100u
#define POWER_PRESENT_MS 1000u

void lgn_note(struct lgn *g, const char *fmt, ...)
{
    va_list ap; va_start(ap,fmt);
    vsnprintf(g->log_line,sizeof(g->log_line),fmt,ap);
    va_end(ap);
    if (g->sys->log) g->sys->log(g->sys->ctx,g->log_line);
}
static uint64_t now_of(struct lgn *g) { return g->sys->now_ms(g->sys->ctx); }
static void changed(struct lgn *g) { g->state_generation++; }
static void session_event_reply(struct lgn *, unsigned, unsigned);
static void set_message(struct lgn *g, uint32_t message, int error)
{ g->message=message; g->error=error>0 ? -error : error; changed(g); }
/* sec-user-06: the trusted screen's mode, one serial record per change, so
 * the acceptance and security suites (tests/suites/acc-t23.json,
 * sec-users.json) follow Welcome, lock, the security menu and log-off from
 * LOGON itself rather than from screendumps. Mode names only. */
static const char *mode_name(uint32_t mode)
{
    static const char *const names[]={"none","starting","welcome","loading","hidden","locked","security",
                                      "ending","unavailable","power","enroll"};
    return mode<sizeof(names)/sizeof(names[0]) ? names[mode] : "other";
}
static void set_screen(struct lgn *g, uint32_t mode)
{
    /* A busy fence has no restoration cookie yet. Never publish its
     * interactive target with the previous console's correlation tuple. */
    if (g->enter_reason && (mode==LGN_MODE_SECURITY || mode==LGN_MODE_LOCKED)) {
        g->enter_mode=mode;
        return;
    }
    g->enter_mode=0;
    if (g->mode==mode) return;
    if (mode!=LGN_MODE_LOCKED) g->override=0;   /* sec-user-04: armed only on the locked screen */
    g->mode=mode; changed(g);
    if (mode==LGN_MODE_POWER) {
        g->power_presented=0;
        g->power_present_until=now_of(g)+POWER_PRESENT_MS;
    }
    lgn_note(g,"[logon] screen %s",mode_name(mode));   /* sec-user-06 */
    if (g->selftest && !g->selftest_returned && !g->selftest_return_at && mode==LGN_MODE_SECURITY)
        g->selftest_return_at=now_of(g)+3000;
}

/* ---- kernel calls --------------------------------------------------- */
static int session_query(struct lgn *g, uint32_t id, uint32_t *state, uint32_t *generation)
{
    struct ciuki_security_args a;
    int e=lgn_security(g,CIUKI_SECURITY_SESSION_QUERY,id,0,NULL,0,NULL,0,&a);
    if (!e) { *state=a.state; *generation=a.result; }
    return e;
}
/* SECURE_ENTER. Session 0 is the boot gate (ATTENTION only). EBUSY means
 * the kernel concealed but a fence is still draining: retry later. */
static int console_enter(struct lgn *g, uint32_t session, uint32_t reason)
{
    struct ciuki_security_console in, out;
    memset(&in,0,sizeof(in)); memset(&out,0,sizeof(out));
    in.version=1; in.size=64; in.session_id=session; in.reason=session ? reason : CIUKI_SECURITY_SECURE_ATTENTION;
    if (session) {
        uint32_t state=0, generation=0;
        int e=session_query(g,session,&state,&generation);
        if (e) return e;
        if (state!=CIUKI_SECURITY_SESSION_ACTIVE) return -ESRCH;
        in.session_generation=generation;
    }
    int e=lgn_security(g,CIUKI_SECURITY_SECURE_ENTER,session,0,&in,64,&out,64,NULL);
    if (e) {
        if (e==-EBUSY && session) { g->enter_reason=reason; g->next_enter=now_of(g)+LGN_POLL_MS; }
        return e;
    }
    if (session) {
        g->session.console=out; g->session.console_valid=1; g->session.generation=out.session_generation;
        if (g->enter_reason==reason) g->enter_reason=0;
        /* A completed protected resume has applied its lock. Do not let a
         * fresh SAS after unlock reuse the firmware association. */
        if (reason==CIUKI_SECURITY_SECURE_RESUME && out.authentication_required) g->resume_until=0;
    } else { g->boot=out; g->boot_valid=1; }
    changed(g);
    return 0;
}
/* Idempotent refresh of the current binding before a correlation check. */
static int gate_refresh(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    if (!s->phase) return console_enter(g,0,CIUKI_SECURITY_SECURE_ATTENTION);
    if (!s->console_valid || s->console.state!=CIUKI_SECURITY_CONSOLE_TRUSTED) return 0;
    return console_enter(g,s->id,s->console.reason);
}
/* SECURE_LEAVE with the exact cached tuple. The caller decides whether a
 * stale tuple may be refreshed (menu return) or not (an unlock proof). */
static int console_leave(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    if (!s->console_valid || s->console.state!=CIUKI_SECURITY_CONSOLE_TRUSTED) return -EAGAIN;
    struct ciuki_security_console in=s->console, out;
    in.state=0; memset(in.reserved,0,sizeof(in.reserved)); memset(&out,0,sizeof(out));
    int e=lgn_security(g,CIUKI_SECURITY_SECURE_LEAVE,s->id,0,&in,64,&out,64,NULL);
    lgn_wipe(&in,sizeof(in));
    if (e) return e;
    s->console=out; s->generation=out.session_generation; s->console_valid=1;
    changed(g);
    return 0;
}
static int menu_return(struct lgn *g)
{
    int e=console_leave(g);
    if (e==-EAGAIN && !gate_refresh(g)) e=console_leave(g);
    if (!e) { set_screen(g,LGN_MODE_HIDDEN); if (g->message==LGN_MSG_BLANK_LOCK) set_message(g,LGN_MSG_NONE,0); }
    return e;
}
static int session_end(struct lgn *g, uint32_t flags, uint32_t *state)
{
    struct ciuki_security_args a;
    int e=lgn_security(g,CIUKI_SECURITY_SESSION_END,g->session.id,flags,NULL,0,NULL,0,&a);
    if (!e) *state=a.state;
    return e;
}
static void begin_ending(struct lgn *g, uint32_t reason)
{
    struct lgn_session *s=&g->session;
    if (s->phase==LGN_ENDING) return;
    if (reason!=LGN_END_CRASH || s->end==LGN_END_CRASH) s->end=reason;
    s->phase=LGN_ENDING; s->next_poll=0; g->enter_reason=0; g->enter_mode=0;
    s->ending_at=now_of(g);
    set_screen(g,LGN_MODE_ENDING);
    lgn_note(g,"[logon] session %u ending reason=%u",s->id,s->end);
}

/* ---- session start ---------------------------------------------------- */
/* fx-diskresize: causes ScanDisk cannot change (the device, a policy, a
 * failed write path) offer no repair; every other cause offers "Run
 * ScanDisk now", or "Restart and repair" when the volume is not mounted. */
static int volume_fixed_cause(const char *cause)
{
    static const char *const fixed[]={"durability","write_protected","dmf_read_only","requested","active_fat_only",
                                      "write_error","device_quarantined","status_unavailable"};
    for (unsigned i=0;i<sizeof(fixed)/sizeof(fixed[0]);i++) if (!strncmp(cause,fixed[i],strlen(fixed[i]))) return 1;
    return 0;
}
static int volume_unmounted_cause(const char *cause)
{ return !strncmp(cause,"mount_failed",12) || !strncmp(cause,"metadata_unreadable",19); }
static uint32_t volume_message(const char *cause)
{
    if (!strncmp(cause,"status_unavailable",18)) return LGN_MSG_RO_STATUS;
    if (!strncmp(cause,"scandisk_skipped",16) || !strncmp(cause,"unproved_tails",14)) return LGN_MSG_RO_CHECK;
    if (!strncmp(cause,"mount_failed",12)) return LGN_MSG_RO_CHECK;
    if (!strncmp(cause,"fat_copies",10)) return LGN_MSG_RO_COPIES;
    if (!strncmp(cause,"durability",10)) return LGN_MSG_RO_DURABILITY;
    if (!strncmp(cause,"write_protected",15) || !strncmp(cause,"dmf_read_only",13)) return LGN_MSG_RO_PROTECTED;
    if (!strncmp(cause,"dirty",5) || !strncmp(cause,"lost_clusters",13)) return LGN_MSG_RO_CHECK;
    if (!strncmp(cause,"integrity_pending",17)) return LGN_MSG_RO_PENDING;
    if (!strncmp(cause,"requested",9) || !strncmp(cause,"active_fat_only",15)) return LGN_MSG_RO_REQUEST;
    if (!strncmp(cause,"io_flag",7) || !strncmp(cause,"write_error",11) ||
        !strncmp(cause,"metadata_unreadable",19) || !strncmp(cause,"device_quarantined",18)) return LGN_MSG_RO_IO;
    return LGN_MSG_RO_DISK;
}
static int volume_closed(struct lgn *g, int force)
{
    if (!g->sys->volume_readonly) return 0;
    uint64_t now=now_of(g);
    if (force || now>=g->volume_next) {
        char cause[80]={0};
        int e=g->sys->volume_readonly(g->sys->ctx,cause,sizeof(cause));
        cause[sizeof(cause)-1]=0;
        if (e<0) snprintf(cause,sizeof(cause),"status_unavailable error=%d",e); /* l10n-ignore: internal diagnostic, localized through volume_message */
        if (e) {
            if (!g->volume_message || strcmp(g->volume_reason,cause))
                lgn_note(g,"[logon] session start blocked: C: read-only cause=%s error=%d",cause,-EROFS);
            memcpy(g->volume_reason,cause,sizeof(cause));
            uint32_t message=volume_message(cause);
            /* A cause ScanDisk cannot change withdraws both offers. */
            if (volume_fixed_cause(cause) && (g->volume_scan || g->volume_repair)) {
                g->volume_scan=0; g->volume_repair=0; g->volume_percent=0; changed(g);
            }
            if (g->volume_scan) {
                /* The online repair this screen started: follow it. */
                uint32_t state=0, percent=0; int32_t result=0;
                int q=g->sys->scan ? g->sys->scan(g->sys->ctx,CIUKI_SCAN_QUERY,&state,&percent,&result) : -ENOSYS;
                int finished=!q && (state==CIUKI_SCAN_READY || (state==CIUKI_SCAN_SKIPPED && percent>=100));
                if (!q && (state==CIUKI_SCAN_CHECKING || (state==CIUKI_SCAN_SKIPPED && percent<100) || finished)) {
                    /* A finished check is reported before the read-only
                     * row clears: keep the progress until it does. */
                    if (finished || percent>100) percent=100;
                    if (percent!=g->volume_percent) { g->volume_percent=percent; changed(g); }
                    message=LGN_MSG_RO_SCANNING;
                } else {
                    lgn_note(g,"[logon] ScanDisk could not repair C: online: state=%u result=%d error=%d; offering Restart and repair",
                             state,result,q);
                    g->volume_scan=0; g->volume_percent=0; g->volume_repair=1; changed(g);
                }
            }
            if (!g->volume_scan && !g->volume_repair && volume_unmounted_cause(cause) && g->sys->scan_schedule) {
                g->volume_repair=1; changed(g);
            }
            if (!g->volume_scan && g->volume_repair) message=LGN_MSG_RO_REPAIR;
            g->volume_message=message;
        } else {
            if (g->volume_scan || g->volume_repair) lgn_note(g,"[logon] C: is writable again; logon available");
            if (g->message==g->volume_message && g->volume_message) set_message(g,LGN_MSG_NONE,0);
            g->volume_message=0; g->volume_reason[0]=0; g->volume_scan=0; g->volume_repair=0; g->volume_percent=0;
        }
        g->volume_next=now+LGN_LIST_RETRY_MS;
    }
    if (g->volume_message && (g->message!=g->volume_message || g->error!=-EROFS))
        set_message(g,g->volume_message,-EROFS);
    return g->volume_message!=0;
}
static void session_clear(struct lgn *g)
{
    lgn_wipe(&g->session,sizeof(g->session));
    g->enter_reason=0; g->enter_mode=0;
    changed(g);
}
static void start_session(struct lgn *g, const struct acct_auth_outcome *o, int blank)
{
    if (volume_closed(g,1)) { set_screen(g,LGN_MODE_WELCOME); return; }
    struct lgn_session *s=&g->session;
    lgn_wipe(s,sizeof(*s));
    s->phase=LGN_CREATE; s->blank=blank; s->uid=o->challenge.uid; s->network_attempt=o->challenge.attempt;
    memcpy(s->credential,o->credential,64); memcpy(s->profile,o->profile,112); memcpy(s->name,o->name,32);
    s->recovery=!!(a32(o->credential+56)&CIUKI_CRED_SAFE_RECOVERY);
    s->started=now_of(g); s->create_until=s->started+LGN_CREATE_BUSY_MS;
    set_message(g,LGN_MSG_NONE,0);
    set_screen(g,LGN_MODE_LOADING);
    lgn_note(g,"[logon] authenticated uid=%u; starting session",s->uid);
}
static int launch(struct lgn *g, uint32_t purpose)
{
    struct lgn_session *s=&g->session;
    uint32_t state=0, generation=0;
    int e=session_query(g,s->id,&state,&generation);
    if (e) return e;
    struct ciuki_security_launch in, out;
    memset(&in,0,sizeof(in)); memset(&out,0,sizeof(out));
    in.version=1; in.size=96; in.purpose=purpose; in.session_id=s->id; in.session_generation=generation;
    e=lgn_security(g,CIUKI_SECURITY_SESSION_LAUNCH,s->id,0,&in,96,&out,96,NULL);
    if (!e) { s->launch[purpose-1]=out; s->generation=out.session_generation; }
    return e;
}
static int launch_poll(struct lgn *g, uint32_t purpose)
{
    struct lgn_session *s=&g->session;
    struct ciuki_security_launch *l=&s->launch[purpose-1], in, out;
    for (unsigned attempt=0;;attempt++) {
        memset(&in,0,sizeof(in)); memset(&out,0,sizeof(out));
        in.version=1; in.size=96; in.purpose=purpose; in.session_id=s->id; in.session_generation=s->generation;
        in.launch_id=l->launch_id; in.launch_generation=l->launch_generation;
        int e=lgn_security(g,CIUKI_SECURITY_LAUNCH_POLL,s->id,0,&in,96,&out,96,NULL);
        if (e==-EAGAIN && !attempt) {
            uint32_t state=0; int q=session_query(g,s->id,&state,&s->generation);
            if (q) return q;
            continue;
        }
        if (!e) { *l=out; s->generation=out.session_generation; }
        return e;
    }
}
static void session_failed(struct lgn *g, int error, uint32_t message)
{
    if (volume_closed(g,1)) {
        lgn_note(g,"[logon] session start failed: %d; C: read-only cause=%s",error,g->volume_reason);
        error=-EROFS; message=g->volume_message;
    } else lgn_note(g,"[logon] session start failed: %d",error);
    set_message(g,message,error);
    if (g->session.id) begin_ending(g,LGN_END_FAILED);
    else { session_clear(g); set_screen(g,LGN_MODE_WELCOME); }
}
static void session_create(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    uint8_t records[176];
    memcpy(records,s->credential,64); memcpy(records+64,s->profile,112);
    struct ciuki_security_args a;
    int e=lgn_security(g,CIUKI_SECURITY_SESSION_CREATE,0,0,records,sizeof(records),NULL,0,&a);
    lgn_wipe(records,sizeof(records));
    if (e==-EBUSY && now_of(g)<s->create_until) { s->next_poll=now_of(g)+LGN_COLLECT_MS; return; }
    /* fx-sessionr3: the kernel refuses logons until restart (leftovers of
     * forced session ends, or the session slot reserve). */
    if (e==-ENOSPC) { session_failed(g,e,LGN_MSG_RESTART_REQUIRED); return; }
    if (e) { session_failed(g,e,LGN_MSG_PROFILE_FAILED); return; }
    s->id=a.result; s->generation=1;
    /* The new session inherits the boot gate's console (SESSION_CREATE). */
    s->console=g->boot; s->console.session_id=s->id; s->console.session_generation=1;
    s->console.authentication_required=0; s->console_valid=g->boot_valid;
    lgn_wipe(s->credential,64);
    lgn_note(g,"[logon] session %u created uid=%u",s->id,s->uid);
    s->phase=g->sys->network_bind && !g->safe ? LGN_NETWORK : LGN_LAUNCH_W32;
}
static void session_activate(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    s->phase=LGN_ACTIVE; s->next_poll=now_of(g)+WATCH_MS;
    set_screen(g,LGN_MODE_HIDDEN);
    lgn_note(g,"[logon] session %u running uid=%u start_ms=%llu",s->id,s->uid,(unsigned long long)(now_of(g)-s->started));
}
static void session_poll(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    int e=launch_poll(g,CIUKI_SECURITY_LAUNCH_W32SRV);
    if (!e) e=launch_poll(g,CIUKI_SECURITY_LAUNCH_DESKTOP);
    if (e) { session_failed(g,e,LGN_MSG_START_FAILED); return; }
    const struct ciuki_security_launch *d=&s->launch[0], *w=&s->launch[1];
    if (d->state==CIUKI_SECURITY_LAUNCH_FAILED || w->state==CIUKI_SECURITY_LAUNCH_FAILED) {
        session_failed(g,d->state==CIUKI_SECURITY_LAUNCH_FAILED ? d->error : w->error,LGN_MSG_START_FAILED);
        return;
    }
    if (d->state==CIUKI_SECURITY_LAUNCH_RUNNING) { s->console_valid=0; session_activate(g); return; }
    if (d->state!=CIUKI_SECURITY_LAUNCH_READY || w->state<CIUKI_SECURITY_LAUNCH_READY) return;
    /* Both ready but the initial activation was superseded (secure attention
     * or a service restart during the start): the current gate decides. */
    if (g->enter_reason) return;
    e=console_enter(g,s->id,s->console_valid ? s->console.reason : CIUKI_SECURITY_SECURE_ATTENTION);
    if (e) { if (e!=-EBUSY) session_failed(g,e,LGN_MSG_START_FAILED); return; }
    if (s->console.authentication_required) { s->phase=LGN_ACTIVE; s->next_poll=now_of(g)+WATCH_MS; set_screen(g,LGN_MODE_LOCKED); return; }
    e=console_leave(g);
    if (!e) session_activate(g);
    else if (e!=-EBUSY && e!=-EAGAIN) session_failed(g,e,LGN_MSG_START_FAILED);
}
/* sec-k08 (lead decision U4-3): firmware power events since the last
 * watch. A firmware-initiated suspend (APM Critical Suspend, an unsolicited
 * resume) never ran the desktop's password-on-resume, so the kernel
 * concealed the session (core/power_source.c); LOGON then locks an owner
 * with a password, as Windows XP prompts on resume by default, and restores
 * a passwordless owner (no false lock, contract 4.3). */
#define RESUME_GATE_MS 2000u   /* PID 1 moves the gate well within this */
static int firmware_resumed(struct lgn *g)
{
    uint32_t count=0;
    if (g->sys->resumes && !g->sys->resumes(g->sys->ctx,&count) && count!=g->resumes_seen) {
        g->resumes_seen=count; g->resume_until=now_of(g)+RESUME_GATE_MS;
    }
    return now_of(g)<g->resume_until;
}
/* Complete the watch's target only after its entry has a usable tuple.
 * A delayed ATTENTION must still apply the firmware resume lock/return
 * policy, just as an entry that completed in the first watch pass does. */
static void session_gate_ready(struct lgn *g, int resumed)
{
    struct lgn_session *s=&g->session;
    if (s->console.authentication_required) {
        set_screen(g,LGN_MODE_LOCKED);
        if (!resumed && g->message==LGN_MSG_NONE) set_message(g,LGN_MSG_SERVICE_RESTART,0);
    } else if (resumed && s->blank) {   /* sec-k08: nothing to unlock with */
        g->resume_until=0;
        if (menu_return(g)) set_screen(g,LGN_MODE_SECURITY);
        else lgn_note(g,"[logon] session %u resumed (no password)",s->id);
    } else if (resumed) {               /* sec-k08 */
        g->resume_until=0;
        int e=console_enter(g,s->id,CIUKI_SECURITY_SECURE_RESUME);
        if (e && e!=-EBUSY) { set_screen(g,LGN_MODE_SECURITY); return; }
        set_screen(g,LGN_MODE_LOCKED);
        lgn_note(g,"[logon] session %u locked after a firmware resume",s->id);
    } else set_screen(g,LGN_MODE_SECURITY);
}
static void session_gate_pending(struct lgn *g, int resumed)
{
    /* Retain the resume continuation even if the fence outlasts the
     * firmware-event association window. HIDDEN means restore a blank owner. */
    g->enter_mode=resumed ? (g->session.blank ? LGN_MODE_HIDDEN : LGN_MODE_LOCKED) : LGN_MODE_SECURITY;
}
/* ACTIVE: a generation the coordinator did not cause means the kernel
 * moved the gate or the pair ended. ATTENTION reads the current binding. */
static void session_watch(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    uint32_t state=0, generation=0;
    int resumed=firmware_resumed(g);
    int e=session_query(g,s->id,&state,&generation);
    if (e || state!=CIUKI_SECURITY_SESSION_ACTIVE) {
        if (volume_closed(g,1)) session_failed(g,e ? e : -EIO,g->volume_message);
        else begin_ending(g,LGN_END_CRASH);
        return;
    }
    /* fx-shutdownfix: the desktop agreed to end (its notice) but is still
     * running WaitToKillAppTimeout later: end the session from here. */
    if (s->notice_at && now_of(g)-s->notice_at>=LGN_END_NOTICE_MS) {
        lgn_note(g,"[logon] session %u still running %llu ms after its end notice reason=%u; ending it",
                 s->id,(unsigned long long)(now_of(g)-s->notice_at),s->end);
        begin_ending(g,s->end);
        return;
    }
    if (generation==s->generation || g->enter_reason) return;
    e=console_enter(g,s->id,resumed && !s->blank ? CIUKI_SECURITY_SECURE_RESUME : CIUKI_SECURITY_SECURE_ATTENTION);
    if (e && e!=-EBUSY) return;
    if (g->mode==LGN_MODE_LOCKED) return;
    if (e==-EBUSY) { session_gate_pending(g,resumed); return; }
    session_gate_ready(g,resumed);
}
static void session_collect(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    uint32_t state=0;
    if (!s->end_begun) {
        int e=session_end(g,CIUKI_SECURITY_END_BEGIN,&state);
        if (e && e!=-ESRCH) { lgn_note(g,"[logon] END_BEGIN failed: %d",e); return; }
        s->end_begun=1;
        if (e==-ESRCH) state=CIUKI_SECURITY_SESSION_DEAD;
    } else {
        int e=session_end(g,CIUKI_SECURITY_END_COLLECT,&state);
        if (e==-ESRCH) state=CIUKI_SECURITY_SESSION_DEAD;
        else if (e) { lgn_note(g,"[logon] END_COLLECT failed: %d",e); return; }
    }
    uint32_t end=s->end, id=s->id;
    if (state!=CIUKI_SECURITY_SESSION_DEAD) {
        /* fx-shutdownfix: an agreed Shut Down or Restart never waits for
         * ever on a session that does not finish closing (a retained DOS VM
         * or Win32 object, a console fence): the kernel's power request
         * ends what is left of it before its flush and soft-off. */
        if ((end==LGN_END_SHUTDOWN || end==LGN_END_RESTART) && s->ending_at &&
            now_of(g)-s->ending_at>=LGN_END_POWER_MS) {
            lgn_note(g,"[logon] session %u still closing %llu ms after its end began reason=%u; the power request ends it",
                     id,(unsigned long long)(now_of(g)-s->ending_at),end);
            session_clear(g);
            g->logged_off=1;
            acct_logon_clear(&g->correlation);
            g->power_action=end==LGN_END_SHUTDOWN ? LGN_EVENT_SHUTDOWN : LGN_EVENT_RESTART;
            g->power_session=id;
            set_screen(g,LGN_MODE_POWER);
        }
        return;
    }
    lgn_note(g,"[logon] session %u ended reason=%u",id,end);
    session_clear(g);
    g->logged_off=1;
    acct_logon_clear(&g->correlation);
    if (end==LGN_END_SHUTDOWN || end==LGN_END_RESTART) {
        g->power_action=end==LGN_END_SHUTDOWN ? LGN_EVENT_SHUTDOWN : LGN_EVENT_RESTART;
        g->power_session=id;   /* fx-reboot-busy: the kernel checks this session's user */
        set_screen(g,LGN_MODE_POWER);
        return;
    }
    if (end==LGN_END_CRASH) set_message(g,LGN_MSG_SESSION_ENDED,0);
    else if (end!=LGN_END_FAILED && !(end==LGN_END_FORCED && g->message==LGN_MSG_ADMIN_ENDED))
        set_message(g,LGN_MSG_NONE,0); /* a failed start (and sec-user-04: an administrator's log-off) keeps its notice */
    set_screen(g,LGN_MODE_WELCOME);
    (void)console_enter(g,0,CIUKI_SECURITY_SECURE_ATTENTION);
}
/* A restarted LOGON adopts the live session it finds: concealed and locked
 * by the kernel at the old instance's death (A2-3), owner from its processes. */
static void adopt(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    for (uint32_t id=1;id;id++) {
        uint32_t state=0, generation=0;
        int e=session_query(g,id,&state,&generation);
        if (e==-ESRCH) return;
        if (e) { lgn_note(g,"[logon] session scan failed: %d",e); return; }
        if (state!=CIUKI_SECURITY_SESSION_ACTIVE && state!=CIUKI_SECURITY_SESSION_CLOSING) continue;
        lgn_wipe(s,sizeof(*s));
        s->id=id; s->generation=generation; s->adopted=1; s->uid=CIUKI_UID_INVALID;
        g->autologon_done=1; g->logged_off=1; /* a restarted LOGON never logs on automatically */
        static uint32_t pids[CIUKI_PROCESS_MAX];
        int n=g->sys->pids ? g->sys->pids(g->sys->ctx,pids,CIUKI_PROCESS_MAX) : -ENOSYS;
        for (int i=0;i<n;i++) {
            struct ciuki_security_args a; struct ciuki_credential c;
            memset(&a,0,sizeof(a)); a.version=1; a.size=64; a.operation=CIUKI_SECURITY_QUERY_PROCESS; a.target_pid=pids[i];
            if (g->sys->security(g->sys->ctx,&a,NULL,0,&c,64) || c.session_id!=id) continue;
            s->uid=c.uid; break;
        }
        if (state==CIUKI_SECURITY_SESSION_CLOSING) { s->phase=LGN_ENDING; set_screen(g,LGN_MODE_ENDING); return; }
        s->phase=LGN_ACTIVE; s->next_poll=now_of(g)+WATCH_MS;
        (void)console_enter(g,id,CIUKI_SECURITY_SECURE_LOCK);
        set_screen(g,LGN_MODE_LOCKED); set_message(g,LGN_MSG_SERVICE_RESTART,0);
        lgn_note(g,"[logon] adopted session %u uid=%u: locked",id,s->uid);
        return;
    }
}

/* ---- AUTH relay ------------------------------------------------------- */
static struct lgn_verify *verify_find(struct lgn *g, uint64_t attempt)
{
    for (unsigned i=0;i<4;i++) if (g->verify[i].occupied && g->verify[i].attempt==attempt) return &g->verify[i];
    return NULL;
}
static struct lgn_verify *verify_slot(struct lgn *g, uint64_t attempt)
{
    struct lgn_verify *v=verify_find(g,attempt);
    uint64_t now=now_of(g);
    for (unsigned i=0;i<4 && !v;i++) {
        struct lgn_verify *x=&g->verify[i];
        if (x->occupied && now-x->started>=LGN_SUBMIT_MS) memset(x,0,sizeof(*x));
        if (!x->occupied) v=x;
    }
    if (v) { memset(v,0,sizeof(*v)); v->occupied=1; v->attempt=attempt; v->started=now; }
    return v;
}
static int link_waiting(struct lgn *g, uint32_t link, uint64_t attempt)
{
    return link<LGN_LINKS && g->links[link].occupied && !g->links[link].retiring && g->links[link].pending &&
           g->links[link].attempt==attempt;
}
/* fx-bc-st2 */
static int recovery_closed(struct lgn *g)
{ return g->sys->recovery_blocked && g->sys->recovery_blocked(g->sys->ctx) != 0; }
static void reply_progress(struct lgn *g, uint32_t link, uint32_t disposition, int status, uint32_t retry)
{
    struct lgn_progress p={disposition,status,retry}; uint8_t body[LGN_PROGRESS_BYTES];
    if (lgn_progress_encode(&p,body,sizeof(body))) { (void)lgn_reply(g,link,-EINVAL,NULL,0); return; }
    (void)lgn_reply(g,link,0,body,sizeof(body));
}
static void autologon(struct lgn *g)
{
    uint8_t relay[128];
    g->autologon_done=1;
    if (gate_refresh(g)) { set_screen(g,LGN_MODE_WELCOME); return; }
    int e=acct_logon_autologon(&g->correlation,g->safe,g->logged_off,relay);
    if (!e) e=lgn_auth_queue(g,LGN_AUTH_CHALLENGE,0,relay,128,LGN_PURPOSE_CHALLENGE,NO_LINK,a64(relay+64+8));
    lgn_wipe(relay,sizeof(relay));
    if (e) { lgn_note(g,"[logon] automatic logon not used: %d",e); set_screen(g,LGN_MODE_WELCOME); }
    else lgn_note(g,"[logon] automatic logon requested");
}
/* sec-user-04: LIST ENOENT (no catalogue yet) or a provisional catalogue
 * (no enabled account: a published database always has an enabled
 * administrator) means a G32 upgrade waiting for enrollment. ENROLL_SOURCE
 * confirms it before the trusted screen switches to the enrollment flow. */
static void probe_enrollment(struct lgn *g)
{
    if (g->probe_pending || g->session.phase || now_of(g)<g->next_probe) return;
    if (!lgn_auth_queue(g,LGN_AUTH_ENROLL_SOURCE,0,NULL,0,LGN_PURPOSE_PROBE,NO_LINK,0)) g->probe_pending=1;
    g->next_probe=now_of(g)+(g->enrolling ? 2000u : LGN_LIST_RETRY_MS);
}
static void probe_reply(struct lgn *g, int status, const uint8_t *p, size_t n)
{
    struct lgn_source src;
    g->probe_pending=0;
    int enrolling=!status && !lgn_source_decode(&src,p,n);
    if (enrolling!=g->enrolling) { g->enrolling=enrolling; changed(g); }
    if (enrolling && !g->session.phase) {
        g->autologon_done=1; g->correlation.autologon_used=1; /* an upgrade never logs on automatically */
        if (g->mode!=LGN_MODE_POWER) set_screen(g,LGN_MODE_ENROLL);
        lgn_note(g,"[logon] G32 upgrade: enrollment required (%u old accounts, plan %s)",src.count,
                 (src.flags&LGN_SOURCE_PLAN) ? "staged" : "pending");
    }
}
static int provisional(const uint8_t *p)
{
    uint32_t count=a32(p+4);
    for (uint32_t i=0;i<count;i++) if (a32(p+16+144*i+8)&1u) return 0;
    return 1;
}
/* fx-safefirst: ACCOUNT said its first boot is still provisioning (EAGAIN)
 * no longer than LGN_PREPARING_SILENCE_MS ago. */
static int preparing(const struct lgn *g, uint64_t now)
{ return g->preparing_at && now-g->preparing_at<LGN_PREPARING_SILENCE_MS; }
static void list_reply(struct lgn *g, int status, const uint8_t *p, size_t n, int answered)
{
    g->list_pending=0;
    if (!status && n>=16 && a32(p)==1 && a32(p+4)<=ACCT_MAX && n==16+144*(size_t)a32(p+4) && provisional(p))
        status=-ENOENT;   /* sec-user-04: a provisional enrollment catalogue is not a logon list */
    if (status==-ENOENT) probe_enrollment(g);
    else if (g->enrolling) { g->enrolling=0; changed(g); }
    if (status || n<16 || a32(p)!=1 || a32(p+4)>ACCT_MAX || n!=16+144*(size_t)a32(p+4)) {
        if (g->accounts_ready) { g->accounts_ready=0; changed(g); }
        /* fx-safefirst: "first boot in progress" keeps the starting screen
         * (accounts being prepared), also over a transport silence shorter
         * than one bounded first-boot step; any other ACCOUNT answer ends
         * it. Never the dead "unavailable" screen while provisioning runs. */
        uint64_t now=now_of(g); int starting=0;
        if (answered && status==-EAGAIN) {
            g->preparing_at=now ? now : 1; g->unavailable_since=0; starting=1;
            if (g->mode==LGN_MODE_UNAVAILABLE) set_screen(g,LGN_MODE_STARTING);
        } else if (answered) g->preparing_at=0;
        else starting=preparing(g,now);
        if (starting) {
            if (g->error!=-EAGAIN) { g->error=-EAGAIN; changed(g); }
            g->next_list=now+LGN_LIST_RETRY_MS;
            return;
        }
        if (!g->unavailable_since) g->unavailable_since=now;
        /* ENOENT: open but no published database (a G32 upgrade waiting for
         * its enrollment): say so now instead of waiting for a timeout. */
        if (status==-ENOENT && g->unavailable_since>LGN_UNAVAILABLE_MS) g->unavailable_since=now_of(g)-LGN_UNAVAILABLE_MS;
        if (g->error!=(status ? status : -EIO)) changed(g);
        g->error=status ? status : -EIO;
        g->next_list=now_of(g)+(g->enrolling ? 2000u : LGN_LIST_RETRY_MS);   /* sec-user-04: quieter while enrolling */
        return;
    }
    g->accounts_generation=a64(p+8);
    if (!g->accounts_ready) { g->accounts_ready=1; changed(g); }
    g->unavailable_since=0; g->error=0; g->preparing_at=0;
    /* Only the ready image's sole enabled CiukiUser (uid 1000) can qualify;
     * ACCOUNT validates the whole tuple. Skipping other installs avoids a
     * refused challenge and its 1 s authentication delay at Welcome.
     * fx-secusers: and only while ACCOUNT marks the store's ready-image
     * exception as unretired (LIST's ACCT_PUBLIC_AUTOLOGON, given to LOGON
     * alone): a password set in User Accounts retires it for good (contract
     * 4.2), even if it is removed again later. Windows XP logs on
     * automatically only to the sole account without a password and shows
     * the Welcome screen otherwise; here an owner with a password got
     * "automatic logon requested" and a refused challenge on every normal
     * boot (sec-users su-13 run 7f0a440f, su-12). */
    g->autologon_candidate=a32(p+4)==1 && a32(p+16)==1000 && acct_name_equal((const char *)p+32,"CiukiUser") &&
                           (a32(p+24)&ACCT_PUBLIC_AUTOLOGON);
    struct lgn_session *s=&g->session;
    if (s->phase && !s->name[0])
        for (uint32_t i=0;i<a32(p+4);i++) if (a32(p+16+144*i)==s->uid) memcpy(s->name,p+16+144*i+16,31);
}
void lgn_auth_reply(struct lgn *g, const struct lgn_auth_request *q, int status, const void *body, size_t n)
{
    const uint8_t *p=body;
    if (q->purpose==LGN_PURPOSE_PASSWORD) {
        if (!link_waiting(g,q->link,q->attempt)) return;
        struct lgn_session *s=&g->session;
        int e=status, found=0;
        if (!s->phase || g->links[q->link].session_id!=s->id) e=-EACCES;
        if (!e && (!p || n<16 || a32(p)!=1 || a32(p+4)>ACCT_MAX || n!=16+144*(size_t)a32(p+4))) e=-EIO;
        if (!e) for (uint32_t k=0;k<a32(p+4);k++) {
            const uint8_t *r=p+16+144*k;
            if (a32(r)!=s->uid) continue;
            s->blank=!!(a32(r+8)&ACCT_PUBLIC_BLANK_LOGON); found=1; changed(g); break;
        }
        if (!e && !found) e=-ENOENT;
        if (e) (void)lgn_reply(g,q->link,e,NULL,0);
        else session_event_reply(g,q->link,LGN_NOTICE_PASSWORD);
        return;
    }
    if (q->purpose==LGN_PURPOSE_LIST) { list_reply(g,status,p,n,(int)q->answered); return; }
    if (q->purpose==LGN_PURPOSE_PROBE) { probe_reply(g,status,p,n); return; }   /* sec-user-04 */
    if (q->purpose==LGN_PURPOSE_PLAN || q->purpose==LGN_PURPOSE_SOURCE) {
        if (link_waiting(g,q->link,q->attempt)) (void)lgn_reply(g,q->link,status,status ? NULL : body,status ? 0 : n);
        return;
    }
    if (q->purpose==LGN_PURPOSE_CHALLENGE) {
        int e=status;
        struct acct_subject account;
        if (!e) e=lgn_retain_auth(g,&account);
        if (!e) {
            e=acct_logon_challenged(&g->correlation,&account,body,n);
            g->correlation.kernel.release_peer(g,&account);
        }
        if (q->link==NO_LINK) {
            if (!e) {
                struct lgn_verify *v=verify_slot(g,q->attempt);
                if (v) { v->link=NO_LINK; v->action=5; v->empty_secret=1; }
                e=v ? lgn_auth_queue(g,LGN_AUTH_AUTOLOGON,a64(p+48),body,64,LGN_PURPOSE_VERIFY,NO_LINK,q->attempt) : -EAGAIN;
            }
            if (e) { lgn_note(g,"[logon] automatic logon refused: %d",e); set_screen(g,LGN_MODE_WELCOME); }
            return;
        }
        if (!link_waiting(g,q->link,q->attempt)) return;
        if (e) {
            /* fx-secfix: ACCOUNT refuses an unknown or disabled name here,
             * at the challenge (contract 4.1 step 2: generic EACCES, no
             * attempt), before any outcome. The interactive attempt gets
             * the same sec-user-06 record as a wrong password's outcome:
             * BEGIN_AUTH's action (kept on the link: the relayed body is
             * wiped once sent) and the status, never the typed name. */
            lgn_note(g,"[logon] authentication refused action=%u status=%d",g->links[q->link].auth_action,e);
            (void)lgn_reply(g,q->link,e,NULL,0);
        }
        else (void)lgn_reply(g,q->link,0,body,64);
        return;
    }
    /* VERIFY: the correlated AUTH_OUTCOME normally arrived first. */
    struct lgn_verify *v=verify_find(g,q->attempt);
    if (status && v && !v->outcome_seen) {
        if (q->link==NO_LINK) { lgn_note(g,"[logon] automatic logon failed: %d",status); set_screen(g,LGN_MODE_WELCOME); }
        else if (link_waiting(g,q->link,q->attempt)) {
            lgn_note(g,"[logon] authentication refused action=%u status=%d",v->action,status);   /* sec-user-06 */
            reply_progress(g,q->link,LGN_FAILED,status,0);
        }
    }
    if (v) memset(v,0,sizeof(*v));
}

/* ---- requests ----------------------------------------------------------- */
static uint32_t current_console(const struct lgn *g)
{
    if (g->session.phase) return g->session.console_valid ? g->session.console.console_generation : 0;
    return g->boot_valid ? g->boot.console_generation : 0;
}
void lgn_state(const struct lgn *g, struct lgn_state *st)
{
    const struct lgn_session *s=&g->session;
    memset(st,0,sizeof(*st));
    st->mode=g->mode ? g->mode : LGN_MODE_STARTING;
    st->flags=(s->blank ? LGN_STATE_BLANK : 0)|(g->safe ? LGN_STATE_SAFE : 0)|(s->phase ? LGN_STATE_SESSION : 0)|
              (g->power_action==LGN_EVENT_RESTART ? LGN_STATE_RESTART : 0)|
              (g->override && g->mode==LGN_MODE_LOCKED ? LGN_STATE_OVERRIDE : 0)|g->power_progress|   /* sec-user-04 */
              (g->power_refused&LGN_STATE_REFUSED_MASK);   /* fx-hlautorun */
    for (unsigned i=0;i<LGN_LINKS;i++)
        if (g->links[i].occupied && !g->links[i].retiring && g->links[i].peer_role==LGN_ROLE_DESKTOP &&
            s->phase && g->links[i].session_id==s->id) st->flags|=LGN_STATE_DESKTOP;
    st->session=s->id; st->console=g->enter_reason ? 0 : current_console(g); st->owner_uid=s->phase ? s->uid : 0;
    st->message=g->message; st->error=g->error; st->generation=g->state_generation;
    memcpy(st->owner_name,s->name,31);
    /* fx-diskresize: the read-only C: offers (welcome screen, no session). */
    if (g->volume_message && !s->phase && g->message==g->volume_message) {
        if (g->volume_scan) st->progress=g->volume_percent;
        else if (g->volume_repair) st->flags|=g->sys->scan_schedule ? LGN_STATE_REPAIR : 0;
        else if (g->sys->scan && !volume_fixed_cause(g->volume_reason)) st->flags|=LGN_STATE_SCANDISK;
    }
}
static void begin_auth(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    uint8_t relay[128];
    if (l->total!=64) { (void)lgn_reply(g,i,-EINVAL,NULL,0); return; }
    uint32_t action=a32(l->body+4);
    if (!g->session.phase && (action==2 || action==4) && volume_closed(g,1)) {
        (void)lgn_reply(g,i,-EROFS,NULL,0); return;
    }
    /* sec-user-04: ENROLL (4) in the enrollment workflow before any session;
     * LOGON (2) also while an administrator's log-off of the locked session
     * is armed (it authenticates, it never creates a session there). */
    int allowed=action==2 ? (g->mode==LGN_MODE_WELCOME && !g->session.phase && g->accounts_ready) ||
                            (g->override && g->mode==LGN_MODE_LOCKED && g->session.phase==LGN_ACTIVE && !g->enter_reason) :
                action==3 ? g->mode==LGN_MODE_LOCKED && g->session.phase==LGN_ACTIVE && !g->enter_reason :
                action==4 ? g->mode==LGN_MODE_ENROLL && g->enrolling && !g->session.phase : 0;
    if (!allowed) { (void)lgn_reply(g,i,action==4 ? -EOPNOTSUPP : -EBUSY,NULL,0); return; }
    /* fx-bc-st2: no new logon until System Recovery has finished the accounts. */
    if (action==2 && recovery_closed(g)) { set_message(g,LGN_MSG_RECOVERY,0); (void)lgn_reply(g,i,-EBUSY,NULL,0); return; }
    int e=gate_refresh(g);
    struct acct_subject ui;
    if (!e) e=lgn_retain(g,i,&ui);
    if (!e) {
        e=acct_logon_begin(&g->correlation,&ui,l->body,64,relay);
        g->correlation.kernel.release_peer(g,&ui);
    }
    uint64_t attempt=a64(relay+64+8);
    if (!e) e=lgn_auth_queue(g,LGN_AUTH_CHALLENGE,0,relay,128,LGN_PURPOSE_CHALLENGE,i,attempt);
    lgn_wipe(relay,sizeof(relay));
    if (e) { (void)lgn_reply(g,i,e,NULL,0); return; }
    l->attempt=attempt; l->auth_action=action;
}
static void submit_auth(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    uint8_t relay[ACCT_AUTH_BODY_BYTES];
    if (l->total!=LGN_SUBMIT_BYTES) { (void)lgn_reply(g,i,-EINVAL,NULL,0); return; }
    int empty=!a32(l->body+28);
    uint64_t attempt=a64(l->body+8);
    struct acct_subject ui;
    int e=lgn_retain(g,i,&ui);
    if (!e) {
        e=acct_logon_submit(&g->correlation,&ui,l->body,LGN_SUBMIT_BYTES,relay);
        g->correlation.kernel.release_peer(g,&ui);
    }
    lgn_wipe(l->body,sizeof(l->body));
    uint32_t action=e ? 0 : a32(relay+4);
    struct lgn_verify *v=e ? NULL : verify_slot(g,attempt);
    if (!e && !v) e=-EAGAIN;
    if (!e) { v->link=i; v->action=action; v->empty_secret=empty; }
    if (!e) e=lgn_auth_queue(g,action,a64(relay+48),relay,ACCT_AUTH_BODY_BYTES,LGN_PURPOSE_VERIFY,i,attempt);
    lgn_wipe(relay,sizeof(relay));
    if (e) { if (v) memset(v,0,sizeof(*v)); (void)lgn_reply(g,i,e,NULL,0); return; }
    l->attempt=attempt;
}
/* Authenticated owner of the locked session: release with that exact proof.
 * The binding was refreshed before the outcome was correlated; a stale
 * LEAVE is not retried with a newer tuple (A2-3: fresh authentication). */
static int unlock(struct lgn *g, const struct acct_auth_outcome *o)
{
    struct lgn_session *s=&g->session;
    if (o->challenge.session!=s->id || o->challenge.uid!=s->uid || !s->console_valid ||
        o->challenge.authentication_epoch!=s->console.authentication_epoch ||
        o->challenge.console!=s->console.console_generation) return -EAGAIN;
    int e=console_leave(g);
    if (!e) { g->override=0; set_screen(g,LGN_MODE_HIDDEN); set_message(g,LGN_MSG_NONE,0); }
    if (!e) lgn_note(g,"[logon] session %u unlocked",s->id);   /* sec-user-06 */
    return e;
}
static void outcome(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    if (l->total!=304) { (void)lgn_reply(g,i,-EINVAL,NULL,0); return; }
    uint64_t attempt=a64(l->body+8);
    uint32_t disposition=a32(l->body+68);
    struct lgn_verify *v=verify_find(g,attempt);
    /* Correlate against the current binding, refreshed idempotently. */
    (void)gate_refresh(g);
    struct acct_subject account; struct acct_auth_outcome o; uint8_t progress[16];
    memset(&o,0,sizeof(o));
    int e=v ? lgn_retain(g,i,&account) : -EAGAIN;
    if (!e) {
        uint64_t generation=disposition==LGN_ENROLL_COMMITTED ? a64(l->body+80) : a64(l->body+48);
        e=acct_logon_outcome(&g->correlation,&account,generation,l->body,304,&o,progress);
        g->correlation.kernel.release_peer(g,&account);
    }
    lgn_wipe(l->body,sizeof(l->body));
    (void)lgn_reply(g,i,e,NULL,0); /* acknowledgment to ACCOUNT */
    if (e) { lgn_wipe(&o,sizeof(o)); return; }
    v->outcome_seen=1;
    uint32_t link=v->link;
    int waiting=link==NO_LINK || link_waiting(g,link,attempt);
    struct lgn_progress p; (void)lgn_progress_decode(&p,progress,16);
    if (o.disposition==LGN_AUTHENTICATED) {
        if (o.challenge.action==2 && g->session.phase && g->override) {
            /* sec-user-04: an administrator ends the locked session of another
             * user (WlxWkstaLockedSAS FORCE_LOGOFF, confirmed by LOGON_UI). The
             * outcome's credential is only read for Administrators (544). */
            int administrator=0;
            for (uint32_t k=0;k<a32(o.credential+16) && k<8;k++) administrator|=a32(o.credential+20+4*k)==544;
            g->override=0;
            if (administrator && g->session.phase==LGN_ACTIVE) {
                lgn_note(g,"[logon] administrator uid=%u ends locked session %u of uid=%u",o.challenge.uid,g->session.id,g->session.uid);
                set_message(g,LGN_MSG_ADMIN_ENDED,0);
                begin_ending(g,LGN_END_FORCED);
            } else { p=(struct lgn_progress){LGN_FAILED,-EACCES,0}; set_message(g,LGN_MSG_NOT_ADMIN,0); }
        } else if (o.challenge.action==2 || o.challenge.action==5) {
            if (!g->session.phase) start_session(g,&o,v->empty_secret);
            else p=(struct lgn_progress){LGN_FAILED,-EBUSY,0};
        } else if (o.challenge.action==3) {
            if (v->empty_secret) {
                /* No empty-password unlock: a blank owner can only end the session. */
                g->session.blank=1; set_message(g,LGN_MSG_NO_EMPTY_UNLOCK,0);
                p=(struct lgn_progress){LGN_FAILED,-EPERM,0};
            } else {
                int u=unlock(g,&o);
                if (u) p=(struct lgn_progress){LGN_FAILED,u==-EBUSY ? -EBUSY : -EAGAIN,0};
                else g->session.blank=0;
            }
        }
    } else if (o.disposition==LGN_ENROLL_COMMITTED) {
        /* sec-user-04: the converted accounts are published; a fresh LOGON
         * challenge is required (A2-1), so back to Welcome via LIST. */
        g->enrolling=0; g->accounts_ready=0; g->list_pending=0; g->next_list=0;
        set_message(g,LGN_MSG_ENROLLED,0); set_screen(g,LGN_MODE_STARTING);
        lgn_note(g,"[logon] enrollment committed generation=%llu",(unsigned long long)o.resulting_generation);
    } else if (o.disposition==LGN_FAILED && link==NO_LINK) {
        lgn_note(g,"[logon] automatic logon refused: %d",o.status); set_screen(g,LGN_MODE_WELCOME);
    }
    if(o.disposition==LGN_FAILED && o.status==-ENETUNREACH)set_message(g,LGN_MSG_NETWORK_REQUIRED,o.status);
    /* sec-user-06: an interactive attempt that did not authenticate (wrong
     * password, unknown or disabled name: the same public refusal), with
     * the action (2 logon, 3 unlock) and status only, never the name. */
    if (link!=NO_LINK && p.disposition==LGN_FAILED)
        lgn_note(g,"[logon] authentication refused action=%u status=%d",o.challenge.action,p.status);
    if (link!=NO_LINK && waiting) {
        uint8_t body[16];
        if (lgn_progress_encode(&p,body,16)) (void)lgn_reply(g,link,-EIO,NULL,0);
        else (void)lgn_reply(g,link,0,body,16);
    }
    lgn_wipe(&o,sizeof(o)); lgn_wipe(progress,sizeof(progress));
}
static void reply_state(struct lgn *g, unsigned i)
{
    struct lgn_state st; uint8_t body[LGN_UI_STATE_BYTES];
    lgn_state(g,&st);
    if (lgn_state_encode(&st,body,sizeof(body))) (void)lgn_reply(g,i,-EIO,NULL,0);
    else (void)lgn_reply(g,i,0,body,sizeof(body));
}
static int security_target(const struct lgn *g, uint32_t session, uint32_t console)
{
    const struct lgn_session *s=&g->session;
    if (s->phase!=LGN_ACTIVE || session!=s->id) return -EACCES;
    if (g->enter_reason) return -EBUSY;
    return console==current_console(g) ? 0 : -EAGAIN;
}
static void attention(struct lgn *g)
{
    struct lgn_session *s=&g->session;
    g->override=0;   /* sec-user-04 */
    if (!s->phase) { (void)console_enter(g,0,CIUKI_SECURITY_SECURE_ATTENTION); return; }
    if (s->phase!=LGN_ACTIVE) return;
    int resumed=firmware_resumed(g);
    int e=console_enter(g,s->id,resumed && !s->blank ? CIUKI_SECURITY_SECURE_RESUME : CIUKI_SECURITY_SECURE_ATTENTION);
    if (g->mode==LGN_MODE_LOCKED || (e && e!=-EBUSY)) return;
    if (e==-EBUSY) session_gate_pending(g,resumed);
    else if (resumed && !s->console.authentication_required) session_gate_ready(g,resumed);
    else set_screen(g,s->console.authentication_required ? LGN_MODE_LOCKED : LGN_MODE_SECURITY);
}
static void ui_state(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    struct lgn_ui_command c;
    if (lgn_ui_command_decode(&c,l->body,l->total)) { (void)lgn_reply(g,i,-EINVAL,NULL,0); return; }
    struct lgn_session *s=&g->session;
    int e=0;
    switch (c.command) {
    case LGN_CMD_QUERY:
        /* fx-logon-latency: a hidden LOGON_UI asks again within milliseconds
         * after a domain switch (the kernel concealed the session: logoff,
         * a desktop crash). Check the session now rather than at the next
         * WATCH_MS turn, so the answer already names the trusted screen.
         * Same check, same transitions, earlier; nothing else changes. */
        if (s->phase==LGN_ACTIVE && g->mode==LGN_MODE_HIDDEN && !g->enter_reason) {
            s->next_poll=now_of(g)+WATCH_MS; session_watch(g);
        }
        break;
    case LGN_CMD_ATTENTION: attention(g); break;
    case LGN_CMD_ACKNOWLEDGE: if (!g->power_progress && !g->volume_message) { set_message(g,LGN_MSG_NONE,0); g->power_refused=0; } break;
    case LGN_CMD_POWER_PRESENTED:
        if (g->mode!=LGN_MODE_POWER || !g->power_action || g->power_issued) e=-EBUSY;
        else if (c.console!=current_console(g)) e=-EAGAIN;
        else g->power_presented=1;
        break;
    case LGN_CMD_OVERRIDE:   /* sec-user-04: armed on the current locked console only */
        e=security_target(g,c.session,c.console);
        if (!e && (g->mode!=LGN_MODE_LOCKED || g->enter_reason)) e=-EBUSY;
        if (!e && !g->override) { g->override=1; changed(g); }
        break;
    case LGN_CMD_SCANDISK: {
        /* fx-diskresize: "Run ScanDisk now" on the welcome screen. */
        struct lgn_state now_state; lgn_state(g,&now_state);
        if (s->phase || g->mode!=LGN_MODE_WELCOME || !(now_state.flags&LGN_STATE_SCANDISK)) { e=-EBUSY; break; }
        uint32_t state=0, percent=0; int32_t result=0;
        int r=g->sys->scan(g->sys->ctx,CIUKI_SCAN_START,&state,&percent,&result);
        if (!r) {
            g->volume_scan=1; g->volume_percent=percent>100 ? 100 : percent;
            lgn_note(g,"[logon] ScanDisk started on C: from the logon screen cause=%s",g->volume_reason);
        } else {
            g->volume_repair=1;
            lgn_note(g,"[logon] ScanDisk could not start on C: error=%d; offering Restart and repair",r);
        }
        changed(g); (void)volume_closed(g,1);
        break;
    }
    case LGN_CMD_SCANDISK_RESTART: {
        struct lgn_state now_state; lgn_state(g,&now_state);
        if (s->phase || g->mode!=LGN_MODE_WELCOME || !(now_state.flags&LGN_STATE_REPAIR)) { e=-EBUSY; break; }
        int r=g->sys->scan_schedule(g->sys->ctx);
        lgn_note(g,"[logon] Restart and repair: thorough ScanDisk scheduled for C: result=%d",r);
        if (r) { e=r; break; }
        g->power_action=LGN_EVENT_RESTART; g->power_session=0; set_screen(g,LGN_MODE_POWER);
        break;
    }
    case LGN_CMD_OVERRIDE_CANCEL:
        if (g->override) { g->override=0; changed(g); }
        break;
    case LGN_CMD_FORCE_LOGOFF:
        e=security_target(g,c.session,c.console);
        if (!e && g->mode!=LGN_MODE_SECURITY && !(g->mode==LGN_MODE_LOCKED && s->blank)) e=-EACCES;
        if (!e) begin_ending(g,LGN_END_FORCED);
        break;
    default: {
        e=security_target(g,c.session,c.console);
        if (!e && g->mode!=LGN_MODE_SECURITY) e=-EBUSY;
        if (e) break;
        static const uint32_t actions[]={0,0,LGN_ACT_LOGOFF,LGN_ACT_TASKMGR,0,LGN_ACT_SET_PASSWORD,0,LGN_ACT_SHUTDOWN,LGN_ACT_RESTART};
        s->pending_action=actions[c.command];
        e=menu_return(g);
        if (e) s->pending_action=0;
        break;
    }
    }
    if (e) { (void)lgn_reply(g,i,e,NULL,0); return; }
    reply_state(g,i);
}
static void lock_event(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    struct acct_ui_event ev;
    if (acct_event_decode(LGN_OP_LOCK_EVENT,0,&ev,l->body,l->total)) { (void)lgn_reply(g,i,-EINVAL,NULL,0); return; }
    struct lgn_session *s=&g->session;
    int e=security_target(g,ev.session,ev.console);
    if (!e && ev.action==LGN_EVENT_LOCK) {
        if (g->mode==LGN_MODE_LOCKED) e=0;
        else if (g->mode!=LGN_MODE_SECURITY) e=-EBUSY;
        else if (s->blank) { set_message(g,LGN_MSG_BLANK_LOCK,0); reply_progress(g,i,0,LGN_STATUS_NO_PASSWORD,0); return; }
        else {
            e=console_enter(g,s->id,CIUKI_SECURITY_SECURE_LOCK);
            if (!e || e==-EBUSY) {
                e=0; set_screen(g,LGN_MODE_LOCKED);
                lgn_note(g,"[logon] session %u locked by the security menu",s->id);   /* sec-user-06 */
            }
        }
    } else if (!e) {
        /* Menu return never lowers a lock. */
        e=g->mode!=LGN_MODE_SECURITY ? -EACCES : menu_return(g);
    }
    if (e) { (void)lgn_reply(g,i,e,NULL,0); return; }
    reply_progress(g,i,0,0,0);
}
static void power_event(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    struct acct_ui_event ev;
    if (acct_event_decode(LGN_OP_POWER_EVENT,0,&ev,l->body,l->total)) { (void)lgn_reply(g,i,-EINVAL,NULL,0); return; }
    struct lgn_session *s=&g->session;
    int e=0;
    if (!s->phase) {
        if (ev.session || ev.console!=current_console(g)) e=-EAGAIN;
        else if (g->mode!=LGN_MODE_WELCOME && g->mode!=LGN_MODE_UNAVAILABLE && g->mode!=LGN_MODE_STARTING &&
                 g->mode!=LGN_MODE_ENROLL /* sec-user-04 */) e=-EBUSY;
        else { g->power_action=ev.action; g->power_session=0; set_screen(g,LGN_MODE_POWER); }
    } else {
        /* A logged-on user's shutdown follows the desktop's save/veto. */
        e=security_target(g,ev.session,ev.console);
        if (!e && g->mode!=LGN_MODE_SECURITY) e=-EBUSY;
        if (!e) {
            s->pending_action=ev.action==LGN_EVENT_SHUTDOWN ? LGN_ACT_SHUTDOWN : LGN_ACT_RESTART;
            e=menu_return(g);
            if (e) s->pending_action=0;
        }
    }
    if (e) { (void)lgn_reply(g,i,e,NULL,0); return; }
    reply_progress(g,i,0,0,0);
}
static void session_lock(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    struct acct_ui_event ev;
    if (acct_event_decode(LGN_OP_SESSION_LOCK,0,&ev,l->body,l->total)) { (void)lgn_reply(g,i,-EINVAL,NULL,0); return; }
    struct lgn_session *s=&g->session;
    if (ev.session!=l->session_id || s->phase!=LGN_ACTIVE || ev.session!=s->id) { (void)lgn_reply(g,i,-EACCES,NULL,0); return; }
    if (s->blank) { reply_progress(g,i,0,LGN_STATUS_NO_PASSWORD,0); return; }   /* set-password guidance, no false lock */
    if (g->mode!=LGN_MODE_LOCKED) {
        int e=console_enter(g,s->id,CIUKI_SECURITY_SECURE_LOCK);
        if (e && e!=-EBUSY) { (void)lgn_reply(g,i,e,NULL,0); return; }
        set_screen(g,LGN_MODE_LOCKED);
        lgn_note(g,"[logon] session %u locked by the desktop",s->id);   /* sec-user-06 */
    }
    reply_progress(g,i,0,0,0);
}
static void session_event(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    struct lgn_session_notice n;
    if (lgn_notice_decode(&n,l->body,l->total)) { (void)lgn_reply(g,i,-EINVAL,NULL,0); return; }
    struct lgn_session *s=&g->session;
    if (n.session!=l->session_id || !s->phase || n.session!=s->id) { (void)lgn_reply(g,i,-EACCES,NULL,0); return; }
    switch (n.notice) {
    /* fx-shutdownfix: the first notice starts the WaitToKillAppTimeout. */
    case LGN_NOTICE_LOGOFF: s->end=LGN_END_LOGOFF; if (!s->notice_at) s->notice_at=now_of(g); break;
    case LGN_NOTICE_SHUTDOWN: s->end=LGN_END_SHUTDOWN; if (!s->notice_at) s->notice_at=now_of(g); break;
    case LGN_NOTICE_RESTART: s->end=LGN_END_RESTART; if (!s->notice_at) s->notice_at=now_of(g); break;
    case LGN_NOTICE_PASSWORD: {
        /* A notification carries no password-state claim. Read ACCOUNT
         * after the committed change, and acknowledge only that snapshot. */
        static uint64_t password_attempt;
        uint64_t attempt=++password_attempt;
        int e=lgn_auth_queue(g,LGN_AUTH_LIST,0,NULL,0,LGN_PURPOSE_PASSWORD,i,attempt);
        if (e) (void)lgn_reply(g,i,e,NULL,0);
        else l->attempt=attempt;
        return;
    }
    case LGN_NOTICE_SAVER: case LGN_NOTICE_STANDBY:
        /* sec-user-04 (contract 4.3): password-protected saver dismissal and
         * password-on-resume (armed before Stand by) lock through the trusted
         * gate (WlxScreenSaverNotify pSecure; XP's resume prompt); a blank
         * owner keeps the saver's concealment only, never a false lock. */
        if (!s->blank && s->phase==LGN_ACTIVE && g->mode!=LGN_MODE_LOCKED) {
            int e=console_enter(g,s->id,n.notice==LGN_NOTICE_SAVER ? CIUKI_SECURITY_SECURE_SAVER : CIUKI_SECURITY_SECURE_RESUME);
            if (e && e!=-EBUSY) { (void)lgn_reply(g,i,e,NULL,0); return; }
            set_screen(g,LGN_MODE_LOCKED);
            lgn_note(g,"[logon] session %u locked by the %s",s->id,n.notice==LGN_NOTICE_SAVER ? "screen saver" : "stand by");   /* l10n-ignore: serial log */
        }
        break;
    default: break;
    }
    session_event_reply(g,i,n.notice);
}
static void session_event_reply(struct lgn *g, unsigned i, unsigned notice)
{
    struct lgn_session *s=&g->session;
    struct lgn_session_event ev;
    memset(&ev,0,sizeof(ev));
    ev.action=notice==LGN_NOTICE_QUERY ? s->pending_action : LGN_ACT_NONE;
    if (notice==LGN_NOTICE_QUERY) s->pending_action=0;
    ev.flags=(s->blank ? LGN_EVENT_BLANK : 0)|(s->recovery ? LGN_EVENT_RECOVERY : 0)|
             (g->mode==LGN_MODE_LOCKED && !g->enter_reason ? LGN_EVENT_LOCKED : 0);   /* sec-user-04 */
    ev.uid=s->uid; ev.session=s->id; memcpy(ev.name,s->name,31);
    uint8_t body[LGN_SESSION_EVENT_BYTES];
    if (lgn_event_encode(&ev,body,sizeof(body))) (void)lgn_reply(g,i,-EIO,NULL,0);
    else (void)lgn_reply(g,i,0,body,sizeof(body));
}
static void enroll_plan(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    /* Relayed unchanged on LOGON's own AUTH link (contract A2-1). */
    if (g->session.phase || !g->own_generation) { (void)lgn_reply(g,i,-EBUSY,NULL,0); return; }
    static uint64_t plan_attempt;
    uint64_t attempt=++plan_attempt|((uint64_t)1<<63);
    int e=lgn_auth_queue(g,LGN_AUTH_ENROLL_PLAN,l->frame_generation,l->body,l->total,LGN_PURPOSE_PLAN,i,attempt);
    if (e) { (void)lgn_reply(g,i,e,NULL,0); return; }
    l->attempt=attempt;
}
/* sec-user-04: ENROLL_SOURCE relayed unchanged on LOGON's own AUTH link. */
static void enroll_source(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    if (l->total || g->session.phase || !g->own_generation) { (void)lgn_reply(g,i,l->total ? -EINVAL : -EBUSY,NULL,0); return; }
    static uint64_t source_attempt;
    uint64_t attempt=++source_attempt|((uint64_t)1<<62);
    int e=lgn_auth_queue(g,LGN_AUTH_ENROLL_SOURCE,0,NULL,0,LGN_PURPOSE_SOURCE,i,attempt);
    if (e) { (void)lgn_reply(g,i,e,NULL,0); return; }
    l->attempt=attempt;
}
void lgn_request(struct lgn *g, unsigned i)
{
    struct lgn_link *l=&g->links[i];
    static const uint32_t role[]={0,LGN_ROLE_ACCOUNT,LGN_ROLE_UI,LGN_ROLE_UI,LGN_ROLE_UI,LGN_ROLE_DESKTOP,
                                  LGN_ROLE_UI,LGN_ROLE_UI,LGN_ROLE_UI,LGN_ROLE_DESKTOP,LGN_ROLE_UI /* sec-user-04 */};
    if (!l->operation || l->operation>LGN_OP_ENROLL_SOURCE) { (void)lgn_reply(g,i,-EOPNOTSUPP,NULL,0); return; }
    if (l->peer_role!=role[l->operation] || (l->peer_role==LGN_ROLE_DESKTOP ? !l->session_id : l->session_id)) {
        (void)lgn_reply(g,i,-EPERM,NULL,0); return;
    }
    switch (l->operation) {
    case LGN_OP_AUTH_OUTCOME: outcome(g,i); break;
    case LGN_OP_LOCK_EVENT: lock_event(g,i); break;
    case LGN_OP_POWER_EVENT: power_event(g,i); break;
    case LGN_OP_BEGIN_AUTH: begin_auth(g,i); break;
    case LGN_OP_SESSION_LOCK: session_lock(g,i); break;
    case LGN_OP_SUBMIT_AUTH: submit_auth(g,i); break;
    case LGN_OP_ENROLL_PLAN: enroll_plan(g,i); break;
    case LGN_OP_UI_STATE: ui_state(g,i); break;
    case LGN_OP_SESSION_EVENT: session_event(g,i); break;
    case LGN_OP_ENROLL_SOURCE: enroll_source(g,i); break;   /* sec-user-04 */
    }
    lgn_wipe(l->body,sizeof(l->body));
}
/* A lost LOGON_UI link means LOGON_UI died or was cut off: A2-3 requires a
 * locked session afterwards (the kernel also raised authentication). */
void lgn_link_lost(struct lgn *g, unsigned i, uint32_t role)
{
    (void)i;
    struct lgn_session *s=&g->session;
    if (role==LGN_ROLE_UI) g->override=0;   /* sec-user-04: a new LOGON_UI starts disarmed */
    if (role==LGN_ROLE_UI && s->phase==LGN_ACTIVE && g->mode!=LGN_MODE_LOCKED) {
        int e=console_enter(g,s->id,CIUKI_SECURITY_SECURE_LOCK);
        if (!e || e==-EBUSY) { set_screen(g,LGN_MODE_LOCKED); set_message(g,LGN_MSG_SERVICE_RESTART,0); }
    }
}
void lgn_auth_lost(struct lgn *g)
{
    if (g->accounts_ready) { g->accounts_ready=0; changed(g); }
    g->list_pending=0; g->next_list=0;
}

/* ---- loop ------------------------------------------------------------- */
int lgn_init(struct lgn *g, const struct lgn_sys *sys)
{
    if (!g || !sys || !sys->security || !sys->send || !sys->recv || !sys->close || !sys->wait || !sys->now_ms) return -EINVAL;
    memset(g,0,sizeof(*g));
    g->sys=sys;
    lgn_links_bind(g);
    uint32_t flags=0;
    int e=sys->boot_flags ? sys->boot_flags(sys->ctx,&flags) : -ENOSYS;
    /* Safe Mode cannot be attested: no automatic logon this boot. */
    g->safe=e ? 1 : !!(flags&CIUKI_BOOT_SAFE_MODE);
    g->selftest=!e && (flags&LGN_BOOT_SELF_TEST);   /* sec-user-06 */
    if (e) g->autologon_done=1;
    g->started=now_of(g); g->mode=LGN_MODE_STARTING;
    (void)firmware_resumed(g); g->resume_until=0;   /* sec-k08: the baseline count */
    return 0;
}
static void preload_lmhosts(struct lgn *g, uint64_t now)
{
    unsigned loaded=0; int e=g->sys->netbios_preload(g->sys->ctx,&loaded);
    if (!e) { g->preload_done=1; lgn_note(g,"[logon] LMHOSTS #PRE preload: %u names",loaded); return; }
    if ((e==-ENETDOWN || e==-EAGAIN || e==-ENODEV || e==-ENXIO) && ++g->preload_tries<12) { g->preload_at=now+5000; return; }
    g->preload_done=1; lgn_note(g,"[logon] LMHOSTS #PRE preload failed: %d",e);
}
static void advance(struct lgn *g)
{
    uint64_t now=now_of(g);
    struct lgn_session *s=&g->session;
    if (!g->preload_done && g->sys->netbios_preload && now>=g->preload_at) preload_lmhosts(g,now);
    /* sec-user-06: during a self-test boot (fx-selftest) the kernel's check
     * security.lock_latency enters the secure attention as the physical
     * Ctrl+Alt+Del does; LOGON leaves its security menu by itself once, so
     * the unattended run measures conceal and restore and ends at the
     * desktop. A gate still draining retries every 500 ms (at most 20). */
    if (g->selftest_return_at && now>=g->selftest_return_at) {
        int e=g->mode==LGN_MODE_SECURITY ? menu_return(g) : 0;
        if ((e==-EAGAIN || e==-EBUSY) && ++g->selftest_tries<20) g->selftest_return_at=now+500;
        else {
            g->selftest_return_at=0; g->selftest_returned=1;
            lgn_note(g,"[logon] self-test: security menu returned result=%d",e);
        }
    }
    if (!g->boot_valid && !s->phase) {
        int e=console_enter(g,0,CIUKI_SECURITY_SECURE_ATTENTION);
        if (e==-EBUSY) adopt(g);
        else if (e) { if (now>=g->next_enter) { lgn_note(g,"[logon] boot gate refused: %d",e); g->next_enter=now+1000; } }
    }
    if (!g->accounts_ready && !g->list_pending && now>=g->next_list) {
        if (!lgn_auth_queue(g,LGN_AUTH_LIST,0,NULL,0,LGN_PURPOSE_LIST,NO_LINK,0)) g->list_pending=1;
        else g->next_list=now+LGN_LIST_RETRY_MS;
    }
    if (g->enter_reason && s->phase==LGN_ACTIVE && now>=g->next_enter) {
        uint32_t mode=g->enter_mode;
        int e=console_enter(g,s->id,g->enter_reason);
        if (e && e!=-EBUSY) { lgn_note(g,"[logon] secure entry failed: %d",e); g->enter_reason=0; g->enter_mode=0; }
        /* A completed entry that kept or raised authentication is a lock. */
        if (!e) {
            if (s->console.authentication_required) set_screen(g,LGN_MODE_LOCKED);
            else if (mode==LGN_MODE_SECURITY || mode==LGN_MODE_HIDDEN)
                session_gate_ready(g,mode==LGN_MODE_HIDDEN || firmware_resumed(g));
            else if (mode) set_screen(g,mode);
        }
    }
    switch (s->phase) {
    case LGN_NONE:
        if (g->power_action) break;
        if (volume_closed(g,0)) {
            g->autologon_done=1; g->correlation.autologon_used=1;
            set_screen(g,LGN_MODE_WELCOME); break;
        }
        if (g->enrolling) { if (g->mode!=LGN_MODE_ENROLL && g->mode!=LGN_MODE_POWER) set_screen(g,LGN_MODE_ENROLL); break; } /* sec-user-04 */
        if (g->accounts_ready && !g->autologon_done && (g->safe || !g->autologon_candidate)) {
            g->autologon_done=1; g->correlation.autologon_used=1; /* consumed: never later in this boot */
            lgn_note(g,"[logon] automatic logon not applicable safe=%d",g->safe);
            set_screen(g,LGN_MODE_WELCOME);
        } else if (g->accounts_ready && g->own_generation && !g->autologon_done && g->boot_valid && recovery_closed(g)) {
            /* fx-bc-st2: the restored accounts are not imported yet: no automatic logon this boot. */
            g->autologon_done=1; g->correlation.autologon_used=1;
            lgn_note(g,"[logon] automatic logon withheld: system recovery pending");
            set_message(g,LGN_MSG_RECOVERY,0); set_screen(g,LGN_MODE_WELCOME);
        } else if (g->accounts_ready && g->own_generation && !g->autologon_done && g->boot_valid) autologon(g);
        else if (g->accounts_ready && g->autologon_done && (g->mode==LGN_MODE_STARTING || g->mode==LGN_MODE_UNAVAILABLE)) {
            /* An automatic logon in flight keeps the waiting screen. */
            int pending=0;
            for (unsigned i=0;i<4;i++) pending|=g->verify[i].occupied && g->verify[i].link==NO_LINK;
            for (unsigned i=0;i<g->auth.queued;i++) pending|=g->auth.queue[i].link==NO_LINK && g->auth.queue[i].purpose!=LGN_PURPOSE_LIST;
            pending|=g->auth.busy && g->auth.active.link==NO_LINK && g->auth.active.purpose!=LGN_PURPOSE_LIST;
            if (!pending) set_screen(g,LGN_MODE_WELCOME);
        } else if (!g->accounts_ready && g->unavailable_since && now-g->unavailable_since>=LGN_UNAVAILABLE_MS && !g->probe_pending &&
                   !preparing(g,now))   /* fx-safefirst */
            set_screen(g,LGN_MODE_UNAVAILABLE);
        break;
    case LGN_CREATE: if (now>=s->next_poll) session_create(g); break;
    case LGN_NETWORK: {
        int e=g->sys->network_bind(g->sys->ctx,s->uid,s->id,s->network_attempt);
        if(e==-EAGAIN)break;
        if(e)session_failed(g,e,LGN_MSG_NETWORK_REQUIRED);else s->phase=LGN_LAUNCH_W32;
        break;
    }
    case LGN_LAUNCH_W32: {
        int e=launch(g,CIUKI_SECURITY_LAUNCH_W32SRV);
        if (e) session_failed(g,e,LGN_MSG_START_FAILED); else s->phase=LGN_LAUNCH_DESKTOP;
        break;
    }
    case LGN_LAUNCH_DESKTOP: {
        int e=launch(g,CIUKI_SECURITY_LAUNCH_DESKTOP);
        if (e) session_failed(g,e,LGN_MSG_START_FAILED); else { s->phase=LGN_POLL; s->next_poll=now; }
        break;
    }
    case LGN_POLL: if (now>=s->next_poll) { s->next_poll=now+LGN_POLL_MS; session_poll(g); } break;
    case LGN_ACTIVE: if (now>=s->next_poll) { s->next_poll=now+WATCH_MS; session_watch(g); } break;
    case LGN_ENDING: if (now>=s->next_poll) { s->next_poll=now+LGN_COLLECT_MS; session_collect(g); } break;
    }
}
void lgn_pass(struct lgn *g)
{
    lgn_links_accept(g);
    lgn_links_receive(g);
    lgn_auth_poll(g);
    advance(g);
    lgn_auth_poll(g);
    uint64_t now=g->sys->now_ms(g->sys->ctx);
    if (g->power_action && !g->power_issued && !g->session.phase && now>=g->power_next) {
        /* The synchronous power syscall stops LOGON_UI with the services.
         * Give it a chance to replace the logoff frame before entering it.
         * A failed/missing UI never blocks shutdown indefinitely. */
        if (!g->power_presented && now<g->power_present_until) return;
        if (!g->power_deadline && !g->power_presented)
            lgn_note(g,"[logon] power screen presentation timed out; continuing");
        /* Call 73 can return EBUSY after irreversible progress as well as
         * before it. QUERY, rather than errno, decides whether retry is safe. */
        unsigned action=g->power_action;
        g->power_issued=1;
        if (!g->power_deadline) {
            g->power_deadline=now+LGN_POWER_RETRY_TOTAL_MS;
            lgn_note(g,"[logon] %s requested at the logon screen",action==LGN_EVENT_RESTART ? "restart" : "shutdown");
        }
        int e=g->sys->power ? g->sys->power(g->sys->ctx,action,g->power_session) : -ENOSYS;
        int progress=e ? (g->sys->power_query ? g->sys->power_query(g->sys->ctx) : -ENOSYS) : 0;
        now=now_of(g);
        /* fx-hlautorun: QUERY names the refusing component (bits 8-23). */
        g->power_refused=progress>0 ? ((uint32_t)progress&LGN_STATE_REFUSED_MASK) : 0;
        if (e && g->power_refused)
            lgn_note(g,"[logon] power refused component=%u instance=%u error=%d",
                     (g->power_refused>>LGN_STATE_REFUSED_SHIFT)&255u,(g->power_refused>>LGN_STATE_INSTANCE_SHIFT)&255u,e);
        if (e && (progress<0 || (progress&(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN)))) {
            g->power_progress=progress<0 || (progress&CIUKI_POWER_UNCERTAIN) ?
                LGN_STATE_POWER_UNCERTAIN : LGN_STATE_POWER_STOPPED;
            g->power_next=g->power_deadline=0;
            lgn_note(g,"[logon] power request refused: %d progress=%d",e,progress);
            set_message(g,LGN_MSG_NONE,e);
            return;
        }
        if (e==-EBUSY && now<g->power_deadline) { g->power_issued=0; g->power_next=now+LGN_POWER_RETRY_MS; return; }
        g->power_next=g->power_deadline=0;
        if (e) {
            lgn_note(g,"[logon] power request refused: %d",e);
            g->power_action=0; g->power_session=0; g->power_issued=0; set_message(g,LGN_MSG_POWER_FAILED,e); set_screen(g,LGN_MODE_WELCOME);
        }
    }
}
void lgn_step(struct lgn *g, unsigned idle_ms)
{
    lgn_pass(g);
    (void)lgn_links_listen(g); /* fx-acceptwake: retried each pass until it exists */
    int fds[LGN_LINKS+2];
    unsigned n=lgn_wait_fds(g,fds,LGN_LINKS+2);
    unsigned wait=idle_ms;
    uint32_t phase=g->session.phase;
    if (phase==LGN_LAUNCH_W32 || phase==LGN_LAUNCH_DESKTOP || (phase==LGN_CREATE && g->session.next_poll<=g->sys->now_ms(g->sys->ctx))) wait=0;
    else if (phase==LGN_CREATE) wait=LGN_COLLECT_MS;   /* SESSION_CREATE answered EBUSY: a session is still closing */
    else if (phase==LGN_NETWORK || phase==LGN_POLL || g->enter_reason) wait=LGN_POLL_MS;
    else if (phase==LGN_ENDING) wait=LGN_COLLECT_MS;
    else if (phase==LGN_ACTIVE && wait>WATCH_MS) wait=WATCH_MS;
    if ((!g->accounts_ready || !g->boot_valid) && wait>LGN_LIST_RETRY_MS) wait=LGN_LIST_RETRY_MS;
    if (g->power_action && !g->power_issued && wait>LGN_POWER_RETRY_MS) wait=LGN_POWER_RETRY_MS;
    if (wait) (void)g->sys->wait(g->sys->ctx,fds,n,wait);
}
void lgn_close(struct lgn *g)
{
    acct_logon_clear(&g->correlation);
    if (g->auth.fd>=0) g->sys->close(g->sys->ctx,g->auth.fd);
    g->auth.fd=-1;
    for (unsigned i=0;i<LGN_LINKS;i++) {
        if (g->links[i].occupied && g->links[i].fd>=0) g->sys->close(g->sys->ctx,g->links[i].fd);
        g->links[i].occupied=0; g->links[i].fd=-1;
    }
    if (g->listener) { g->sys->close(g->sys->ctx,g->listener-1); g->listener=0; }
}
