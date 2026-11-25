/* SPDX-License-Identifier: MIT
 * /Programs/help: CiukiOS Help and text viewer (desktop client, protocol v2).
 * Usage: help [--channel-fd=N] [--test=help] [topic:<id> | text file]
 * A program's F1 and Help menu start it as "help topic:<program>". */
#include "help.h"
#include "../libprint/dialog.h"
#include "l10n.h"
#include "../libdeskui/job.h"
#include "../desktop/help_request.h"
#include "help_launch.h"
#include "../systools/sysreq.h"
#include <sys/wait.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
extern char **environ;
#if defined(__linux__) || defined(__APPLE__)
extern ciuki_pid_t ciuki_spawn(const char *,char *const [],char *const [],const struct ciuki_spawn_fd *,uint32_t,uint32_t) __attribute__((weak));
#else
#include <ciuki/spawn.h> /* strong reference pulls the SDK's spawn wrapper */
#endif
struct help_main {
    struct du_window window; struct du_ui ui; struct help_app app; struct du_job opening; struct cp_ui printing;
    char pending[256], working[256], path[256]; char *text; size_t length;
    struct help_location pending_back,working_back;
    int back_pending,opening_back;
    struct hf_document *document; unsigned page;
    int error; uint64_t open_revision,request_revision,opening_revision;
    uint32_t about_serial;
};
/* fx-aboutui: About CiukiOS is the desktop's one window (DESK_LAUNCH "about", no argument). */
static void open_about(void *host)
{
    struct help_main *m=host;
    if (sysreq_launch(&m->window,&m->about_serial,"about")<0)
        du_message(&m->ui,H_D_INFO,_("CiukiOS Help"),_("The About CiukiOS window could not be opened."),DU_DLG_ICON_WARNING,NULL,0,0,0);
}
/* fx-testerlogs: Help > Collect logs for CiukiOS (DESK_LAUNCH "hwreport" "--collect"). */
static void open_collect(void *host)
{
    struct help_main *m=host;
    static const char program[]="hwreport", argument[]="--collect";
    const size_t n=sizeof(program)-1, k=sizeof(argument)-1;
    struct ciuki_message msg;
    desk_message(&msg,DESK_LAUNCH,(unsigned)(12+n+4+k));
    desk_put32(msg.data+4,0x434c4f47u); desk_put32(msg.data+8,(uint32_t)n); memcpy(msg.data+12,program,n);
    desk_put32(msg.data+12+n,(uint32_t)k); memcpy(msg.data+16+n,argument,k);
    if (du_window_queue(&m->window,&msg))
        du_message(&m->ui,H_D_INFO,_("CiukiOS Help"),_("Collect logs for CiukiOS could not be opened."),DU_DLG_ICON_WARNING,NULL,0,0,0);
}
static void quit(void *host) { du_window_close(&((struct help_main *)host)->window); }
static void print_request(void *host,const char *title,const char *text,size_t length)
{
    struct help_main *m=host; cp_ui_text(&m->printing,&m->ui,title,text,length);
}
static void print_event(struct du_ui *u,const struct du_event *e,void *host)
{
    struct help_app *a=host; struct help_main *m=a->host;
    if (!cp_ui_event(&m->printing,u,e)) help_event(u,e,a);
}
static int external_open(struct help_app *app,const char *path)
{
    (void)app;
    char command[600];const char *program=NULL;
    int result=help_viewer_command(path,&program,command,sizeof(command));
    if (result<=0) return result;
    /* Older images and native host replays retain their existing Help route
     * when the installed Windows runtime is absent. */
#if defined(__linux__) || defined(__APPLE__)
    if (!ciuki_spawn) return 0;
#endif
    struct stat info;
    if (stat(program,&info)) return errno==ENOENT ? 0 : -errno;
    if (!S_ISREG(info.st_mode)) return -EINVAL;
    char *argv[]={(char *)program,command,NULL};
    return ciuki_spawn(program,argv,environ,NULL,0,CIUKI_SPAWN_NEW_GROUP)<0 ? -errno : 1;
}
static void read_help(void *arg)
{
    struct help_main *m=arg;
    if (m->opening_back && m->working_back.topic==-2) {
        const struct help_location *b=&m->working_back;
        m->error=hf_open_file(&m->document,b->path);
        if (!m->error) m->error=hf_page_images(m->document,b->page);
        if (!m->error && b->offset>m->document->pages[b->page].length) m->error=-EINVAL;
        return;
    }
    m->error=help_prepare_document(m->working,&m->document,&m->page,m->path);
    if (!m->error || !strncmp(m->working,"hlp:",4) || !strncmp(m->working,"chm:",4)) return;
    const char *ext=strrchr(m->working,'.');
    if (ext && (!strcasecmp(ext,".hlp") || !strcasecmp(ext,".chm"))) return;
    snprintf(m->path,sizeof(m->path),"%s",m->working);
    FILE *f=fopen(m->path,"rb"); m->error=f ? 0 : -errno;
    if (f) {
        m->text=malloc(HELP_FILE_MAX+2);
        if (!m->text) m->error=-ENOMEM;
        else { m->length=fread(m->text,1,HELP_FILE_MAX+1,f); if (ferror(f)) m->error=-EIO; }
        fclose(f);
    }
}
static void idle(void *arg)
{
    while (waitpid(-1,NULL,WNOHANG)>0) {} /* viewer children do not block native Help */
    struct help_main *m=arg;
    cp_ui_poll(&m->printing,&m->ui);
    if (du_job_ready(&m->opening)) {
        du_job_finish(&m->opening);
        int current=m->opening_revision==m->request_revision && m->open_revision==m->app.ta.revision;
        int r=current ? m->error : 0;
        if (!r && current) {
            if (m->opening_back==2) {
                r=help_reload_restore(&m->app,m->document,m->path,m->text,m->length,&m->working_back);
                if (!r) m->document=NULL;
            } else if (m->document) {
                r=m->opening_back ? help_back_restore(&m->app,m->document,&m->working_back) :
                    help_accept_document(&m->app,m->document,m->page,m->path,m->working);
                if (!r) m->document=NULL;
            }
            else r=m->opening_back ? help_back_text_restore(&m->app,m->path,m->text,m->length,&m->working_back) : help_open_bytes(&m->app,m->path,m->text,m->length);

        }
        if (r) du_message(&m->ui,H_D_INFO,_("CiukiOS Help"),r==-ENOSYS ? _("This help command is not supported.") : r==-ENOENT ? _("The requested help file or topic was not found.") : r==-EINVAL ? _("This help file is invalid or damaged.") : r==-EFBIG ? _("This help file is too large to display.") : ciuki_strerror(-r),DU_DLG_ICON_WARNING,NULL,0,0,0);
        hf_close(m->document); m->document=NULL; free(m->text); m->text=NULL;
    } else if (m->pending[0] && !m->opening.started && m->window.configured && !m->ui.dirty && m->ui.frame_count) {
        memcpy(m->working,m->pending,sizeof(m->working)); m->pending[0]=0;
        m->opening_back=m->back_pending; m->back_pending=0;
        m->working_back=m->pending_back;
        m->open_revision=m->app.ta.revision;
        m->opening_revision=m->request_revision;
        int r=du_job_start_ui(&m->opening,read_help,m,&m->ui);
        if (r) du_message(&m->ui,H_D_INFO,_("CiukiOS Help"),ciuki_strerror(-r),DU_DLG_ICON_WARNING,NULL,0,0,0);
    }
}
static int reopen_back(struct help_app *a,const struct help_location *b)
{
    struct help_main *m=a->host;
    m->request_revision++; m->pending_back=*b; m->back_pending=1;
    snprintf(m->pending,sizeof(m->pending),"%s",b->path); return 0;
}
static int reload_current(struct help_app *a,const struct help_location *b)
{
    int r=reopen_back(a,b);
    if (!r) ((struct help_main *)a->host)->back_pending=2;
    return r;
}
static void request(struct help_main *m,const char *argument)
{
    if (m->app.external_open) {
        int handled=m->app.external_open(&m->app,argument);
        if (handled) {
            if (handled<0) du_message(&m->ui,H_D_INFO,_("CiukiOS Help"),ciuki_strerror(-handled),DU_DLG_ICON_WARNING,NULL,0,0,0);
            return;
        }
    }
    struct desk_help_request r;
    m->request_revision++; m->back_pending=0;
    if (!desk_help_decode(argument,&r) || r.format!=1 || r.command!=8) m->app.popup_only=0;
    if (desk_help_decode(argument,&r) && ((r.format==1 && r.command==2) || (r.format==2 && r.command==18))) { du_window_close(&m->window); return; }
    if (!strncmp(argument,"topic:",6)) {
        int e=help_open_argument(&m->app,argument); m->pending[0]=0;
        if(!e)fprintf(stderr,"[help] topic pid=%u id=%s shown=1\n",(unsigned)getpid(),argument+6);
        if (e) du_message(&m->ui,H_D_INFO,_("CiukiOS Help"),_("The requested help topic was not found."),DU_DLG_ICON_WARNING,NULL,0,0,0);
        return;
    }
    int e=help_request_current(&m->app,argument);
    if (e!=-EAGAIN) {
        m->pending[0]=0;
        if (e) du_message(&m->ui,H_D_INFO,_("CiukiOS Help"),e==-ENOSYS ? _("This help command is not supported.") : _("The requested help topic was not found."),DU_DLG_ICON_WARNING,NULL,0,0,0);
        return;
    }
    snprintf(m->pending,sizeof(m->pending),"%s",argument);
}
static void message(struct du_window *w,const struct desk_packet *p,void *user)
{
    (void)w; struct help_main *m=user;
    if (p->opcode==DESK_LAUNCH && !strcmp(p->title,"help")) request(m,p->argument);
    else if (p->opcode==DESK_TASK_RESULT && p->request==DESK_LAUNCH && m->about_serial && p->serial==m->about_serial && p->result<0)
        du_message(&m->ui,H_D_INFO,_("CiukiOS Help"),_("The About CiukiOS window could not be opened."),DU_DLG_ICON_WARNING,NULL,0,0,0);
}
int main(int argc, char **argv)
{
    int channel, test; const char *path;
    if (acc_args(argc, argv, "help", &channel, &test, &path)) return 2;
    struct help_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    char title[64]; int w, h;
    acc_title(title, sizeof(title), _("CiukiOS Help"), path && strncmp(path,"topic:",6) && strncmp(path,"hlp:",4) && strncmp(path,"chm:",4) ? path : NULL);
    acc_window_size(HELP_W, HELP_H, &w, &h);
    if (test) { w = HELP_W; h = HELP_H; }
    if (du_window_open_resizable(&m->window, &m->ui, channel, w, h, title, 440, 280)) {
        fprintf(stderr, "help: desktop connection failed: %s\n", strerror(errno)); free(m); return 1;
    }
    if (help_attach(&m->app, &m->ui)) { du_window_destroy(&m->window); free(m); return 1; }
    m->app.quit = quit; m->app.host = m; m->app.reopen_back=reopen_back;
    m->app.printing=print_request; m->app.about=open_about; m->app.collect=open_collect; m->app.reload_current=reload_current; m->ui.event=print_event;
    if (!test) m->app.external_open=external_open;
    m->window.message=message; m->window.user=m;
    if (path) {
        struct desk_help_request initial;
        if (desk_help_decode(path,&initial) && initial.format==1 && initial.command==8) m->app.popup_only=1;
        request(m,path);
    }
    if (test) du_window_move(&m->window, 24, 48);
    int r = du_run(&m->window,idle,m);
    du_job_finish(&m->opening); free(m->text); hf_close(m->document);
    cp_ui_destroy(&m->printing);
    help_detach(&m->app); du_window_destroy(&m->window); free(m);
    return r < 0 ? 1 : 0;
}
