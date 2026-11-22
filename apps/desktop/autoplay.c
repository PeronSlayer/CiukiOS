/* SPDX-License-Identifier: MIT */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L   /* clock_gettime: the worker times its probe (fx-animfluid round 4) */
#endif
#include "desktop.h"
#include "worker_role.h"
#include "autoplay.h"
#include "shell_link.h"
#include "diag_record.h"
#include "exe_kind.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __i386__
#include <ciuki/raw.h>
#endif
#include "l10n.h"   /* fx-l10n */
enum { AP_JOB_PROBE=1, AP_JOB_SAVE };
/* One slot remains owned by the worker from submission through collection.
 * Only the frame thread changes shell state. I/O never holds the mailbox. */
struct ap_worker {
    pthread_mutex_t lock; pthread_cond_t changed; pthread_t thread;
    struct desktop *desktop;
    const struct fm_vfs *fs;
    struct ap_workspace *workspace;
    int (*preference)(struct desktop *,const char *,const char *,int);
    struct ciuki_media_volume volume;
    struct ap_content content;
    int job, busy, ready, stopping, action, saved, error;
    uint32_t probe_ms, preference_ms;   /* fx-animfluid round 4: the last probe job */
    const char *activity;
};
static uint64_t worker_clock(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return 0;
    return (uint64_t)t.tv_sec*1000000000ull+(uint64_t)t.tv_nsec;
}
static uint64_t autoplay_now(const struct desktop *d)
{ return d->time_ns ? d->time_ns() : d->now_ns; }
static int submit(struct desk_autoplay *,int);
static void activity(struct ap_worker *w,const char *name)
{ __atomic_store_n(&w->activity,name,__ATOMIC_RELEASE); }
static void probe_activity(void *ctx,const char *name) { activity(ctx,name); }
static void budget_log(const struct ap_worker *w)
{
    char line[128]; int n=snprintf(line,sizeof(line),"[desktop] autoplay drive=%c budget=%s entries=%u ms=%u",
        'A'+w->volume.drive,w->content.budget,w->content.entries,w->content.ms);
    if (n<=0 || (size_t)n>=sizeof(line)) return;
#ifdef __i386__
    /* The diagnostic sink also reaches BOOT.LOG, without FILE/VFS locks. */
    (void)ciuki_raw_debug_write((uint32_t)(uintptr_t)line,(uint32_t)n,0,0,0,0);
#else
    fprintf(stderr,"%s\n",line);
#endif
}
/* fx-accept: one line per AutoPlay event, also in quiet boots: the content
 * probe of a new volume (the root listing count the acceptance suite compares
 * with the generated disc), the prompt and the launched action. */
