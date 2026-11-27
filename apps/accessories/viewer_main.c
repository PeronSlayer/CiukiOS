/* SPDX-License-Identifier: MIT
 * /Programs/viewer: the CiukiOS Image Viewer (desktop client, protocol v2).
 * Usage: viewer [--channel-fd=N] [--test=viewer] [path] */
#include "viewer.h"
#include "l10n.h"
#include "../libprint/dialog.h"
#include "wallpaper.h"
#include "com_bridge.h"
#include "../desktop/profile.h"
#include "../desktop/personal_dir.h"
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
struct viewer_main { struct du_window window; struct du_ui ui; struct viewer_app app; struct cp_ui printing; const char *path; struct scan_socket scanner; };
static int scan_checkpoint(void *ctx)
{
    struct viewer_main *m=ctx;struct timespec t;
    if(!clock_gettime(CLOCK_MONOTONIC,&t)&&du_window_turn(&m->window,(uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000)<0)m->app.scan_cancel=1;
    if(m->window.closed)m->app.scan_cancel=1;
    return m->app.scan_cancel?-ECANCELED:0;
}
/* The selected TWAIN source file: the user's own (<personal directory>/
 * imaging-twain-source), else for reading the machine copy an earlier
 * release wrote; the machine file only for a profile-less process. */
static const char *twain_source(char *out,size_t cap,int reading)
{
    static const char machine[]=DESK_MACHINE_SETTINGS_DIR "/imaging-twain-source";
    if(!desk_personal_path(out,cap,"imaging-twain-source"))return machine;
    struct stat st;
    if(reading && stat(out,&st) && !stat(machine,&st) && S_ISREG(st.st_mode))return machine;
    return out;
}
static int twain_worker(struct viewer_main *m,int selecting,uint8_t **data,size_t *bytes)
{
    /* fx-settings-save-2: the selected source is the user's choice and the
     * scan's work folder is the user's temporary folder (TMPDIR, the profile's
     * Local Settings\Temp, profile.h); a standard user may not write either
     * machine folder (/system/settings, /WINDOWS/TEMP). */
    char own[320];const char *source=twain_source(own,sizeof(own),0);
    char folder[256],temporary[288];int e=-EEXIST;
    const char *temp=profile_root_path()?profile_temp():"/WINDOWS/TEMP";
    for(unsigned i=0;i<100;i++) {
        snprintf(folder,sizeof(folder),"%s/imaging-twain-%u-%u",temp,(unsigned)getpid(),i);
        if(!mkdir(folder,0700)){e=0;break;}if(errno!=EEXIST)return -errno;
    }
    if(e)return e;snprintf(temporary,sizeof(temporary),"%s/result",folder);
    if(!selecting)source=twain_source(own,sizeof(own),1);
    const char *args[]={selecting?"select":"acquire",selecting?temporary:source,temporary};
    e=acc_com_run("/System/Win32/twainscan.exe",args,3,6|ACC_COM_INTERACTIVE,scan_checkpoint,m);
    if(!e&&selecting){if(rename(temporary,source))e=-errno;}
    else if(!e) {
        FILE *f=fopen(temporary,"rb");if(!f)e=-errno;
        else {
            if(fseek(f,0,SEEK_END))e=-EIO;long length=e?-1:ftell(f);
            if(!e&&(length<=0||(unsigned long)length>VIEWER_MAX_FILE))e=-EFBIG;
            if(!e&&fseek(f,0,SEEK_SET))e=-EIO;
            if(!e){*data=malloc((size_t)length);if(!*data)e=-ENOMEM;}
            if(!e&&fread(*data,1,(size_t)length,f)!=(size_t)length)e=-EIO;
            if(!e)*bytes=(size_t)length;if(fclose(f)&&!e)e=-EIO;
            if(e){free(*data);*data=NULL;*bytes=0;}
        }
    }
    (void)unlink(temporary);(void)rmdir(folder);return e;
}
static int twain_select(void *ctx){return twain_worker(ctx,1,NULL,NULL);}
static int twain_acquire(void *ctx,uint8_t **data,size_t *bytes){*data=NULL;*bytes=0;return twain_worker(ctx,0,data,bytes);}
static void print_request(void *arg,int setup)
{
    struct viewer_main *m=arg;
    if (setup) cp_ui_setup(&m->printing,&m->ui);
    else {
        void *snapshot=viewer_print_snapshot(&m->app);
        if(!snapshot)du_message(&m->ui,V_D_INFO,_("Printing"),ciuki_strerror(errno),DU_DLG_ICON_WARNING,NULL,0,0,0);
        else cp_ui_document(&m->printing,&m->ui,acc_basename(m->app.path),snapshot,viewer_print_render,viewer_print_release);
    }
}
static void print_event(struct du_ui *u,const struct du_event *e,void *arg)
{
    struct viewer_app *a=arg;struct viewer_main *m=a->host;
    if (!cp_ui_event(&m->printing,u,e)) viewer_event(u,e,a);
}
static void quit(void *host) { du_window_close(&((struct viewer_main *)host)->window); }
static int closing(struct du_window *w,void *ctx) { (void)w;struct viewer_main *m=ctx;if(m->app.scanning)return viewer_close(&m->app);m->app.pending_exit=1;return viewer_close(&m->app); }
static int session(struct du_window *w,uint32_t flags,void *ctx)
{ (void)flags;return closing(w,ctx)?DU_SESSION_AGREE:DU_SESSION_VETO; }
static int wallpaper(void *host, const char *path, int mode)
{ return acc_wallpaper_apply(&((struct viewer_main *)host)->window, path, mode == 1 ? ACC_WALL_TILE : mode == 2 ? ACC_WALL_STRETCH : ACC_WALL_CENTER); }
static void idle(void *arg)
{
    struct viewer_main *m=arg;
    cp_ui_poll(&m->printing,&m->ui);
    viewer_poll(&m->app);
    if (m->path && m->window.configured && !m->ui.dirty && m->ui.frame_count) {
        viewer_open(&m->app,m->path); m->path=NULL;
    }
}
int main(int argc, char **argv)
{
    int channel, test; const char *path;
    if (acc_args(argc, argv, "viewer", &channel, &test, &path)) return 2;
    struct viewer_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    char title[64]; int w, h;
    acc_title(title, sizeof(title), _("Image Viewer"), path);
    acc_window_size(VIEWER_W, VIEWER_H, &w, &h);
    if (test) { w = VIEWER_W; h = VIEWER_H; }
    if (du_window_open_resizable(&m->window, &m->ui, channel, w, h, title, 320, 240)) {
        fprintf(stderr, "viewer: desktop connection failed: %s\n", strerror(errno)); free(m); return 1;
    }
    du_help_topic(&m->ui, "viewer");   /* G15: F1 opens this program's Help topic */
    viewer_attach(&m->app, &m->ui, viewer_native_fs());
    m->scanner.checkpoint=scan_checkpoint;m->scanner.ctx=m;scan_socket_io(&m->scanner,&m->app.scan_io);
    m->window.close_request=closing;m->window.query_end_session=session;m->window.user=m;
    m->app.quit = quit; m->app.host = m;
    m->app.twain_select=twain_select;m->app.twain_acquire=twain_acquire;
    struct stat selected_source;
    char twain_own[320];
    if(!stat(twain_source(twain_own,sizeof(twain_own),1),&selected_source)&&S_ISREG(selected_source.st_mode))strcpy(m->app.source_url,"twain:");
    m->app.printing=print_request;m->ui.event=print_event;
    m->app.quit = quit; m->app.host = m; m->app.wallpaper = wallpaper;
    m->app.asynchronous=1; m->path=path;
    du_window_accept_files(&m->window, 1);   /* fx-19: DragAcceptFiles */
    if (test) du_window_move(&m->window, 24, 48);
    int r = du_run(&m->window, idle, m);
    cp_ui_destroy(&m->printing);viewer_detach(&m->app); du_window_destroy(&m->window); free(m);
    return r < 0 ? 1 : 0;
}
