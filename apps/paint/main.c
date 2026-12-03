/* SPDX-License-Identifier: MIT
 * /Programs/paint [--channel-fd=N] [--test=paint] [BMP/PNG path]. */
#include "paint.h"
#include "l10n.h"
#include "../accessories/acc.h"
#include "../libprint/dialog.h"
#include "../accessories/wallpaper.h"
#include "../accessories/send.h"
#include "../desktop/profile.h"
#include "../desktop/personal_dir.h"
#include "../desktop/personal_adopt.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct paint_main { struct du_window window; struct du_ui ui; struct cp_ui printing; void (*event)(struct du_ui *,const struct du_event *,void *); const char *path; char wallpaper_dir[192], send_dir[192]; struct cp_page default_page; int default_loaded; };
static void print_request(void *arg,int setup)
{
    struct paint_main *m=arg;
    if (setup) { cp_ui_setup(&m->printing,&m->ui);return; }
    struct paint_state s;paint_snapshot(&s);
    size_t count=(size_t)s.width*s.height;
    uint32_t *pixels=malloc(count*sizeof(*pixels));
    if (!pixels) { du_message(&m->ui,999,_("Print"),_("Not enough memory to print."),DU_DLG_ICON_ERROR,NULL,0,0,0);return; }
    for (int y=0;y<s.height;y++) for (int x=0;x<s.width;x++) pixels[(size_t)y*s.width+x]=paint_pixel(x,y);
    cp_ui_image(&m->printing,&m->ui,paint_path()[0]?acc_basename(paint_path()):_("Untitled - CiukPaint"),pixels,(unsigned)s.width,(unsigned)s.height);
    free(pixels);
}
/* Print Preview: the paper and margins the Print dialog would start from (what Page Setup chose in this session, else the
 * default printer's). */
static int page_request(void *arg,struct paint_page *out)
{
    struct paint_main *m=arg; struct cp_page page;
    if (m->printing.initialized) page=m->printing.page;
    else {
        if (!m->default_loaded) {   /* read once: the preview paints often */
            struct cp_config *config=malloc(sizeof(*config));
            if (!config) return -ENOMEM;
            if (cp_config_load(m->printing.root,config)) { int e=errno ? -errno : -EIO; free(config); return e; }
            if (cp_config_has_default(config)) m->default_page=config->printers[config->default_printer].page;
            else cp_page_default(&m->default_page);   /* no printer installed: the Letter default, printing itself refuses */
            m->default_loaded=1; free(config);
        }
        page=m->default_page;
    }
    *out=(struct paint_page){page.landscape ? page.height : page.width,page.landscape ? page.width : page.height,page.landscape,
                             page.left,page.top,page.right,page.bottom};
    return 0;
}
static int send_request(void *arg,const char *file)
{
    struct paint_main *m=arg;
    if (m->send_dir[0]) acc_send_prune(m->send_dir);   /* copies older than a week go */
    return acc_send_mail(&m->window,file);
}
static void print_event(struct du_ui *u,const struct du_event *e,void *arg)
{
    struct paint_main *m=arg;
    if (!cp_ui_event(&m->printing,u,e)) m->event(u,e,NULL);
}
static void quit(void *arg) { du_window_close(&((struct paint_main *)arg)->window); }
static void title(void *arg, const char *text) { du_window_set_title(&((struct paint_main *)arg)->window,text); }
/* libdeskui: nonzero closes now. paint_request_close returns 1 when it
 * showed the save prompt (G3: before, the window closed under the prompt
 * and a clean picture never closed until the desktop's deadline). */