static void autoplay_record(const char *line, int n)
{
    if (n<=0 || n>=128) return;
    desk_diag_record(line,n);
}
static void probe_log(const struct ap_worker *w,int result)
{
    char line[128]; int n=snprintf(line,sizeof(line),"[desktop] autoplay probe drive=%c entries=%u run_kind=%u music=%u pictures=%u result=%d",
        'A'+w->volume.drive,w->content.entries,(unsigned)w->content.run_kind,!!w->content.music[0],!!w->content.picture[0],result);
    autoplay_record(line,n);
}
static void *autoplay_worker(void *arg)
{
    desk_worker_role("autoplay");
    struct ap_worker *w=arg;
    pthread_mutex_lock(&w->lock);
    for (;;) {
        activity(w,"mailbox-wait");
        while (!w->job && !w->stopping) pthread_cond_wait(&w->changed,&w->lock);
        if (w->stopping) break;
        int job=w->job; w->job=0; w->busy=1;
        pthread_mutex_unlock(&w->lock);
        w->error=0; w->saved=-1;
        if (job==AP_JOB_PROBE) {
            uint64_t began=worker_clock();
            int probed=ap_probe_workspace(w->fs,w->volume.drive,&w->content,w->workspace);
            uint64_t probed_at=worker_clock();
            if (probed) {
                memset(&w->content,0,sizeof(w->content));
                snprintf(w->content.root,sizeof(w->content.root),"/mnt/%c",'a'+w->volume.drive);
            }
            if (w->content.budget) budget_log(w);
            probe_log(w,probed);
            activity(w,"preference-read");
            if (!w->content.budget && w->volume.id[0] && w->preference)
                w->saved=w->preference(w->desktop,w->volume.id,NULL,-1);
            w->probe_ms=(uint32_t)((probed_at-began)/1000000ull);
            w->preference_ms=(uint32_t)((worker_clock()-probed_at)/1000000ull);
        } else {
            activity(w,"preference-write");
            const char *label=w->content.inf.label[0] ? w->content.inf.label : w->volume.label;
            if (w->preference(w->desktop,w->volume.id,label,w->action)<0) w->error=1;
        }
        pthread_mutex_lock(&w->lock);
        w->busy=0; w->ready=1;
        desk_wake(w->desktop);
    }
    pthread_mutex_unlock(&w->lock); return NULL;
}
int desk_autoplay_prepare(struct desktop *d)
{
    struct desk_autoplay *a=&d->sh.autoplay;
    if (a->worker || !d->autoplay_fs || d->sh.gate) return 0;
    if (!a->workspace) return ENOMEM;
    struct ap_worker *w=calloc(1,sizeof(*w)); if (!w) return ENOMEM;
    w->desktop=d; w->fs=d->autoplay_fs; w->workspace=a->workspace;
    ap_workspace_observe(w->workspace,probe_activity,w);
    w->preference=d->autoplay_preference; activity(w,"starting");
    int e=pthread_mutex_init(&w->lock,NULL);
    if (e) { free(w); return e; }
    e=pthread_cond_init(&w->changed,NULL);
    if (e) { pthread_mutex_destroy(&w->lock); free(w); return e; }
    e=pthread_create(&w->thread,NULL,autoplay_worker,w);
    if (e) { pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock); free(w); return e; }
    a->worker=w; return 0;
}
int desk_autoplay_busy(struct desktop *d)
{
    struct desk_autoplay *a=&d->sh.autoplay;
    struct ap_worker *w=a->worker;
    if (!w) return 0;
    /* Shutdown stops ordinary service, but an accepted preference still
     * needs submission. Retrying here does not wait for its disk write. */
    if (a->phase==AP_SAVE_PENDING && submit(a,AP_JOB_SAVE)) a->phase=AP_SAVING;
    if (w->desktop && w->desktop->wake) pthread_mutex_lock(&w->lock);
    else if (pthread_mutex_trylock(&w->lock)) return 1;
    int busy=w->job || w->busy || a->phase==AP_SAVE_PENDING;
    pthread_mutex_unlock(&w->lock); return busy;
}
void desk_autoplay_stop(struct desktop *d)
{
    struct ap_worker *w=d->sh.autoplay.worker;
    if (!w) return;
    pthread_mutex_lock(&w->lock); w->stopping=1;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread,NULL); pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock);
    ap_workspace_observe(w->workspace,NULL,NULL);
    free(w); d->sh.autoplay.worker=NULL; d->sh.autoplay.phase=AP_IDLE;
}
const char *desk_autoplay_activity(const struct desktop *d)
{
    struct ap_worker *w=d ? d->sh.autoplay.worker : NULL;
    return w ? __atomic_load_n(&w->activity,__ATOMIC_ACQUIRE) : "unavailable";
}
static int submit(struct desk_autoplay *a,int job)
{
    struct ap_worker *w=a->worker;
    if (!w) return 0;
    pthread_mutex_lock(&w->lock);
    int available=!w->job && !w->busy && !w->ready && !w->stopping;
    if (available) {
        w->volume=a->active; w->action=a->selected;
        if (job==AP_JOB_SAVE) w->content=a->content;
        w->job=job; pthread_cond_signal(&w->changed);
    }
    pthread_mutex_unlock(&w->lock); return available;
}
static int take(struct desk_autoplay *a,int *error)
{
    struct ap_worker *w=a->worker;
    if (!w) return 0;
    pthread_mutex_lock(&w->lock);
    int ready=w->ready;
    if (ready) {
        if (a->phase==AP_PROBING) { a->content=w->content; a->saved=w->saved; a->probe_ms=w->probe_ms; a->preference_ms=w->preference_ms; }
        *error=w->error; w->ready=0;
    }
    pthread_mutex_unlock(&w->lock); return ready;
}
const char *ap_action_name(int action)
{
    static const char *const names[]={N_("Open folder to view files"),N_("Play music"),N_("View pictures"),N_("Run program"),N_("Do nothing")};
    return action>=0 && action<AP_CHOICES ? _(names[action]) : _("Ask every time");
}
int desk_autoplay_enabled(const struct desktop *d,int a)
{
    const struct ap_content *c=&d->sh.autoplay.content;
    if (c->cd_audio) return a==AP_MUSIC || a==AP_NOTHING;
    return a==AP_FOLDER || a==AP_NOTHING || (a==AP_MUSIC && c->music[0]) || (a==AP_PICTURES && c->picture[0]) ||
        (a==AP_RUN && (c->run_kind==1 || c->run_kind==2));
}
const char *desk_autoplay_label(const struct desktop *d,int a,char *out,size_t size)
{
    const struct ap_content *c=&d->sh.autoplay.content;
    if (c->cd_audio && a==AP_MUSIC) return _("Play audio CD");
    if (a!=AP_RUN) return ap_action_name(a);
    const char *name=c->program[0] ? strrchr(c->program,'/') : NULL; name=name ? name+1 : c->inf.open;
    /* fx-autorun: Windows (PE and 16-bit NE) programs start through the
     * Win32 personality; an entry that cannot start says why. */
    if (c->run_kind==1 || c->run_kind==2) snprintf(out,size,_("Run %.40s"),name);
    else snprintf(out,size,_("Run %.40s (%s)"),name,c->run_reason ? _(c->run_reason) : _("unavailable"));
    return out;
}
/* fx-autorun: Windows 98 Resource Kit, App. G "Shortcuts for Objects,
 * Folders, and Windows Explorer": "To bypass Autorun when inserting a
 * compact disc: Press SHIFT while inserting the compact disc." Microsoft
 * "Enabling and Disabling AutoRun": "Users can manually suppress AutoRun by
 * holding down the SHIFT key when they insert the CD-ROM." The desktop sees
 * every key first (desk_shell_key keeps the modifier state), so Shift held
 * when the new medium is observed, or when its probe completes, skips
 * AutoPlay for that insertion only; the drive stays usable. */
