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

struct idle_counts { unsigned pings, frames, presents, turns; uint64_t damage_px; struct desk_box largest; };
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
static void idle_turn(struct idle_counts *c)
{
    wm_clock+=100000000ull; d.now_ns=wm_clock; c->turns++;
    /* desktop.c: the realtime second is read once a turn; the shell damages
     * the clock when its text changes (desk_shell_clock_damage). */
    uint64_t previous=d.realtime_second+(uint64_t)(int64_t)d.local_offset;
    uint64_t second=rt_base+(wm_clock-rt_clock0)/1000000000ull;
    if (second!=d.realtime_second) { d.realtime_second=second; desk_shell_clock_damage(&d,previous); }
    desk_heartbeat(&d,d.now_ns);
    desk_shell_tick(&d); desk_links_refresh(&d); desk_access_tick(&d);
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
    idle_reset(c);
    for (unsigned k=0;k<600;k++) idle_turn(c);
}
static void idle_report(const char *scene, unsigned mode, const struct idle_counts *c)
{
    printf("IDLE scene=%s mode=%s turns=%u pings=%u frames=%u presents=%u damage_px=%llu largest=%dx%d\n",
           scene,wm_names[mode],c->turns,c->pings,c->frames,c->presents,(unsigned long long)c->damage_px,
           c->largest.w,c->largest.h);
}
static void installer_scene(unsigned mode)
{
    wm_begin(mode,1);
    idle_clock(1795003230ull);   /* 30 s before a minute edge */
    d.focus=-1;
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
    /* Nothing is sent to an idle window; the only frame is the clock's minute. */
    assert(c.pings==0);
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
    assert(c.pings==0 && c.frames>=60000u/seen-1 && c.frames<=60000u/blink+3);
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
    puts("PASS fx-idlework idle minute: no PING to an idle window, one clock frame a minute, caret frames only for a focused edit");
    return 0;
}
