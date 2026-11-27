/* SPDX-License-Identifier: MIT */
#include "terminal.h"
#include "l10n.h"
#include "../desktop/profile.h" /* sec-user-04: My Documents is per user */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
struct native_terminal {
    struct terminal app; struct du_ui ui; struct du_window window;
    uint32_t serial;
    struct { uint32_t serial, opcode; } pending[16];
    uint64_t next_pump;
    /* fx-bc-dospipe: the one DOS_PIPE request (0 none, 1 sent, 2 running, 3 ended). */
    struct { uint32_t serial, pid; int state, status; } dos;
};
static int send(struct native_terminal *x,struct ciuki_message *m)
{
    unsigned i; for(i=0;i<16 && x->pending[i].serial;i++) {} if(i==16)return -EAGAIN;
    if(!++x->serial)++x->serial; desk_put32(m->data+4,x->serial);
    if(du_window_queue(&x->window,m))return -errno;
    x->pending[i].serial=x->serial; x->pending[i].opcode=m->data[1]; return 0;
}
static int volume(void *ctx,uint32_t l,uint32_t r,uint32_t mute)
{
    struct ciuki_message m; desk_message(&m,DESK_MIXER_SET,20);
    desk_put32(m.data+8,l); desk_put32(m.data+12,r); desk_put32(m.data+16,mute); return send(ctx,&m);
}
static int launch(void *ctx,const char *name,const char *path)
{
    unsigned n=(unsigned)strlen(name),a=path ? (unsigned)strlen(path) : 0;
    if(n>DESK_TITLE_MAX || a>DESK_ARG_MAX)return -ENAMETOOLONG;
    struct ciuki_message m; desk_message(&m,DESK_LAUNCH,12+n+(a ? 4+a : 0)); desk_put32(m.data+8,n); memcpy(m.data+12,name,n);
    if(a) { desk_put32(m.data+12+n,a); memcpy(m.data+16+n,path,a); } return send(ctx,&m);
}
/* fx-bc-dospipe (AX-17): DOS_PIPE with the three descriptors; the desktop
 * answers DOS_PIPE (pid or -errno), then DOS_PIPE_EXIT (status). */
