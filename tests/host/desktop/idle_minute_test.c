/* SPDX-License-Identifier: MIT
 * fx-idlework: an idle minute of the production desktop (protocol, client,
 * input, compositor, shell) in the acc-installers screen of 2026-11-20: the
 * logon Welcome window, the AutoPlay prompt behind it and an installer's
 * message box holding the focus; then a Run dialog whose edit shows a
 * blinking caret. Each 100 ms turn is desktop.c's service turn (heartbeat,
 * shell tick, client flushes, a frame when something is damaged); the tray
 * clock is advanced by the wall clock as desktop.c does once a turn.
 *
 * Counted per minute: PINGs the desktop sends (each wakes the program and
 * the desktop again for its PONG), frames composed and presents. Windows 98
 * at idle sends a window nothing and repaints nothing but the taskbar clock
 * at the minute and the caret of a focused edit; so must this desktop.
 * Before fx-idlework every tracked window was pinged once a second. */
#define WM_NO_MAIN 1
#include "window_model_test.c"

struct idle_counts {
    unsigned pings, frames, presents, turns; uint64_t damage_px; struct desk_box largest;
    /* fx-idlework2: wakes the idle session's status reads need
     * (desk_idle_wake: saver, power, backlight), the screen-policy queries
     * and the power/backlight reads desktop.c's shell service makes. */
    unsigned status_wakes, saver_queries, power_reads, backlight_reads;
};
static uint64_t rt_base, rt_clock0;
static void idle_reset(struct idle_counts *c) { memset(c,0,sizeof(*c)); }
/* desktop.c links_snapshot: an unchanged shortcut snapshot answers -EAGAIN,
 * so the shell keeps its icons (the window-model fixture's list is "new" on
 * every call). */
static int unchanged_links(struct desktop *dd, struct desk_link_entry *out, unsigned cap)
{ (void)dd; (void)out; (void)cap; return -EAGAIN; }
/* The scene starts at a chosen wall-clock time: repaint what wm_begin drew. */
static void idle_clock(uint64_t second)
{
    rt_base=second; rt_clock0=wm_clock; d.realtime_second=second; d.v3_links_list=unchanged_links;
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int32_t)d.width,(int32_t)d.height},d.width,d.height);
    wm_frame("clock set");
}
static uint64_t damage_area(void)
{
    uint64_t n=0;
    for (unsigned k=0;k<d.damage.count;k++) n+=(uint64_t)d.damage.boxes[k].w*(uint64_t)d.damage.boxes[k].h;
    return n;
}
/* fx-idlework2: the kernel's screen policy (CIUKI_DISPLAY_SCREEN) as the
 * desktop sees it; queries counted. */
static struct ciuki_screen_control idle_screen;
static unsigned idle_queries;
static int idle_screen_control(struct ciuki_screen_control *q)
{
    assert(q->version==CIUKI_SCREEN_VERSION && q->size==sizeof(*q));
    if (!q->action) idle_queries++;
    else if (q->action==CIUKI_SCREEN_CONFIG) {
        idle_screen.enabled=q->enabled; idle_screen.timeout=q->timeout; idle_screen.saver=q->saver;
        idle_screen.monitor_seconds=q->monitor_seconds; idle_screen.sequence++;
    } else if (q->action==CIUKI_SCREEN_STATUS) idle_screen.running=(uint32_t)q->value;
    *q=idle_screen; return 0;
}
/* desktop.c shell_service's power and backlight reads (clamp, due, next),
 * with the production intervals (shell.c desk_status_interval). */
