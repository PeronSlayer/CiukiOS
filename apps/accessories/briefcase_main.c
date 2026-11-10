/* SPDX-License-Identifier: MIT */
#include "briefcase.h"
#include "l10n.h"
#include "com_bridge.h"
#include "../files/backup.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
struct bc_main { struct du_window window; struct du_ui ui; struct bc_app app; };
static void quit(void *ctx) { du_window_close(&((struct bc_main *)ctx)->window); }
static void pump(void *ctx)
{
    struct bc_main *m=ctx;struct timespec ts;
    if(!clock_gettime(CLOCK_MONOTONIC,&ts) &&
       du_window_turn(&m->window,(uint64_t)ts.tv_sec*1000+(unsigned long)ts.tv_nsec/1000000)<0)m->app.cancel=1;
    if(m->window.closed)m->app.cancel=1;
}
static int bridge_checkpoint(void *ctx)
{struct bc_main *m=ctx;pump(ctx);return m->app.cancel?-ECANCELED:0;}
static int reconcile(void *ctx,const char *document,const char *a,const char *b,const char *output)
{
    const char *paths[]={document,a,b,output};
    return acc_com_worker("/System/Win32/reconcile.exe",paths,4,bridge_checkpoint,ctx);
}
static int closing(struct du_window *w,void *ctx)
{
    (void)w;struct bc_main *m=ctx;
    if(m->app.busy) { m->app.cancel=1;return 0; }return 1;
}
static int session(struct du_window *w,uint32_t flags,void *ctx)
{
    (void)flags;return closing(w,ctx) ? DU_SESSION_AGREE : DU_SESSION_VETO;
}
static void poll_case(void *ctx) { bc_poll(&((struct bc_main *)ctx)->app); }
int main(int argc,char **argv)
{
    int channel,test; const char *path;
    if (acc_args(argc,argv,"briefcase",&channel,&test,&path)) return 2;
    struct bc_main *m=calloc(1,sizeof(*m)); if (!m) return 1;
    int e=du_window_open_resizable(&m->window,&m->ui,channel,BC_W,BC_H,_("Briefcase"),440,240);
    if (e) { free(m); return 1; }
    e=bc_attach(&m->app,&m->ui,fm_native_backup_vfs());
    if (!e) {
        m->app.quit=quit; m->app.host=m;m->app.pump=pump;m->app.reconcile=reconcile;
        m->window.close_request=closing;m->window.query_end_session=session;m->window.user=m; du_window_accept_files(&m->window,1);
        du_help_topic(&m->ui,"briefcase");
        if (path) {
            char native[FM_PATH]; e=acc_native_path(path,native,sizeof(native));
            if (e>=0) e=bc_app_open(&m->app,e ? native : path,0);
            if (e) du_message(&m->ui,BC_D_INFO,_("Open Briefcase"),ciuki_strerror(-e),DU_DLG_ICON_ERROR,NULL,0,0,0);
        }
        if (test) du_window_move(&m->window,24,48);
        e=du_run(&m->window,poll_case,m);
    }
    bc_detach(&m->app); du_window_destroy(&m->window); free(m); return e<0 ? 1 : 0;
}
