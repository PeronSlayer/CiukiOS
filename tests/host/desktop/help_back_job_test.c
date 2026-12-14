/* SPDX-License-Identifier: MIT
 * Real Help main/job + client PING/input/render dispatch, with only native
 * window creation/channel/surface boundaries replaced by host fixtures. */
#include "replay_base.h"
#define main help_native_main
#include "../../../apps/accessories/help_main.c"
#undef main
#include <ciuki/surface.h>
#include "../../../apps/libdeskui/clipboard.h"
#include <assert.h>
#include <time.h>
#include <unistd.h>
void du_clip_event(const struct desk_clip_wire *w) { (void)w; }
void du_clip_release(void) {}
/* client.c binds the clipboard transport and records the observed sequence (fx-explorerperf r4) */
void du_clip_bind(du_clip_transport fn, void *ctx) { (void)fn; (void)ctx; }
void du_clip_observe(uint32_t sequence) { (void)sequence; }
static const char *hlp_path,*chm_path;
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static int armed,entered,released,read_done,packet_ready;
static unsigned pongs,damages,wakes;
static struct ciuki_message incoming;
static struct du_window *host_window;
FILE *__real_fopen(const char *,const char *);
FILE *__wrap_fopen(const char *path,const char *mode)
{
    pthread_mutex_lock(&gate);
    if (armed && !strcmp(path,hlp_path)) {
        entered=1; pthread_cond_broadcast(&changed);
        struct timespec until; assert(!clock_gettime(CLOCK_REALTIME,&until)); until.tv_sec+=2;
        while (!released) { int e=pthread_cond_timedwait(&changed,&gate,&until); if (e==ETIMEDOUT) break; assert(!e); }
        read_done=1;
    }
    pthread_mutex_unlock(&gate);
    return __real_fopen(path,mode);
}
int ciuki_channel_recv(int fd,struct ciuki_message *out,uint32_t flags)
{ (void)fd; (void)flags; if (packet_ready) { *out=incoming; packet_ready=0; return 1; } errno=EAGAIN; return -1; }
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    (void)fd; (void)flags; struct desk_packet p;
    assert(desk_parse(m,1,&host_window->info,&p));
    if (p.opcode==DESK_PONG) { assert(p.serial==765); pongs++; }
    if (p.opcode==DESK_DAMAGE) damages++;
    return 0;
}
int ciuki_surface_create(uint32_t w,uint32_t h,uint32_t f) { (void)w;(void)h;(void)f; assert(!"unexpected resize"); return -1; }
int ciuki_surface_info(int fd,struct ciuki_surface_info *s) { (void)fd;(void)s; return -1; }
void *ciuki_surface_map(int fd,int p) { (void)fd;(void)p; return MAP_FAILED; }
static void wake(void *ctx) { (void)ctx; __atomic_add_fetch(&wakes,1,__ATOMIC_RELEASE); }
int __wrap_du_window_open_resizable(struct du_window *w,struct du_ui *u,int channel,int width,int height,const char *title,int minw,int minh)
{
    (void)channel;(void)title;(void)minw;(void)minh;
    uint32_t *back=calloc((size_t)width*height,4),*front=calloc((size_t)width*height,4); assert(back && front);
    *w=(struct du_window){.ui=u,.configured=1,.back=back,.pixels=front,.dpi=96,.surface=-1,.old_surface=-1};
    w->info.size=sizeof(w->info); w->info.width=width; w->info.height=height; w->info.stride=width*4;
    w->info.format=CIUKI_SURFACE_XRGB8888; w->info.allocation_bytes=((uint32_t)width*height*4+4095u)&~4095u; host_window=w;
    du_init(u,back,width,height); u->wake=wake; return 0;
}
void __wrap_du_window_destroy(struct du_window *w) { free(w->back); free(w->pixels); }
static void wait_ready(struct help_main *m)
{
    struct timespec until; assert(!clock_gettime(CLOCK_REALTIME,&until)); until.tv_sec+=5;
    while (!du_job_ready(&m->opening)) {
        struct timespec now; assert(!clock_gettime(CLOCK_REALTIME,&now)); assert(now.tv_sec<until.tv_sec);
        struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    idle(m);
}
int __wrap_du_run(struct du_window *w,void (*on_idle)(void *),void *ctx)
{
    struct help_main *m=ctx; assert(w==&m->window && on_idle==idle);
    assert(!help_open_argument(&m->app,hlp_path));
    unsigned original=m->app.external_page;
    m->app.ta.cursor=5; m->app.page_scroll=0;
    assert(!help_open_argument(&m->app,chm_path)); unsigned history=m->app.back_count;
    du_render(&m->ui); armed=1;
    struct du_event back={.type=DU_EV_ACTIVATE,.id=H_BACK}; help_event(&m->ui,&back,&m->app);
    /* Current synchronous code only returns after the read's timeout. */
    assert(!read_done && m->app.back_count==history && !strcmp(m->app.path,chm_path));
    du_render(&m->ui); idle(m);
    assert(m->opening.started);
    pthread_mutex_lock(&gate);
    struct timespec until; assert(!clock_gettime(CLOCK_REALTIME,&until)); until.tv_sec+=2;
    while (!entered) assert(!pthread_cond_timedwait(&changed,&gate,&until));
    pthread_mutex_unlock(&gate);
    assert(!du_job_ready(&m->opening));
    unsigned before=damages;
    desk_message(&incoming,DESK_PING,8); incoming.data[0]=DESK_SHELL_VERSION; incoming.data[2]=DESK_RESIZE_MINOR;
    incoming.sender_pid=1; desk_put32(incoming.data+4,765); packet_ready=1;
    du_focus(&m->ui,H_TABS);
    struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=DU_KEY_RIGHT,.value=1}; du_input(&m->ui,&key);
    assert(du_get(&m->ui,H_TABS)->active==HELP_TAB_INDEX);
    assert(du_window_turn(w,1000000)>0 && pongs==1 && damages>before && !m->ui.dirty);
    pthread_mutex_lock(&gate); assert(!read_done); released=1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&gate);
    wait_ready(m); assert(__atomic_load_n(&wakes,__ATOMIC_ACQUIRE));
    assert(!strcmp(m->app.path,hlp_path) && m->app.external_page==original && m->app.ta.cursor==5 && m->app.page_scroll==0);
    assert(m->app.back_count==history-1 && !m->opening.started);
    help_forward(&m->app); du_render(&m->ui); idle(m); assert(m->opening.started); wait_ready(m);
    assert(!strcmp(m->app.path,chm_path) && m->app.back_count==history && !m->app.forward_count);
    help_back(&m->app); du_render(&m->ui); idle(m); assert(m->opening.started); wait_ready(m);
    unsigned back_before=m->app.back_count,forward_before=m->app.forward_count;
    help_event(&m->ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=H_M_REFRESH},&m->app);
    du_render(&m->ui); idle(m); assert(m->opening.started && m->opening_back==2); wait_ready(m);
    assert(m->app.back_count==back_before && m->app.forward_count==forward_before && m->app.ta.cursor==5);
    /* A failed asynchronous reopen retains both the page and Back entry. */
    snprintf(m->app.back[m->app.back_count-1].path,sizeof(m->app.back[0].path),"/missing-help-file.hlp");
    m->app.back[m->app.back_count-1].topic=-2;
    help_event(&m->ui,&back,&m->app); du_render(&m->ui); idle(m); assert(m->opening.started); wait_ready(m);
    assert(m->ui.dialog.id==H_D_INFO && m->app.back_count==history-1 && !strcmp(m->app.path,hlp_path));
    du_dialog_close(&m->ui);
    /* A new help request supersedes a delayed Back without consuming history
     * or adopting the worker's now-stale document. */
    assert(!help_open_argument(&m->app,chm_path)); du_render(&m->ui);
    pthread_mutex_lock(&gate); entered=released=read_done=0; pthread_mutex_unlock(&gate);
    help_event(&m->ui,&back,&m->app); du_render(&m->ui); idle(m); assert(m->opening.started);
    pthread_mutex_lock(&gate);
    assert(!clock_gettime(CLOCK_REALTIME,&until)); until.tv_sec+=2;
    while (!entered) assert(!pthread_cond_timedwait(&changed,&gate,&until));
    pthread_mutex_unlock(&gate);
    request(m,"topic:help"); unsigned saved_history=m->app.back_count;
    pthread_mutex_lock(&gate); released=1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&gate);
    wait_ready(m);
    assert(m->app.topic==help_topic_find("help") && m->app.back_count==saved_history && !m->document);
    char textpath[512]; snprintf(textpath,sizeof(textpath),"%s.txt",hlp_path);
    FILE *text=__real_fopen(textpath,"wb"); assert(text); assert(fputs("changed text",text)>=0 && !fclose(text));
    assert(!help_open_bytes(&m->app,textpath,"old text",8)); m->app.ta.cursor=m->app.ta.anchor=3;
    back_before=m->app.back_count;
    help_event(&m->ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=H_M_REFRESH},&m->app);
    du_render(&m->ui); idle(m); assert(m->opening.started); wait_ready(m);
    assert(m->app.topic==-1 && m->app.ta.len==12 && !memcmp(m->app.ta.text,"changed text",12));
    assert(m->app.back_count==back_before && m->app.ta.cursor==3); assert(!remove(textpath));
    puts("PASS Y02: asynchronous cross-file Forward and archive/text Refresh reload; selection and history retained");
    puts("PASS delayed cross-file Back: live input, repaint and PONG before read completion; position/history, failed and superseded reopen");
    return 0;
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0); assert(argc==3); hlp_path=argv[1]; chm_path=argv[2];
    char *args[]={"help",NULL}; return help_native_main(1,args);
}