static uint64_t idle_wake_at=UINT64_MAX;
static void status_service(struct idle_counts *c)
{
    struct desk_shell *sh=&d.sh;
    uint64_t backlight_every=desk_status_interval(&d,DESK_STATUS_BACKLIGHT,0), power_every=desk_status_interval(&d,DESK_STATUS_POWER,0);
    if (sh->backlight_poll_ns>d.now_ns+backlight_every) sh->backlight_poll_ns=d.now_ns+backlight_every;
    if (sh->power_poll_ns>d.now_ns+power_every) sh->power_poll_ns=d.now_ns+power_every;
    if (d.now_ns>=sh->backlight_poll_ns) { sh->backlight_poll_ns=d.now_ns+backlight_every; c->backlight_reads++; }
    if (d.now_ns>=sh->power_poll_ns) { sh->power_poll_ns=d.now_ns+power_every; c->power_reads++; }
}
static void idle_turn(struct idle_counts *c)
{
    wm_clock+=100000000ull; d.now_ns=wm_clock; c->turns++;
    /* fx-idlework2: a status deadline the loop slept towards and reached is
     * one wake of the idle session (the 100 ms turns are only the model's). */
    if (d.now_ns>=idle_wake_at) { c->status_wakes++; idle_wake_at=UINT64_MAX; }
    unsigned queries=idle_queries;
    status_service(c);
    /* desktop.c: the realtime second is read once a turn; the shell damages
     * the clock when its text changes (desk_shell_clock_damage). */
    uint64_t previous=d.realtime_second+(uint64_t)(int64_t)d.local_offset;
    uint64_t second=rt_base+(wm_clock-rt_clock0)/1000000000ull;
    if (second!=d.realtime_second) { d.realtime_second=second; desk_shell_clock_damage(&d,previous); }
    desk_heartbeat(&d,d.now_ns);
    desk_shell_tick(&d); desk_links_refresh(&d); desk_access_tick(&d);
    c->saver_queries+=idle_queries-queries;
    uint64_t next=desk_idle_wake(&d,d.now_ns,0);
    if (next<idle_wake_at) idle_wake_at=next>d.now_ns ? next : d.now_ns+1;
    for (int k=0;k<DESK_CLIENTS;k++) desk_flush(&d,k);
    for (unsigned i=0;i<fake_sent && i<2048;i++) if (fake_messages[i].data[1]==DESK_PING) c->pings++;
    fake_sent=0;
    /* Both programs answer at once (neither is hung). */
    app_answer_pings();
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *w=&d.clients[i];
        if (w->version!=DESK_V3_VERSION || !w->window || !w->ping_pending) continue;
        struct ciuki_message pong; v3msg(&pong,DESK_PONG,4,w->v3_id,w->v3_generation);
        desk_put32(pong.data+16,w->serial); assert(!desk_v3_receive(&d,v3_root,&pong));
    }
    if (d.damage.count || d.move_damage.count || d.present_damage.count || d.cursor_dirty) {
        uint64_t px=damage_area(); c->damage_px+=px;
        for (unsigned k=0;k<d.damage.count;k++) {
            struct desk_box b=d.damage.boxes[k];
            if ((uint64_t)b.w*(uint64_t)b.h>(uint64_t)c->largest.w*(uint64_t)c->largest.h) c->largest=b;
        }
        unsigned before=fake_presents;
        wm_frame("idle minute");
        c->frames++; c->presents+=fake_presents-before;
    }
}
static void idle_minute(struct idle_counts *c)
{
    idle_reset(c); idle_wake_at=UINT64_MAX;
    for (unsigned k=0;k<600;k++) idle_turn(c);
}
static void idle_report(const char *scene, unsigned mode, const struct idle_counts *c)
{
    printf("IDLE scene=%s mode=%s turns=%u pings=%u frames=%u presents=%u damage_px=%llu largest=%dx%d "
           "status_wakes=%u saver_queries=%u power_reads=%u backlight_reads=%u session_events=%d\n",
           scene,wm_names[mode],c->turns,c->pings,c->frames,c->presents,(unsigned long long)c->damage_px,
           c->largest.w,c->largest.h,c->status_wakes,c->saver_queries,c->power_reads,c->backlight_reads,d.session_events);
}
/* fx-idlework2: the T23's session: the kernel screen policy (saver enabled,
 * 10 minutes), an APM power record and the ThinkPad NVRAM backlight
 * method (the 200 ms read before). events: /dev/session answered. */
static void session_setup(int events)
{
    memset(&idle_screen,0,sizeof(idle_screen));
    idle_screen=(struct ciuki_screen_control){.version=CIUKI_SCREEN_VERSION,.size=sizeof(idle_screen),
        .enabled=1,.timeout=600,.saver=0,.sequence=1};
    d.screen_control=idle_screen_control; d.saver_poll=0; d.saver_idle=d.now_ns;
    d.sh.backlight=(struct ciuki_backlight){.version=CIUKI_BACKLIGHT_VERSION,.size=sizeof(d.sh.backlight),
        .method=CIUKI_BACKLIGHT_THINKPAD,.flags=CIUKI_BACKLIGHT_HOTKEYS,.levels=8,.current=4};
    d.sh.power_poll_ns=d.sh.backlight_poll_ns=0;
    d.session_events=0; d.net_events=d.links_watched=events ? 1 : 0;
    if (events) {
        d.session_events=-1;
        struct ciuki_session_events e={.version=CIUKI_SESSION_VERSION,.size=sizeof(e),.screen=7,.power=3,.backlight=5};
        assert(desk_session_apply(&d,&e)==(DESK_SESSION_SCREEN|DESK_SESSION_POWER|DESK_SESSION_BACKLIGHT));
        assert(d.session_events==1 && !d.saver_poll && !d.sh.power_poll_ns && !d.sh.backlight_poll_ns);
    }
}
/* fx-idlework2: Windows 98 at idle polls nothing: the power meter follows
 * WM_POWERBROADCAST, the saver USER's own idle timer, the brightness OSD
 * the hot key's notification. With /dev/session an idle minute has no
 * status wake and no screen-policy query; before (and still without the
 * device) the saver read once a second and the T23 backlight 5 times a
 * second. A reported change is read once, on the turn poll() ended. */
