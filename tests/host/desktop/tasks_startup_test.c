/* fx-taskmgr: real Task Manager main, toolkit, desktop and task protocol.
 * Only process/surface/channel syscalls and the bounded event loop are fake.
 * SPDX-License-Identifier: MIT */
#include "replay_base.h"
#include "resize_transport.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
static int tasks_test_run(struct du_window *,void (*)(void *),void *);
#define main tasks_entry
#define du_run tasks_test_run
#include "../../../apps/tasks/tasks.c"
#undef du_run
#undef main

static struct desktop desktop;
static unsigned frames, launches, terminated, ended;
static int external_live=1, child_live=1;
int ciuki_proc_list(void *buffer,uint32_t bytes)
{
    const uint32_t pids[]={1,7,42,90,96};
    const char *const names[]={"supervisor","desktop","tasks","demo","outside"};
    struct ciuki_proc_system s={.version=CIUKI_PROC_VERSION,.size=sizeof(s),.tick_hz=1000,
        .usable_pages=32000,.free_pages=24000,.total_ticks=1000,.idle_ticks=900};
    s.processes=3+child_live+external_live;
    s.records=bytes>=sizeof(s)+s.processes*sizeof(struct ciuki_proc_record) ? s.processes : 0;
    assert(bytes>=sizeof(s)); memcpy(buffer,&s,sizeof(s));
    if (!s.records) return 0;
    unsigned at=0;
    for (unsigned i=0;i<5;i++) {
        if ((pids[i]==90 && !child_live) || (pids[i]==96 && !external_live)) continue;
        struct ciuki_proc_record r={.version=CIUKI_PROC_VERSION,.size=sizeof(r),.pid=pids[i],
            .ppid=i ? 7 : 0,.pgid=pids[i]==96 ? 96 : 7,.state=CIUKI_PROC_LIVE,.threads=1,.resident_pages=16};
        strcpy(r.name,names[i]);
        memcpy((uint8_t *)buffer+sizeof(s)+at++*sizeof(r),&r,sizeof(r));
    }
    assert(at==s.records); return (int)at;
}
/* fx-sshfix M2: a kernel before the session records answers version-1 records. */
int ciuki_proc_list_sessions(void *buffer,uint32_t bytes) { return ciuki_proc_list(buffer,bytes); }
int ciuki_proc_terminate(ciuki_pid_t pid,int signo,int authority)
{
    assert(pid==96 && signo==SIGKILL && authority==4 && external_live);
    terminated++; external_live=0; return 0;
}
static int end_child(uint32_t pid,int signo)
{ assert(pid==90 && signo==SIGTERM && child_live); ended++; child_live=0; return 0; }
static int launch_again(struct desktop *d,const struct desk_program *p)
{ (void)d;(void)p; launches++; return 99; }
static void deliver(void)
{
    struct ciuki_message m;
    while (rt_pop(&m)) { frames+=m.data[1]==DESK_DAMAGE; desk_receive(&desktop,0,&m); }
    desk_flush(&desktop,0);
}
static void turn(struct du_window *w)
{
    for (unsigned i=0;i<4;i++) { deliver(); assert(du_window_turn(w,du_now())==1); }
    deliver();
}
static void activate(struct tasks_app *a,int id)
{ struct du_event e={.type=DU_EV_ACTIVATE,.id=id}; a->ui.event(&a->ui,&e,a->ui.user); }
static void tap(struct du_ui *ui,int code)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=1}; du_input(ui,&e);
    e.value=0; du_input(ui,&e);
}
static void select_pid(struct tasks_app *a,uint32_t pid)
{
    for (unsigned i=0;i<a->model.count;i++) if (a->model.processes[i].pid==pid) {
        struct du_event e={.type=DU_EV_SELECT,.id=A_PROCS,.index=(int)i};
        a->ui.event(&a->ui,&e,a->ui.user); return;
    }
    assert(0);
}
static int tasks_test_run(struct du_window *w,void (*idle)(void *),void *arg)
{
    (void)idle;(void)arg; struct tasks_app *a=w->user; assert(a && a->authority==4);
    turn(w);
    assert(desktop.clients[0].window && desktop.focus==0 && w->configured && frames);
    assert(!strcmp(desktop.clients[0].title,_("Task Manager")));
    assert(a->model.window_count==1 && a->model.windows[0].pid==42);
    assert(!strcmp(a->model.windows[0].path,"/Programs/tasks"));
    assert(tm_find(&a->model,90) && tm_find(&a->model,96));
    /* Icon publications still reach the view with process refresh paused. */
    activate(a,M_PAUSED);
    unsigned icon_timer=0;
    for (unsigned i=0;i<DU_TIMERS;i++) if (a->ui.timers[i].active) {
        assert(a->ui.timers[i].id!=T_REFRESH && a->ui.timers[i].id!=T_SAMPLE);
        icon_timer+=a->ui.timers[i].id==T_ICONS;
    }
    assert(icon_timer==1);
    du_file_icons_invalidate();
    unsigned published=du_file_icons_generation();
    struct du_event icon_tick={.type=DU_EV_TICK,.id=T_ICONS};
    a->ui.event(&a->ui,&icon_tick,a->ui.user);
    assert(a->icon_generation>=published);
    activate(a,M_NORMAL);
    /* User-facing menu/Run launch admission, including restoring a minimized window. */
    desk_minimize(&desktop,0); assert(desktop.clients[0].minimized);
    assert(desk_task_launch(&desktop,"tasks",NULL)==42 && !launches);
    assert(!desktop.clients[0].minimized && desktop.focus==0); turn(w);
    desk_minimize(&desktop,0);
    const char *args[]={"--test=tasks"};
    assert(desk_task_launch_args(&desktop,"/Programs/tasks",args,1)==42 && !launches && !desktop.clients[0].minimized);
    /* Dynamic native captions use the same Unicode rules as creation. */
    assert(!du_window_set_title(w,"Task Manager – attività")); turn(w);
    assert(!strcmp(desktop.clients[0].title,"Task Manager – attività"));
    assert(du_window_set_title(w,"\xc0\xaf")==-1 && errno==EINVAL); turn(w);
    /* End Process confirms, then uses the launch-delegated authority outside
     * the desktop group; the other task remains listed. */
    tv_page(&a->view,TV_PROCESSES); select_pid(a,96); activate(a,A_END_PROCESS);
    assert(a->ui.dialog.kind && a->pending_pid==96);
    tap(&a->ui,DU_KEY_LEFT); tap(&a->ui,DU_KEY_ENTER); turn(w);
    assert(terminated==1 && !tm_find(&a->model,96) && tm_find(&a->model,90));
    select_pid(a,90); activate(a,A_END_PROCESS);
    tap(&a->ui,DU_KEY_LEFT); tap(&a->ui,DU_KEY_ENTER); turn(w);
    assert(ended==1 && !child_live);
    /* An internal About window exercises Applications > End Task through
     * the actual WINDOW_INFO/END_TASK/TASK_RESULT exchange. */
    int about=desk_internal_open(&desktop,DESK_INTERNAL_ABOUT); assert(about>=0);
    uint32_t about_id=desktop.clients[about].window_id;
    activate(a,M_REFRESH); turn(w); tv_page(&a->view,TV_APPS);
    assert(a->model.window_count==2);
    a->view.selected_window=about_id; tv_update(&a->view,&a->model);
    activate(a,A_END_TASK); turn(w); assert(!desktop.clients[about].window);
    activate(a,M_REFRESH); turn(w); assert(a->model.window_count==1 && !a->end_serial);
    assert(tm_find(&a->model,7) && tm_find(&a->model,42));
    /* Close through normal protocol and release every replay mapping/handle. */
    du_window_close(w); assert(!du_window_turn(w,du_now())); deliver();
    return 0;
}
int main(int argc,char **argv)
{
    assert(argc==2 && !desk_theme_use(argv[1]));
    rt_reset(); desk_init(&desktop,&rt_ops,800,600); desk_shell_enable(&desktop);
    desktop.self_pid=7; desktop.now_ns=du_now(); desktop.terminate=end_child;
    desktop.launch=launch_again; desktop.program_count=1;
    strcpy(desktop.programs[0].name,"tasks"); strcpy(desktop.programs[0].path,"/Programs/tasks");
    assert(desk_add_client(&desktop,3)==0); desktop.clients[0].taskman=1;
    strcpy(desktop.clients[0].application,"tasks"); desktop.children[0].pid=90;
    strcpy(desktop.clients[0].application_path,"/Programs/tasks");
    char *args[]={"tasks","--channel-fd=3","--authority-fd=4",NULL};
    assert(!tasks_entry(3,args));
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&desktop,i);
    desk_render_release(&desktop);
    assert(!rt_surfaces() && !rt_mappings() && !rt_handles()); rt_reset();
    puts("PASS fx-taskmgr real main: first frame, process/window lists, repeat focus, UTF-8 caption, confirmed End Process, Applications End Task, cleanup");
    return 0;
}
