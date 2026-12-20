/* Production quit sequence with a deterministic desktop and clock. SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/model.h"
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#define GAME_QUIT_MS 30000u
#define GAME_QUIT_KEYS_MS 15000u
#define KEY_ALT_F4 "56+62"
#define DESK_AT_WINDOW_FOCUSED 1u
#define DESK_AT_HANG_DOS 2u
#define DESK_WINDOW_HIDDEN 2u
#define DESK_WINDOW_MINIMIZED 4u
#define DESK_AT_TERMINATE 16u
struct win { uint32_t id, pid, flags; const char *title; };
struct app { int closed, cleaning; unsigned family_count, list_count; uint32_t family[2]; struct win rows[5];
    unsigned want,want_op,got;int result; };
struct opened { uint32_t window, pid, launcher_window, launcher_pid; };
struct winstate { unsigned flags; };
static unsigned now, ended, confirmation, mode, refuse, focus, snapshots, marked, alt_at, task_at, enters, dialog_calls;
static char keys[128];
static unsigned reverse_order, hide_launcher, selecting;
static unsigned cleanup_calls, cleanup_marks, cleanup_refuse, cleanup_stop, older_prompt;
static unsigned with_child, child_ended, cleanup_stall, list_error;
enum { CONFIRM, DIRECT, ALT_EXIT, TASK_EXIT, DIALOG_EXIT, HANG };
static uint64_t du_now(void) { return now; }
#define MS 1u
#define DESK_LAUNCH 22u
#define DESK_SHELL_VERSION 3u
struct ciuki_message { uint8_t data[128]; };
static unsigned launch_response_delay,launch_started;
static unsigned next_serial(struct app *a) { return a->want+1; }
static int got_reply(struct app *a) { return a->got; }
static int desk_launch_message(struct ciuki_message *m,unsigned serial,const char *program,const char *argument)
{ (void)m;assert(serial && !strcmp(program,"shell-open") && !strcmp(argument,"Half-Life.lnk"));return 0; }
static int queue(struct app *a,struct ciuki_message *m)
{ (void)a;assert(m->data[0]==3);launch_started++;ended=0;return 0; }
static void pump(struct app *a,uint64_t deadline,int (*ready)(struct app *))
{
    assert(!ready(a));
    if (launch_response_delay<=deadline-now) { now+=launch_response_delay;a->got=1;a->result=41; }
    else now=(unsigned)deadline;
}
#include "../../../apps/areatest/launch.inc"
static unsigned elapsed_ms(uint64_t t) { return now - (unsigned)t; }
static void sleep_ms(struct app *a, unsigned ms) { (void)a; now += ms; }
static int game_window(struct app *a, struct opened *o) { (void)a; o->window=10; o->pid=41; return ended ? -ENOENT : 0; }
static const char *stop_reason;   /* fx-areafix item 4: the driver's stop_run */
static void stop_run(struct app *a, const char *why) { if (!stop_reason) stop_reason = why; a->closed = 1; }
static int window_state(struct app *a, uint32_t id, struct winstate *s) { (void)a; s->flags=focus && (id!=14) ? DESK_AT_WINDOW_FOCUSED : 0;return 0; }
static int family_has(struct app *a, uint32_t pid) { (void)a;return pid==41; }
static int switch_to(struct app *a, uint32_t id) { (void)a;(void)id;return 0; }
static int send_chords(struct app *a, const char *chord, unsigned *sent)
{
    (void)a;assert(strlen(keys)+strlen(chord)+2<sizeof(keys));
    if (keys[0]) strcat(keys," ");strcat(keys,chord);(*sent)++;
    if (!strcmp(chord,KEY_ALT_F4)) { alt_at=now; if (mode==ALT_EXIT) ended=1; }
    return 0;
}
static int game_keys_to(struct app *a, uint32_t id, const char *chord, unsigned *sent)
{
    /* The focused engine and the named launcher are different windows.
     * Enter must address the launcher; Esc starts from the game. */
    assert(id==(!strcmp(chord,"28") ? 12u:10u));
    if (!focus || (refuse==1 && !strcmp(chord,"1")) || (refuse==16 && !strcmp(chord,"28"))) return -EACCES;
    int e=send_chords(a,chord,sent);
    if (!strcmp(chord,"28")) { confirmation=1;if(mode==DIRECT)ended=1; }
    return e;
}
static void take_snapshot(struct app *a) { (void)a; snapshots++; }
static int family_refresh(struct app *a) { return a->cleaning && list_error ? -1 : !ended + !child_ended; }
static int at_call(struct app *a,unsigned op,uint32_t pid,unsigned b,unsigned c,unsigned timeout)
{
    assert(a->cleaning && !a->closed && op==DESK_AT_TERMINATE && (pid==41 || (with_child && pid==42)) && !b && !c && timeout==1000);
    cleanup_calls++;
    if (cleanup_refuse) return -EPERM;
    if (cleanup_stall) return 0;
    if (pid==42) { child_ended=1;return 0; }
    if (ended) return -ESRCH;
    ended=1;return 0;
}
static int end_task(struct app *a, uint32_t window, uint32_t pid)
{ (void)a;assert(window==10 && pid==41);task_at=now;if(mode==TASK_EXIT)ended=1;return 0; }
static int dialog_end_task(struct app *a,const uint32_t *pids,unsigned count,uint32_t *kind)
{
    (void)a;assert(pids[0]==41 && count==(with_child ? 2u:1u));dialog_calls++;
    if (mode!=DIALOG_EXIT || !task_at) return 0;
    *kind=1;ended=1;return 1;
}
static const char *dialog_via(uint32_t kind) { return kind==DESK_AT_HANG_DOS ? "dialog_yes" : "dialog_end_task"; }
static int windows(struct app *a)
{
    a->list_count=confirmation ? 5 : 4;
    a->rows[0]=(struct win){99,77,0,"Half-Life"}; /* unrelated process */
    struct win engine={10,41,selecting ? DESK_WINDOW_HIDDEN : 0,"Half-Life"};
    struct win launcher={12,41,hide_launcher,"Half-Life"};
    a->rows[1]=reverse_order ? launcher : engine;
    a->rows[2]=reverse_order ? engine : launcher;
    a->rows[3]=(struct win){13,41,DESK_WINDOW_HIDDEN,"Half-Life"};
    a->rows[3]=(struct win){older_prompt ? 14u:13u,41,older_prompt ? 0u:DESK_WINDOW_HIDDEN,"CD retry"};
    a->rows[4]=(struct win){11,41,0,"Quit?"};
    return ended ? 0 : (int)a->list_count;
}
#include "../../../apps/areatest/game_selection.inc"
static int in_snapshot(struct app *a,uint32_t id) { (void)a;return id!=11 && id!=14; }
static int press_enter(struct app *a,uint32_t id)
{ (void)a;assert(id==11);enters++;if(mode==CONFIRM)ended=1;return 0; }
static void mark(const char *verb,const char *id,const char *extra)
{
    if (!strcmp(verb,"quit-cleanup")) {
        assert(!strcmp(extra,"unknown_process_stop_run") ||
               !strcmp(extra,(cleanup_refuse || cleanup_stall || list_error) ? "failed_stop_run":"all_processes_exited"));cleanup_marks++;return;
    }
    assert(!strcmp(verb,"quit-fallback") && !strncmp(id,"games.hl",8) && !strcmp(extra,"player_quit_failed"));marked++;
}
#include "../../../apps/areatest/game_quit.inc"
static struct at_check check;
static int run(const char *recipe,unsigned scenario,unsigned refused,unsigned focused)
{
    now=ended=confirmation=snapshots=marked=alt_at=task_at=enters=dialog_calls=cleanup_calls=cleanup_marks=cleanup_stop=0;keys[0]=0;
    child_ended=!with_child;
    mode=scenario;refuse=refused;focus=focused;
    memset(&check,0,sizeof(check));strcpy(check.arg,recipe);strcpy(check.id,"games.hl.newgame");
    struct app a={.family_count=with_child ? 2u:1u,.family={41,42}};struct opened o={.window=10,.pid=41};
    /* The real menu title selection runs before the engine is shown.
     * Quit must preserve this identity even after enumeration reverses. */
    selecting=1; unsigned hidden=hide_launcher;hide_launcher=0;
    assert(!game_titled(&a,"Half-Life",&o) && o.window==12);
    o.launcher_window=o.window;o.launcher_pid=o.pid;
    selecting=0;hide_launcher=hidden;
    o.window=10; /* game_watch may choose the active engine while playing */
    int result=game_quit(&a,&check,&o);cleanup_stop=a.closed;return result;
}
int main(void)
{
    assert(!run("hlnew",CONFIRM,0,1));
    assert(!strcmp(keys,"1 28") && snapshots==2 && enters==1 && !marked && !alt_at && !task_at && !dialog_calls);
    assert(strstr(check.figures,"quit_via=menu_quit"));
    assert(!run("hl",CONFIRM,0,1) && !strcmp(keys,"28") && enters==1 && !marked);
    assert(!run("hlnew",DIRECT,0,1) && !enters && !marked);
    assert(run("hlnew",ALT_EXIT,0,1)==-EAGAIN && marked==1 && ended && alt_at>=15000 && !task_at);
    assert(!strcmp(keys,"1 28 56+62"));
    assert(run("hl",TASK_EXIT,0,1)==-EAGAIN && marked==1 && task_at>=30000 && ended);
    assert(run("hlnew",DIALOG_EXIT,0,1)==-EAGAIN && marked==1 && ended);
    assert(strstr(check.figures,"menu_quit,alt_f4,end_task,dialog_end_task"));
    assert(run("hlnew",TASK_EXIT,16,1)==-EAGAIN && marked==1 && alt_at==1000 && ended);
    assert(run("hlnew",TASK_EXIT,1,1)==-EAGAIN && marked==1 && !strstr(keys,"28") && ended);
    assert(run("hlnew",TASK_EXIT,0,0)==-EAGAIN && marked==1 && !keys[0] && ended);
    assert(run("hlnew",HANG,0,1)==-ETIMEDOUT && marked==1 && now==45100 && cleanup_calls==1 && cleanup_marks==1 && ended && !cleanup_stop);
    cleanup_refuse=1;
    assert(run("hlnew",HANG,0,1)==-ETIMEDOUT && cleanup_calls==1 && cleanup_stop && !ended);
    assert(strstr(check.figures,"cleanup=failed"));cleanup_refuse=0;
    assert(stop_reason && !strcmp(stop_reason,"cleanup_failed"));stop_reason=NULL;   /* fx-areafix item 4 */
    cleanup_stall=1;
    assert(run("hl",HANG,0,1)==-ETIMEDOUT && cleanup_calls==1 && cleanup_stop && !ended && now==50000);
    cleanup_stall=0;list_error=1;
    assert(run("hl",HANG,0,1)==-ETIMEDOUT && cleanup_calls==1 && cleanup_stop && ended);
    list_error=0;with_child=1;
    assert(run("hl",DIRECT,0,1)==-ETIMEDOUT && cleanup_calls==2 && ended && child_ended && !cleanup_stop);
    with_child=0;
    older_prompt=1;
    assert(!run("hl",CONFIRM,0,1) && enters==1 && !cleanup_calls);older_prompt=0;
    /* Existing games still start with Alt+F4 and keep their 30-second budget. */
    assert(!run("q3menu",ALT_EXIT,0,1) && !strcmp(keys,"56+62") && !marked);
    assert(run("worms",TASK_EXIT,0,1)==-EAGAIN && !marked && task_at==15000);
    assert(run("q3demo",HANG,0,1)==-ETIMEDOUT && !marked && now==30100 && ended && cleanup_calls==1);
    for(reverse_order=0;reverse_order<2;reverse_order++) {
        assert(!run("hlnew",CONFIRM,0,1) && !strcmp(keys,"1 28") && !marked);
        hide_launcher=DESK_WINDOW_HIDDEN;
        assert(run("hl",TASK_EXIT,0,1)==-EAGAIN && !strstr(keys,"28") && marked && ended);
        hide_launcher=DESK_WINDOW_MINIMIZED;
        assert(run("hl",TASK_EXIT,0,1)==-EAGAIN && !strstr(keys,"28") && marked && ended);
        hide_launcher=0;
    }
    struct app no_window={.family_count=1,.family={41}};
    ended=cleanup_calls=cleanup_marks=0;child_ended=1;
    game_open_cleanup(&no_window,&check,41);
    assert(ended && cleanup_calls==1 && cleanup_marks==1 && !no_window.closed);
    ended=cleanup_calls=cleanup_marks=0;
    stop_reason=NULL;game_open_cleanup(&no_window,&check,0);
    assert(!ended && !cleanup_calls && cleanup_marks==1 && no_window.closed);
    assert(stop_reason && !strcmp(stop_reason,"unknown_process"));
    /* A real launch was queued and started; its reply is late or dropped.
     * The old family deliberately belongs to another run. Never kill it,
     * and never start the next check with an unaccounted game alive. */
    for (unsigned drop=0;drop<2;drop++) {
        struct app a={.family_count=1,.family={99}};
        launch_response_delay=drop ? UINT32_MAX:16000;launch_started=cleanup_calls=cleanup_marks=0;now=0;
        int result=launch(&a,"shell-open","Half-Life.lnk");
        assert(result==-ETIMEDOUT && launch_started==1 && !ended && now==15000);
        game_launch_cleanup(&a,&check,result);
        unsigned next_checks=0;if(!a.closed)next_checks++;
        assert(a.closed && !next_checks && !cleanup_calls && cleanup_marks==1);
        a.got=1;a.result=41; /* late reply cannot reopen a stopped run */
        assert(a.closed);
    }
    puts("PASS game quit sequences: retained launcher, duplicate titles, reversed enumeration, hidden windows, windowless launch cleanup");
}
