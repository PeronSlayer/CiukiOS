/* /Programs/diskmgmt. Worker results are adopted only after joining.
 * SPDX-License-Identifier: MIT */
#include "diskmgmt.h"
#include "../accessories/acc.h"
#include "../control/job.h"
#include <ciuki/security.h>
#include <ciuki/media.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "l10n.h"
struct app {
    struct du_window window;
    struct du_ui ui;
    struct dm_app view;
    struct cp_job job;
    struct dm_request request;
    struct dm_snapshot result;
    int error, restart, close_pending;
    char letter;
    struct dm_resize_answer resize; /* fx-diskresize */
};
static int administrator(void)
{
    struct ciuki_credential c; memset(&c,0,sizeof(c));
    if(ciuki_security_self(&c))return 0;
    for(unsigned i=0;i<c.group_count && i<8;i++) if(c.groups[i]==CIUKI_GID_ADMINISTRATORS)return 1;
    return c.uid==CIUKI_UID_SYSTEM && !c.session_id;
}
static int space(char letter,uint64_t *bytes)
{
    struct ciuki_media_space s={.version=CIUKI_MEDIA_VERSION,.size=sizeof(s),.drive=(unsigned)(letter-'A')};
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC); if(fd<0)return -errno;
    int e=ciuki_devctl(fd,MEDIA_GET_SPACE,&s,sizeof(s)) ? -errno : 0; close(fd);
    if(!e && (s.flags&CIUKI_MEDIA_SPACE_COUNTING)) e=-EAGAIN;
    if(!e) *bytes=(uint64_t)s.free_clusters*s.cluster_bytes; return e;
}
static void work(void *ctx)
{
    struct app *a=ctx;a->letter=0;a->restart=0;a->error=0;
    memset(&a->resize,0,sizeof(a->resize));
    if(a->request.op==DM_RESIZE || a->request.op==DM_RESIZE_QUERY)
        a->error=dm_execute_resize(&a->request,administrator(),&a->resize,&a->restart);
    else if(a->request.op!=DM_REFRESH) a->error=dm_execute(&a->request,administrator(),&a->letter,&a->restart);
    int collect=dm_collect(&a->result,space); if(!a->error)a->error=collect;
    a->result.resize=a->resize;
}
static void notify(void *ctx) { du_wake(&((struct app *)ctx)->ui); }
static int begin(void *ctx,const struct dm_request *r)
{
    struct app *a=ctx;a->request=*r;
    return cp_job_start(&a->job,work,a,notify,a);
}
static int collect_result(void *ctx,struct dm_snapshot *s,int *error,char *letter,int *restart)
{
    struct app *a=ctx;if(!cp_job_ready(&a->job))return 0;
    cp_job_finish(&a->job);*s=a->result;*error=a->error;*letter=a->letter;*restart=a->restart;return 1;
}
static void service(struct du_ui *u,void *ctx)
{
    (void)u;struct dm_app *view=ctx;struct app *a=view->host.ctx;dmv_poll(view);
    if(a->close_pending && !a->view.busy)du_window_close(&a->window);
}
static int closing(struct du_window *w,void *ctx)
{
    (void)w;struct app *a=ctx;
    if(a->view.busy) { a->close_pending=1;return 0; }return 1;
}
int main(int argc,char **argv)
{
    int channel,test;const char *path;
    if(acc_args(argc,argv,"diskmgmt",&channel,&test,&path) || test || path)return 2;
    struct app *a=calloc(1,sizeof(*a));if(!a)return 1;
    if(du_window_open(&a->window,&a->ui,channel,DM_WIDTH,DM_HEIGHT,_("Disk Management"))) { free(a);return 1; }
    a->window.user=a;a->window.close_request=closing;
    a->ui.service=service;
    struct dm_host host={.ctx=a,.administrator=administrator(),.begin=begin,.poll=collect_result};
    dmv_init(&a->view,&a->ui,&host);
    int e=du_run(&a->window,NULL,NULL);
    cp_job_finish(&a->job);du_window_destroy(&a->window);free(a);return e<0 ? 1 : 0;
}
