/* SPDX-License-Identifier: MIT
 * G14 desktop side of the startup recovery (docs/design/startup-recovery.md
 * sections 2.3-2.5): Safe mode's corner labels and notice, the Command
 * prompt only shell (one maximized Terminal, reopened when it exits, WIN
 * leaves it), the notices of this start (a failed previous start, drivers
 * the Automatic Skip Driver agent skipped, ScanDisk results) and Registry
 * Checker (a damaged root restored, the daily backup). */
#include "desktop.h"
#include "shell.h"
#include "../sysrecovery/recovery.h"
#include "update_notice.h"
#include <ciuki/recovery.h>
#include "worker_role.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "l10n.h"   /* fx-l10n */

#define NOTICES 6
struct notice { char title[48], text[320]; int icon, dialog; };
static struct notice queue[NOTICES];
static unsigned queued, shown;
static uint64_t terminal_launch_ns;
static struct desk_update_notice update_notice;   /* fx-notify: posted once the shell runs */
static int update_pending;
static uint64_t update_poll_ns;
static uint32_t update_sequence, update_phase, update_generation;
static int update_primed;   /* the first status poll of a session only records the state */
static char update_target[68];
static int terminal_zoomed_pid;

static void notice(const char *title, const char *text, int icon, int dialog)
{
    if (queued == NOTICES) return;
    struct notice *n = &queue[queued++];
    snprintf(n->title, sizeof(n->title), "%s", title);
    snprintf(n->text, sizeof(n->text), "%s", text);
    n->icon = icon; n->dialog = dialog;
}

void desk_recovery_init(struct desktop *d, int safe, int terminal)
{
    d->safe_mode = safe; d->terminal_shell = terminal;
}

static void class_list(uint8_t classes, char *out, size_t cap)
{
    static const char *const names[7] = { N_("the accelerated display driver"), N_("the sound drivers"), N_("the network drivers"),
        N_("the USB drivers"), N_("the serial, parallel, floppy and game ports"), N_("power management"), N_("the startup programs") };
    out[0] = 0;
    for (unsigned c = 0; c < 7; c++) if (classes & (1u << c)) {
        size_t n = strlen(out);
        snprintf(out + n, cap - n, "%s%s", n ? ", " : "", names[c]);
    }
}
/* The summary paragraph only: the dialog holds 320 characters. */
static void scandisk_notice(const struct ciuki_scandisk *r)
{
    char text[2048], title[48];
    scandisk_text(r, text, sizeof(text));
    char *end = strstr(text, "\n\n");
    if (end) *end = 0;
    snprintf(title, sizeof(title), _("ScanDisk Results - (%c:)"), 'A' + (int)(r->drive < 26 ? r->drive : 25));
    char body[320];
    snprintf(body, sizeof(body), _("%.230s\nThe report is SCANDISK.LOG in the system Logs folder."), text);
    notice(title, body, r->flags & CIUKI_SCANDISK_ERRORS ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO,
           (r->flags & CIUKI_SCANDISK_ERRORS) != 0);
}

