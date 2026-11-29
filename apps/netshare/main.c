/* SPDX-License-Identifier: MIT */
#include "ui.h"
#include "../accessories/acc.h"
#include "../desktop/protocol.h"
#include <ciuki/channel.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "l10n.h"
struct app { struct du_window window;struct du_ui ui;struct ns_ui state;uint32_t serial; };
static int open_computer(void *v,const char *unc)
{
    struct app *a=v;struct ciuki_message m;size_t n=strlen(unc);desk_message(&m,DESK_LAUNCH,(unsigned)(21+n));
    desk_put32(m.data+4,++a->serial);desk_put32(m.data+8,5);memcpy(m.data+12,"files",5);desk_put32(m.data+17,(uint32_t)n);memcpy(m.data+21,unc,n);return du_window_queue(&a->window,&m);
}
int main(int argc,char **argv)
{
    /* fx-upd12xfails round 2: the kernel posts SIGPIPE before EPIPE to a sender
     * whose peer has gone (src/kernel/proc/channel.c, sockets.c), and its default
     * action ends the process. A service treats a vanished client as an error
     * of that exchange, as wineserver and Dropbear do (signal(SIGPIPE,SIG_IGN)
     * first in main / commonsetup): ignored before anything else runs.
     * If the ignore itself fails (never observed), the service logs it and
     * continues: owner policy, round 3 of fx-upd12xfails, one for every service. */
    if (signal(SIGPIPE,SIG_IGN)==SIG_ERR) fprintf(stderr,"[netshare] start-failed stage=sigpipe\n");
    if (argc==2 && !strcmp(argv[1],"--serve")) return ns_daemon(NS_CONFIG);
    int channel=3,test=0;const char *path=NULL;
    if (acc_args(argc,argv,"netshare",&channel,&test,&path)) return 2;
    struct app *a=calloc(1,sizeof(*a));if (!a) return 1;
    if (path && !strncmp(path,"folder:",7)) { if (strlen(path+7)>=NS_PATH || path[7]!='/') { free(a);return 2; }strcpy(a->state.initial,path+7); }
    else if (path && !strcmp(path,"browse:")) a->state.page=2;
    else if (path) { free(a);return 2; }
    if (du_window_open(&a->window,&a->ui,channel,640,500,_("Network Neighborhood and Sharing"))) { free(a);return 1; }
    du_help_topic(&a->ui,"network");a->state.open=open_computer;a->state.host=a;ns_ui_setup(&a->state,&a->ui,NS_CONFIG,ns_cache_path());
    int result=du_run(&a->window,ns_ui_idle,&a->state);ns_ui_destroy(&a->state);du_window_destroy(&a->window);free(a);return result<0 ? 1 : 0;
}
