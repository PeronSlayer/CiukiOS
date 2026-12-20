/* SPDX-License-Identifier: MIT */
#include "../../sdk/private/namespace_walk.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#include "../files/operations.h"
#include "worker_role.h"
#include "precise_clock.h"
#include "desktop.h"
#include "fd_guard.h"
#include "launch_fds.h"   /* fx-instexit: DOS_PIPE/DOS_RUN descriptors for the spawn */
#include "pointer_position.h"
#include "../files/link_recovery.h"
#include "../dosbox/realmode.h"
#define CP_JOB_OVERFLOW_PROVIDER /* cp_job_overflow/_wait below (control/job.h) */
#include "../libdeskui/job.h"
#include "../dosbox/program.h"   /* fx-pif: DOS program profiles' shortcut keys */
#include <ciuki/present_abi.h>
#include "../../sdk/sysroot-overlay/include/ciuki/dosvm.h"
#include "../gfxdemo/benchmark.h"
#include "test_program.h"
#include "sound_runtime.h"
#include "firstboot.h"
#include "startup.h"
#include "sound_storage.h"
#include "media_notice.h"
#include "settings_io.h"
#include "display_default.h"   /* fx-m64true round 2 */
#include "users_worker.h"
#include "shortcut_io.h"
#include "schedsvc.h"
#include "printconn.h"   /* fx-pointprint c20 */
#include "resources.h"
#include "pccard.h"   /* fx-cardbus round 2 */
#include "wallpaper_io.h"
#include "diag_record.h"
#include "profile.h" /* sec-user-05: session profile root and temp */
#include "../control/internet_storage.h"
#include "logon_session.h"   /* sec-user-03 */
#include "scheme_registry.h"   /* fx-syscolor: HKCU Control Panel\Colors and WindowMetrics */
extern uint32_t desk_w32_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *) __attribute__((weak));
#include "../logon/logon_proto.h"
#ifdef __i386__
#include <ciuki/devices.h>
#include <ciuki/recovery.h>
#include "../logon/sys_ciuki.h"   /* fx-sshfix round 3: QUERY_SELF before the hibernation migration */
#else
/* fx-area-shell: host harnesses that compile this file (shell launch, replay,
 * gate) have no device inventory unless they provide ciuki_devices; About
 * (fx-aboutui) then shows no device facts. Since fx-aboutui the call was an
 * implicit declaration there and those harnesses no longer compiled. */
int ciuki_devices(struct ciuki_devices_info *info);
#endif
#include "catalog.h"
#include "gate.h"
#include "../libdeskui/deskui.h"
#include "../libdeskui/completion.h"
#include "../libdeskui/internal.h"   /* fx-bigfolders: du_file_list (the Run dialog's Browse) */
#include <poll.h>
#include <ciuki/raw.h>
#ifdef __i386__
#include "../sysrecovery/recovery.h"   /* sec-user-06: rc_backup for the self-test */
#include "selftest_frames.h"            /* fx-selftest2: the display figures of the self-test */
#endif
#include "areatest_desk.h"               /* fx-area-selftest: weak, so host builds see NULL (as client.c includes it) */
#include "l10n.h"                       /* fx-l10n: the session UI language for children */
#include "welcome_policy.h"               /* fx-bc-ux1: launch arguments of Welcome's buttons */
#include <ciuki/runtime.h>
#include <ciuki/channel.h>
#include "clipboard.h"
#include "../libdeskui/clipboard.h"
#include <ciuki/spawn.h>
#include <ciuki/surface.h>
#include <ciuki/display.h>
#include <ciuki/proc.h>
#include <ciuki/audio.h>
#include <ciuki/net.h>
#include <ciuki/media.h>
#include <ciuki/power.h>
#ifdef __i386__
#include <ciuki/timezone.h>
#endif
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
static int screen_control(struct ciuki_screen_control *q)
{
#ifdef __i386__
    return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_SCREEN,CU_PTR(q),0,0,0,0);
#else
    (void)q;return -ENOSYS;
#endif
}
static int monitor_power(int state)
{
#ifdef __i386__
    return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_DPMS,(uint32_t)state,0,0,0,0);
#else
    (void)state;return -ENOSYS;
#endif
}
/* fx-animsmooth: CLOCK_MONOTONIC in whole milliseconds (the kernel's tick);
 * monotonic() below interpolates it on the desktop's loop thread
 * (precise_clock.h). */
static uint64_t coarse_monotonic(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return 0;
    return (uint64_t)t.tv_sec*1000000000ull+(uint32_t)t.tv_nsec;
}
/* fx-xprocwin round 2, fx-b2acc: the "started by" chain of PID from one
 * kernel snapshot (fg_chain.h). The creator list is asked for first; a
 * kernel before fx-b2acc answers EINVAL and the plain list is used from then
 * on (the chain of an orphan is then empty, as before). */
#include "fg_chain.h"
#ifdef __i386__
#define FG_CREATORS_LISTED 1   /* libciuki has it: a missing symbol must fail the link */
#else
#pragma weak ciuki_proc_list_creators   /* host harnesses stub ciuki_proc_list only */
#define FG_CREATORS_LISTED (ciuki_proc_list_creators!=NULL)
#endif
static int process_chain(struct desktop *d, uint32_t pid, uint32_t input_pid, struct desk_fg_chain *out)
{
    (void)d;
    static struct { struct ciuki_proc_system system; struct ciuki_proc_creator_record records[CIUKI_PROCESS_MAX]; } list;
    static int plain;
    int count=-1;
    if (!plain && FG_CREATORS_LISTED) {
        count=ciuki_proc_list_creators(&list,sizeof(list));
        if (count<0 && errno==EINVAL) plain=1;
    } else plain=1;
    if (plain) count=ciuki_proc_list(&list,sizeof(list));
    if (count<0 || (unsigned)count!=list.system.records || list.system.records>CIUKI_PROCESS_MAX ||
        list.system.version!=CIUKI_PROC_VERSION || list.system.size!=sizeof(list.system)) return -EIO;
    unsigned stride=sizeof(struct ciuki_proc_record); int creators=0;
    if (count>0) {
        const struct ciuki_proc_record *first=(const void *)list.records;
        if (first->version==CIUKI_PROC_CREATOR_VERSION && first->size==sizeof(struct ciuki_proc_creator_record)) { stride=first->size; creators=1; }
        else if (first->version!=CIUKI_PROC_VERSION || first->size!=sizeof(*first)) return -EIO;
    }
    return desk_fg_chain_build(&list.system,list.records,stride,creators,pid,input_pid,out);
}
static uint64_t monotonic(void);
/* fx-animsmooth: the compositor thread's frame boost while a window
 * animation runs (abi.h CIUKI_PRIORITY_FRAME; client.c desk_animation_tick). */
static int frame_boost(unsigned ms)
{
#ifdef __i386__
    uint32_t r=CU_CALL(PRIORITY,CIUKI_PRIORITY_FRAME,CIUKI_PRIORITY_THREAD,0,0,ms,0);
    int e=ciuki_error(r);
    return e ? -e : 0;
#else
    (void)ms; return -ENOSYS;
#endif
}
/* fx-animhw: the desktop's CPU time for the animate record (cpu_us=). */
static uint64_t process_cpu(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t)) return 0;
    return (uint64_t)t.tv_sec*1000000000ull+(uint32_t)t.tv_nsec+1u;
}
static struct du_completion desktop_completion;
static uint64_t startup_begin;
static uint32_t startup_us[CFG_STARTUP_STAGES];
static unsigned startup_cached;
static unsigned startup_sent;
static void startup_stage(const char *name)
{
    if (!strcmp(name,"wallpaper_cache_read")) {
        for (unsigned i=4;i<=6;i++) if (!__atomic_load_n(&startup_us[i],__ATOMIC_ACQUIRE)) {
            __atomic_fetch_or(&startup_cached,1u<<i,__ATOMIC_RELAXED);
            startup_stage(cfg_startup_stage_names[i]);
        }
    }
    for (unsigned i=0;i<CFG_STARTUP_STAGES;i++) if (!strcmp(name,cfg_startup_stage_names[i])) {
        if (__atomic_load_n(&startup_us[i],__ATOMIC_ACQUIRE)) return;
        uint64_t elapsed=(monotonic()-startup_begin)/1000;
        uint32_t value=elapsed>=UINT32_MAX-1 ? UINT32_MAX : (uint32_t)elapsed+1, empty=0;
        __atomic_compare_exchange_n(&startup_us[i],&empty,value,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
        return;
    }
}
static void wallpaper_update(struct desktop *);
static int number(const char *s, int max)
{
    char *end;
    long n = strtol(s,&end,10);
    return *s && !*end && n >= 0 && n <= max ? (int)n : -1;
}
static int fault_kind(const char *s)
{
    return !strcmp(s,"none") || !strcmp(s,"bad-pointer") || !strcmp(s,"closed-peer") ||
           !strcmp(s,"forged-fd") || !strcmp(s,"grant-fd") || !strcmp(s,"handler-fault");
}
static unsigned gate_keys,gate_motion,gate_buttons;
static int gate_play,gate_play_ready;
#define GATE_REPORT_NS 100000000ull
#define GATE_BARRIER_NS 1000000000ull
void desk_v3_fixture_report(const char *);
static void gate_play_frame(struct desktop *d,uint32_t pid,uint32_t sources)
{
    (void)d;
    char line[64];
    snprintf(line,sizeof(line),"case=play-frame pid=%u sources=%u",pid,sources);
    desk_v3_fixture_report(line); /* private counter update, never serial output */
}
static int gate_error(const char *path, int error, unsigned generation)
{
    fprintf(stderr,"desktop: gate failure path=%s error=%d generation=%u\n",path,error,generation);
    return 1;
}
/* F12 shell replay: QMP supplies relative mouse input, not window targets.
 * After the 100 fault windows the cascade need not put the menu demo under
 * the script's old (60,80) title / (332,142) close positions. Resolve those
 * two scenario targets from the live frame at the press, then let the real
 * input path perform the drag, close and reap. This never changes a window's
 * geometry/focus or qualifies a stage by itself. Ordinary input is unchanged. */
static void gate_shell_pointer(struct desktop *d, const struct ciuki_input_event *event)
{
    if (!d->shell_test || (d->shell_stage!=3 && d->shell_stage!=4) || d->drag>=0 ||
        event->type!=CIUKI_INPUT_BUTTON || event->code!=CIUKI_BUTTON_LEFT || event->value!=1) return;
    for (int i=0; i<DESK_CLIENTS; i++) {
        const struct desk_client *c=&d->clients[i];
        if (!c->window || c->pid!=d->shell_pid) continue;
        struct desk_box target=d->shell_stage==3 ?
            (struct desk_box){c->frame.x,c->frame.y,c->frame.w,DESK_TITLE} : desk_close_box(c);
        struct ciuki_input_event motion=*event;
        motion.type=CIUKI_INPUT_MOTION; motion.code=0;
        motion.value=target.x+target.w/2-d->mouse_x;
        motion.value2=target.y+target.h/2-d->mouse_y;
        desk_input(d,&motion);
        break;
    }
}
static void gate_input(struct desktop *d, const struct ciuki_input_event *event)
{
    gate_shell_pointer(d,event);
    desk_input(d,event);
    /* f2-30 shell: the A edges count whenever they follow F12; gate_report publishes them only at stage 6
     * (launch, drag, close, reap). Their arrival is not ordered after the close click: the last shell step
     * is a mouse click, and the 8042 hands out a pending keyboard byte before pending aux bytes (QEMU
     * hw/input/pckbd.c kbd_update_irq), so on the firmware input path of qemu-e500 the A edges reached
     * the desktop before the close click (image 639bcca5: stage 6 with keys=0). f2-33 tasks and the app
     * scenarios end with keyboard steps and keep the arrival rule (stage 5 / last checkpoint first; the
     * final report requires DESK_TASKS_DONE / app_done). */
    if (event->type==CIUKI_INPUT_KEY && event->code==0x1e &&
        (event->value==0 || event->value==1) && (!d->tasks_test || d->tasks_stage>=5) &&
        (!d->app_test || d->app_checkpoint>=DESK_APP_CHECKPOINTS(d->app_test))) gate_keys++;
    if (event->type==CIUKI_INPUT_MOTION) gate_motion++;
    /* The input grant delivers separate button edges, not a motion mask.
     * Count consumption even when the click focuses the background/title. */
    if (event->type==CIUKI_INPUT_BUTTON && event->code>=1 && event->code<=3 &&
        (event->value==0 || event->value==1)) gate_buttons++;
}
/* Gate scenarios: the desktop reads input into a FIFO. While a graphical program it launched has not sent
 * its first frame, the scripted input stays there; then it is replayed with its recorded spacing, shifted
 * by the wait. A scripted case then no longer depends on how long the program takes to start: on image
 * 2fdd515a Files was not ready (not yet at its --test frame) when files-qemu-t23 clicked File at (27,70),
 * the click raised the survivor demo's window (20,52) behind it, the typed keys went to the survivor and
 * the shell's Alt+F4 closed it (survivor_exit:0, keys=0). The hold ends after GATE_HOLD_MAX_NS at most. */
#define GATE_INPUT_FIFO 512
#define GATE_HOLD_MAX_NS 30000000000ull
static struct ciuki_input_event input_fifo[GATE_INPUT_FIFO];
static unsigned fifo_head, fifo_count;
/* Input and completion descriptors use the f2-88c native wait. */
/* f2-95: which deadline shortened the wait (the [desktop] loop record). */
enum { PAUSE_IDLE, PAUSE_INPUT, PAUSE_FRAME, PAUSE_ANIMATION, PAUSE_TIMER, PAUSE_PING, PAUSE_CLOSE,
       PAUSE_NOTIFY, PAUSE_HOVER, PAUSE_POWER, PAUSE_CACHE, PAUSE_ACCESS, PAUSE_MAILBOX, PAUSE_DEFERRED, PAUSE_REASONS };
static const char *const pause_names[PAUSE_REASONS]={"idle","input","frame","animation","timer","ping",
    "close","notify","hover","power","cache","access","mailbox","deferred"};
/* G25 accessibility glue (access_desktop.c): the filters' timers (SlowKeys, hot-key holds, MouseKeys, time-out). */
extern void desk_access_tick(struct desktop *) __attribute__((weak));
extern uint64_t desk_access_wake(const struct desktop *, uint64_t) __attribute__((weak));
/* fx-bc-acc1 AC-6: SerialKeys owns its COM port while enabled (serialkeys_desktop.c). */
extern int desk_serialkeys_fd(struct desktop *) __attribute__((weak));
extern void desk_serialkeys_service(struct desktop *) __attribute__((weak));
extern uint64_t desk_serialkeys_wake(const struct desktop *, uint64_t) __attribute__((weak));
extern uint64_t desk_clip_wake(const struct desktop *, uint64_t) __attribute__((weak));
extern void desk_access_settings_changed(struct desktop *) __attribute__((weak));
static unsigned pause_reason;
/* fx-idlework2: coalesced scan after a shortcut folder change; fx-deskspin:
 * one scan per burst, held during the Start menu seed and program starts. */
#include "links_pace.h"
/* fx-turncost: the fixed services a turn woken by client traffic alone may
 * leave for their period (heartbeat, Win32 poll, child reaping). */
#include "turn_due.h"
static struct desk_turn_due turn_due;
static struct links_pace links_pace;
static int links_starting;   /* the shell thread's desk_launch_starting, read by a running scan */
/* fx-restoreframe: the shortcut worker's last scan (monotonic ns; end 0 while it runs), for the restore-frame record. */
static uint64_t links_scan_begin_ns, links_scan_end_ns;
#pragma weak desk_launch_starting   /* input.c; harnesses without it never hold */
#define LINKS_WATCH_MAX 8u          /* fx-idlework2: shortcut roots with a directory watch */
#include "links_watch.h"            /* fx-duke3dperf: what a folder signal re-arms */
#include "lease_watch.h"            /* fx-q3cpu2: the watches polled under an exclusive lease */
#include "settings_memo.h"          /* fx-duke3dperf round 3: desktop.cfg only when its text changed */
static uint64_t input_settings_retry_ns;
static uint64_t mouse_registry_deadline(const struct desktop *d);
static uint64_t endtask_registry_deadline(const struct desktop *d);   /* fx-endsession round 2 */
static uint64_t icon_retry_deadline(void);   /* fx-b2acc */
static uint64_t links_games_deadline(struct desktop *);
static void loop_deadline_for(uint64_t now,uint64_t deadline,uint64_t *wait,unsigned reason)
{
    if (deadline==UINT64_MAX) return;
    uint64_t left=deadline>now ? deadline-now : 1000000ull;
    if (left<*wait) { *wait=left; pause_reason=reason; }
}
#define loop_deadline(now,deadline,wait) loop_deadline_for(now,deadline,wait,reason)
static uint64_t desktop_pause_ns(struct desktop *d,uint64_t now,int input_pending,uint64_t timer)
{
    uint64_t wait=input_pending ? 0 : UINT64_MAX;
    unsigned reason=PAUSE_FRAME;
    pause_reason=input_pending ? PAUSE_INPUT : PAUSE_IDLE;
    if (d->v3_mode_hold_until) loop_deadline(now,d->v3_mode_hold_until,&wait);
    if (d->v3_mode_black_pending) loop_deadline(now,now+DESK_FRAME_NS,&wait);
    loop_deadline(now,desk_mode_show_deadline(d),&wait);   /* fx-hlreturn round 6: a PLACE_MODE hold's bound */
    /* fx-t26 review: a contended mailbox is retried within the frame, not
     * every millisecond. The desktop's threads share one CPU reservation
     * (5 % beside a full-screen VM, kernel task.c); a 1 ms retry loop spent
     * it and starved the very worker that held the mailbox. */
    loop_deadline(now,links_games_deadline(d),&wait);
    if (d->mailbox_retry) loop_deadline_for(now,now+DESK_MAILBOX_RETRY_NS,&wait,PAUSE_MAILBOX);
    /* fx-animhw: a zoom waiting at its end for its last off-screen slices
     * runs a frame without damage (compositor.c desk_frame_due). */
    if ((!d->v3_lease_state || d->v3_lease_composed) && (d->damage.count || d->move_damage.count || d->present_damage.count || d->cursor_dirty ||
                               (!d->animation.active && d->animation.hold.active) ||
                               (d->animation.active && desk_hold_pending(d))))
        loop_deadline(now,desk_frame_time(d,now),&wait);
    reason=PAUSE_ANIMATION;
    /* fx-lockspin: an animated pointer is not drawn while the display
     * refuses frames (hidden console, full-screen session); its frames
     * would only wake the loop for another refused retry. */
    if ((!d->v3_lease_state || d->v3_lease_composed) && !desk_display_refused(d) && d->pointer_next) loop_deadline(now,d->pointer_next,&wait);
    /* fx-gamecursor2: the next frame of an animated pointer over a lease. */
    if ((d->v3_lease_state==1 && !d->v3_lease_composed) && d->lease_pointer.next_ns) loop_deadline(now,d->lease_pointer.next_ns,&wait);
    /* u13anim: sample motion on the compositor's frame phase. Composition
     * in a held CDS mode needs the same wake even after damage drains. */
    if ((!d->v3_lease_state || d->v3_lease_composed) && d->animation.active) {
        loop_deadline(now,desk_animation_wake(d,now),&wait);
    }
    /* fx-deskmotion2: a fading tooltip, one step a refresh (shell.c). */
    if ((!d->v3_lease_state || d->v3_lease_composed) && d->shell && d->sh.tooltip && d->sh.tooltip_shown_ns) {
        uint64_t step=SH_TIP_FADE_NS/SH_TIP_FADE_STEPS, age=now>d->sh.tooltip_shown_ns ? now-d->sh.tooltip_shown_ns : 0;
        loop_deadline(now,d->sh.tooltip_shown_ns+(age/step+1)*step,&wait);
    }
    /* fx-followups1: tooltip windows fading in, tooltips fading out (client.c desk_tip_deadline). */
    if (!d->v3_lease_state || d->v3_lease_composed) { uint64_t tip=desk_tip_deadline(d); if (tip) loop_deadline(now,tip,&wait); }
    if (!d->v3_lease_state || d->v3_lease_composed) for(unsigned k=0;k<d->pointer_trail_count;k++)loop_deadline(now,d->pointer_trail[k].until,&wait);
    reason=PAUSE_TIMER;
    if (d->shell && !d->sh.gate && !d->power.state && input_settings_retry_ns)
        loop_deadline(now,input_settings_retry_ns,&wait);
    /* fx-explorerperf round 3: a Files drag whose copies are still being extracted is read again (shell.c dnd_retry) */
    if (d->shell && !d->power.state) { uint64_t retry=desk_shell_drag_retry_deadline(d); if (retry) loop_deadline(now,retry,&wait); }
    loop_deadline(now,mouse_registry_deadline(d),&wait);
    loop_deadline(now,endtask_registry_deadline(d),&wait);
    loop_deadline(now,icon_retry_deadline(),&wait);   /* fx-b2acc */
    if (desk_clip_wake) loop_deadline(now,desk_clip_wake(d,now),&wait);
    if((!d->v3_lease_state || d->v3_lease_composed) && d->shell && d->shell_caret_next)loop_deadline(now,d->shell_caret_next,&wait);
    loop_deadline(now,timer,&wait);
    /* fx-animhw2 round 7: an armed capture waiting for its worker or copying a snapshot across refreshes */
    if (d->workload_trace) loop_deadline(now,desk_trace_wake(d,now),&wait);
    extern uint64_t desk_w32_storage_deadline(void) __attribute__((weak));
    if (desk_w32_storage_deadline) loop_deadline(now,desk_w32_storage_deadline(),&wait);
    /* fx-idlework2: the saver (idle deadlines, its frames, a due policy
     * query), the backlight's fallback cadence and the open power reader
     * (shell.c desk_idle_wake); with /dev/session nothing here is periodic. */
    if (d->shell && !d->power.state) {
        uint64_t idle=desk_idle_wake(d,now,desk_display_refused(d));
        /* fx-q3msg: the saver is suppressed during a lease; the fallback
         * (polled) cadence waits for the lease turn. */
        if ((d->v3_lease_state==1 && !d->v3_lease_composed) && idle<now+DESK_LEASE_TURN_NS) idle=now+DESK_LEASE_TURN_NS;
        loop_deadline(now,idle,&wait);
    }
    /* fx-idlework2: a watched shortcut folder changed. fx-q3msg: its scan
     * waits for the lease's end (desk_links_refresh is lease-gated). */
    if (links_pace.due_ns && d->v3_lease_state!=1) loop_deadline(now,links_pace.due_ns,&wait);
    reason=PAUSE_PING;
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        /* fx-acc10: exactly the clients desk_tick pings (client.c). A hidden
         * window (minimized==2: VISE's CabinetWClass folder windows, dialogs
         * created hidden) is never pinged, so its next_ping_ns stays in the
         * past; counting it turned every wait into 1 ms. On beta-img10 the
         * desktop ran 190-320 turns/s (top=ping) and took 52 % of the CPU
         * for the six minutes the installer kept its hidden folder windows. */
        if (c->v3_busy) loop_deadline(now,desk_busy_deadline(d,c),&wait);   /* fx-t23logs D1 */
        if (!desk_ping_tracked(d,c)) continue;
        if (!c->ping_pending && c->ping_owed && c->tx_count<DESK_TX_MAX) loop_deadline(now,desk_ping_due(d,c),&wait);   /* fx-idlework, fx-q3msg */
        else if (c->ping_pending && !c->ping_queued && !c->unresponsive) loop_deadline(now,c->ping_sent_ns+5000000000ull,&wait);
    }
    if (desk_modal_alert_deadline(d)!=UINT64_MAX) { reason=PAUSE_TIMER; loop_deadline(now,desk_modal_alert_deadline(d),&wait); }
    if (!d->v3_lease_state || d->v3_lease_composed)
        for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window && d->clients[i].flash_next_ns)
            loop_deadline(now,d->clients[i].flash_next_ns,&wait);
    if (d->v3_lease_state==2 || (d->v3_lease_state==3 && d->v3_lease_poll)) {
        reason=PAUSE_TIMER; loop_deadline(now,d->v3_revoke_after,&wait);
    }
    if (d->shell && !d->power.state) {
        reason=PAUSE_TIMER;
        for (int i=0;(!d->v3_lease_state || d->v3_lease_composed) && i<DESK_CLIENTS;i++) if (d->clients[i].window && d->clients[i].notice_flash_ns)
            loop_deadline(now,d->clients[i].notice_flash_ns,&wait);
        if ((!d->v3_lease_state || d->v3_lease_composed) && d->sh.band) {
            int scrolling=d->mouse_x<=0 && d->sh.icon_scroll>0;
            if (d->mouse_x>=(int)d->width-1) for (int k=0;k<d->sh.icon_count;k++)
                if (d->sh.icons[k].box.x+d->sh.icons[k].box.w>(int)d->width) { scrolling=1; break; }
            if (scrolling) loop_deadline(now,d->sh.band_scroll_ns ? d->sh.band_scroll_ns+50000000ull : now,&wait);
        }
        reason=PAUSE_CLOSE;
        uint64_t session=desk_session_deadline(d);   /* G3: queries, Win32 broker polls, hung closes */
        if (session) loop_deadline(now,session,&wait);
        for (int i=0;i<DESK_CLIENTS;i++) if (d->children[i].pid && d->children[i].close_ns && !d->children[i].term_sent)
            loop_deadline(now,d->children[i].close_ns,&wait);
        reason=PAUSE_NOTIFY;
        /* fx-notify: entry/exit animation frames, unpaused timeouts, the queue. */
        uint64_t notify=d->v3_lease_state ? 0 : desk_shell_notify_deadline(d,now);
        if (notify) loop_deadline(now,notify,&wait);
        reason=PAUSE_ACCESS;
        if (desk_access_wake) { uint64_t access=desk_access_wake(d,now); if (access) loop_deadline(now,access,&wait); }
        if (desk_serialkeys_wake) { uint64_t serial=desk_serialkeys_wake(d,now); if (serial) loop_deadline(now,serial,&wait); }
        reason=PAUSE_TIMER;
        loop_deadline(now,desk_pccard_deadline(d),&wait);   /* fx-cardbus: once a second, only on a machine with PC Card sockets, never behind a full-screen program */
        reason=PAUSE_HOVER;
        if ((!d->v3_lease_state || d->v3_lease_composed) && d->sh.rename_click_ns) loop_deadline(now,d->sh.rename_click_ns,&wait);   /* fx-deskbasics: slow-click rename */
        if ((!d->v3_lease_state || d->v3_lease_composed) && !d->sh.tooltip && d->sh.hover_since && d->sh.hover_target && !d->sh.notify_history_open &&
            !d->sh.levels && !d->sh.volume_open && !d->sh.network_open && !d->sh.media_open && !d->sh.power_open)
            loop_deadline(now,d->sh.hover_since+600000000ull,&wait);
        /* fx-powerdisp: the brightness OSD's end (its 200 ms read is in desk_idle_wake; fx-lockspin: not while the display refuses frames). */
        if (d->sh.osd_until_ns) loop_deadline(now,d->sh.osd_until_ns,&wait);
    } else if (d->shell && !d->sh.gate) {
        /* Shutdown suspends ordinary shell ticks and child close timeouts.
         * Stale shell deadlines must not turn its static Busy panel into a
         * 1 ms poll; only the active shutdown phase supplies a deadline. */
        reason=PAUSE_POWER;
        if (d->power.state==DESK_POWER_CLOSING)
            loop_deadline(now,now<d->power.close_deadline ? d->power.close_deadline : now+DESK_POWER_RETRY_NS,&wait);
        else if (d->power.state==DESK_POWER_RETRY || d->power.state==DESK_POWER_FORCE)
            loop_deadline(now,d->power.next_try,&wait);
    }
    return wait;
}
#undef loop_deadline
/* f2-95: service turns per 2 s and what shortened them. An idle desktop
 * turns 100 times a second; a deadline left in the past turns it every
 * 1 ms. Reported when above 150 turns/s, otherwise once a minute while the
 * loop is busy (fx-idlework: silent when idle). */
static struct { unsigned turns, short_turns, reasons[PAUSE_REASONS]; uint64_t quiet_ns; } loop_turns;
static void loop_turn(uint64_t wait)
{
    loop_turns.turns++;
    if (wait<10000000ull) { loop_turns.short_turns++; loop_turns.reasons[pause_reason<PAUSE_REASONS ? pause_reason : 0]++; }
}
static int loop_record_line(char *line,size_t size,uint64_t now,uint64_t window_ns)
{
    unsigned top=0;
    for (unsigned i=1;i<PAUSE_REASONS;i++) if (loop_turns.reasons[i]>loop_turns.reasons[top]) top=i;
    uint64_t per_second=window_ns ? (uint64_t)loop_turns.turns*1000000000ull/window_ns : 0;
    int n=0;
    /* fx-idlework: the once-a-minute record only when the loop was busy
     * (10 turns/s or a short wait); an idle loop's record was a protected
     * boot-log line, so its own disk write every minute. */
    if (per_second>150 || (now-loop_turns.quiet_ns>=60000000000ull && (per_second>=10 || loop_turns.short_turns))) {
        if (per_second<=150) loop_turns.quiet_ns=now;
        n=snprintf(line,size,"[desktop] loop turns=%u short=%u top=%s:%u window_ms=%llu\n",loop_turns.turns,
                   loop_turns.short_turns,pause_names[top],loop_turns.reasons[top],(unsigned long long)(window_ns/1000000ull));
    }
    uint64_t quiet=loop_turns.quiet_ns; memset(&loop_turns,0,sizeof(loop_turns)); loop_turns.quiet_ns=quiet;
    return n>0 && (size_t)n<size ? n : 0;
}
/* fx-uiperf: the record above was written for a loop over 150 turns a second
 * (its "turns=" over 150 a second of its window). */
static int loop_record_busy(const char *line)
{
    const char *t=strstr(line," turns="), *w=strstr(line," window_ms=");
    if (!t || !w) return 0;
    unsigned long long turns=strtoull(t+7,NULL,10), ms=strtoull(w+11,NULL,10);
    return ms && turns*1000ull>150ull*ms;
}
static int scenario_hold(const struct desktop *d, uint64_t now)
{
    for (int i=0; i<DESK_CLIENTS; i++) {
        const struct desk_client *c=&d->clients[i];
        /* Remote startup feedback is visual only; it never gates input. */
        if (c->channel>=0 && c->awaiting_frame && !c->launch_feedback_remote && now-c->launched_ns<GATE_HOLD_MAX_NS) return 1;
    }
    return 0;
}
static int gate_setup_error(int gate, unsigned step, int error)
{
    if (gate) {
        char line[96];
        int n=snprintf(line,sizeof(line),"case=native-setup step=%u error=%u",step,(unsigned)error);
        if (n>0 && n<(int)sizeof(line)) (void)ciuki_raw_probe_report(CU_PTR(line),n,0,0,0,0);
        fprintf(stderr,"desktop: gate setup failed step=%u error=%d\n",step,error);
    }
    return 1;
}
static void gate_report(struct desktop *d, uint32_t control, unsigned generation, int survivor, int victim, unsigned cycle)
{
    char line[CIUKI_PROBE_REPORT_MAX+1];
    unsigned keys=gate_keys;
    if (d->shell_test) keys=d->shell_stage==6 && gate_keys>=2 ? gate_keys+d->shell_keys : 0;
    if (d->tasks_test) keys=d->tasks_stage==DESK_TASKS_DONE && gate_keys>=2 ? gate_keys+d->shell_keys : 0;
    if (d->app_test) keys=d->app_done && gate_keys>=2 ? gate_keys+d->shell_keys : 0;
    int n=snprintf(line,sizeof(line),"case=native-desktop control=%u generation=%u survivor=%d victim=%d cycle=%u replies=%llu keys=%u motion=%u buttons=%u",
        control,generation,survivor,victim,cycle,(unsigned long long)d->replied,keys,gate_motion,gate_buttons);
    if (d->shell_test && n>0 && n<(int)sizeof(line))
        n+=snprintf(line+n,sizeof(line)-(size_t)n," shell=1 shell_stage=%u",(unsigned)d->shell_stage);
    /* f2-31/f2-32: the Files and CiukNote cases ask the controller for the
     * storage write gate and a framebuffer digest at each presented checkpoint. */
    if (d->app_test && n>0 && n<(int)sizeof(line))
        n+=snprintf(line+n,sizeof(line)-(size_t)n," %s=1 checkpoint=%d",d->app_test==DESK_APP_NOTE ? "note" : "files",d->app_reported);
    int error=n<=0 || n>CIUKI_PROBE_REPORT_MAX ? EINVAL : ciuki_error(ciuki_raw_probe_report(CU_PTR(line),n,0,0,0,0));
    if (error) { fprintf(stderr,"desktop: gate report failed length=%d error=%d\n",n,error); _exit(126); }
}
static int gate_send(struct desktop *d, int pid, unsigned command, unsigned generation)
{
    for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].channel>=0 && d->clients[i].pid==(uint32_t)pid) {
        struct ciuki_message m={.length=12};
        desk_put32(m.data,GATE_MAGIC); desk_put32(m.data+4,command); desk_put32(m.data+8,generation);
        return ciuki_channel_send(d->clients[i].channel,&m,DONTWAIT);
    }
    errno=ESRCH;
    return -1;
}
/* G1: once a second, the system zone: the tray clock's offset, the TZ of
 * launched programs and of the desktop itself, and the one-time notice
 * after the kernel moved the RTC for a daylight-saving change (Windows
 * tells the user the same). Host harnesses keep UTC. */
static void desktop_time_refresh(struct desktop *d)
{
#ifdef __i386__
    struct ciuki_time_zone z;
    memset(&z,0,sizeof(z));
    if (ciuki_time_zone(&z,CIUKI_TIME_GET)) return;
    d->local_offset=z.offset_minutes*60;
    d->time_flags=z.flags;
    if (z.generation!=d->time_generation) {
        d->time_generation=z.generation;
        ciuki_tz_env(d->tz_env,sizeof(d->tz_env));
        setenv("TZ",d->tz_env+3,1); tzset();
    }
    if ((z.flags&CIUKI_TIME_ADJUSTED) && (z.flags&CIUKI_TIME_AUTHORITY)) {
        desk_shell_notify(d,_("Date/Time"),_("CiukiOS has adjusted your clock for daylight saving changes."),DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
        ciuki_time_zone(&z,CIUKI_TIME_ACKNOWLEDGE);
    }
#else
    (void)d;
#endif
}
static int spawn_demo(struct desktop *d, const char *kind, int gate)
{
    int pair[2];
    if (ciuki_channel_pair(pair)) return -1;
    char fault[48];
    snprintf(fault,sizeof(fault),"--fault=%s",kind);
    char *argv[] = {"demo","--channel-fd=3",fault,gate ? "--test=crash-isolation" : NULL,NULL};
    char language[20]; snprintf(language,sizeof(language),"LANG=%s",reg_locale(&d->sh.cfg.regional));
    char messages[24]; snprintf(messages,sizeof(messages),"LC_MESSAGES=%s",ciuki_intl_posix_name());
    char *env[] = {language,d->tz_env[0] ? d->tz_env : "TZ=UTC0",messages,NULL};
    struct ciuki_spawn_fd mapping = {pair[1],3};
    int i = -1;
    ciuki_pid_t pid = -1;
    /* channel_pair creates CLOEXEC endpoints. Ciuki's explicit spawn mapping
     * rejects CLOEXEC sources, so admit only the child's channel endpoint;
     * display/input grants and the desktop endpoint keep their flags. */
    if (!fcntl(pair[1],F_SETFD,0)) {
        i = desk_add_client(d,pair[0]);
        if (i >= 0) pid = ciuki_spawn("/System/tests/demo",argv,env,&mapping,1,CIUKI_SPAWN_NEW_GROUP);
        else errno = ENOSPC;
    }
    int error = errno;
    close(pair[1]);
    if (pid < 0) {
        if (i >= 0) desk_drop_client(d,i); else close(pair[0]);
        errno = error;
        return -1;
    }
    return (int)pid;
}
static int scan_inventory(struct desk_program *programs,unsigned *count)
{
    *count=0;
    DIR *dir=opendir("/Programs");
    if (!dir) return -errno;
    struct dirent *entry;
    while ((entry=readdir(dir))) {
        char path[sizeof(programs[0].path)];
        int len=snprintf(path,sizeof(path),"/Programs/%s",entry->d_name);
        if (len<=0 || len>=(int)sizeof(path)) continue;
        struct stat st;
        if (stat(path,&st) || !S_ISREG(st.st_mode)) continue;
        FILE *file=fopen(path,"rb");
        if (!file) continue;
        uint8_t header[52]; size_t n=fread(header,1,sizeof(header),file);
        int ok=!ferror(file); if (fclose(file)) ok=0;
        if (ok) desk_program_insert(programs,count,entry->d_name,header,n);
    }
    closedir(dir);
    /* Keep suite helpers launchable without putting them in the user's
     * Programs directory. Only these explicit installed names are admitted. */
    static const char *const helpers[]={"demo","gfxdemo","libc_smoke","sectest"};
    for (unsigned k=0;k<sizeof(helpers)/sizeof(*helpers);k++) {
        FILE *file=fopen(desk_test_program_path(helpers[k]),"rb");
        if (!file) continue;
        uint8_t header[52]; size_t n=fread(header,1,sizeof(header),file);
        int ok=!ferror(file); if (fclose(file)) ok=0;
        if (ok) desk_program_insert(programs,count,helpers[k],header,n);
    }
    return 0;
}
static void scan_programs(struct desktop *d)
{ if (scan_inventory(d->programs,&d->program_count)) snprintf(d->notice,sizeof(d->notice),"%s",_("Programs are unavailable")); }
static int terminate_authority=-1;
static int terminate_child(uint32_t pid, int sig)
{ return ciuki_proc_terminate((ciuki_pid_t)pid,sig,terminate_authority); }
static int launch_failed(const struct desk_program *program, int error, const char *operation)
{
    if (!error) error=EIO;
    /* Native debug_write accepts at most 240 bytes. Inventory paths fit in
     * full; mark a longer Documents executable path's bounded prefix. */
    char line[241];
    int n=snprintf(line,sizeof(line),"[launch] name=%.63s error=%d path=%.108s%s operation=%s",
                   program->name,error,program->path,strlen(program->path)>108 ? "..." : "",operation);
    if (n>0 && (size_t)n<sizeof(line)) {
#ifdef __i386__
        (void)ciuki_raw_debug_write(CU_PTR(line),(uint32_t)n,0,0,0,0);
#else
        (void)write(STDERR_FILENO,line,(size_t)n);
        (void)write(STDERR_FILENO,"\n",1);
#endif
    }
    errno=error; return -1;
}
/* fx-8: the desktop never waits for a process to be created.
 *
 * ciuki_spawn() returns only after the kernel has read the executable and
 * built the child (proc_spawn -> image_open -> elf_load). On the T23 trial of
 * image 423b803a that took 3.9 s for NetSurf (13.5 MB file) and 0.5-1.1 s for
 * the 1.5-3.8 MB built-in programs, all of it inside the desktop's frame and
 * input loop (`[desktop] stall stage=launch ... wait=launch no_frame_ms=3891`).
 * Windows 9x's shell returns from ShellExecute at once, shows the AppStarting
 * cursor and lets the window appear when the program creates it; a failed
 * start is reported afterwards. The desktop now does the same: the input
 * thread prepares the channel and the client slot (cheap, no file I/O), a
 * launcher worker performs the spawn, and the next service turn binds the PID
 * or reports the failure to the launch's origin (desk_launch_completed).
 * Gate scenarios keep the synchronous call: their controller sequences
 * expect the PID at the click. */
enum { LAUNCH_FREE, LAUNCH_QUEUED, LAUNCH_RUNNING, LAUNCH_DONE };
#define LAUNCH_ARGV (CIUKI_ARGV_MAX + 8)
#define LAUNCH_STRINGS 4096
#define LAUNCH_EXITS 8
struct launch_job {
    unsigned state, sequence;
    int client, child, channel, child_fd;
    uint64_t click_ns, begin_ns, end_ns;
    struct desk_program program;
    char *cwd;
    char *argv[LAUNCH_ARGV], *env[16]; /* sec-user-05: +USERPROFILE/TEMP/TMP */
    char strings[LAUNCH_STRINGS], display[40], keymap[24], tz[8 + CIUKI_TIME_RULE_MAX], language[20], messages[24];
    struct ciuki_spawn_fd mapping[5+1+DESK_FILES_SPARES];   /* fx-filesresident: + host connection and spares */
    uint32_t mappings;
    int pipe_fds[3], pipe_on; /* fx-bc-dospipe: DOS_PIPE's descriptors, closed after the spawn */
    int (*mark)(uint32_t, ciuki_pid_t, uint64_t);
    struct desk_launch_request request;
    ciuki_pid_t pid;
    int error;
    uint32_t env_sig;   /* fx-filesresident: FNV-1a of the environment strings, nonzero */
    int files_host;     /* fx-filesresident: this launch starts the resident Files */
    int files_prestart; /* fx-uiperf round 2 (D2): ... at session idle (no client slot, no completion notice) */
    int host_child[1+DESK_FILES_SPARES]; unsigned host_children;   /* the child's ends, closed after the spawn */
};
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    pthread_t thread;
    int started;
    /* Shutdown control shares this existing slot. Persistent desktop workers
     * can fill CIUKI_PROCESS_THREAD_MAX; ending a session must need no slot. */
    void *(*control)(void *);
    void *control_arg;
    unsigned sequence, ui_retry;
    uint64_t ui_prepared;   /* one bit per jobs[] slot (DESK_LAUNCH_JOBS <= 64) */
    /* Input-thread only: slots handed out and not yet returned to FREE by
     * launch_service. Only the input thread moves a slot out of or back to
     * FREE, so admission needs no mailbox lock (fx-t26 review). */
    uint64_t ui_owned;
    void (*wake)(void *);
    void *wake_ctx;
    struct launch_job jobs[DESK_LAUNCH_JOBS];
    /* Input-thread only: exits reaped while a spawn was still unbound. */
    uint32_t exited[LAUNCH_EXITS]; int exited_status[LAUNCH_EXITS];
    unsigned exited_next;
} launcher={.lock=PTHREAD_MUTEX_INITIALIZER,.changed=PTHREAD_COND_INITIALIZER};
static struct launch_job launch_sync_job;
/* fx-acc27: on-demand work the desktop cannot give its own thread. The
 * persistent workers fill CIUKI_PROCESS_THREAD_MAX (img26: UI, twelve
 * startup workers, media, Win32 idle polling and storage broker = 16), so
 * pthread_create returns EAGAIN for every on-demand job: the self-test
 * registry backup answered result=-11, and folder actions, media removal,
 * observer repair and shell metadata reads failed the same way. Such work
 * runs in FIFO order on the launcher worker, which already exists for the
 * desktop's lifetime and otherwise sleeps between launches (Windows 98
 * SHELL32 likewise queues deferred shell work on existing threads). Guarded
 * by launcher.lock; the input thread only enqueues.
 * fx-desk-threads (img27): CIUKI_PROCESS_THREAD_MAX is now 64, so a normal
 * login (UI + fifteen persistent workers + startup) no longer fills it; the
 * spill remains the path for a budget filled by other means. */
#define LAUNCH_SPILL 32
static struct {
    struct { void (*run)(void *); void *arg; } items[LAUNCH_SPILL];
    unsigned head, count, peak;
    uint64_t ran;
} launch_spill;
int desk_worker_spill(void (*run)(void *), void *arg)
{
    if (!run) return EINVAL;
    pthread_mutex_lock(&launcher.lock);
    int error=!launcher.started ? EAGAIN : launch_spill.count==LAUNCH_SPILL ? EAGAIN : 0;
    if (!error) {
        unsigned at=(launch_spill.head+launch_spill.count++)%LAUNCH_SPILL;
        launch_spill.items[at].run=run; launch_spill.items[at].arg=arg;
        if (launch_spill.count>launch_spill.peak) launch_spill.peak=launch_spill.count;
        pthread_cond_signal(&launcher.changed);
    }
    pthread_mutex_unlock(&launcher.lock);
    return error;
}
static pthread_cond_t launch_spill_done=PTHREAD_COND_INITIALIZER;
static void cp_job_spill_run(void *job) { (void)cp_job_worker(job); }
int cp_job_overflow(struct cp_job *job) { return desk_worker_spill(cp_job_spill_run,job); }
void cp_job_overflow_wait(struct cp_job *job)
{
    /* The launcher broadcasts under its lock after every spilled item, so a
     * completion published before the wait cannot be missed. */
    pthread_mutex_lock(&launcher.lock);
    while (!__atomic_load_n(&job->done,__ATOMIC_ACQUIRE)) pthread_cond_wait(&launch_spill_done,&launcher.lock);
    pthread_mutex_unlock(&launcher.lock);
}
/* Find Internet resolves its private sentinel on the launcher worker, so
 * menu handling performs no settings I/O. The URL remains one argv word. */
static ciuki_pid_t launch_spawn(struct launch_job *job)
{
    char *argv[LAUNCH_ARGV];memcpy(argv,job->argv,sizeof(argv));
    struct cp_internet_options *options=NULL;
    if(!strcmp(job->program.name,"netsurf"))for(unsigned i=1;i<LAUNCH_ARGV && argv[i];i++) {
        if(strcmp(argv[i],"search:"))continue;
        options=malloc(sizeof(*options));
        if(!options) { errno=ENOMEM;return -1; }
        if(internet_load(INTERNET_OPTIONS_PATH,options)) { int error=errno;free(options);errno=error;return -1; }
        argv[i]=options->search;
        break;
    }
    ciuki_pid_t pid=job->cwd ? ciuki_spawn_cwd(job->program.path,argv,job->env,job->mapping,job->mappings,0,job->cwd) :
        ciuki_spawn(job->program.path,argv,job->env,job->mapping,job->mappings,0);
    int error=errno;free(options);errno=error;return pid;
}
static void *launcher_run(void *unused)
{
    desk_worker_role("launcher");
    (void)unused;
    pthread_mutex_lock(&launcher.lock);
    for (;;) {
        if (launcher.control) {
            void *(*entry)(void *)=launcher.control;
            void *arg=launcher.control_arg;
            pthread_mutex_unlock(&launcher.lock);
            entry(arg);
            pthread_mutex_lock(&launcher.lock);
            launcher.control=NULL; launcher.control_arg=NULL;
            if (launcher.wake) launcher.wake(launcher.wake_ctx);
            continue;
        }
        if (launch_spill.count) {   /* fx-acc27: work without a thread of its own */
            unsigned at=launch_spill.head;
            void (*run)(void *)=launch_spill.items[at].run; void *arg=launch_spill.items[at].arg;
            launch_spill.head=(at+1)%LAUNCH_SPILL; launch_spill.count--; launch_spill.ran++;
            pthread_mutex_unlock(&launcher.lock);
            run(arg);
            pthread_mutex_lock(&launcher.lock);
            pthread_cond_broadcast(&launch_spill_done);
            continue;
        }
        struct launch_job *job=NULL;
        for (unsigned i=0;i<DESK_LAUNCH_JOBS;i++) {
            struct launch_job *j=&launcher.jobs[i];
            if (j->state==LAUNCH_QUEUED && (!job || (int)(j->sequence-job->sequence)<0)) job=j;
        }
        if (!job) { pthread_cond_wait(&launcher.changed,&launcher.lock); continue; }
        job->state=LAUNCH_RUNNING;
        pthread_mutex_unlock(&launcher.lock);
        /* The job's strings and descriptors stay owned by the input thread,
         * which does not touch a RUNNING job; only the spawn runs here. */
        uint64_t begin=monotonic();
        if (job->mark) job->mark(CIUKI_LAUNCH_BEGIN,0,job->click_ns/1000);
        errno=0;
        ciuki_pid_t pid=launch_spawn(job);
        int error=errno;
        uint64_t end=monotonic();
        pthread_mutex_lock(&launcher.lock);
        job->begin_ns=begin; job->end_ns=end; job->pid=pid; job->error=pid<0 ? (error ? error : EIO) : 0; job->state=LAUNCH_DONE;
        pthread_mutex_unlock(&launcher.lock);
        if (launcher.wake) launcher.wake(launcher.wake_ctx);
        pthread_mutex_lock(&launcher.lock);
    }
    return NULL;
}
/* Started once by the ordinary (non-gate) desktop; a failure keeps the
 * synchronous launch, which is correct, only slower to the eye. */
static int launcher_start(struct desktop *d)
{
    if (launcher.started) { d->launch_async=1; return 0; }
    launcher.wake=d->wake; launcher.wake_ctx=d->wake_ctx;
    int error=pthread_create(&launcher.thread,NULL,launcher_run,NULL);
    if (error) return error;
    launcher.started=1; d->launch_async=1;
    return 0;
}
static int launcher_control_start(void *(*entry)(void *),void *arg)
{
    pthread_mutex_lock(&launcher.lock);
    int error=launcher.control ? EAGAIN : 0;
    if (!error) {
        launcher.control=entry; launcher.control_arg=arg;
        pthread_cond_signal(&launcher.changed);
    }
    pthread_mutex_unlock(&launcher.lock);
    return error;
}
static int launcher_control_idle(void)
{
    pthread_mutex_lock(&launcher.lock);
    int idle=!launcher.control;
    pthread_mutex_unlock(&launcher.lock);
    return idle;
}
static int power_worker_start(void *(*entry)(void *),void *arg)
{
    if (launcher.started) return launcher_control_start(entry,arg);
    /* Isolated/gate desktop without a persistent launcher. */
    pthread_t thread; pthread_attr_t attr;
    pthread_attr_init(&attr); pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
    int error=pthread_create(&thread,&attr,entry,arg);
    pthread_attr_destroy(&attr);
    return error;
}
static int launcher_inflight(void)
{
    return launcher.ui_owned!=0;
}
static int launch_strings(struct launch_job *job, unsigned *used, const char *text, char **out)
{
    size_t n=strlen(text)+1;
    if (n>LAUNCH_STRINGS-*used) return -1;
    memcpy(job->strings+*used,text,n); *out=job->strings+*used; *used+=(unsigned)n;
    return 0;
}
/* The complete spawn request, copied: the caller's argument pointers
 * (a LAUNCH message, the Run dialog's words) do not outlive this call. */
static int launch_prepare(struct desktop *d, const struct desk_program *program, struct launch_job *job)
{
    memset(job,0,sizeof(*job));
    job->program=*program;
    int graphical=desk_program_graphical(program->name), kind=desk_program_kind(program->name);
    int tasks=!strcmp(program->name,"tasks");
    int takes_file=kind==DESK_APP_NOTE || desk_catalog_takes_file(program->name);
    const char *argv[LAUNCH_ARGV]={program->name};
    unsigned at=1;
    /* The program record grants the window channel (catalog.h; f6-19: also NetSurf). */
    if (graphical && !d->launch_files_prestart) argv[at++]="--channel-fd=3";   /* fx-uiperf round 2: an idle start has no window */
    /* The scenario's program gets --test=<its name> (apps/desktop/gate.h scenarios). */
    if (graphical && d->app_test && kind==d->app_test) argv[at++]=kind==DESK_APP_NOTE ? "--test=ciuknote" : "--test=files";
    /* f2-33: only the Task Manager receives the delegated termination
     * authority, explicitly mapped to fd 4; it also may send task requests. */
    if (tasks && d->authority_fd>=0) argv[at++]="--authority-fd=4";
    if (tasks && d->tasks_test) argv[at++]="--test=tasks";
    /* LAUNCH from Files: the path of the text file CiukNote opens (the client validated it).
     * The shell also opens Files on a folder and the Control Panel on a page.
     * Accessories that open a file (Image Viewer, Help) take it as CiukNote does. */
    /* fx-pif: the DOS Box takes its single argument too: the command a DOS
     * program's launch types (desk_w32_dos_command), so the program's own
     * profile and PIF apply, or Files' "--settings=<path>". */
    /* fx-updatedist: a document a system program opens (catalog.h desk_document_types: CiukiOS Update's .cup). */
    if (graphical && (kind || takes_file || !strcmp(program->name,"dosbox") || !strcmp(program->name,"netshare") ||
                      desk_welcome_argument(program->name,d->launch_arg) ||
                      (d->launch_arg && desk_document_takes_file(program->name,d->launch_arg))) && d->launch_arg) argv[at++]=d->launch_arg;   /* fx-bc-ux1 */
    /* fx-filesresident: the resident Files' inherited connection and spare window channels */
    static char host_fds[48];
    if (d->launch_files_host && graphical && kind==DESK_APP_FILES) {
        snprintf(host_fds,sizeof(host_fds),"--host-fds=%d,%d,%u",DESK_FILES_HOST_FD,DESK_FILES_SPARE_FD,DESK_FILES_SPARES);
        argv[at++]=host_fds;
        if (d->launch_files_prestart) argv[at++]="--host-only";   /* fx-uiperf round 2 (D2) */
    }
    /* Run dialog: the typed arguments after the desktop's own. */
    if (d->launch_argv[0]) for (unsigned k=0; k<CIUKI_ARGV_MAX && d->launch_argv[k] && at<LAUNCH_ARGV-1; k++) argv[at++]=d->launch_argv[k];
    unsigned used=0;
    if (d->launch_cwd && launch_strings(job,&used,d->launch_cwd,&job->cwd)) return E2BIG;
    for (unsigned k=0;k<at;k++) if (launch_strings(job,&used,argv[k],&job->argv[k])) return E2BIG;
    job->argv[at]=NULL;
    /* Window size hint for graphical clients; the protocol has no query. */
    snprintf(job->display,sizeof(job->display),"CIUKI_DISPLAY=%ux%u",(unsigned)d->width,(unsigned)d->height);
    /* The Control Panel's keyboard layout, for libdeskui programs. */
    snprintf(job->keymap,sizeof(job->keymap),"CIUKI_KEYMAP=%s",cfg_keyboard_names[(unsigned)d->sh.cfg.keyboard<CFG_KEYS_COUNT ? d->sh.cfg.keyboard : CFG_KEYS_US]);
    snprintf(job->tz,sizeof(job->tz),"%s",d->tz_env[0] ? d->tz_env : "TZ=UTC0");
    snprintf(job->language,sizeof(job->language),"LANG=%s",reg_locale(&d->sh.cfg.regional));
    /* fx-l10n: LANG carries the regional formats (G24); LC_MESSAGES the
     * session's UI language, so a child never takes its messages from LANG. */
    snprintf(job->messages,sizeof(job->messages),"LC_MESSAGES=%s",ciuki_intl_posix_name());
    char home[160], user[64], settings[160], profile[160];
    snprintf(home,sizeof(home),"HOME=%s",d->sh.profile.documents[0] ? d->sh.profile.documents : "/Documents");
    snprintf(user,sizeof(user),"USER=%s",d->sh.profile.name);
    snprintf(settings,sizeof(settings),"CIUKI_SETTINGS=%s",d->sh.profile.settings[0] ? d->sh.profile.settings : CFG_FILE);
    snprintf(profile,sizeof(profile),"CIUKI_PROFILE=%s",d->sh.profile.root);
    /* sec-user-05 (contract 8.2, A1-10): children keep the session's committed
     * profile root and private temporary directory from the kernel launch;
     * only a profile-less bootstrap desktop passes the machine /tmp. */
    char temp[176], userprofile[112], temp_var[176], tmp_var[176];
    const char *root=profile_root_path(), *temporary=profile_temp();
    snprintf(temp,sizeof(temp),"TMPDIR=%s",temporary);
    snprintf(userprofile,sizeof(userprofile),"USERPROFILE=%s",root ? root : "");
    snprintf(temp_var,sizeof(temp_var),"TEMP=%s",temporary);
    snprintf(tmp_var,sizeof(tmp_var),"TMP=%s",temporary);
    const char *env[]={job->language,job->tz,home,temp,"PATH=/Programs",job->display,job->keymap,user,settings,profile,job->messages,
                       root ? userprofile : NULL,temp_var,tmp_var,NULL};
    for (unsigned k=0;env[k];k++) if (launch_strings(job,&used,env[k],&job->env[k])) return E2BIG;
    /* fx-filesresident: a window the resident Files opens inherits that process's environment, so the desktop
     * routes there only while this signature is the one the resident process was started with. */
    uint32_t sig=2166136261u;
    for (unsigned k=0;env[k];k++) { for (const char *c=env[k];*c;c++) sig=(sig^(uint8_t)*c)*16777619u; sig=(sig^0xffu)*16777619u; }
    job->env_sig=sig ? sig : 1;
    job->mappings=tasks && d->authority_fd>=0 ? 2 : 1;
    job->mapping[1]=(struct ciuki_spawn_fd){d->authority_fd,4};
    job->request=d->launch_request;
    if (d->launch_pipe_on) {
        /* fx-bc-dospipe: the DOS program's standard input and output become
         * the DOS Box's 0 and 1 (the VM binds them at CREATE); the error
         * stream is its DESK_DOS_PIPE_FD. The job owns them from here.
         * fx-instexit: received attachments are close-on-exec and the spawn
         * refuses such a source; a failure leaves them with the request. */
        static const int32_t targets[3]={0,1,DESK_DOS_PIPE_FD};
        int inheritable=desk_launch_pipe_inheritable(d->launch_pipe);
        if (inheritable) return inheritable;
        for (unsigned k=0;k<3;k++) {
            job->mapping[job->mappings++]=(struct ciuki_spawn_fd){d->launch_pipe[k],targets[k]};
            job->pipe_fds[k]=d->launch_pipe[k];
        }
        job->pipe_on=1; d->launch_pipe_on=0;
    }
    return 0;
}
static void launch_pipe_close(struct launch_job *job)
{
    /* fx-filesresident: the resident Files' inherited ends go with the launch's other attachments */
    for (unsigned k=0;k<job->host_children;k++) close(job->host_child[k]);
    job->host_children=0;
    if (!job->pipe_on) return;
    for (unsigned k=0;k<3;k++) close(job->pipe_fds[k]);
    job->pipe_on=0;
}
static void launch_bind(struct desktop *d, int index, const struct desk_program *program, uint64_t click_ns, uint32_t env)
{
    struct desk_client *c=&d->clients[index];
    c->launch_env=env;   /* fx-filesresident */
    desk_bind_application(c,program);
    c->selftest=desk_areatest_claim && desk_areatest_claim(program->name);   /* fx-area-selftest */
    c->initial_show=d->launch_show;
    c->launch_origin=d->launch_request.origin;
    /* fx-xprocwin round 2: started for the user, it may take the foreground (client.c desk_fg_allowed). */
    c->fg_grant_ns=desk_fg_request_grants(d) ? (d->now_ns ? d->now_ns : 1) : 0;
    c->launched_ns=monotonic();
    c->launch_input_ns=click_ns;
    /* fx-animfluid round 2: a launch the user clicked remembers the box under
     * the pointer; the program's first window grows out of it (client.c
     * desk_animate_launch, desk_animate_open). */
    unsigned origin=d->launch_request.origin;
    if (c->awaiting_frame && (origin==DESK_LAUNCH_SHELL || origin==DESK_LAUNCH_RUN || origin==DESK_LAUNCH_GAME)) {
        desk_animate_launch(d,index,(struct desk_box){d->mouse_x-16,d->mouse_y-16,32,32});
        c->launch_zoomed=0;
    }
}
/* fx-filesresident (docs/design/files-explorer-performance.md, round 7): a folder window opens in the session's
 * resident Files process, as Windows 98 hands an Explorer window request to the running Explorer. The arguments must
 * be ones that process serves (apps/files/files.c files_request_plain): no argument (My Computer), a folder or
 * namespace name, --select=<path>, --explore or --open. A launch with a working directory, a self-test scenario or a
 * changed environment starts a process as before. 0: not routed (the caller spawns); otherwise the host's PID. */
static int files_host_word(const char *w)
{
    if (!strcmp(w,"--explore") || !strcmp(w,"--open")) return 1;
    if (!strncmp(w,"--select=/",10)) return 1;
    return w[0] && w[0]!='-' && !strchr(w,':');
}
static struct launch_job files_host_job;   /* the input thread's: the environment the routed window would get */
void desk_files_host_retire(struct desktop *d, const char *why)
{
    if (!d->files_host_on) return;
    char line[96]; int n=snprintf(line,sizeof(line),"[desktop] files host retired pid=%u reason=%s",(unsigned)d->files_host_pid,why);
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
    desk_files_host_close(d);
}
/* The words of a launch the resident Files serves (none counts: My Computer); 0 when the launch is another kind. */
static int files_host_words(struct desktop *d, const struct desk_program *program, char *args, unsigned *total, unsigned *count)
{
    if (strcmp(program->name,"files") || d->app_test || d->launch_cwd || d->launch_pipe_on) return 0;
    const char *words[CIUKI_ARGV_MAX+1]; unsigned n=0;
    if (d->launch_arg) words[n++]=d->launch_arg;
    for (unsigned k=0;k<CIUKI_ARGV_MAX && d->launch_argv[k];k++) { if (n==2) return 0; words[n++]=d->launch_argv[k]; }
    unsigned used=0;
    for (unsigned k=0;k<n;k++) {
        size_t len=strlen(words[k]);
        if (!files_host_word(words[k]) || len+1>DESK_FOLDER_WINDOW_MAX-used || !desk_utf8_valid((const uint8_t *)words[k],(unsigned)len)) return 0;
        if (args) memcpy(args+used,words[k],len+1);
        used+=(unsigned)len+1;
    }
    if (total) *total=used;
    if (count) *count=n;
    return 1;
}
static int launch_files_host(struct desktop *d, const struct desk_program *program, uint64_t click_ns)
{
    if (!d->files_host_on || !d->files_host_pid || d->launch_files_private) return 0;   /* none, not reported yet, or self-test scope */
    char args[DESK_FOLDER_WINDOW_MAX]; unsigned total=0, count=0;
    if (!files_host_words(d,program,args,&total,&count)) return 0;
    /* A process whose windows do not answer: a process of its own, as before. */
    for (int k=0;k<DESK_CLIENTS;k++)
        if (d->clients[k].channel>=0 && d->clients[k].pid==d->files_host_pid && d->clients[k].unresponsive) return 0;
    if (launch_prepare(d,program,&files_host_job)) return 0;
    if (files_host_job.env_sig!=d->files_host_env) { desk_files_host_retire(d,"environment"); return 0; }
    /* Every spare used: the next launch starts a new resident Files with new spares; this one ends with its windows. */
    if (!d->files_spare_free) { desk_files_host_retire(d,"spares"); return 0; }
    unsigned chunks=total ? (total+DESK_ARG_MAX-1)/DESK_ARG_MAX : 1;
    unsigned spare=(unsigned)__builtin_ctz(d->files_spare_free);
    int fd=d->files_spare[spare];
    d->files_spare_free&=~(1u<<spare);   /* the slot owns the end from here */
    int index=desk_add_client_tier(d,fd,DESK_SLOT_PROGRAM);
    if (index<0) { close(fd); return 0; }
    d->clients[index].pid=d->files_host_pid;
    launch_bind(d,index,program,click_ns,d->files_host_env);
    if (!++d->files_host_serial) ++d->files_host_serial;
    for (unsigned c=0,offset=0;c<chunks;c++) {
        unsigned bytes=total-offset>DESK_ARG_MAX ? DESK_ARG_MAX : total-offset;
        struct ciuki_message m; desk_message(&m,DESK_FOLDER_WINDOW,20+bytes); m.data[0]=DESK_SHELL_VERSION;
        desk_put32(m.data+4,offset); desk_put32(m.data+8,total); desk_put32(m.data+12,d->files_host_serial);
        desk_put32(m.data+16,spare);
        if (bytes) memcpy(m.data+20,args+offset,bytes);
        if (d->ops.send(d->files_host_fd,&m,DONTWAIT|CIUKI_CHANNEL_NOTIFY)<0) {
            /* gone or backed up: this window starts a process of its own; the next folder window a new resident Files */
            desk_drop_client(d,index); desk_files_host_retire(d,errno==EAGAIN ? "busy" : "gone"); return 0;
        }
        offset+=bytes;
    }
    char line[160];   /* no kernel launch mark: no process starts */
    int n=snprintf(line,sizeof(line),"[desktop] launch name=files pid=%u route=host slot=%d words=%u spare=%u queue_ms=%llu",
                   (unsigned)d->files_host_pid,index,count,spare,(unsigned long long)((monotonic()-click_ns)/1000000u));
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
    return (int)d->files_host_pid;
}
/* Starts this Files launch as the session's resident Files: its host connection and spare window channels, the child's
 * ends mapped into the launch (job->mapping), the desktop's kept in d->files_host_fd and d->files_spare (no client
 * slot: the desktop only sends there). 1, or 0 (an ordinary launch; nothing changed). Runs after launch_prepare, which
 * saw d->launch_files_host. */
static int launch_files_host_spawn(struct desktop *d, struct launch_job *job)
{
    int pairs[1+DESK_FILES_SPARES][2]; unsigned made=0;
    for (; made<1+DESK_FILES_SPARES; made++) {
        if (ciuki_channel_pair(pairs[made])) break;
        if (fcntl(pairs[made][1],F_SETFD,0)) { close(pairs[made][0]); close(pairs[made][1]); break; }
    }
    /* within the descriptor budget: the host connection and the spares, beside a slot for this launch's window */
    if (made<1+DESK_FILES_SPARES || desk_client_descriptors(d)+(int)(1+DESK_FILES_SPARES)+2>DESK_CLIENT_DESCRIPTORS-DESK_TASKMAN_DESCRIPTORS) {
        for (unsigned k=0;k<made;k++) { close(pairs[k][0]); close(pairs[k][1]); }
        return 0;
    }
    d->files_host_on=1; d->files_host_fd=pairs[0][0]; d->files_host_env=job->env_sig;
    d->files_host_pid=0;   /* the spawn reports it (launch_program, launch_service) */
    for (unsigned k=0;k<DESK_FILES_SPARES;k++) { d->files_spare[k]=pairs[1+k][0]; d->files_spare_free|=1u<<k; }
    job->mapping[job->mappings++]=(struct ciuki_spawn_fd){pairs[0][1],DESK_FILES_HOST_FD};
    for (unsigned k=0;k<DESK_FILES_SPARES;k++) job->mapping[job->mappings++]=(struct ciuki_spawn_fd){pairs[1+k][1],DESK_FILES_SPARE_FD+(int32_t)k};
    for (unsigned k=0;k<1+DESK_FILES_SPARES;k++) job->host_child[job->host_children++]=pairs[k][1];
    job->files_host=1;
    return 1;
}
/* The resident Files' spawn reported its PID: routed windows are bound to it from here. */
static void files_host_started(struct desktop *d, uint32_t pid)
{
    if (!d->files_host_on || d->files_host_pid) return;
    d->files_host_pid=pid;
    char line[64]; int n=snprintf(line,sizeof(line),"[desktop] files host pid=%u spares=%u",(unsigned)pid,DESK_FILES_SPARES);
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
}
static int launch_program(struct desktop *d, const struct desk_program *program)
{
    d->launch_deferred=0;
    if (d->power.state) return launch_failed(program,EBUSY,"power");
    /* Recheck each launch: the operator can change console verbosity at run time. */
    d->launch_mark = ciuki_launch_mark(CIUKI_LAUNCH_STATUS,0,0) > 0 ? ciuki_launch_mark : NULL;
    /* fx-claude-fluid: input() stamps launch_click_ns on every event while
     * no action is pending, so a launch that no input started (a program's
     * open-folder request, AutoPlay, a scheduled task) inherited the last
     * input's time: trial img24 recorded a 93.6 s launch queue and a 94.2 s
     * click-to-frame total for the Files window an installer opened 93 s
     * after the owner's last click, and the frame latency statistics took
     * the same 93 s. Only a shell, Run or
     * game launch is input-driven; a stamp older than DESK_LAUNCH_CLICK_NS
     * against the turn clock is not this launch's input either. */
    unsigned origin = d->launch_request.origin;
    int input_driven = origin==DESK_LAUNCH_SHELL || origin==DESK_LAUNCH_RUN || origin==DESK_LAUNCH_GAME;
    int stale = !input_driven || (d->launch_click_ns && d->now_ns &&
        (d->now_ns < d->launch_click_ns || d->now_ns - d->launch_click_ns > DESK_LAUNCH_CLICK_NS));
    uint64_t click_ns = d->launch_click_ns && !stale ? d->launch_click_ns : monotonic();
    d->launch_click_ns = 0;
    int hosted=launch_files_host(d,program,click_ns);   /* fx-filesresident */
    if (hosted>0) return hosted;
    int child=-1;
    for (int j=0; j<DESK_CLIENTS; j++) if (!d->children[j].pid && !d->children[j].pending) { child=j; break; }
    if (child<0) return launch_failed(program,EAGAIN,"child-slot");
    struct launch_job *job=&launch_sync_job;
    if (d->launch_async) {
        job=NULL;
        /* A contended launcher mailbox is not a full queue: admission reads
         * only the input thread's own slot ownership. */
        for (unsigned i=0;i<DESK_LAUNCH_JOBS && !job;i++)
            if (!(launcher.ui_owned&(1ull<<i))) job=&launcher.jobs[i];
        if (!job) return launch_failed(program,EAGAIN,"launch-queue");
    }
    /* A FREE job belongs to the input thread until it is queued. */
    /* fx-filesresident: in the ordinary desktop (its launcher worker running; gate scenarios and harnesses launch
     * synchronously and keep one process a Files window), a folder window while the session has no resident Files
     * starts it. */
    d->launch_files_host=d->launch_async && !d->files_host_on && !d->power.state && !d->launch_files_private &&
                         files_host_words(d,program,NULL,NULL,NULL);
    int error=launch_prepare(d,program,job);
    int resident=d->launch_files_host && !error;
    d->launch_files_host=0;
    if (error) return launch_failed(program,error,"arguments");
    if (resident && !launch_files_host_spawn(d,job)) {
        /* No connection for it: an ordinary Files (its --host-fds names no descriptor, so it stays single-window). */
        resident=0;
    }
    int pair[2];
    if (ciuki_channel_pair(pair)) { error=errno; launch_pipe_close(job); if (resident) desk_files_host_retire(d,"spawn"); return launch_failed(program,error,"channel-pair"); }
    job->mapping[0]=(struct ciuki_spawn_fd){pair[1],3};
    job->click_ns=click_ns; job->mark=d->launch_mark;
    int index=-1;
    ciuki_pid_t pid=-1;
    const char *operation="channel-inherit";
    if (!fcntl(pair[1],F_SETFD,0)) {
        /* Review P2-5: the Task Manager the desktop launches itself (Ctrl+Alt+Del)
         * is admitted from the emergency reserve, so Close Program opens when
         * the programs have filled the table. */
        index=desk_add_client_tier(d,pair[0],!strcmp(program->name,"tasks") ? DESK_SLOT_TASKMAN : DESK_SLOT_PROGRAM);
        if (index>=0) operation="spawn";
        else { errno=ENOSPC; operation="client-slot"; }
    }
    if (index>=0 && d->launch_async) {
        /* The slot shows the AppStarting cursor at once; its channel is
         * neither read nor polled until the PID is bound (launch_service). */
        launch_bind(d,index,program,click_ns,job->env_sig);
        d->clients[index].spawn_pending=1;
        d->children[child].pending=1;
        job->client=index; job->child=child; job->channel=pair[0]; job->child_fd=pair[1];
        /* Prepared jobs remain UI-owned until launch_service can publish
         * them. No second acquisition can block after acceptance. */
        job->sequence=++launcher.sequence;
        launcher.ui_prepared|=1ull<<(unsigned)(job-launcher.jobs);
        launcher.ui_owned|=1ull<<(unsigned)(job-launcher.jobs);
        if (!du_mailbox_trylock(&launcher.lock,&d->mailbox_retry)) {
            for (unsigned i=0;i<DESK_LAUNCH_JOBS;i++) if (launcher.ui_prepared&(1ull<<i)) {
                launcher.jobs[i].state=LAUNCH_QUEUED;
            }
            launcher.ui_prepared=0;
            pthread_cond_signal(&launcher.changed); pthread_mutex_unlock(&launcher.lock);
        }
        d->launch_deferred=1;
        desk_cursor_update(d);
        return 0;
    }
    if (index>=0) {
        if (d->launch_mark) d->launch_mark(CIUKI_LAUNCH_BEGIN,0,click_ns/1000);
        pid=launch_spawn(job);
    }
    error=errno;
    close(pair[1]);
    int resident_job=job->files_host;
    launch_pipe_close(job);
    if (pid<0) {
        if (resident_job) desk_files_host_retire(d,"spawn");   /* fx-filesresident */
        if (index>=0) desk_drop_client(d,index); else close(pair[0]);
        return launch_failed(program,error,operation);
    }
    if (resident_job) files_host_started(d,(uint32_t)pid);   /* fx-filesresident */
    /* Bind launch ownership before accepting the first kernel-stamped message.
     * This also permits cleanup if a child exits without ever sending HELLO. */
    d->clients[index].pid=(uint32_t)pid;
    launch_bind(d,index,program,click_ns,job->env_sig);
    d->children[child].pid=(uint32_t)pid;
    desk_dos_pipe_started(d,child,&d->launch_request,(uint32_t)pid);
    return pid;
}
/* fx-uiperf round 2 (lead decision D2): the session's resident Files starts at session idle, so the first folder window
 * opens in the running process (launch_files_host), as Windows 98's folder windows are threads of the Explorer that
 * runs from logon (Raymond Chen, The Old New Thing, 2011-03-25; ReactOS browseui desktopipc.cpp: docs/design/
 * files-explorer-performance.md round 7). Trial upd13t boot 159: the first Files window of the session spent most of
 * its open in the process start (spawn, ELF load, toolkit setup), which the resident host already did.
 * Never before the logon handed the console over and the first desktop frame was presented, nor before the StartUp
 * programs finished launching (round 3), nor at the logon dialog or the lock screen; only after DESK_FILES_PRESTART_QUIET_NS without input, launch in flight, motion, power sequence,
 * game lease, screen saver or memory notice, and at most DESK_FILES_PRESTARTS times a session (a host that exits or
 * is retired is started again at a later idle). The same process, connection and spares as the first folder window's
 * start (launch_files_host_spawn), so its memory is what that window's process held, without the window: the host
 * records its resident size ("[files] host resident when=idle"). No client slot: the desktop only sends there. */
#define DESK_FILES_PRESTART_QUIET_NS 3000000000ull
#define DESK_FILES_PRESTART_RETRY_NS 60000000000ull
#define DESK_FILES_PRESTARTS 3u
/* fx-uiperf round 3 (review finding 3): a launched program's own start (its first frame; trial boot 159: Half-Life
 * 2.7-7.3 s) shares the disk with the 2.7 MB Files spawn, so the prestart waits for it, up to this bound (a program
 * that never presents a frame does not keep the host from starting for the whole session). */
#define DESK_FILES_PRESTART_START_NS 30000000000ull
static uint64_t files_prestart_quiet_ns, files_prestart_ns;
static unsigned files_prestarts;
/* fx-uiperf round 3: the attempts are counted per session. A Log Off keeps this process (user_logoff opens the logon
 * dialog in it), so the next user's session begins with all DESK_FILES_PRESTARTS attempts again. */
static void files_prestart_session_reset(void) { files_prestart_quiet_ns=files_prestart_ns=0; files_prestarts=0; }
/* fx-uiperf round 3: StartUp's worker launches its entries through w32srv (startup.c startup_launch), outside this
 * launcher; d->startup.done only says the worker began. started==completed: no StartUp pass is running (the same
 * test as win32_native.c's settle). Weak: hosts without startup.c have no pass. */
extern unsigned desk_startup_started(void) __attribute__((weak));
extern unsigned desk_startup_completed(void) __attribute__((weak));
static int files_prestart_startup_finished(const struct desktop *d)
{
    if (!d->startup.done) return 0;
    if (!desk_startup_started || !desk_startup_completed) return 1;
    return desk_startup_started()==desk_startup_completed();
}
static int files_prestart_programs_started(const struct desktop *d, uint64_t now)
{
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (c->spawn_pending) return 0;
        if (c->window && c->awaiting_frame && !c->internal &&
            (!c->launched_ns || now<c->launched_ns || now-c->launched_ns<DESK_FILES_PRESTART_START_NS)) return 0;
    }
    return 1;
}
static int files_host_prestart(struct desktop *d)
{
    uint64_t now=d->now_ns;
    /* fx-uiperf round 3: never at the logon dialog or the lock screen (user_gate; a LOGON session's lock conceals
     * the console, which arms the reveal), nor in a shell gate scenario. */
    int quiet=now && d->shell && d->launch_async && launcher.started && !d->files_host_on && !d->power.state &&
              !d->launch_files_private && !d->app_test && d->presents && d->frame_valid && !d->reveal.armed &&
              !d->sh.user_gate && !d->sh.gate && files_prestart_startup_finished(d) && files_prestart_programs_started(d,now) &&
              !launcher.ui_owned && !d->saver_active && !d->v3_lease_state && !desk_session_busy(d) &&
              !d->animation.active && !d->animation.hold.active && !d->copy_pending && !d->sh.lowres.memory_active &&
              !d->sh.lowres.memory_pending && (!d->logon_session || (desk_logon_ready_sent() && desk_logon_programs_ready())) &&
              !d->launch_arg && !d->launch_argv[0] && !d->launch_cwd && !d->launch_pipe_on &&
              files_prestarts<DESK_FILES_PRESTARTS && (!files_prestart_ns || now-files_prestart_ns>=DESK_FILES_PRESTART_RETRY_NS) &&
              (!d->last_input_ns || now<d->last_input_ns || now-d->last_input_ns>=DESK_FILES_PRESTART_QUIET_NS);
    if (!quiet) { files_prestart_quiet_ns=0; return 0; }
    if (!files_prestart_quiet_ns) { files_prestart_quiet_ns=now; return 0; }
    if (now-files_prestart_quiet_ns<DESK_FILES_PRESTART_QUIET_NS) return 0;
    files_prestart_quiet_ns=0;
    const struct desk_program *program=NULL;
    for (unsigned k=0;k<d->program_count && !program;k++) if (!strcmp(d->programs[k].name,"files")) program=&d->programs[k];
    int child=-1;
    for (int j=0;j<DESK_CLIENTS && child<0;j++) if (!d->children[j].pid && !d->children[j].pending) child=j;
    struct launch_job *job=NULL; unsigned slot=0;
    for (unsigned i=0;i<DESK_LAUNCH_JOBS && !job;i++) if (!(launcher.ui_owned&(1ull<<i))) { job=&launcher.jobs[i]; slot=i; }
    if (!program || child<0 || !job) return 0;
    files_prestarts++; files_prestart_ns=now;
    memset(&d->launch_request,0,sizeof(d->launch_request));
    d->launch_files_host=1; d->launch_files_prestart=1;
    int error=launch_prepare(d,program,job);
    d->launch_files_host=0; d->launch_files_prestart=0;
    if (error || !launch_files_host_spawn(d,job)) {
        if (!error) launch_pipe_close(job);
        char line[96]; int n=snprintf(line,sizeof(line),"[desktop] files host prestart refused error=%d",error ? error : EMFILE);
        if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
        return 0;
    }
    /* No window channel (--host-only): the host connection takes the mapping launch_prepare left for it. */
    job->mapping[0]=job->mapping[--job->mappings];
    job->files_prestart=1; job->click_ns=monotonic(); job->mark=NULL;
    job->client=-1; job->child=child; job->channel=-1; job->child_fd=-1;
    d->children[child].pending=1;
    job->sequence=++launcher.sequence;
    launcher.ui_prepared|=1ull<<slot;
    launcher.ui_owned|=1ull<<slot;
    if (!du_mailbox_trylock(&launcher.lock,&d->mailbox_retry)) {
        for (unsigned i=0;i<DESK_LAUNCH_JOBS;i++) if (launcher.ui_prepared&(1ull<<i)) launcher.jobs[i].state=LAUNCH_QUEUED;
        launcher.ui_prepared=0;
        pthread_cond_signal(&launcher.changed); pthread_mutex_unlock(&launcher.lock);
    }
    char line[96]; int n=snprintf(line,sizeof(line),"[desktop] files host prestart attempt=%u spares=%u",files_prestarts,DESK_FILES_SPARES);
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
    return 1;
}
/* One line per worker launch, also in quiet boots (the trial had none):
 * the queue wait from the click and the kernel's spawn time. */
static void launch_timing_record(const struct launch_job *job)
{
    char line[200];
    uint64_t queued=job->begin_ns>job->click_ns ? job->begin_ns-job->click_ns : 0;
    uint64_t spawn=job->end_ns>job->begin_ns ? job->end_ns-job->begin_ns : 0;
    /* fx-uiperf round 3: prestart=1 marks the session-idle Files host (no click), apart from user launches. */
    int n=snprintf(line,sizeof(line),"[desktop] launch name=%.40s pid=%d error=%d queue_ms=%llu spawn_ms=%llu%s",
                   job->program.name,job->pid<0 ? 0 : (int)job->pid,job->pid<0 ? job->error : 0,
                   (unsigned long long)(queued/1000000u),(unsigned long long)(spawn/1000000u),
                   job->files_prestart ? " prestart=1" : "");
    if (n<=0 || (size_t)n>=sizeof(line)) return;
#ifdef __i386__
    (void)ciuki_raw_debug_write(CU_PTR(line),(uint32_t)n,0,0,0,0);
#else
    (void)write(STDERR_FILENO,line,(size_t)n);
    (void)write(STDERR_FILENO,"\n",1);
#endif
}
/* fx-15: click -> first frame on screen, also
 * in quiet boots: process_ms (queue and spawn, from the click), window_ms
 * (process start to CREATE_WINDOW), paint_ms (CREATE_WINDOW to the first
 * frame: program initialisation and first render), present_ms (first frame
 * to the completed present), total_ms (click to the frame on screen).
 * Remote Win32 clients anchor launched_ns at channel acceptance. Absolute
 * window/frame ticks also correlate those clients with kernel startup. */
static unsigned long long span_ms(uint64_t from, uint64_t to)
{ return from && to && to>=from ? (unsigned long long)((to-from)/1000000u) : 0ull; }
static void first_frame_record(struct desktop *d, const struct desk_client *c, uint64_t presented)
{
    /* The debug syscall accepts at most 240 bytes. Both records fit even
     * with a 40-byte name, UINT32_MAX IDs and maximum-width uint64 counters.
     * The shorter statistics label also fits klog's 256-byte buffer with
     * its kernel PID prefix. It describes only the completing frame. */
    char line[241];
    uint64_t click=c->launch_input_ns ? c->launch_input_ns : c->launched_ns;
    int n=snprintf(line,sizeof(line),"[desktop] first-frame name=%.40s pid=%u window=%u process_ms=%llu window_ms=%llu paint_ms=%llu present_ms=%llu total_ms=%llu",
                   c->application[0] ? c->application : c->title,(unsigned)c->pid,(unsigned)c->window_id,span_ms(click,c->launched_ns),
                   span_ms(c->launched_ns,c->window_ns),span_ms(c->window_ns,c->damage_ns),span_ms(c->damage_ns,presented),
                   span_ms(click,presented));
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
    n=snprintf(line,sizeof(line),"[desktop] first-stats pid=%u window=%u window_tick_ms=%llu frame_tick_ms=%llu composite_us=%llu adapter_us=%llu presents=%llu lfb_bytes=%llu",
                   (unsigned)c->pid,(unsigned)c->window_id,(unsigned long long)(c->window_ns/1000000u),
                   (unsigned long long)(presented/1000000u),
                   (unsigned long long)(d->frame_stats.composite_ns/1000),
                   (unsigned long long)(d->frame_stats.present_ns/1000),
                   (unsigned long long)d->frame_stats.presents,(unsigned long long)d->frame_stats.lfb_bytes);
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
    /* fx-deskopen: how the window reached the screen. zoom: its zoom (from
     * the click, or from its centre) ended before it appeared (1), or it
     * appeared without one (0); zoom_to_show_ms: from the end of the zoom
     * to the frame; partial_frames: frames that showed it before its first
     * complete frame (its placeholder after 3 s); click_to_show_ms; image:
     * fx-animfluid round 5, it was first shown as its open motion's image
     * (the record ends at the motion's first frame, zoom=0). */
    uint64_t zoom=c->zoom_end_ns;
    n=snprintf(line,sizeof(line),"[desktop] first-show pid=%u window=%u zoom=%d zoom_to_show_ms=%llu partial_frames=%u placeholder=%d click_to_show_ms=%llu image=%d",
               (unsigned)(c->internal ? d->self_pid : c->pid),(unsigned)c->window_id,zoom && zoom<=presented ? 1 : 0,span_ms(zoom,presented),c->partial,c->placeholder,
               span_ms(click,presented),c->shown_image ? 1 : 0);
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
}
/* fx-accept: the desktop's display mode once startup applied (or kept) the
 * saved preference, also in quiet boots: the acceptance suite checks a normal
 * boot at 1024x768 and that Safe mode's 640x480 never carries over (fx-dispmode).
 * saved is the stored preference after startup; safe is G14's Safe mode. */
static void display_start_record(const struct desktop *d)
{
    struct ciuki_display_info info = {.version = CIUKI_DISPLAY_VERSION, .size = sizeof(info)};
    unsigned width = d->width, height = d->height, bpp = 0;
    if (!ciuki_display_query(&info))
        for (unsigned i = 0; i < info.mode_count && i < CIUKI_DISPLAY_MAX_MODES; i++)
            if (info.modes[i].current) { width = info.modes[i].width; height = info.modes[i].height; bpp = info.modes[i].bpp; }
    char line[160];
    int n = snprintf(line, sizeof(line), "[desktop] display start mode=%u %ux%ux%u saved=%u safe=%u",
                     (unsigned)d->display_mode, width, height, bpp, (unsigned)d->sh.cfg.display_mode, (unsigned)!!d->safe_mode);
    if (n <= 0 || (size_t)n >= sizeof(line)) return;
    desk_diag_record(line, n);
}
/* Input thread: an exit reaped while a spawn may still be unbound. */
static void launch_note_exit(struct desktop *d, uint32_t pid, int status)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (d->children[i].pid==pid || d->clients[i].pid==pid) return;
    if (!launcher.started || !launcher_inflight()) return;
    unsigned slot = launcher.exited_next++ % LAUNCH_EXITS;
    launcher.exited[slot]=pid; launcher.exited_status[slot]=status;
}
static int launch_exited(uint32_t pid, int *status)
{
    for (unsigned i=0;i<LAUNCH_EXITS;i++) if (launcher.exited[i]==pid) { *status=launcher.exited_status[i]; launcher.exited[i]=0; return 1; }
    return 0;
}
/* Input thread, every turn: bind the PIDs of completed spawns or report
 * their failure. Returns the number of completions. */
static unsigned launch_service(struct desktop *d)
{
    if (!launcher.started) return 0;
    /* One completed job at a time, oldest sequence first. The input thread
     * owns this scratch copy; command text must not consume its 4 KiB stack. */
    static struct launch_job one; /* input-thread scratch; includes the bounded Run command */
    struct launch_job *job=&one;
    unsigned count=0;
    for (;;) {
        if (du_mailbox_trylock(&launcher.lock,&d->mailbox_retry)) break;
        if (launcher.ui_prepared) {
            for (unsigned i=0;i<DESK_LAUNCH_JOBS;i++) if (launcher.ui_prepared&(1ull<<i)) {
                launcher.jobs[i].state=LAUNCH_QUEUED;
            }
            launcher.ui_prepared=0; pthread_cond_signal(&launcher.changed);
        }
        struct launch_job *next=NULL;
        for (unsigned i=0;i<DESK_LAUNCH_JOBS;i++) {
            struct launch_job *j=&launcher.jobs[i];
            if (j->state==LAUNCH_DONE && (!next || (int)(j->sequence-next->sequence)<0)) next=j;
        }
        if (next) { one=*next; next->state=LAUNCH_FREE; launcher.ui_owned&=~(1ull<<(unsigned)(next-launcher.jobs)); }
        pthread_mutex_unlock(&launcher.lock);
        if (!next) break;
        count++;
        launch_timing_record(job);
        if (job->child_fd>=0) close(job->child_fd);   /* fx-uiperf round 2: an idle Files start has none */
        launch_pipe_close(job);
        d->children[job->child].pending=0;
        struct desk_client *c=job->client>=0 ? &d->clients[job->client] : NULL;
        int live=c && c->channel==job->channel && c->spawn_pending;
        if (job->pid<0) {
            if (job->files_host) desk_files_host_retire(d,"spawn");   /* fx-filesresident */
            if (live) desk_drop_client(d,job->client); /* a dropped slot already closed its channel */
            (void)launch_failed(&job->program,job->error,"spawn");
            if (!job->files_prestart) desk_launch_completed(d,&job->request,job->program.name,-job->error);
            continue;
        }
        uint32_t pid=(uint32_t)job->pid;
        if (job->files_host) files_host_started(d,pid);   /* fx-filesresident */
        int exit_status=0, gone=launch_exited(pid,&exit_status);
        if (gone && job->files_host) desk_files_host_retire(d,"exited");
        if (live) {
            c->spawn_pending=0; c->pid=pid;
            /* Keep the request time: a slow spawn must also time out. */
        }
        if (!gone) d->children[job->child].pid=pid;
        if (!job->files_prestart) desk_launch_completed(d,&job->request,job->program.name,(int)pid);
        desk_dos_pipe_started(d,job->child,&job->request,pid);
        if (gone) { desk_schedsvc_exited(d,pid,exit_status); desk_printconn_exited(d,pid,exit_status); }
        if (gone && live) desk_drop_client(d,job->client);
    }
    if (count) desk_cursor_update(d);
    return count;
}
void desk_v3_fixture_report(const char *line);
static int browser_fixture_services_start(struct desktop *);
/* f6-18 GATE_BROWSER: start /Programs/netsurf --channel-fd=3 --test=browser <url>
 * through the ordinary launch path (same environment, channel and client slot
 * as a menu launch) and name the child to the controller; the kernel validates
 * the PID and reads the browser's page outcome from it. One shot per gate command.
 * f6-19: the window channel comes from NetSurf's program record, not from the gate. */
static int desk_browser_fixture_begin(struct desktop *d,const char *url)
{
    int ready=browser_fixture_services_start(d);
    if (ready) return ready;
    static char gate_browser_url[48];
    struct desk_program program;
    memset(&program,0,sizeof(program));
    snprintf(program.name,sizeof(program.name),"netsurf");
    snprintf(program.path,sizeof(program.path),"/Programs/netsurf");
    snprintf(gate_browser_url,sizeof(gate_browser_url),"%s",url);
    d->launch_arg=NULL;
    memset(d->launch_argv,0,sizeof(d->launch_argv));
    d->launch_argv[0]="--test=browser"; d->launch_argv[1]=gate_browser_url;
    int pid=launch_program(d,&program), error=errno;
    memset(d->launch_argv,0,sizeof(d->launch_argv));
    char line[80];
    snprintf(line,sizeof(line),"case=browser child=%d",pid<0 ? 0 : pid);
    desk_v3_fixture_report(line);
    return pid<0 ? -error : pid;
}
/* fx-area-shell: the kernel record's name of a live process (desktop.h process_name). */
static int process_name(struct desktop *d, uint32_t pid, char *out, size_t size)
{
    (void)d;
    static uint8_t buffer[CIUKI_PROC_LIST_MIN+CIUKI_PROCESS_MAX*sizeof(struct ciuki_proc_record)];
    int n=ciuki_proc_list(buffer,sizeof(buffer));
    if (n<=0) return n<0 ? -(errno ? errno : EIO) : -ESRCH;
    const struct ciuki_proc_system *sys=(const struct ciuki_proc_system *)buffer;
    if (sys->version!=CIUKI_PROC_VERSION || sys->records!=(uint32_t)n) return -EIO;
    for (int i=0; i<n; i++) {
        struct ciuki_proc_record r;
        memcpy(&r,buffer+sizeof(*sys)+(size_t)i*sizeof(r),sizeof(r));
        if (r.pid!=pid || !r.name[0]) continue;
        snprintf(out,size,"%.*s",(int)strnlen(r.name,sizeof(r.name)),r.name);
        return 0;
    }
    return -ESRCH;
}
/* f2-33 scenario: the ended PID has no kernel record any more (reaped, not
 * just exited), while the Task Manager and this desktop are still live. */
static int tasks_verify(const struct desktop *d)
{
    static uint8_t buffer[CIUKI_PROC_LIST_MIN+CIUKI_PROCESS_MAX*sizeof(struct ciuki_proc_record)];
    int n=ciuki_proc_list(buffer,sizeof(buffer));
    if (n<=0) return 0;
    const struct ciuki_proc_system *sys=(const struct ciuki_proc_system *)buffer;
    if (sys->version!=CIUKI_PROC_VERSION || sys->records!=(uint32_t)n || sys->processes!=(uint32_t)n) return 0;
    int demo=0, tasks=0, self=0;
    for (int i=0; i<n; i++) {
        struct ciuki_proc_record r;
        memcpy(&r,buffer+sizeof(*sys)+(size_t)i*sizeof(r),sizeof(r));
        demo|=r.pid==d->tasks_demo_pid;
        tasks|=r.pid==d->tasks_pid && r.state==CIUKI_PROC_LIVE;
        self|=r.pid==d->self_pid && r.state==CIUKI_PROC_LIVE;
    }
    return !demo && tasks && self;
}
/* Start menu and taskbar icons: the Tango store through icon_map.c. */
static const uint32_t *store_icon(const char *object, unsigned size) { return du_icon_argb(du_icon_name(object),size); }
static struct cfg_writer settings_writer;
static struct users_worker user_worker;
static int user_initial, user_switch_saving, user_default_loading, user_default_ready, user_refresh_pending;
static int links_profile_update(struct desktop *);
/* sec-user-05 (Windows XP shell folders): a kernel profile session's own
 * Start Menu\Programs and Desktop. The Start menu merges the per-user
 * Programs with C:\WINDOWS\Start Menu\Programs (links_list), the desktop
 * view merges the per-user Desktop with /Documents/Desktop (desktop_union.h)
 * and shows C:\WINDOWS\Desktop shortcuts; G32 local profiles keep theirs. */
static void session_folders(struct user_profile *p)
{
    if (p->root[0]) return;
    char path[USERS_PATH];
    if (profile_folder(path,sizeof(path),"Start Menu/Programs")) memcpy(p->programs,path,sizeof(path)); /* l10n-ignore: profile paths */
    if (profile_folder(path,sizeof(path),"Documents/Desktop")) memcpy(p->desktop,path,sizeof(path)); /* l10n-ignore: profile paths */
}
static int settings_writer_started, verbose_boot, statistics_boot;
static int settings_reload_pending, settings_reload_request, settings_reload_wallpaper;
static int settings_snapshot_loaded, settings_snapshot_error;
static struct cfg_save_memo settings_memo;   /* fx-duke3dperf round 3 */
static char settings_directory_notice[USERS_PATH];
static int theme_read_pending;
static struct desk_wall_worker wallpaper_worker;
static int wallpaper_worker_started, wallpaper_worker_failed;
static char wallpaper_cache_directory[512];
static struct desk_wall_request wallpaper_request;
static unsigned wallpaper_serial;
/* fx-b2acc: an icon lookup the UI was refused (the cache's lock was held)
 * is owed one repaint with the icons read again. acc-t23 run f5f4d70d
 * (acc-dos-rott, image fa01b1c5): the debt was paid on the very next turn,
 * by dropping the render cache and damaging the whole screen. The lock's
 * owner was the shortcut worker in an idle-priority rescan (fx-deskspin),
 * preempted inside the file icon cache; the idle class has no share of the
 * kernel's 100 ms starvation dispatch (task.c starvation_eligible), so it
 * could run only while nothing else was ready. The repaint read every icon
 * again, was refused again and owed again: 12 whole-screen frames per 2 s
 * (scene_px 9437184), the frame thread at 884-892 per mille of the CPU, the
 * shortcut worker's third scan never reported (no links-scan n=3, the
 * worker in no [cpu] task list of the run) and the DOS image check
 * (dos-image) still reading when the DOS Box's step gave up after 240 s.
 *
 * Windows does not let a waiter starve the owner it waits for: "if a
 * low-priority thread acquires a critical section and a higher-priority
 * thread is blocked waiting for the critical section, the priority of the
 * owner is raised to the maximum priority of the waiter until it releases
 * the resource" (Microsoft Learn, Priority Inversion,
 * learn.microsoft.com/windows/win32/procthread/priority-inversion, read
 * 2026-11-27; the page no longer carries its Windows 95/98/Me wording, which
 * is therefore not quoted). Here:
 *  - the repaint waits until both caches can be had (du_*_lock_free): while
 *    an owner holds one, a repaint could only be refused again, and the
 *    items keep the icon they drew (fileicon.c FI_KEEP);
 *  - while it waits the shortcut worker runs at the normal step (the boost
 *    above; its scan gives the step back, links_priority);
 *  - the wait is asked again at the mailbox cadence for the first
 *    ICON_RETRY_FAST turns (a preempted owner of a few microseconds), then
 *    at a doubling interval up to ICON_RETRY_MAX_NS, and two repaints are
 *    never closer than that interval, so icon debt cannot make the frame
 *    thread busy whatever holds the lock. */
/* fx-ptdesk: why the shortcut worker's next scan was asked for (the
 * links-scan record's why= bits): the logon, a new directory watch armed,
 * the pacing of watch bursts, a shortcut edited, the 60 s fallback without
 * a watch, or any other request (a program's last window closed, the
 * Programs menu, a desktop refresh, a Windows program's change, settings). */
enum { LINKS_WHY_LOGON=1u, LINKS_WHY_WATCH=2u, LINKS_WHY_PACE=4u, LINKS_WHY_EDIT=8u, LINKS_WHY_RESCAN=16u, LINKS_WHY_OTHER=32u };
static unsigned links_why;   /* desktop thread: the reasons of the pending forced request */
#define ICON_RETRY_FAST 8u
#define ICON_RETRY_MIN_NS 20000000ull
#define ICON_RETRY_MAX_NS 1000000000ull
#define ICON_RETRY_QUIET_NS 4000000000ull
static struct {
    unsigned owed;              /* a lookup was refused since the last repaint */
    unsigned waits, repaints;   /* probes that found a cache held; repaints made (host tests) */
    unsigned streak;            /* waits of this debt */
    uint64_t interval_ns;       /* 0: the mailbox cadence */
    uint64_t next_ns;           /* the next probe or repaint, with interval_ns */
    uint64_t repaint_ns;        /* the last repaint */
} icon_retry;
static void links_priority_lend(void);
static uint64_t icon_retry_deadline(void)
{ return icon_retry.owed && icon_retry.interval_ns ? icon_retry.next_ns : UINT64_MAX; }
static void icon_retry_turn(struct desktop *d)
{
    uint64_t now=d->now_ns;
    if (du_icons_take_retry() | du_file_icons_take_retry()) icon_retry.owed=1;
    if (!icon_retry.owed) {
        /* A quiet spell forgets the interval: the next contention starts fast again. */
        if (icon_retry.interval_ns && now>=icon_retry.repaint_ns && now-icon_retry.repaint_ns>=ICON_RETRY_QUIET_NS) icon_retry.interval_ns=0;
        return;
    }
    if (icon_retry.interval_ns && now<icon_retry.next_ns) return;   /* icon_retry_deadline wakes the loop */
    if (!du_icons_lock_free() || !du_file_icons_lock_free()) {
        icon_retry.waits++;
        links_priority_lend();
        if (++icon_retry.streak<=ICON_RETRY_FAST && !icon_retry.interval_ns) { d->mailbox_retry=1; return; }
        icon_retry.interval_ns=!icon_retry.interval_ns ? ICON_RETRY_MIN_NS :
            icon_retry.interval_ns*2<ICON_RETRY_MAX_NS ? icon_retry.interval_ns*2 : ICON_RETRY_MAX_NS;
        icon_retry.next_ns=now+icon_retry.interval_ns;
        return;
    }
    icon_retry.owed=0; icon_retry.streak=0; icon_retry.repaints++;
    /* A repaint refused again comes back here: the next one is an interval away. */
    if (icon_retry.repaint_ns && now>=icon_retry.repaint_ns && now-icon_retry.repaint_ns<ICON_RETRY_QUIET_NS)
        icon_retry.interval_ns=!icon_retry.interval_ns ? ICON_RETRY_MIN_NS :
            icon_retry.interval_ns*2<ICON_RETRY_MAX_NS ? icon_retry.interval_ns*2 : ICON_RETRY_MAX_NS;
    icon_retry.repaint_ns=now ? now : 1; icon_retry.next_ns=now+icon_retry.interval_ns;
    d->mailbox_retry=1;
    d->sh.icon_generation=UINT32_MAX;
    desk_render_release(d);
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
}
/* fx-ptdesk: what the icon debt did since the last record, one line in a
 * performance sample that had any: probes that found a cache held (waits),
 * whole-screen repaints it made (each drops the render cache and the
 * wallpaper/icon layer, desk_render_release, so the next frame repairs the
 * whole screen from the top, compositor.c completion_repair_begin), the
 * normal step lent to the shortcut worker (links_priority_lend: it then
 * competes with the frame thread at the same priority), the debt still owed
 * and the retry interval. A lease return that is slow to repaint shows
 * whether the icon debt repainted or lent during it. */
static unsigned links_lends;   /* every lend, i386 and host */
static struct { unsigned waits, repaints, lends; } icon_retry_seen;
static int icon_retry_record_line(char *line, size_t size)
{
    unsigned waits=icon_retry.waits-icon_retry_seen.waits, repaints=icon_retry.repaints-icon_retry_seen.repaints,
             lends=links_lends-icon_retry_seen.lends;
    if (!waits && !repaints && !lends) return 0;
    icon_retry_seen.waits=icon_retry.waits; icon_retry_seen.repaints=icon_retry.repaints; icon_retry_seen.lends=links_lends;
    int n=snprintf(line,size,"[desktop] icon-retry waits=%u repaints=%u lends=%u owed=%u interval_ms=%llu\n",
        waits,repaints,lends,icon_retry.owed,(unsigned long long)(icon_retry.interval_ns/1000000ull));
    return n>0 && (size_t)n<size ? n : 0;
}
/* Completion tokens can be consumed before the worker releases its mailbox.
 * Retain explicit retry debt for that case and for contended submissions. */
static void desktop_mailbox_retries(struct desktop *d)
{
    d->mailbox_retry|=du_mailbox_take_retry(&launcher.ui_retry);
    d->mailbox_retry|=du_mailbox_take_retry(&settings_writer.ui_retry);
    d->mailbox_retry|=du_mailbox_take_retry(&wallpaper_worker.ui_retry);
    icon_retry_turn(d);
}
enum desktop_stage { STALL_IDLE, STALL_INPUT, STALL_IPC, STALL_DISPLAY,
    STALL_THEME, STALL_LAUNCH, STALL_SHELL, STALL_RENDER, STALL_REPORT,
    STALL_STARTUP };   /* fx-animfluid: main() between the watchdog's start and the first turn */
static struct {
    pthread_t thread;
    const struct desktop *desktop;
    unsigned live, stop, stage, pending, work, frame_ms, loop_ms;
    unsigned standby; /* published by the desktop thread with loop_ms */
    unsigned refused; /* desktop thread: the display refuses frames (a full-screen VM owns it) */
    unsigned refused_error; /* fx-picfreeze: errno of the last refused frame (EBUSY: another owner) */
    unsigned deferred; /* explicit EBUSY: retained damage waits for display ownership */
    const char *wait;
} desktop_watchdog;
static pthread_mutex_t watchdog_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t watchdog_changed=PTHREAD_COND_INITIALIZER;
static const char *const desktop_stages[]={"idle","input","ipc","display",
    "theme","launch","shell","render","report","startup"};
/* fx-w32first2: where the desktop thread's busy time goes. The T23 trial
 * (boot b768d41c) showed the input/compositor thread at 220-405 permille
 * of the CPU during program launches and 120-160 permille while two idle
 * Win32 dialogs were open (20 without them), with only two frames per 2 s:
 * the work is in the loop's services, not in composition, and no record
 * said which. Each desktop_wait/desktop_stage mark on the desktop thread
 * charges the time-stamp counter cycles since the previous mark to that
 * mark's name (no system call; the 2 s sample converts them to ms). The
 * sleep (STALL_IDLE until the next turn) is not charged. */
#define TURN_MARKS 48u
static struct { const char *name; uint64_t cycles; uint32_t count; } turn_marks[TURN_MARKS];
/* The desktop's main loop thread, recorded by its first turn. Not
 * _Thread_local: native CiukiOS programs have no compiler TLS (ciuki.ld). */
static pthread_t turn_thread_id;
static int turn_thread_known;
static int turn_thread(void)
{
    return __atomic_load_n(&turn_thread_known,__ATOMIC_ACQUIRE) &&
           pthread_equal(pthread_self(),turn_thread_id);
}
static const char *turn_mark_name;
static uint64_t turn_mark_at;
static uint32_t turn_count;
/* fx-deskspin: the work of the turn in progress (every mark since its
 * desktop_turn_begin) and its largest single stage. */
static uint64_t turn_busy_cycles, turn_top_cycles;
static const char *turn_top_name;
/* fx-explorerperf: a client message's handling is the "ipc-message" stage; the slow-turn record names the
 * message (header version << 8 | opcode) and its sender when that stage was the turn's largest (trial boot 96:
 * top=ipc-message top_ms=259 as Files' window first showed, 325 ms as a DOS game started from it; the record
 * did not say which message). */
static const char turn_ipc_message[]="ipc-message";
static unsigned turn_stage_kind, turn_stage_pid, turn_next_kind, turn_next_pid, turn_top_kind, turn_top_pid;
static uint64_t turn_tsc(void)
{
#if defined(__i386__) || defined(__x86_64__)
    return __builtin_ia32_rdtsc();
#else
    return 0;
#endif
}
/* fx-animsmooth: every time the desktop's loop thread reads (its frames,
 * the animation clock, the frame budgets' measurements, the records) is the
 * coarse millisecond plus the time-stamp counter since it was first seen,
 * calibrated against it (precise_clock.h); other threads (workers, the
 * watchdog) keep the coarse clock, whose state they do not share. */
static struct desk_precise_clock precise_clock;
static uint64_t monotonic(void)
{
    uint64_t coarse=coarse_monotonic();
    if (!turn_thread()) return coarse;
    return desk_precise_now(&precise_clock,coarse,turn_tsc());
}
/* The calibrated rate (MHz, 0: not yet) for the animate record. */
unsigned desk_clock_mhz(void)
{
    return precise_clock.scale ? (unsigned)((1000ull<<32)/precise_clock.scale) : 0u;
}
/* fx-restoreframe item 1: the loop's stages and its sleep while a
 * restore-frame record is collected (compositor.c restore_record), in the
 * same time-stamp counter cycles; desk_restore_outside_line converts them. */
#define RESTORE_MARKS 16u
static struct { const char *name; uint64_t cycles; } restore_marks[RESTORE_MARKS];
static uint64_t restore_sleep_cycles;
static int restore_collect;
static void restore_mark(const char *name, uint64_t cycles)
{
    unsigned i=0;
    while (i<RESTORE_MARKS && restore_marks[i].name && restore_marks[i].name!=name) i++;
    if (i==RESTORE_MARKS) return;
    restore_marks[i].name=name; restore_marks[i].cycles+=cycles;
}
static void turn_mark(const char *name)
{
    if (!turn_thread()) return;
    uint64_t now=turn_tsc();
    if (restore_collect) {
        if (turn_mark_name) restore_mark(turn_mark_name,now-turn_mark_at);
        else if (turn_mark_at && now>turn_mark_at) restore_sleep_cycles+=now-turn_mark_at;
    }
    if (turn_mark_name) {
        unsigned i=0;
        while (i<TURN_MARKS && turn_marks[i].name && turn_marks[i].name!=turn_mark_name) i++;
        if (i<TURN_MARKS) {
            turn_marks[i].name=turn_mark_name;
            turn_marks[i].cycles+=now-turn_mark_at; turn_marks[i].count++;
        }
        uint64_t spent=now-turn_mark_at;
        turn_busy_cycles+=spent;
        if (spent>turn_top_cycles) { turn_top_cycles=spent; turn_top_name=turn_mark_name; turn_top_kind=turn_stage_kind; turn_top_pid=turn_stage_pid; }
    }
    turn_mark_name=name; turn_mark_at=now;
    turn_stage_kind=name==turn_ipc_message ? turn_next_kind : 0u; turn_stage_pid=name==turn_ipc_message ? turn_next_pid : 0u;
}
/* fx-deskspin: a single loop turn that worked TURN_SLOW_MS or more could
 * neither draw a frame nor read input meanwhile; it says what it was busy
 * with (its largest stage), so a desktop that stops repainting explains
 * itself. The 2 s turn-cost record sums turns and cannot tell one long turn
 * from many short ones. The first 4 of a session, then one per 10 s (with
 * the turns not recorded since). */
#define TURN_SLOW_MS 250u
static unsigned turn_slow_records, turn_slow_skipped;
static uint64_t turn_slow_ns;
static int turn_slow_line(char *line,size_t size,uint64_t now_ns,unsigned mhz)
{
    uint64_t busy=turn_busy_cycles,top=turn_top_cycles; const char *name=turn_top_name;
    unsigned kind=turn_top_kind,pid=turn_top_pid;
    turn_busy_cycles=turn_top_cycles=0; turn_top_name=NULL; turn_top_kind=turn_top_pid=0;
    if (!mhz || busy/((uint64_t)mhz*1000ull)<TURN_SLOW_MS) return 0;
    if (turn_slow_records>=4 && turn_slow_ns && now_ns-turn_slow_ns<10000000000ull) { turn_slow_skipped++; return 0; }
    turn_slow_records++; turn_slow_ns=now_ns ? now_ns : 1;
    int n=snprintf(line,size,"[desktop] slow-turn ms=%llu top=%s top_ms=%llu skipped=%u message=0x%04x pid=%u\n",
                   (unsigned long long)(busy/((uint64_t)mhz*1000ull)),name ? name : "-",
                   (unsigned long long)(top/((uint64_t)mhz*1000ull)),turn_slow_skipped,kind,pid);
    turn_slow_skipped=0;
    return n>0 && (size_t)n<size ? n : 0;
}
static void desktop_wait(const char *name)
{ __atomic_store_n(&desktop_watchdog.wait,name,__ATOMIC_RELEASE); turn_mark(name); }
/* fx-scperf round 3 (lead decision 1): while a program holds the screen
 * (v3_lease_state 1) the desktop composes nothing (redraw_frame keeps the
 * damage for the lease's end) and, with the kernel routing the mouse to the
 * program, wakes only for keys, client messages and its deadlines. Windows
 * 98's shell does no work behind an exclusive full-screen program: USER
 * delivers the input from its raw input thread and GDI draws nothing on
 * the screen DirectDraw owns. Such a turn therefore skips the frame stage
 * and receives only from the clients its last poll found readable (or not
 * proven empty: desk_receive_skip); hot keys (Ctrl+Alt+Del in the kernel,
 * Alt+Tab, the Windows key) keep the input stage. rx_polled: the last poll
 * found the client's channel (rx_polled_fd) without input or hang-up;
 * rx_polled_ns: the time before that poll; valid only for the turn right
 * after a completed poll. */
static uint8_t rx_polled[DESK_CLIENTS];
static int rx_polled_fd[DESK_CLIENTS];
static int rx_polled_valid;
static uint64_t rx_polled_ns, lease_turn_start;
static int desktop_receive(int fd,struct ciuki_message *m,uint32_t flags)
{
    desktop_wait("ipc-recv");
    int r=ciuki_channel_recv(fd,m,flags);
    if (r==1) {
        turn_next_kind=m->length>=2 ? (unsigned)m->data[0]<<8 | m->data[1] : 0u; turn_next_pid=(unsigned)m->sender_pid;
        desktop_wait(turn_ipc_message);
    }
    /* fx-turncost: a read that found nothing ends the transport's turn;
     * its replies are sent then (desk_receive_turn's desk_flush). The T23
     * record charged that send, and the rest of the client loop, to the
     * receive itself (upd12t: ipc-recv=186ms/431). */
    else desktop_wait("ipc-flush");
    return r;
}
static void desktop_stage(unsigned stage)
{
    desktop_wait(stage<sizeof(desktop_stages)/sizeof(*desktop_stages) ? desktop_stages[stage] : "unknown");
    if (stage==STALL_IDLE) turn_mark_name=NULL;   /* the sleep is not busy time */
    unsigned previous=__atomic_exchange_n(&desktop_watchdog.stage,stage,__ATOMIC_ACQ_REL);
    if (previous==STALL_IDLE && stage!=STALL_IDLE && desktop_watchdog.live) {
        /* The observer also has a timed wait. A missed signal may delay a
         * diagnostic, but must never delay the desktop itself. */
        pthread_cond_signal(&watchdog_changed);
    }
}
static uint32_t desktop_watchdog_now(void)
{
    const struct desktop *d=desktop_watchdog.desktop;
    return (uint32_t)((d && d->time_ns ? d->time_ns() : monotonic())/1000000ull);
}
static void desktop_input_pending(void)
{
    /* First input after idle owes a new frame, not the entire idle period.
     * Stamp before publishing debt; repeated input must not renew its age. */
    if (!__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&desktop_watchdog.work,__ATOMIC_ACQUIRE))
        __atomic_store_n(&desktop_watchdog.frame_ms,desktop_watchdog_now(),__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.pending,1,__ATOMIC_RELEASE);
}
/* The loop stamp before each sleep, with whether that sleep may be
 * unbounded (a power state); both read by the observer thread. */
static void desktop_watchdog_loop(uint64_t now_ns,int standby)
{
    __atomic_store_n(&desktop_watchdog.standby,standby ? 1u : 0u,__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.loop_ms,(uint32_t)(now_ns/1000000ull),__ATOMIC_RELEASE);
}
/* fx-accellost: a turn stamps its own start before leaving the idle stage.
 * With only the pre-sleep stamp, the first blocking call after a one-second
 * idle sleep already looked 500 ms old: T23 74f361b1 recorded 5,186 shell
 * "stalls" with no input or work pending and the CPU 77 % idle. */
static void desktop_turn_begin(uint64_t now_ns)
{
    if (!__atomic_load_n(&turn_thread_known,__ATOMIC_ACQUIRE)) {
        turn_thread_id=pthread_self();
        __atomic_store_n(&turn_thread_known,1,__ATOMIC_RELEASE);
    }
    { char line[160]; int n=turn_slow_line(line,sizeof(line),now_ns,desk_clock_mhz());
      if (n) (void)write(STDERR_FILENO,line,(size_t)n); }
    turn_count++;
    __atomic_store_n(&desktop_watchdog.loop_ms,(uint32_t)(now_ns/1000000ull),__ATOMIC_RELEASE);
    desktop_stage(STALL_SHELL);
}
/* Publish only from the desktop thread; the observer never traverses its
 * mutable damage lists or clients. Refresh before potentially slow stages
 * as well as after rendering so newly owed work is visible immediately. */
static void desktop_watchdog_work(const struct desktop *d)
{
    /* A worker loading settings/wallpaper does not prevent the current
     * desktop from being up to date. Its published result creates damage.
     * fx-turncost: under a lease the answer is 0 (below), so the client
     * table is not scanned: six 320-slot scans a turn (5.5 KB a slot), at
     * 110-170 lease turns a second in T23 upd12t. */
    unsigned work=0;
    if (d->v3_lease_state!=1) {
        work=d->damage.count || d->move_damage.count || d->present_damage.count || d->cursor_dirty;
        for (unsigned i=0;i<DESK_CLIENTS && !work;i++) {
            const struct desk_client *c=&d->clients[i];
            work=c->channel>=0 && (c->gl_present_request || c->gfx_pending ||
                (c->awaiting_frame && !c->launch_feedback_remote) || c->launch_frame_pending);
        }
    }
    /* fx-animfluid: while a program holds the full-screen present lease the
     * desktop composes nothing by design and keeps its damage for the lease's
     * return (desk_redraw returns 0 with the damage retained; the loop turns
     * every DESK_LEASE_TURN_NS), as Windows 98's GDI draws nothing under an
     * exclusive DirectDraw owner. That retained damage is no frame debt: the
     * T23 trial d44cde08 (boot 47) logged 41 of its 43 "stall stage=idle
     * work_pending=1" records during Worms Armageddon's lease. */
    if ((d->v3_lease_state==1 && !d->v3_lease_composed)) work=0;
    if (work && !__atomic_load_n(&desktop_watchdog.work,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE))
        __atomic_store_n(&desktop_watchdog.frame_ms,desktop_watchdog_now(),__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.work,work,__ATOMIC_RELEASE);
}
static void desktop_watchdog_resume(void)
{
    if (__atomic_load_n(&desktop_watchdog.deferred,__ATOMIC_ACQUIRE)) {
        __atomic_store_n(&desktop_watchdog.frame_ms,desktop_watchdog_now(),__ATOMIC_RELEASE);
        __atomic_store_n(&desktop_watchdog.deferred,0,__ATOMIC_RELEASE);
    }
}
static void desktop_watchdog_render(int ready)
{
    /* Ownership retries retain damage on the desktop's background share.
     * Observe a resumed attempt from its start, including a blocked renderer.
     * EIO/EAGAIN never get this exemption. */
    if (ready) desktop_watchdog_resume();
    desktop_stage(STALL_RENDER);
}
static int desktop_stall_record(uint32_t now,char *line,size_t size)
{
    uint32_t frame=__atomic_load_n(&desktop_watchdog.frame_ms,__ATOMIC_ACQUIRE);
    unsigned pending=__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE);
    unsigned work=__atomic_load_n(&desktop_watchdog.work,__ATOMIC_ACQUIRE);
    uint32_t loop=__atomic_load_n(&desktop_watchdog.loop_ms,__ATOMIC_ACQUIRE);
    unsigned stage=__atomic_load_n(&desktop_watchdog.stage,__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&desktop_watchdog.deferred,__ATOMIC_ACQUIRE)) return 0;
    /* Power states sleep until input; the flag is the desktop thread's own
     * publication (never its power structure, which that thread rewrites). */
    if (stage==STALL_IDLE && __atomic_load_n(&desktop_watchdog.standby,__ATOMIC_ACQUIRE)) return 0;
    /* Heartbeat age alone is not frame debt: an idle desktop owes no frame. */
    if ((int32_t)(now-frame)<=500 || (!pending && !work)) return 0;
    const char *wait=__atomic_load_n(&desktop_watchdog.wait,__ATOMIC_ACQUIRE);
    const char *wall="idle", *settings="idle", *wall_wait="idle";
    if (wallpaper_worker_started) {
        wall_wait=__atomic_load_n(&wallpaper_worker.activity,__ATOMIC_ACQUIRE);
        if (pthread_mutex_trylock(&wallpaper_worker.lock)) wall="wallpaper-lock";
        else {
            if (wallpaper_worker.ready) wall="wallpaper-ready";
            else if (wallpaper_worker.busy || wallpaper_worker.pending) wall="wallpaper";
            pthread_mutex_unlock(&wallpaper_worker.lock);
        }
    }
    if (settings_writer_started) {
        if (pthread_mutex_trylock(&settings_writer.lock)) settings="settings-lock";
        else {
            if (settings_writer.activity==5 || settings_writer.aux_pending) settings="input-settings";
            else if (settings_writer.activity==3 || settings_writer.job_pending) settings="mixer";
            else if (settings_writer.activity==2 || settings_writer.read_pending) settings="settings-read";
            else if (settings_writer.activity==4 || settings_writer.stage_pending || settings_writer.log_pending) settings="settings-log";
            else if (settings_writer.busy || settings_writer.pending) settings="settings-write";
            pthread_mutex_unlock(&settings_writer.lock);
        }
    }
    if (pending!=__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE) ||
        work!=__atomic_load_n(&desktop_watchdog.work,__ATOMIC_ACQUIRE) ||
        frame!=__atomic_load_n(&desktop_watchdog.frame_ms,__ATOMIC_ACQUIRE) ||
        loop!=__atomic_load_n(&desktop_watchdog.loop_ms,__ATOMIC_ACQUIRE) ||
        wait!=__atomic_load_n(&desktop_watchdog.wait,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&desktop_watchdog.deferred,__ATOMIC_ACQUIRE)) return 0;
    /* fx-t26 review: img26 recorded all its desktop stalls while a
     * full-screen DOS VM owned the adapter. The desktop was not on screen
     * and ran on its background share; the record says so explicitly. */
    unsigned refused=__atomic_load_n(&desktop_watchdog.refused,__ATOMIC_ACQUIRE);
    /* fx-picfreeze: which refusal (EBUSY: another owner; anything else is
     * the display watchdog's, desk_display_watchdog); display=refused stays
     * the record's last field (areatest model.c, mailbox_latency_test.h). */
    char refusal[40]="";
    if (refused) snprintf(refusal,sizeof(refusal)," display_error=%u display=refused",__atomic_load_n(&desktop_watchdog.refused_error,__ATOMIC_ACQUIRE));
    int n=snprintf(line,size,"[desktop] stall stage=%s worker=%s/%s no_frame_ms=%u input_pending=%u work_pending=%u wait=%s wallpaper_wait=%s autoplay_wait=%s folder_wait=%s%s\n",
        stage<sizeof(desktop_stages)/sizeof(*desktop_stages) ? desktop_stages[stage] : "unknown",
        wall,settings,now-frame,pending,work,wait ? wait : "unknown",wall_wait ? wall_wait : "starting",desk_autoplay_activity(desktop_watchdog.desktop),desk_folder_activity(desktop_watchdog.desktop),
        refusal);
    return n>0 && (size_t)n<size ? n : 0;
}
static void *desktop_watchdog_run(void *unused)
{
    desk_worker_role("watchdog");
    (void)unused; uint32_t reported=0;
    while (!__atomic_load_n(&desktop_watchdog.stop,__ATOMIC_ACQUIRE)) {
        uint32_t now=(uint32_t)(monotonic()/1000000ull);
        char line[320]; int n;
        if((n=desk_v3_restore_watchdog((struct desktop *)desktop_watchdog.desktop,now,line,sizeof(line)))>0) {
#ifdef __i386__
            if(line[n-1]=='\n')--n;
            (void)ciuki_raw_debug_write(CU_PTR(line),(uint32_t)n,0,0,0,0);
#else
            (void)write(STDERR_FILENO,line,(size_t)n);
#endif
        }
        if (now-reported>=500 && (n=desktop_stall_record(now,line,sizeof(line)))>0) {
            /* Native diagnostic call 2 bypasses both FILE and VFS locks and
             * feeds the kernel console/serial/disk bootlog directly. */
#ifdef __i386__
            if (line[n-1]=='\n') --n;
            (void)ciuki_raw_debug_write(CU_PTR(line),(uint32_t)n,0,0,0,0);
#else
            (void)write(STDERR_FILENO,line,(size_t)n);
#endif
            reported=now;
        }
        pthread_mutex_lock(&watchdog_lock);
        /* Active work keeps the 100 ms diagnostic deadline; an input or
         * service turn wakes this condition. T23 trial 2ca3b0b6: idle is
         * sampled once a second (it was not sampled at all, so a loop stuck
         * at the turn's end left no record). */
        const struct desktop *d=desktop_watchdog.desktop;
        int idle=__atomic_load_n(&desktop_watchdog.stage,__ATOMIC_ACQUIRE)==STALL_IDLE &&
            !__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&desktop_watchdog.work,__ATOMIC_ACQUIRE) &&
            (!d || !__atomic_load_n(&d->v3_restore_watchdog_pending,__ATOMIC_ACQUIRE));
        struct timespec until;clock_gettime(CLOCK_REALTIME,&until);
        if (idle) until.tv_sec++;
        else { until.tv_nsec+=100000000; if(until.tv_nsec>=1000000000){until.tv_sec++;until.tv_nsec-=1000000000;} }
        pthread_cond_timedwait(&watchdog_changed,&watchdog_lock,&until);
        pthread_mutex_unlock(&watchdog_lock);
    }
    return NULL;
}
/* fx-animfluid: which start step the desktop thread is in (the watchdog's
 * "wait=" while stage=startup), and one record of what the start cost
 * between the process entry and the first turn. */
static void desktop_startup_wait(const char *step)
{
    if (__atomic_load_n(&desktop_watchdog.stage,__ATOMIC_ACQUIRE)==STALL_STARTUP)
        __atomic_store_n(&desktop_watchdog.wait,step,__ATOMIC_RELEASE);
}
static int desk_startup_line(char *line,size_t size,uint64_t entry,const uint64_t step[5])
{
    int n=snprintf(line,size,"[desktop] startup entry_ms=%llu shell_ms=%llu services_ms=%llu display_ms=%llu recovery_ms=%llu total_ms=%llu\n",
        (unsigned long long)((step[0]-entry)/1000000ull),(unsigned long long)((step[1]-step[0])/1000000ull),
        (unsigned long long)((step[2]-step[1])/1000000ull),(unsigned long long)((step[3]-step[2])/1000000ull),
        (unsigned long long)((step[4]-step[3])/1000000ull),(unsigned long long)((step[4]-entry)/1000000ull));
    return n>0 && (size_t)n<size ? n : 0;
}
static void startup_record(const uint64_t step[5])
{
    char line[200]; int n=desk_startup_line(line,sizeof(line),startup_begin,step);
    if (n) (void)write(STDERR_FILENO,line,(size_t)n);
}
static void desktop_watchdog_arm(struct desktop *d)
{
    desktop_watchdog.desktop=d;
    /* fx-animfluid: the desktop thread is not idle before its first turn; it
     * is starting. A start that blocks while the first frame is owed (the
     * wallpaper request, wallpaper_load) is reported as "stage=startup
     * wait=<step>": the trial machine's boot 47 recorded such a block (the
     * Registry Checker request, 1005 ms) as "stage=idle wait=unknown", the
     * words of an idle desktop that owed nothing. */
    __atomic_store_n(&desktop_watchdog.stage,(unsigned)STALL_STARTUP,__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.wait,"startup",__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.frame_ms,(uint32_t)(monotonic()/1000000ull),__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.loop_ms,(uint32_t)(monotonic()/1000000ull),__ATOMIC_RELEASE);
}
/* The observer thread; the stage it reports is whatever was set before (main()
 * arms the startup stage first, desktop_watchdog_arm). */
static void desktop_watchdog_start(struct desktop *d)
{
    desktop_watchdog.desktop=d;
    __atomic_store_n(&desktop_watchdog.frame_ms,(uint32_t)(monotonic()/1000000ull),__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.loop_ms,(uint32_t)(monotonic()/1000000ull),__ATOMIC_RELEASE);
    int error=pthread_create(&desktop_watchdog.thread,NULL,desktop_watchdog_run,NULL);
    if (error) { desk_shell_notify_error(d,_("Desktop watchdog unavailable"),error); return; }
    desktop_watchdog.live=1; d->input_pending=desktop_input_pending;
}
/* result: desk_redraw's value, or -1 with errno 0 when no frame was due.
 * f2-95: a frame is the desktop catching up with its input, whether it
 * wrote scanout rows, only moved the hardware cursor or found nothing left
 * to draw (an EBUSY display belongs to its owner). The T23 trial a4d9454e
 * logged `stall stage=idle ... input_pending=1 wait=idle` 19 times while the
 * pointer moved only the hardware cursor: those frames write no row, so the
 * stamp kept the last row write and the observer reported a stall that was
 * none. An up-to-date desktop also renews the stamp, so a later blocked
 * loop reports the time since it was last current. */
static void desktop_watchdog_frame(struct desktop *d,uint64_t before,int result)
{
    (void)before;
    int error=errno;
    desktop_watchdog_work(d);
    __atomic_store_n(&desktop_watchdog.refused,desk_display_refused(d) ? 1u : 0u,__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.refused_error,(unsigned)d->frame_error,__ATOMIC_RELEASE);
    /* result=-1, errno=0 means the frame was not due. Preserve ownership
     * deferral across these normal service turns. */
    if (!result || error)
        __atomic_store_n(&desktop_watchdog.deferred,result && error==EBUSY ? 1u : 0u,__ATOMIC_RELEASE);
    int outstanding=d->damage.count || d->move_damage.count || d->present_damage.count || d->cursor_dirty;
    if (!result || error==EBUSY || !outstanding) {
        /* Acknowledge completion, not the start of a potentially slow turn. */
        __atomic_store_n(&desktop_watchdog.frame_ms,desktop_watchdog_now(),__ATOMIC_RELEASE);
        __atomic_store_n(&desktop_watchdog.pending,0,__ATOMIC_RELEASE);
    }
    errno=error;
}
static void startup_flush(void)
{
    if (!verbose_boot || !settings_writer_started) return;
    for (unsigned i=0;i<CFG_STARTUP_STAGES;i++) {
        uint32_t value=__atomic_load_n(&startup_us[i],__ATOMIC_ACQUIRE);
        if (value && !(startup_sent&(1u<<i))) {
            if (!cfg_writer_stage(&settings_writer,i,(uint64_t)value-1,!!(__atomic_load_n(&startup_cached,__ATOMIC_RELAXED)&(1u<<i))))
                startup_sent|=1u<<i;
        }
    }
}
static int desktop_touchpad_query(struct desktop *d, struct ciuki_touchpad_settings *s)
{
    return ciuki_devctl(d->input,INPUT_TOUCHPAD_GET,s,sizeof(*s)) ? -errno : 0;
}
static int desktop_joystick_control(struct desktop *d, struct ciuki_joystick_control *c)
{
#ifdef __i386__
    if (d->input<0) return -ENODEV;
    return ciuki_devctl(d->input,INPUT_JOY_CONTROL,c,sizeof(*c)) ? -errno : 0;
#else
    (void)d; (void)c; return -ENODEV;
#endif
}
static uint32_t mixer_serial;
static int32_t last_ec_preference=-1;
/* fx-9b: a volume-key (EC) master the kernel applied but did not save is
 * persisted by this normal-priority writer once it has been unchanged for
 * MASTER_QUIET_NS (a burst of presses spans several 2 s EC polls), and
 * before a shutdown; one registry write per burst. */
#define MASTER_QUIET_NS 3000000000ull
static int32_t ec_candidate=-1;
/* fx-26: mixer change readiness, see mixer_poll (-1 unknown, 1 on, 0 off). */
static int mixer_events=-1;
static uint64_t ec_candidate_ns;
static struct ciuki_mixer_master ec_candidate_master;
static int master_candidate_save(int fd);
#include "mixer_job.h"
#include "mixer_worker.h"
#ifdef __i386__
#include <ciuki/audio.h>
#endif
static int mixer_apply(struct desktop *d, uint32_t left, uint32_t right, uint32_t mute)
{
    if (d->mixer_reply_active) return -EBUSY;
    if (d->power.state) return -EBUSY;
    if (d->mixer_fd<0) return -ENODEV;
    if (!settings_writer_started) return -EIO;
    struct mixer_job job=mixer_pending;
    job.fd=d->mixer_fd; job.mask|=1; job.save_only&=~1u;
    job.master=(struct ciuki_mixer_master){.version=1,.size=sizeof(job.master),.left=left,.right=right,.mute=mute};
    return mixer_submit(&job);
}
static int mixer_line_apply(struct desktop *d,const struct ciuki_mixer_line *line)
{
    if (d->mixer_reply_active) return -EBUSY;
    if (d->power.state) return -EBUSY;
    int fd=d->mixer_fd>=0 ? d->mixer_fd : line->recording ? d->mixer_observer_fd : -1;
    if (fd<0 || !settings_writer_started) return -ENODEV;
    struct mixer_job job=mixer_pending; job.fd=fd;
    int error=mixer_pack_line(&job,line); if (error) return error;
    return mixer_submit(&job);
}
/* ---- desktop shell services: the file and kernel side of shell.c ---- */
/* sec-k08 (lead decision U4-6): a LOGON session's power-button and lid
 * actions are the machine's (power_policy.h PP_MACHINE_FILE, sealed and
 * written through the SYSTEM setting service); a missing or damaged file
 * keeps the defaults, never the user's own lines. 127 bytes, read when
 * the settings are (re)loaded. The interim desktop keeps desktop.cfg's. */
static void power_machine_load(struct desktop *d)
{
    d->sh.power_machine_set=d->logon_session;
    pp_machine_defaults(&d->sh.power_machine);
    if (!d->logon_session) return;
    char text[PP_MACHINE_MAX+1]; size_t n=0;
    if (!cfg_read_at(PP_MACHINE_FILE,text,sizeof(text),&n) && pp_machine_parse(&d->sh.power_machine,text,n))
        pp_machine_defaults(&d->sh.power_machine);
}
/* fx-sshfix round 3 (lead decision 3): "Enable hibernation" became a
 * machine setting (power.cfg power_hibernate=). A power.cfg written before
 * has no such line, or there is none yet: the first administrator's LOGON
 * session migrates its own desktop.cfg value once, through the SYSTEM
 * setting service (administrators only, the kernel checks again); until
 * then every session keeps its own value. A damaged file is left as it is
 * (its defaults apply, as before). Worker thread (storage_reads.inc):
 * 1 written, 0 nothing to do, or -errno (EPERM: not an administrator). */
static int power_machine_migrate(int own_hibernate)
{
#ifdef __i386__
    char text[PP_MACHINE_MAX+1]; size_t n=0; struct pp_machine m;
    int e=cfg_read_at(PP_MACHINE_FILE,text,sizeof(text),&n);
    if (e && e!=ENOENT) return -e;
    if (e) n=0;
    if (pp_machine_parse(&m,text,n) || m.hibernate_set) return 0;
    struct ciuki_credential c; memset(&c,0,sizeof(c));
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_QUERY_SELF};
    if (lgn_client_ciuki.security(lgn_client_ciuki.ctx,&a,NULL,0,&c,sizeof(c))) return -EIO;
    int admin=0;
    for (unsigned i=0;i<c.group_count && i<8;i++) if (c.groups[i]==CIUKI_GID_ADMINISTRATORS) admin=c.uid!=CIUKI_UID_SYSTEM;
    if (!admin) return -EPERM;
    struct pp_config own; memset(&own,0,sizeof(own)); own.hibernate=own_hibernate;
    (void)pp_machine_migrate(&m,&own);
    n=pp_machine_format(&m,text,sizeof(text));
    if (!n) return -EOVERFLOW;
    if (ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_POWER,text,n)) return errno ? -errno : -EIO;
    return 1;
#else
    (void)own_hibernate; return -ENOSYS;
#endif
}
#include "storage_reads.inc"
/* ---- fx-xprocwin round 3: HKCU\Control Panel\Desktop foreground values ----
 * foreground_settings.h. At logon (settings_load) the user's hive is read
 * once the Win32 service answers: a value there is the user's, as Windows
 * reads it at logon, and desktop.cfg follows it; a value only desktop.cfg
 * has (saved before round 3) is written to the hive. SPIF_UPDATEINIFILE marks
 * the changed value (client.c DESK_FG_SET_TIMEOUT/_FLASH) and this job
 * writes it. One job at a time, never on the frame thread; a registry that
 * cannot be reached yet is tried again every two seconds, at most 30 times
 * for the logon read. */
#include "foreground_settings.h"
_Static_assert(DESK_FG_REG_TIMEOUT==DESK_FG_REGISTRY_HAS_TIMEOUT && DESK_FG_REG_FLASH==DESK_FG_REGISTRY_HAS_FLASH,
               "one bit per foreground value");   /* l10n-ignore: build check */
extern uint32_t desk_w32_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *) __attribute__((weak));
static struct {
    struct cp_job job;
    int logon, read_error, write_error;
    unsigned mask, attempts;
    struct desk_fg_registry values, found;
    uint64_t retry_ns;
} fg_registry;
static void fg_registry_work(void *unused)
{
    (void)unused; desk_worker_role("foreground-registry");
    fg_registry.read_error=fg_registry.logon ? desk_fg_registry_read(desk_w32_exchange,&fg_registry.found) : 0;
    fg_registry.write_error=fg_registry.mask ? desk_fg_registry_write(desk_w32_exchange,&fg_registry.values,fg_registry.mask) : 0;
}
static void fg_registry_service(struct desktop *d)
{
    struct desk_fg *f=&d->fg;
    if (cp_job_ready(&fg_registry.job)) {
        cp_job_finish(&fg_registry.job);
        if (fg_registry.write_error) {
            f->registry_dirty|=fg_registry.mask;   /* written again with the next attempt */
            fprintf(stderr,"[desktop] foreground registry write mask=%u error=%d\n",fg_registry.mask,fg_registry.write_error);
        }
        if (fg_registry.logon) {
            int unreachable=fg_registry.read_error==-EPIPE || fg_registry.read_error==-ENOSYS;
            if (!fg_registry.read_error) {
                const struct desk_fg_registry *v=&fg_registry.found;
                f->registry_logon=0;
                /* A value set meanwhile (SPIF_UPDATEINIFILE, still dirty) wins. */
                if ((v->present&DESK_FG_REGISTRY_HAS_TIMEOUT) && !(f->registry_dirty&DESK_FG_REG_TIMEOUT)) {
                    f->timeout_ms=v->timeout_ms;
                    if (!d->sh.cfg.foreground_lock_set || d->sh.cfg.foreground_lock_timeout!=(int)v->timeout_ms) {
                        d->sh.cfg.foreground_lock_set=1; d->sh.cfg.foreground_lock_timeout=(int)v->timeout_ms; d->sh.want_save=1;
                    }
                } else if (d->sh.cfg.foreground_lock_set && !(v->present&DESK_FG_REGISTRY_HAS_TIMEOUT)) f->registry_dirty|=DESK_FG_REG_TIMEOUT;
                if ((v->present&DESK_FG_REGISTRY_HAS_FLASH) && !(f->registry_dirty&DESK_FG_REG_FLASH)) {
                    f->flash_count=v->flash_count;
                    if (!d->sh.cfg.foreground_flash_set || d->sh.cfg.foreground_flash_count!=(int)v->flash_count) {
                        d->sh.cfg.foreground_flash_set=1; d->sh.cfg.foreground_flash_count=(int)v->flash_count; d->sh.want_save=1;
                    }
                } else if (d->sh.cfg.foreground_flash_set && !(v->present&DESK_FG_REGISTRY_HAS_FLASH)) f->registry_dirty|=DESK_FG_REG_FLASH;
            } else if (!unreachable || fg_registry.attempts>=30) {
                f->registry_logon=0;
                fprintf(stderr,"[desktop] foreground registry read error=%d attempts=%u\n",fg_registry.read_error,fg_registry.attempts);
            }
        }
        if (fg_registry.read_error || fg_registry.write_error) fg_registry.retry_ns=d->now_ns+2000000000ull;
    }
    if (fg_registry.job.started || !desk_w32_exchange || !d->shell || d->sh.gate || d->power.state) return;
    if (!f->registry_logon && !f->registry_dirty) return;
    if (fg_registry.retry_ns && d->now_ns<fg_registry.retry_ns) return;
    fg_registry.retry_ns=0;
    fg_registry.logon=f->registry_logon;
    fg_registry.attempts=fg_registry.logon ? fg_registry.attempts+1 : 0;
    fg_registry.mask=f->registry_logon ? 0 : f->registry_dirty;   /* the logon read first: it may change what to write */
    fg_registry.values=(struct desk_fg_registry){.timeout_ms=f->timeout_ms,.flash_count=f->flash_count};
    if (cp_job_start(&fg_registry.job,fg_registry_work,NULL,d->wake,d->wake_ctx)) { fg_registry.retry_ns=d->now_ns+2000000000ull; return; }
    f->registry_dirty&=~fg_registry.mask;
}
#include "mouse_registry.inc"
#include "endtask_registry.inc"   /* fx-endsession round 2: AutoEndTasks, HungAppTimeout, WaitToKillAppTimeout */
static void settings_save_failed(struct desktop *d,int error);
static void settings_load(struct desktop *d)
{
    /* The committed LOGON session uses this startup path too, not only the
     * older in-desktop user switch. Share its machine/default inheritance. */
    int error=-users_settings_load(&user_worker,&d->sh.profile);
    if(!error && !user_worker.settings_present && settings_snapshot_loaded)error=ENOENT;
    if (error) {
        settings_snapshot_error=error;
        snprintf(d->notice,sizeof(d->notice),"%s",_("Settings could not be read; saved preferences have been kept."));
        if (error==EISDIR) settings_save_failed(d,error);
        mouse_registry_logon(d); /* HKCU remains authoritative when desktop.cfg cannot be read. */
        endtask_registry_logon(d);
        return;
    }
    settings_snapshot_error=0;
    if (user_worker.settings_present) settings_snapshot_loaded=1;
    cfg_save_memo_forget(&settings_memo);   /* fx-duke3dperf round 3: a new session's file */
    d->sh.cfg=user_worker.settings;
    d->input_volatile_mask=0; /* a new session replaces the input configuration */
    desk_spi_durable_end(d);   /* fx-xprocwin round 5: a new session has no session-only SPI write */
    /* fx-xprocwin round 2: the saved foreground lock settings, else the Windows defaults. */
    d->fg.timeout_ms=d->sh.cfg.foreground_lock_set ? (uint32_t)d->sh.cfg.foreground_lock_timeout : DESK_FG_LOCK_TIMEOUT_MS;
    d->fg.flash_count=d->sh.cfg.foreground_flash_set ? (uint32_t)d->sh.cfg.foreground_flash_count : DESK_NOTICE_FLASH_COUNT;
    /* fx-xprocwin round 3: the user's HKCU\Control Panel\Desktop values follow (fg_registry_service). */
    mouse_registry_logon(d);
    endtask_registry_logon(d);   /* fx-endsession round 2 */
    d->fg.registry_logon=1; d->fg.registry_dirty=0; fg_registry.attempts=0; fg_registry.retry_ns=0;
    desk_syscolors_end(d);   /* fx-sshchk round 8: SetSysColors lasts one session (Microsoft Learn) */
    int rejected=user_worker.settings_rejected;
    if (rejected) snprintf(d->notice,sizeof(d->notice),P_("desktop.cfg: %d line(s) ignored","desktop.cfg: %d line(s) ignored",rejected),rejected);
    (void)pp_load(&d->sh.power_cfg,d->sh.cfg.extra);   /* G11: the power_* lines */
    d->sh.power_own_hibernate=d->sh.power_cfg.hibernate;   /* fx-sshfix round 3 */
    power_machine_load(d); if (d->sh.power_machine_set) pp_machine_apply(&d->sh.power_cfg,&d->sh.power_machine);   /* sec-k08 */
    /* fx-sshfix round 3: power.cfg without power_hibernate: the worker
     * migrates this administrator's value (storage_reads.inc); the job
     * starts with the frame loop's first shell_reads_service. */
    if (d->sh.power_machine_set && !d->sh.power_machine.hibernate_set) shell_reads_request(SHELL_READ_POWER);
    d->sh.power_meter_hidden=!d->sh.power_cfg.show_meter;
    desk_shell_pccard_config(d);   /* fx-cardbus: the pccard_* lines */
    d->sh.power_disk_sent=CIUKI_POWER_UNKNOWN;   /* the first poll programs the drive timer, Never included */

}
static int (*audio_shutdown_wait)(struct desktop *);
static int theme_poll_async(struct desktop *d,uint64_t now)
{
    static uint64_t next;
    static char text[CFG_TEXT_MAX]; size_t n; int error;
    if (!settings_writer_started || settings_reload_pending) return 0;
    if (d->theme_reread && !theme_read_pending) { next=0; d->theme_reread=0; }   /* fx-sshchk round 7: a Win32 broadcast */
    /* fx-t26 review: no background settings poll while a full-screen VM
     * owns the display; display_poll ends the refusal when it returns. */
    if (!theme_read_pending && now>=next && !desk_display_refused(d) && !cfg_writer_read(&settings_writer)) {
        theme_read_pending=1; next=now+2000000000ull;
    }
    if (!cfg_writer_read_result(&settings_writer,text,&n,&error)) return 0;
    theme_read_pending=0;
    if (error) return 0; /* polling must never replace a durable theme with defaults */
    cfg_save_memo_read(&settings_memo,text,n);   /* fx-duke3dperf round 3: another writer's text forgets ours */
    static struct ciuki_settings incoming;
    cfg_defaults(&incoming);
    if(!error) (void)cfg_parse(&incoming,text,n);
    /* fx-xprocwin round 5: a program's session-only SystemParametersInfo write is not in the file; compare
     * with the record the file should hold, and a different one (another writer) ends the session's. */
    static struct appearance durable; int durable_set; uint32_t durable_colour;
    desk_spi_durable_view(d,&durable,&durable_set,&durable_colour);
    int changed=strcmp(d->sh.cfg.theme,incoming.theme) || d->sh.cfg.document_icon!=incoming.document_icon || d->sh.cfg.recycle_icon!=incoming.recycle_icon || d->sh.cfg.pointer_scheme!=incoming.pointer_scheme || durable_colour!=incoming.desktop_color || durable_set!=incoming.appearance_set ||
        memcmp(&durable,&incoming.appearance,sizeof(incoming.appearance));
    if(!changed) return 0;
    desk_spi_durable_end(d);
    strcpy(d->sh.cfg.theme,incoming.theme); d->sh.cfg.appearance=incoming.appearance;
    d->sh.cfg.appearance_set=incoming.appearance_set; d->sh.cfg.desktop_color=incoming.desktop_color;
    d->sh.cfg.pointer_scheme=incoming.pointer_scheme; d->sh.cfg.document_icon=incoming.document_icon; d->sh.cfg.recycle_icon=incoming.recycle_icon;
    desk_shell_apply(d);
    return 1;
}
static void settings_save_failed(struct desktop *d,int error)
{
    if (!d->shell) return; /* Initial startup reports after enabling the shell. */
    if (error<0) error=-error;
    const char *path=d->sh.profile.settings;
    if (error==EISDIR) {
        if (!strcmp(settings_directory_notice,path)) return;
        snprintf(settings_directory_notice,sizeof(settings_directory_notice),"%s",path);
    }
    fprintf(stderr,"[desktop] settings operation=%s path=\"%s\" error=%d\n",
        settings_snapshot_error ? "read-before-save" : "save",path,error);
    char body[256];
    snprintf(body,sizeof(body),"%s: %s (%d)",path,ciuki_strerror(error),error);
    desk_shell_notify(d,_("Settings not saved"),body,DU_DLG_ICON_ERROR,SH_NOTIFY_DETAILS);
}
static int settings_save(struct desktop *d)
{
    /* A queued Control Panel reload owns the newest disk snapshot. Do not
     * overwrite it with the pre-reload theme/wallpaper while its read waits. */
    if (settings_reload_pending || (d->sh.want_reload&1)) { d->sh.want_save=1; return 0; }
    if (settings_snapshot_error) { errno=settings_snapshot_error; return -1; }
    static char text[CFG_TEXT_MAX];
    static struct ciuki_settings durable;
    desk_preferences_persistent(d,&durable);
    size_t n=cfg_format(&durable,text,sizeof(text));
    if (!n) { errno=ENOSPC; return -1; }
    if (!settings_writer_started) { errno=EIO; return -1; }
    /* fx-duke3dperf round 3: the file already holds this text (settings_memo.h); no temporary file, rename
     * and two fsyncs for a save request that changed nothing. */
    if (cfg_save_memo_same(&settings_memo,text,n)) {
        if (cfg_save_memo_skip(&settings_memo))
            fprintf(stderr,"[desktop] settings unchanged skipped=%u written=%u bytes=%zu\n",settings_memo.skipped,settings_memo.written,n);
        return 0;
    }
    int result=cfg_writer_try_submit(&settings_writer,text,n);
    if (result && errno==EAGAIN) { d->sh.want_save=1; return 0; }
    if (!result) { settings_snapshot_loaded=1; cfg_save_memo_submitted(&settings_memo,text,n); }
    return result;
}
static int media_busy(void);
static int media_remove_busy(void);
static int observer_repair_busy(void);
static int power_cleanup_busy(void);
static void media_stop(void);
static void master_candidate_latest(struct desktop *d);
static int custom_busy(void);
static void custom_stop(void);
static int shutdown_wait(struct desktop *d)
{
    mouse_registry_service(d); /* reap an already completed job during power handling */
    master_candidate_latest(d); /* fx-9b: a press after the last mixer poll too */
    if (d->mixer_reply_active || master_candidate_save(d->mixer_fd)) return 0; /* fx-9b: the last key change first */
    if (custom_busy() || media_busy() || media_remove_busy() || observer_repair_busy() || shell_reads.job.started || fg_registry.job.started || mouse_registry.job.started) return 0;
    endtask_registry_reap(d);   /* fx-endsession round 2 */
    if (endtask_registry.job.started) return 0;
    if (desk_autoplay_busy(d)) return 0;
    if (desk_folder_busy(d)) return 0;
    if (!desk_pccard_idle()) return 0;   /* fx-cardbus: a Stop or a QUERY in flight (at most CIUKI_PCCARD_STOP_MS) */
    if (wallpaper_worker_started && desk_wall_worker_busy(&wallpaper_worker)) return 0;
    if (settings_writer_started && cfg_writer_busy(&settings_writer)) return 0;
    return !audio_shutdown_wait || audio_shutdown_wait(d);
}
struct gfx_display_target { struct desktop *desktop; int surface; };
static uint64_t gfx_clock(void *ctx) { (void)ctx; return monotonic(); }
static int gfx_info(void *ctx, struct ciuki_accel_info *out)
{
    struct desktop *d=((struct gfx_display_target *)ctx)->desktop;
    return d->accel_info ? d->accel_info(d->display,d->accel_generation,out) : -ENOSYS;
}
static int gfx_accel(void *ctx, const struct ciuki_accel_request *q)
{
    struct desktop *d=((struct gfx_display_target *)ctx)->desktop;
    return d->accel ? d->accel(d->display,q) : -ENODEV;
}
static int gfx_upload(void *ctx, const struct ciuki_rect *r)
{
    struct gfx_display_target *t=ctx;
    return t->desktop->ops.present(t->desktop->display,t->surface,r) ? -errno : 0;
}
static int gfx_benchmark(struct desktop *d, unsigned index, uint64_t values[3])
{
    /* The composite remains authoritative. This separate surface is only the
     * software baseline; restore scanout on success and partial failure alike. */
    struct gfx_display_target ctx={d,-1};
    if (desk_direct_settle) desk_direct_settle(d); /* fx-doswin3: the RAM frame is restored below */
    struct gfx_bench_target t={.ctx=&ctx,.width=d->width,.height=d->height,
        .bpp=d->lfb_bytes_per_pixel*8,.generation=d->accel_generation,
        .now=gfx_clock,.info=gfx_info,.accel=gfx_accel,.upload=gfx_upload};
    struct ciuki_surface_info info={0};
    if (index>=3) {
        ctx.surface=ciuki_surface_create(d->width,d->height,CIUKI_SURFACE_XRGB8888);
        if (ctx.surface<0) return -errno;
        if (ciuki_surface_info(ctx.surface,&info)) { int e=errno; close(ctx.surface); return -e; }
        t.pixels=ciuki_surface_map(ctx.surface,PROT_READ|PROT_WRITE);
        if (t.pixels==MAP_FAILED) { int e=errno; close(ctx.surface); return -e; }
        memcpy(t.pixels,d->pixels,(size_t)d->width*d->height*4);
    }
    struct gfx_bench_result result;
    int e=gfx_bench_sample(&t,index,&result);
    struct ciuki_rect full={0,0,0,0,d->width,d->height};
    if (d->ops.present(d->display,d->output,&full)) {
        e=-errno;
        desk_damage_add(&d->present_damage,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height);
    }
    /* fx-glwindow: that full present covered every GPU region; the next
     * publish differs, so the kernel repaints them from their last frames. */
    for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].gpu_published) d->clients[k].gpu_published->count=0;
    d->scanout_valid=0; d->copy_pending=0;
    if (ctx.surface>=0) { munmap(t.pixels,info.allocation_bytes); close(ctx.surface); }
    if (!e) { values[0]=result.bytes; values[1]=result.ns; values[2]=result.operations; }
    return e;
}
/* f2-92: what the 2D engine did in the last 2 s window, on every boot:
 * engine fills, copies (screen and offscreen-cache), writes (cache uploads),
 * requests that fell back to software, rows served from the caches, frames
 * and CPU-uploaded bytes. Every window with engine activity; otherwise at
 * most once a minute while frames are drawn (a seconds clock alone would
 * add a record every 2 s), silent when idle. */
extern int desk_accel_record_line(struct desktop *, char *, size_t) __attribute__((weak));   /* fx-deskaccel */
static int accel_record_line(const struct desktop *d, char *line, size_t size, uint64_t now, uint64_t *quiet_ns)
{
    const struct desk_frame_stats *s=&d->sample;
    int engine=s->accel_fills || s->accel_copies || s->accel_writes || s->accel_fallback;
    if (!engine && (!s->frames || now-*quiet_ns<60000000000ull)) return 0;
    if (!engine) *quiet_ns=now;
    /* f2-96: who draws the pointer (hw, sw, or hiding: a hardware cursor
     * still to be hidden), busy retries and software fallbacks since boot. */
    const char *pointer=d->hw_cursor ? "hw" : d->hw_cursor_shown ? "hiding" : "sw";
    /* fx-nsresponsive: whether the kernel's motion-time tracker moves the
     * pointer (drivers/pointer_track.c) or only the desktop's frames do, and
     * why: no T23 log up to 5aa45cc4 has a "[pointer] track" record. */
    uint32_t published=d->pointer_published[2];   /* struct ciuki_pointer_track: size, generation, flags */
    const char *track=!d->pointer_track ? "none" : (published&1u) ? "armed" :
        !d->hw_cursor ? "sw" : d->hw_colour_cursor ? "colour" : (d->v3_cursor_id||d->v3_cursor_hidden) ? "app" :
        !d->input_sequence ? "noinput" : "off";
    /* fx-doswin3: the window's composition and present time and request
     * count, so a trial prices each stage of a DOS window frame; direct_px:
     * pixels presented straight from an unobscured DOS window's surface. */
    int n=snprintf(line,size,"[desktop] accel fills=%llu copies=%llu writes=%llu fallback=%llu cache_rows=%llu frames=%llu lfb_bytes=%llu caps=%u vram_rows=%u pointer=%s pointer_retries=%u pointer_fallbacks=%u composite_us=%llu present_us=%llu presents=%llu scene_px=%llu direct_px=%llu ptrack=%s ptrack_errors=%u\n",
        (unsigned long long)s->accel_fills,(unsigned long long)s->accel_copies,(unsigned long long)s->accel_writes,
        (unsigned long long)s->accel_fallback,(unsigned long long)s->cache_rows,(unsigned long long)s->frames,
        (unsigned long long)s->lfb_bytes,d->accel_caps,d->vram_end>d->vram_first ? d->vram_end-d->vram_first : 0u,
        pointer,d->hw_cursor_retries,d->hw_cursor_fallbacks,(unsigned long long)(s->composite_ns/1000),
        (unsigned long long)(s->present_ns/1000),(unsigned long long)s->presents,(unsigned long long)s->scene_px,
        (unsigned long long)s->direct_px,track,d->pointer_track_errors);
    return n>0 && (size_t)n<size ? n : 0;
}
static void accel_record(struct desktop *d, uint64_t now)
{
    static uint64_t quiet_ns;
    char line[384]; int n=accel_record_line(d,line,sizeof(line),now,&quiet_ns);
    if (n) (void)write(STDERR_FILENO,line,(size_t)n);
}
/* fx-w32first2: one "[desktop] turn-cost" record per 2 s sample in which
 * the desktop thread was busy for more than 150 ms (7.5 %), with its turns
 * and the four marks that took most of that time; the counters restart
 * with every sample. */
static int desk_turn_cost_line(char *line,size_t size,uint64_t now)
{
    static uint64_t last_now,last_tsc;
    uint64_t tsc=turn_tsc(), window=now>last_now ? now-last_now : 0, cycles=tsc-last_tsc;
    int first=!last_now;
    last_now=now; last_tsc=tsc;
    uint64_t busy=0;
    for (unsigned i=0;i<TURN_MARKS && turn_marks[i].name;i++) busy+=turn_marks[i].cycles;
    int n=0;
    /* cycles per ms over the same window: no calibration constant needed. */
    uint64_t per_ms=window>=1000000ull && cycles ? cycles/(window/1000000ull) : 0;
    if (!first && per_ms && busy/per_ms>150) {
        unsigned top[4]={TURN_MARKS,TURN_MARKS,TURN_MARKS,TURN_MARKS};
        for (unsigned k=0;k<4;k++)
            for (unsigned i=0;i<TURN_MARKS && turn_marks[i].name;i++) {
                int used=0; for (unsigned j=0;j<k;j++) used|=top[j]==i;
                if (!used && (top[k]==TURN_MARKS || turn_marks[i].cycles>turn_marks[top[k]].cycles)) top[k]=i;
            }
        n=snprintf(line,size,"[desktop] turn-cost window_ms=%llu turns=%u busy_ms=%llu",
                   (unsigned long long)(window/1000000ull),turn_count,(unsigned long long)(busy/per_ms));
        for (unsigned k=0;k<4 && n>0 && (size_t)n<size;k++) if (top[k]<TURN_MARKS)
            n+=snprintf(line+n,size-(size_t)n," %s=%llums/%u",turn_marks[top[k]].name,
                        (unsigned long long)(turn_marks[top[k]].cycles/per_ms),turn_marks[top[k]].count);
        if (n>0 && (size_t)n+1<size) { line[n++]='\n'; line[n]=0; } else n=0;
    }
    memset(turn_marks,0,sizeof(turn_marks)); turn_count=0;
    return n;
}
/* fx-animfluid: what the "render" mark of the same 2 s sample composed and
 * presented (desk_stats_sample's window), so a render figure can be told
 * apart: many small frames, a few whole-screen ones, or adapter time. The
 * trial machine's "render=220ms/49" (boot 47) could not be attributed. */
static int desk_turn_cost_render(char *line,size_t size,int n,const struct desk_frame_stats *s)
{
    if (n<=0 || line[n-1]!='\n') return n;
    int m=snprintf(line+n-1,size-(size_t)(n-1)," frames=%llu scene_px=%llu lfb_bytes=%llu composite_ms=%llu present_ms=%llu frame_max_us=%llu painter_slots=%llu\n",
        (unsigned long long)s->frames,(unsigned long long)s->scene_px,(unsigned long long)s->lfb_bytes,
        (unsigned long long)(s->composite_ns/1000000ull),(unsigned long long)(s->present_ns/1000000ull),
        (unsigned long long)(s->frame_max_ns/1000ull),(unsigned long long)s->painter_slots);
    if (m<=0 || (size_t)m>=size-(size_t)(n-1)) { line[n-1]='\n'; line[n]=0; return n; }
    return n-1+m;
}
/* fx-animfluid: the Start menu's first frame, from the turn that opened it
 * (the click or the key) to the end of the frame that shows it. The menu is
 * drawn from the snapshot in memory; "scan_pending" says a scan asked for
 * at the opening had not answered yet (the menu never waits for it to draw). */
static int desk_start_menu_line(struct desktop *d,char *line,size_t size,uint64_t now)
{
    uint64_t opened=d->sh.start_open_ns; d->sh.start_open_ns=0;
    if (!opened || !d->sh.levels || d->sh.menus[0].kind!=SH_MENU_START) return 0;
    int n=snprintf(line,size,"[desktop] start-menu first-frame ms=%llu items=%d scene_px=%llu composite_us=%llu present_us=%llu scan_pending=%d\n",
        (unsigned long long)(now>opened ? (now-opened)/1000000ull : 0),d->sh.menus[0].count,
        (unsigned long long)d->frame_stats.scene_px,(unsigned long long)(d->frame_stats.composite_ns/1000ull),
        (unsigned long long)(d->frame_stats.present_ns/1000ull),desk_snapshot_pending && desk_snapshot_pending(d) ? 1 : 0);
    return n>0 && (size_t)n<size ? n : 0;
}
static void performance_sample(struct desktop *d, uint64_t now)
{
    static uint64_t next_publication;
    if (!d->sample_begin_ns) { d->sample_begin_ns=now; return; }
    if (now-d->sample_begin_ns<2000000000ull) return;
    desk_stats_sample(d); d->sample_ns=now-d->sample_begin_ns;
    d->sample_begin_ns=now;
    int publish=statistics_boot || verbose_boot || !next_publication || now>=next_publication;
    if (publish) { next_publication=now+60000000000ull; accel_record(d,now); }
    /* Reset the loop counters every sample even when its record is quiet. */
    /* fx-uiperf: a loop over 150 turns a second writes its record in every
     * sample, not only once a minute: trial upd13t boot 159 ran 395-531
     * turns per 2 s with no frame for 6 s after a game's crash (turn-cost
     * frames=0, heartbeat on every turn) and no record said which deadline
     * woke it (loop_record_line's top= pause reason). */
    { char line[160]; int n=loop_record_line(line,sizeof(line),now,d->sample_ns);
      if (n && (publish || (d->sample_ns && loop_record_busy(line)))) (void)write(STDERR_FILENO,line,(size_t)n); }
    { char line[640]; int n=desk_turn_cost_line(line,sizeof(line),now);
      if (n) n=desk_turn_cost_render(line,sizeof(line),n,&d->sample);
      if (n) (void)write(STDERR_FILENO,line,(size_t)n);
      /* fx-turncost: with that record, or in a sample of 50 or more turns
       * woken by client traffic alone, what the fixed services did. */
      int due=n || turn_due.ipc_turns>=50;
      char record[200]; int m=desk_turn_due_line(&turn_due,record,sizeof(record),d->sample_ns);
      if (due && m) (void)write(STDERR_FILENO,record,(size_t)m);
      /* fx-doswin: beside that record, how a visible DOS window's damage
       * reached the screen: straight from its surface (direct_px) or composed,
       * counted by the first reason the direct path refused the frame. */
      m=n ? desk_dos_direct_line(&d->sample,record,sizeof(record)) : 0;
      if (m) (void)write(STDERR_FILENO,record,(size_t)m); }
    /* fx-deskselect: a drain cut by its frame budget, or an input handler of 50 ms or more, in this sample. */
    { char line[200]; int n=desk_drain_line(d,line,sizeof(line)); if (n) (void)write(STDERR_FILENO,line,(size_t)n); }
    /* fx-ptdesk: the icon debt's repaints and lends in this sample. */
    { char line[128]; int n=icon_retry_record_line(line,sizeof(line)); if (n) (void)write(STDERR_FILENO,line,(size_t)n); }
    /* fx-q3perf4: every sample with a lease held, not once a minute. */
    { char line[560]; int n=desk_lease_record_line ? desk_lease_record_line(line,sizeof(line),d->sample_ns,desk_lease_route_state(d)) : 0; if (n) (void)write(STDERR_FILENO,line,(size_t)n); }
    if (verbose_boot) {
        const struct desk_frame_stats *s=&d->sample;
        char line[CFG_LOG_MAX];
        snprintf(line,sizeof(line),"[display] frames=%llu damage_px=%llu presents=%llu lfb_bytes=%llu present_us=%llu composite_us=%llu input_us=%llu input_lag_us=%llu interval_us=%llu frame_p95_us=%llu frame_max_us=%llu completed=%llu overruns=%llu dropped=%llu\n",
                (unsigned long long)s->frames,(unsigned long long)s->damage_px,(unsigned long long)s->presents,
                (unsigned long long)s->lfb_bytes,(unsigned long long)(s->present_ns/1000),
                (unsigned long long)(s->composite_ns/1000),(unsigned long long)(s->input_ns/1000),
                (unsigned long long)(s->input_lag_ns/1000),(unsigned long long)(d->sample_ns/1000),
                (unsigned long long)(s->frame_p95_ns/1000),(unsigned long long)(s->frame_max_ns/1000),
                (unsigned long long)s->completed,(unsigned long long)s->overruns,(unsigned long long)s->dropped);
        if (d->gfx_sample.serial) {
            const struct desk_gfx_stats *g=&d->gfx_sample;
            size_t used=strlen(line);
            snprintf(line+used,sizeof(line)-used,
                "[display] gfx_serial=%u app_serial=%u render_us=%u submit_us=%u wait_us=%u window=%ux%u source=%ux%u viewport=%ux%u convert_us=%llu copy_us=%llu slot_us=%llu refresh_ns=%llu refresh_hz=60 assumed=1 clock_res_us=1000\n",
                g->serial,g->app_serial,g->render_us,g->submit_us,g->wait_us,g->width,g->height,
                g->source_w,g->source_h,g->view_w,g->view_h,(unsigned long long)(g->convert_ns/1000),
                (unsigned long long)(g->copy_ns/1000),(unsigned long long)(g->slot_ns/1000),
                (unsigned long long)DESK_FRAME_NS);
        }
        if (settings_writer_started) cfg_writer_log(&settings_writer,line);
    }
    d->gfx_sample.serial=0; /* no stale demo record after pause/close */
}
static int display_apply(struct desktop *d, uint16_t id)
{
    if (d->safe_mode) return -EOPNOTSUPP;
    int e = ciuki_display_set_refresh(id,d->display_requested_rate);
    if (!e) { d->display_pending=id;desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height); }
    return e;
}
/* Read the cheap notification counter on service turns; copy the inventory
 * only when it changes. Allocation failure keeps the old
 * surface private and lets the kernel watchdog restore its previous mode. */
/* fx-leasecompose: where the last poll of a composed lease ended, for the
 * stall record (desktop_compose_stall). */
static const char *display_poll_step="none";
static int display_poll_error;
static void display_poll_at(const char *step,int error) { display_poll_step=step; display_poll_error=error; }
static unsigned display_poll_cached;   /* fx-hlquit round 2: composed turns answered without the inventory */
static void display_poll(struct desktop *d)
{
    /* fx-q3msg: a lease in another mode changed the counter, and every
     * turn re-read the 128-mode inventory and a refused framebuffer query
     * without updating it. The holder's return bumps the counter again
     * (display_present_returned); a kernel revoke is found by
     * desk_w32_presenter_poll, which then ends the lease state. */
    if ((d->v3_lease_state==1 && !d->v3_lease_composed)) return;
    uint32_t counter;
    if (read(d->display, &counter, sizeof(counter)) != sizeof(counter)) { display_poll_at("read",errno); return; }
    if (counter==d->display_counter && !d->v3_lease_composed) return;
    /* fx-hlquit round 2: a composed lease reached the 128-mode inventory copy
     * below on every turn (fx-q3msg warned about that cost). With the counter
     * unchanged, the framebuffer query (the one redraw_frame makes for every
     * composed frame) says whether the surface already follows the leased
     * mode; only a mismatch, a new generation or a refusal reads the
     * inventory. */
    if (counter==d->display_counter) {
        struct ciuki_framebuffer_info now;
        if (!ciuki_display_info(d->display,&now) && now.width==d->width && now.height==d->height &&
            now.generation==d->accel_generation) { display_poll_at("same",0); display_poll_cached++; return; }
    }
    /* fx-fsload: the display changed hands; a refused-frame wait ends now.
     * fx-leasecompose: once for each change. A composed lease reaches this
     * line on every turn (its counter is the one the lease's mode set left),
     * and ending the wait every turn kept a refused composition at the frame
     * rate, or at 1 ms, for as long as it lasted. The poll that adopts the
     * display below ends the wait as well. */
    static uint32_t wait_ended_counter; static int wait_ended;
    if (d->refused_frames && (!wait_ended || wait_ended_counter!=counter)) { d->refused_frames=0; d->next_frame_ns=0; }
    wait_ended=1; wait_ended_counter=counter;
    struct ciuki_display_info info = {.version = CIUKI_DISPLAY_VERSION, .size = sizeof(info)};
    int query=ciuki_display_query(&info);
    if (query) { display_poll_at("query",query<0 ? -query : errno); return; }
    uint16_t mode = 0;
    for (unsigned i = 0; i < info.mode_count && i < CIUKI_DISPLAY_MAX_MODES; i++) if (info.modes[i].current) mode = info.modes[i].id;
    if (counter == d->display_counter && mode == d->display_mode && info.width==d->width && info.height==d->height) { display_poll_at("same",0); return; }
    if (!info.width || !info.height || info.width > 2048 || info.height > 2048) { display_poll_at("limits",0); return; }
    struct ciuki_framebuffer_info fb;
    if (ciuki_display_info(d->display,&fb)) { display_poll_at("info",errno); return; }
    if (fb.width!=info.width || fb.height!=info.height) { display_poll_at("mismatch",0); return; }
    desktop_watchdog_resume(); /* ownership returned: observe the foreground turn */
    /* fx-hlquit round 2: a mode in force while a program holds the display
     * (or a DOS session is full screen) is temporary. It never acknowledges a
     * pending Display Properties or boot-time request (desk_display_frame_commit
     * would answer the applet with the game's mode, or save the game's mode
     * as the owner's preference); the request stays pending until the mode
     * it asked for is in force. */
    int temporary=desk_display_temporary(d);
    /* Full-screen return changes the lease, usually with the same layout.
     * Learn its generation and damage it without allocating another surface. */
    if (info.width==d->width && info.height==d->height) {
        desk_accel_reset(d,fb.generation);
        d->display_counter=counter; d->display_mode=mode;
        d->lfb_bytes_per_pixel=(info.bpp+7)/8;
        if (!temporary) d->display_pending=mode;
        if (d->refused_frames) { d->refused_frames=0; d->next_frame_ns=0; }   /* adopted: the frame is due */
        display_poll_at("regenerated",0);
        return;
    }
    int output = ciuki_surface_create(info.width, info.height, CIUKI_SURFACE_XRGB8888);
    if (output < 0) display_poll_at("surface-create",errno ? errno : -output);
    uint32_t *pixels = output < 0 ? MAP_FAILED : ciuki_surface_map(output, PROT_READ | PROT_WRITE);
    if (pixels == MAP_FAILED) { if (output >= 0) { display_poll_at("surface-map",errno); close(output); } return; }
    munmap(d->pixels, ((size_t)d->width * d->height * 4 + CIUKI_PAGE_SIZE - 1) & ~(size_t)(CIUKI_PAGE_SIZE - 1));
    if (desk_fd_unguard) desk_fd_unguard(d->output);   /* fx-picfreeze round 2: the desktop's own replacement */
    close(d->output);
    d->pixels = pixels; d->output = output;
    if (desk_fd_guard) desk_fd_guard(d->output, DESK_FD_OUTPUT);
    /* fx-hlquit round 2: a temporary mode resizes the drawing surface only;
     * the session's windows, restore rectangles and icons keep the layout
     * of its own mode, which the return to that mode finds unchanged. */
    int how=desk_display_resize(d, info.width, info.height, temporary);
    desk_accel_reset(d,fb.generation);
    if (d->shell) wallpaper_update(d);
    d->display_counter = counter;
    d->display_mode = mode;
    d->lfb_bytes_per_pixel=(info.bpp+7)/8;
    /* Includes rollback; observing scanout never changes the preference. */
    if (!temporary) d->display_pending = mode;
    if (d->refused_frames) { d->refused_frames=0; d->next_frame_ns=0; }   /* adopted: the frame is due */
    display_poll_at(how==DESK_DISPLAY_TEMPORARY ? "resized-temporary" : how==DESK_DISPLAY_RESTORED ? "resized-restored" : "resized",0);
}
/* fx-leasecompose: the stall record of a composition that presents nothing
 * (compositor.c desk_lease_compose_stall_line), with the step the display
 * poll of the same turns ended at: "resized", "resized-temporary" or "same"
 * when the composition surface follows the leased mode, otherwise the call
 * that refused. poll_cached: composed turns that found the surface current
 * without the mode inventory (fx-hlquit round 2). */
static int desktop_compose_stall(struct desktop *d,char *line,size_t size)
{
    int n=desk_lease_compose_stall_line(d,line,size);
    if (n<=0) return 0;
    int m=snprintf(line+n,size-(size_t)n," poll=%s poll_error=%d poll_cached=%u\n",display_poll_step,display_poll_error,display_poll_cached);
    if (m<=0 || (size_t)m>=size-(size_t)n) { line[0]=0; return 0; }
    return n+m;
}
/* fx-m64true: with no saved choice, the desktop starts in the mode the
 * display driver marks preferred (the Mach64 DDX: 32 bpp at the panel size
 * when its native set qualifies, else 16 bpp). It is never saved: Display
 * Properties owns the durable choice, and a refusal or the kernel's
 * firmware fallback leaves the mode in force without a notice.
 * Round 2 (decision 4): a natively set default that failed its test on an
 * earlier boot of the same adapter and driver is not applied again; its
 * firmware 16 bpp mode is used instead (display_default.h). */
static struct desk_display_default display_default_record;
static struct desk_dd_pending display_default_pending;
static void display_default_store(const struct desk_display_default *r,const char *why)
{
    char text[DESK_DISPLAY_DEFAULT_TEXT];
    int n=desk_dd_format(r,text,sizeof(text));
    int e=n>0 ? cfg_write_at(DESK_DISPLAY_DEFAULT_PATH,DESK_DISPLAY_DEFAULT_TEMP,text,(size_t)n) : EINVAL;
    fprintf(stderr,"[desktop] display_default record=%s mode=%ux%ux%u why=%s error=%d\n",
        r->state==DESK_DD_FAILED ? "failed" : "attempt",r->width,r->height,r->bpp,why,e);
}
/* Round 3 (review F2a): the removal is as durable as the attempt it ends:
 * a power cut after it must not leave the attempt on disk (the next boot
 * would count it as failed). The parent directory's fsync commits the FAT
 * volume's directory entry, as the settings writers' (wallpaper_io.c,
 * dialup.c). */
static void display_default_remove(const char *why)
{
    char spelled[256];
    const char *path=ciuki_settings_path(DESK_DISPLAY_DEFAULT_PATH,spelled,sizeof(spelled));
    int e=unlink(path) ? errno : 0, synced=0;
    if (e==ENOENT) e=0;
    else if (!e) {
        char parent[256];
        size_t n=strlen(path);
        const char *slash=strrchr(path,'/');
        if (!slash || n>=sizeof(parent)) synced=EINVAL;
        else {
            size_t keep=slash==path ? 1 : (size_t)(slash-path);
            memcpy(parent,path,keep); parent[keep]=0;
            int dir=open(parent,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
            if (dir<0) synced=errno;
            else { if (fsync(dir)) synced=errno; if (close(dir) && !synced) synced=errno; }
        }
    }
    fprintf(stderr,"[desktop] display_default record=removed why=%s error=%d sync=%d\n",why,e,synced);
}
/* The kernel replaced the default (its fallback) or refused it: "failed"
 * only when the driver struck the mode (desk_dd_struck); otherwise the
 * refusal was no failed test and the record goes. An inventory that cannot
 * be read keeps the safe answer (failed). */
static void display_default_replaced(const char *why)
{
    struct ciuki_display_info info={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(info)};
    int queried=!ciuki_display_query(&info);
    int struck=!queried || desk_dd_struck(&info,&display_default_record);
    fprintf(stderr,"[desktop] display_default replaced mode=%ux%ux%u why=%s struck=%d queried=%d\n",
        display_default_record.width,display_default_record.height,display_default_record.bpp,why,struck,queried);
    if (struck) { display_default_record.state=DESK_DD_FAILED; display_default_store(&display_default_record,why); }
    else display_default_remove("not-struck");
}
static void display_start_preferred(struct desktop *d,const struct ciuki_display_info *info)
{
    char text[DESK_DISPLAY_DEFAULT_TEXT];
    size_t n=0;
    struct desk_display_default record,next;
    int have=!cfg_read_at(DESK_DISPLAY_DEFAULT_PATH,text,sizeof(text),&n);
    int malformed=have && desk_dd_parse(text,n,&record);
    if (malformed) { display_default_remove("malformed"); have=0; }
    struct ciuki_recovery_status status;
    unsigned boot=desk_dd_boot_number(!ciuki_recovery_status(&status),&status);
    int action,skipped,resumed;
    uint16_t mode=desk_dd_choose(info,&record,have,d->build_identity,boot,&action,&next,&skipped,&resumed);
    if (resumed) {
        /* Round 4 (review R3): this start's own attempt, native mode in force: a desktop that PID 1 restarted
         * within the same start. The attempt stays and the first real press ends it. */
        display_default_record=next;
        display_default_pending=(struct desk_dd_pending){.armed=1,.shown=1,.inputs=d->confirm_inputs};
        fprintf(stderr,"[desktop] display_default resumed mode=%ux%ux%u boot=%u until=first_input\n",
            next.width,next.height,next.bpp,boot);
        return;
    }
    if (skipped) fprintf(stderr,"[desktop] display_default skipped mode=%ux%ux%u state=%s instead=%u\n",
        record.width,record.height,record.bpp,record.state==DESK_DD_ATTEMPT ? "attempt-unended" : "failed",mode);
    if (action==DESK_DD_REMOVE) display_default_remove("identity");
    else if (action==DESK_DD_WRITE && next.state==DESK_DD_FAILED) display_default_store(&next,"unended");
    if (!mode) return;
    /* The attempt is durable before the mode is set: a boot that never
     * finishes it leaves it, and the next boot counts it as failed. */
    int armed=action==DESK_DD_WRITE && next.state==DESK_DD_ATTEMPT;
    if (armed) display_default_store(&next,"before-set");
    display_default_record=next;
    int e=display_apply(d,mode);
    if (e) {
        /* A refusal before any change is no failed test; -EIO is the
         * kernel's failed set without a fallback in force, a failure only
         * when the driver struck the mode (round 3). */
        if (armed && e==-EIO) display_default_replaced("set");
        else if (armed) display_default_remove("refused");
        return;
    }
    d->display_start_mode=mode; d->display_start_default=1;
    display_default_pending=(struct desk_dd_pending){.armed=armed};
}
/* Each turn, after the frame commit (desk_display_frame_commit): the record
 * of a natively set default is removed on the first user input after a
 * complete frame showed it (round 3, review F1), and is "failed" when the
 * kernel's fallback replaced a mode the driver struck (review F2b). */
static void display_default_settle(struct desktop *d)
{
    int outcome=d->display_default_outcome;
    d->display_default_outcome=0;
    switch (desk_dd_settle(&display_default_pending,outcome,d->confirm_inputs)) {
    case DESK_DD_SETTLE_SHOWN:
        fprintf(stderr,"[desktop] display_default shown mode=%ux%ux%u until=first_input\n",
            display_default_record.width,display_default_record.height,display_default_record.bpp);
        break;
    case DESK_DD_SETTLE_CONFIRMED: display_default_remove("input"); break;
    case DESK_DD_SETTLE_REPLACED: display_default_replaced("fallback"); break;
    default: break;
    }
}
static void display_start(struct desktop *d)
{
    d->display_set = display_apply;
    d->display_recovery=ciuki_display_recovery_query;
    d->display_retry=ciuki_display_recovery_retry;
    struct ciuki_display_info info = {.version = CIUKI_DISPLAY_VERSION, .size = sizeof(info)};
    if (ciuki_display_query(&info)) return;
    for (unsigned i = 0; i < info.mode_count && i < CIUKI_DISPLAY_MAX_MODES; i++) if (info.modes[i].current) d->display_mode = info.modes[i].id;
    uint32_t counter;
    if (read(d->display, &counter, sizeof(counter)) == sizeof(counter)) d->display_counter = counter;
    uint16_t wanted = d->sh.cfg.display_mode;
    if (d->safe_mode || d->sh.gate) return;
    if (!wanted) { display_start_preferred(d,&info); return; }
    if (wanted == d->display_mode && !d->sh.cfg.display_refresh) return;
    for (unsigned i = 0; i < info.mode_count && i < CIUKI_DISPLAY_MAX_MODES; i++) if (info.modes[i].id == wanted) {
        const struct ciuki_display_mode *m=&info.modes[i];
        /* The kernel skips identical layouts even when firmware IDs alias.
         * Such a request has no change counter or pending frame to wait for. */
        if (m->width==info.width && m->height==info.height && m->bpp==info.bpp && m->pitch==info.pitch && !d->sh.cfg.display_refresh) return;
        d->display_requested_rate=d->sh.cfg.display_refresh;
        int e = display_apply(d, wanted);d->display_requested_rate=0;
        if (e) desk_display_start_recover(d);
        else d->display_start_mode=wanted;
        return;
    }
    desk_display_start_recover(d); /* preference absent from this boot's inventory */
}

static uint64_t wallpaper_submitted_ns;   /* fx-animfluid: the worker request the next "[desktop] wallpaper" record times */
static void wallpaper_load(struct desktop *d)
{
    desk_image_free(&d->sh.image);
    memset(&wallpaper_request,0,sizeof(wallpaper_request));
    snprintf(wallpaper_request.path,sizeof(wallpaper_request.path),"%s",d->sh.cfg.wallpaper);
    wallpaper_request.width=d->width; wallpaper_request.height=d->height;
    wallpaper_request.top=DESK_TOPBAR; wallpaper_request.bottom=DESK_TASKBAR_H;
    wallpaper_request.mode=d->sh.cfg.wallpaper_mode;
    wallpaper_request.pattern=d->sh.cfg.wallpaper_pattern;
    wallpaper_request.colour=desk_background_colour(d);   /* fx-sshchk round 8: SetSysColors(COLOR_DESKTOP) */
    wallpaper_request.portrait=d->portrait;
    wallpaper_request.caption_font=desk_theme->font_large;
    wallpaper_request.caption_colour=desk_theme->desktop_label;
    wallpaper_request.caption_aa=desk_theme->text_aa;
    d->sh.wallpaper_pending=1;
    __atomic_store_n(&desktop_watchdog.work,1,__ATOMIC_RELEASE);
    /* Keep the last complete image visible while its replacement is prepared.
     * In particular a theme colour change must not erase the photograph. */
    if (d->sh.wallpaper_pending && d->sh.wall && d->sh.wall_w==d->width && d->sh.wall_h==d->height) {
        d->sh.wall_valid=1;
    } else {
        d->sh.wall_valid=0; desk_shell_wallpaper_update(d);
    }
    d->sh.image_failed=0;
    if (wallpaper_worker_failed) { d->sh.wallpaper_pending=0; d->sh.image_failed=1; return; }
    /* The thread may exist before the first frame; decoding never starts before it. */
    wallpaper_serial=0;
    if (wallpaper_worker_started && __atomic_load_n(&startup_us[3],__ATOMIC_ACQUIRE)) {
        wallpaper_serial=desk_wall_worker_submit(&wallpaper_worker,&wallpaper_request);
        wallpaper_submitted_ns=monotonic();
    }
}
static void wallpaper_update(struct desktop *d)
{
    if (!d->shell) return;

    if (d->sh.gate) { desk_shell_wallpaper_update(d); return; }
    uint32_t colour=desk_background_colour(d);
    if (strcmp(wallpaper_request.path,d->sh.cfg.wallpaper) || wallpaper_request.width!=d->width ||
        wallpaper_request.height!=d->height || wallpaper_request.mode!=d->sh.cfg.wallpaper_mode || wallpaper_request.pattern!=d->sh.cfg.wallpaper_pattern || wallpaper_request.colour!=colour ||
        (!strcmp(wallpaper_request.path,"ciuki") && (wallpaper_request.caption_font!=desk_theme->font_large ||
            wallpaper_request.caption_colour!=desk_theme->desktop_label || wallpaper_request.caption_aa!=desk_theme->text_aa))) {
        wallpaper_load(d); return;
    }
    if (!d->sh.wall_valid && d->sh.wall &&
        d->sh.wall_w==d->width && d->sh.wall_h==d->height) {
        /* A theme/icon-only invalidation retains the already rendered frame. */
        d->sh.wall_valid=1; d->sh.background_valid=0;
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    } else if (!d->sh.wall_valid) desk_shell_wallpaper_update(d);
}
/* f2-90: the wallpaper is in memory before the first frame. The build-seeded
 * native frame is read synchronously here; on any miss the solid colour stays
 * (desk_shell_wallpaper_update ran in wallpaper_load) and the worker decodes
 * after the first frame as before. */
/* fx-animfluid: one record per wallpaper the desktop obtained: where it came
 * from (preload: the cached frame read before the first frame; cache: the
 * worker's cached frame; decode: the worker decoded and scaled the file;
 * miss: no cached frame at the start, the worker follows) and how long the
 * desktop waited for it. */
static int desk_wallpaper_line(char *line,size_t size,const char *source,uint64_t ns,uint32_t width,uint32_t height,int changed,int error)
{
    int n=snprintf(line,size,"[desktop] wallpaper source=%s ms=%llu bytes=%llu changed=%d error=%d\n",source,
                   (unsigned long long)(ns/1000000ull),(unsigned long long)width*height*4ull,changed,error);
    return n>0 && (size_t)n<size ? n : 0;
}
static void wallpaper_record(const struct desktop *d,const char *source,uint64_t ns,int changed,int error)
{
    char line[160]; int n=desk_wallpaper_line(line,sizeof(line),source,ns,d->width,d->height,changed,error);
    if (n) (void)write(STDERR_FILENO,line,(size_t)n);
}
static void wallpaper_preload(struct desktop *d)
{
    if (!d->shell || d->sh.gate || !d->sh.wallpaper_pending || wallpaper_worker_failed) return;
    uint32_t *pixels=NULL;
    uint64_t preload_begin=monotonic();
    const char *runtime=desk_wall_runtime_cache(wallpaper_cache_directory);
    int preload_error=runtime ? desk_wall_preload(&wallpaper_request,runtime,&pixels,startup_stage) : ENOENT;
    if (preload_error) preload_error=desk_wall_preload(&wallpaper_request,DESK_WALL_CACHE,&pixels,startup_stage);
    wallpaper_record(d,!preload_error && pixels ? "preload" : "miss",monotonic()-preload_begin,!preload_error && pixels,preload_error);
    if (preload_error || !pixels) return;
    if (d->scanout_valid) { free(pixels); return; }
    free(d->sh.wall); free(d->sh.background); d->sh.background=NULL;
    d->sh.wall=pixels; d->sh.wall_w=d->width; d->sh.wall_h=d->height;
    d->sh.wall_valid=1; d->sh.background_valid=0; d->sh.image_failed=0; d->sh.wallpaper_pending=0;
    startup_stage("wallpaper_applied");
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
}
/* Create the idle wallpaper thread during initialisation: the kernel's crash-isolation
 * probe compares the desktop's thread count across its cycles, and a thread born after the
 * first frame made the ledgers differ (processes_equal=0, f1-usb 2026-10-13). The thread
 * waits on its mailbox; requests are submitted only after the first frame. */
static void wallpaper_worker_prepare(struct desktop *d)
{
    if (!d->shell || d->sh.gate || wallpaper_worker_started || wallpaper_worker_failed) return;
    int e=desk_wall_worker_start(&wallpaper_worker,desk_wall_runtime_cache(wallpaper_cache_directory),startup_stage);
    if (e) { wallpaper_worker_failed=1; desk_shell_notify_error(d,_("The wallpaper cannot be shown"),e); return; }
    wallpaper_worker.notify=d->wake; wallpaper_worker.notify_ctx=d->wake_ctx;
    wallpaper_worker_started=1;
}
static void wallpaper_poll(struct desktop *d)
{
    if (!d->shell || d->sh.gate || d->power.state || !__atomic_load_n(&startup_us[3],__ATOMIC_ACQUIRE)) return;
    wallpaper_update(d);
    if (!d->sh.wallpaper_pending) return;
    if (!wallpaper_worker_started && !wallpaper_worker_failed) {
        int e=desk_wall_worker_start(&wallpaper_worker,desk_wall_runtime_cache(wallpaper_cache_directory),startup_stage);
        if (e) {
            wallpaper_worker_failed=1; d->sh.wallpaper_pending=0;
            desk_shell_notify_error(d,_("The wallpaper cannot be shown"),e); return;
        }
        wallpaper_worker.notify=d->wake; wallpaper_worker.notify_ctx=d->wake_ctx;
        wallpaper_worker_started=1;
    }
    if (wallpaper_worker_started && !wallpaper_serial) {
        desktop_wait("wallpaper-submit");
        wallpaper_serial=desk_wall_worker_submit(&wallpaper_worker,&wallpaper_request);
        wallpaper_submitted_ns=monotonic();
    }
    uint32_t *pixels=NULL; int error=0, hit=0;
    desktop_wait("wallpaper-take");
    if (!wallpaper_worker_started || !desk_wall_worker_take(&wallpaper_worker,wallpaper_serial,&pixels,&error,&hit)) return;
    d->sh.wallpaper_pending=0; d->sh.image_failed=error!=0;
    int changed=1;
    if (!error) {
        /* Colour-only changes to an opaque photograph often produce the
         * identical work area. Chrome has already repainted for the theme;
         * do not upload that same photograph a second time. */
        desktop_wait("wallpaper-compare");
        if (d->scanout_valid && d->sh.wall_valid && d->sh.background_valid && d->sh.wall &&
            d->sh.wall_w==d->width && d->sh.wall_h==d->height && d->height>(uint32_t)DESK_BARS)
            changed=memcmp(d->sh.wall+(size_t)DESK_TOPBAR*d->width,pixels+(size_t)DESK_TOPBAR*d->width,
                           (size_t)d->width*(d->height-DESK_BARS)*4)!=0;
        desktop_wait("wallpaper-publish");
        free(d->sh.wall); d->sh.wall=pixels; d->sh.wall_w=d->width; d->sh.wall_h=d->height;
        d->sh.wall_valid=1;
        if (changed) d->sh.background_valid=0;
        startup_stage("wallpaper_applied");
    } else desk_shell_notify_error(d,_("Wallpaper cannot be shown"),error);
    wallpaper_record(d,hit ? "cache" : "decode",wallpaper_submitted_ns ? monotonic()-wallpaper_submitted_ns : 0,!error && changed,error);
    wallpaper_submitted_ns=0;
    if (changed) desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
}
/* Prepare observers before the first gate snapshot. Polls retain descriptors:
 * an open/query/close sequence changes the process ledger during the query. */
static int observer_open(int *fd, const char *path)
{
    if (*fd<0) *fd=open(path,O_RDONLY|O_CLOEXEC);
    return *fd;
}
static void observer_close(int *fd)
{
    if (*fd>=0) { close(*fd); *fd=-1; }
}
static int media_events=-1; /* 0 after a poll error (no kernel readiness) */
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    pthread_t thread;
    struct ciuki_media_state state;
    struct ciuki_media_volume volumes[26];
    struct ciuki_media_cd_state cd_states[4];
    struct lr_disk_sample lowres_spaces[26];
    int lowres_request, lowres_ready;
    unsigned requested, completed;
    int started, failed, pending, busy, ready, stopping, observed, ok;
    unsigned ui_retry;
    int fd;       /* fx-26: the worker's /dev/media description, polled by the service loop (-1 none) */
    int initial_fd; /* transfer the startup observer; never final-close it on the UI thread */
    unsigned commit;
    int confirm_pending, rescan, choice, always;
    struct ciuki_media_volume confirmation;
} media_worker = {.lock=PTHREAD_MUTEX_INITIALIZER, .changed=PTHREAD_COND_INITIALIZER, .fd=-1};
/* Completion consumers defer contended mailboxes and retain retry debt. */
static int media_lock(void)
{
    return du_mailbox_trylock(&media_worker.lock,&media_worker.ui_retry);
}
static struct observer_repair {
    struct cp_job job;
    int old,fd;
    const char *path;
} observer_repairs[2];
static void observer_repair_work(void *ctx)
{
    struct observer_repair *r=ctx; desk_worker_role("observer-open");
    observer_close(&r->old); r->fd=-1; observer_open(&r->fd,r->path);
}
static void observer_repair_submit(struct desktop *d,unsigned which,int old)
{
    struct observer_repair *r=&observer_repairs[which];
    if (r->job.started || d->power.state) return;
    r->old=old; r->path=which ? "/dev/mixer" : "/dev/net";
    int e=cp_job_start(&r->job,observer_repair_work,r,d->wake,d->wake_ctx);
    if (!e) { if (which) d->mixer_observer_fd=-1; else d->network_fd=-1; }
}
static void observer_repair_poll(struct desktop *d)
{
    for (unsigned i=0;i<2;i++) {
        struct observer_repair *r=&observer_repairs[i];
        if (!cp_job_ready(&r->job)) continue;
        cp_job_finish(&r->job);
        if (i) d->mixer_observer_fd=r->fd; else d->network_fd=r->fd;
    }
}
static int observer_repair_busy(void)
{ return observer_repairs[0].job.started || observer_repairs[1].job.started; }
static int session_fd=-1;   /* fx-idlework2: /dev/session */
static void observers_prepare(struct desktop *d)
{
    if (!media_worker.started) observer_open(&d->media_fd,"/dev/media");
    observer_open(&d->network_fd,"/dev/net");
    if (d->mixer_fd<0) observer_open(&d->mixer_observer_fd,"/dev/mixer");
    /* fx-idlework2: -1 until the first poll() answer says whether the
     * kernel reports changes (POLLIN) or refuses (POLLNVAL: older kernel). */
    if (observer_open(&session_fd,"/dev/session")>=0 && !d->session_events) d->session_events=-1;
    if (d->network_fd>=0 && !d->net_events) d->net_events=-1;
}
static void observers_close(struct desktop *d)
{
    custom_stop();
    media_stop();
    observer_close(&d->media_fd);
    observer_close(&d->network_fd);
    observer_close(&d->mixer_observer_fd);
}
/* Review 4, finding 1: the forced preparation. The custom and media workers
 * are not joined (one of them may be the stuck work Force is bypassing);
 * their threads and resources stay as they are, the observer channels the
 * input thread polls are closed. */
static void observers_detach(struct desktop *d)
{
    observer_close(&d->media_fd);
    observer_close(&d->network_fd);
    observer_close(&d->mixer_observer_fd);
}
static void network_read(struct desktop *d)
{
    if ((d->power.state && d->power.prepared) || power_cleanup_busy()) return;
    int fd=d->network_fd;
    if (fd<0) {
        if (d->wake) observer_repair_submit(d,0,-1);
        else fd=observer_open(&d->network_fd,"/dev/net");
    }
    struct ciuki_net_state state = { .version = CIUKI_NET_VERSION, .size = sizeof(state) };
    if (fd >= 0) {
        if (ciuki_devctl(fd, NET_GET_STATE, &state, sizeof(state)) < 0) {
            state = (struct ciuki_net_state){ .version = CIUKI_NET_VERSION, .size = sizeof(state) };
            if (d->wake) observer_repair_submit(d,0,d->network_fd);
            else observer_close(&d->network_fd);
        }
    }
    desk_shell_network_update(d, &state);
}
/* ---- fx-idlework2: the session's change readiness. /dev/session replaces
 * the 1 s screen-saver and power reads and the 200 ms backlight read of an
 * idle session; /dev/net the tray's 2 s network read. Both are read on the
 * input thread at once (one devctl each: cached kernel state, no I/O), so
 * a reported change is never left readable for the next poll(). */
static void session_unavailable(struct desktop *d)
{
    if (d->session_events) fprintf(stderr,"[desktop] session events=unavailable fallback=polled\n");
    d->session_events=0;   /* the former cadence resumes at once */
    d->saver_poll=0; d->sh.power_poll_ns=0; d->sh.backlight_poll_ns=0;
}
static int session_watch_fd(const struct desktop *d)
{
    /* Also under the logon gate: the Fn-key OSD and the power records are
     * read there too (the saver's query is not: desk_saver_deadline). */
    if (!d->shell || d->power.state || !d->session_events) return -1;
    return session_fd;
}
static void session_read(struct desktop *d)
{
    struct ciuki_session_events e={.version=CIUKI_SESSION_VERSION,.size=sizeof(e)};
    if (session_fd<0 || ciuki_devctl(session_fd,SESSION_GET_EVENTS,&e,sizeof(e))) { session_unavailable(d); return; }
    int first=d->session_events<0;
    (void)desk_session_apply(d,&e);   /* the reads run on the turn poll() just ended */
    if (first) fprintf(stderr,"[desktop] session events=active screen=%u power=%u backlight=%u\n",e.screen,e.power,e.backlight);
}
static int net_watch_fd(const struct desktop *d)
{
    if (!d->shell || d->power.state || !d->net_events || power_cleanup_busy() || observer_repair_busy()) return -1;
    return d->network_fd;
}
static void readiness_result(struct desktop *d,int session_revents,int net_revents)
{
    if (session_revents>=0) {
        if (session_revents&(POLLNVAL|POLLERR|POLLHUP)) session_unavailable(d);
        else if (session_revents&POLLIN) session_read(d);
    }
    if (net_revents>=0) {
        if (net_revents&(POLLNVAL|POLLERR|POLLHUP)) {
            if (d->net_events) fprintf(stderr,"[desktop] network events=unavailable fallback=polled\n");
            d->net_events=0;
        } else {
            if (d->net_events<0) { d->net_events=1; fprintf(stderr,"[desktop] network events=active\n"); }
            if (net_revents&POLLIN) network_read(d);
        }
    }
}
static int autoplay_preference(struct desktop *d,const char *id,const char *label,int action)
{
    (void)d;
    return action<0 ? ap_preference_get(NULL,id) : ap_preference_set(NULL,id,label,action);
}
static void media_sound(struct desktop *d,int connected)
{
    const char *key=connected ? "device_connect" : "device_disconnect";
    for (unsigned i=0;i<SOUND_EVENTS;i++) if (!strcmp(sound_keys[i],key)) { desk_sound(d,i); break; }
}
/* One bounded snapshot mailbox. The worker owns its descriptor and never
 * touches desktop/shell state. Device queries are outside the mailbox lock. */
static int lowres_media_query(void *ctx,unsigned request,void *out,unsigned bytes)
{ return ciuki_devctl(*(int *)ctx,request,out,bytes); }
static void *media_run(void *arg)
{
    desk_worker_role("media");
    struct desktop *d=arg; int fd=media_worker.initial_fd;
    for (;;) {
        pthread_mutex_lock(&media_worker.lock);
        while (!media_worker.pending && !media_worker.stopping)
            pthread_cond_wait(&media_worker.changed,&media_worker.lock);
        if (media_worker.stopping) { pthread_mutex_unlock(&media_worker.lock); break; }
        unsigned serial=media_worker.requested;
        int lowres=media_worker.lowres_request;
        media_worker.lowres_request=0;
        media_worker.pending=0; media_worker.busy=1;
        pthread_mutex_unlock(&media_worker.lock);
        struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
        /* fx-ntfsbeta round 2: 26 records of 224 bytes; the one worker
         * thread keeps them static, off its stack. */
        static struct ciuki_media_volume volumes[26];
        memset(volumes,0,sizeof(volumes));
        struct ciuki_media_cd_state cd_states[4]={0};
        struct lr_disk_sample spaces[26]={0};
        observer_open(&fd,"/dev/media");
        __atomic_store_n(&media_worker.fd,fd,__ATOMIC_RELEASE);
        int observed=fd>=0 && !ciuki_devctl(fd,MEDIA_GET_STATE,&state,sizeof(state));
        int ok=observed;
        for (unsigned i=3;ok && i<26;i++) {
            volumes[i]=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=sizeof(volumes[i]),.drive=i};
            if (ciuki_devctl(fd,MEDIA_GET_VOLUME,&volumes[i],sizeof(volumes[i]))) ok=0;
        }
        for (unsigned i=0;ok && i<4;i++) {
            cd_states[i]=(struct ciuki_media_cd_state){.version=1,.size=sizeof(cd_states[i]),.slot=i};
            if (ciuki_devctl(fd,MEDIA_CD_STATE,&cd_states[i],sizeof(cd_states[i]))) ok=0;
        }
        /* ER-6: cached free counts only, outside the UI/mailbox lock. */
        if (lowres && observed) for (unsigned i=2;i<26;i++)
            lr_read_space(&spaces[i],i,&state,lowres_media_query,&fd);
        if (!ok) { __atomic_store_n(&media_worker.fd,-1,__ATOMIC_RELEASE); observer_close(&fd); }
        pthread_mutex_lock(&media_worker.lock);
        media_worker.state=state; memcpy(media_worker.volumes,volumes,sizeof(volumes));
        memcpy(media_worker.cd_states,cd_states,sizeof(cd_states));
        media_worker.observed=observed; media_worker.ok=ok;
        media_worker.completed=serial; media_worker.ready=1; media_worker.busy=0;
        if (lowres && observed) {
            memcpy(media_worker.lowres_spaces,spaces,sizeof(spaces)); media_worker.lowres_ready=1;
        }
        pthread_mutex_unlock(&media_worker.lock);
        desk_wake(d);
    }
    __atomic_store_n(&media_worker.fd,-1,__ATOMIC_RELEASE);
    observer_close(&fd);
    return NULL;
}
static int media_read(struct desktop *d)
{
    if (power_cleanup_busy()) return 0;
    if (d->power.state) return 0;
    /* fx-desk-threads: EAGAIN (no thread slot yet) is retried a second
     * later without a notice; only another error disables it. */
    static uint64_t media_retry_ns;
    if (!media_worker.started && !media_worker.failed && monotonic()>=media_retry_ns) {
        media_worker.stopping=media_worker.pending=media_worker.busy=media_worker.ready=0;
        media_worker.commit=0; media_worker.confirm_pending=0;
        media_worker.initial_fd=d->wake ? d->media_fd : -1;
        int error=pthread_create(&media_worker.thread,NULL,media_run,d);
        if (error==EAGAIN) media_retry_ns=monotonic()+1000000000ull;   /* d->media_fd stays the desktop's */
        else if (error) { media_worker.failed=1; desk_shell_notify_error(d,_("Disc and removable media changes are not shown"),error); }
        else {
            media_worker.started=1;
            if (d->wake) d->media_fd=-1;
            else observer_close(&d->media_fd);
        }
    }
    if (!media_worker.started) return 0;
    /* Polling and submissions never wait for a busy mailbox. */
    if (media_lock()) return 0;
    if (media_worker.rescan || (!media_worker.pending && !media_worker.busy && !media_worker.ready)) {
        media_worker.rescan=0; media_worker.ready=0;
        media_worker.requested++; media_worker.pending=1;
        pthread_cond_signal(&media_worker.changed);
    }
    pthread_mutex_unlock(&media_worker.lock);
    return 1;
}
static void media_poll(struct desktop *d)
{
    if (d->power.state || !media_worker.started || media_lock()) return;
    int ready=media_worker.ready, observed=media_worker.observed, ok=media_worker.ok;
    unsigned serial=media_worker.completed;
    if (serial < media_worker.requested) ready=0;
    struct ciuki_media_state state=media_worker.state;
    static struct ciuki_media_volume volumes[26]; /* fx-ntfsbeta round 2: UI thread only, off the stack */
    struct ciuki_media_cd_state cd_states[4];
    if (ready) { memcpy(volumes,media_worker.volumes,sizeof(volumes)); memcpy(cd_states,media_worker.cd_states,sizeof(cd_states)); media_worker.ready=0; }
    pthread_mutex_unlock(&media_worker.lock);
    if (!ready) return;
    /* A failed snapshot closes the watched description. Forget its confirmed
     * readiness support so the timed fallback can open and validate a new one. */
    if (!ok) media_events=-1;
    /* fx-endsave: a disc that disappears because its drive was quarantined
     * is a drive error. The CD states are read after the media state in the
     * same snapshot, so the fault that removed the disc is already visible. */
    if (ok) d->sh.media_fault=desk_media_fault_mask(cd_states,4);
    /* An unavailable observation never fabricates an eject. */
    if (observed) desk_shell_media_update(d,&state);
    if (ok) { desk_shell_media_labels(d,volumes); desk_autoplay_update(d,volumes); desk_autoplay_cd_update(d,cd_states); }
    if (media_worker.commit && serial>=media_worker.commit) {
        media_worker.commit=0; media_worker.confirm_pending=0;
        struct desk_autoplay *a=&d->sh.autoplay;
        const struct ciuki_media_volume *v=&media_worker.confirmation;
        int same=a->open && a->active.drive==v->drive && a->active.generation==v->generation && !strcmp(a->active.id,v->id);
        if (same && ok) {
            a->selected=media_worker.choice; a->always=media_worker.always; a->want_commit=1;
        } else if (same) desk_shell_notice(d,_("AutoPlay"),_("The media could not be checked. Please try again."),1);
    }
}
static int media_busy(void)
{
    if (!media_worker.started) return 0;
    if (media_lock()) return 1;
    int busy=media_worker.busy || media_worker.pending;
    pthread_mutex_unlock(&media_worker.lock);
    return busy;
}
static void media_stop(void)
{
    if (!media_worker.started) return;
    pthread_mutex_lock(&media_worker.lock);
    media_worker.stopping=1; pthread_cond_signal(&media_worker.changed);
    pthread_mutex_unlock(&media_worker.lock);
    pthread_join(media_worker.thread,NULL);
    media_worker.started=0;
}
static void media_remove_result(struct desktop *d,struct ciuki_media_remove r,int optical,int e,const char *reason)
{
    /* The successful command already proves this generation was detached.
     * Apply that fact before the success notice; its later worker observation
     * must not replace the notice with a duplicate detach notification. */
    if (!e && r.drive<26 && d->sh.media.generation[r.drive]==r.generation) {
        struct ciuki_media_state state=d->sh.media;
        state.removable_mask&=~(1u<<r.drive);
        /* fx-emptydrive: the CD-ROM drive keeps its letter after an eject. */
        state.type[r.drive]=optical ? CIUKI_MEDIA_OPTICAL : CIUKI_MEDIA_SAFE_REMOVED;
        desk_shell_media_update(d,&state);
    }
    d->now_ns=monotonic();
    media_worker.rescan=1; media_read(d);
    d->now_ns=monotonic();
    if (e==EBUSY) desk_shell_notify(d,_("Drive is in use"),reason,DU_DLG_ICON_WARNING,SH_NOTIFY_DETAILS);
    else if (e) desk_shell_notify_error(d,_("Media removal failed"),e);
    else desk_shell_notify(d,_("Removable media"),optical ? _("The disc has been ejected.") : _("It is safe to unplug the USB device."),DU_DLG_ICON_INFO,SH_NOTIFY_MEDIA);
}
static struct {
    struct cp_job job;
    struct ciuki_media_remove request;
    struct ciuki_media_blockers blockers;
    int error,optical,have_blockers;
} removal;
static int media_remove_busy(void) { return removal.job.started; }
static void media_remove_work(void *unused)
{
    (void)unused; desk_worker_role("media-remove");
    int fd=-1; observer_open(&fd,"/dev/media");
    removal.error=fd<0 ? errno : 0; removal.have_blockers=0;
    if (fd>=0) {
        if (ciuki_devctl(fd,MEDIA_SAFE_REMOVE,&removal.request,sizeof(removal.request))) removal.error=errno;
        if (removal.error==EBUSY) {
            removal.blockers=(struct ciuki_media_blockers){.version=CIUKI_MEDIA_VERSION,.size=sizeof(removal.blockers),
                .drive=removal.request.drive,.generation=removal.request.generation};
            removal.have_blockers=!ciuki_devctl(fd,MEDIA_GET_BLOCKERS,&removal.blockers,sizeof(removal.blockers));
        }
        observer_close(&fd);
    }
}
static void media_remove_poll(struct desktop *d)
{
    if (!cp_job_ready(&removal.job)) return;
    cp_job_finish(&removal.job);
    char reason[320];
    desk_media_blocker_text(reason,sizeof(reason),removal.have_blockers ? &removal.blockers : NULL,desk_media_notice_body(d->width,d->height));
    media_remove_result(d,removal.request,removal.optical,removal.error,reason);
}
static void media_remove(struct desktop *d)
{
    if (removal.job.started || (d->power.state && d->power.prepared)) return;
    removal.request=(struct ciuki_media_remove){CIUKI_MEDIA_VERSION,sizeof(removal.request),(uint32_t)d->sh.want_remove,d->sh.remove_generation};
    removal.optical=removal.request.drive<26 && d->sh.media.type[removal.request.drive]==CIUKI_MEDIA_OPTICAL;
    if (d->wake) {
        int e=cp_job_start(&removal.job,media_remove_work,NULL,d->wake,d->wake_ctx);
        if (e) desk_shell_notify_error(d,_("The device cannot be stopped"),e);
        d->sh.want_remove=0; return;
    }
    /* Synchronous adapter for isolated host models without an event loop. */
    d->sh.want_remove=0; media_remove_work(NULL);
    char reason[320];
    desk_media_blocker_text(reason,sizeof(reason),removal.have_blockers ? &removal.blockers : NULL,desk_media_notice_body(d->width,d->height));
    media_remove_result(d,removal.request,removal.optical,removal.error,reason);
}
/* Queue the pending key-applied master (fx-9b); 1 while it is not saved. */
static int master_candidate_save(int fd)
{
    if (ec_candidate<0 || ec_candidate==last_ec_preference) return 0;
    if (!settings_writer_started) return 0;
    if (cfg_writer_busy(&settings_writer)) return 1;
    struct mixer_job job=mixer_pending; job.fd=fd; job.master=ec_candidate_master; job.save_only|=1; job.mask|=1;
    if (!mixer_submit(&job)) last_ec_preference=ec_candidate;
    return 1;
}
/* fx-9b: the kernel's current key-applied master becomes the candidate at
 * once (shutdown: no quiet period is left to wait for). */
static void master_candidate_latest(struct desktop *d)
{
    if (d->mixer_fd<0) return;
    struct ciuki_mixer_master m={.version=CIUKI_AUDIO_VERSION,.size=sizeof(m)};
    if (ciuki_devctl(d->mixer_fd,MIXER_GET_MASTER,&m,sizeof(m)) || m.save_state!=CIUKI_MIXER_UNSAVED || m.save_error) return;
    int32_t packed=ciuki_master_pack(m.left,m.right,m.mute);
    if (packed!=ec_candidate && packed!=last_ec_preference) { ec_candidate=packed; ec_candidate_ns=d->now_ns; ec_candidate_master=m; }
}
static void mixer_read(struct desktop *d)
{
    if (power_cleanup_busy()) return;
    if (d->power.state && d->power.prepared) return;
    int old_volume=d->sh.volume, old_muted=d->sh.muted, old_state=d->sh.mixer_state;
    int fd=d->mixer_fd;
    if (fd<0) {
        fd=d->mixer_observer_fd;
        if (fd<0) {
            if (d->wake) observer_repair_submit(d,1,-1);
            else fd=observer_open(&d->mixer_observer_fd,"/dev/mixer");
        }
    }
    struct ciuki_mixer_master m={.version=CIUKI_AUDIO_VERSION,.size=sizeof(m)};
    /* f1-100: no periodic hardware (EC) reads; the popup's open (want_reload
     * bit 8) asks the kernel for one on the control handle, the plain read
     * follows otherwise. */
    int refreshed=(d->sh.want_reload&8) && d->mixer_fd>=0 && fd==d->mixer_fd &&
        !ciuki_devctl(fd,MIXER_REFRESH_MASTER,&m,sizeof(m));
    if (fd<0 || (!refreshed && ciuki_devctl(fd,MIXER_GET_MASTER,&m,sizeof(m))<0)) {
        d->sh.mixer_state=-1;
        if (d->wake) observer_repair_submit(d,1,d->mixer_observer_fd);
        else observer_close(&d->mixer_observer_fd);
        /* fx-26: a description that cannot be read would stay readable:
         * back to the 250 ms observation rather than a busy loop. */
        if (fd>=0 && mixer_events>0) mixer_events=0;
    }
    else {
        d->sh.mixer_state=d->mixer_fd>=0 ? 2 : 1;
        if (m.save_state!=CIUKI_MIXER_UNSAVED || m.save_error) last_ec_preference=ec_candidate=-1;
        if (!d->sh.volume_drag && !d->sh.want_mixer) {
            d->sh.volume=(int)((m.left+m.right)/2); d->sh.muted=m.mute!=0;
            int32_t packed=ciuki_master_pack(m.left,m.right,m.mute);
            if (m.save_state==CIUKI_MIXER_UNSAVED && !m.save_error && packed!=last_ec_preference) {
                if (packed!=ec_candidate) { ec_candidate=packed; ec_candidate_ns=d->now_ns; ec_candidate_master=m; }
                else if (d->now_ns-ec_candidate_ns>=MASTER_QUIET_NS && !d->power.state && !d->mixer_reply_active) master_candidate_save(fd);
            }
        }
    }
    if (old_volume!=d->sh.volume || old_muted!=d->sh.muted || old_state!=d->sh.mixer_state) {
        if (old_state>0 && d->sh.mixer_state>0 && (old_volume!=d->sh.volume || old_muted!=d->sh.muted)) {
            char text[64]; snprintf(text,sizeof(text),d->sh.muted ? _("Volume: %d%% (muted)") : _("Volume: %d%%"),d->sh.volume);
            desk_shell_notify(d,_("Volume"),text,DU_DLG_ICON_INFO,SH_NOTIFY_VOLUME);
        }
        desk_shell_volume_damage(d);
    }
}
static void mixer_write(struct desktop *d)
{
    if (d->mixer_fd<0) { mixer_read(d); return; }
    int e=mixer_apply(d,(uint32_t)d->sh.volume,(uint32_t)d->sh.volume,(uint32_t)(d->sh.muted!=0));
    if (e==-EAGAIN) { d->sh.want_mixer=1; return; }
    if (e) {
        desk_shell_notify_error(d,_("Volume change failed"),e);
    }
}
/* fx-26: the kernel reports master changes through poll() on the mixer
 * description (POLLIN until it is read again; Windows 98: the mixer driver's
 * MM_MIXM_CONTROL_CHANGE to the tray's mixerOpen callback window), so a key,
 * a refresh or another program's change is read on the loop turn it wakes
 * and drawn on the next frame. -1 not yet known, 1 reported, 0 the kernel
 * refuses (POLLNVAL): the 250 ms observation remains the fallback. With
 * events the only deadline left is the quiet-period save of a key-applied
 * master (MASTER_QUIET_NS after the last change, retried every 250 ms while
 * the settings writer is busy). */
static int mixer_watch_fd(const struct desktop *d)
{
    if (!d->shell || d->sh.gate || d->power.state || !mixer_events) return -1;
    return d->mixer_fd>=0 ? d->mixer_fd : d->mixer_observer_fd;
}
int desk_sound_report(struct desktop *d,const struct ciuki_sound_event *event)
{
    int fd=d->mixer_fd>=0 ? d->mixer_fd : d->mixer_observer_fd;
    struct ciuki_sound_event e=*event;
    return fd<0 ? -1 : ciuki_devctl(fd,MIXER_REPORT_SOUND,&e,sizeof(e));
}
static void sound_notifications(struct desktop *d)
{
    int fd=d->mixer_fd>=0 ? d->mixer_fd : d->mixer_observer_fd;
    if (fd<0 || !d->shell || d->sh.gate) return;
    static unsigned last_effect=UINT32_MAX;
    unsigned effect=(d->sh.cfg.access.sentry&ACC_ON) ? d->sh.cfg.access.sentry_dos : 0;
    if (effect!=last_effect) {
        struct ciuki_sentry_policy p={.version=1,.size=sizeof(p),.effect=effect};
        if (!ciuki_devctl(fd,MIXER_SET_SENTRY,&p,sizeof(p))) last_effect=effect;
    }
    for (unsigned i=0;i<16;i++) {
        struct ciuki_sound_event e={.version=1,.size=sizeof(e)};
        if (ciuki_devctl(fd,MIXER_GET_SOUND,&e,sizeof(e)) || !e.kind) break;
        /* Desktop alerts already carry their meaningful G25 caption. */
        if (e.pid!=d->self_pid && desk_access_program_sound) desk_access_program_sound(d,&e);
    }
}
static void mixer_poll(struct desktop *d,uint64_t now,uint64_t *next)
{
    if (!d->shell || d->sh.gate || d->power.state) return;
    if (mixer_events>0) {
        if (ec_candidate<0 || ec_candidate==last_ec_preference) { *next=UINT64_MAX; return; }
        uint64_t due=ec_candidate_ns+MASTER_QUIET_NS;
        if (*next==UINT64_MAX || *next<due) *next=due;
        if (now>=*next) { *next=now+250000000ull; d->sh.want_reload|=4; }
        return;
    }
    if (now>=*next) {
        *next=now+250000000ull;
        d->sh.want_reload|=4;
    }
}
/* The media worker's description is readable after a namespace, CD-media
 * or USB-error change; polled only while the worker is idle, so a pending
 * query never spins the loop. */
static int media_watch_fd(const struct desktop *d)
{
    if (!d->shell || d->sh.gate || d->power.state || !media_worker.started || !media_events) return -1;
    if (pthread_mutex_trylock(&media_worker.lock)) return -1;
    int idle=!media_worker.pending && !media_worker.busy && !media_worker.ready;
    pthread_mutex_unlock(&media_worker.lock);
    return idle ? __atomic_load_n(&media_worker.fd,__ATOMIC_ACQUIRE) : -1;
}
/* After poll(): what the two watch entries reported. */
static void watch_result(struct desktop *d,int mixer_revents,int media_revents)
{
    if (mixer_revents>=0) {
        if (mixer_revents&POLLNVAL) mixer_events=0;
        else { if (mixer_events<0) mixer_events=1; if (mixer_revents&POLLIN) d->sh.want_reload|=4; }
    }
    if (media_revents>=0) {
        if (media_revents&(POLLNVAL|POLLERR|POLLHUP)) d->media_events_on=media_events=0;
        else {
            if (media_events<0) media_events=1;
            if (media_revents&POLLIN) { media_worker.rescan=1; d->sh.want_reload|=32; }
            d->media_events_on=media_events;
        }
    }
}
static void system_read(struct desktop *d)
{
    static uint8_t buffer[CIUKI_PROC_LIST_MIN+CIUKI_PROCESS_MAX*sizeof(struct ciuki_proc_record)];
    int n=ciuki_proc_list(buffer,sizeof(buffer));
    d->sh.system_valid=0;
    if (n>0) {
        struct ciuki_proc_system sys;
        memcpy(&sys,buffer,sizeof(sys));
        if (sys.version==CIUKI_PROC_VERSION && sys.tick_hz) {
            d->sh.mem_total_k=(uint64_t)sys.usable_pages*4u; d->sh.mem_free_k=(uint64_t)sys.free_pages*4u;
            d->sh.processes=sys.processes; d->sh.uptime_s=(uint32_t)(sys.total_ticks/sys.tick_hz);
            d->sh.system_valid=1;
        }
    }
    struct utsname u;
    if (!uname(&u)) snprintf(d->sh.cpu_name,sizeof(d->sh.cpu_name),"%.40s",u.machine);
}
/* fx-aboutui: the About window's machine summary. The inventory (call 76), the display adapter (call
 * 71) with the hardware-id table that names PCI devices (as Control Panel does) and the space of C:
 * (MEDIA_GET_SPACE, a cached count) are read once when the window opens; memory and uptime follow every
 * refresh. The 40 KiB inventory and the 400 KiB table are heap storage, never a frame. */
static char *about_hwids(void)
{
    FILE *f=fopen("/system/hwids/pci-ids.json","rb");
    char *db=NULL;
    if (!f) return NULL;
    if (!fseek(f,0,SEEK_END)) {
        long n=ftell(f);
        if (n>0 && n<=400*1024 && !fseek(f,0,SEEK_SET) && (db=malloc((size_t)n+1))) {
            if (fread(db,1,(size_t)n,f)==(size_t)n) db[n]=0; else { free(db); db=NULL; }
        }
    }
    fclose(f);
    return db;
}
#ifndef __i386__
__attribute__((weak)) int ciuki_devices(struct ciuki_devices_info *info) { (void)info; errno=ENODEV; return -1; }
#endif
static void about_read(struct desktop *d)
{
    struct about_facts *f=&d->sh.about;
    f->memory_valid=d->sh.system_valid; f->memory_total_k=d->sh.mem_total_k; f->memory_free_k=d->sh.mem_free_k;
    if (d->sh.system_valid) { f->uptime_s=d->sh.uptime_s; f->uptime_ns=d->now_ns; }
    if (f->devices_read) return;
    char *db=about_hwids();
    struct ciuki_devices_info *info=calloc(1,sizeof(*info));
    int ok=0;
    if (info) { info->version=CIUKI_DEVICES_VERSION; info->size=sizeof(*info); ok=!ciuki_devices(info); }
    about_facts_devices(f,ok ? info : NULL,d->sh.cpu_name,db);
    free(info);
    struct ciuki_display_info *display=calloc(1,sizeof(*display));
    int shown=0;
    if (display) { display->version=CIUKI_DISPLAY_VERSION; display->size=sizeof(*display); shown=!ciuki_display_query(display) && display->mode_count<=CIUKI_DISPLAY_MAX_MODES; }
    about_facts_display(f,shown ? display : NULL,db);
    free(display); free(db);
    f->disk_state=ABOUT_DISK_UNKNOWN;
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);
    if (fd>=0) {
        struct ciuki_media_space sp={.version=CIUKI_MEDIA_VERSION,.size=sizeof(sp),.drive=2};
        if (!ciuki_devctl(fd,MEDIA_GET_SPACE,&sp,sizeof(sp)) && sp.version==CIUKI_MEDIA_VERSION && sp.size==sizeof(sp) &&
            sp.cluster_bytes && sp.free_clusters<=sp.total_clusters) {
            f->disk_total=(uint64_t)sp.cluster_bytes*sp.total_clusters; f->disk_free=(uint64_t)sp.cluster_bytes*sp.free_clusters;
            f->disk_state=sp.flags&CIUKI_MEDIA_SPACE_COUNTING ? ABOUT_DISK_COUNTING : ABOUT_DISK_KNOWN;
        }
        close(fd);
    }
}
/* fx-cxnoaccel: diagnostic only, once per desktop session. Keep this hook
 * outside the range extracted by the latency host test. */
static __attribute__((unused)) void accel_notice_log(const char *text)
{
    fprintf(stderr,"[desktop] graphics-acceleration %s\n",text);
}
/* f2-92: YES only after an engine draw; before that a ready engine is
 * OK (drawing: software). These English diagnostics never create a card. */
static __attribute__((unused)) void accel_notice_text(char *out, size_t size, int accelerated, int used, const char *reason, const char *name)
{
    if (accelerated && used) snprintf(out,size,"2D acceleration: YES \xE2\x80\x94 %s",name && *name ? name : "Native driver");   /* l10n-ignore: diagnostic, kept English like the boot log */
    else if (accelerated) snprintf(out,size,"2D engine: OK (drawing: software)");   /* l10n-ignore */
    else snprintf(out,size,"2D engine: NO (%s)",reason && *reason ? reason : "unknown");   /* l10n-ignore */
}
/* The activation is asynchronous and usually decides after the first frame:
 * poll the inventory twice a second for up to 60 s; an engine that is ready
 * gets 3 s to draw before it is reported as unused. */
static struct { unsigned failures, reported; uint64_t first_ns, next_ns, ready_ns; } accel_notice_state;
/* Returns 1 when finished (logged, nothing recorded, or given up), 0 to retry. */
static int accel_notice(struct desktop *d)
{
#ifdef __i386__
    static struct ciuki_devices_info info;
    if (accel_notice_state.reported) return 1;
    if (!accel_notice_state.first_ns) accel_notice_state.first_ns=d->now_ns ? d->now_ns : 1;
    if (d->now_ns<accel_notice_state.next_ns) return 0;
    accel_notice_state.next_ns=d->now_ns+500000000ull;
    info.version=CIUKI_DEVICES_VERSION; info.size=sizeof(info);
    if (ciuki_devices(&info)) return ++accel_notice_state.failures>=3;
    static int devices_reported;   /* fx-notify: drivers missing, once a session */
    if (!devices_reported) { devices_reported=1; desk_shell_notify_devices(d,info.devices,info.count<CIUKI_DEVICES_MAX ? info.count : CIUKI_DEVICES_MAX); }
    for (unsigned i=0;i<info.count && i<CIUKI_DEVICES_MAX;i++) {
        const struct ciuki_device_record *v=&info.devices[i];
        if (v->id!=CIUKI_DEVICE_ACCELERATOR_ID) continue;
        if (!strcmp(v->reason,"pending")) return d->now_ns-accel_notice_state.first_ns>=60000000000ull;
        int ready=v->accel_ready, used=ready && v->native_used;
        if (ready && !used) {
            if (!accel_notice_state.ready_ns) accel_notice_state.ready_ns=d->now_ns ? d->now_ns : 1;
            if (d->now_ns-accel_notice_state.ready_ns<3000000000ull) return 0;
        }
        /* No driver claims the adapter (QEMU/Bochs standard VGA, unknown
         * cards): the linear framebuffer is the normal display, as Windows
         * 98's Standard Display Adapter is, so no card; Device Manager and
         * the boot log still report it. */
        if (!ready && !strcmp(v->reason,"no_driver")) return 1;
        char text[160];
        accel_notice_text(text,sizeof(text),ready,used,v->reason,v->driver_display_name);
        accel_notice_state.reported=1;
        accel_notice_log(text);
        return 1;
    }
    return d->now_ns-accel_notice_state.first_ns>=60000000000ull;
#else
    (void)d; return 1;
#endif
}
static uint32_t storage_watched;   /* drives with a scan in progress (fx-idlework: keeps the 1 s wake) */
static int storage_scan_watched(void) { return storage_watched!=0; }
/* fx-idlework: nanoseconds to the next wall-clock second or minute edge (1 ms
 * past it, so the turn that wakes reads the new value). */
static uint64_t desktop_clock_edge_ns(int seconds)
{
    struct timespec rtc;
    if (clock_gettime(CLOCK_REALTIME,&rtc) || rtc.tv_sec<0) return 1000000000ull;
    uint64_t into=seconds ? (uint64_t)rtc.tv_nsec : (uint64_t)(rtc.tv_sec%60)*1000000000ull+(uint64_t)rtc.tv_nsec;
    return (seconds ? 1000000000ull : 60000000000ull)-into+1000000ull;
}
static void storage_poll(struct desktop *d, uint64_t now)
{
#ifdef __i386__
    static uint64_t next;
    static char reported[26][80];
    static unsigned scan_seen[26], percent_seen[26];
    uint32_t watched=storage_watched;
    static int discovered;
    static struct ciuki_devices_info info;
    if (d->sh.gate || now<next) return;
    next=now+2000000000ull;
    info.version=CIUKI_DEVICES_VERSION; info.size=sizeof(info);
    if (ciuki_devices(&info)) return;
    uint32_t present=0;
    for (unsigned i=0;i<info.count && i<CIUKI_DEVICES_MAX;i++) {
        const struct ciuki_device_record *v=&info.devices[i];
        if (v->id>=0x41002 && v->id<0x4101a && !strcmp(v->driver,"fat"))
            present|=1u<<(v->id-0x41000);
    }
    for (unsigned drive=2;drive<26;drive++) if (!(present&(1u<<drive))) reported[drive][0]=0;
    uint32_t candidates=present|watched|(discovered ? 0u : 0x03fffffcu);
    discovered=1; /* also announce checks completed before the desktop opened */
    for (unsigned drive=2;drive<26;drive++) if (candidates&(1u<<drive)) {
        struct ciuki_scan_progress scan;
        if (ciuki_scan_progress(drive,CIUKI_SCAN_QUERY,&scan) || !scan.state) {
            watched&=~(1u<<drive);scan_seen[drive]=percent_seen[drive]=0;continue;
        }
        watched|=1u<<drive;
        if (scan_seen[drive]==scan.state && percent_seen[drive]==scan.percent) continue;
        scan_seen[drive]=scan.state;percent_seen[drive]=scan.percent;
        char text[260],key[16]; const char *label; const char *verb;
        if (scan.state==CIUKI_SCAN_CHECKING) {
            snprintf(text,sizeof(text),_("ScanDisk is checking drive %c: - %u%%.\nThis drive is read-only until the check finishes. You can keep using other drives."),'A'+drive,scan.percent);
            label=_("Skip");verb="skip";
        } else if (scan.state==CIUKI_SCAN_SKIPPED && scan.percent>=100) {
            /* fx-diskresize: Skip omits the repair only (Windows 98 AutoScan);
             * the consistent drive is writable, checked again next start. */
            snprintf(text,sizeof(text),_("ScanDisk was skipped for drive %c:.\nThe drive passed the quick consistency check and can be used normally. ScanDisk will offer to check it again at the next start."),'A'+drive);
            label=_("ScanDisk");verb="open";
        } else if (scan.state==CIUKI_SCAN_SKIPPED) {
            snprintf(text,sizeof(text),_("ScanDisk was skipped for drive %c:.\nA quick consistency check is running - %u%%. The drive becomes writable when it finishes. Click ScanDisk to repair it instead."),'A'+drive,scan.percent);
            label=_("ScanDisk");verb="start";
        } else if (scan.state==CIUKI_SCAN_READY) {
            snprintf(text,sizeof(text),_("ScanDisk has finished checking drive %c:.\nYou can now save files to this drive."),'A'+drive);
            label=_("Open");verb="open";
        } else {
            snprintf(text,sizeof(text),_("ScanDisk could not finish checking drive %c:.\nThis drive stays read-only. Open ScanDisk to review the problem."),'A'+drive);
            label=_("ScanDisk");verb="open";
        }
        snprintf(key,sizeof(key),"%s:%c",verb,'A'+drive);
        desk_shell_notify_system(d,SH_NOTIFY_SCANDISK,NC_NORMAL,_("ScanDisk"),text,key,label);
        if (scan.state==CIUKI_SCAN_READY || (scan.state==CIUKI_SCAN_SKIPPED && scan.percent>=100)) watched&=~(1u<<drive);
    }
    storage_watched=watched;
    for (unsigned i=0;i<info.count && i<CIUKI_DEVICES_MAX;i++) {
        const struct ciuki_device_record *v=&info.devices[i];
        if (v->id<0x41002 || v->id>=0x4101a || strcmp(v->driver,"fat")) continue;
        unsigned drive=v->id-0x41000;
        if (watched&(1u<<drive)) continue;
        if (!strcmp(reported[drive],v->reason)) continue;
        snprintf(reported[drive],sizeof(reported[drive]),"%s",v->reason);
        char text[200];
        snprintf(text,sizeof(text),_("%s\n%s\nChanges cannot be saved to this volume."),v->name,v->reason);
        desk_shell_notify(d,_("Storage is read-only"),text,DU_DLG_ICON_ERROR,SH_NOTIFY_DETAILS);
        break;
    }
#else
    (void)d; (void)now;
#endif
}
void desk_storage_scan(struct desktop *d,unsigned drive,unsigned action)
{
#ifdef __i386__
    struct ciuki_scan_progress scan;
    if (ciuki_scan_progress(drive,action,&scan))
        desk_shell_notify(d,_("ScanDisk"),_("The drive is busy or you do not have permission to change this check. Please try again."),DU_DLG_ICON_ERROR,SH_NOTIFY_DETAILS);
#else
    (void)d;(void)drive;(void)action;
#endif
}
static int run_submit(struct desktop *,const char *);
static void links_service(struct desktop *);
static int run_history_idle(void);
static int run_history_drain(struct desktop *);
static const char *run_environment(void *ctx,const char *name)
{
    (void)ctx;
    extern char **environ;
    size_t n=strlen(name);
    for (char **p=environ;p && *p;p++) if (!strncasecmp(*p,name,n) && (*p)[n]=='=') return *p+n+1;
    if (!strcasecmp(name,"windir") || !strcasecmp(name,"SystemRoot")) return "C:\\WINDOWS";
    if (!strcasecmp(name,"COMSPEC")) return "C:\\DOS\\COMMAND.COM";
    return NULL;
}
static __attribute__((noinline)) int run_command(struct desktop *d,char *line)
{
    desk_run_trim(line);
    char expanded[DESK_RUN_MAX],target[260],arguments[DESK_RUN_MAX];
    int error=desk_run_expand(line,expanded,sizeof(expanded),run_environment,NULL);
    if (!error) error=desk_run_split(expanded,target,arguments);
    if (error) { desk_run_result(d,line,error); return error; }
    char native[FM_PATH];
    if (target[0] && target[1]==':' && !fm_posix_path(native,target) && strlen(native)<sizeof(target)) strcpy(target,native);
    const char *test_name=desk_test_program_name(target);
    const char *name=test_name ? test_name : !strncasecmp(target,"/Programs/",10) ? target+10 : target;
    for (unsigned k=0;k<d->program_count;k++) if (!strcasecmp(d->programs[k].name,name)) {
        name=d->programs[k].name;
        char *args[6]; int count=fm_launch_arguments(arguments,args,6);
        if (count<0) { desk_run_result(d,line,count); return count; }
        desk_launch_origin(d,DESK_LAUNCH_RUN,name);
        snprintf(d->launch_request.run_command,sizeof(d->launch_request.run_command),"%s",line);
        int pid=count ? desk_task_launch_args(d,name,(const char *const *)args,(unsigned)count) : desk_task_launch(d,name,NULL);
        if (pid>0 && d->shell_test && d->shell_stage<=1 && !strcmp(name,"demo")) {
            d->shell_pid=(uint32_t)pid; d->shell_stage=2;
        }
        if (pid>0) desk_run_remember(d,line);
        if (pid) desk_run_result(d,line,pid<0 ? pid : 0);
        if (!pid) snprintf(d->notice,sizeof(d->notice),_("Starting %.32s"),name);
        return pid;
    }
    int result=run_submit(d,line);
    if (result<0) desk_run_result(d,line,result);
    return result;
}
/* Shared by --launch and the Programs menu: a bare launch carries no payload. */
static void startup_launch(struct desktop *d,const char *name)
{
    d->action=-1;
    for (unsigned i=0;i<d->program_count;i++) if (!strcmp(d->programs[i].name,name)) d->action=(int)i;
    if (d->action<0) snprintf(d->notice,sizeof(d->notice),_("%.40s is not in Applications"),name);
}
/* fx-selftest (docs/design/self-test.md): on a T self-test boot the kernel's
 * inventory row 0x7F000 asks for one DOS box ("launch-dosbox", once per
 * generation) and finally carries "Self-test complete: N passed, M failed,
 * K skipped" (or "Self-test stalled in <check>"), shown as a dialog. */
static struct { int boot; uint32_t launched, shown, backup, frames; uint64_t next_ns; } selftest_view;
#ifdef __i386__
/* sec-user-06 (S2-6): "registry-backup" asks for one synchronous Registry
 * Checker backup through the SYSTEM registry broker, the request the
 * desktop's start-up backup shares (fx-w32fix round 2: a background job's
 * deadline, REG_RPC_BACKGROUND_MS, not the interactive 5 s). The answer is a debug-log
 * line the kernel hands to the running self-test check (selftest.h). An
 * account that is not an administrator gets EPERM from the broker. */
static struct cp_job selftest_registry_job;
static void selftest_registry_backup_work(void *unused)
{
    (void)unused; desk_worker_role("registry-backup");
    struct rc_backup made; memset(&made,0,sizeof(made));
    uint64_t t0=monotonic();
    int e=rc_backup("","Self-test",   /* l10n-ignore: backup label */(int64_t)time(NULL),false,&made);
    uint64_t ms=(monotonic()-t0)/1000000ull;
    char line[160];
    int n=snprintf(line,sizeof(line),"[selftest] registry_backup backup_ms=%llu result=%d bytes=%u files=%u",
                   (unsigned long long)ms,e,e ? 0u : (unsigned)made.bytes,e ? 0u : (unsigned)made.files);
    if (n>0 && n<(int)sizeof(line)) (void)ciuki_raw_debug_write((uint32_t)(uintptr_t)line,(uint32_t)n,0,0,0,0);
}
static void selftest_registry_backup(struct desktop *d)
{
    int e=cp_job_start(&selftest_registry_job,selftest_registry_backup_work,NULL,d->wake,d->wake_ctx);
    if (e) {
        char line[128]; int n=snprintf(line,sizeof(line),"[selftest] registry_backup backup_ms=0 result=%d bytes=0 files=0",e);
        if (n>0 && n<(int)sizeof(line)) (void)ciuki_raw_debug_write((uint32_t)(uintptr_t)line,(uint32_t)n,0,0,0,0);
    }
}
#endif
/* fx-selftest2: one step of a running display script per service turn,
 * before the frame decision; its answer is a "[selftest] " debug line. */
static int selftest_frames_running(void)
{
#ifdef __i386__
    /* fx-area-selftest: a script the trial self-test driver started runs too. */
    return (selftest_view.boot || (desk_areatest_frames_pending && desk_areatest_frames_pending())) && desk_selftest_kind();
#else
    return 0;
#endif
}
static void selftest_frames_turn(struct desktop *d)
{
#ifdef __i386__
    if (!selftest_frames_running()) return;
    char line[240];
    int n=desk_selftest_turn(d,monotonic(),line,sizeof(line));
    if (n>0 && desk_areatest_frames_pending && desk_areatest_frames_pending()) desk_areatest_frames_answer(d,line,(size_t)n);
    else if (n>0) (void)ciuki_raw_debug_write((uint32_t)(uintptr_t)line,(uint32_t)n,0,0,0,0);
#else
    (void)d;
#endif
}
static void selftest_poll(struct desktop *d)
{
#ifdef __i386__
    if (cp_job_ready(&selftest_registry_job)) cp_job_finish(&selftest_registry_job);
    if (!selftest_view.boot || d->now_ns<selftest_view.next_ns) return;
    selftest_view.next_ns=d->now_ns+500000000ull;
    static struct ciuki_devices_info info;
    info.version=CIUKI_DEVICES_VERSION; info.size=sizeof(info);
    if (ciuki_devices(&info)) return;
    for (unsigned i=0;i<info.count && i<CIUKI_DEVICES_MAX;i++) {
        const struct ciuki_device_record *v=&info.devices[i];
        if (v->id!=0x7F000u || strcmp(v->driver,"selftest")) continue;
        if (!strcmp(v->reason,"launch-dosbox")) {
            if (selftest_view.launched!=v->generation) { selftest_view.launched=v->generation; startup_launch(d,"dosbox"); }
        } else if (!strcmp(v->reason,"registry-backup")) {   /* sec-user-06 */
            if (selftest_view.backup!=v->generation) { selftest_view.backup=v->generation; selftest_registry_backup(d); }
        } else if (!strcmp(v->reason,"accel-state") || !strcmp(v->reason,"frame-test")) {   /* fx-selftest2 */
            if (selftest_view.frames!=v->generation) {
                selftest_view.frames=v->generation;
                desk_selftest_begin(d,v->reason[0]=='a' ? DESK_SELFTEST_ACCEL : DESK_SELFTEST_FRAMES,d->now_ns);
            }
        } else if (!strncmp(v->reason,"Self-test ",10) && selftest_view.shown!=v->generation) {
            selftest_view.shown=v->generation;
            char text[200];
            snprintf(text,sizeof(text),_("%s.\nThe full report is SELFTEST.LOG in the system Logs folder."),v->reason);
            desk_shell_notice_class(d,_("CiukiOS self-test"),text,
                strstr(v->reason," 0 failed") ? DU_DLG_ICON_INFO : DU_DLG_ICON_WARNING);
        }
        break;
    }
#else
    (void)d;
#endif
}
/* f3-61 f3:vm-game: one Programs > Games entry launched at startup through
 * the menu's own path, optionally asserting --dos-kernel=unified. */
static int startup_game_index=-1;
static const char *startup_game_kernel;
static int launch_pending(struct desktop *d)
{
    if (d->action<0 && startup_game_index>=0) {
        int index=startup_game_index; startup_game_index=-1;
        return desk_launch_game(d,index,startup_game_kernel);
    }
    if (d->action<0) return desk_autoplay_launch(d);
    unsigned selected=(unsigned)d->action; d->action=-1;
    int pid=selected<d->program_count ? desk_task_launch(d,d->programs[selected].name,NULL) : -ENOENT;
    if (pid<0) {
        desk_shell_notify_error(d,_("Program did not start"),-pid);
    } else if (d->shell_test && d->shell_stage==1 && !strcmp(d->programs[selected].name,"demo")) {
        d->shell_pid=(uint32_t)pid; d->shell_stage=2;
    } else if (d->tasks_test && d->tasks_stage==0 && !strcmp(d->programs[selected].name,"tasks")) {
        d->tasks_pid=(uint32_t)pid; d->tasks_stage=1;
    } else if (d->app_test && !d->app_pid && !strcmp(d->programs[selected].name,desk_app_program(d->app_test))) {
        d->app_pid=(uint32_t)pid;
    }
    return pid;
}
/* Strong native bindings are linked by build_desktop.py; host shell replays
 * keep their existing isolated platform. */
/* G30: the scheduled-tasks service is linked by build_desktop.py (schedsvc.c); host replays run without it. */
__attribute__((weak)) int desk_schedsvc_start(struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) void desk_schedsvc_tick(struct desktop *d) { (void)d; }
/* fx-pointprint c20: the winspool relay's desktop side (printconn.c); host replays run without it. */
__attribute__((weak)) void desk_printconn_tick(struct desktop *d) { (void)d; }
__attribute__((weak)) void desk_printconn_exited(struct desktop *d, uint32_t pid, int status) { (void)d; (void)pid; (void)status; }
/* fx-sshcmd round 2: the same-user console bridge (console_bridge_desktop.c); host replays run without it. */
__attribute__((weak)) int desk_console_bridge_start(struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) void desk_console_bridge_tick(struct desktop *d) { (void)d; }
__attribute__((weak)) void desk_schedsvc_exited(struct desktop *d, uint32_t pid, int status)
{ (void)d; (void)pid; (void)status; }
__attribute__((weak)) void desk_resources_poll(struct desktop *d) { (void)d; }
/* fx-cardbus round 2: pccard.c (the SHELL list); a host model without it has no PC Card control. */
__attribute__((weak)) void desk_pccard_service(struct desktop *d) { (void)d; }
__attribute__((weak)) uint64_t desk_pccard_deadline(const struct desktop *d) { (void)d; return UINT64_MAX; }
__attribute__((weak)) int desk_pccard_idle(void) { return 1; }
__attribute__((weak)) int desk_v3_fixture_active(void) { return 0; }
__attribute__((weak)) int desk_v3_fixture_begin(struct desktop *d) { (void)d; return -ENOSYS; }
__attribute__((weak)) void desk_v3_fixture_tick(struct desktop *d) { (void)d; }
__attribute__((weak)) void desk_dialogs_fixture_tick(struct desktop *d) { (void)d; }
__attribute__((weak)) int desk_dialogs_fixture_active(void) { return 0; }
__attribute__((weak)) int desk_dialogs_fixture_begin(struct desktop *d) { (void)d; return -ENOSYS; }
__attribute__((weak)) void desk_upper_fixture_tick(struct desktop *d) { (void)d; }
__attribute__((weak)) int desk_upper_fixture_active(void) { return 0; }
__attribute__((weak)) int desk_upper_fixture_begin(struct desktop *d) { (void)d; return -ENOSYS; }
__attribute__((weak)) int desk_media_fixture_begin(struct desktop *d) { (void)d; return -ENOSYS; }
__attribute__((weak)) int desk_w32_fixture_active(void) { return 0; }
__attribute__((weak)) int desk_w32_fixture_ready(void) { return 0; }
__attribute__((weak)) int desk_w32_fixture_begin(struct desktop *d,const char *name) { (void)d; (void)name; return -ENOSYS; }
__attribute__((weak)) void desk_w32_fixture_tick(struct desktop *d) { (void)d; }
void desk_v3_fixture_report(const char *line)
{ (void)ciuki_raw_probe_report(CU_PTR(line),(uint32_t)strlen(line),0,0,0,0); }
__attribute__((weak)) int desk_w32_start(struct desktop *d) { (void)d; return -ENOSYS; }
__attribute__((weak)) void desk_w32_poll(struct desktop *d) { (void)d; }
int desk_w32_poll_owed(const struct desktop *);
__attribute__((weak)) int desk_w32_poll_owed(const struct desktop *d) { (void)d; return 0; }   /* fx-turncost */
__attribute__((weak)) int desk_w32_console_fd(void) { return -1; }
__attribute__((weak)) int desk_w32_listen_fd(void) { return -1; } /* fx-acceptwake */
__attribute__((weak)) void desk_w32_listen_ready(void) {} /* fx-w32first2 */
__attribute__((weak)) void desk_w32_child_exited(struct desktop *d,uint32_t pid,int status)
{ (void)d; (void)pid; (void)status; }
__attribute__((weak)) int desk_w32_shutdown(void) { return 1; }
/* sec-user-03: host models of this file have no LOGON session binding. */
__attribute__((weak)) int desk_logon_detect(int *display, int *input) { (void)display; (void)input; return 0; }
__attribute__((weak)) void desk_logon_profile(struct desktop *d) { users_profile(&d->sh.profile,"",0,0); }
__attribute__((weak)) void desk_logon_ready(struct desktop *d) { (void)d; }
__attribute__((weak)) int desk_logon_ready_sent(void) { return 1; }
__attribute__((weak)) int desk_logon_programs_ready(void) { return 1; }
__attribute__((weak)) void desk_logon_poll(struct desktop *d) { (void)d; }
__attribute__((weak)) int desk_logon_lock(struct desktop *d) { (void)d; return -ENOSYS; }
__attribute__((weak)) void desk_logon_end(struct desktop *d, unsigned notice) { (void)d; (void)notice; exit(0); }
__attribute__((weak)) int desk_logon_secure(struct desktop *d, unsigned notice, unsigned *flags) /* sec-user-04 */
{ (void)d; (void)notice; (void)flags; return -ENOSYS; }
/* Review P1-1 (T23 c42f556e): call 73 runs on its own thread. The orderly
 * REBOOT/OFF may wait inside the kernel (a storage preflight bounded to 5 s
 * per stage, the device quiesce); the desktop loop keeps presenting the
 * progress window, taking Cancel and Force meanwhile. The first call starts
 * the worker and returns EINPROGRESS; later calls return EINPROGRESS until
 * the worker finished, then its result once. A success never returns. */
static pthread_mutex_t power_call_lock=PTHREAD_MUTEX_INITIALIZER;
static int power_call_running, power_call_done, power_call_result, power_call_errno;
static uint32_t power_call_serial;   /* review 2, finding 3: the request the running/done result belongs to */
/* Review 2, finding 2: the blocking part of the preparation (fflush, fstat
 * and close take VFS locks) runs on the power worker, never on the input
 * thread. The input thread snapshots the descriptors to keep. */
static int power_keep[CIUKI_OPEN_MAX]; static unsigned power_keep_count; static int power_files_pending;
static struct {
    struct cp_job job;
    int pending,orderly,shared,fds[4];
} power_cleanup;
static int power_cleanup_busy(void) { return power_cleanup.pending; }
static void power_cleanup_work(void *unused)
{
    (void)unused; desk_worker_role("power-cleanup");
    if (power_cleanup.orderly) { custom_stop(); media_stop(); }
    for (unsigned i=0;i<4;i++) if (power_cleanup.fds[i]>=0) close(power_cleanup.fds[i]);
}
static void power_cleanup_poll(struct desktop *d)
{
    if (cp_job_ready(&power_cleanup.job) && (!power_cleanup.shared || launcher_control_idle())) {
        if (power_cleanup.shared) power_cleanup.job.started=0;
        else cp_job_finish(&power_cleanup.job);
        power_cleanup.pending=0;
    }
    if (power_cleanup.pending && !power_cleanup.job.started) {
        int e;
        power_cleanup.shared=launcher.started;
        if (power_cleanup.shared) {
            struct cp_job *job=&power_cleanup.job;
            job->work=power_cleanup_work; job->arg=NULL;
            job->notify=d->wake; job->notify_ctx=d->wake_ctx;
            __atomic_store_n(&job->done,0,__ATOMIC_RELEASE);
            e=-launcher_control_start(cp_job_worker,job);
            if (!e) job->started=1;
        } else e=cp_job_start(&power_cleanup.job,power_cleanup_work,NULL,d->wake,d->wake_ctx);
        if (e && !(power_cleanup.shared && e==-EAGAIN))
            fprintf(stderr,"[desktop] power cleanup worker unavailable error=%d\n",e);
    }
}
static void power_prepare_files(void)
{
    fflush(NULL);
    for (int fd=0; fd<CIUKI_OPEN_MAX; fd++) {
        int keep=0;
        for (unsigned k=0; k<power_keep_count && !keep; k++) keep=power_keep[k]==fd;
        if (keep) continue;
        struct stat st;
        if (!fstat(fd,&st) && (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode))) close(fd);
    }
}
static void *power_call_worker(void *arg)
{
    int action=(int)(intptr_t)arg;
    fprintf(stderr,"[desktop] power worker action=%d stage=files\n",action);
    if (power_files_pending) { power_prepare_files(); power_files_pending=0; }
    fprintf(stderr,"[desktop] power worker action=%d stage=kernel\n",action);
    int r=ciuki_power(action==1 ? CIUKI_POWER_REBOOT : CIUKI_POWER_OFF), e=errno;
    pthread_mutex_lock(&power_call_lock);
    power_call_result=r; power_call_errno=e; power_call_done=1; power_call_running=0;
    pthread_mutex_unlock(&power_call_lock);
    return NULL;
}
static void logon_end(struct desktop *d, unsigned notice);
extern int desk_w32_restart_admit(struct desktop *, int) __attribute__((weak));   /* fx-instacc round 2 */
extern int desk_w32_restart_settled(uint64_t) __attribute__((weak));
/* Staging uses a worker, then the existing orderly power worker (or LOGON).
 * It never runs a DOS VM, changes storage ownership, or blocks the UI. */
/* fx-desk-threads: a cp_job, so a full thread budget runs it on the launcher
 * worker (desk_worker_spill) instead of failing the restart with EAGAIN. */
static struct cp_job dosmode_boot_job;
static char dosmode_boot_command[97],dosmode_boot_key[97],dosmode_boot_directory[97];
static int dosmode_boot_result, dosmode_boot_errno, dosmode_boot_guest, dosmode_boot_exported;
static unsigned dosmode_boot_game;
/* fx-gap61 DOS-9: the user's CiukiDOS drive goes with the session: a
 * program kept on it needs it; Restart in CiukiDOS mode and a program on
 * this computer's C: get it when it can be written (free space). */
static void dosmode_boot_work(void *arg)
{
    (void)arg;
    struct dosbox_real_drive drive;
    dosmode_boot_exported=!dosbox_real_drive_export(dosmode_boot_game,&drive);
    if(!dosmode_boot_exported){
        int e=errno;
        fprintf(stderr,"[desktop] ciukidos drive export game=%u error=%d guest=%d\n",dosmode_boot_game,e,dosmode_boot_guest);
        memset(&drive,0,sizeof(drive));errno=e;
    }else fprintf(stderr,"[desktop] ciukidos drive exported game=%u lba=%u\n",dosmode_boot_game,(unsigned)drive.lba);
    int export_errno=errno;
    dosmode_boot_result=dosbox_real_prepare_request(dosmode_boot_command,dosmode_boot_key,dosmode_boot_directory,
                                                    dosmode_boot_guest,&drive);
    dosmode_boot_errno=errno;
    /* A program on the CiukiDOS drive cannot start without it: name why. */
    if(dosmode_boot_result && dosmode_boot_guest && !dosmode_boot_exported && dosmode_boot_errno==ENXIO)dosmode_boot_errno=export_errno;
    if(dosmode_boot_result && dosmode_boot_exported){(void)dosbox_real_drive_discard(dosmode_boot_game);dosmode_boot_exported=0;}
}
static int dosmode_boot_prepare(struct desktop *d)
{
    if(d->dosmode.prepared)return 0;
    if(!dosmode_boot_job.started){
        snprintf(dosmode_boot_command,sizeof(dosmode_boot_command),"%s",d->dosmode.command);
        snprintf(dosmode_boot_key,sizeof(dosmode_boot_key),"%s",d->dosmode.profile_key);
        snprintf(dosmode_boot_directory,sizeof(dosmode_boot_directory),"%s",d->dosmode.directory);
        dosmode_boot_guest=d->dosmode.guest;
        dosmode_boot_game=d->dosmode.guest ? dosbox_game(d->dosmode.command) : 0;
        int e=cp_job_start(&dosmode_boot_job,dosmode_boot_work,NULL,d->wake,d->wake_ctx);
        if(e){errno=-e;return -1;}
    }
    if(!cp_job_ready(&dosmode_boot_job)){errno=EINPROGRESS;return -1;}
    cp_job_finish(&dosmode_boot_job);
    if(dosmode_boot_result){errno=dosmode_boot_errno;return -1;}
    d->dosmode.prepared=1;return 0;
}
static int dosmode_boot_cancel(struct desktop *d)
{
    if(dosmode_boot_job.started)return -EBUSY;
    if(!d->dosmode.prepared)return 0;
    if(dosbox_real_selection(0))return -errno;
    if(dosmode_boot_exported){(void)dosbox_real_drive_discard(dosmode_boot_game);dosmode_boot_exported=0;}
    d->dosmode.prepared=0;return 0;
}
static int power_request(struct desktop *d, int action)
{
    power_cleanup_poll(d);
    if (power_cleanup_busy()) { errno=EINPROGRESS; return -1; }
    if (!run_history_drain(d)) { errno=EAGAIN; return -1; }
    if(action==DESK_ACTION_DOSMODE){if(dosmode_boot_prepare(d))return -1;action=1;}
    /* sec-user-03: a LOGON session ends here after G3; LOGON collects the
     * session and then makes the orderly power call itself.
     * fx-instacc round 2: first the session's restart work enters the
     * REGISTRY service's journals (win32_native.c desk_w32_restart_admit;
     * Windows 9x processes WININIT.INI and RunOnce at the next start). */
    if (d->logon_session && (action==1 || action==2)) {
        if (desk_w32_restart_admit && desk_w32_restart_admit(d,action)==-EINPROGRESS) { errno=EINPROGRESS; return -1; }
        logon_end(d,action==1 ? LGN_NOTICE_RESTART : LGN_NOTICE_SHUTDOWN);
    }
    /* Contention is not an in-flight call: EAGAIN retries without marking
     * a worker that may not exist yet (fx-t26 review). */
    if (du_mailbox_trylock(&power_call_lock,&d->mailbox_retry)) { errno=EAGAIN; return -1; }
    if (power_call_done) {
        int r=power_call_result; errno=power_call_errno; power_call_done=0;
        int stale=power_call_serial!=d->power.serial;
        pthread_mutex_unlock(&power_call_lock);
        if (!stale) return r;
        /* A result of an earlier request is recorded, never taken: ask again. */
        fprintf(stderr,"[desktop] power call result of request %u discarded (current %u) result=%d errno=%d\n",power_call_serial,d->power.serial,r,errno);
    } else if (power_call_running) {
        pthread_mutex_unlock(&power_call_lock); errno=EINPROGRESS; return -1;
    } else pthread_mutex_unlock(&power_call_lock);
    int ready=desk_w32_shutdown();
    if(ready<=0){errno=ready<0 ? -ready : EBUSY;return -1;}
    pthread_mutex_lock(&power_call_lock); power_call_running=1; power_call_serial=d->power.serial; pthread_mutex_unlock(&power_call_lock);
    int e=power_worker_start(power_call_worker,(void *)(intptr_t)action);
    if (e) {
        /* No thread: never run the call on the input thread (it may block
         * inside the kernel); retried, then the busy dialog and Force. */
        pthread_mutex_lock(&power_call_lock); power_call_running=0; pthread_mutex_unlock(&power_call_lock);
        if (!launcher.started || e!=EAGAIN)
            fprintf(stderr,"[desktop] power worker thread unavailable error=%d\n",e);
        errno=EAGAIN; return -1;
    }
    errno=EINPROGRESS; return -1;
}
/* The forced restart or power off after the user's Force: runs beside a
 * blocked orderly call (the kernel's power_force takes no storage lock and
 * waits for nothing unbounded). FORCE_REBOOT does not return. */
static int power_force_request(int action)
{ return ciuki_power(action==1 ? CIUKI_POWER_FORCE_REBOOT : CIUKI_POWER_FORCE_OFF); }
static int power_state(void) { return ciuki_power(CIUKI_POWER_QUERY); }
static void power_maintenance(int ending)
{
    if (ciuki_power(ending ? CIUKI_POWER_END_SESSION : CIUKI_POWER_CANCEL_END_SESSION))
        fprintf(stderr,"[desktop] power maintenance ending=%d error=%d\n",ending,errno);
}
static int power_cancel_standby(void) { return ciuki_power(CIUKI_POWER_CANCEL_STANDBY); }
static int power_hibernate(void) { return ciuki_power(CIUKI_POWER_HIBERNATE); }
static int power_standby(void) { return ciuki_power(CIUKI_POWER_STANDBY); }   /* G11 */
/* fx-sshfix round 2: the system power manager's sleep request (call 73 SYSTEM CLAIM/DONE). */
static int power_system(struct desktop *d, struct ciuki_power_system *r) { (void)d; return ciuki_power_system(r) ? -errno : 0; }
static int power_alive(struct desktop *d, uint32_t pid)
{
    /* One syscall snapshot per loop, shared by all targets. Disconnecting
     * the desktop channel does not imply exit/VM teardown. */
    static uint8_t buffer[CIUKI_PROC_LIST_MIN+CIUKI_PROCESS_MAX*sizeof(struct ciuki_proc_record)];
    static uint64_t sampled=UINT64_MAX;
    static int count=-1;
    uint64_t now=d->now_ns;
    if (sampled!=now) { sampled=now; count=ciuki_proc_list(buffer,sizeof(buffer)); }
    if (count<0 || count>CIUKI_PROCESS_MAX) return -1;
    struct ciuki_proc_system sys;
    memcpy(&sys,buffer,sizeof(sys));
    if (sys.version!=CIUKI_PROC_VERSION || sys.records!=(uint32_t)count) return -1;
    for (int i=0; i<count; i++) {
        struct ciuki_proc_record r;
        memcpy(&r,buffer+CIUKI_PROC_LIST_MIN+(size_t)i*sizeof(r),sizeof(r));
        if (r.pid==pid) return r.state!=CIUKI_PROC_ZOMBIE;
    }
    return 0;
}
static void power_prepare(struct desktop *d)
{
    if (d->wake) {
        /* Device descriptions are VFS files too: even their final close can
         * wait for a namespace lock. Only detach UI ownership here. Force
         * never waits for this job; orderly power polls its completion. */
        if (!power_cleanup.pending) {
            power_cleanup.fds[0]=d->media_fd; power_cleanup.fds[1]=d->network_fd;
            power_cleanup.fds[2]=d->mixer_observer_fd; power_cleanup.fds[3]=d->mixer_fd;
            d->media_fd=d->network_fd=d->mixer_observer_fd=d->mixer_fd=-1; d->sh.mixer_state=1;
            power_cleanup.orderly=!d->power.force_power; power_cleanup.pending=1;
            power_cleanup_poll(d);
        }
    } else {
        if (d->power.force_power) observers_detach(d);
        else observers_close(d);
        if (d->mixer_fd>=0) { close(d->mixer_fd); d->mixer_fd=-1; d->sh.mixer_state=1; }
    }
    /* Settings, wallpaper and icon readers use scoped FILE/DIR handles.
     * Also release inherited file-backed logs, preserving input, display,
     * output, IPC and the termination authority for retry/Cancel. The
     * descriptor scan (fstat/close) runs on the power worker (review 2,
     * finding 2): the keep set is taken here. */
    power_keep_count=0;
    int keep[]={d->input,d->display,d->output,d->authority_fd};
    for (unsigned k=0; k<4; k++) if (keep[k]>=0) power_keep[power_keep_count++]=keep[k];
    for (int i=0; i<DESK_CLIENTS; i++) {
        if (d->clients[i].channel>=0 && power_keep_count<CIUKI_OPEN_MAX) power_keep[power_keep_count++]=d->clients[i].channel;
        if (d->clients[i].surface>=0 && power_keep_count<CIUKI_OPEN_MAX) power_keep[power_keep_count++]=d->clients[i].surface;
    }
    power_files_pending=1;
}
/* sec-user-03: settings are saved by G3 (want_power) or the power state;
 * wait (bounded) for the writer, then end the LOGON session. */
extern int desk_w32_flush(void) __attribute__((weak));
static pthread_mutex_t session_flush_lock=PTHREAD_MUTEX_INITIALIZER;
static int session_flush_running, session_flush_done, session_flush_result;
static uint32_t session_flush_serial;
/* fx-bigfolders round 3: the Undo history (journal and spill files) ends with
 * the session, as in Windows (operations.inc undo_session_reset); the next
 * session start clears what a forced power-off or a crash left. Guest only,
 * like links_start's session start: host builds never touch the host's real
 * session directory. An Undo failure is logged and never blocks the end. */
#ifdef __i386__
enum { SESSION_UNDO_END=1 };
#else
enum { SESSION_UNDO_END=0 };
#endif
enum { SESSION_FLUSH_W32=1, SESSION_FLUSH_UNDO=2 };
static void *session_flush_worker(void *arg)
{
    unsigned work=(unsigned)(uintptr_t)arg;
    int result=(work&SESSION_FLUSH_W32) && desk_w32_flush ? desk_w32_flush() : 0;
    if (work&SESSION_FLUSH_UNDO) {
        int undo_reset=fm_undo_session_end(fm_native_vfs());
        if (undo_reset) fprintf(stderr,"[desktop] Undo session reset failed error=%d\n",undo_reset);
    }
    pthread_mutex_lock(&session_flush_lock);
    session_flush_result=result;session_flush_done=1;session_flush_running=0;
    pthread_mutex_unlock(&session_flush_lock);
    return NULL;
}
/* One attempt per shutdown tick. Refusal keeps the dirty broker and session
 * alive; client.c bounds retries and offers Cancel or an explicit Force. */
static int session_flush(struct desktop *d)
{
    if (mouse_registry_drain(d)) return -EAGAIN;
    if (!run_history_drain(d)) return -EAGAIN;
    if (!d->logon_session && !SESSION_UNDO_END) return 0;
    if (d->logon_session && settings_writer_started && cfg_writer_busy(&settings_writer)) return -EAGAIN;
    if (du_mailbox_trylock(&session_flush_lock,&d->mailbox_retry)) return -EAGAIN;
    if (session_flush_done) {
        int result=session_flush_result,stale=session_flush_serial!=d->power.serial;
        session_flush_done=0;
        pthread_mutex_unlock(&session_flush_lock);
        if (!stale) return result;
        return -EAGAIN;
    }
    if (session_flush_running) {pthread_mutex_unlock(&session_flush_lock);return -EAGAIN;}
    session_flush_running=1;session_flush_serial=d->power.serial;
    pthread_mutex_unlock(&session_flush_lock);
    unsigned work=(d->logon_session ? SESSION_FLUSH_W32 : 0u)|(SESSION_UNDO_END ? SESSION_FLUSH_UNDO : 0u);
    int error=power_worker_start(session_flush_worker,(void *)(uintptr_t)work);
    if (error) {
        pthread_mutex_lock(&session_flush_lock);session_flush_running=0;pthread_mutex_unlock(&session_flush_lock);
        if (!d->logon_session) {   /* only the Undo reset was pending: never block the end on it */
            fprintf(stderr,"[desktop] Undo session reset failed error=%d\n",-error);
            return 0;
        }
        return -error;
    }
    return -EAGAIN;
}
static void logon_end(struct desktop *d, unsigned notice)
{
    desk_logon_end(d,notice);
}
static void user_logoff(struct desktop *d)
{
    if (d->logon_session) logon_end(d,LGN_NOTICE_LOGOFF);   /* sec-user-03: G3 has closed the programs */
    files_prestart_session_reset();   /* fx-uiperf round 3: the next logon is a new session */
    user_initial=0; user_switch_saving=user_default_loading=user_default_ready=0;
    desk_logon_open(d,1);
    d->sh.user_request.operation=USERS_READ; d->sh.user_want=1;
    d->sh.want_run[0]=0;
}
static void user_service(struct desktop *d)
{
    struct desk_shell *s=&d->sh;
    if (s->user_want && !user_worker.job.started) {
        user_worker.publish_profile=s->user_gate==1 && s->user_request.operation==USERS_AUTH;
        int e=users_begin(&user_worker,&s->user_request,d->wake,d->wake_ctx);
        if (!e) { s->user_want=0; s->user_pending=1; users_erase(s->user_request.password,USERS_PASSWORD); }
        else { s->user_want=0; desk_logon_result(d,&s->users,e); }
    }
    struct users_view v; int e;
    if (users_poll(&user_worker,&v,&e)) {
        if (user_refresh_pending) {
            user_refresh_pending=0;
            if (!e) s->users=v;
            else desk_shell_notify_error(d,_("User options could not be refreshed"),e);
        } else if (user_default_loading) {
            user_default_loading=0; user_initial=0; s->user_pending=0;
            if (e) { s->user_choose=0; desk_logon_result(d,&s->users,e); }
            else user_default_ready=1;
        } else if (user_initial) {
            user_initial=0; s->user_pending=0;
            if (!e) s->users=v;
            if (e || (v.flags&USERS_LOGON)) {
                desk_logon_open(d,1);
                if (e) desk_logon_result(d,&s->users,e);
            } else desk_logon_done(d);
        } else desk_logon_result(d,&v,e);
    }
    if (s->user_reload && !s->user_gate && !s->user_want && !s->user_pending && !user_worker.job.started) {
        struct users_request q={.operation=USERS_READ}; user_worker.publish_profile=0;
        if (!users_begin(&user_worker,&q,d->wake,d->wake_ctx)) { s->user_reload=0; user_refresh_pending=1; }
    }
    if (!s->user_choose) return;
    if (s->user_choose==2 && !user_default_ready) {
        if (!user_worker.job.started) {
            struct users_request q={.operation=USERS_DEFAULT};
            user_worker.publish_profile=1;
            int e=users_begin(&user_worker,&q,d->wake,d->wake_ctx);
            if (e) { s->user_choose=0; desk_logon_result(d,&s->users,e); }
            else { user_default_loading=1; s->user_pending=1; }
        }
        return;
    }
    if (s->user_choose==1 && !s->users.authenticated) return;
    if (!user_switch_saving) {
        if (settings_save(d)) {
            settings_save_failed(d,errno);
            s->user_choose=0;
            snprintf(s->user_status,sizeof(s->user_status),"%s",_("Current settings could not be saved. Try again."));
            desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
            return;
        }
        user_switch_saving=1;
    }
    if (launcher_inflight() || (settings_writer_started && cfg_writer_busy(&settings_writer)) || desk_folder_busy(d)) return;
    if (mouse_registry_drain(d)) return; /* the old user's HKCU before changing profiles */
    /* The shortcut worker retains a complete snapshot until its current scan
     * is over; update its profile only at the next worker boundary. */
    struct user_profile old=s->profile;
    users_profile(&s->profile,s->user_choose==1 ? s->user_request.name : "",s->user_choose==1 ? s->users.authenticated : 0,s->users.flags);
    session_folders(&s->profile);
    for (unsigned i=0;i<s->users.count;i++) if (s->user_choose==1 && s->users.ids[i]==s->users.authenticated)
        snprintf(s->profile.name,sizeof(s->profile.name),"%s",s->users.names[i]);
    if (!links_profile_update(d)) { s->profile=old; return; }
    if (settings_writer_started) { cfg_writer_stop(&settings_writer); settings_writer_started=0; }
    int (*run_job)(void *,size_t)=settings_writer.run_job;
    int (*run_aux)(void *,size_t)=settings_writer.run_aux;
    memset(&settings_writer,0,sizeof(settings_writer));
    settings_writer.notify=d->wake; settings_writer.notify_ctx=d->wake_ctx; settings_writer.run_job=run_job;
    settings_writer.run_aux=run_aux;
    cfg_save_memo_forget(&settings_memo);   /* fx-duke3dperf round 3: another profile's file */
    desk_folder_destroy(d);
    settings_reload_pending=settings_reload_request=settings_reload_wallpaper=theme_read_pending=0;
    s->cfg=user_worker.settings;
    d->input_volatile_mask=0;
    s->cfg.keyboard=s->cfg.keyboard_default;
    d->layout_shell=0;
    for(int i=0;i<DESK_CLIENTS;i++)d->clients[i].input_layout=0;
    memset(d->layout_keys,0,sizeof(d->layout_keys));d->layout_blocked=0;
    d->text_dead=d->layout_alt=d->layout_shift=d->layout_ctrl=d->layout_right_alt=d->layout_chord=0;
    settings_snapshot_loaded=1; settings_snapshot_error=0;
    {
        /* fx-menuhold: the Pictures icon only for a folder that exists. A profile
         * made by the accounts service has Documents but no Documents/Pictures
         * (apps/accounts/owner_kernel.c skeleton); the icon then opened Files on a
         * missing folder (beta-img10: "Cannot open the folder" over an empty C:\). */
        d->pictures_exists=0;
        if (d->wake) shell_reads_request(SHELL_READ_PICTURES);
        else {
            char path[USERS_PATH+16]; struct stat st;
            profile_pictures(path,sizeof(path),s->profile.documents);
            d->pictures_exists=!stat(path,&st) && S_ISDIR(st.st_mode);
        }
    }
    s->icon_count=0; desk_shell_apply(d);
    mouse_registry_logon(d); /* import this profile's hive before mirroring its settings */
    endtask_registry_logon(d);
    int error=d->autoplay_fs ? desk_folder_init_async(d,d->autoplay_fs) : -ENOSYS;
    settings_writer_started=!cfg_writer_start(&settings_writer,s->profile.settings,s->profile.temporary);
    wallpaper_load(d); wallpaper_update(d);
    d->v3_links_force|=DESK_LINKS_SCAN; links_why|=LINKS_WHY_LOGON;
    desk_logon_done(d); user_switch_saving=user_default_ready=user_initial=0;
    if (error) desk_shell_notify_error(d,_("Desktop folder unavailable"),error);
    if (!settings_writer_started) desk_shell_notify_error(d,_("Your settings cannot be saved"),EIO);
    desk_sound(d,SOUND_LOGON);
}
/* Serves the requests that shell.c raised while handling input. */
#include "input_settings.inc"
int ciuki_win32_shell_launch(const struct desk_launch_record *);
int desk_w32_dos_folder_over(const struct desk_launch_record *,char *,size_t);
static void desk_dos_folder_text(char *,size_t,int);
#include "customize_runtime.inc"
#include "low_resources_runtime.inc"
/* fx-reboot-busy: SIGTERM is the system ending this session (a restart or
 * shut down asked from elsewhere, the remote shell's ciuki-reboot; kernel
 * proc/power_end.c), the CiukiOS WM_ENDSESSION. The desktop runs the same
 * G3 end-session sequence as Log Off (every program asked; Win32 programs
 * ended only after WM_ENDSESSION, review P1-2), saves its settings, then
 * exits; the kernel ends what is still running after its grace. */
static volatile sig_atomic_t system_end_requested;
static void system_end_signal(int signo) { (void)signo; system_end_requested=1; }
static void system_end_service(struct desktop *d)
{
    if (!system_end_requested) return;
    if (!d->shell || d->sh.gate) {
        if (!d->power.state && !d->session.state) {
            fprintf(stderr,"[desktop] session ended by the system: exiting\n");
            exit(0);
        }
        return;
    }
    if (system_end_requested==1 && !d->power.state && !d->session.state) {
        system_end_requested=2;
        fprintf(stderr,"[desktop] end of session requested by the system: logging off\n");
        d->sh.want_power=3; d->sh.want_power_unattended=1;   /* fx-endsession: nobody is here to answer End Task */
    }
}
static void shell_service(struct desktop *d)
{
    system_end_service(d);
    input_settings_result(d);
    /* fx-accellost: every call before "mixer-result" carries its own label,
     * so a watchdog record names the call that blocks (all of them are
     * cached kernel snapshots or mailbox locks; none reaches firmware/EC). */
    desktop_wait("lowres"); lowres_service(d);
    struct desk_shell *sh=&d->sh;
    if (!d->shell) return;
    if (desk_startup_welcome_take()) desk_shell_welcome(d);   /* fx-bc-ux1 (BT-14) */
    power_cleanup_poll(d);
    if (power_cleanup_busy()) { if (d->power.state) desk_power_tick(d); return; }
    observer_repair_poll(d);
    media_remove_poll(d);
    shell_reads_service(d);
    if (d->power.state) desk_folder_service(d);
    /* fx-powerdisp: the cached call-73 BRIGHTNESS record, every 200 ms while
     * a backlight method exists (Fn-key OSD), else with the 1 s power poll;
     * a level the policy or the slider asked for is set at once. */
    /* fx-idlework2: with /dev/session the reads follow its events and a
     * 60 s revalidation that rides on the minute clock turn
     * (desk_status_interval); an open reader shortens it at once. */
    uint64_t backlight_every=desk_status_interval(d,DESK_STATUS_BACKLIGHT,desk_display_refused(d));
    uint64_t power_every=desk_status_interval(d,DESK_STATUS_POWER,desk_display_refused(d));
    if (sh->backlight_poll_ns > d->now_ns+backlight_every) sh->backlight_poll_ns=d->now_ns+backlight_every;
    if (sh->power_poll_ns > d->now_ns+power_every) sh->power_poll_ns=d->now_ns+power_every;
    if (d->now_ns >= sh->backlight_poll_ns) {
        sh->backlight_poll_ns = d->now_ns + backlight_every;
        struct ciuki_backlight backlight;
        desktop_wait("backlight");
        if (!ciuki_backlight_get(&backlight)) desk_shell_backlight_update(d,&backlight);
    }
    if (sh->want_backlight && !sh->gate) {
        uint32_t level = sh->want_backlight - 1; sh->want_backlight = 0;
        struct ciuki_backlight backlight;
        desktop_wait("backlight-set");
        int r = ciuki_backlight_set(&backlight,level) ? -errno : 0;
        if (r || !sh->brightness_drag) fprintf(stderr,"[desktop] brightness level=%u result=%d\n",level,r);
        if (!r) desk_shell_backlight_update(d,&backlight);
        else sh->brightness_pick = 0;
    }
    if (d->now_ns >= sh->power_poll_ns) {
        sh->power_poll_ns = d->now_ns + power_every;
        struct ciuki_power_status status;
        desktop_wait("power-status");
        if (!ciuki_power_status(&status)) { desktop_wait("power-update"); (void)desk_shell_power_update(d,&status); }
        /* G11: cached EVENTS and QUERY (no firmware call), then the drive
         * timer of the current power source when it changed. */
        struct ciuki_power_events events;
        desktop_wait("power-events"); int events_ok=!ciuki_power_events(&events);
        desktop_wait("power-query"); int query=ciuki_power(CIUKI_POWER_QUERY);
        desktop_wait("power-apply"); desk_shell_power_events(d,events_ok ? &events : NULL,query);
        /* fx-sshfix round 2: an administrator's Stand by or Hibernate over
         * SSH, posted by the kernel to this console desktop whatever its
         * user and lock state (the post moves the /dev/session power serial). */
        desktop_wait("power-system"); desk_shell_power_system(d);
        /* fx-sshfix round 3: EVENTS.settings moved: an administrator saved
         * power.cfg (POWERCFG over SSH, another session's Control Panel). */
        if (sh->want_power_machine) {
            sh->want_power_machine=0;
            if (d->wake) shell_reads_request(SHELL_READ_POWER);
            else { power_machine_load(d); desk_shell_power_config(d); }
        }
        /* fx-ndis round 11: the whole POLICY version 2 record (drive timer
         * of the current source, both sources' timers, alarms, buttons), so
         * the kernel can describe the settings in force to drivers. */
        struct ciuki_power_policy2 policy;
        pp_policy_record(&sh->power_cfg,&sh->power_summary,&policy);
        if (!sh->gate && (sh->power_disk_sent==CIUKI_POWER_UNKNOWN || memcmp(&policy,&sh->power_policy_sent,sizeof(policy)))) {
            sh->power_policy_sent=policy;
            uint32_t disks=policy.policy.disk_seconds;
            desktop_wait("power-policy");
            int r=ciuki_power_policy2(&policy);
            sh->power_disk_sent=disks;   /* sent once per value; refusals are kernel records */
            fprintf(stderr,"[desktop] power policy disk_seconds=%u result=%d\n",disks,r ? -errno : 0);
        }
    }
    desktop_wait("mixer-result");
    struct mixer_job job; size_t job_size; int job_error;
    if (settings_writer_started && cfg_writer_job_result(&settings_writer,&job,&job_size,&job_error)) {
        if (job_size!=sizeof(job)) job_error=EIO;
        if ((job.mask & 1) && !job_error && job.master.save_state==CIUKI_MIXER_SAVED)
            last_ec_preference=ciuki_master_pack(job.master.left,job.master.right,job.master.mute);
        desk_mixer_reply(d,-job_error);
        if ((job.mask & 1) && job.master.save_state==CIUKI_MIXER_UNSAVED)
            desk_shell_notify_error(d,_("Volume applied but not saved"),(int)job.master.save_error);
        else if (job_error) desk_shell_notify_error(d,_("Volume change failed"),job_error);
        if (!job_error && (!(job.save_only&1) || (job.mask & ~1u))) desk_sound(d,SOUND_VOLUME);
        if (job.serial==mixer_serial) mixer_pending.mask=0;
        if (job.serial == mixer_serial && !sh->volume_drag && !sh->want_mixer) sh->want_reload|=4;
    }
    int save_error;
    desktop_wait("settings-save-result");
    if (settings_writer_started && cfg_writer_result(&settings_writer,&save_error)) {
        cfg_save_memo_completed(&settings_memo,save_error);   /* fx-duke3dperf round 3 */
        if (!save_error) settings_directory_notice[0]=0;
        else settings_save_failed(d,save_error);
        if (save_error && sh->user_gate && user_switch_saving) {
            sh->user_choose=0; user_switch_saving=0;
            snprintf(sh->user_status,sizeof(sh->user_status),"%s",_("Current settings could not be saved. Try again."));
            desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
        }
    }
    if (sh->gate) { sh->want_save=sh->want_mixer=sh->want_power=sh->want_power_force=sh->want_power_unattended=sh->want_standby=0; sh->want_reload&=~1; if (!d->shell_test || strcmp(sh->want_run,"demo")) sh->want_run[0]=0; }
    if (d->power.state) {
        mouse_registry_service(d); /* normal shell service below is suspended */
        links_service(d);
        custom_service(d);
        if (sh->want_save && !custom_busy()) {
            sh->want_save=0;
            if (settings_save(d)) {
                int error=errno;
                if (error==EISDIR) settings_save_failed(d,error);
                else sh->want_save=1;
            }
        }
        desk_power_tick(d);   /* review 2, finding 2: never gated by an auxiliary worker; power_request answers EAGAIN meanwhile */
        return;
    }
    user_service(d);
    shell_reads_service(d);
    if (sh->gate) { sh->want_save=sh->want_mixer=sh->want_power=0; sh->want_reload&=~1; if (!d->shell_test || strcmp(sh->want_run,"demo")) sh->want_run[0]=0; }
    desktop_wait("folder-service"); desk_folder_service(d);
    custom_service(d);
    desk_shell_menu_keys_service(d);   /* fx-verifyinput: type-ahead waiting for the snapshot */
    /* fx-endsession round 2: the user's AutoEndTasks, HungAppTimeout and
     * WaitToKillAppTimeout are read before the programs are asked (Windows
     * reads them when the end of session begins); the request waits one
     * registry read, at most ENDTASK_READ_NS. */
    if (sh->want_power && (d->session.state || endtask_registry_gate(d))) {
        int action=sh->want_power, force=sh->want_power_force, unattended=sh->want_power_unattended;
        sh->want_power=sh->want_power_force=sh->want_power_unattended=0;
        if (d->session.state) return;   /* G3: the programs are being asked already */
        if (settings_save(d)) settings_save_failed(d,errno);
        desk_session_begin(d,action);   /* G3: ask every program; power only when all agreed */
        if (force && d->session.state) d->session.force=1;   /* G11 alarm "Force" */
        if (unattended && d->session.state) d->session.unattended=1;
        return;
    }
    if (sh->want_programs) {
        sh->want_programs=0; programs_reload(d);
    }
    if (sh->want_reload & 1) {
        settings_reload_pending=settings_reload_request=1;
        theme_read_pending=0;
        settings_reload_wallpaper|=sh->want_wallpaper;
        sh->want_wallpaper=0;
    }
    if (settings_reload_pending && !settings_writer_started) {
        settings_reload_pending=settings_reload_request=settings_reload_wallpaper=0;
        desk_shell_notify_error(d,_("Your settings cannot be reloaded"),ENOSYS);
    }
    desktop_wait("settings-read-submit");
    if (settings_reload_request && settings_writer_started && !cfg_writer_read(&settings_writer))
        settings_reload_request=0;
    static char reload_text[CFG_TEXT_MAX]; size_t reload_size; int reload_error;
    desktop_wait("settings-read-result");
    if (settings_reload_pending && !settings_reload_request && settings_writer_started &&
        cfg_writer_read_result(&settings_writer,reload_text,&reload_size,&reload_error)) {
        settings_reload_pending=0;
        if (reload_error) cfg_save_memo_forget(&settings_memo);   /* fx-duke3dperf round 3 */
        else cfg_save_memo_read(&settings_memo,reload_text,reload_size);
        if (reload_error && (reload_error!=ENOENT || settings_snapshot_loaded)) {
            settings_snapshot_error=reload_error;
            if (reload_error==EISDIR) settings_save_failed(d,reload_error);
            else desk_shell_notify_error(d,_("Settings not loaded"),reload_error);
            settings_reload_wallpaper=0;
        } else {
            settings_snapshot_error=0;
            if (!reload_error) settings_snapshot_loaded=1;
            int old_tray_width = desk_shell_tray_box(d).w;
            int old_bar_edge=sh->cfg.taskbar_edge,old_bar_size=sh->cfg.taskbar_size;
            int old_bar_top=sh->cfg.taskbar_top,old_bar_hide=sh->cfg.taskbar_autohide,old_start_small=sh->cfg.start_small;
            char old_wall[CFG_PATH_MAX], old_theme[ACC_SCHEME_MAX];
            memcpy(old_wall,sh->cfg.wallpaper,sizeof(old_wall)); snprintf(old_theme,sizeof(old_theme),"%s",cfg_effective_theme(&sh->cfg));   /* G25: high contrast changes the theme in force */
            int old_system_hidden[CFG_SYSTEM_ICONS],old_system_picture[CFG_SYSTEM_ICONS];
            memcpy(old_system_hidden,sh->cfg.system_icon_hidden,sizeof(old_system_hidden));
            memcpy(old_system_picture,sh->cfg.system_icon_picture,sizeof(old_system_picture));
            int old_mode=sh->cfg.wallpaper_mode, old_icons=sh->cfg.desktop_icons, old_pattern=sh->cfg.wallpaper_pattern;
            int old_spacing_x=sh->cfg.icon_spacing_x, old_spacing_y=sh->cfg.icon_spacing_y, old_icon_font=sh->cfg.icon_font;
            uint32_t old_colour=sh->cfg.desktop_color;
            static struct regional old_regional; old_regional=sh->cfg.regional;   /* fx-sshchk round 7 */
            struct appearance old_appearance=sh->cfg.appearance; int old_appearance_set=sh->cfg.appearance_set, old_pointer=sh->cfg.pointer_scheme, old_document=sh->cfg.document_icon, old_recycle=sh->cfg.recycle_icon;
            sh->recent_serial++;
            /* fx-themes: a save still pending (an icon moved a moment ago) must not be lost to the file
             * Display Properties wrote from its older copy: icon positions are never lost to a theme. */
            static struct ciuki_settings unsaved; int keep=sh->want_save;
            if (keep) unsaved=sh->cfg;
            int previous_default=sh->cfg.keyboard_default;
            cfg_defaults(&sh->cfg);
            int rejected=reload_error ? 0 : cfg_parse(&sh->cfg,reload_text,reload_size);
            d->input_volatile_mask=0; /* the file supplies the complete input configuration */
            desk_spi_durable_end(d);   /* fx-xprocwin round 5: the file's appearance is the session's again */
            desk_layout_reload(d,previous_default);
            if (keep) desk_shell_positions_keep(d,&unsaved);
            if (rejected) snprintf(d->notice,sizeof(d->notice),P_("desktop.cfg: %d line(s) ignored","desktop.cfg: %d line(s) ignored",rejected),rejected);
            /* Display Properties saved its confirmed mode in this snapshot.
             * Scanout/lease notifications never supply a durable preference. */
            desk_saver_config(d);
            if (d->wake) shell_reads_request(SHELL_READ_POWER); /* keep the cached machine policy while reading */
            else power_machine_load(d);
            desk_shell_power_config(d);   /* G11: Control Panel's power_* lines */
            desk_shell_pccard_config(d);  /* fx-cardbus: Control Panel's pccard_* lines */
            desk_pointer_reload(d);       /* WM-21: Browse changes one role without a scheme change */

            /* Explicit desktop Refresh also updates the launch inventory;
             * Control Panel display settings must not rescan its ELF files. */
            if (settings_reload_wallpaper) programs_reload(d);
            int image_changed=strcmp(old_wall,sh->cfg.wallpaper) || settings_reload_wallpaper;
            int appearance_changed=old_document!=sh->cfg.document_icon || old_recycle!=sh->cfg.recycle_icon || old_pointer!=sh->cfg.pointer_scheme || old_appearance_set!=sh->cfg.appearance_set || memcmp(&old_appearance,&sh->cfg.appearance,sizeof(old_appearance));
            int icons_changed=memcmp(old_system_hidden,sh->cfg.system_icon_hidden,sizeof(old_system_hidden)) ||
                              memcmp(old_system_picture,sh->cfg.system_icon_picture,sizeof(old_system_picture)) || old_icons!=sh->cfg.desktop_icons || old_spacing_x!=sh->cfg.icon_spacing_x ||
                              old_spacing_y!=sh->cfg.icon_spacing_y || old_icon_font!=sh->cfg.icon_font;
            int visual=appearance_changed || image_changed || old_pattern!=sh->cfg.wallpaper_pattern || strcmp(old_theme,cfg_effective_theme(&sh->cfg)) || old_mode!=sh->cfg.wallpaper_mode ||
                       icons_changed || old_colour!=sh->cfg.desktop_color;
            if (visual) {
                /* A wallpaper-only request leaves the retained desktop
                 * untouched until its complete replacement is ready. */
                if (appearance_changed || strcmp(old_theme,cfg_effective_theme(&sh->cfg)) || icons_changed || settings_reload_wallpaper) {
                    desktop_wait("theme-apply"); sh->icon_count=0; desk_shell_apply(d);
                }
                if (image_changed) wallpaper_load(d); else wallpaper_update(d);
            }
            /* fx-sshchk round 7: a change made on the native side (Regional Settings, the wallpaper in
             * Display Properties) reaches the Win32 windows as Windows announces it (WM_SETTINGCHANGE
             * "intl"; wParam SPI_SETDESKWALLPAPER) and the native windows as DESK_SETTING_CHANGED. */
            int regional_changed=old_regional.italian!=sh->cfg.regional.italian;
            for (unsigned f=0;f<REG_FIELDS && !regional_changed;f++) regional_changed=!reg_eq(old_regional.value[f],sh->cfg.regional.value[f]);
            if (regional_changed) desk_setting_announce(d,DESK_SETTING_INTL,0,0);
            if(memcmp(old_system_hidden,sh->cfg.system_icon_hidden,sizeof(old_system_hidden)) ||
               memcmp(old_system_picture,sh->cfg.system_icon_picture,sizeof(old_system_picture)) ||
               old_document!=sh->cfg.document_icon || old_recycle!=sh->cfg.recycle_icon)
                desk_setting_changed(d,DESK_SETTING_SHELLSTATE);
            int wall_changed=strcmp(old_wall,sh->cfg.wallpaper) || old_mode!=sh->cfg.wallpaper_mode;
            if (wall_changed || old_pattern!=sh->cfg.wallpaper_pattern)
                desk_setting_announce(d,DESK_SETTING_SPI,wall_changed ? DESK_SPI_SETDESKWALLPAPER : DESK_SPI_SETDESKPATTERN,0);
            if (old_bar_edge!=sh->cfg.taskbar_edge || old_bar_size!=sh->cfg.taskbar_size ||
                old_bar_top!=sh->cfg.taskbar_top || old_bar_hide!=sh->cfg.taskbar_autohide) desk_shell_geometry(d);
            else if (old_start_small!=sh->cfg.start_small) desk_shell_custom_updated(d);
            sh->custom_refresh=1;
            desk_shell_tray_damage(d,old_tray_width);
            if (desk_access_settings_changed) desk_access_settings_changed(d);   /* G25: the filters and the pointer scheme follow the file */
            desk_syscolors_check(d);   /* fx-sshchk round 8: a durable colour change ends the session's SetSysColors */
            settings_reload_wallpaper=0;
        }
    }
    if (sh->want_reload & 2) { desktop_wait("system-read"); system_read(d); if (d->about>=0) { about_read(d); desk_damage_add(&d->damage,d->clients[d->about].frame,d->width,d->height); } }
    if (sh->want_reload & 4) { desktop_wait("mixer-read"); mixer_read(d); }
    if (sh->want_reload & 16) { desktop_wait("network-read"); network_read(d); }
    /* Once the native readiness watch is confirmed, only a media event or
     * an explicit rescan requests another snapshot. Network's two-second
     * status timer must not scan every mounted drive as a side effect. */
    if ((sh->want_reload & 32) && (media_events!=1 ||
        __atomic_load_n(&media_worker.fd,__ATOMIC_ACQUIRE)<0 ||
        media_worker.rescan || media_worker.confirm_pending)) {
        desktop_wait("media-submit"); media_read(d);
    }
    if (sh->want_remove) { desktop_wait("media-remove"); media_remove(d); }
    desktop_wait("autoplay-check");
    if (sh->autoplay.want_commit) {
        sh->autoplay.want_commit=0; media_worker.confirm_pending=1; media_worker.commit=0;
        media_worker.confirmation=sh->autoplay.active;
        media_worker.choice=sh->autoplay.selected; media_worker.always=sh->autoplay.always;
    }
    if (media_worker.confirm_pending && !media_worker.commit) {
        if (media_read(d)) {
            /* Require a scan requested after the user's confirmation. */
            if (!pthread_mutex_trylock(&media_worker.lock)) {
                media_worker.commit=++media_worker.requested;
                media_worker.pending=1; pthread_cond_signal(&media_worker.changed);
                pthread_mutex_unlock(&media_worker.lock);
            }
        } else if (!media_worker.started) {
            media_worker.confirm_pending=0;
            desk_shell_notice(d,_("AutoPlay"),_("The media could not be checked. Please try again."),1);
        }
    }
    desktop_wait("media-result");
    if (media_worker.rescan) media_read(d);
    media_poll(d);
    desktop_wait("autoplay-service"); desk_autoplay_service(d);
    desk_schedsvc_tick(d);
    desk_printconn_tick(d);        /* fx-pointprint c20: AddPrinterConnection requests of Win32 programs */
    desk_console_bridge_tick(d);   /* fx-sshcmd: requests of the same user's remote session */
    desk_resources_poll(d);
    desktop_wait("pccard"); desk_pccard_service(d);   /* fx-cardbus: the PC Card control's record and its Stop */
    desktop_wait("autoplay-done");
    sh->want_reload=0;
    wallpaper_poll(d);
    if (!sh->wall_valid) wallpaper_update(d);
    if (sh->want_save) {
        desktop_wait("settings-save-submit");
        sh->want_save=0;
        if (settings_save(d)) {
            settings_save_failed(d,errno);
        }
    }
    if (sh->want_mixer) { desktop_wait("mixer-submit"); sh->want_mixer=0; mixer_write(d); }
    if (sh->want_run[0]) {
        char line[sizeof(sh->want_run)];
        memcpy(line,sh->want_run,sizeof(line)); sh->want_run[0]=0;
        desktop_wait("run-command"); run_command(d,line);
    }
    if (!sh->gate) links_service(d); /* submit new Run/Browse work before sleeping */
    shell_reads_service(d);
    mouse_registry_service(d);
    fg_registry_service(d);   /* fx-xprocwin round 3 */
    endtask_registry_service(d);   /* fx-endsession round 2 */
    desktop_wait("shell-done");
}
__attribute__((weak)) int desk_startup_begin(int skip, int logon) { (void)skip; (void)logon; return -ENOSYS; }
__attribute__((weak)) int desk_startup_welcome_take(void) { return 0; }   /* fx-bc-ux1 */
__attribute__((weak)) void desk_shell_welcome(struct desktop *d) { (void)d; }
/* Optional f5-07A/f5-08 adapters. Until integrated, operations fail explicitly. */
__attribute__((weak)) int ciuki_win32_shell_launch(const struct desk_launch_record *record)
{ (void)record; return -ENOSYS; }
__attribute__((weak)) int ciuki_win32_shell_launch_origin(const struct desk_launch_record *record, unsigned origin)
{ (void)origin; return ciuki_win32_shell_launch(record); }
__attribute__((weak)) int desk_w32_dos_folder_over(const struct desk_launch_record *record, char *out, size_t cap)
{ (void)record; (void)out; (void)cap; return 0; }
__attribute__((weak)) int ciuki_win32_shell_restart(uint32_t pid, uint32_t flags)
{ (void)pid; (void)flags; return -ENOSYS; }
/* f5-08 supplies this transaction: switch/delegate, or synchronously revoke
 * and restore the desktop. The default cannot change the physical display. */
__attribute__((weak)) int ciuki_win32_presenter_lease(struct desktop *d, uint32_t pid, int acquire, int mode,
    uint32_t w, uint32_t h, uint32_t bpp, uint32_t generation)
{ (void)d; (void)pid; (void)acquire; (void)mode; (void)w; (void)h; (void)bpp; (void)generation; return -ENOSYS; }
__attribute__((weak)) void desk_w32_presenter_poll(struct desktop *d) { (void)d; }
static int win32_lease(struct desktop *d, uint32_t pid, int acquire,
                       uint32_t w, uint32_t h, uint32_t bpp, uint32_t generation)
{
    int mode=0;
    if (acquire) {
        struct ciuki_display_info info={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(info)};
        int error=ciuki_display_query(&info);
        if (error) {
            fprintf(stderr,"[win32] display lease=query pid=%u serial=%u result=%d\n",pid,generation,error);
            return error; /* display calls return negative errno directly */
        }
        struct ciuki_present_surface source={.width=w,.height=h,
            .format=bpp==8 ? CIUKI_PRESENT_INDEX8 : bpp==16 ? CIUKI_PRESENT_RGB565 : CIUKI_PRESENT_XRGB8888};
        int index=ciuki_present_choose_mode(&info,&source);
        if(d->v3_lease_preferred_mode) {
            index=-ENODEV;
            for(unsigned k=0;k<info.mode_count && k<CIUKI_DISPLAY_MAX_MODES;k++)
                if(info.modes[k].id==d->v3_lease_preferred_mode){index=(int)k;break;}
        }
        if (index<0) {
            fprintf(stderr,"[win32] display lease=mode pid=%u serial=%u result=%d\n",pid,generation,index);
            return index;
        }
        mode=info.modes[index].id;
        d->v3_lease_tuple.native_width=info.modes[index].width;
        d->v3_lease_tuple.native_height=info.modes[index].height;
        d->v3_lease_tuple.native_bpp=info.modes[index].bpp;
    }
    return ciuki_win32_presenter_lease(d,pid,acquire,mode,w,h,bpp,generation);
}
static int win32_restart(struct desktop *d, uint32_t pid, uint32_t flags)
{ (void)d; return ciuki_win32_shell_restart(pid,flags); }
static int link_read(struct desktop *d, const char *path, struct desk_launch_record *record)
{
    (void)d;
    FILE *f=fopen(path,"rb"); if (!f) return -errno;
    uint8_t *bytes=malloc(DESK_LINK_BYTES+1); if (!bytes) { fclose(f); return -ENOMEM; }
    size_t n=fread(bytes,1,DESK_LINK_BYTES+1,f); int bad=ferror(f);
    if (fclose(f)) bad=1;
    int result=bad || n>DESK_LINK_BYTES || fm_link_decode(bytes,(unsigned)n,path,record) ? -EINVAL : 0;
    free(bytes); return result;
}
/* f2-95: the shortcut scan walks the Start Menu, the Windows desktop, /Games
 * and /Programs. On the T23 trial of image a4d9454e the worker (desktop#30)
 * repeated that walk every 2 s with a stat() per entry, re-read every
 * shortcut and asked CIUKI_DOSVM_GAME_QUERY for each bundled game (each query
 * mounts the games image and walks a program tree in the kernel): 12-50 % of
 * the CPU in kernel mode, holding the block cache that netsurf and the
 * compositor then waited for ([sched] inherit ... to=desktop#30
 * reason=cache count=424). Now the entry type, size and time come from the
 * directory enumeration itself (CIUKI_DIRENT_METADATA, no allocation-chain
 * walk); an unchanged shortcut (same path, size and time) keeps its decoded
 * record; a scan runs on request (start, Programs menu, program change,
 * window close, Windows restart) or after DESK_LINKS_RESCAN_NS; the bundled
 * games are queried only at start and after a program change. */
/* fx-idle43: explicit changes/Programs/refresh still request a scan at once.
 * Coalesce the fallback for external changes instead of walking every icon
 * and program tree six times a minute at an otherwise idle desktop. */
#define DESK_LINKS_RESCAN_NS 60000000000ull
struct link_stamp { uint64_t size; int64_t mtime; };
#define LINKS_PROGRAMS_DEPTH 3u   /* the user's Programs: links_list's walk and its watch (links_watch_roots) */
static const char *links_roots[]={"/Windows/Start Menu/Programs","/Windows/Desktop","/Games","/Programs"};
static const unsigned links_depth[]={3,1,3,3}, links_budget[]={128,128,256,256}, links_on_desktop[]={0,1,0,0};
struct links_scan {
    struct desk_link_entry *out; struct link_stamp *stamps; unsigned cap, count, budget;
    const struct desk_link_entry *previous; const struct link_stamp *previous_stamps; unsigned previous_count;
    unsigned stats, reads;
    unsigned dirs, entries, pauses; int pausable; uint64_t held_ns;   /* fx-deskspin: the links-scan record */
    char programs[USERS_PATH];
    struct desk_folder *folder;
};
/* 1 directory, 0 regular file, -1 anything else or gone. */
static int link_entry_kind(const char *file, const struct dirent *entry, struct link_stamp *stamp, struct links_scan *s)
{
    *stamp=(struct link_stamp){0,0};
#if defined(CIUKI_DIRENT_METADATA)
    if (entry->d_type==DT_DIR) return 1;
    if (entry->d_type==DT_REG) { stamp->size=entry->d_size; stamp->mtime=entry->d_mtime; return 0; }
    if (entry->d_type!=DT_UNKNOWN) return -1;
#else
    (void)entry; /* host builds: no enumeration metadata, stat as before */
#endif
    struct stat st; s->stats++;
    if (stat(file,&st)) return -1;
    if (S_ISDIR(st.st_mode)) return 1;
    if (!S_ISREG(st.st_mode)) return -1;
    stamp->size=(uint64_t)st.st_size; stamp->mtime=(int64_t)st.st_mtime;
    return 0;
}
static int link_reuse(const struct links_scan *s, const char *file, const struct link_stamp *stamp,
                      struct desk_launch_record *out)
{
    if (!stamp->mtime) return 0; /* no time: always read again */
    for (unsigned k=0;k<s->previous_count;k++)
        if (s->previous_stamps[k].size==stamp->size && s->previous_stamps[k].mtime==stamp->mtime &&
            !strcmp(s->previous[k].source,file)) { *out=s->previous[k].launch; return 1; }
    return 0;
}
/* Storage-worker snapshot: directory enumeration has no device ID. Only
 * recognized shortcut files need this physical stat; never defer it to UI. */
static int link_source_capture(struct desk_folder *folder,const char *path,struct desk_file_item *item)
{
    memset(item,0,sizeof(*item)); strcpy(item->path,path); item->volume=fm_volume(path);
    if (folder && item->volume>='A' && item->volume<='Z')
        item->generation=__atomic_load_n(&folder->media_generation[item->volume-'A'],__ATOMIC_ACQUIRE);
    const struct fm_vfs *fs=fm_native_vfs();
    int r=fs->stat_path(fs->ctx,path,&item->meta);
    if (!r && folder && item->volume>='A' && item->volume<='Z' &&
        item->generation!=__atomic_load_n(&folder->media_generation[item->volume-'A'],__ATOMIC_ACQUIRE)) r=-ESTALE;
    item->known=!r; return r;
}
/* fx-deskspin: the first logon's Start menu seed (customize_runtime.inc
 * custom_seed) is still writing the All Users Programs tree: its folders'
 * watch bursts are scanned once, after it. */
static int links_seeding(const struct desktop *d)
{
    const struct custom_worker *c=&custom_worker;
    return c->started && c->desktop==d && !__atomic_load_n(&c->seeded,__ATOMIC_ACQUIRE);
}
/* fx-deskspin: a rescan gives way to a program the user is starting (its
 * first window, the AppStarting feedback) between entries; the session's
 * first scan, which puts the shortcuts on the desktop, never waits. */
static void links_scan_pause(struct links_scan *s)
{
    while (s->pausable) {
        uint64_t step=links_pace_pause(__atomic_load_n(&links_starting,__ATOMIC_ACQUIRE),s->held_ns);
        if (!step) return;
        struct timespec ts={.tv_sec=0,.tv_nsec=(long)step}; nanosleep(&ts,NULL);
        s->held_ns+=step; s->pauses++;
    }
}
static void links_directory(struct links_scan *s, const char *path, unsigned desktop, unsigned cap, unsigned depth)
{
    if (!depth || !s->budget || s->count>=cap) return;
    links_scan_pause(s);
    DIR *dir=opendir(path); if (!dir) return;
    s->dirs++;
    struct dirent *entry;
    while (s->budget && s->count<cap && (entry=readdir(dir))) {
        if(ciuki_walk_entry_view(entry)) continue;
        s->budget--; s->entries++;
        links_scan_pause(s);
        if ((entry->d_name[0]=='.' && strcmp(entry->d_name,".ciuki")) || strchr(entry->d_name,'/') || strchr(entry->d_name,'\\')) continue;
        char file[260]; int n=snprintf(file,sizeof(file),"%s/%s",path,entry->d_name);
        if (n<0 || n>=(int)sizeof(file)) continue;
        struct link_stamp stamp; int kind=link_entry_kind(file,entry,&stamp,s);
        if (kind==1) { links_directory(s,file,desktop,cap,depth-1); continue; }
        if (kind || (!ciuki_reg_suffix(file,".lnk") && !ciuki_reg_suffix(file,".ciuki"))) continue;
        /* Whole entries are cleared: snapshots compare by bytes. */
        struct desk_link_entry *e=&s->out[s->count]; memset(e,0,sizeof(*e));
        s->stats++; if (link_source_capture(s->folder,file,&e->source_item)) continue;
        if (!link_reuse(s,file,&stamp,&e->launch)) { s->reads++; if (link_read(NULL,file,&e->launch)) continue; }
        snprintf(e->source,sizeof(e->source),"%s",file); e->desktop=desktop;
        e->source_size=stamp.size; e->source_modified=stamp.mtime; s->stamps[s->count++]=stamp;
    }
    closedir(dir);
}
/* The synthetic legacy shell entries' records (links_list, the watch set). */
static int links_builtin_path(const char *programs, char *out, size_t cap)
{
    const char *suffix=profile_path_tail(programs) ? strstr(programs,"/Start Menu/Programs") : NULL;
    /* fx-folderids: the machine records in this session's SETTINGS folder. */
    char spelled[96];
    /* l10n-ignore: profile folder paths, never shown */
    int n=suffix ? snprintf(out,cap,"%.*s/Settings/Shell Links",(int)(suffix-programs),programs) :
        snprintf(out,cap,"%s",ciuki_settings_path("/system/Settings/Shell Links",spelled,sizeof(spelled)));
    return n>0 && (size_t)n<cap;
}
static int links_list(struct links_scan *s)
{
    s->count=0;
    const char *common=profile_common_folder(36);
    if (s->programs[0] && strcmp(s->programs,common)) {
        /* sec-user-05: the user's Programs leave the All Users Start Menu at
         * least a quarter of the snapshot (Quake III, installed games). */
        s->budget=128; links_directory(s,s->programs,0,s->cap/4,LINKS_PROGRAMS_DEPTH);
    }
    for (unsigned r=0;r<sizeof(links_roots)/sizeof(*links_roots);r++) {
        s->budget=links_budget[r];
        const char *root=r==0?common:r==1 && profile_native(profile_root_path())?profile_common_folder(34):links_roots[r];
        links_directory(s,root,links_on_desktop[r],r ? s->cap : s->cap/2,links_depth[r]);
    }
    /* Synthetic legacy shell entries have private link records too. Keep
     * them in the worker snapshot for icons/hotkeys without adding another
     * Programs or desktop item for each record. */
    /* img53L: a profile of either layout (profile_path_tail); a native
     * session's records were looked for in the machine folder only. */
    char builtin[260];
    if (links_builtin_path(s->programs,builtin,sizeof(builtin))) { s->budget=128; links_directory(s,builtin,2,s->cap,1); }
    /* Stable labels independent of FAT enumeration order. */
    struct desk_link_entry *temp=s->count>1 ? malloc(sizeof(*temp)) : NULL;
    if (s->count>1 && !temp) return (int)s->count;
    for (unsigned i=1;i<s->count;i++) for (unsigned j=i;j && strcmp(s->out[j-1].launch.label,s->out[j].launch.label)>0;j--) {
        *temp=s->out[j-1]; s->out[j-1]=s->out[j]; s->out[j]=*temp;
        struct link_stamp t=s->stamps[j-1]; s->stamps[j-1]=s->stamps[j]; s->stamps[j]=t;
    }
    free(temp);
    return (int)s->count;
}
/* Discovery and stale-link reads share one sleeping worker. The shell never
 * waits for directory/disk/RPC I/O; it consumes only complete snapshots. */
struct links_worker {
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    int session_start;
    int scan_requested, games_requested, scanning, launch_requested, launch_busy, completed, result;
    int mail_done, mail_result, mail_native;   /* fx-gap61 axr3: a File > Send finished; mail_native: CiukiOS Mail takes mail_file */
    char mail_file[260];
    unsigned save_requested, save_game, save_busy, save_done, save_operation;
    int save_result;
    struct ciuki_dosvm_command save_command;
    unsigned games_removed;
    uint64_t games_retry_ns; /* a busy catalogue is retried by this worker */
    unsigned count;
    struct desktop *desktop;
    uint64_t scanned_ns;                       /* f2-95: last completed scan, 0 = none yet */
    unsigned scans, game_scans, stats, reads;  /* f2-95: totals for tests and diagnostics */
    unsigned published_gen;                    /* fx-deskspin: moves with every change of the published snapshot */
    unsigned why, scan_why;                    /* fx-ptdesk: LINKS_WHY_* of the pending request, of the scan running */
    uint64_t asked_ns, scan_asked_ns;          /* fx-ptdesk: the first request since the last scan began, the running scan's */
    char source[260];
    char profile_programs[USERS_PATH];
    int edit_requested, edit_busy, edit_done, edit_result;
    struct desk_file_item edit_item;
    struct desk_launch_record edit_record;
    unsigned char icon_valid[DESK_LINKS], scratch_icon_valid[DESK_LINKS];
    uint32_t icons[DESK_LINKS][DESK_SHORTCUT_PIXELS], scratch_icons[DESK_LINKS][DESK_SHORTCUT_PIXELS];
    char fallbacks[DESK_LINKS][48], scratch_fallbacks[DESK_LINKS][48];   /* fx-exeicons: target's type icon */
    int run_requested, run_busy, run_done, run_result;
    /* fx-doslongpath round 2: a launch or Run refused because the MS-DOS
     * program's folder exceeds 66 characters (desk_w32_dos_folder_over):
     * its MS-DOS path length, else 0; dos_folder is worker scratch. */
    int launch_dos_folder, run_dos_folder;
    char dos_folder[260];
    /* fx-syscolor: the scheme to reflect in the registry (scheme_registry.h), the last one written. */
    int scheme_requested, scheme_busy, scheme_done, scheme_result, scheme_written;
    uint64_t scheme_retry_ns;
    struct appearance scheme, scheme_last;
    char run_command[DESK_RUN_MAX];
    int history_requested, history_busy, history_done, history_error;
    uint64_t history_retry_ns, history_deadline_ns, history_drain_ns;
    unsigned history_attempts, history_epoch, history_job_epoch, history_drain_serial;
    char history_save[DESK_RUN_MAX];
    struct desk_run_history history, history_work;
    int browse_requested, browse_busy, browse_done, browse_error;
    char browse_path[260];
    struct du_file_list browse_list;   /* fx-bigfolders: the Run dialog's Browse folder, any number of entries */
    struct desk_launch_record requested_record; /* G19: explicit target/argument launch */
    /* filesperf3: a program's shell-open (Files, Printers, the self-test) owes its requester the DESK_TASK_RESULT
     * of the open itself: -ENOENT when the item to open is gone (the requester then says Windows 98's "Cannot
     * find the file ..."), 0 otherwise (any other failure is the shell's own notice, as before). */
    struct desk_launch_request open_request; int open_requested, open_missing;
    /* fx-pif: DOS program shortcut keys, scanned with the links. */
    struct dosbox_hotkey_entry dos_scratch[DESK_DOS_HOTKEYS], dos_published[DESK_DOS_HOTKEYS];
    unsigned dos_scratch_count, dos_count;
    unsigned cancel_launch,repair_result;uint64_t resolve_deadline;
    int repair_question,repair_answer;
    int repair_ui_answer; /* UI-only answer retained until mailbox acquisition */
    char repair_source[FM_PATH],repair_target[260];
    unsigned requested_origin, completed_origin; /* fx-autorun: DESK_LAUNCH_* of the queued record launch */
    /* fx-xprocwin round 3: the requester could set the foreground when it
     * asked (desk_fg_request_grants); a queued launch, shell-open, install or
     * File > Send hands that right on to the process it starts, or not. */
    int requested_fg, completed_fg;
    struct desk_link_entry published[DESK_LINKS], scratch[DESK_LINKS];
    struct link_stamp published_stamps[DESK_LINKS], scratch_stamps[DESK_LINKS];
};
static struct links_worker *links_worker;
static int links_profile_update(struct desktop *d)
{
    struct links_worker *w=links_worker;
    if (!w) return 1;
    if (du_mailbox_trylock(&w->mutex,&d->mailbox_retry)) return 0;
    if (w->scanning || w->launch_requested || w->launch_busy || w->save_requested || w->save_busy || w->edit_requested || w->edit_busy || w->edit_done) { pthread_mutex_unlock(&w->mutex); return 0; }
    /* deskicons: the same profile again (a theme, language or session event) keeps the shortcuts and their
     * icons on screen; the scan is asked for and replaces them when it has finished. */
    int same=w->count && !strcmp(w->profile_programs,d->sh.profile.programs);
    snprintf(w->profile_programs,sizeof(w->profile_programs),"%s",d->sh.profile.programs);
    if (!same) { w->count=0; w->published_gen++; }
    w->scanned_ns=0; w->scan_requested=1;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->mutex);
    if (!same) d->v3_link_count=0;
    return 1;
}
/* Render-owned snapshot: worker writes never race a paint using these pixels. */
static unsigned char links_icon_valid[DESK_LINKS];
static uint32_t links_icons[DESK_LINKS][DESK_SHORTCUT_PIXELS];
static char links_fallbacks[DESK_LINKS][48];
#define RUN_HISTORY_ATTEMPTS 4u
#define RUN_HISTORY_SAVE_NS 5000000000ull
#define RUN_HISTORY_DRAIN_NS 2000000000ull
/* Called with the worker mutex held. An in-flight call keeps its own command
 * and may finish, but its obsolete completion cannot resurrect pending work. */
static void run_history_abandon(struct links_worker *w)
{
    w->history_epoch++;
    w->history_save[0]=0;
    w->history_requested=w->history_done=0;
    w->history_retry_ns=w->history_deadline_ns=0;
    w->history_attempts=0;
}
static int run_history_idle(void)
{
    struct links_worker *w=links_worker; if (!w) return 1;
    if (du_mailbox_trylock(&w->mutex,&w->desktop->mailbox_retry)) return 0;
    int idle=!w->run_requested && !w->run_busy && !w->run_done &&
        !w->history_requested && !w->history_busy && !w->history_done && !w->history_retry_ns &&
        !w->history_save[0] && !w->desktop->sh.run_save_count;
    pthread_mutex_unlock(&w->mutex); return idle;
}
static int run_history_drain(struct desktop *d)
{
    struct links_worker *w=links_worker; if (!w) return 1;
    if (du_mailbox_trylock(&w->mutex,&d->mailbox_retry)) return 0;
    if (!w->history_drain_ns || w->history_drain_serial!=d->power.serial) {
        w->history_drain_serial=d->power.serial;
        w->history_drain_ns=d->now_ns+RUN_HISTORY_DRAIN_NS;
    }
    int expired=d->now_ns>=w->history_drain_ns;
    if (expired) {
        run_history_abandon(w);
        d->sh.run_save_count=d->sh.run_history_request=0;
    }
    /* History is best-effort. A program creation still has to complete. */
    int run_idle=!w->run_requested && !w->run_busy && !w->run_done;
    pthread_mutex_unlock(&w->mutex);
    return (expired && run_idle) || run_history_idle();
}
/* fx-deskspin: a rescan runs at THREAD_PRIORITY_IDLE (<ciuki/priority.h>:
 * level 1, below every normal thread), as Windows queues its background
 * shell work below the user's (IShellTaskScheduler ITSAT_MIN_PRIORITY).
 * Launches, edits, Run and the session's first scan (the desktop's
 * shortcuts at logon) keep the normal step.
 * fx-b2acc: that step is the kernel's idle class (proc_priority_kind), which
 * the 100 ms starvation dispatch does not serve (task.c
 * starvation_eligible): the rescan runs only while nothing else is ready.
 * It takes the file icon cache's lock (desk_shortcut_icon_load), which the
 * frame thread asks for without waiting, so the frame thread lends it the
 * normal step while an icon is owed (links_priority_lend). */
static int links_priority_step;   /* the step last asked for (host tests read it) */
static void links_priority(int step)
{
    if (links_priority_step==step) return;
    links_priority_step=step;
#ifdef __i386__
    (void)pthread_setschedprio(pthread_self(),step);
#endif
}
/* fx-b2acc: the frame thread waits for an icon cache (icon_retry_turn): the
 * shortcut worker, the one thread of the desktop that may hold it at the
 * idle step, runs at the normal step until its scan sets its own again. The
 * worker's cached step is not touched: its next links_priority call differs
 * from what it last asked for only when the scan state changed, and then it
 * sets the step itself. Asked again at every wait, so a step the worker set
 * between two waits is raised again. */
#ifndef __i386__
static unsigned links_lend_calls;   /* the boosts asked for (host tests count them) */
#endif
static void links_priority_lend(void)
{
    struct links_worker *w=links_worker;
    if (!w) return;
    links_lends++;   /* fx-ptdesk: icon_retry_record_line */
#ifdef __i386__
    (void)pthread_setschedprio(w->thread,CIUKI_THREAD_PRIORITY_NORMAL);
#else
    links_lend_calls++;
#endif
}
/* fx-deskspin: one record per scan, so the next slow scan explains itself:
 * its time, the walk and the icons, how much it held for a starting program,
 * what it read and why it ran. The first 8 of a session, then at most one
 * every 30 s (with the scans not recorded since). */
static unsigned links_record_count, links_record_skipped;
static uint64_t links_record_ns;
static char links_record_last[320];   /* the last record (host tests) */
static void links_scan_record(unsigned scan,const struct links_scan *s,uint64_t start,uint64_t walked,uint64_t end,int games,int prio,
                              unsigned why,uint64_t asked)
{
    if (links_record_count>=8 && links_record_ns && end-links_record_ns<30000000000ull) { links_record_skipped++; return; }
    links_record_count++; links_record_ns=end ? end : 1;
    int n=snprintf(links_record_last,sizeof(links_record_last),
            "[desktop] links-scan n=%u ms=%llu walk_ms=%llu icons_ms=%llu held_ms=%llu pauses=%u dirs=%u entries=%u links=%u stats=%u reads=%u games=%d prio=%d skipped=%u "
            "why=0x%x queued_ms=%llu start_ms=%llu\n",
            scan,(unsigned long long)((end-start)/1000000ull),(unsigned long long)((walked-start)/1000000ull),
            (unsigned long long)((end-walked)/1000000ull),(unsigned long long)(s->held_ns/1000000ull),s->pauses,s->dirs,s->entries,
            s->count,s->stats,s->reads,games,prio,links_record_skipped,
            why,(unsigned long long)(asked && start>asked ? (start-asked)/1000000ull : 0),(unsigned long long)(start/1000000ull));
    links_record_skipped=0;
    if (n>0 && (size_t)n<sizeof(links_record_last)) (void)write(STDERR_FILENO,links_record_last,(size_t)n);
}
#ifndef DESK_GAMES_REGISTRY
#define DESK_GAMES_REGISTRY "/System/Registry"
#endif
#define DESK_GAMES_RETRY_NS 2000000000ull
static int links_game_query(void *ctx,unsigned game,int remove,uint32_t *bytes)
{
    (void)ctx;if(remove)return -EPERM;
    struct ciuki_dosvm_command c={.version=CIUKI_DOSVM_VERSION,.size=sizeof(c)};c.launch.game=game;
    if(ciuki_dosvm(CIUKI_DOSVM_GAME_QUERY,&c))return -(errno?errno:EIO);
    *bytes=c.changed;return (int)c.state;
}
/* Its scan state (profile path, scratch) stays out of links_thread's 4 KiB target frame. */
__attribute__((noinline)) static void links_scan_once(struct links_worker *w, int games)
{
    struct links_scan s={.out=w->scratch,.stamps=w->scratch_stamps,.cap=DESK_LINKS,
        .previous=w->published,.previous_stamps=w->published_stamps,.previous_count=w->count,.folder=w->desktop->sh.folder};
    pthread_mutex_lock(&w->mutex);
    snprintf(s.programs,sizeof(s.programs),"%s",w->profile_programs);
    s.pausable=w->scans>0;
    pthread_mutex_unlock(&w->mutex);
    links_priority(s.pausable ? CIUKI_THREAD_PRIORITY_IDLE : CIUKI_THREAD_PRIORITY_NORMAL);
    uint64_t start=monotonic();
    __atomic_store_n(&links_scan_end_ns,0,__ATOMIC_RELEASE); __atomic_store_n(&links_scan_begin_ns,start ? start : 1,__ATOMIC_RELEASE);
    int count=links_list(&s);
    uint64_t walked=monotonic();
    memset(w->scratch_icon_valid,0,sizeof(w->scratch_icon_valid));
    memset(w->scratch_fallbacks,0,sizeof(w->scratch_fallbacks));
    for(unsigned k=0;k<s.count;k++) {
        links_scan_pause(&s);
        w->scratch_icon_valid[k]=(unsigned char)desk_shortcut_icon_load(w->scratch[k].source,w->scratch_stamps[k].mtime,w->scratch_icons[k],
                                                                          w->scratch_fallbacks[k],sizeof(w->scratch_fallbacks[k]));
    }
    /* deskicons: a shortcut whose icon could not be had in this scan (its program is being written, the
     * extraction is busy) keeps the one the previous scan published for the same file. */
    pthread_mutex_lock(&w->mutex);
    for(unsigned k=0;k<s.count;k++) if(!w->scratch_icon_valid[k])
        for(unsigned j=0;j<w->count;j++) if(w->icon_valid[j] && !strcmp(w->published[j].source,w->scratch[k].source)) {
            memcpy(w->scratch_icons[k],w->icons[j],sizeof(w->scratch_icons[k]));
            w->scratch_icon_valid[k]=1;break;
        }
    pthread_mutex_unlock(&w->mutex);
    for (unsigned k=0;k<s.count;k++) if (!w->scratch[k].launch.target_type)
        fm_link_identity(fm_native_vfs(),&w->scratch[k].launch);
    w->dos_scratch_count=dosbox_profile_hotkeys(w->dos_scratch,DESK_DOS_HOTKEYS);
    unsigned removed=w->games_removed;
    char game_detail[192];
    int game_result=games?desk_register_games(DESK_GAMES_REGISTRY,links_game_query,NULL,&removed,game_detail,sizeof(game_detail)):0;
    if(games && game_result<0 && game_result!=-EAGAIN && game_result!=-EBUSY)
        fprintf(stderr,"[desktop] game-registration error=%d detail=%s\n",-game_result,game_detail);
    pthread_mutex_lock(&w->mutex);
    w->games_removed=removed;
    if(games)w->games_retry_ns=game_result==FB_GAMES_BUSY || game_result==-EAGAIN || game_result==-EBUSY ? monotonic()+DESK_GAMES_RETRY_NS : 0;
    w->count=count>0 && count<=(int)DESK_LINKS ? (unsigned)count : 0;
    memcpy(w->published,w->scratch,w->count*sizeof(*w->published));
    memcpy(w->published_stamps,w->scratch_stamps,w->count*sizeof(*w->published_stamps));
    memcpy(w->icon_valid,w->scratch_icon_valid,sizeof(w->icon_valid));
    memcpy(w->icons,w->scratch_icons,w->count*sizeof(*w->icons));
    memcpy(w->fallbacks,w->scratch_fallbacks,sizeof(w->fallbacks));
    w->dos_count=w->dos_scratch_count; memcpy(w->dos_published,w->dos_scratch,w->dos_count*sizeof(*w->dos_published));
    uint64_t end=w->scanned_ns=monotonic(); w->scanning=0;
    __atomic_store_n(&links_scan_end_ns,end ? end : 1,__ATOMIC_RELEASE);
    w->scans++; w->game_scans+=!!games; w->stats+=s.stats; w->reads+=s.reads; w->published_gen++;
    unsigned scan=w->scans;
    pthread_mutex_unlock(&w->mutex);
    int prio=links_priority_step;
    links_priority(CIUKI_THREAD_PRIORITY_NORMAL);
    links_scan_record(scan,&s,start,walked,end,games,prio,w->scan_why,w->scan_asked_ns);
    desk_wake(w->desktop);
}
/* fx-restoreframe item 1: the restore-frame record's time outside its
 * frames (compositor.c restore_record_write): the loop's stages other than
 * the frames ("render"), the three largest named, its sleep in poll, and
 * the shortcut worker's scan time inside the record's window (a scan holds
 * the CPU and the file system the frames need: acc-indexed-ddraw-640's
 * links-scan why=0x4 beside the first repair). Storage and other processes
 * show as sleep or as the stage that waited for them. */
void desk_restore_outside_collect(int on)
{
    if (on) { memset(restore_marks,0,sizeof(restore_marks)); restore_sleep_cycles=0; }
    restore_collect=on;
}
int desk_restore_outside_line(char *line, size_t size, uint64_t begin_ns, uint64_t end_ns, uint64_t outside_ns)
{
    (void)outside_ns;
    unsigned mhz=desk_clock_mhz();
    uint64_t stages=0; unsigned top[3]={RESTORE_MARKS,RESTORE_MARKS,RESTORE_MARKS};
    for (unsigned i=0;i<RESTORE_MARKS && restore_marks[i].name;i++) {
        if (!strcmp(restore_marks[i].name,"render")) continue;
        stages+=restore_marks[i].cycles;
        for (unsigned k=0;k<3;k++) {
            if (top[k]<RESTORE_MARKS && restore_marks[top[k]].cycles>=restore_marks[i].cycles) continue;
            for (unsigned j=2;j>k;j--) top[j]=top[j-1];
            top[k]=i; break;
        }
    }
    /* Review r1 finding 5: the worker stores end=0 and then the new begin; a
     * begin is paired with an end only when the end read before and after it
     * agree (otherwise a scan started between the reads: no overlap counted). */
    uint64_t se=__atomic_load_n(&links_scan_end_ns,__ATOMIC_ACQUIRE), sb=__atomic_load_n(&links_scan_begin_ns,__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&links_scan_end_ns,__ATOMIC_ACQUIRE)!=se) sb=0;
    if (sb && !se) se=end_ns;   /* still scanning */
    uint64_t lb=sb>begin_ns ? sb : begin_ns, le=se<end_ns ? se : end_ns, links=sb && le>lb ? le-lb : 0;
#define RESTORE_US(c) (mhz ? (unsigned long long)((c)/mhz) : 0ull)
    int n=snprintf(line,size," stages_us=%llu sleep_us=%llu links_us=%llu",RESTORE_US(stages),RESTORE_US(restore_sleep_cycles),
                   (unsigned long long)(links/1000ull));
    for (unsigned k=0;k<3 && n>0 && (size_t)n<size;k++) {
        if (top[k]>=RESTORE_MARKS) break;
        n+=snprintf(line+n,size-(size_t)n," stage%u=%s stage%u_us=%llu",k+1,restore_marks[top[k]].name,k+1,RESTORE_US(restore_marks[top[k]].cycles));
    }
#undef RESTORE_US
    return n>0 && (size_t)n<size ? n : 0;
}
static int open_with_record(const char *path,struct desk_launch_record *record)
{
    if (!path || path[0]!='/' || strchr(path,'"')) return -EINVAL;
    memset(record,0,sizeof(*record)); snprintf(record->label,sizeof(record->label),"%s",_("Open With"));
    strcpy(record->target,"/Programs/files"); record->show=1;
    int n=snprintf(record->arguments,sizeof(record->arguments),"\"--file-action=%u:%s\"",FILES_OPEN_WITH,path);
    return n<0 || (unsigned)n>=sizeof(record->arguments) ? -E2BIG : 0;
}
static int history_transient(int error)
{ return error==-EPIPE || error==-ESRCH || error==-EAGAIN || error==-ETIMEDOUT || error==-EBUSY; }
static void links_history_once(struct links_worker *w)
{
    char command[DESK_RUN_MAX];
    pthread_mutex_lock(&w->mutex);
    unsigned epoch=w->history_job_epoch;
    if (epoch!=w->history_epoch) {
        w->history_busy=0; pthread_mutex_unlock(&w->mutex); desk_wake(w->desktop); return;
    }
    strcpy(command,w->history_save);
    w->history_attempts++;
    pthread_mutex_unlock(&w->mutex);
    int error=desk_run_history_load(&w->history_work);
    pthread_mutex_lock(&w->mutex);
    int current=epoch==w->history_epoch;
    pthread_mutex_unlock(&w->mutex);
    if (!error && current && command[0]) error=desk_run_history_add(&w->history_work,command);
    pthread_mutex_lock(&w->mutex);
    if (epoch!=w->history_epoch) {
        w->history_busy=0; pthread_mutex_unlock(&w->mutex); desk_wake(w->desktop); return;
    }
    if (!error) w->history=w->history_work;
    if (!history_transient(error)) w->history_save[0]=0;
    w->history_busy=0; w->history_done=1; w->history_error=error;
    pthread_mutex_unlock(&w->mutex); desk_wake(w->desktop);
}
static int link_cancelled(void *arg)
{
    struct links_worker *w=arg;
    return __atomic_load_n(&w->cancel_launch,__ATOMIC_ACQUIRE) || monotonic()>=w->resolve_deadline;
}
static int link_cancel(struct desktop *d)
{
    (void)d;struct links_worker *w=links_worker;if(!w)return 0;
    if (du_mailbox_trylock(&w->mutex,&d->mailbox_retry)) {
        /* Contended: only a link launch this thread started and has not yet
         * collected can be active; otherwise Esc belongs to the UI. */
        if (!d->launch_link_until) return 0;
        __atomic_store_n(&w->cancel_launch,1,__ATOMIC_RELEASE); return 1;
    }
    int active=w->launch_requested || w->launch_busy;
    if(active){__atomic_store_n(&w->cancel_launch,1,__ATOMIC_RELEASE);pthread_cond_signal(&w->changed);}
    pthread_mutex_unlock(&w->mutex);return active;
}
static void link_repair_answer(struct desktop *d,int yes)
{
    (void)d;struct links_worker *w=links_worker;if(!w)return;
    w->repair_ui_answer=yes ? 1 : -1;
    if (du_mailbox_trylock(&w->mutex,&d->mailbox_retry)) return;
    if(w->repair_question){w->repair_answer=yes ? 1 : -1;pthread_cond_signal(&w->changed);}
    w->repair_ui_answer=0;
    pthread_mutex_unlock(&w->mutex);
}
/* Only the worker waits for the user's choice. The input thread publishes
 * the question and signals the answer; filesystem work stays on this worker. */
static int link_repair_accept(void *ctx,const char *source,const char *target)
{
    struct links_worker *w=ctx;
    pthread_mutex_lock(&w->mutex);
    snprintf(w->repair_source,sizeof(w->repair_source),"%s",source);
    snprintf(w->repair_target,sizeof(w->repair_target),"%s",target);
    w->repair_question=1;w->repair_answer=0;
    pthread_mutex_unlock(&w->mutex);desk_wake(w->desktop);pthread_mutex_lock(&w->mutex);
    while(!w->repair_answer && !__atomic_load_n(&w->cancel_launch,__ATOMIC_ACQUIRE))
        pthread_cond_wait(&w->changed,&w->mutex);
    int accepted=w->repair_answer==1 && !__atomic_load_n(&w->cancel_launch,__ATOMIC_ACQUIRE);
    w->repair_question=0;
    /* UI time is outside the bounded filesystem search budget. */
    w->resolve_deadline=monotonic()+UINT64_C(3000000000);
    pthread_mutex_unlock(&w->mutex);return accepted;
}
static int links_edit_once(struct links_worker *w)
{
    /* Re-read the source before replacement: stale or deleted links
     * fail explicitly and are never silently recreated. */
    if (!w->desktop->sh.folder || !w->edit_item.known) return -ESTALE;
    int result=desk_folder_validate_items(w->desktop,&w->edit_item,1);
    if (result) return result;
    struct desk_launch_record *old=malloc(sizeof(*old));
    result=old ? link_read(NULL,w->edit_item.path,old) : -ENOMEM;
    if(!result) {
        struct desk_launch_record updated=w->edit_record;
        if(strcmp(old->target,updated.target)) {
            updated.target_type=updated.target_dev=0;updated.target_ino=updated.target_size=0;updated.target_modified=0;
        }
        fm_link_identity(fm_native_vfs(),&updated);
        result=desk_folder_validate_items(w->desktop,&w->edit_item,1);
        if (!result) result=desk_shortcut_write(w->edit_item.path,&updated);
    }
    free(old);
    return result;
}
/* fx-gap61 axr3: File > Send of Paint and WordPad. Windows 98 calls MAPISendDocuments on the default MAPI client; here that is the
 * Software\Clients\Mail client Files' Send To uses (fm_mail_send), and CiukiOS Mail when none is registered. 0 started, native=1 for
 * CiukiOS Mail, -errno on failure. */
static int mail_send_once(const char *file,int *native,int foreground)
{
    struct desk_launch_record *r=malloc(sizeof(*r)); char *draft=malloc(FM_PATH),folder[256];
    if(!r || !draft) { free(r); free(draft); return -ENOMEM; }
    const char *dir=profile_data(folder,sizeof(folder),"CiukiOS/Outgoing",1);
    if(!dir)dir=profile_temp();
    int e=fm_mail_send(fm_native_vfs(),file,dir,r,draft,NULL);
    if(e==FM_MAIL_SEND_NATIVE) { *native=1; e=0; }
    else if(!e) {
        e=ciuki_win32_shell_launch_origin(r,foreground ? 0u : DESK_LAUNCH_NO_FOREGROUND);   /* as Files' Send To (shell-open): no AutoPlay origin */
        if(e<0)(void)unlink(draft); else e=0;
    }
    free(r); free(draft); return e;
}
/* filesperf3: the item a shell-open named is itself gone (not a shortcut's target). Worker thread. */
static int shell_open_missing(const char *path)
{
    char posix[FM_PATH]; struct stat st;
    if (!strncmp(path,"http://",7) || !strncmp(path,"https://",8) || fm_posix_path(posix,path)) return 0;
    return stat(posix,&st) && errno==ENOENT;
}
/* fx-doslongpath round 2: the reason for an MS-DOS program refused because
 * its folder's MS-DOS path exceeds the 66 characters of the CDS (win32_launch.c
 * desk_w32_dos_folder_over; KB Q154059: Windows 95/98 keep the limit "by
 * design"). No Microsoft source shows the text Windows 98 displays, so the
 * notice names the limit and the remedy (lead decision 2026-11-28). The
 * folder path itself can reach 259 characters and does not fit the
 * 320-byte message: its length is given. */
static void desk_dos_folder_text(char *text,size_t cap,int length)
{
    const char *format=_("This DOS program cannot start in its folder: the folder's DOS path has %d characters, and DOS programs allow at most 66.\nMove the program to a folder with a shorter path, for example C:\\GAMES.");
    if (!format) format="%d";   /* never taken: the lookup is never NULL */
    snprintf(text,cap,format,length);
}
static void *links_thread(void *arg)
{
    desk_worker_role("links");
    struct links_worker *w=arg;
    if (w->session_start) {
        /* Crash restart preserves clients. Recovery checks owner identity;
         * all storage and process queries stay off the event loop. */
        const struct fm_vfs *fs=fm_native_vfs();
        int undo_reset=fm_undo_session_start(fs);
        if (undo_reset) fprintf(stderr,"[desktop] Undo session reset failed error=%d\n",undo_reset);
        int bin_reset=rb_session_start(fs);
        if (bin_reset) fprintf(stderr,"[desktop] Recycle Bin session reset failed error=%d\n",bin_reset);
    }
    for (;;) {
        pthread_mutex_lock(&w->mutex);
        while (!w->scan_requested && !w->launch_requested && !w->save_requested && !w->edit_requested && !w->run_requested && !w->history_requested && !w->browse_requested && !w->scheme_requested) pthread_cond_wait(&w->changed,&w->mutex);
        if (w->scheme_requested) {
            /* fx-syscolor: the scheme's registry copy, off the event loop (one exchange per value). */
            static struct appearance value;
            value=w->scheme; w->scheme_requested=0; w->scheme_busy=1;
            pthread_mutex_unlock(&w->mutex);
            int result=desk_scheme_registry_write(desk_w32_exchange,&value);
            pthread_mutex_lock(&w->mutex);
            if (!result) { w->scheme_last=value; w->scheme_written=1; }
            w->scheme_result=result; w->scheme_busy=0; w->scheme_done=1;
            pthread_mutex_unlock(&w->mutex);
            continue;
        }
        int launch=w->launch_requested, games=0; char path[260];
        int history=w->history_requested;
        int run=!history && w->run_requested,browse=!history && !run && w->browse_requested;
        unsigned save=w->save_requested,game=w->save_game;
        int edit=w->edit_requested;
        if(edit){w->edit_requested=0;w->edit_busy=1;}
        else if (save) { w->save_requested=0; w->save_busy=1; }
        else if (run) { w->run_requested=0; w->run_busy=1; }
        else if (history) { w->history_requested=0; w->history_busy=1; }
        else if (browse) { w->browse_requested=0; w->browse_busy=1; }
        else if (launch) { memcpy(path,w->source,sizeof(path)); w->launch_requested=0; w->launch_busy=1;
            w->completed_origin=w->requested_origin; w->requested_origin=0;
            w->completed_fg=w->requested_fg; w->requested_fg=1; }
        else { w->scan_requested=0; games=w->games_requested; w->games_requested=0; w->scanning=1;
            w->scan_why=w->why; w->scan_asked_ns=w->asked_ns; w->why=0; w->asked_ns=0; }
        pthread_mutex_unlock(&w->mutex);
        if(edit){
            int result=links_edit_once(w);
            pthread_mutex_lock(&w->mutex);
            w->edit_result=result;w->edit_done=1;w->edit_busy=0;w->scan_requested=1;
            pthread_mutex_unlock(&w->mutex);desk_wake(w->desktop);
        }else if (save) {
            struct ciuki_dosvm_command command={.version=CIUKI_DOSVM_VERSION,.size=sizeof(command)};
            command.launch.game=game;
            int result=ciuki_dosvm(save,&command) ? -errno : 0;
            pthread_mutex_lock(&w->mutex);
            w->save_result=result; w->save_command=command; w->save_operation=save;
            w->save_done=1; w->save_busy=0; pthread_mutex_unlock(&w->mutex);
        } else if (run) {
            struct desk_launch_record *r=malloc(sizeof(*r)); int result=-ENOMEM;
            if (r) result=desk_run_resolve(fm_native_vfs(),w->run_command,run_environment,NULL,r);
            if (!result) result=ciuki_win32_shell_launch(r);
            int dos_folder=r && result==-ENAMETOOLONG ? desk_w32_dos_folder_over(r,w->dos_folder,sizeof(w->dos_folder)) : 0;
            free(r);
            pthread_mutex_lock(&w->mutex);
            w->run_result=result; w->run_busy=0; w->run_done=1; w->run_dos_folder=dos_folder>0 ? dos_folder : 0;
            pthread_mutex_unlock(&w->mutex); desk_wake(w->desktop);
        } else if (history) {
            links_history_once(w);
        } else if (browse) {
            struct du_file_list list; int error=du_file_list_read(NULL,du_posix_list_each,NULL,w->browse_path,&list);
            if (error==-ENOTDIR) { struct stat st; if (!stat(w->browse_path,&st) && S_ISREG(st.st_mode)) error=1; }
            pthread_mutex_lock(&w->mutex);
            du_file_list_free(&w->browse_list); w->browse_list=list; w->browse_error=error; w->browse_busy=0; w->browse_done=1;
            pthread_mutex_unlock(&w->mutex); desk_wake(w->desktop);
        } else if (launch==5) {
            /* fx-gap61 axr3: File > Send. The registered mail client gets the draft off the event loop; no client: CiukiOS Mail. */
            int native=0, result=mail_send_once(path,&native,w->completed_fg);
            pthread_mutex_lock(&w->mutex);
            w->mail_result=result; w->mail_native=native; snprintf(w->mail_file,sizeof(w->mail_file),"%s",path);
            w->mail_done=1; w->launch_busy=0; pthread_mutex_unlock(&w->mutex); desk_wake(w->desktop);
        } else if (launch) {
            w->resolve_deadline=monotonic()+UINT64_C(3000000000);
            struct fm_link_resolution resolution={.cancelled=link_cancelled,.accept=link_repair_accept,.ctx=w};
            struct desk_launch_record *r=malloc(sizeof(*r));
            int result=-ENOMEM;
            if (r && launch==3) {
                *r=w->requested_record;
                result=fm_launch_record_resolve_ex(fm_native_vfs(),r,&resolution);
            }
            else if(r && launch==2){
                memset(r,0,sizeof(*r));snprintf(r->label,sizeof(r->label),"%s",_("Install"));
                snprintf(r->target,sizeof(r->target),"%s",path);r->show=1;
                snprintf(r->directory,sizeof(r->directory),"%s",path);
                char *slash=strrchr(r->directory,'/');if(slash)*slash=0;
                result=0;
            }else if(r && launch==4) {
                result=fm_launch_resolve_ex(fm_native_vfs(),path,NULL,r,&resolution);
                if (result==1) result=0; /* folder is a Files launch record */
                if (result==-ENOENT && shell_open_missing(path)) { pthread_mutex_lock(&w->mutex); w->open_missing=1; pthread_mutex_unlock(&w->mutex); }
                if (desk_session_handoff(path,"open-")) (void)unlink(path);   /* fx-settings-save-2: personal or machine folder */
            }else if(r) {
                result=fm_launch_resolve_ex(fm_native_vfs(),path,NULL,r,&resolution);
                if (result==1) result=0;
            }
            if (r && result==-ENOEXEC && launch!=2) {
                char unresolved[260]; snprintf(unresolved,sizeof(unresolved),"%s",r->target[0]?r->target:path);
                result=open_with_record(unresolved,r);
            }
            /* A direct executable launch has no shortcut file to repair. */
            if(!result && link_cancelled(w))result=-ECANCELED;
            if (!result) result=ciuki_win32_shell_launch_origin(r,w->completed_origin|(w->completed_fg ? 0u : DESK_LAUNCH_NO_FOREGROUND));
            int dos_folder=r && result==-ENAMETOOLONG ? desk_w32_dos_folder_over(r,w->dos_folder,sizeof(w->dos_folder)) : 0;
            free(r);
            /* fx-w32first: a launch rescans the shortcuts only when it rewrote one
             * (a repaired target). The full walk otherwise ran during every
             * program's start (T23 b768d41c: the links worker desktop#50 at
             * 304 per mille, 291 of it in the kernel, and "[sched] inherit
             * from=telephon.exe to=desktop#50 reason=drive" while the Win32
             * loader bound its DLLs). New shortcuts of an installer are found
             * when its last window closes and on the program-change notice. */
            pthread_mutex_lock(&w->mutex); w->repair_result=resolution.result; w->result=result; w->completed=1; w->launch_busy=0;
            w->launch_dos_folder=dos_folder>0 ? dos_folder : 0;
            if (resolution.result==FM_LINK_REPAIRED) w->scan_requested=1;
            pthread_mutex_unlock(&w->mutex); desk_wake(w->desktop);
        } else links_scan_once(w,games);
    }
    return NULL;
}
/* f2-95: request policy, called with the worker's mutex held. A forced
 * request waits for a scan in progress (it may predate the change). */
static void links_request(struct links_worker *w, struct desktop *d, uint64_t now)
{
    unsigned force=d->v3_links_force;
    int games_due=w->games_retry_ns && now>=w->games_retry_ns;
    if ((force || games_due) && !w->scanning) {
        if(games_due){w->games_requested=1;w->games_retry_ns=0;}
        w->scan_requested=1; if (force&DESK_LINKS_GAMES) w->games_requested=1;
        w->why|=links_why ? links_why : LINKS_WHY_OTHER; links_why=0; if (!w->asked_ns) w->asked_ns=now ? now : 1;
        d->v3_links_force=0; pthread_cond_signal(&w->changed);
    } else if (!force && !d->links_watched && !w->scan_requested && !w->scanning && w->scanned_ns &&
               now-w->scanned_ns>=DESK_LINKS_RESCAN_NS && !links_seeding(d) &&
               !__atomic_load_n(&links_starting,__ATOMIC_ACQUIRE)) {   /* fx-deskspin: not during a seed or a program start */
        /* fx-idlework2: only while a shortcut root has no directory watch. */
        w->why|=LINKS_WHY_RESCAN; if (!w->asked_ns) w->asked_ns=now ? now : 1;
        w->scan_requested=1; pthread_cond_signal(&w->changed);
    }
}
static uint64_t links_games_deadline(struct desktop *d)
{
    struct links_worker *w=links_worker;
    if(!w || w->desktop!=d)return UINT64_MAX;
    if(du_mailbox_trylock(&w->mutex,&d->mailbox_retry))return UINT64_MAX;
    uint64_t next=!w->scanning && w->games_retry_ns ? w->games_retry_ns : UINT64_MAX;
    pthread_mutex_unlock(&w->mutex);return next;
}
/* ---- fx-idlework2: shortcut folder watches. Windows 98's shell learns of
 * new, renamed and removed shortcuts from change notifications on its
 * folders (FindFirstChangeNotification, SHChangeNotify), not by rescanning.
 * Every root links_list walks gets a CIUKI_DIR_WATCH (subtree where the walk
 * descends); a root that does not exist yet is watched through its nearest
 * existing ancestor (names only); when it fires, the missing roots it serves
 * are probed and only a root that now exists is armed (links_watch.h).
 * A change is re-armed at once and its burst scanned once (links_pace.h,
 * fx-deskspin: an installer or the Start menu seed writes many files); the
 * 60 s rescan remains only while a root
 * could not be watched (links_request). Opening and arming do directory
 * I/O, so they run in a job, never on the input thread; the job also
 * closes what the previous set no longer needs, which the input thread
 * stops polling first. */
#define LINKS_WATCH_FILTER (CIUKI_DIR_NOTIFY_FILE_NAME|CIUKI_DIR_NOTIFY_DIR_NAME|CIUKI_DIR_NOTIFY_LAST_WRITE)
#define LINKS_WATCH_NAMES (CIUKI_DIR_NOTIFY_FILE_NAME|CIUKI_DIR_NOTIFY_DIR_NAME)
/* fx-duke3dperf: the set and its rules are links_watch.h's. */
static struct links_watch_set links_watch;
static struct links_watch_job {
    struct cp_job job;
    char programs[USERS_PATH];
    struct links_watch_set old, fresh;
    unsigned probe, ended; int full;
    uint64_t ms;
} links_watch_job;
static int links_watch_stale=1;
static unsigned links_watch_probe, links_watch_ended;   /* roots the next job probes / arms again */
static char links_watch_programs[USERS_PATH];
static unsigned links_watch_scans;
/* The roots links_list walks, in its order; subtree where it descends. */
static unsigned links_watch_roots(const char *programs, char out[][260], unsigned char *subtree, unsigned cap)
{
    unsigned n=0;
    const char *common=profile_common_folder(36);
    if (programs[0] && (!common || strcmp(programs,common)) && n<cap) { snprintf(out[n],260,"%s",programs); subtree[n++]=LINKS_PROGRAMS_DEPTH; }
    for (unsigned r=0;r<sizeof(links_roots)/sizeof(*links_roots) && n<cap;r++) {
        const char *root=r==0?common:r==1 && profile_native(profile_root_path())?profile_common_folder(34):links_roots[r];
        if (!root) continue;
        /* fx-q3cpu2 round 2: the levels links_list walks under this root
         * (links_directory's depth), not its whole subtree: C:/Games holds
         * installed games' own trees, far more directories than the kernel
         * follows exactly, and a watch that cannot follow its tree signals
         * every write on the volume (abi.h CIUKI_DIR_WATCH_WIDE). */
        snprintf(out[n],260,"%s",root); subtree[n++]=(unsigned char)(links_depth[r]>1 ? links_depth[r] : 0);
    }
    if (n<cap && links_builtin_path(programs,out[n],260)) subtree[n++]=0;
    return n;
}
/* fx-duke3dperf round 2: the kind of each root of links_watch_roots, in its
 * order, for the record (no path: a profile path names its user): u the
 * user's Programs, c common Programs, d Desktop, g /Games, p /Programs,
 * b the built-in entries' Settings/Shell Links. */
static unsigned links_watch_kinds(const char *programs, char *out, unsigned cap)
{
    unsigned n=0;
    const char *common=profile_common_folder(36);
    static const char kind[]={'c','d','g','p'};
    if (programs[0] && (!common || strcmp(programs,common)) && n<cap) out[n++]='u';
    for (unsigned r=0;r<sizeof(links_roots)/sizeof(*links_roots) && n<cap;r++) {
        const char *root=r==0?common:r==1 && profile_native(profile_root_path())?profile_common_folder(34):links_roots[r];
        if (root) out[n++]=r<sizeof(kind) ? kind[r] : '?';
    }
    if (n<cap) out[n++]='b';
    return n;
}
/* The kinds of the roots watched through an ancestor ("-": none). */
static void links_watch_missing(const struct links_watch_set *w, const char *programs, char *out, size_t cap)
{
    char kinds[LINKS_WATCH_MAX+8]; unsigned n=links_watch_kinds(programs,kinds,sizeof(kinds)); size_t at=0;
    unsigned mask=0;
    for (unsigned k=0;k<w->count && k<LINKS_WATCH_MAX;k++) if (w->ancestor[k]) mask|=w->serves[k];
    for (unsigned r=0;r<n && r<32 && at+1<cap;r++) if (mask&(1u<<r)) out[at++]=kinds[r];
    if (!at && cap>1) out[at++]='-';
    if (cap) out[at<cap ? at : cap-1]=0;
}
static int links_watch_open_dir(void *ctx, const char *path)
{
    (void)ctx;
    int fd=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    return fd>=0 ? fd : -errno;
}
static int links_watch_arm(void *ctx, int fd, int ancestor, int subtree, int *wide)
{
    (void)ctx;
    /* fx-q3cpu2 round 2: subtree is the number of levels the scan walks
     * (links_watch_roots); a kernel that knows only the whole subtree
     * refuses a level count with EINVAL and gets the old request. */
    struct ciuki_dir_watch w={.version=CIUKI_DIR_WATCH_VERSION,.size=sizeof(w),
        .filter=ancestor ? LINKS_WATCH_NAMES : LINKS_WATCH_FILTER,.subtree=(uint32_t)subtree};
    if (ciuki_devctl(fd,CIUKI_DIR_WATCH,&w,sizeof(w))) {
        if (errno!=EINVAL || subtree<2) return errno ? -errno : -EIO;
        w=(struct ciuki_dir_watch){.version=CIUKI_DIR_WATCH_VERSION,.size=sizeof(w),
            .filter=ancestor ? LINKS_WATCH_NAMES : LINKS_WATCH_FILTER,.subtree=1u};
        fprintf(stderr,"[desktop] links watch levels=%d refused: whole subtree\n",subtree);
        if (ciuki_devctl(fd,CIUKI_DIR_WATCH,&w,sizeof(w))) return errno ? -errno : -EIO;
    }
    *wide=!!(w.flags&CIUKI_DIR_WATCH_WIDE);
    return 0;
}
static void links_watch_close(void *ctx, int fd) { (void)ctx; close(fd); }
__attribute__((noinline)) static void links_watch_work(void *ctx)
{
    struct links_watch_job *j=ctx; desk_worker_role("links-watch");
    static char roots[LINKS_WATCH_MAX][260];
    unsigned char subtree[LINKS_WATCH_MAX];
    uint64_t start=monotonic();
    unsigned n=links_watch_roots(j->programs,roots,subtree,LINKS_WATCH_MAX);
    const struct links_watch_io io={links_watch_open_dir,links_watch_arm,links_watch_close,NULL};
    links_watch_build(&io,roots,subtree,n,&j->old,j->probe,j->ended,j->full,&j->fresh);
    j->ms=(monotonic()-start)/1000000ull;
}
static void links_watch_submit(struct desktop *d, int full)
{
    struct links_watch_job *j=&links_watch_job;
    if (j->job.started) return;
    snprintf(j->programs,sizeof(j->programs),"%s",d->sh.profile.programs);
    j->full=full; j->probe=links_watch_probe; j->ended=links_watch_ended;
    j->old=links_watch; links_watch=(struct links_watch_set){0};   /* no longer polled */
    d->links_watched=0;
    if (cp_job_start(&j->job,links_watch_work,j,d->wake,d->wake_ctx)) { links_watch=j->old; j->old=(struct links_watch_set){0}; return; }
    links_watch_stale=0; links_watch_probe=links_watch_ended=0;
    snprintf(links_watch_programs,sizeof(links_watch_programs),"%s",d->sh.profile.programs);
}
static void links_watch_turn(struct desktop *d)
{
    struct links_watch_job *j=&links_watch_job;
    if (cp_job_ready(&j->job)) {
        cp_job_finish(&j->job);
        links_watch=j->fresh; j->fresh=(struct links_watch_set){0};
        d->links_watched=links_watch_complete(&links_watch);   /* fx-q3cpu2 round 2: a wide root keeps the rescan */
        char missing[16];
        links_watch_missing(&links_watch,j->programs,missing,sizeof(missing));
        fprintf(stderr,"[desktop] links watch roots=%u watched=%u unwatched=%u wide=%u ancestors=%u reason=%s kept=%u probed=%u armed=%u closed=%u ms=%llu missing=%s names_only=%u\n",
                links_watch.roots,links_watch.count,links_watch.unwatched,links_watch.wide,links_watch.ancestors,
                links_watch_why(links_watch.why),links_watch.kept,links_watch.probed,links_watch.armed,links_watch.closed,
                (unsigned long long)j->ms,missing,links_watch.names_only);   /* fx-q3cpu2 round 2 */
        /* A change between the last scan and the arming of a new watch is
         * not lost. Kept watches stayed armed, and a probe that found its
         * roots still missing armed nothing: no scan (fx-duke3dperf). */
        if (links_watch.armed) { d->v3_links_force|=DESK_LINKS_SCAN; d->v3_links_next=0; links_why|=LINKS_WHY_WATCH; }
    }
    if (!j->job.started && d->shell && !d->power.state && !d->sh.gate && links_worker) {
        int full=links_watch_stale || strcmp(links_watch_programs,d->sh.profile.programs);
        if (full || links_watch_probe || links_watch_ended) links_watch_submit(d,full);
    }
    int starting=desk_launch_starting && desk_launch_starting(d);
    /* fx-restoreframe item 2: while the screen comes back to the desktop
     * (a lease being revoked, its restore frame, the repair of the lost
     * screen) a burst's scan waits and a running one pauses between
     * entries, as for a program starting. On acc-indexed-ddraw-640 the paced
     * scan (why=0x4) started 150 ms after every revoke and ran 240-310 ms
     * beside the first repair, whose frames it made two to three times
     * dearer (compositor.c repair_schedule_fit). Windows sends
     * WM_DISPLAYCHANGE to every top-level window when the resolution has
     * changed (Microsoft Learn, WM_DISPLAYCHANGE) and they repaint; the
     * shell's background work runs below the user's (links_pace.h). The
     * hold ends with the repair: within its bound (compositor.c
     * repair_bound_ns). */
    int returning=desk_display_returning(d);
    __atomic_store_n(&links_starting,starting || returning,__ATOMIC_RELEASE);   /* a running scan pauses (links_scan_pause) */
    if (links_pace_due(&links_pace,d->now_ns,starting || returning || links_seeding(d))) {
        d->v3_links_force|=DESK_LINKS_SCAN; d->v3_links_next=0; links_why|=LINKS_WHY_PACE;
    }
    /* A finished scan is shown on the turn its worker woke, not at the
     * next 2 s refresh turn (which an idle session may not have). */
    struct links_worker *w=links_worker;
    if (w) {
        unsigned scans=__atomic_load_n(&w->scans,__ATOMIC_ACQUIRE);
        if (scans!=links_watch_scans) { links_watch_scans=scans; d->v3_links_next=0; }
    }
}
static unsigned links_watch_poll_set(const struct desktop *d, struct pollfd *out, unsigned cap)
{
    if (!d->shell || d->power.state || d->sh.gate || links_watch_job.job.started) return 0;
    unsigned n=0;
    for (unsigned k=0;k<links_watch.count && n<cap;k++) out[n++]=(struct pollfd){links_watch.fd[k],POLLIN,0};
    return n;
}
/* fx-notify, fx-updatedist: a desktop-started service's notification channel (the print spooler, the Automatic
 * Updates agent): its DESK_NOTIFY messages become the shell's notifications of that kind; a closed channel is dropped. */
static void service_channel(struct desktop *d, int *channel, int *open, int kind)
{
    struct ciuki_message m;
    for (unsigned k=0;k<16;k++) {
        int r=ciuki_channel_recv(*channel,&m,DONTWAIT);
        if (r<=0) { if (!r || (errno!=EAGAIN && errno!=EINTR)) { close(*channel); *open=0; } break; }
        for (unsigned f=0;f<m.fd_count && f<4;f++) close(m.fds[f]);
        struct desk_packet p;
        if (!m.fd_count && desk_parse(&m,1,NULL,&p) && p.opcode==DESK_NOTIFY) desk_shell_notify_service(d,kind,&p);
    }
}
static void links_watch_result(struct desktop *d, const struct pollfd *p, unsigned n)
{
    for (unsigned k=0;k<n && k<links_watch.count;k++) {
        int rearm=0;
        if ((p[k].revents&POLLIN) && !(p[k].revents&(POLLNVAL|POLLERR|POLLHUP))) {
            /* FindNextChangeNotification before the scan: a change during it signals again. */
            struct ciuki_dir_watch w={.version=CIUKI_DIR_WATCH_VERSION,.size=sizeof(w),
                .filter=links_watch.ancestor[k] ? LINKS_WATCH_NAMES : LINKS_WATCH_FILTER};
            rearm=ciuki_devctl(links_watch.fd[k],CIUKI_DIR_WATCH,&w,sizeof(w)) ? -1 : 0;
        }
        unsigned ended=links_watch_ended;
        /* fx-duke3dperf: an ancestor's signal probes its missing roots in
         * the next job; an ended watch arms its own roots again; the other
         * watches stay. Only a root's own watch paces a scan. */
        if (links_watch_event(&links_watch,k,p[k].revents,rearm,&links_watch_probe,&links_watch_ended))
            links_pace_signal(&links_pace,d->now_ns);
        if (links_watch_ended!=ended) d->links_watched=0;
    }
}
static int links_snapshot(struct desktop *d, struct desk_link_entry *out, unsigned cap)
{
    struct links_worker *w=links_worker;
    if (!w) return -EAGAIN;
    if (du_mailbox_trylock(&w->mutex,&d->mailbox_retry)) {
        d->v3_links_next=0; return -EAGAIN;
    }
    unsigned n=w->count<cap ? w->count : cap;
    /* fx-deskspin: nothing was published since this snapshot was taken: no
     * byte compare and copy of the 320 KiB icon array (acc-desktop-cd
     * 7b4f6e4d: three of five samples of the desktop thread were this
     * memcmp/memcpy, once per scan and per worker-busy retry). */
    static const struct desk_link_entry *adopted_out; static unsigned adopted_gen; static const struct links_worker *adopted_w;
    if (adopted_out==out && adopted_w==w && adopted_gen==w->published_gen && n==d->v3_link_count) {
        links_request(w,d,monotonic());
        pthread_mutex_unlock(&w->mutex); return -EAGAIN;
    }
    adopted_out=out; adopted_w=w; adopted_gen=w->published_gen;
    int same=n==d->v3_link_count && !memcmp(out,w->published,n*sizeof(*out));
    same=same && !memcmp(links_icon_valid,w->icon_valid,n*sizeof(*links_icon_valid)) &&
        !memcmp(links_icons,w->icons,n*sizeof(*links_icons)) && !memcmp(links_fallbacks,w->fallbacks,n*sizeof(*links_fallbacks));
    if (!same) memcpy(out,w->published,n*sizeof(*out));
    memcpy(links_icon_valid,w->icon_valid,n*sizeof(*links_icon_valid));
    memcpy(links_icons,w->icons,n*sizeof(*links_icons));
    memcpy(links_fallbacks,w->fallbacks,n*sizeof(*links_fallbacks));
    d->dos_hotkey_count=w->dos_count;
    for (unsigned k=0;k<w->dos_count;k++) {
        d->dos_hotkeys[k].hotkey=w->dos_published[k].hotkey;
        memcpy(d->dos_hotkeys[k].command,w->dos_published[k].command,sizeof(d->dos_hotkeys[k].command));
        memcpy(d->dos_hotkeys[k].name,w->dos_published[k].name,sizeof(d->dos_hotkeys[k].name));
    }
    links_request(w,d,monotonic());
    pthread_mutex_unlock(&w->mutex); return same ? -EAGAIN : (int)n;
}
static int link_cached(struct desktop *d,const char *source,struct desk_launch_record *out)
{
    for (unsigned k=0;k<d->v3_link_count;k++) if (!strcmp(source,d->v3_links[k].source)) { *out=d->v3_links[k].launch; return 0; }
    return -ENOENT;
}
static int drop_snapshot(struct desktop *d)
{
    /* Channel attachments are read-only surface grants, never file fds.
     * Serialize the shell-owned list and release the writable mapping
     * before publication so a queued drop has independent immutable bytes. */
    const struct sh_dnd *g=&d->sh.dnd;
    if (!g->count || g->count>DESK_DRAG_ITEMS) return -1;
    unsigned bytes=2;
    for (unsigned k=0;k<g->count;k++) {
        size_t n=strlen(g->paths[k]);
        if (!n || n>=FM_PATH || g->paths[k][0]!='/' || !desk_utf8_valid((const uint8_t *)g->paths[k],(unsigned)n)) return -1;
        if (strchr(g->paths[k],'\\') || strchr(g->paths[k],':')) return -1;
        const char *part=g->paths[k]+1;
        while (*part) {
            const char *end=strchr(part,'/'); size_t len=end ? (size_t)(end-part) : strlen(part);
            if (!len || (len==1 && part[0]=='.') || (len==2 && part[0]=='.' && part[1]=='.')) return -1;
            if (!end) break;
            part=end+1;
        }
        bytes+=(unsigned)n+2;
    }
    unsigned rows=(bytes+4+4095)/4096;
    int fd=ciuki_surface_create(1024,rows,CIUKI_SURFACE_XRGB8888);
    if (fd<0) return -1;
    uint8_t *out=ciuki_surface_map(fd,PROT_READ|PROT_WRITE);
    if (!out || out==MAP_FAILED) { close(fd); return -1; }
    desk_put32(out,bytes); memcpy(out+4,"X\n",2); unsigned at=6;
    for (unsigned k=0;k<g->count;k++) {
        size_t n=strlen(g->paths[k]);
        out[at++]=g->types && g->types[k]=='D' ? 'D' : 'F';
        memcpy(out+at,g->paths[k],n); at+=(unsigned)n; out[at++]='\n';
    }
    if (munmap(out,rows*4096)) { close(fd); return -1; }
    return fd;
}
/* fx-exeicons: a shortcut without an own icon shows its target's type
 * (a document, a folder, a bundled DOS game), as Windows 98 does. */
static const uint32_t *link_icon_cached(struct desktop *d,const char *source,unsigned size)
{
    if(size!=16 && size!=32)return NULL;
    for(unsigned k=0;k<d->v3_link_count;k++)if(!strcmp(source,d->v3_links[k].source))
        return links_icon_valid[k] ? links_icons[k]+(size==32 ? 16*16 : 0) :
               links_fallbacks[k][0] ? desk_shell_icon(du_icon_name(links_fallbacks[k]),(int)size) : NULL;
    return NULL;
}
static int link_save_async(struct desktop *d,const struct desk_file_item *item,const struct desk_launch_record *record)
{
    if(!item || !item->path[0] || !record || !desk_launch_valid(record))return -EINVAL;
    if (!item->known) return -ESTALE;
    struct links_worker *w=links_worker;
    if(!w || w->desktop!=d || pthread_mutex_trylock(&w->mutex))return -EBUSY;
    int result=0;
    if(w->edit_requested || w->edit_busy || w->edit_done)result=-EBUSY;
    else {
        w->edit_item=*item;w->edit_record=*record;w->edit_requested=1;
        pthread_cond_signal(&w->changed);
    }
    pthread_mutex_unlock(&w->mutex);return result;
}
static int link_launch_async(struct desktop *d,const struct desk_launch_record *record)
{
    struct links_worker *w=links_worker;
    if (!w || pthread_mutex_trylock(&w->mutex)) return -EBUSY;
    if (w->launch_requested || w->launch_busy || w->completed) { pthread_mutex_unlock(&w->mutex); return -EBUSY; }
    const char *source=NULL;
    for (unsigned k=0;k<d->v3_link_count;k++) if (!memcmp(record,&d->v3_links[k].launch,sizeof(*record))) source=d->v3_links[k].source;
    if (!desk_launch_valid(record)) { pthread_mutex_unlock(&w->mutex); return -EINVAL; }
    if (source) { snprintf(w->source,sizeof(w->source),"%s",source); w->launch_requested=1;__atomic_store_n(&w->cancel_launch,0,__ATOMIC_RELEASE); w->requested_origin=d->launch_request.origin; }
    else { w->requested_record=*record; w->launch_requested=3;__atomic_store_n(&w->cancel_launch,0,__ATOMIC_RELEASE); w->requested_origin=d->launch_request.origin; }
    w->requested_fg=desk_fg_request_grants(d);   /* fx-xprocwin round 3 */
    d->launch_link_until=d->now_ns+5000000000ull;
    desk_cursor_update(d);
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->mutex); return 0;
}
static int run_submit(struct desktop *d,const char *command)
{
    if (!command || strlen(command)>=DESK_RUN_MAX) return -E2BIG;
    struct links_worker *w=links_worker; if (!w) return -ENOSYS;
    if (du_mailbox_trylock(&w->mutex,&d->mailbox_retry)) return -EBUSY;
    int result=0;
    if (w->run_requested || w->run_busy || w->run_done) result=-EBUSY;
    else { d->launch_run_until=d->now_ns+5000000000ull; desk_cursor_update(d); strcpy(w->run_command,command); w->run_requested=1; pthread_cond_signal(&w->changed); }
    pthread_mutex_unlock(&w->mutex); return result;
}
/* fx-gap61 axr3 (d->mail_send): queue the worker's File > Send, or start CiukiOS Mail at once when there is no worker. */
static int mail_send_path(struct desktop *d,const char *file)
{
    if (!file || file[0]!='/' || strlen(file)>150) return -EINVAL;
    struct links_worker *w=links_worker;
    if (!w) {
        char argument[DESK_ARG_MAX+1]; snprintf(argument,sizeof(argument),"--attach=%s",file);
        return desk_task_launch(d,"mail",argument);
    }
    if (pthread_mutex_trylock(&w->mutex)) return -EBUSY;
    int e=0;
    if (w->launch_requested || w->launch_busy || w->completed || w->mail_done) e=-EBUSY;
    else { strcpy(w->source,file); w->launch_requested=5; w->requested_fg=desk_fg_request_grants(d); __atomic_store_n(&w->cancel_launch,0,__ATOMIC_RELEASE); pthread_cond_signal(&w->changed); }
    pthread_mutex_unlock(&w->mutex); return e;
}
static int shell_open_path(struct desktop *d,const char *path)
{
    (void)d;
    if (!path || strlen(path)>=260 || (path[0]!='/' && !(path[0] && path[1]==':') &&
        strncmp(path,"http://",7) && strncmp(path,"https://",8))) return -EINVAL;
    struct links_worker *w=links_worker;
    if (!w || pthread_mutex_trylock(&w->mutex)) return -EBUSY;
    int e=0;
    if (w->launch_requested || w->launch_busy || w->completed) e=-EBUSY;
    else {
        d->launch_link_until=d->now_ns+5000000000ull; desk_cursor_update(d); strcpy(w->source,path); w->launch_requested=4;__atomic_store_n(&w->cancel_launch,0,__ATOMIC_RELEASE);
        w->requested_fg=desk_fg_request_grants(d);   /* fx-xprocwin round 3: the requester's right, kept by the queue */
        w->requested_origin=d->launch_request.origin;
        w->open_requested=((d->launch_request.origin==DESK_LAUNCH_CLIENT ||
                            d->launch_request.origin==DESK_LAUNCH_SELFTEST) && d->launch_request.opcode==DESK_LAUNCH) ||
                          d->launch_request.origin==DESK_LAUNCH_BRIDGE;   /* fx-sshfix L6: the bridge's reply waits */
        if (w->open_requested) { w->open_request=d->launch_request; d->launch_deferred=1; }   /* filesperf3: TASK_RESULT at completion */
        w->open_missing=0;
        pthread_cond_signal(&w->changed);
    }
    pthread_mutex_unlock(&w->mutex); return e;
}
extern uint32_t desk_w32_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *) __attribute__((weak));
static int install_program(struct desktop *d,const char *path)
{
    (void)d;
    /* Removable volume/CD paths are resolved by the ordinary launch helper.
     * Keep the same bounded name policy as the Control Panel picker. */
    if(strncmp(path,"/mnt/",5) || path[5]<'d' || path[5]>'z' || path[6]!='/')return -EINVAL;
    const char *base=strrchr(path,'/');if(!base)return -EINVAL;base++;
    size_t n=strlen(base);
    if(strcasecmp(base,"setup.exe") && strcasecmp(base,"install.exe") && !(n>4 && !strcasecmp(base+n-4,".bat")))return -EINVAL;
    if(strstr(path,"/../") || strstr(path,"/./") || strchr(path,'\\'))return -EINVAL;
    struct links_worker *w=links_worker;
    if(!w || pthread_mutex_trylock(&w->mutex))return -EBUSY;
    int e=0;
    if(w->launch_requested || w->launch_busy || w->completed)e=-EBUSY;
    else if(strlen(path)>=sizeof(w->source))e=-ENAMETOOLONG;
    else {d->launch_link_until=d->now_ns+5000000000ull;desk_cursor_update(d);strcpy(w->source,path);w->launch_requested=2;w->requested_fg=desk_fg_request_grants(d);__atomic_store_n(&w->cancel_launch,0,__ATOMIC_RELEASE);pthread_cond_signal(&w->changed);}
    pthread_mutex_unlock(&w->mutex);return e;
}
static void links_start(struct desktop *d)
{
    if (links_worker) return;
    struct links_worker *w=calloc(1,sizeof(*w)); if (!w) return;
    if (pthread_mutex_init(&w->mutex,NULL)) { free(w); return; }
    if (pthread_cond_init(&w->changed,NULL)) { pthread_mutex_destroy(&w->mutex); free(w); return; }
    w->desktop=d;
#ifdef __i386__
    w->session_start=1;
#endif
    snprintf(w->profile_programs,sizeof(w->profile_programs),"%s",d->sh.profile.programs); /* sec-user-05 */
    w->scan_requested=w->games_requested=1; /* also finishes deferred game registrations */
    w->requested_fg=1;   /* fx-xprocwin round 3: every request sets it */
    fm_registry_exchange=desk_w32_exchange;
    du_registry_exchange=desk_w32_exchange;   /* fx-sshchk round 5: the shell's dialogs read Folder Options there */
    du_file_icon_registry=fm_registry_get;
    if (pthread_create(&w->thread,NULL,links_thread,w)) { pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->mutex); free(w); return; }
    links_worker=w;
    d->cancel_link=link_cancel;d->repair_link=link_repair_answer;d->install_program=install_program; d->open_path=shell_open_path; d->mail_send=mail_send_path;
    fm_registry_exchange=desk_w32_exchange;
    d->v3_links_list=links_snapshot; d->v3_link_read=link_cached; d->v3_launch=link_launch_async;
    d->v3_link_save=link_save_async;d->v3_link_icon=link_icon_cached;
}
static void links_service(struct desktop *d)
{
    struct links_worker *w=links_worker;
    if (!w) {
        if (d->sh.save_op) {
            unsigned op=d->sh.save_op; d->sh.save_op=0;
            struct ciuki_dosvm_command command={0};
            desk_game_data_result(d,d->sh.save_game,op,-ENOMEM,&command);
        }
        return;
    }
    if (du_mailbox_trylock(&w->mutex,&d->mailbox_retry)) return;
    if((d->v3_links_force&DESK_LINKS_GAMES) || (w->games_retry_ns && d->now_ns>=w->games_retry_ns))
        links_request(w,d,d->now_ns);
    /* fx-syscolor: reflect a changed durable scheme in HKCU (scheme_registry.h). Before the Win32 service
     * answers (early boot) the write fails with -EPIPE and is retried every 2 s; a refusal, or a build
     * without the Win32 transport (-ENOSYS), waits for the next change. */
    if (w->scheme_done) {
        w->scheme_done=0;
        if (w->scheme_result==-EPIPE) { d->scheme_registry_dirty=1; w->scheme_retry_ns=d->now_ns+2000000000ull; }
    }
    if (d->scheme_registry_dirty && !w->scheme_requested && !w->scheme_busy && d->now_ns>=w->scheme_retry_ns) {
        static struct appearance want;   /* the desktop is one thread; keep the frame small */
        /* fx-xprocwin round 5: HKCU holds the durable scheme, not a program's session-only SPI write
         * (Wine 10.0 sysparams.c save_entry: without SPIF_UPDATEINIFILE only the volatile key). */
        static struct ciuki_settings durable;
        desk_preferences_persistent(d,&durable);
        cfg_win32_appearance(&durable,&want,1);
        d->scheme_registry_dirty=0;
        if (!w->scheme_written || memcmp(&want,&w->scheme_last,sizeof(want))) {
            w->scheme=want; w->scheme_requested=1; pthread_cond_signal(&w->changed);
        }
    }
    if (w->repair_ui_answer) {
        if (w->repair_question) { w->repair_answer=w->repair_ui_answer; pthread_cond_signal(&w->changed); }
        w->repair_ui_answer=0;
    }
    d->games_removed=w->games_removed;
    unsigned save_done=w->save_done,save_game=w->save_game,save_op=w->save_operation;
    int save_result=w->save_result; struct ciuki_dosvm_command save_command=w->save_command;
    w->save_done=0;
    if (d->sh.save_op && !w->save_requested && !w->save_busy && !save_done) {
        w->save_game=d->sh.save_game; w->save_requested=d->sh.save_op; d->sh.save_op=0;
        pthread_cond_signal(&w->changed);
    }
    int edit_done=w->edit_done,edit_result=w->edit_result;w->edit_done=0;
    int mail_done=w->mail_done,mail_result=w->mail_result,mail_native=w->mail_native;char mail_file[260];
    if(mail_done){snprintf(mail_file,sizeof(mail_file),"%s",w->mail_file);w->mail_done=0;}
    int completed=w->completed, result=w->result; w->completed=0;
    int launch_dos_folder=completed ? w->launch_dos_folder : 0;
    int open_owed=completed && w->open_requested, open_missing=open_owed && w->open_missing;
    struct desk_launch_request open_request; if (open_owed) { open_request=w->open_request; w->open_requested=w->open_missing=0; }
    unsigned repair_result=w->repair_result;
    int repair_question=w->repair_question==1;
    char repair_text[640];
    if(repair_question) {
        w->repair_question=2;
        snprintf(repair_text,sizeof(repair_text),_("The shortcut target was found at %s. Update the shortcut and open it?"),w->repair_target);
    }
    if(completed && repair_result==FM_LINK_REPAIRED && result>=0)
        snprintf(d->notice,sizeof(d->notice),"%s",_("Shortcut target updated."));
    else if(completed && repair_result==FM_LINK_AMBIGUOUS)
        snprintf(d->notice,sizeof(d->notice),"%s",_("Several files match. Choose the shortcut target in Properties."));
    unsigned origin=completed ? w->completed_origin : 0;

    int run_done=w->run_done,run_result=w->run_result,run_dos_folder=run_done ? w->run_dos_folder : 0;
    char command[DESK_RUN_MAX]; command[0]=0;
    if (run_done) {
        strcpy(command,w->run_command); w->run_done=0;
        if (run_result>=0) desk_run_remember(d,command);
    }
    if (w->history_drain_ns && (!d->power.state || w->history_drain_serial!=d->power.serial))
        w->history_drain_ns=0; /* Cancel or a new session permits fresh saves. */
    if (w->history_deadline_ns && d->now_ns>=w->history_deadline_ns)
        run_history_abandon(w);
    if (w->history_done) {
        if (!w->history_error) desk_run_history_ready(d,&w->history);
        if (history_transient(w->history_error) && w->history_attempts<RUN_HISTORY_ATTEMPTS)
            w->history_retry_ns=d->now_ns+1000000000ull;
        else run_history_abandon(w);
        w->history_done=0;
    }
    int history_drained=w->history_drain_ns && d->now_ns>=w->history_drain_ns;
    if (history_drained) {
        run_history_abandon(w); d->sh.run_save_count=d->sh.run_history_request=0;
    }
    if (!w->run_requested && !w->run_busy && !w->history_requested && !w->history_busy &&
        !history_drained &&
        (!w->history_retry_ns || d->now_ns>=w->history_retry_ns) &&
        (d->sh.run_history_request || d->sh.run_save_count || w->history_retry_ns)) {
        w->history_requested=1; d->sh.run_history_request=0;
        w->history_job_epoch=w->history_epoch;
        if (!w->history_deadline_ns) w->history_deadline_ns=d->now_ns+RUN_HISTORY_SAVE_NS;
        w->history_retry_ns=0;
        if (!w->history_save[0] && d->sh.run_save_count) {
            strcpy(w->history_save,d->sh.run_saves[0]); d->sh.run_save_count--;
            memmove(d->sh.run_saves,d->sh.run_saves+1,d->sh.run_save_count*sizeof(d->sh.run_saves[0]));
        }
        pthread_cond_signal(&w->changed);
    }
    if (w->browse_done) {
        desk_run_browse_ready_items(d,w->browse_path,&w->browse_list.v,w->browse_list.count,&w->browse_list.names,w->browse_error); w->browse_done=0;
        du_file_list_free(&w->browse_list);   /* what the Run dialog did not take */
    }
    if (d->sh.run && d->sh.run->browse_pending && !w->browse_requested && !w->browse_busy) {
        strcpy(w->browse_path,d->sh.run->browse_path); w->browse_requested=1; d->sh.run->browse_pending=0; pthread_cond_signal(&w->changed);
    }
    pthread_mutex_unlock(&w->mutex);
    if(repair_question) {
        if(d->shell)desk_shell_confirm(d,_("Repair Shortcut"),repair_text,DU_DLG_ICON_QUESTION,SH_CONFIRM_LINK_REPAIR);
        else link_repair_answer(d,0);
    }
    if(edit_done){
        d->v3_links_force|=DESK_LINKS_SCAN;d->v3_links_next=0;links_why|=LINKS_WHY_EDIT;
        if(edit_result<0)desk_shell_notice(d,_("Shortcut Properties"),_("The shortcut could not be saved. Check that the file is still available and writable."),1);
    }
    if (save_done) desk_game_data_result(d,save_game,save_op,save_result,&save_command);
    if (mail_done) {
        if (mail_native) {
            char argument[DESK_ARG_MAX+1]; snprintf(argument,sizeof(argument),"--attach=%s",mail_file);
            desk_launch_origin(d,DESK_LAUNCH_CLIENT,NULL);
            mail_result=desk_task_launch(d,"mail",argument);
            memset(&d->launch_request,0,sizeof(d->launch_request));
        }
        if (mail_result<0) desk_shell_notice(d,_("Send"),mail_result==-ENOTSUP ?
            _("The default mail program has neither a draft command nor a Simple MAPI library. Install or repair its mail integration.") :
            _("The document could not be sent. Check the default mail program and try again."),1);
    }
    /* The worker may publish a PE after this turn's Win32 poll. Transfer
     * feedback before removing preparation, without a one-frame gap. */
    if (((completed && result>=0) || (run_done && run_result>=0)) && d->launch_presented)
        d->launch_presented(d,0);
    if (completed) d->launch_link_until=0;
    if (run_done) d->launch_run_until=0;
    if (completed || run_done) desk_cursor_update(d);
    /* fx-autorun: AutoPlay reports its own Windows launch (and keeps quiet
     * where the Win32 personality already showed the refusal). */
    /* filesperf3: the requester of a shell-open learns the item is gone and says so itself. */
    /* fx-sshfix L6: the bridge's requester gets the launch's own error (its
     * SSH client has no notice to read); a client of this desktop gets 0
     * and the notice below, as before. */
    if (open_owed) desk_launch_completed(d,&open_request,"shell-open",open_missing ? -ENOENT :
                                         open_request.origin==DESK_LAUNCH_BRIDGE ? result : result>0 ? result : 0);
    if (completed && origin==DESK_LAUNCH_AUTOPLAY) desk_autoplay_completed(d,result);
    else if (completed && result<0 && launch_dos_folder) {
        char text[320]; desk_dos_folder_text(text,sizeof(text),launch_dos_folder); desk_shell_notice(d,_("Programs"),text,1);
    }
    else if (completed && result<0 && result!=-ECANCELED && !open_missing) desk_shell_notice(d,_("Programs"),_("This shortcut is unavailable or its target could not be started."),1);
    if (run_done && run_dos_folder) {
        char text[320]; desk_dos_folder_text(text,sizeof(text),run_dos_folder); desk_run_result_text(d,command,text);
    }
    else if (run_done) desk_run_result(d,command,run_result<0 ? run_result : 0);
}
/* fx-exeicons: the own-icon worker wakes the desktop when it published. */
static void icons_wake(void *ctx) { desk_wake(ctx); }
#define DESK_ICON_CACHE_PATH "/Windows/ShellIconCache"   /* deskicons: the Windows 98 name of the shell icon cache */
static int browser_fixture_services_start(struct desktop *d)
{
    /* The browser's saved-file Open uses Files -> shell-open -> the normal
     * resolver and launch broker. Gate setup otherwise skips these services. */
    int error=desk_w32_start(d);
    if(error)return error;
    links_start(d);
    d->v3_lease=win32_lease; d->v3_lease_poll=desk_w32_presenter_poll;
    d->v3_restart=win32_restart;
    return d->open_path ? 0 : -EAGAIN;
}
static void shell_discovery_start(struct desktop *d, int gate)
{
    /* The shortcut worker snapshots profile.programs at construction. Load
     * the committed profile before it can start its first scan. */
    d->sh.gate=gate;
    if (d->logon_session) desk_logon_profile(d);
    else users_profile(&d->sh.profile,"",0,0);
    if (!gate) session_folders(&d->sh.profile);
    if (!gate) {
        /* deskicons (Windows 98's ShellIconCache): the persistent icon cache is read before the first frame, so
         * the desktop and the Start menu already have every icon they had when the session ended. */
        uint64_t cache_begin=monotonic();
        int cached=du_file_icons_cache_load(DESK_ICON_CACHE_PATH);
        fprintf(stderr,"[desktop] icon-cache start entries=%d state=%s ms=%llu\n",cached<0 ? 0 : cached,cached>0 ? "warm" : "cold",
                (unsigned long long)((monotonic()-cache_begin)/1000000ull));
        if (du_file_icons_start(icons_wake,d)) fprintf(stderr,"[desktop] icon worker unavailable\n");
        desk_w32_start(d);
        links_start(d); d->v3_lease=win32_lease; d->v3_lease_poll=desk_w32_presenter_poll;
        d->v3_restart=win32_restart;
    }
}
static void shell_setup(struct desktop *d, int gate)
{
    shell_discovery_start(d,gate);
    d->launch=launch_program; d->first_frame=first_frame_record; d->terminate=terminate_child; d->process_name=process_name; d->icon=store_icon; d->mixer_set=mixer_apply; d->mixer_line=mixer_line_apply;
    d->autoplay_fs=fm_native_vfs(); d->autoplay_preference=autoplay_preference; d->media_sound=media_sound;
    d->self_pid=(uint32_t)getpid();
    const char *authority=getenv(CIUKI_TASKS_ENV);
    int fd=authority ? number(authority,CIUKI_OPEN_MAX-1) : -1;
    d->authority_fd=fd>=3 && fcntl(fd,F_GETFD)>=0 ? fd : -1;
    terminate_authority=d->authority_fd;
    d->dosmode_cancel=dosmode_boot_cancel; d->power_request=power_request; d->power_state=power_state; d->power_prepare=power_prepare; d->power_alive=power_alive;
    d->power_force_request=power_force_request;
    d->power_standby=power_standby;d->power_hibernate=power_hibernate;
    d->power_maintenance=power_maintenance;
    d->power_cancel_standby=power_cancel_standby;
    d->power_system=power_system;
    const char *mixer=getenv("CIUKI_MIXER_FD");
    fd=mixer ? number(mixer,CIUKI_OPEN_MAX-1) : -1;
    d->mixer_fd=fd>=3 && fcntl(fd,F_GETFD)>=0 ? fd : -1;
    /* sec-user-05: a profile session starts with its own saved levels. */
    observers_prepare(d);
    if (mixer_session_restore(d->mixer_fd,d->mixer_observer_fd)<0)
        fprintf(stderr,"[desktop] warning check=mixer-preference-restore error=%d\n",errno);
    d->mixer_set=mixer_apply; d->mixer_line=mixer_line_apply; d->mixer_async=1;
    d->joystick_control=desktop_joystick_control;
    d->touchpad_query=desktop_touchpad_query;
    struct utsname u;
    strcpy(d->build_identity,"unavailable");
    strcpy(d->tz_env,"TZ=UTC0"); d->time_generation=UINT32_MAX; /* G1: until the first refresh */
    d->version[0]=0;
    if (!uname(&u)) {
        snprintf(d->build_identity,sizeof(d->build_identity),"%.64s",u.release);
        snprintf(d->version,sizeof(d->version),"%.64s",u.version);
#ifdef __i386__
        d->realtime_source=(int)u.realtime_source;
#endif
    }
    scan_programs(d);
    /* Runtime gate scenarios use built-in settings, with the linear pointer
     * profile set by desk_shell_enable, and never touch desktop.cfg. */
    d->sh.gate=gate;
    if (d->logon_session) desk_logon_profile(d);   /* sec-user-03: the session's committed profile */
    else users_profile(&d->sh.profile,"",0,0);
    if (!gate) session_folders(&d->sh.profile);   /* sec-user-05: XP per-user and common shell folders */
    d->session_flush=session_flush; d->logoff=user_logoff;
    /* fx-dosmode: Guest gets Windows 98's "Disable single-mode MS-DOS
     * applications" policy (the kernel credential's primary group). */
    d->dosmode_restricted=getgid()==CIUKI_GID_GUESTS;
    if (!gate) {settings_load(d);d->sh.cfg.keyboard=d->sh.cfg.keyboard_default;}
    if (!gate) startup_stage("settings_read");
    /* fx-deskbasics: the Pictures icon opens the session's own
     * <Documents>/Pictures; the machine's /Documents/Pictures existing said
     * nothing about it (a standard user's icon led to a missing folder).
     * fx-layout: on a native session the profile's own Pictures. */
    struct stat pictures; char pictures_path[USERS_PATH+16];
    profile_pictures(pictures_path,sizeof(pictures_path),d->sh.profile.documents);
    d->pictures_exists = !stat(pictures_path, &pictures) && S_ISDIR(pictures.st_mode);
    desk_shell_enable(d);
    /* A repair failure belongs to profile startup, never a fresh balloon at
     * each attempt to end this session. Successful writes re-arm the notice. */
    if (!gate && settings_snapshot_error==EISDIR) settings_save_failed(d,EISDIR);
    if (!gate) desk_sound_init(d);
    if (!gate) {
        desk_folder_progress_delay_ns=1000000000ull;   /* fx-extractprogress: Explorer shows a progress window after about a second */
        int result=desk_folder_init(d,fm_native_vfs());
        if (result) desk_shell_notify_error(d,_("Desktop folder unavailable"),result);
        settings_writer.notify=d->wake; settings_writer.notify_ctx=d->wake_ctx;
        settings_writer.run_job=mixer_job_run;
        settings_writer.run_aux=input_settings_job_run;
        settings_writer_started=!cfg_writer_start(&settings_writer,d->sh.profile.settings,d->sh.profile.temporary);
#ifdef __i386__
        /* The native bootstrap owns file-worker lifetime. Host models attach
         * storage adapters separately and never write the guest's root paths. */
        int custom_error=custom_prepare(d);
        if (custom_error) desk_shell_notify_error(d,_("Start menu and taskbar changes cannot be saved"),custom_error);
#endif
        int autoplay_error=desk_autoplay_prepare(d);
        if (autoplay_error) desk_shell_notify_error(d,_("AutoPlay is not available"),autoplay_error);
        int schedule_error=desk_schedsvc_start(d);
        if (schedule_error) desk_shell_notify_error(d,_("Task Scheduler unavailable"),schedule_error);
        (void)desk_console_bridge_start(d);   /* fx-sshcmd: logged by the bridge when unavailable */
        audio_shutdown_wait=d->sound_shutdown; d->sound_shutdown=shutdown_wait;
    }
    if (!gate) { startup_stage("fonts_icons_ready"); mixer_read(d); system_read(d); wallpaper_load(d); wallpaper_preload(d); wallpaper_worker_prepare(d); }
    else desk_shell_wallpaper_update(d);
    if (!gate && du_icons_async_start(icons_wake,d))
        fprintf(stderr,"[desktop] system icon worker unavailable; keeping cached icons\n");
    if (!gate && !d->logon_session) {
        /* Keep the ordinary first desktop frame when logon is disabled;
         * hold input only until the worker has read the optional policy. */
        user_initial=1; d->sh.user_gate=-1; d->sh.user_previous_focus=d->focus;
        d->sh.user_request.operation=USERS_READ; d->sh.user_want=1;
        desktop_watchdog_arm(d); desktop_watchdog_start(d);
    } else if (!gate) { desktop_watchdog_arm(d); desktop_watchdog_start(d); }   /* sec-user-03: LOGON authenticated this session */
    /* fx-8: ordinary desktops spawn on the launcher worker. */
    if (!gate) { int error=launcher_start(d); if (error) desk_shell_notify_error(d,_("Program launcher unavailable"),error); }
    /* fx-animhw2 round 7: the animation capture's worker exists before any
     * capture is armed (SSH `desktop trace=N`): it sleeps on its condition
     * and costs no wake-up. Without it arming answers EAGAIN. */
    if (!gate) (void)desk_trace_prepare();
}
extern void desk_recovery_init(struct desktop *, int, int) __attribute__((weak));
extern void desk_recovery_start(struct desktop *) __attribute__((weak));
/* Session grants stay suspended until LOGON receives readiness. Never enter
 * the interactive wizard while waiting for that activation: its redraw
 * retries would prevent the readiness message from being sent. An active
 * input-grant GET proves ownership without weakening the grant boundary. */
static int firstboot_turn(struct desktop *d, int *pending, int ready)
{
    if (!*pending) return 0;
    if (d->logon_session && (!ready || !d->pointer_position || d->pointer_position(d,0))) return 0;
    *pending=0;
    return desk_firstboot(d);
}
/* fx-turncost: the loop's IPC stage. fx-scperf: during a lease only the
 * clients the poll found readable (or not proven empty) are read. A slot
 * without a channel (free, or a shell window) has nothing to read and
 * nothing to send: desk_receive_turn only flushed it, and desk_flush of
 * such a slot does nothing (its state is cleared by desk_drop_client, and
 * nothing is queued without a channel), but read 5-8 fields of its 5.5 KB
 * record, 320 slots a turn. */
static void desktop_receive_clients(struct desktop *d,int gate)
{
    int quiet=!gate && (d->v3_lease_state==1 && !d->v3_lease_composed) && rx_polled_valid;
    int motion=!gate && (d->animation.active || d->animation.hold.active) && (!d->v3_lease_state || d->v3_lease_composed);
    uint64_t until=0;
    if (motion) {
        uint64_t now=monotonic();
        until=now+DESK_FRAME_NS/8u;
        if (d->next_frame_ns<until) until=d->next_frame_ns;
    }
    unsigned first=motion ? d->receive_next%DESK_CLIENTS : 0;
    for (unsigned n=0; n<DESK_CLIENTS; n++) {
        unsigned i=(first+n)%DESK_CLIENTS;
        int open=d->clients[i].channel>=0;
        if (quiet && open && rx_polled[i] && rx_polled_fd[i]==d->clients[i].channel &&
            desk_receive_skip(d,i,rx_polled_ns)) { desk_lease_turns.skipped++; continue; }
        if (!open) continue;
        /* A ready frame runs before any new potentially blocking request.
         * Leave the cursor and unread/PONG state intact until service resumes. */
        if (motion && (d->animation.active || d->animation.hold.active) && monotonic()>=until) break;
        if (lease_turn_start && open) desk_lease_turns.receives++;
        desk_receive_turn(d,i,desktop_receive);
        d->receive_next=(i+1)%DESK_CLIENTS;
        /* Preserve progress of every channel without letting a collection
         * of individually bounded receives consume the animation frame. */
        if (motion && (d->animation.active || d->animation.hold.active) && monotonic()>=until) break;
    }
    rx_polled_valid=0;
}
/* fx-turncost: the heartbeat (client.c desk_heartbeat: savers, PINGs and
 * hang verdicts, close and session timeouts, lease liveness, alerts,
 * tooltips, the pointer shape) and the mixer's sound events, on a turn
 * they are due (turn_due.h). A gate keeps every turn. */
static void desktop_turn_heartbeat(struct desktop *d,uint64_t now,int gate)
{
    int owed=desk_heartbeat_owed(d) || d->v3_lease_state!=turn_due.lease;
    if (!gate && !desk_turn_due(&turn_due,DESK_DUE_HEARTBEAT,owed)) return;
    desktop_wait("heartbeat"); desk_heartbeat(d,now); turn_due.lease=d->v3_lease_state;
    desktop_wait("sound-events"); sound_notifications(d);
}
/* fx-turncost: the Win32 service poll (win32_native.c desk_w32_poll), on a
 * turn it is due (desk_w32_poll_owed). */
static void desktop_turn_w32(struct desktop *d,int gate)
{
    if (!gate && !desk_turn_due(&turn_due,DESK_DUE_W32,desk_w32_poll_owed(d))) return;
    desktop_wait("w32-poll"); desk_w32_poll(d);
}
/* Shared with the host turn replay: the production frame admission,
 * compositor and watchdog dispatch. The caller supplies scene reconciliation. */
static int desktop_turn_frame(struct desktop *d,int gate,int *ready)
{
    int lease_frame=!gate && (d->v3_lease_state==1 && !d->v3_lease_composed);
    *ready=!lease_frame && (gate || desk_frame_due(d,monotonic()));
    if (lease_frame && desk_frame_due(d,monotonic())) { desk_lease_turns.renders_skipped++; desk_lease_frame_skipped(d); }
    uint64_t presents_before=d->presents; desktop_watchdog_work(d); desktop_watchdog_render(*ready);
    if (!*ready) errno=0;
    int redraw=*ready ? desk_redraw(d) : -1;
    if (!gate) desktop_watchdog_frame(d,presents_before,lease_frame ? 0 : redraw);
    return redraw;
}
/* fx-turncost: finished launches and exited children. A child's exit has
 * no wake of its own unless it held a channel (whose hang-up is a full
 * turn, desktop_wake_ipc_only); a shutdown or session waits for its
 * children every turn. */
static void desktop_turn_reap(struct desktop *d)
{
    if (!desk_turn_due(&turn_due,DESK_DUE_REAP,d->power.state || d->session.state)) return;
    desktop_wait("reap");
    int status, pid;
    launch_service(d);
    while ((pid=waitpid(-1,&status,WNOHANG))>0) {
        launch_note_exit(d,(uint32_t)pid,status);
        if(desk_logon_exited)desk_logon_exited(d,(uint32_t)pid,status);
        desk_w32_child_exited(d,(uint32_t)pid,status); desk_child_exited(d,(uint32_t)pid,status);
    }
}
/* fx-turncost: a wake by client traffic alone: every descriptor the poll
 * found ready is a client channel, readable or writable, with no hang-up,
 * error or invalid descriptor (a client that went is a full turn). */
static int desktop_wake_ipc_only(const struct pollfd *fds,const int *slot,unsigned nfds,unsigned watched,int ready)
{
    if (ready<=0) return 0;
    for (unsigned k=0;k<nfds;k++) {
        if (!fds[k].revents) continue;
        if (k>=watched || slot[k]<0 || (fds[k].revents&(POLLHUP|POLLERR|POLLNVAL))) return 0;
    }
    return 1;
}
/* fx-turncost: the work between a turn's services and its sleep (offscreen
 * cache step, late input, pointer and lease-route ticks, the pause and the
 * poll set) is charged to "pause"; the sleep itself is not charged. */
static void turn_mark_sleep(void)
{
    turn_mark("sleep");
    turn_mark_name=NULL;
    /* fx-deskselect: "wait=idle" in a stall record now means the poll itself
     * (the pause's parts name themselves: pause-cache, pause-input, pause). */
    __atomic_store_n(&desktop_watchdog.wait,"idle",__ATOMIC_RELEASE);
}
int main(int argc, char **argv)
{
    /* fx-acc1/fx-autorun: stderr is line buffered for every native program
     * by the SDK C runtime (sdk/crt/start.c stdio_line_buffering), so each
     * newline-terminated desktop record is one console write. */
    desk_worker_role("input-compositor-shell");
    signal(SIGTERM,system_end_signal);   /* fx-reboot-busy: the system's end of session */
    int safe_mode = 0, terminal_shell = 0;
    startup_begin=monotonic(); startup_stage("entry");
#ifdef __i386__
    static struct ciuki_devices_info devices;
    devices.version=CIUKI_DEVICES_VERSION; devices.size=sizeof(devices);
    if (!ciuki_devices(&devices)) {
        safe_mode=!!(devices.boot_flags&CIUKI_BOOT_SAFE_MODE);
        verbose_boot=!!(devices.boot_flags&(1u<<11)); /* CBI_F_VERBOSE */
        statistics_boot=!!(devices.boot_flags&((1u<<11)|(1u<<12)|(1u<<6))); /* logged, diagnostic, test */
        selftest_view.boot=!!(devices.boot_flags&(1u<<23)); /* CBI_F_SELF_TEST (fx-selftest) */
    }
#endif
    int display = 3, input = 4, test = 0, gate = 0, cycles = 1, demo_count = 0, fullscreen_test = 0;
    /* fx-bc-w32q round 5: the tables sized by the client slots (320) live
     * outside main's frame, which stays below the 4 KiB production frame
     * limit (-Wframe-larger-than=4096); main runs once. */
    static int channels[DESK_CLIENTS];
    static const char *demos[DESK_CLIENTS];
    int channel_count = 0;
    const char *victim = NULL, *launch = NULL;
    for (int a = 1; a < argc; a++) if (!strcmp(argv[a],"--test=crash-isolation")) test = 1;
    for (int a = 1; a < argc; a++) if (!strcmp(argv[a],"--test=vm-fullscreen")) fullscreen_test = 1;
    for (int a = 1; a < argc; a++) {
        if (!strcmp(argv[a],"--test=crash-isolation")) continue;
        if (!strcmp(argv[a],"--test=vm-fullscreen")) { fullscreen_test=1; continue; }
        if (test && !strcmp(argv[a],"--gate")) gate=1;
        else if (!strncmp(argv[a],"--display-fd=",13)) display = number(argv[a]+13,63);
        else if (!strncmp(argv[a],"--input-fd=",11)) input = number(argv[a]+11,63);
        else if (!strncmp(argv[a],"--channel=",10) && channel_count < DESK_CLIENTS) {
            int fd = number(argv[a]+10,63);
            if (fd < 3) return 2;
            for (int i=0; i<channel_count; i++) if (channels[i] == fd) return 2;
            channels[channel_count++] = fd;
        } else if (test && !strncmp(argv[a],"--demo=",7) && demo_count < DESK_CLIENTS && fault_kind(argv[a]+7))
            demos[demo_count++] = argv[a]+7;
        else if (test && !strncmp(argv[a],"--victim=",9) && fault_kind(argv[a]+9) && strcmp(argv[a]+9,"none"))
            victim = argv[a]+9;
        else if (test && !strncmp(argv[a],"--cycles=",9)) cycles = number(argv[a]+9,100);
        else if (!strncmp(argv[a],"--launch=",9) && argv[a][9] && !launch) launch = argv[a]+9;
        else if (!strcmp(argv[a],"--safe")) safe_mode=1;               /* G14: Safe mode */
        else if (!strcmp(argv[a],"--shell=terminal")) terminal_shell=1; /* G14: Command prompt only */
        else if (fullscreen_test && !strncmp(argv[a],"--launch-game=",14) && startup_game_index<0) {
            for (unsigned g=0;g<DESK_GAME_COUNT;g++) if (!strcmp(argv[a]+14,desk_games[g].title)) startup_game_index=(int)g;
            if (startup_game_index<0) return 2;
        } else if (fullscreen_test && !strncmp(argv[a],"--game-kernel=",14) && !startup_game_kernel &&
                   !strcmp(argv[a]+14,"unified")) startup_game_kernel=argv[a]+14;
        else return 2;
    }
    /* sec-user-03: SESSION_LAUNCH names the installed grant descriptors. */
    int logon_session=0;
    if (!test && !fullscreen_test && !launch && !channel_count) {
        int ld=display, li=input;
        if (desk_logon_detect(&ld,&li)) { logon_session=1; display=ld; input=li; }
    }
#ifdef __i386__
    if (logon_session && (devices.boot_flags&CIUKI_BOOT_CMD_ONLY)) terminal_shell=1;
#endif
    if (display < 3 || input < 3 || display == input || cycles < 1 ||
        channel_count+demo_count+(victim != NULL) > DESK_CLIENTS) return 2;
    for (int i=0; i<channel_count; i++) if (channels[i]==display || channels[i]==input) return 2;
    /* Kernel channel_send posts SIGPIPE as well as returning EPIPE. */
    /* Failure policy (fx-upd12xfails round 3): log and continue, as every service. */
    if (desk_ignore_sigpipe()) fprintf(stderr,"desktop: start-failed stage=sigpipe errno=%d\n",errno);
    struct ciuki_framebuffer_info info = {.size=sizeof(info)};
    if (ciuki_display_info(display,&info)) {
        fprintf(stderr,"desktop: display unavailable (errno=%d); console ready\n",errno);
        return gate_setup_error(gate,GATE_SETUP_DISPLAY,errno); /* no-LFB profiles use the stand-in */
    }
    if (!info.width || !info.height || info.width>2048 || info.height>2048) return gate_setup_error(gate,GATE_SETUP_GEOMETRY,EINVAL);
    struct desktop *d = calloc(1,sizeof(*d));
    uint32_t *portrait = malloc(DESK_PORTRAIT_SIZE*DESK_PORTRAIT_SIZE*4);
    if (!d || !portrait) { free(d); free(portrait); return gate_setup_error(gate,GATE_SETUP_MEMORY,ENOMEM); }
    const struct desk_ops ops = {ciuki_channel_send,ciuki_surface_info,ciuki_surface_map,munmap,close,ciuki_present};
    desk_init(d,&ops,info.width,info.height); d->display=display; d->input=input;
    d->logon_session=logon_session; d->session_lock=logon_session ? desk_logon_lock : NULL;   /* sec-user-03 */
    d->session_secure=logon_session ? desk_logon_secure : NULL;   /* sec-user-04 */
    if (logon_session) d->reveal.armed=-1;   /* fx-animfluid: rises out of LOGON's screen (decided at the first frame) */
    d->drop_snapshot=drop_snapshot;
    d->drawable=desk_drawable_kernel;   /* fx-glwindow: GPU window regions */
    du_clip_bind(desk_clip_local,d);
    d->now_ns=monotonic(); /* startup notifications use the same clock as service turns */
    d->time_ns=monotonic; d->cpu_ns=process_cpu; d->frame_boost=frame_boost;
    d->process_chain=process_chain;   /* fx-xprocwin round 2 */
    d->screen_control=screen_control; d->monitor_power=monitor_power; d->lfb_bytes_per_pixel=(info.bpp+7)/8;
    d->accel=ciuki_display_accel;
    d->accel_info=ciuki_display_accel_info;
    d->engine_info=ciuki_display_engine_info;
    d->commands=ciuki_display_commands;
    d->batch=ciuki_display_batch;
    d->fence=ciuki_display_fence;
    d->display_info=ciuki_display_info;
    d->pointer_position=logon_session ? desk_native_pointer_position : NULL;
    d->pointer_track=logon_session ? DESK_NATIVE_POINTER_TRACK : NULL;   /* fx-t31-ui */
    d->lease_route=desk_lease_route_session(test,fullscreen_test,channel_count) ? DESK_NATIVE_LEASE_ROUTE : NULL;   /* fx-dinputdirect, fx-phantomclick: every interactive session */
    d->pointer_resync=logon_session;
    d->gfx_benchmark=gfx_benchmark;
    if (desk_load_portrait(portrait)) { fprintf(stderr,"desktop: approved Ciuki asset unavailable\n"); free(portrait); free(d); return gate_setup_error(gate,GATE_SETUP_PORTRAIT,EIO); }
    d->portrait=portrait;
    d->output=ciuki_surface_create(info.width,info.height,CIUKI_SURFACE_XRGB8888);
    d->pixels=d->output < 0 ? MAP_FAILED : ciuki_surface_map(d->output,PROT_READ|PROT_WRITE);
    if (d->pixels==MAP_FAILED) { int error=errno; if (d->output>=0) close(d->output); free(portrait); free(d); return gate_setup_error(gate,GATE_SETUP_OUTPUT,error); }
    d->output_create=ciuki_surface_create;   /* fx-picfreeze: a lost output surface is re-created (compositor.c) */
    /* fx-picfreeze round 2 (fd_guard.c): a close()/dup2() of these numbers
     * by the desktop's own code is refused and recorded with its caller. */
    if (desk_fd_guard) { desk_fd_guard(d->display,DESK_FD_DISPLAY); desk_fd_guard(d->input,DESK_FD_INPUT); desk_fd_guard(d->output,DESK_FD_OUTPUT); }
    desk_accel_reset(d,info.generation);
    int flags = fcntl(input,F_GETFL);
    if (flags < 0 || fcntl(input,F_SETFL,flags|O_NONBLOCK)) return gate_setup_error(gate,GATE_SETUP_INPUT,errno);
    if (du_completion_init(&desktop_completion)) return gate_setup_error(gate,GATE_SETUP_INPUT,errno);
    d->wake=du_completion_notify; d->wake_ctx=&desktop_completion;
    d->safe_mode=safe_mode;
    if (desk_recovery_init) desk_recovery_init(d,safe_mode,terminal_shell);
    int firstboot_pending=!gate && !terminal_shell;
    uint64_t startup_step[5]; startup_step[0]=monotonic();
    shell_setup(d,gate);
    startup_step[1]=monotonic(); desktop_startup_wait("services-spawn");
    if (!gate && !test) {
        char *spool_argv[] = {"/System/printspool",NULL};
        /* sec-user-05: the session's worker services its own profile queue
         * (apps/libprint/print.c), so it gets the session's profile paths. */
        struct profile_env spool_profile; char *spool_env[8] = {"PATH=/Programs","CIUKI_NOTIFY_FD=3"};
        spool_env[profile_env_add(&spool_profile,spool_env,2)] = NULL;
        /* fx-notify: a one-way notification channel ("Document printed",
         * "Printing failed"); the desktop end is polled with the clients. */
        int spool_pair[2], spool_mapped=0;
        struct ciuki_spawn_fd spool_map;
        if (!ciuki_channel_pair(spool_pair)) {
            if (!fcntl(spool_pair[1],F_SETFD,0)) { spool_map=(struct ciuki_spawn_fd){spool_pair[1],3}; spool_mapped=1; }
            else { close(spool_pair[0]); close(spool_pair[1]); }
        }
        if (!spool_mapped) spool_env[1]="CIUKI_NOTIFY_FD=";
        if(ciuki_spawn(spool_argv[0],spool_argv,spool_env,spool_mapped ? &spool_map : NULL,spool_mapped ? 1 : 0,0)<0) {
            fprintf(stderr,"desktop: background print service unavailable (errno=%d)\n",errno);
            if (spool_mapped) { close(spool_pair[0]); spool_mapped=0; }
        }
        if (spool_mapped) { close(spool_pair[1]); d->spool_channel=spool_pair[0]; d->spool_channel_open=1; }
        /* fx-updatedist: the session's Automatic Updates agent (apps/update/agent.c) with its own notification
         * channel, as the spooler: "Updates are ready to install" and "Updates are available" become the shell's
         * notifications (desk_shell_notify_service). Without a channel it has nobody to tell and is not started;
         * not in Safe Mode, where Windows starts no background services. */
        if (!safe_mode) {
            char *update_argv[]={"/Programs/update","--agent",NULL};
            struct profile_env update_profile; char *update_env[8]={"PATH=/Programs","CIUKI_NOTIFY_FD=3"};
            update_env[profile_env_add(&update_profile,update_env,2)]=NULL;
            int update_pair[2];
            if (!ciuki_channel_pair(update_pair)) {
                struct ciuki_spawn_fd update_map={update_pair[1],3};
                if (fcntl(update_pair[1],F_SETFD,0) || ciuki_spawn(update_argv[0],update_argv,update_env,&update_map,1,0)<0) {
                    fprintf(stderr,"desktop: automatic updates agent unavailable (errno=%d)\n",errno);
                    close(update_pair[0]);
                } else { d->update_channel=update_pair[0]; d->update_channel_open=1; }
                close(update_pair[1]);
            }
        }
        if (!safe_mode) {
            char *share_argv[]={"/Programs/netshare","--serve",NULL};
            if (ciuki_spawn(share_argv[0],share_argv,spool_env,NULL,0,0)<0)
                fprintf(stderr,"desktop: peer sharing service unavailable (errno=%d)\n",errno);
        }
    }
    if (fullscreen_test) d->realtime_second=12*3600;
    startup_step[2]=monotonic(); desktop_startup_wait("display-start");
    display_start(d);
    if (!gate) display_start_record(d);
    /* f3-02: --launch=<name> starts one /Programs menu program through the same
     * path as a menu click (the f3:vm-window probe opens /Programs/dosbox so). */
    if (launch && !gate) startup_launch(d,launch);
    startup_step[3]=monotonic(); desktop_startup_wait("recovery-start");
    if (!gate && desk_recovery_start) desk_recovery_start(d);
    startup_step[4]=monotonic(); desktop_startup_wait("first-turn");
    if (!gate) startup_record(startup_step);
    /* Channels and input now share a blocking native poll wait. */
    for (int i=0; i<channel_count; i++) desk_add_client(d,channels[i]);
    for (int i=0; i<demo_count; i++) if (spawn_demo(d,demos[i],0) < 0) fprintf(stderr,"desktop: demo spawn failed\n");
    struct gate_control *control = NULL;
    int survivor_pid=0, gate_victim=0, gate_cycle=0, interaction=0;
    unsigned generation=0;
    if (gate) {
        control=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if (control==MAP_FAILED) return gate_setup_error(gate,GATE_SETUP_CONTROL,errno);
        if ((survivor_pid=spawn_demo(d,"none",1))<0) return gate_setup_error(gate,GATE_SETUP_SURVIVOR,errno);
        gate_report(d,CU_PTR(control),0,survivor_pid,0,0);
    }
    desk_saver_config(d);
    int victim_pid = -1, completed = 0;
    uint64_t next_victim = 0;
    int input_reported = 0, display_reported = 0;
    int report=0, input_dirty=0, shell_stage_shown=0, scenario_key=0, scenario_released=0;
    unsigned report_send=0;
    uint64_t report_deadline=0, next_input_report=0;
    unsigned reported_progress=0;
    int holding=0, shifted=0, startup_sound=0, accel_noticed=0, session_first_frame=0;
    d->startup.done=gate || test || fullscreen_test;
#ifdef __i386__
    if (devices.boot_flags & ((1u<<0)|(1u<<6))) d->startup.skip=1; /* safe/test boot */
#endif
    uint64_t shift_base=0, shift_release=0, mixer_poll_next=0;
    unsigned poll_resource_failures=0;
    for (;;) {
        uint64_t now = monotonic();
        d->now_ns=now;
        d->mailbox_retry=0;
        desktop_turn_begin(now);
        desk_turn_due_begin(&turn_due,now);   /* fx-turncost */
        lease_turn_start=!gate && (d->v3_lease_state==1 && !d->v3_lease_composed) ? now : 0;   /* fx-scperf */
        if (lease_turn_start) desk_lease_turns.turns++;
        desktop_wait("mixer-poll");
        mixer_poll(d,now,&mixer_poll_next);
        /* A gate with the ordinary shell resolver also consumes its broker's
         * native launch mailbox (for example Download Complete > Open). */
        if (!gate || gate_play || d->open_path || desk_v3_fixture_active() || desk_dialogs_fixture_active() || desk_upper_fixture_active() || desk_w32_fixture_active()) { desktop_turn_w32(d,gate); desktop_wait("storage-poll"); storage_poll(d,now); }
        if (gate_play && !gate_play_ready && desk_w32_fixture_ready()) {
            gate_play_ready=1;
            desk_v3_fixture_report("case=play-ready");
        }
        if (!gate) { desktop_wait("sound-results"); desk_sound_results(d); }
        if (d->shell) {
            struct timespec rtc;
            if (!d->v3_lease_state && !fullscreen_test && !clock_gettime(CLOCK_REALTIME,&rtc) && rtc.tv_sec>=0 && d->realtime_second!=(uint64_t)rtc.tv_sec) {
                uint64_t previous=d->realtime_second+(uint64_t)(int64_t)d->local_offset;
                d->realtime_second=(uint64_t)rtc.tv_sec;
                desktop_time_refresh(d);
                desk_shell_clock_damage(d,previous);
            }
            if (!d->power.state) {
                desktop_wait("shell-tick"); desk_shell_tick(d);
                links_watch_turn(d);   /* fx-idlework2 */
                if (!d->v3_lease_state) desk_links_refresh(d);
                links_service(d);
                if (desk_access_tick) desk_access_tick(d);
            }
        }
        if (gate && control->command) {
            unsigned command=control->command; generation=control->generation;
            control->command=0;
            report_send=0;
            report_deadline=now+GATE_BARRIER_NS;
            switch (command) {
            case GATE_SPAWN:
                if (gate_victim || gate_cycle>=100) return gate_error("spawn_state",EINVAL,generation);
                gate_victim=spawn_demo(d,gate_faults[gate_cycle%5],1);
                if (gate_victim<0) return gate_error("spawn_victim",errno,generation);
                /* Register the PID before any CONFIGURE send can schedule
                 * the child and let its armed report reach the controller. */
                gate_report(d,CU_PTR(control),generation,survivor_pid,gate_victim,(unsigned)gate_cycle);
                report=1; break;
            case GATE_RELEASE: report_send=GATE_RELEASE; report=1; break;
            case GATE_REAP: {
                int status;
                int reaped=waitpid(gate_victim,&status,WNOHANG);
                if (reaped!=gate_victim) return gate_error("reap_victim",reaped<0 ? errno : EAGAIN,generation);
                for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].pid==(uint32_t)gate_victim) desk_drop_client(d,i);
                gate_victim=0; gate_cycle++; report=1; break;
            }
            case GATE_RUN: report_send=GATE_RUN; report=1; break;
            case GATE_SNAPSHOT: report_send=GATE_SNAPSHOT; report=1; break;
            case GATE_V3:
                d->v3_lease=win32_lease;d->v3_lease_poll=desk_w32_presenter_poll;d->v3_restart=win32_restart;
                desk_w32_start(d);
                if(desk_v3_fixture_begin(d)<0)return gate_error("v3_fixture",errno,generation);
                report=1;break;
            case GATE_DIALOGS:
            case GATE_MEDIA:
                d->v3_lease=win32_lease;d->v3_lease_poll=desk_w32_presenter_poll;d->v3_restart=win32_restart;
                desk_w32_start(d);
                if ((command==GATE_MEDIA ? desk_media_fixture_begin(d) : desk_dialogs_fixture_begin(d))<0)return gate_error("media_fixture",errno,generation);
                report=1;break;
            case GATE_UPPER:
                d->v3_lease=win32_lease;d->v3_lease_poll=desk_w32_presenter_poll;d->v3_restart=win32_restart;
                desk_w32_start(d);
                if(desk_upper_fixture_begin(d)<0)return gate_error("upper_fixture",errno,generation);
                report=1;break;
            case GATE_W32_FIXTURE: {
                char name[sizeof(control->fixture)];
                memcpy(name,control->fixture,sizeof(name));
                if (!memchr(name,0,sizeof(name))) return gate_error("fixture_name",EINVAL,generation);
                int error=desk_w32_fixture_begin(d,name);
                if(error<0)return gate_error("w32_fixture",-error,generation);
                d->v3_lease=win32_lease;d->v3_lease_poll=desk_w32_presenter_poll;d->v3_restart=win32_restart;
                desk_w32_start(d);
                report=1;break;
            }
            case GATE_PLAY:
                d->v3_lease=win32_lease;d->v3_lease_poll=desk_w32_presenter_poll;d->v3_restart=win32_restart;
                desk_w32_start(d); links_start(d);
                if (launcher_start(d)) return gate_error("play_launcher",EIO,generation);
                d->play_frame=gate_play_frame;
                gate_play=1; gate_play_ready=0; report=1; break;
            case GATE_BROWSER: {
                char url[sizeof(control->fixture)];
                memcpy(url,control->fixture,sizeof(url));
                if (!memchr(url,0,sizeof(url)) || !url[0]) return gate_error("browser_url",EINVAL,generation);
                int pid=desk_browser_fixture_begin(d,url);
                if (pid<0) return gate_error("browser_launch",-pid,generation);
                report=1;break;
            }
            case GATE_INTERACT: interaction=1; report=1; break;
            default: return gate_error("command",EINVAL,generation);
            }
        }
        uint64_t input_begin=gate ? monotonic() : 0; /* f2-95: gate statistics only */
        desktop_stage(STALL_INPUT);
        if (!gate) {
            int n=desk_drain_input(d,ciuki_input_read);
            if (n>0) input_reported=0;
            else if (n<0 && !input_reported) {
                fprintf(stderr,"desktop: input unavailable (errno=%d)\n",errno); input_reported=1;
                struct ciuki_input_event resync={.type=CIUKI_INPUT_RESYNC}; desk_input(d,&resync);
            }
        }
        while (gate && fifo_count+CIUKI_INPUT_READ_MAX<=GATE_INPUT_FIFO) {
            struct ciuki_input_event events[CIUKI_INPUT_READ_MAX];
            int n=ciuki_input_read(input,events,CIUKI_INPUT_READ_MAX);
            for (int i=0; i<n; i++) input_fifo[(fifo_head+fifo_count++)%GATE_INPUT_FIFO]=events[i];
            if (n>0) input_reported=0;
            else if (n<0 && errno!=EAGAIN && errno!=EINTR && !input_reported) {
                fprintf(stderr,"desktop: input unavailable (errno=%d)\n",errno); input_reported=1;
                struct ciuki_input_event resync={.type=CIUKI_INPUT_RESYNC}; desk_input(d,&resync);
            }
            if (n<=0) break;
        }
        int scenario=gate && (d->shell_test || d->tasks_test || d->app_test);
        int hold=scenario && scenario_hold(d,now);
        if (hold) holding=1;
        else if (holding) {
            holding=0;
            if (fifo_count) { shift_base=input_fifo[fifo_head].monotonic_ns; shift_release=now; shifted=1; }
        }
        while (fifo_count && !holding) {
            /* A launch starts its hold before the input that follows the launching click. */
            if (gate && (d->shell_test || d->tasks_test || d->app_test) && d->action>=0) break;
            struct ciuki_input_event ev=input_fifo[fifo_head];
            if (shifted && (int64_t)(now-shift_release)<(int64_t)(ev.monotonic_ns-shift_base)) break;
            fifo_head=(fifo_head+1)%GATE_INPUT_FIFO; fifo_count--;
            /* Runtime scenario selection. Old gates never send these keys: one of them, pressed
             * once inside the controller's post-fault interaction stage before a scenario is selected,
             * selects the case. F12: shell, F9: Task Manager (stage machines of their own);
             * F11: Files, F10: CiukNote (app scenarios: the launched program gets
             * --test=<its name>, checkpoint PINGs, a fixed clock and the storage write gate). */
            if (gate && interaction && !scenario_key && ev.type==CIUKI_INPUT_KEY && ev.value==1) {
                int code=ev.code;
                int app=code==0x57 ? DESK_APP_FILES : code==0x44 ? DESK_APP_NOTE : 0;
                if (code==0x58 || code==0x43 || app) {
                    if (code==0x58) d->shell_test=1;
                    else if (code==0x43) d->tasks_test=1;
                    else d->app_test=app;
                    scenario_key=code; scenario_released=0; d->shell_keys=1;
                    /* The controller learns of the write gate request before the app can write. */
                    if (app) gate_report(d,CU_PTR(control),generation,survivor_pid,gate_victim,(unsigned)gate_cycle);
                    continue;
                }
            }
            /* Its release is the scenario's second key edge; later F-key use belongs to the programs. */
            if (gate && scenario_key && !scenario_released && ev.type==CIUKI_INPUT_KEY &&
                ev.code==scenario_key && ev.value==0) {
                scenario_released=1; d->shell_keys++; input_dirty=1; continue;
            }
            if (gate && interaction) {
                gate_input(d,&ev);
                input_dirty=1;
            } else desk_input(d,&ev);
        }
        if (gate) { uint64_t input_time=monotonic()-input_begin; d->stats.input_ns+=input_time; d->pending_input_ns+=input_time; }
        /* Input has priority over IPC, theme/file reads and rendering. The
         * gate's FIFO may deliberately retain paced events; ordinary input
         * drains again before rendering if a full FIFO left anything queued. */
        desktop_watchdog_work(d); desktop_stage(STALL_IPC);
        desktop_receive_clients(d,gate);
        /* Read queued replies before deciding that a delivered PING expired.
         * Each transport's current turn must reach EAGAIN; the 16-packet
         * budget and an unrelated client's empty queue are not that proof. */
        /* Test pacing suppresses unsolicited heartbeat PINGs only. */
        if (gate) for (int i=0; i<DESK_CLIENTS; i++) d->clients[i].next_ping_ns=UINT64_MAX;
        now=monotonic(); desktop_turn_heartbeat(d,now,gate);   /* fx-turncost: when due */
        desktop_wait("input-late");
        if (!gate && fifo_count==0) {
            (void)desk_drain_input(d,ciuki_input_read);
        }
        desktop_watchdog_work(d); desktop_stage(STALL_DISPLAY); display_poll(d);
        if (!gate && d->inputs) startup_stage("first_input_handled");
        desktop_watchdog_work(d); desktop_stage(STALL_THEME);
        if (d->shell && !gate && !d->power.state && !(d->sh.want_reload&1) && theme_poll_async(d,now)) {
            /* theme_poll_async already loaded the base skin. An active
             * accessibility selection must not replace that saved skin. */
            desk_theme_changed(d); d->sh.wall_valid=0; wallpaper_update(d);
        }
        if (d->sh.want_power && !d->sh.gate) d->action=-1;
        desktop_watchdog_work(d); desktop_stage(STALL_LAUNCH);
        /* fx-instacc round 2: Run/StartUp after the logon replay of the restart queues */
        if ((!desk_w32_restart_settled || desk_w32_restart_settled(now/1000000ull)) &&
            (!d->logon_session || desk_logon_programs_ready()) &&
            desk_startup_due(&d->startup,d->presents!=0,!fifo_count,now)) {
            /* fx-desk-threads: a refused worker thread retries, never a notice. */
            /* fx-instacc round 3: a logon session leaves HKLM RunServicesOnce/RunOnce to the restart journals */
            int error=desk_startup_refused(&d->startup,desk_startup_begin(d->startup.skip,d->logon_session),now);
            if (error) desk_shell_notify_error(d,_("Startup programs unavailable"),-error);
        }
        launch_pending(d);
        launch_service(d);   /* fx-8: bind or report spawns the launcher worker completed */
        if (!gate) (void)files_host_prestart(d);   /* fx-uiperf round 2 (D2): the resident Files at session idle */
        desktop_watchdog_work(d); desktop_stage(STALL_SHELL);
        if (d->sh.want_reload&1) desktop_input_pending();
        shell_service(d);
        if(d->shell && !gate) { desktop_wait("input-settings"); input_settings_apply(d); }
        desktop_wait("frame-prep");   /* fx-turncost: the frame decision below, apart from the settings */
        if (d->tasks_test && d->tasks_stage==6 && d->tasks_checkpoint && tasks_verify(d)) {
            d->tasks_stage=DESK_TASKS_DONE; input_dirty=1;
        }
        if ((d->shell_test && d->shell_stage!=shell_stage_shown) || (d->tasks_test && d->tasks_stage!=shell_stage_shown)) {
            /* Lead diagnostics: the shell test's stage is visible in the runner's screenshot. */
            shell_stage_shown=d->tasks_test ? d->tasks_stage : d->shell_stage;
            snprintf(d->notice,sizeof(d->notice),"%s stage %u programs %u",d->tasks_test ? "tasks" : "shell", /* l10n-ignore: lead diagnostics, test stage text */
                     (unsigned)shell_stage_shown,d->program_count);
            desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)d->width,DESK_TOPBAR},d->width,d->height);
        }
        if (d->app_test && d->app_checkpoint!=shell_stage_shown) {
            shell_stage_shown=d->app_checkpoint;
            snprintf(d->notice,sizeof(d->notice),"%s test checkpoint %d",   /* l10n-ignore: test record */d->app_test==DESK_APP_NOTE ? "CiukNote" : "Files",d->app_checkpoint);
            desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)d->width,DESK_TOPBAR},d->width,d->height);
        }
        /* Interaction frames stay complete frames (the probe and the lead's pins hash them), but only when
         * something changed. Repainting the idle screen on every 1 ms loop made the desktop CPU-bound in
         * the interaction stage; at interactive priority (f0-21) it then starved its normal-priority
         * clients: on image eb774bb9 the Start-menu demo could not answer its close request within
         * DESK_CLOSE_NS, was terminated, and the F12 shell case stayed at stage 5 (keys=0, f2-65). */
        if (interaction && (d->damage.count || d->move_damage.count || d->present_damage.count || d->cursor_dirty))
            desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height);
        /* fx-15: state changes of this turn that no path invalidated
         * (window shown or hidden, caption, task button, popup) become
         * damage before the frame decision, not only once a frame runs. */
        if (!gate && d->shell && d->presents) selftest_frames_turn(d);
        desk_scene_reconcile(d);
        /* fx-scperf round 3: a lease composes nothing (redraw_frame returns 0
         * and keeps the damage); its turn skips the frame stage, keeps the
         * no-op frame's outcome (desk_lease_frame_skipped) and the watchdog
         * sees the completed frame desk_redraw reported. The lease pointer is
         * served by desk_lease_pointer_turn below. */
        int render_ready;
        int redraw=desktop_turn_frame(d,gate,&render_ready);
        /* fx-picfreeze: once per run of refused frames (was once per boot:
         * upd12o's second failure would have left no line), and the display
         * watchdog for a display that keeps refusing while it is ours. */
        /* fx-picfreeze round 3: the frame's own error (frame_error), not
         * errno, which the watchdog hooks above may change; a frame refused in
         * the engine path has its own `engine-recover` record (compositor.c)
         * and is recovered by the next frame, so it is not a refused present. */
        if (render_ready && redraw && d->frame_error!=EINTR && d->frame_error!=EBUSY && !d->engine_frame_failed && !display_reported) {
            fprintf(stderr,"desktop: present failed (errno=%d)\n",d->frame_error); display_reported=1;
        }
        if (render_ready && !redraw) display_reported=0;
        if (!gate) {
            char line[256];
            if (desk_display_watchdog(d,monotonic(),line,sizeof(line))>=0 && line[0]) (void)write(STDERR_FILENO,line,strlen(line));
        }
        if (!gate) {   /* fx-leasecompose: a composition over a lease that presents nothing */
            char line[400]; int n=desktop_compose_stall(d,line,sizeof(line));
            if (n>0) (void)write(STDERR_FILENO,line,(size_t)n);
        }
        if (!gate && render_ready && !redraw && d->presents) startup_stage("first_frame_presented");
        if (!gate && d->shell && d->sh.start_open_ns && render_ready && !redraw) {
            char line[200]; int n=desk_start_menu_line(d,line,sizeof(line),monotonic());
            if (n) (void)write(STDERR_FILENO,line,(size_t)n);
        }
        if (!gate && !session_first_frame && render_ready && !redraw && d->presents) {
            /* fx-animfluid: the session's first composed frame (still behind
             * the logon screen on a logon session), from the process entry. */
            session_first_frame=1;
            fprintf(stderr,"[desktop] session first-frame ms=%llu concealed=%d\n",
                    (unsigned long long)((monotonic()-startup_begin)/1000000ull),d->logon_session ? 1 : 0);
        }
        /* sec-user-03: profile loaded and the first frame composed (still
         * concealed): the session's readiness; then LOGON's menu choices. */
        if (d->logon_session && render_ready && !desk_logon_ready_sent()) { startup_stage("session_ready"); desk_logon_ready(d); }
        if (d->logon_session) desk_logon_poll(d);
        int firstboot_pages=firstboot_turn(d,&firstboot_pending,desk_logon_ready_sent() && desk_logon_programs_ready());
        if(firstboot_pages&(1u<<FB_DISPLAY))desk_task_launch_args(d,"control",(const char *const[]){"--panel=display"},1);
        if(firstboot_pages&(1u<<FB_CHANGE_CLOCK))desk_task_launch_args(d,"control",(const char *const[]){"--panel=datetime"},1);
        desktop_stage(STALL_REPORT); startup_flush();
        if (!gate && d->shell && d->presents && !startup_sound) { startup_sound=1; desk_sound(d,SOUND_STARTUP); desk_sound(d,SOUND_LOGON); }
        if (!gate && d->shell && d->presents && !accel_noticed && (accel_noticed=accel_notice(d))) d->accel_lost=0;
        if (!gate && d->shell && d->presents) selftest_poll(d);
        if (!gate && d->shell && desk_areatest_poll) desk_areatest_poll(d);   /* fx-area-selftest (trial machines only) */
        /* fx-cxnoaccel: quarantine must not repeat the session's boot-log record. */
        if (d->accel_lost && accel_noticed) d->accel_lost=0;
        desk_v3_fixture_tick(d);
        desk_dialogs_fixture_tick(d);
        desk_upper_fixture_tick(d);
        desk_w32_fixture_tick(d);
        int mode_frame=desk_display_frame_commit(d,redraw);
        display_default_settle(d);   /* fx-m64true round 2 */
        if (mode_frame) {
            desk_display_reply(d,d->display_reply_mode && d->display_reply_mode!=d->display_mode ? -EIO : 0);
        }
        if (!gate) performance_sample(d,d->now_ns); /* f2-95: the turn's clock, 2 s cadence */
        if (!gate) {
            /* fx-t23desk: one record per finished drag or menu session. */
            char line[768]; int n=desk_interaction_line(d,line,sizeof(line));   /* fx-deskaccel round 4, fx-anim3d: the records grew */
            if (n) (void)write(STDERR_FILENO,line,(size_t)n);
            /* fx-deskaccel: what the drag cost the 2D backend (accel_backend.c). */
            if (n && desk_accel_record_line && (n=desk_accel_record_line(d,line,sizeof(line)))>0)
                (void)write(STDERR_FILENO,line,(size_t)n);
            /* fx-deskmotion: one record per finished window animation. */
            if ((n=desk_animation_line(d,line,sizeof(line)))>0) {
                if (d->workload_trace) desk_trace_bytes(d,DT_RESULT,line,(size_t)n);
                (void)write(STDERR_FILENO,line,(size_t)n);
                /* fx-animsmooth: its frames' time attributed, a line of its own */
                if ((n=desk_animation_time_line(d,line,sizeof(line)))>0) (void)write(STDERR_FILENO,line,(size_t)n);
                if ((n=desk_animation_worst_line(d,line,sizeof(line)))>0) (void)write(STDERR_FILENO,line,(size_t)n);
            }
            /* fx-animfluid: the desktop's rise out of LOGON's screen. */
            if ((n=desk_reveal_line(d,line,sizeof(line)))>0) (void)write(STDERR_FILENO,line,(size_t)n);
        }
        /* The controller hashes the framebuffer during this report: send it
         * only after the checkpoint frame has been presented completely. */
        if (gate && d->app_test && d->app_checkpoint>d->app_reported && !d->damage.count) {
            d->app_reported++;   /* one checkpoint per report, in order */
            gate_report(d,CU_PTR(control),generation,survivor_pid,gate_victim,(unsigned)gate_cycle);
        }
        if (report) {
            int pending=0;
            if (control->command==0) {
                for (int i=0;i<DESK_CLIENTS;i++) {
                    desk_flush(d,i);
                    if (d->clients[i].tx_count) pending=1;
                }
            }
            /* Command snapshots retain their flush barrier. A full
             * nonblocking channel needs another frame, not a server exit. */
            if (pending && now>=report_deadline) return gate_error("flush_timeout",EAGAIN,generation);
            if (!pending && report_send) {
                if (gate_send(d,report_send==GATE_RELEASE ? gate_victim : survivor_pid,report_send,generation)) {
                    int error=errno;
                    if (error!=EAGAIN && error!=EINTR) return gate_error("command_send",error,generation);
                    if (now>=report_deadline) return gate_error("send_timeout",error,generation);
                    pending=1;
                } else report_send=0;
            }
            if (!pending) { report=0; input_dirty=1; next_input_report=0; }
        }
        /* Coalesce interaction evidence across input batches. Unlike command
         * barriers it measures desktop consumption, not client queue drain. */
        if (gate && input_dirty && !report && now>=next_input_report) {
            gate_report(d,CU_PTR(control),generation,survivor_pid,gate_victim,(unsigned)gate_cycle);
            input_dirty=0;
            next_input_report=monotonic()+GATE_REPORT_NS;
            /* Reports use the console too; restore the complete frame. */
            desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height);
            if (desk_redraw(d) && errno!=EINTR) return gate_error("report_redraw",errno,generation);
        }
        if (victim_pid>0) {
            int status;
            int r=waitpid(victim_pid,&status,WNOHANG);
            if (r==victim_pid) { victim_pid=-1; completed++; next_victim=now+120000000ull;
                printf("desktop pid=%ld cycles=%d status=%d present=%llu input=%llu received=%llu replies=%llu\n", /* l10n-ignore */
                    (long)getpid(),completed,status,(unsigned long long)d->presents,(unsigned long long)d->inputs,
                    (unsigned long long)d->received,(unsigned long long)d->replied);
            }
        }
        /* Reap test demo children without keeping zombies. The kernel controller
         * owns evidence/ticks/ledgers; these lines are application output only. */
        if (!gate && victim_pid<0) desktop_turn_reap(d);   /* fx-turncost: when due */
        if (gate && d->shell) for (int i=0; i<DESK_CLIENTS; i++) if (d->children[i].pid) {
            int status, pid=(int)d->children[i].pid;
            if (waitpid(pid,&status,WNOHANG)==pid) desk_child_exited(d,(uint32_t)pid,status);
        }
        /* Scenario progress that completes without input (the shell demo's reap: stage 6; the app's
         * exit: app_done) changes the reported keys (gate_report): report it even when no input
         * follows, or the probe keeps the last input's keys=0 (QEMU image d964369f). */
        unsigned progress=(unsigned)d->shell_stage|(unsigned)d->tasks_stage<<8|(unsigned)d->app_done<<16;
        if (gate && progress!=reported_progress) { reported_progress=progress; input_dirty=1; }
        if (test && victim && victim_pid<0 && completed<cycles && now>=next_victim)
            victim_pid=spawn_demo(d,victim,0);
        /* Input and completed work share a turn; feature deadlines remain explicit. */
        desktop_stage(STALL_IDLE);
        /* fx-turncost: until the poll (turn_mark_sleep). fx-deskselect: the
         * pause is split (pause-cache, pause-input, pause), and the watchdog's
         * stall record names the part a long turn is in (T23 boot 156:
         * "stage=idle wait=idle" for 4.5 s could not tell them apart). */
        desktop_wait("pause-cache");
        /* f2-92: offscreen-cache uploads and checks between frames, one
         * bounded engine request per turn while nothing is due. */
        int cache_more=!gate && !d->damage.count && !d->move_damage.count && !d->present_damage.count &&
            desk_accel_cache_step(d,d->now_ns);
        /* f2-95: input that arrived during this turn's services and frame is
         * read before sleeping (and its client messages leave now), so the
         * sleep ends at its frame instead of after a further idle wait. */
        int late_input=0;
        if (!gate && fifo_count==0) {
            desktop_wait("pause-input");
            /* One kernel entry when nothing arrived (the common idle turn). */
            struct ciuki_input_event late[CIUKI_INPUT_READ_MAX];
            int n=ciuki_input_read(d->input,late,CIUKI_INPUT_READ_MAX);
            if (n>0) {
                d->now_ns=monotonic(); late_input=1;
                /* fx-deskselect: moves coalesced, then a drain bounded by DESK_INPUT_DRAIN_NS. */
                desk_input_batch(d,late,n);
                (void)desk_drain_input(d,ciuki_input_read);
                for (int i=0;i<DESK_CLIENTS;i++) desk_flush(d,i);
            }
        }
        desktop_wait("pause");
        desk_pointer_tick(d);
        desk_lease_route_tick(d);   /* fx-dinputdirect: arm/disarm the kernel's mouse route */
        /* fx-gamecursor2: the lease pointer's animation, shape and tracker
         * without waiting for a frame (a lease composes none). */
        if ((d->v3_lease_state==1 && !d->v3_lease_composed)) desk_lease_pointer_turn(d);
        if (d->workload_trace) desk_trace_idle(d);
        uint64_t sleep_now=monotonic();
        if (d->v3_mode_hold_until && (d->v3_mode_black_pending || sleep_now>=d->v3_mode_hold_until)) {
            d->now_ns=sleep_now;
            desk_v3_present_update(d);
            sleep_now=monotonic();
        }
        if (lease_turn_start && sleep_now>lease_turn_start) desk_lease_turns.busy_ns+=sleep_now-lease_turn_start;
        desktop_watchdog_loop(sleep_now,d->power.state!=0);
        uint64_t timer=d->shell && !gate && !d->power.state ? mixer_poll_next : UINT64_MAX;
        desktop_mailbox_retries(d);
        d->mailbox_retry|=du_mailbox_take_retry(&media_worker.ui_retry);
        uint64_t wait=desktop_pause_ns(d,sleep_now,fifo_count!=0 || late_input,timer);
        /* The explicit crash-isolation probe has a shared-memory control
         * page without a descriptor. Its controller sampling is diagnostic
         * work, never the normal desktop's idle policy. */
        if (gate && wait>10000000ull) wait=10000000ull;
        if (cache_more && wait>1000000ull) { wait=1000000ull; pause_reason=PAUSE_CACHE; }
        /* fx-selftest2: a running display script steps once a frame, not
         * once an idle wait (up to a second). */
        if (selftest_frames_running() && wait>DESK_FRAME_NS) wait=DESK_FRAME_NS;
        if (!d->startup.done && d->startup.deadline && d->startup.deadline>sleep_now &&
            d->startup.deadline-sleep_now<wait) wait=d->startup.deadline-sleep_now;
        /* fx-turncost: a service a client-only turn deferred runs within
         * twice its period when no client wakes the loop first (turn_due.h). */
        if (!gate) {
            uint64_t due=desk_turn_due_next(&turn_due);
            if (due!=UINT64_MAX) {
                uint64_t left=due>sleep_now ? due-sleep_now : 0;
                if (left<wait) { wait=left; pause_reason=PAUSE_DEFERRED; }
            }
        }
        loop_turn(wait);
        if (d->shell && !gate && !d->power.state) {
            /* fx-idlework: the tray clock changes once a minute (Windows 98's
             * taskbar clock shows no seconds and sleeps to the next minute);
             * one wake a second only while it shows seconds or a disk scan
             * reports its progress. Before, every idle second woke the loop.
             * fx-q3msg: the clock is lease-gated (nothing is composed), so a
             * lease never turns the loop faster than its 2 s turn. */
            uint64_t edge=desktop_clock_edge_ns(d->sh.cfg.clock_seconds || storage_scan_watched());
            if ((d->v3_lease_state==1 && !d->v3_lease_composed) && edge<DESK_LEASE_TURN_NS) edge=DESK_LEASE_TURN_NS;
            if (edge<wait) wait=edge;
        }
        /* +1: the SerialKeys port (fx-bc-acc1); fx-idlework2: +2 /dev/session and /dev/net, +LINKS_WATCH_MAX folder watches;
         * fx-updatedist: +1 the Automatic Updates agent's channel */
        static struct pollfd fds[DESK_CLIENTS+11+LINKS_WATCH_MAX]; static int fd_slot[DESK_CLIENTS+11+LINKS_WATCH_MAX]; unsigned nfds=0;
        fd_slot[nfds]=-1; fds[nfds++]=(struct pollfd){d->input,POLLIN,0};
        fd_slot[nfds]=-1; fds[nfds++]=(struct pollfd){desktop_completion.fd[0],POLLIN,0};
        desk_clip_tick(d);
        int origin_owed=0;
        for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].channel>=0 && !d->clients[i].spawn_pending) {
            fd_slot[nfds]=i;
            /* fx-areafix review r1: a client that owes its launch origin is not
             * read until it is resolved; polling it for input would spin. */
            int owed=d->clients[i].launch_origin_pending;
            origin_owed|=owed;
            fds[nfds++]=(struct pollfd){d->clients[i].channel,owed ? 0 : (POLLIN | (d->clients[i].tx_count ? POLLOUT : 0)),0};
        }
        /* fx-26: state-change watches (mixer master, drive namespace). */
        unsigned watched=nfds; int mixer_at=-1, media_at=-1;
        /* fx-q3cpu2: under an exclusive lease the mixer and shortcut-folder
         * watches stay signalled in the kernel and are read on the first
         * turn after it (lease_watch.h). */
        const int lease_quiet=!gate && d->v3_lease_state==1 && !d->v3_lease_composed;
        int watch=gate || !desk_lease_watch_polled(lease_quiet,DESK_WATCH_MIXER) ? -1 : mixer_watch_fd(d);
        if (watch>=0) { mixer_at=(int)nfds; fds[nfds++]=(struct pollfd){watch,POLLIN,0}; }
        watch=gate ? -1 : media_watch_fd(d);
        if (watch>=0) { media_at=(int)nfds; fds[nfds++]=(struct pollfd){watch,POLLIN,0}; }
        watch=gate ? -1 : desk_w32_console_fd();
        if (watch>=0) fds[nfds++]=(struct pollfd){watch,POLLIN,0};
        /* fx-acceptwake: a pending Win32 desktop link ends the wait; the next
         * turn's desk_w32_poll accepts it. */
        watch=gate ? -1 : desk_w32_listen_fd();
        int listen_at=-1;   /* fx-w32first2: accept only when it is readable */
        if (watch>=0) { listen_at=(int)nfds; fds[nfds++]=(struct pollfd){watch,POLLIN,0}; }
        int spool_at=-1;   /* fx-notify: the print spooler's notifications */
        if (d->spool_channel_open) { spool_at=(int)nfds; fds[nfds++]=(struct pollfd){d->spool_channel,POLLIN,0}; }
        int update_at=-1;   /* fx-updatedist: the Automatic Updates agent's notifications */
        if (d->update_channel_open) { update_at=(int)nfds; fds[nfds++]=(struct pollfd){d->update_channel,POLLIN,0}; }
        watch=gate || !desk_serialkeys_fd ? -1 : desk_serialkeys_fd(d);   /* fx-bc-acc1 SerialKeys */
        if (watch>=0) fds[nfds++]=(struct pollfd){watch,POLLIN,0};
        /* fx-idlework2: session state, network state and shortcut folders. */
        int session_at=-1, net_at=-1, links_at=-1;
        watch=gate ? -1 : session_watch_fd(d);
        if (watch>=0) { session_at=(int)nfds; fds[nfds++]=(struct pollfd){watch,POLLIN,0}; }
        watch=gate ? -1 : net_watch_fd(d);
        if (watch>=0) { net_at=(int)nfds; fds[nfds++]=(struct pollfd){watch,POLLIN,0}; }
        unsigned links_n=gate || !desk_lease_watch_polled(lease_quiet,DESK_WATCH_LINKS) ? 0 :
            links_watch_poll_set(d,fds+nfds,LINKS_WATCH_MAX);
        if (links_n) { links_at=(int)nfds; nfds+=links_n; }
        if (origin_owed && wait>DESK_FRAME_NS) wait=DESK_FRAME_NS;   /* fx-areafix r1: the 2 s bound and a missed wake are seen */
        desk_turn_due_sleep(&turn_due,sleep_now,wait);   /* fx-turncost: the sleep's deadline; a full wake until proven */
        uint64_t trace_wait_begin=d->workload_trace ? monotonic() : 0;
        turn_mark_sleep();
        int ready=poll(fds,nfds,du_wait_ms(sleep_now,wait==UINT64_MAX ? UINT64_MAX : sleep_now+wait));
        DESK_TRACE(d,DT_WAIT,trace_wait_begin,monotonic(),wait,ready);
        if (ready<0) {
            int saved=errno;
            if (saved==EINTR) continue;
            if (saved==ENOMEM || saved==EAGAIN) {
                /* Temporary kernel resource pressure must not kill the
                 * session's desktop. Sleep without poll, then service input
                 * and completed work again; failed revents are not valid. */
                if (!poll_resource_failures) fprintf(stderr,"[desktop] poll-resource errno=%d nfds=%u retry_ms=10\n",saved,nfds);
                if (poll_resource_failures<UINT32_MAX) poll_resource_failures++;
                const struct timespec pause={.tv_nsec=10000000};
                (void)nanosleep(&pause,NULL);
                continue;
            }
            fprintf(stderr,"desktop: exit: poll errno=%d nfds=%u\n",saved,nfds); return 1;
        }
        if (poll_resource_failures) {
            fprintf(stderr,"[desktop] poll-recovered failures=%u nfds=%u\n",poll_resource_failures,nfds);
            poll_resource_failures=0;
        }
        turn_due.ipc_only=!gate && desktop_wake_ipc_only(fds,fd_slot,nfds,watched,ready);   /* fx-turncost */
        /* fx-scperf round 3: which clients this poll found quiet, and what
         * woke a lease turn. */
        if (ready>=0) {
            int lease_wake=!gate && (d->v3_lease_state==1 && !d->v3_lease_composed), ipc=0;
            memset(rx_polled,0,sizeof(rx_polled));
            for (unsigned k=0;k<watched;k++) if (fd_slot[k]>=0) {
                int quiet=!(fds[k].revents&(POLLIN|POLLHUP|POLLERR|POLLNVAL));
                rx_polled[fd_slot[k]]=(uint8_t)quiet; rx_polled_fd[fd_slot[k]]=fds[k].fd;
                ipc|=!quiet;
            }
            rx_polled_ns=sleep_now; rx_polled_valid=1;
            if (lease_wake) {
                if (!ready) desk_lease_turns.wake_timer++;
                else if (fds[0].revents) desk_lease_turns.wake_input++;
                else if (ipc) desk_lease_turns.wake_ipc++;
                else {
                    desk_lease_turns.wake_other++;
                    /* fx-q3fps30: which watch it was */
                    int links=0;
                    for (unsigned k=0;links_at>=0 && k<links_n;k++) links|=fds[links_at+(int)k].revents;
                    unsigned kind=fds[1].revents ? DESK_LEASE_WAKE_COMPLETION :
                        mixer_at>=0 && fds[mixer_at].revents ? DESK_LEASE_WAKE_MIXER :
                        media_at>=0 && fds[media_at].revents ? DESK_LEASE_WAKE_MEDIA :
                        listen_at>=0 && fds[listen_at].revents ? DESK_LEASE_WAKE_LISTEN :
                        (spool_at>=0 && fds[spool_at].revents) || (update_at>=0 && fds[update_at].revents) ? DESK_LEASE_WAKE_SPOOL :
                        session_at>=0 && fds[session_at].revents ? DESK_LEASE_WAKE_SESSION :
                        net_at>=0 && fds[net_at].revents ? DESK_LEASE_WAKE_NET :
                        links ? DESK_LEASE_WAKE_LINKS : DESK_LEASE_WAKE_MISC;
                    desk_lease_turns.other[kind]++;
                }
            }
        }
        if (ready>=0) watch_result(d,mixer_at>=0 ? fds[mixer_at].revents : -1,media_at>=0 ? fds[media_at].revents : -1);
        if (ready>=0) readiness_result(d,session_at>=0 ? fds[session_at].revents : -1,net_at>=0 ? fds[net_at].revents : -1);
        if (ready>0 && links_at>=0) links_watch_result(d,fds+links_at,links_n);
        if (ready>0 && listen_at>=0 && fds[listen_at].revents) desk_w32_listen_ready();
        if (ready>0 && spool_at>=0 && fds[spool_at].revents) service_channel(d,&d->spool_channel,&d->spool_channel_open,SH_NOTIFY_PRINT);
        if (ready>0 && update_at>=0 && fds[update_at].revents) service_channel(d,&d->update_channel,&d->update_channel_open,SH_NOTIFY_UPDATE);
        if (!gate && desk_serialkeys_service) desk_serialkeys_service(d);   /* fx-bc-acc1: received GIDEI bytes */
        /* A client whose channel is no longer open is dropped (q3crash
         * 2026-10-25: the kernel closed the desktop's end when the Win32
         * installer exited, and the desktop left with status 1). Only the
         * desktop's own descriptors are fatal, and they say so. */
        for (unsigned i=0;i<watched;i++) if (fds[i].revents&POLLNVAL) {
            if (fd_slot[i]>=0) { desk_client_invalid(d,fd_slot[i]); continue; }
            fprintf(stderr,"desktop: exit: own descriptor invalid index=%u fd=%d\n",i,fds[i].fd); return 1;
        }
        if (fds[1].revents&(POLLERR|POLLHUP)) { fprintf(stderr,"desktop: exit: completion channel revents=%d\n",fds[1].revents); return 1; }
        if ((fds[1].revents&POLLIN) && du_completion_take(&desktop_completion)) { fprintf(stderr,"desktop: exit: completion take errno=%d\n",errno); return 1; }
    }
}

/* The trial driver snapshots/restores only after the regular settings writer
 * and reload have drained; no pending save may overwrite its rollback. */
int desk_areatest_settings_idle(struct desktop *d)
{
    return !d->sh.want_save && !(d->sh.want_reload&1) && !settings_reload_pending &&
        (!settings_writer_started || !cfg_writer_busy(&settings_writer));
}