/* fx-animfluid: the backup of the day (daily_tick below). */
#define DESK_DAILY_DELAY_NS 5000000000ull
static int daily_wanted;
static uint64_t daily_due_ns;
void desk_recovery_start(struct desktop *d)
{
    struct ciuki_recovery_status s;
    int have = !ciuki_recovery_status(&s);
    char text[320], list[256];
    if (d->safe_mode)
        notice(_("Safe mode"), _("CiukiOS is running in safe mode: only the basic drivers are loaded. Sound, network, "
               "USB and the accelerated display are off. To start normally, restart the computer."),
               DU_DLG_ICON_INFO, 1);
    if (d->safe_mode && !d->terminal_shell)
        notice(_("Display problem"), _("If a display driver failed, open System Configuration, choose Selective startup "
               "and clear Load the accelerated display driver. Apply the change, then restart. "
               "CiukiOS will use the basic display driver."), DU_DLG_ICON_WARNING, 1);
    if (d->terminal_shell)
        notice(_("Command prompt only"), _("Only the Terminal runs. Type WIN to start the desktop, SCANREG /RESTORE to "
               "restore the registry or SCANDISK to check a drive."), DU_DLG_ICON_INFO, 0);
    if (have && (s.boot_flags & CIUKI_BOOT_FAILED) && !d->safe_mode)
        notice("CiukiOS", _("CiukiOS did not start correctly the last time. If this happens again, hold Ctrl "
               "(or press F8) while the computer starts and choose Safe mode."), DU_DLG_ICON_WARNING, 0);
    /* fx-hangdiag: the previous session froze and the hardware watchdog
     * restarted the computer, or it ended without an orderly shutdown after
     * a lockup, a graphics engine hang or a fatal error was recorded. */
    struct ciuki_hang_report hang;
    if (!d->terminal_shell && !ciuki_hang_report(&hang) && (hang.flags & CIUKI_HANG_VALID) &&
        (hang.end == CIUKI_HANG_END_WATCHDOG || (hang.end == CIUKI_HANG_END_UNCLEAN && hang.event))) {
        hang.text[sizeof(hang.text) - 1] = 0;
        snprintf(text, sizeof(text), _("Previous boot: %s. The details are in the boot log."), hang.text);
        notice("CiukiOS", text, DU_DLG_ICON_WARNING, 0);
    }
    if (have && s.newly_skipped) {
        class_list(s.newly_skipped, list, sizeof(list));
        snprintf(text, sizeof(text), s.newly_skipped & (s.newly_skipped - 1) ?
                 _("Automatic Skip Driver: %s stopped CiukiOS from starting twice and were skipped. "
                   "Use System Configuration to enable it again.") :
                 _("Automatic Skip Driver: %s stopped CiukiOS from starting twice and was skipped. "
                   "Use System Configuration to enable it again."), list);
        notice(_("Automatic Skip Driver"), text, DU_DLG_ICON_WARNING, 1);
    }
    /* fx-notify: CiukiOS Update's state at this start, read once (no polling). */
    /* Static: the job record grew with fx-updateux and the desktop's start
     * runs once on its own thread; the 4 KiB frame limit stays intact. */
    static struct ciuki_update_job update;
    memset(&update, 0, sizeof(update)); update.action = CIUKI_UPDATE_STATUS;
    if (!d->terminal_shell && !ciuki_update(&update)) update_pending = desk_update_notice(&update, &update_notice);
    /* sec-sysvc2: the at-start ScanDisk reports go to SCANDISK.LOG as a
     * SYSTEM job, whoever logs on (XP logs autochk's result as the system,
     * not as the user); the kernel writes them once from its own records.
     * An older kernel (ENOSYS) or no managed system volume (ENODEV): the
     * desktop appends them as before. */
    uint32_t appended = 0;
    int job = ciuki_system_job(CIUKI_SYSTEM_JOB_STARTUP_REPORT, &appended) ? errno : 0;
    for (unsigned drive = 2; drive < 26; drive++) {
        struct ciuki_scandisk r;
        if (ciuki_scandisk_report(drive, &r) || !(r.flags & CIUKI_SCANDISK_RAN)) continue;
        if (job == ENOSYS || job == ENODEV) (void)scandisk_log("", &r, (int64_t)time(NULL));
        scandisk_notice(&r);
    }
    /* Registry Checker, as ScanRegW at every start. sec-sysvc2: the SYSTEM
     * registry broker restored a damaged root (or a backup an administrator
     * chose) before anything used the registry; the backup of the day is its
     * SYSTEM job, asked for by every session (rc_daily). Not in Command
     * prompt only, where SCANREG is the user's tool. */
    if (!d->terminal_shell && !d->sh.gate) {
        struct rc_status st;
        int known = !rc_status("", &st);
        if (known && st.restored) {
            snprintf(text, sizeof(text), _("Registry Checker found an error in the system registry and restored "
                 "it from the backup %s."), st.from);
            notice(_("Registry Checker"), text, DU_DLG_ICON_WARNING, 1);
        }
        if (known && st.applied[0]) {
            snprintf(text, sizeof(text), _("Registry Checker restored the registry from the backup %s."), st.applied);
            notice(_("Registry Checker"), text, DU_DLG_ICON_INFO, 0);
        }
        /* fx-animfluid: the backup of the day is asked for by a worker once
         * the desktop is on screen (daily_tick). The request copies the
         * registry inside the broker and answered after 1005 ms on the trial
         * machine (boot 47, "[registry] slow-request op=36 ms=1005"), on the
         * desktop thread, before its first turn and first frame. */
        daily_wanted = 1;
    }
}
/* Registry Checker's backup of the day. Windows 98 makes it "each day
 * following a successful Windows 98 system startup" (Resource Kit chapter
 * 27, "Registry Checker"; ScanRegW /autorun is a Run-key program started
 * by the running shell), so it never delays the desktop's own thread. One detached worker a
 * session, DESK_DAILY_DELAY_NS after the first presented frame; a lease
 * (full-screen program) postpones it. Each checker call owns its endpoint
 * (apps/sysrecovery/regcheck.c ask), so it shares nothing with this thread.
 * fx-w32fix round 2: as a background job its request waits up to
 * REG_RPC_BACKGROUND_MS (it ended at the interactive 5 s with -110 while the
 * broker made the backup in 5682 ms on image a7530f8447db02dc). */