static int shift_skip(struct desktop *d,char letter)
{
    if (!(d->sh.modifiers & DU_SHIFT)) return 0;
    char line[96]; int n=snprintf(line,sizeof(line),"[desktop] autoplay skipped drive=%c reason=shift",letter);
    autoplay_record(line,n); return 1;
}
void desk_autoplay_update(struct desktop *d,const struct ciuki_media_volume v[26])
{
    if (!d->autoplay_fs || d->sh.gate) return;
    struct desk_autoplay *a=&d->sh.autoplay;
    for (unsigned i=3;i<26;i++) {
        uint32_t generation=v[i].flags ? v[i].generation : 0;
        if (a->seen[i]==generation) continue;
        if (a->seen[i] && d->media_sound) d->media_sound(d,0);
        if (a->open && a->active.drive==i) {
            for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].internal==DESK_INTERNAL_AUTOPLAY) desk_drop_client(d,k);
            a->open=0; a->want_commit=0;
        }
        if (a->phase==AP_READY && a->active.drive==i) a->phase=AP_IDLE;
        a->waiting&=~(1u<<i); a->seen[i]=generation;
        a->seen_ns[i]=generation ? autoplay_now(d) : 0;
        if (generation) {
            if (d->media_sound) d->media_sound(d,1);
            if (shift_skip(d,(char)('A'+i))) continue;
            a->pending[i]=v[i]; a->waiting|=1u<<i;
        }
    }
}
void desk_autoplay_cd_update(struct desktop *d,const struct ciuki_media_cd_state s[4])
{
    if (!d->autoplay_fs || d->sh.gate) return;
    struct desk_autoplay *a=&d->sh.autoplay;
    for (unsigned i=0;i<4;i++) {
        uint32_t gen=s[i].present && s[i].state==CIUKI_CD_READY && s[i].audio_ready ? s[i].generation : 0;
        if (gen==a->cd_seen[i]) continue;
        a->cd_seen[i]=gen; a->cd_waiting&=~(1u<<i);
        a->cd_seen_ns[i]=gen ? autoplay_now(d) : 0;
        if (a->content.cd_audio && a->content.cd_slot==i) {
            for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].internal==DESK_INTERNAL_AUTOPLAY) desk_drop_client(d,k);
            a->open=0; a->want_commit=0;
            if (a->phase==AP_READY || a->phase==AP_LAUNCH_PENDING) a->phase=AP_IDLE;
        }
        if (gen && !shift_skip(d,s[i].drive<26 ? (char)('A'+s[i].drive) : '?')) a->cd_waiting|=1u<<i;
    }
}
static int current_media(const struct desk_autoplay *a)
{
    if (a->content.cd_audio) return a->content.cd_slot<4 && a->cd_seen[a->content.cd_slot]==a->active.generation;
    return a->active.drive<26 && a->seen[a->active.drive]==a->active.generation;
}
/* Why the input is owned, or NULL. The reason goes into the timing record. */
static const char *input_owner(const struct desktop *d, int prompt)
{
    if (d->sh.lowres.memory.fullscreen) return "fullscreen";
    if (d->v3_lease_state) return "lease";
    /* Windows Shell 4.70+ asks the foreground app to cancel AutoRun;
     * ordinary focus is not cancellation (Microsoft autoplay-reg). Files
     * may stay open across eject/reinsert. Keep shell commands/dialogs and
     * DOS input protected. Prompts can now appear without activation; saved
     * automatic launches still wait for DOS ownership to end. */
    if (d->focus>=0 && d->focus<DESK_CLIENTS && d->clients[d->focus].internal) return "shell-window";
    if (d->focus>=0 && d->focus<DESK_CLIENTS && !prompt && d->clients[d->focus].dosbox) return "dos-window";
    if (d->sh.levels) return "menu";
    if (d->sh.switcher) return "switcher";
    if (d->action>=0 || d->sh.want_run[0]) return "command";
    if (d->keyboard_geometry || d->drag>=0) return "move";
    if (d->sh.volume_open || d->sh.network_open || d->sh.media_open || d->sh.power_open) return "flyout";
    /* Match desk_cursor_update's bounded launch feedback. LOGON's Windows
     * server can leave a transport awaiting its first window; a hidden
     * window can retain a pending presentation. Neither owns input forever
     * merely because that connection is still alive (fx-acc-autoplay). */
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *c=&d->clients[k];
        if (c->channel>=0 && (c->awaiting_frame || c->launch_frame_pending) &&
            d->now_ns>=c->launched_ns && d->now_ns-c->launched_ns<5000000000ull) return "launching";
    }
    return NULL;
}
static int input_owned(const struct desktop *d, int prompt) { return input_owner(d,prompt)!=NULL; }
/* fx-animfluid round 4: a probe is the worker's disc reads, not a window: it
 * waits only for a full-screen program or a game that holds the display
 * (the lease), which would feel them. A menu, a dialog, a drag or a starting
 * program no longer delay it; they still delay the prompt (input_owner). */
