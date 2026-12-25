/* SPDX-License-Identifier: MIT */
#include "regedit.h"
#include "windows.h"
#include "../accessories/acc.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "l10n.h"
struct re_main { struct du_window window; struct du_ui ui; struct re_app app; };
static void idle(void *arg) { re_startup_poll(arg); }
static void quit(void *host) { du_window_close(&((struct re_main *)host)->window); }
/* fx-rtfm round 4: the command line's message boxes (KB 310516), each the program's only window; once no window can
 * be opened (no desktop on the channel) the rest go to standard output and error. */
struct re_boxes { int channel, unavailable; };
static int box(void *ctx, int kind, const char *text)
{
    struct re_boxes *b = ctx;
    if (b->unavailable) return -1;
    const char *const yes_no[] = {C_("dialog:regedit merge", "&Yes"), C_("dialog:regedit merge", "&No")};
    int question = kind == RE_BOX_QUESTION;
    int icon = question ? DU_DLG_ICON_QUESTION : kind == RE_BOX_ERROR ? DU_DLG_ICON_ERROR : DU_DLG_ICON_INFO;
    int answer = du_message_window(b->channel, _("Registry Editor"), text, icon, question ? yes_no : NULL, question ? 2 : 0, 0, question ? 1 : 0);
    if (answer < 0) { b->unavailable = 1; return -1; }
    return question ? answer == 0 : 0;
}
int main(int argc, char **argv)
{
    int channel, test; const char *path;
    /* fx-rtfm round 3: REGEDIT [/S] file.reg, /E file regpath, /D regpath (cmdline.c), without a window */
    struct re_cmd command;
    if (re_cmd_parse(argc, argv, &command) || command.action != RE_CMD_GUI) {
        struct re_boxes boxes = {command.channel, 0};
        command.box = box; command.box_ctx = &boxes;
        return re_cmd_run(&command, REG_DIRECTORY);
    }
    if(command.windows_mode) {
        struct re_main *m=calloc(1,sizeof(*m));if(!m)return 1;
        if(du_window_open(&m->window,&m->ui,command.channel,RE_WIDTH,RE_HEIGHT,_("Windows Registry Editor"))){free(m);return 1;}
        struct re_windows *view=re_windows_attach(&m->ui);
        int result=view?du_run(&m->window,NULL,NULL):-1;
        re_windows_destroy(view);du_window_destroy(&m->window);free(m);return result<0?1:0;
    }
    if (acc_args(argc, argv, "regedit", &channel, &test, &path) || path) return 2;
    struct re_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    int w, h; acc_window_size(RE_WIDTH, RE_HEIGHT, &w, &h);
    if (du_window_open_resizable(&m->window, &m->ui, channel, w, h, _("Registry Editor"), 400, 240)) {
        fprintf(stderr, "regedit: %s\n", strerror(errno)); free(m); return 1;
    }
    m->app.quit = quit; m->app.host = m;   /* Registry > Exit */
    du_help_topic(&m->ui, "regedit");   /* G15: F1 opens this program's Help topic */
    int result = re_attach_lazy(&m->app, &m->ui, REG_DIRECTORY);
    if (!result) { if (test) du_window_move(&m->window, 24, 48); result = du_run(&m->window,idle,&m->app); }
    re_destroy(&m->app); du_window_destroy(&m->window); free(m); return result < 0 ? 1 : 0;
}