static void *daily_run(void *unused)
{
    (void)unused;
    desk_worker_role("registry-daily");
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int made = 0, offset = 0;
    time_t now = time(NULL);
    struct tm local, utc;
    if (localtime_r(&now, &local) && gmtime_r(&now, &utc))
        offset = (int)((mktime(&local) - mktime(&utc)) / 60);
    int e = rc_daily("", (int64_t)now, offset, &made);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    long long ms = (long long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
    fprintf(stderr, "[desktop] registry-daily ms=%lld made=%d result=%d thread=worker\n", ms, made, e);
    return NULL;
}
/* 1: the worker was started on this turn. */
static int daily_tick(struct desktop *d)
{
    if (!daily_wanted || !d->presents || d->v3_lease_state || d->power.state) return 0;
    if (!daily_due_ns) { daily_due_ns = d->now_ns + DESK_DAILY_DELAY_NS; return 0; }
    if (d->now_ns < daily_due_ns) return 0;
    daily_wanted = 0;
    pthread_attr_t attr; pthread_t thread;
    int e = pthread_attr_init(&attr);
    if (e) return 0;
    (void)pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    e = pthread_create(&thread, &attr, daily_run, NULL);
    pthread_attr_destroy(&attr);
    if (e) fprintf(stderr, "[desktop] registry-daily ms=0 made=0 result=%d thread=none\n", -e);
    return !e;
}

static int terminal_client(const struct desktop *d)
{
    for (int i = 0; i < DESK_CLIENTS; i++)
        if ((d->clients[i].window || d->clients[i].spawn_pending) && d->clients[i].program == DESK_APP_TERMINAL &&
            !d->clients[i].closing) return i;
    return -1;
}
void desk_recovery_tick(struct desktop *d)
{
    if(d->shell && !d->terminal_shell && !d->sh.gate && !d->sh.user_gate &&
       (!update_poll_ns || d->now_ns-update_poll_ns>=1000000000ull)) {
        update_poll_ns=d->now_ns ? d->now_ns : 1;
        struct ciuki_update_job j={.action=CIUKI_UPDATE_STATUS};
        int polled=!ciuki_update(&j);
        if(polled && !update_primed) {
            /* Windows Update never opens by itself: the first poll of a session
             * (a staged package, or the DONE phase the kernel keeps reporting
             * after an install) only records the state and raises the notice.
             * The centre opens on a transition seen during the session. */
            update_primed=1;
            update_sequence=j.sequence; update_phase=j.phase; update_generation=j.generation;
            snprintf(update_target,sizeof(update_target),"%s",j.target);
            update_pending=desk_update_notice(&j,&update_notice);
        } else if(polled && (j.sequence!=update_sequence || j.phase!=update_phase ||
           j.generation!=update_generation || strcmp(j.target,update_target))) {
            int fresh=j.sequence!=update_sequence || strcmp(j.target,update_target);
            int moved=j.phase!=update_phase && j.phase!=CIUKI_UPDATE_PHASE_IDLE && j.phase!=CIUKI_UPDATE_PHASE_DONE;
            int transition=fresh || moved;
            int attention=(fresh || (moved && (j.phase==CIUKI_UPDATE_PHASE_PENDING || j.phase==CIUKI_UPDATE_PHASE_FAILED)));
            update_sequence=j.sequence; update_phase=j.phase; update_generation=j.generation;
            snprintf(update_target,sizeof(update_target),"%s",j.target);
            update_pending=desk_update_notice(&j,&update_notice);
            if(transition) {
                int open=0;
                for(int i=0;i<DESK_CLIENTS;i++) if(d->clients[i].window &&
                   !strcmp(d->clients[i].application,"update")) {
                    open=1;
                    if(attention) { if(d->clients[i].minimized)desk_minimize(d,i); else desk_focus(d,i); }
                }
                if(!open)(void)desk_task_launch(d,"update",NULL);
            }
        }
    }
    if (update_pending && d->shell && !d->sh.gate && !d->sh.user_gate) {
        update_pending = 0;
        desk_shell_notify_system(d, SH_NOTIFY_UPDATE, update_notice.urgency, update_notice.title, update_notice.text,
                                 update_notice.key, update_notice.label);
    }
    (void)daily_tick(d);
    if (shown < queued) {
        int busy = d->sh.notification.active;
        for (int i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].internal == DESK_INTERNAL_MESSAGE) busy = 1;
        if (!busy) {
            struct notice *n = &queue[shown++];
            if (n->dialog) desk_shell_notice_class(d, n->title, n->text, n->icon);
            else desk_shell_notify(d, n->title, n->text, n->icon, SH_NOTIFY_DETAILS);
        }
    }
    if (!d->terminal_shell || d->power.state) return;
    int i = terminal_client(d);
    if (i < 0) {
        /* The command prompt never disappears: reopen it (at most every 2 s). */
        if (terminal_launch_ns && d->now_ns - terminal_launch_ns < 2000000000ull) return;
        terminal_launch_ns = d->now_ns ? d->now_ns : 1;
        (void)desk_task_launch(d, "terminal", NULL);
        return;
    }
    struct desk_client *c = &d->clients[i];
    if (c->window && !c->zoomed && c->resizable && (int)c->pid != terminal_zoomed_pid) {
        terminal_zoomed_pid = (int)c->pid;
        desk_zoom(d, i);
    }
}
int desk_recovery_startup_allowed(const struct desktop *d)
{
    struct ciuki_recovery_status s;
    if (d->safe_mode || d->terminal_shell) return 0;
    return ciuki_recovery_status(&s) || !((s.boot_flags >> CIUKI_BOOT_SKIP_SHIFT) & CIUKI_RECOVERY_STARTUP);
}
