/* SPDX-License-Identifier: MIT
 * /Programs/quickview: CiukiOS Quick View (FM-32, desktop client, protocol v2).
 * Usage: quickview [--channel-fd=N] [--test=quickview] [path]
 * Started by the Quick View command of Files and of desktop file icons. */
#include "quickview.h"
#include "l10n.h"
#include "../desktop/protocol.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct qv_main { struct du_window window; struct du_ui ui; struct qv_app app; const char *path; uint32_t launch_serial; };
static void quit(void *host) { du_window_close(&((struct qv_main *)host)->window); }
/* Open File for Editing: asks the desktop to start the file's registered program with the path,
 * as Files does (DESK_LAUNCH; the desktop admits only CiukNote or a file-taking catalog program). */
static int edit(void *host, const char *program, const char *path)
{
    struct qv_main *m = host;
    size_t length = strlen(program), n = strlen(path);
    if (!n || n > DESK_ARG_MAX || path[0] != '/') return -EINVAL;
    for (size_t i = 0; i < n; i++) if ((unsigned char)path[i] < 32 || path[i] == 127) return -EINVAL;
    struct ciuki_message msg;
    desk_message(&msg, DESK_LAUNCH, (unsigned)(12 + length + 4 + n));
    if (!++m->launch_serial) ++m->launch_serial;
    desk_put32(msg.data + 4, m->launch_serial); desk_put32(msg.data + 8, (uint32_t)length);
    memcpy(msg.data + 12, program, length);
    desk_put32(msg.data + 12 + length, (uint32_t)n); memcpy(msg.data + 16 + length, path, n);
    return du_window_queue(&m->window, &msg) ? -errno : 0;
}
static void idle(void *arg)
{
    struct qv_main *m = arg;
    if (m->path && m->window.configured && !m->ui.dirty && m->ui.frame_count) { qv_open(&m->app, m->path); m->path = NULL; }
}
int main(int argc, char **argv)
{
    int channel, test; const char *path;
    if (acc_args(argc, argv, "quickview", &channel, &test, &path)) return 2;
    struct qv_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    char title[64]; int w, h;
    acc_title(title, sizeof(title), _("Quick View"), path);
    acc_window_size(QV_W, QV_H, &w, &h);
    if (test) { w = QV_W; h = QV_H; }
    if (du_window_open_resizable(&m->window, &m->ui, channel, w, h, title, 320, 200)) {
        fprintf(stderr, "quickview: desktop connection failed: %s\n", strerror(errno)); free(m); return 1;
    }
    du_help_topic(&m->ui, "quickview");
    if (qv_attach(&m->app, &m->ui)) { du_window_destroy(&m->window); free(m); return 1; }
    m->app.quit = quit; m->app.host = m; m->app.edit = edit; m->app.version = fm_native_version;
    m->path = path;
    du_window_accept_files(&m->window, 1);   /* drop another file onto the window */
    if (test) du_window_move(&m->window, 24, 48);
    int r = du_run(&m->window, idle, m);
    qv_detach(&m->app); du_window_destroy(&m->window); free(m);
    return r < 0 ? 1 : 0;
}