static void session_scene(unsigned mode)
{
    for (int events=0;events<=1;events++) {
        wm_begin(mode,1);
        idle_clock(1795003230ull);
        d.focus=-1;
        session_setup(events);
        struct idle_counts settle; idle_reset(&settle);
        for (unsigned k=0;k<20;k++) idle_turn(&settle);
        struct idle_counts c; idle_minute(&c);
        idle_report(events ? "session-events" : "session-polled",mode,&c);
        assert(!c.pings && c.frames==1);   /* the clock's minute only */
        if (!events) {
            /* The former cadence, kept without the device. */
            assert(c.saver_queries>=59 && c.backlight_reads>=295 && c.status_wakes>=295);
            wm_end(); continue;
        }
        assert(!c.status_wakes && !c.saver_queries && c.power_reads<=1 && c.backlight_reads<=1);
        /* A program's SPI_SETSCREENSAVETIMEOUT: one query on the next turn. */
        idle_screen.timeout=300; idle_screen.sequence++;
        struct ciuki_session_events e={.version=CIUKI_SESSION_VERSION,.size=sizeof(e),.screen=8,.power=3,.backlight=5};
        assert(desk_session_apply(&d,&e)==DESK_SESSION_SCREEN && !d.saver_poll);
        struct idle_counts after; idle_reset(&after); idle_wake_at=UINT64_MAX;
        for (unsigned k=0;k<10;k++) idle_turn(&after);
        assert(after.saver_queries==1 && d.saver_poll==UINT64_MAX && d.sh.cfg.saver_seconds==300);
        /* AC unplugged (the power serial), an Fn brightness key (backlight). */
        e.power=4; assert(desk_session_apply(&d,&e)==DESK_SESSION_POWER && !d.sh.power_poll_ns);
        e.backlight=6; assert(desk_session_apply(&d,&e)==DESK_SESSION_BACKLIGHT && !d.sh.backlight_poll_ns);
        idle_reset(&after); idle_wake_at=UINT64_MAX;
        for (unsigned k=0;k<10;k++) idle_turn(&after);
        assert(after.power_reads==1 && after.backlight_reads==1 && !after.saver_queries && !after.status_wakes);
        /* The same serials again: nothing. */
        assert(!desk_session_apply(&d,&e));
        /* The open power flyout refreshes its figures once a second. */
        d.sh.power_open=1; idle_reset(&after); idle_wake_at=UINT64_MAX;
        for (unsigned k=0;k<50;k++) idle_turn(&after);
        assert(after.power_reads>=4 && after.power_reads<=6);
        d.sh.power_open=0;
        /* The saver's idle deadline is the one wake: 20 s timeout, no input. */
        idle_screen.timeout=20; idle_screen.sequence++; e.screen=9; (void)desk_session_apply(&d,&e);
        d.saver_idle=wm_clock+100000000ull;   /* the user's last input: this turn */
        idle_turn(&after); assert(!d.saver_active && d.sh.cfg.saver_seconds==20);
        d.saver_idle=d.now_ns; idle_reset(&after); idle_wake_at=UINT64_MAX;
        unsigned started=0;
        for (unsigned k=0;k<300 && !d.saver_active;k++) { idle_turn(&after); started=k+1; }
        /* One query: desk_saver_start's own inhibition check when it starts. */
        assert(d.saver_active && started>=199 && started<=201 && after.status_wakes==1 && after.saver_queries==1);
        printf("IDLE scene=saver-deadline mode=%s turns_to_start=%u status_wakes=%u\n",wm_names[mode],started,after.status_wakes);
        struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=3};
        desk_input(&d,&motion); assert(!d.saver_active);
        d.screen_control=NULL; d.sh.backlight=(struct ciuki_backlight){0}; d.session_events=d.net_events=d.links_watched=0;
        wm_end();
    }
}
static void session_setup(int events);
static void installer_scene(unsigned mode)
{
    wm_begin(mode,1);
    idle_clock(1795003230ull);   /* 30 s before a minute edge */
    d.focus=-1;
    session_setup(1);   /* fx-idlework2: the session's change readiness */
    desk_launch_origin(&d,DESK_LAUNCH_STARTUP,NULL);
    assert(!desk_task_launch(&d,"files","/mnt/d"));
    struct fake_app *welcome=last_app; app_spawned(welcome); app_create_window(welcome);
    int w=welcome->slot; assert(w>=0 && d.focus==w);
    desk_move(&d,w,8,DESK_TOPBAR+8);
    d.autoplay_fs=&wm_vfs; assert(!desk_autoplay_prepare(&d));
    d.clients[w].awaiting_frame=d.clients[w].launch_frame_pending=0;
    struct desk_autoplay *a=&d.sh.autoplay;
    a->phase=AP_READY; a->saved=-1; a->active.drive=3;
    a->active.generation=a->seen[3]=1;
    snprintf(a->content.root,sizeof(a->content.root),"/mnt/d");
    desk_autoplay_service(&d); assert(a->open);
    desk_launch_origin(&d,DESK_LAUNCH_RUN,"setup");
    int box=wm_v3_window(DESK_V3_OVERLAPPED,-1,200,200,220,90);
    assert(box>=0 && d.focus==box);
    /* The opening animation, the first frames, the prompt's three taskbar
     * highlights and the PINGs that check what was just sent. */
    struct idle_counts settle; idle_reset(&settle);
    for (unsigned k=0;k<100;k++) idle_turn(&settle);
    assert(d.focus==box);
    struct idle_counts c; idle_minute(&c);
    idle_report("installer-messagebox",mode,&c);
    /* Nothing is sent to an idle window; the only frame is the clock's minute;
     * fx-idlework2: no saver, power or backlight wake and no policy query. */
    assert(c.pings==0 && !c.status_wakes && !c.saver_queries);
    assert(c.frames==1 && c.largest.h<=DESK_TOPBAR+DESK_TASKBAR_H);
    for (int i=0;i<DESK_CLIENTS;i++) assert(!d.clients[i].unresponsive);
    /* A key for the box: its window is checked once (a PING one second
     * later), then the desktop sleeps again. */
    tap(DU_KEY_SPACE);
    struct idle_counts after; idle_minute(&after);
    idle_report("installer-after-key",mode,&after);
    assert(after.pings==1);
    wm_end();
}
static void caret_scene(unsigned mode)
{
    wm_begin(mode,1);
    idle_clock(1795003200ull+59);
    d.focus=-1;
    session_setup(1);   /* fx-idlework2 */
    int run=desk_internal_open(&d,DESK_INTERNAL_RUN);
    assert(run>=0 && d.focus==run);
    struct idle_counts settle; idle_reset(&settle);
    for (unsigned k=0;k<20;k++) idle_turn(&settle);
    struct idle_counts c; idle_minute(&c);
    idle_report("run-caret",mode,&c);
    /* The caret toggles every cursor_blink_ms (530 ms; at 100 ms turns every
     * 600 ms): about 100 small frames a minute, plus the clock's; no PING
     * (Run is the desktop's own window). */
    unsigned blink=(unsigned)d.sh.cfg.cursor_blink_ms, seen=(blink+99u)/100u*100u;   /* toggles seen at 100 ms turns */
    assert(c.pings==0 && c.frames>=60000u/seen-1 && c.frames<=60000u/blink+3 && !c.status_wakes && !c.saver_queries);
    assert(c.damage_px<=(uint64_t)c.frames*8u*64u+(uint64_t)d.width*(DESK_TOPBAR+DESK_TASKBAR_H));
    wm_end();
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    (void)wm_rows; (void)wm_fuzz; (void)report;
    (void)command_redraw; (void)covered_scenario; (void)restack_scenario; (void)internal_scenario; (void)native_topmost_scenario; (void)fuzz;
    installer_scene(WM_SOFTWARE); installer_scene(WM_CACHE);
    caret_scene(WM_SOFTWARE);
    session_scene(WM_SOFTWARE);
    puts("PASS fx-idlework idle minute: no PING to an idle window, one clock frame a minute, caret frames only for a focused edit");
    puts("PASS fx-idlework2 idle minute: no saver, power or backlight wake with /dev/session; each reported change read once; the saver's idle deadline the only wake");
    return 0;
}
