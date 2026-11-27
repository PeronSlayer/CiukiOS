/* Private shell/Control Panel model. SPDX-License-Identifier: MIT */
#ifndef DESK_STARTUP_H
#define DESK_STARTUP_H
#include "shell_link.h"
#include <errno.h>
#include <stdint.h>
#define DESK_STARTUP_MAX 128u
#define DESK_STARTUP_FOLDER "/WINDOWS/Start Menu/Programs/StartUp"
/* fx-layout L5: the All Users StartUp folder of this session (contract
 * folder 37): the layout-0 spelling above unless the session is native.
 * The value is a constant string. */
#include "profile.h"
static inline const char *desk_startup_folder(void) { return profile_machine_folder(37,DESK_STARTUP_FOLDER); }
/* First six sources are registry keys, source 6 is the Startup folder. */
struct desk_startup_entry {
    struct desk_launch_record launch;
    char name[1021], command[2048];
    unsigned source;
    int enabled;
    int error;
};
/* The input path owns the latch, so late input and queue drains count too. */
struct desk_startup_gate { uint64_t deadline; int done, skip; unsigned retries; };
static inline void desk_startup_key(struct desk_startup_gate *s,const struct ciuki_input_event *e)
{
    if (!s->done && e->type==CIUKI_INPUT_KEY && e->value &&
        (e->code==CIUKI_KEY_LEFTSHIFT || e->code==CIUKI_KEY_RIGHTSHIFT)) s->skip=1;
}
static inline int desk_startup_due(struct desk_startup_gate *s,int presented,int empty,uint64_t now)
{
    if (s->done || !presented) return 0;
    if (!s->deadline) s->deadline=now+1000000000ull;
    if (!empty || now<s->deadline) return 0;
    s->done=1; return 1;
}
/* fx-desk-threads: desk_startup_begin found no thread for the startup worker
 * (EAGAIN: the process thread bound or the commit limit refused it). A slot
 * frees as soon as an on-demand job ends, so the gate re-arms and the same
 * snapshot is tried again every DESK_STARTUP_RETRY_NS, at most
 * DESK_STARTUP_RETRIES times (15 s); Windows 98 Explorer likewise processes
 * the Run keys and the StartUp group once the shell is up, not at a fixed
 * instant. Only another error, or the last refusal, is the caller's to
 * report. Returns that error, or 0 when the gate was re-armed. */
#define DESK_STARTUP_RETRIES 30u
#define DESK_STARTUP_RETRY_NS 500000000ull
static inline int desk_startup_refused(struct desk_startup_gate *s,int error,uint64_t now)
{
    if (error!=-EAGAIN || s->retries>=DESK_STARTUP_RETRIES) return error;
    s->retries++; s->done=0; s->deadline=now+DESK_STARTUP_RETRY_NS;
    return 0;
}
const char *desk_startup_source(unsigned);
int desk_startup_command(const char *, struct desk_launch_record *);
int ciuki_win32_startup_list(struct desk_startup_entry *, unsigned);
int ciuki_win32_startup_consume(const struct desk_startup_entry *);
int desk_startup_list_at(const char *folder, const char *registry, struct desk_startup_entry *, unsigned);
/* sec-user-05: folder (All Users StartUp) then personal (the user's), NULL for none. */
int desk_startup_list_folders_at(const char *folder, const char *personal, const char *registry,
                                 struct desk_startup_entry *, unsigned);
int desk_startup_enable_at(const char *registry, const struct desk_startup_entry *, int);
int desk_startup_execute(struct desk_startup_entry *, unsigned, int skip,
                         int (*consume)(const struct desk_startup_entry *),
                         int (*launch)(const struct desk_launch_record *));
/* fx-instacc round 3 (lead decision 1): in a logon session the HKLM
 * RunServicesOnce and RunOnce values (sources 0 and 2) belong to the
 * restart journals (apps/registry/restart_work.c): Windows 9x runs them at
 * the start of the system, not at each logon (Resource Kit wrkc10_5.htm,
 * wrkc27_2.htm; Wine 10.0 wineboot.c:1910-1925). The logon pass leaves
 * them in the hive, neither consumed nor launched.
 * fx-instacc round 4 (review finding 2, lead's round 4 item 1): HKCU RunOnce
 * (source 3) too: no one-shot queue runs raw in a logon session. The user's
 * values enter personal.v2 at the logon's boot check (RB_ADMIT_LOGON) and
 * run after Run/StartUp through the journal (finding 13). Returns the
 * entries kept, in order, and records each left one. */
static inline int desk_startup_journalled(unsigned source) { return source==0 || source==2 || source==3; }
unsigned desk_startup_leave_machine_once(struct desk_startup_entry *, unsigned count);
/* logon: the desktop of a logon session (d->logon_session). */
int desk_startup_begin(int skip, int logon);
/* Host tests: the same worker on other locations; folder/registry must
 * outlive it. desk_startup_completed counts finished workers. */
int desk_startup_begin_at(int skip, int logon, const char *folder, const char *registry);
unsigned desk_startup_completed(void);
/* fx-instacc round 5 (D12): workers begun (a pass runs while started > completed). */
unsigned desk_startup_started(void);
/* fx-bc-ux1 (BT-14): 1 when the user's Welcome to CiukiOS setting is on
 * (WELCOME_KEY Show, absent = on, as the Windows 98 Run value "Welcome"),
 * 0 when it is off or the root cannot be read. */
int desk_welcome_wanted_at(const char *registry);
/* The worker found the setting on: 1 once, then 0. The desktop then opens
 * Welcome with the other startup programs (Shift skips both). */
int desk_startup_welcome_take(void);
#endif