static int dos_run(void *ctx,const int fds[3],const char *program,const char *arguments,const char *directory)
{
    struct native_terminal *x=ctx; size_t a=strlen(program),b=strlen(arguments),c=strlen(directory);
    if(x->dos.state)return -EBUSY;
    if(!a || a>DESK_ARG_MAX || b>DESK_DOS_PIPE_ARGS || c>DESK_DOS_PIPE_DIRECTORY || 24+a+b+c>256)return -ENAMETOOLONG;
    struct ciuki_message m; desk_message(&m,DESK_DOS_PIPE,(unsigned)(24+a+b+c));
    desk_put32(m.data+12,(uint32_t)a); desk_put32(m.data+16,(uint32_t)b); desk_put32(m.data+20,(uint32_t)c);
    memcpy(m.data+24,program,a); memcpy(m.data+24+a,arguments,b); memcpy(m.data+24+a+b,directory,c);
    m.fd_count=3; for(unsigned i=0;i<3;i++)m.fds[i]=fds[i];
    int e=send(x,&m); if(e)return e;
    x->dos.serial=x->serial; x->dos.pid=0; x->dos.state=1; x->dos.status=0;
    du_window_turn(&x->window,du_now());   /* flush now: the caller closes its ends once started */
    return (int)x->dos.serial;
}
static int dos_poll(void *ctx,int token,int *started,uint32_t *pid,int *status)
{
    struct native_terminal *x=ctx;
    if(!x->dos.state || (int)x->dos.serial!=token)return -ESRCH;
    *started=x->dos.state==2 || (x->dos.state==3 && x->dos.pid); *pid=x->dos.pid;
    if(x->dos.state==3) { *status=x->dos.status; x->dos.state=0; return 1; }
    if(x->app.quit) { x->dos.state=0; return -EPIPE; }   /* the window is gone; the desktop ends the DOS Box */
    return 0;
}
static int kill(void *ctx,uint32_t pid)
{ struct ciuki_message m; desk_message(&m,DESK_END_TASK,16); desk_put32(m.data+12,pid); return send(ctx,&m); }
static int power(void *ctx,unsigned action)
{ struct ciuki_message m; desk_message(&m,DESK_TERMINAL_POWER,12); desk_put32(m.data+8,action); return send(ctx,&m); }
static void quit(void *ctx) { struct native_terminal *x=ctx; x->app.quit=1; x->app.interrupted=1; du_window_close(&x->window); }
static int close_request(struct du_window *w,void *ctx) { (void)w; quit(ctx); return 1; }
/* G3: agree without interrupting the running command; END_SESSION(1) closes. */
static int query_end_session(struct du_window *w,uint32_t flags,void *ctx) { (void)w; (void)flags; (void)ctx; return DU_SESSION_AGREE; }
static void pump(void *ctx)
{
    struct native_terminal *x=ctx; uint64_t tick=du_now(); if(tick<x->next_pump)return; x->next_pump=tick+10000000ull;
    if(du_window_turn(&x->window,tick)<=0) { x->app.quit=1; x->app.interrupted=1; }
}
static void message(struct du_window *w,const struct desk_packet *p,void *ctx)
{
    (void)w; struct native_terminal *x=ctx;
    if(p->opcode!=DESK_TASK_RESULT)return;
    if(x->dos.state && p->serial==x->dos.serial && (p->request==DESK_DOS_PIPE || p->request==DESK_DOS_PIPE_EXIT)) {
        if(p->request==DESK_DOS_PIPE) {
            for(unsigned i=0;i<16;i++)if(x->pending[i].serial==p->serial && x->pending[i].opcode==DESK_DOS_PIPE)x->pending[i].serial=0;
            if(p->result>0) { x->dos.pid=(uint32_t)p->result; x->dos.state=2; }
            else { x->dos.status=p->result ? p->result : -EIO; x->dos.state=3; }
        } else if(x->dos.state==2) { x->dos.status=p->result; x->dos.state=3; }
        return;
    }
    for(unsigned i=0;i<16;i++)if(x->pending[i].serial==p->serial && x->pending[i].opcode==p->request) {
        x->pending[i].serial=0;
        char *capture=x->app.capture; x->app.capture=NULL; /* desktop replies are independent grid output */
        if(p->result<0)term_printf(&x->app,_("Desktop: %s (error %d)\n"),term_strerror(-p->result),-p->result);
        else if(p->request==DESK_LAUNCH)term_printf(&x->app,_("Started PID %d.\n"),p->result);
        else term_write(&x->app,_("Desktop request accepted.\n")); x->app.capture=capture; return;
    }
}
int main(int argc,char **argv)
{
    int channel=3; const char *script=NULL;
    /* fx-areafix1 (LIFE): "--run=<program> [arguments...]" is the console
     * window of a console program started from the Start menu, Run or the
     * shell (the desktop's task_launch): the program runs at once with this
     * window as its standard input and output, as Windows 98 starts a console
     * program in a console window.
     * fx-areafix-life2: the window closes when the program ends, as Windows
     * 98's console window and an MS-DOS window with "Close on exit"; with
     * --keep-open (the shortcut's Close on exit off, or the program's own
     * default, apps/desktop/console_program.h) it stays, titled
     * "Finished - <program>" like Windows 98's MS-DOS window, at the
     * Terminal prompt. --keep-directory: the launch named a working
     * directory (a shortcut's Start in); otherwise the user's home. */
    char *run[TERM_ARGS]; int run_count=0, keep_open=0, keep_directory=0;
    for(int i=1;i<argc;i++) {
        if(!strncmp(argv[i],"--channel-fd=",13)) { char *end; long fd=strtol(argv[i]+13,&end,10); if(!argv[i][13] || *end || fd<3 || fd>=CIUKI_OPEN_MAX)return 2; channel=(int)fd; }
        else if(!strcmp(argv[i],"--keep-open") && !run_count) keep_open=1;
        else if(!strcmp(argv[i],"--keep-directory") && !run_count) keep_directory=1;
        else if(!strncmp(argv[i],"--run=",6)) {
            if(script || run_count || !argv[i][6] || strchr(argv[i]+6,'/'))return 2;
            run[run_count++]=argv[i]+6;
            while(++i<argc && run_count<TERM_ARGS-1)run[run_count++]=argv[i];
            if(i<argc)return 2;
        }
        else if(script || run_count || argv[i][0]=='-')return 2; else script=argv[i];
    }
    run[run_count]=NULL;
    if((keep_open || keep_directory) && !run_count)return 2;
    struct native_terminal *x=calloc(1,sizeof(*x)); if(!x)return 1;
    if(du_window_open_resizable(&x->window,&x->ui,channel,TERM_WIDTH,TERM_HEIGHT,_("Terminal"),304,168)) { free(x); return 1; }
    du_help_topic(&x->ui, "terminal"); /* G15 */
    /* fx-sshcmd: the window-independent providers are shared with cmd (providers.c);
     * the window adds the desktop requests (volume, launch, End Task, power, DOS Box). */
    struct term_host h={.ctx=x,.volume=volume,.launch=launch,.kill=kill,.power=power,.pump=pump,.quit=quit,
        .dos_run=dos_run,.dos_poll=dos_poll};
    term_native_providers(&h);
    if(term_attach(&x->app,&x->ui,&h)) { du_window_destroy(&x->window); free(x); return 1; }
    x->window.user=x; x->window.message=message; x->window.close_request=close_request;
    x->window.query_end_session=query_end_session;
    if(!keep_directory && chdir(profile_home()))term_printf(&x->app,_("Working directory: %s\n"),term_strerror(errno));
    if(script) { x->app.busy=1; int r=term_lua(&x->app,script,0,NULL); x->app.busy=0; if(r)term_printf(&x->app,_("Lua: %s\n"),term_strerror(-r)); }
    if(run_count) {
        (void)du_window_set_title(&x->window,run[0]);
        x->app.busy=1; x->app.interrupted=0;
        int r=term_run_command(&x->app,run_count,run);
        x->app.busy=0;
        if(r<0 && r!=-EINTR && !x->app.quit)term_printf(&x->app,_("%s: %s (error %d)\n"),run[0],term_strerror(-r),-r);
        /* A program that could not start keeps its message on screen. */
        if(!keep_open && (r>=0 || r==-EINTR || x->app.quit)) {
            term_detach(&x->app); du_window_destroy(&x->window); free(x); return 0;
        }
        if(!x->app.quit) { char finished[96]; snprintf(finished,sizeof(finished),_("Finished - %s"),run[0]); (void)du_window_set_title(&x->window,finished); }
    }
    int r=du_run(&x->window,NULL,NULL); term_detach(&x->app); du_window_destroy(&x->window); free(x); return r<0 ? 1 : 0;
}
