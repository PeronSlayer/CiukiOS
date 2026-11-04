/* SPDX-License-Identifier: MIT
 * Normal main/production window turns; hold catalog I/O across input and PING. */
#include "replay_base.h"
#include "resize_transport.h"
#include "../../../apps/libdeskui/clipboard.h"
#include <assert.h>
#include <dirent.h>
#include <pthread.h>
static int startup_run(struct du_window *,void (*)(void *),void *);
#define main ciuknote_main
#define du_run startup_run
#include "../../../apps/ciuknote/main.c"
#undef du_run
#undef main
static const char *font_directory;
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static int first_frame,entered,released,finished,scenario,setup_finished;
static pthread_t ui_thread;
int __real_cn_fonts_setup(struct cn_app *,const char *,const char *);
int __wrap_cn_fonts_setup(struct cn_app *a,const char *dir,const char *settings)
{
    (void)dir;(void)settings;
    int result=__real_cn_fonts_setup(a,scenario==1 ? "/no-such-font-catalog" : font_directory,NULL);
    __atomic_store_n(&setup_finished,1,__ATOMIC_RELEASE);return result;
}
DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *name)
{
    pthread_mutex_lock(&gate);
    /* This assertion fails on the reviewed code, before entering du_run. */
    assert(first_frame && !pthread_equal(ui_thread,pthread_self()));
    entered++;pthread_cond_broadcast(&changed);
    struct timespec until;clock_gettime(CLOCK_REALTIME,&until);until.tv_sec+=5;
    while(!released)assert(pthread_cond_timedwait(&changed,&gate,&until)!=ETIMEDOUT);
    pthread_mutex_unlock(&gate);
    return __real_opendir(name);
}
/* Clipboard service is unrelated to catalog I/O; answer it locally. */
int __wrap_du_clip_available(unsigned format) { (void)format;return 0; }
static int empty_clip(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{ (void)ctx;(void)w;(void)data;*r=(struct desk_clip_wire){.sequence=1};*out=NULL;return 0; }
/* Printing and native file/recent services are inactive in this launch. */
void cp_ui_poll(struct cp_ui *p,struct du_ui *u) { (void)p;(void)u; }
void cp_ui_setup(struct cp_ui *p,struct du_ui *u) { (void)p;(void)u; }
void cp_ui_text(struct cp_ui *p,struct du_ui *u,const char *t,const char *s,size_t n)
{ (void)p;(void)u;(void)t;(void)s;(void)n; }
int cp_ui_event(struct cp_ui *p,struct du_ui *u,const struct du_event *e)
{ (void)p;(void)u;(void)e;return 0; }
void cp_ui_destroy(struct cp_ui *p) { (void)p; }
static int no_load(void *p,const char *s,char *b,size_t cap,size_t *n)
{ (void)p;(void)s;(void)b;(void)cap;(void)n;return -ENOENT; }
static const struct cn_fs fs={.load=no_load};
const struct cn_fs *cn_native_fs(void) { return &fs; }
int du_recent_add(const char *s) { (void)s;return 0; }
static void drain(unsigned *pongs,unsigned *frames)
{
    struct ciuki_message m;
    while(rt_pop(&m)) {
        if(m.data[1]==DESK_DAMAGE)(*frames)++;
        if(m.data[1]==DESK_PONG)(*pongs)++;
        for(unsigned i=0;i<m.fd_count;i++)rt_close(m.fds[i]);
    }
}
static void turn(struct note_main *m,unsigned *pongs,unsigned *frames)
{ assert(du_window_turn(&m->window,du_now())>0);drain(pongs,frames); }
static int startup_run(struct du_window *w,void (*poll_idle)(void *),void *arg)
{
    struct note_main *m=arg;assert(w==&m->window);du_clip_bind(empty_clip,NULL);
    struct ciuki_message msg;unsigned pongs=0,frames=0;
    drain(&pongs,&frames);desk_message(&msg,DESK_CONFIGURE,20);msg.data[0]=DESK_SHELL_VERSION;msg.data[2]=DESK_RESIZE_MINOR;desk_put32(msg.data+4,w->info.width);desk_put32(msg.data+8,w->info.height);desk_put32(msg.data+16,DESK_CONFIGURE_COMMITTED);rt_push(&msg);
    turn(m,&pongs,&frames);assert(m->ui.frame_count && frames);
    pthread_mutex_lock(&gate);first_frame=1;pthread_mutex_unlock(&gate);
    poll_idle(arg);
    pthread_mutex_lock(&gate);
    struct timespec until;clock_gettime(CLOCK_REALTIME,&until);until.tv_sec+=5;
    while(!entered)assert(pthread_cond_timedwait(&changed,&gate,&until)!=ETIMEDOUT);
    pthread_mutex_unlock(&gate);
    /* No wall-clock sleeps: hold I/O until ten PING/input/frame turns finish. */
    for(unsigned i=0;i<10;i++) {
        desk_message(&msg,DESK_PING,8);msg.data[0]=DESK_SHELL_VERSION;msg.data[2]=DESK_RESIZE_MINOR;desk_put32(msg.data+4,i+1);rt_push(&msg);
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1};
        du_input(&m->ui,&e);e.value=0;du_input(&m->ui,&e);
        turn(m,&pongs,&frames);poll_idle(arg);
    }
    assert(pongs==10 && frames>1 && m->app.ta.len==10);
    if(scenario==3) du_message(&m->ui,998,"Held modal","Discovery must not replace an open dialog.",0,NULL,0,0,0);
    pthread_mutex_lock(&gate);released=1;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&gate);
    /* Return with discovery pending: main must join before destroying the UI. */
    if(scenario==2) { finished=1;return 0; }
    until.tv_sec+=5;
    while(!__atomic_load_n(&setup_finished,__ATOMIC_ACQUIRE)) {
        struct timespec now;clock_gettime(CLOCK_REALTIME,&now);assert(now.tv_sec<until.tv_sec);
        struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);
    }
    for(unsigned i=0;i<10;i++) {
        poll_idle(arg);struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);
    }
    if(scenario==3) { assert(!m->app.fonts && m->ui.dialog.kind);du_dialog_close(&m->ui); }
    while(scenario!=1 && !m->app.fonts) {
        poll_idle(arg);struct timespec now;clock_gettime(CLOCK_REALTIME,&now);assert(now.tv_sec<until.tv_sec);
        struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);
    }
    assert(m->app.ta.len==10 && m->app.ta.modified);
    assert(scenario==1 ? !m->app.fonts && !m->app.ta.font.width : m->app.fonts && m->app.ta.font.width);
    for(unsigned i=0;i<8;i++) { turn(m,&pongs,&frames);poll_idle(arg); }
    assert(entered==1);finished=1;return 0;
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc==2);font_directory=argv[1];ui_thread=pthread_self();
    for(scenario=0;scenario<4;scenario++) {
        rt_reset();first_frame=entered=released=finished=setup_finished=0;
        char *args[]={"ciuknote"};assert(!ciuknote_main(1,args));
        assert(finished && !rt_surfaces() && !rt_handles() && !rt_mappings());
    }
    puts("PASS CiukNote normal startup: first frame before catalog I/O, ten input/PING/frame turns during held discovery, live document preserved, missing catalog, pending close and modal adoption");
    return 0;
}