static int probe_deferred(const struct desktop *d)
{ return d->sh.lowres.memory.fullscreen || d->v3_lease_state; }
static unsigned span_ms(uint64_t from,uint64_t to)
{ return from && to>from ? (unsigned)((to-from)/1000000ull) : 0u; }
/* One record per prompt or saved action: where the time from the media event
 * went. seen_ms: first observation to now; wait_ms: observation to the probe's
 * start; probe_ms and pref_ms: the worker's disc and registry reads; held_ms:
 * the ready result waiting for the screen or the input, held: its last
 * reason; event_ms: from the later of the observation and the desktop's
 * first frame to now (the delay a user can perceive; the prompt's
 * "[desktop] first-frame name=AutoPlay" counts from the same instant). */
static void timing_record(struct desktop *d,const char *what)
{
    struct desk_autoplay *a=&d->sh.autoplay; uint64_t now=autoplay_now(d);
    uint64_t seen=a->event_ns, origin=seen>a->visible_ns ? seen : a->visible_ns;
    uint64_t free_at=a->ready_ns>origin ? a->ready_ns : origin;
    char line[192]; int n=snprintf(line,sizeof(line),"[desktop] autoplay timing %s seen_ms=%u wait_ms=%u probe_ms=%u pref_ms=%u held_ms=%u held=%s event_ms=%u",
        what,span_ms(seen,now),span_ms(seen,a->submit_ns),(unsigned)a->probe_ms,(unsigned)a->preference_ms,
        span_ms(free_at,now),a->held ? a->held : "none",span_ms(origin,now));
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
}
static void remember(struct desktop *d)
{
    struct desk_autoplay *a=&d->sh.autoplay;
    if (a->always && a->active.id[0] && d->autoplay_preference) a->phase=AP_SAVE_PENDING;
}
/* A refused Windows image (-ENOEXEC) is already explained by the Win32
 * personality's own dialog ("is not a valid Win32 application", "is a
 * 16-bit Windows program ..."); any other failure is AutoPlay's to report. */