static int closing(struct du_window *w, void *arg) { (void)w; (void)arg; return !paint_request_close(); }
static int wallpaper(void *arg, const char *file, int mode)
{ return acc_wallpaper_apply(&((struct paint_main *)arg)->window,file,mode==PAINT_WALL_TILE ? ACC_WALL_TILE : ACC_WALL_CENTER); }
static void declined(void *arg) { du_window_close_reply(&((struct paint_main *)arg)->window,0); }
static void idle(void *arg)
{
    struct paint_main *m=arg;
    cp_ui_poll(&m->printing,&m->ui);
    if (!m->window.configured || m->ui.dirty || !m->ui.frame_count) return;
    int r=paint_open_poll();
    if (m->path) { r=paint_open_begin(m->path); m->path=NULL; }
    if (r<0) du_message(&m->ui,999,"CiukPaint",ciuki_strerror(-r),DU_DLG_ICON_ERROR,NULL,0,0,0);
}
int main(int argc, char **argv)
{
    int channel,test; const char *path;
    if (acc_args(argc,argv,"paint",&channel,&test,&path)) return 2;
    struct paint_main *m=calloc(1,sizeof(*m)); if (!m) return 1;
    int width,height; acc_window_size(PAINT_W,PAINT_H,&width,&height);
    if (width<360) width=360; if (height<384) height=384;
    if (test) { width=PAINT_W; height=PAINT_H; }
    if (du_window_open_resizable(&m->window,&m->ui,channel,width,height,_("Untitled - CiukPaint"),360,384)) {
        fprintf(stderr,"paint: desktop connection failed: %s\n",strerror(errno)); free(m); return 1;
    }
    du_help_topic(&m->ui, "paint");   /* G15: F1 opens this program's Help topic */
    if (paint_attach(&m->ui)) { du_window_destroy(&m->window); free(m); return 1; }
    int areatest=getenv("CIUKI_AREATEST_OBSERVE")!=NULL;
    if (!test && !areatest) {
        /* fx-settings-save-2: CiukPaint's colours are a per-user setting
         * (Windows keeps Paint's in HKCU\Software\Microsoft\Windows\
         * CurrentVersion\Applets\Paint): <personal directory>/ciukpaint.cfg
         * (personal_dir.h). The first read in a profile adopts the copy an
         * earlier release kept in HOME (My Documents) or the machine folder. */
        const char *home=getenv("HOME"); char settings[PAINT_PATH_MAX], legacy[PAINT_PATH_MAX];
        int n=snprintf(legacy,sizeof(legacy),"%s/ciukpaint.cfg",home && *home ? home : DESK_MACHINE_SETTINGS_DIR);
        if (n<0 || (size_t)n>=sizeof(legacy)) legacy[0]=0;
        int r=-ENAMETOOLONG;
        if (desk_personal_path(settings,sizeof(settings),"ciukpaint.cfg")) {
            char machine[PAINT_PATH_MAX];
            if (desk_personal_adopt(settings,legacy)==-ENOENT && desk_session_legacy(machine,sizeof(machine),"ciukpaint.cfg"))
                (void)desk_personal_adopt(settings,machine);
            r=paint_settings_load(settings);
        } else if (legacy[0]) r=paint_settings_load(legacy);
        if (r && r!=-ENOENT) fprintf(stderr,"paint: settings: %s\n",strerror(-r));
    }
    paint_callbacks(quit,title,m); paint_decline_callback(declined); m->window.close_request=closing;
    paint_print_callback(print_request);paint_page_callback(page_request);
    m->event=m->ui.event;m->ui.event=print_event;m->ui.user=m;
    const char *send_dir=areatest ? NULL:profile_data(m->send_dir,sizeof(m->send_dir),"CiukiOS/Outgoing",1);
    paint_send_callback(send_request,send_dir);   /* no profile folder: only an unchanged saved picture can be sent */
    const char *wall_dir=areatest ? NULL:profile_data(m->wallpaper_dir,sizeof(m->wallpaper_dir),"CiukiOS/Wallpapers",1);
    /* Bootstrap sessions keep the installed location. A profile error never
     * redirects a user's generated picture into machine storage. */
    if (!wall_dir && !areatest && !profile_root_path()) wall_dir=CFG_WALLPAPER_DIR;
    if (wall_dir) paint_wallpaper_callback(wallpaper,m,wall_dir);
    m->path=path;
    du_window_accept_files(&m->window,1);   /* fx-19: DragAcceptFiles */
    if (test) du_window_move(&m->window,24,48);
    fprintf(stderr,"[PAINT] ready\n");
    int r=du_run(&m->window,idle,m);
    cp_ui_destroy(&m->printing);paint_detach(); du_window_destroy(&m->window); free(m); return r<0?1:0;
}