static void launch_failed(struct desktop *d,int result)
{
    const struct ap_content *c=&d->sh.autoplay.content;
    if (result==-ENOEXEC) return;
    const char *name=strrchr(c->program,'/'); name=name ? name+1 : c->inf.open;
    char text[200]; snprintf(text,sizeof(text),_("%.48s could not be started.\n%.80s (error %d)"),name,ciuki_strerror(-result),-result);
    desk_shell_notice(d,_("AutoPlay"),text,1);
}
static void execute_later(struct desktop *d)
{
    if (d->sh.autoplay.selected==AP_NOTHING) remember(d);
    else d->sh.autoplay.phase=AP_LAUNCH_PENDING;
}
int desk_autoplay_launch(struct desktop *d)
{
    struct desk_autoplay *a=&d->sh.autoplay; int action=a->selected;
    if (a->phase!=AP_LAUNCH_PENDING || d->power.state || input_owned(d,0)) return 0;
    a->phase=AP_IDLE;
    if (!current_media(a) || !desk_autoplay_enabled(d,action)) return 0;
    int pid=0;
    desk_launch_origin(d,DESK_LAUNCH_AUTOPLAY,NULL);
    if (action==AP_FOLDER) pid=desk_task_launch(d,"files",a->content.root);
    if (action==AP_MUSIC && a->content.cd_audio) {
        struct desk_launch_record *r=calloc(1,sizeof(*r));
        if (!r) return -ENOMEM;
        snprintf(r->label,sizeof(r->label),"%s",_("CD Player"));
        snprintf(r->target,sizeof(r->target),"C:\\WINDOWS\\CDPLAYER.EXE");
        snprintf(r->arguments,sizeof(r->arguments),"--slot=%u",a->content.cd_slot);
        r->show=1;
        pid=d->v3_launch ? d->v3_launch(d,r) : -ENOSYS;
        free(r);
    } else if (action==AP_MUSIC) pid=desk_task_launch(d,"music",a->content.music);
    if (action==AP_PICTURES) pid=desk_task_launch(d,"viewer",a->content.picture);
    int windows=action==AP_RUN && a->content.run_kind==2;
    if (action==AP_RUN && !windows) { const char *args[]={a->content.command}; pid=desk_task_launch_args(d,"dosbox",args,1); }
    if (windows) {
        /* fx-autorun: the program from the disc root through the ordinary
         * launch worker (PE, or an NE setup stub for the kernel's
         * InstallShield 5 admission). The worker reports the result to
         * desk_autoplay_completed; the origin travels with the request. */
        struct desk_launch_record *r=calloc(1,sizeof(*r));
        if (!r) pid=-ENOMEM;
        else { pid=ap_launch_record(&a->content,r); if (!pid) pid=d->v3_launch ? d->v3_launch(d,r) : -ENOSYS; free(r); }
    }
    memset(&d->launch_request,0,sizeof(d->launch_request)); /* the CD Player route does not consume it */
    char line[128]; int n=snprintf(line,sizeof(line),"[desktop] autoplay launch action=%d pid=%d",action,pid);
    autoplay_record(line,n);
    if (windows && !pid) { a->phase=AP_LAUNCHING; a->launching_ns=d->now_ns; return 0; }
    if (windows && pid<0) launch_failed(d,pid);
    else if (pid<0) desk_shell_notice(d,_("AutoPlay"),_("The selected program could not be started."),1);
    else remember(d);
    return pid;
}
void desk_autoplay_completed(struct desktop *d,int result)
{
    struct desk_autoplay *a=&d->sh.autoplay;
    char line[128]; int n=snprintf(line,sizeof(line),"[desktop] autoplay run kind=%s result=%d",desk_exe_name(a->content.exe_kind),result);
    autoplay_record(line,n);
    if (a->phase!=AP_LAUNCHING) return;
    a->phase=AP_IDLE;
    if (result<0) launch_failed(d,result);
    else remember(d);
}
void desk_autoplay_service(struct desktop *d)
{
    struct desk_autoplay *a=&d->sh.autoplay;
    if (!d->autoplay_fs || d->sh.gate || d->power.state || !d->shell || !a->worker) return;
    /* fx-animfluid round 4: the worker's probe no longer waits for the first
     * presented frame (it ran 1.1-1.8 s after it at every session start of
     * the trial machine, beside the wallpaper decode and the start-up
     * programs); a prompt and a saved action still need the screen. */
    int visible=d->presents!=0;
    if (visible && !a->visible_ns) a->visible_ns=autoplay_now(d);
    if (a->phase==AP_LAUNCH_PENDING) return;
    if (a->phase==AP_LAUNCHING) {
        if (d->now_ns-a->launching_ns<AP_LAUNCH_NS) return;
        desk_autoplay_completed(d,-ETIMEDOUT);
        return;
    }
    if (a->phase==AP_SAVE_PENDING) {
        if (submit(a,AP_JOB_SAVE)) a->phase=AP_SAVING;
        return;
    }
    if (a->phase==AP_SAVING) {
        int error;
        if (!take(a,&error)) return;
        a->phase=AP_IDLE;
        if (error) desk_shell_notice(d,_("AutoPlay"),_("The choice could not be saved. You will be asked again."),1);
        return;
    }
    if (a->want_commit) {
        a->want_commit=0;
        if (a->open && current_media(a) && desk_autoplay_enabled(d,a->selected)) execute_later(d);
        for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].internal==DESK_INTERNAL_AUTOPLAY) desk_drop_client(d,k);
        a->open=0;
        return;
    }
    if (a->phase==AP_PROBING) {
        int error;
        if (!take(a,&error)) return;
        a->phase=AP_IDLE;
        if (a->active.drive>=26 || a->seen[a->active.drive]!=a->active.generation) return;
        a->phase=AP_READY; a->ready_ns=autoplay_now(d); a->held=NULL;
    }
    if (a->open || (!a->waiting && !a->cd_waiting && a->phase!=AP_READY)) return;
    if (a->phase==AP_READY) {
        /* Media discovery can finish between menu/Run key edges. Opening a
         * prompt during that command could interfere with its modal state and
         * redirect the rest of that command to AutoPlay or the previously
         * focused DOS window. Keep the result until that interaction ends,
         * including across a native client's asynchronous first frame.
         * Ordinary application focus can remain after it ends. */
        if (!visible) { a->held="first-frame"; return; }
        const char *owner=input_owner(d,1);
        if (owner) { a->held=owner; return; }
        a->phase=AP_IDLE;
        if (shift_skip(d,a->active.drive<26 ? (char)('A'+a->active.drive) : '?')) return;
        /* fx-autorun: a disc whose AUTORUN.INF names a program it can start
         * offers that program first and selected, as AutoRun runs it on
         * Windows 98 (and the XP SP2 AutoPlay dialog lists the open= action
         * first, selected by default: Microsoft "Autorun.inf Entries", action). */
        if (!a->content.cd_audio && desk_autoplay_enabled(d,AP_RUN)) a->selected=AP_RUN;
        if (a->saved>=0 && a->saved<AP_CHOICES && desk_autoplay_enabled(d,a->saved)) {
            a->selected=a->saved; timing_record(d,"saved"); execute_later(d); return;
        }
        int window=desk_internal_notice(d,DESK_INTERNAL_AUTOPLAY);
        if (window<0) { a->phase=AP_READY; a->held="window"; }
        else {
            a->open=1;
            /* The prompt's "[desktop] first-frame" record counts from the
             * media event (the later of its observation and the desktop's
             * first frame), not from an unrelated last key or click. */
            uint64_t origin=a->event_ns>a->visible_ns ? a->event_ns : a->visible_ns;
            if (window<DESK_CLIENTS && origin) d->clients[window].launch_input_ns=origin;
            char line[128]; int n=a->content.cd_audio ?
                snprintf(line,sizeof(line),"[desktop] autoplay prompt audio_cd=%u default=%d",(unsigned)a->content.cd_slot,a->selected) :
                snprintf(line,sizeof(line),"[desktop] autoplay prompt drive=%c default=%d",'A'+(int)(a->active.drive<26 ? a->active.drive : 25),a->selected);
            autoplay_record(line,n);
            timing_record(d,"prompt");
        }
        return;
    }
    /* An audio CD needs no probe: its prompt is ready as it is observed. */
    if (a->cd_waiting) for (unsigned i=0;i<4;i++) if (a->cd_waiting&(1u<<i)) {
        memset(&a->content,0,sizeof(a->content)); memset(&a->active,0,sizeof(a->active));
        a->content.cd_audio=1; a->content.cd_slot=i;
        a->active.drive=26+i; a->active.generation=a->cd_seen[i]; a->active.flags=CIUKI_MEDIA_OPTICAL;
        a->selected=AP_MUSIC; a->always=0; a->saved=-1;
        a->event_ns=a->cd_seen_ns[i]; a->submit_ns=a->ready_ns=autoplay_now(d); a->probe_ms=a->preference_ms=0; a->held=NULL;
        a->cd_waiting&=~(1u<<i); a->phase=AP_READY;
        return;
    }
    if (probe_deferred(d)) return;
    for (unsigned i=3;i<26;i++) if (a->waiting&(1u<<i)) {
        a->active=a->pending[i]; a->selected=AP_FOLDER; a->always=0;
        if (submit(a,AP_JOB_PROBE)) {
            a->waiting&=~(1u<<i); a->phase=AP_PROBING;
            a->event_ns=a->seen_ns[i]; a->submit_ns=autoplay_now(d); a->ready_ns=0; a->held=NULL;
        }
        break;
    }
}
