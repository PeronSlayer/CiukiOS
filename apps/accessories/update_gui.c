/* SPDX-License-Identifier: MIT
 * /Programs/update: CiukiOS Update, the update centre (fx-bc-ux1, SY-14).
 * Start > CiukiOS Update and Start > Settings > CiukiOS Update open it, as
 * Windows 98's Windows Update shortcuts. Usage: update [--channel-fd=N] [--test=update]
 * The console command /WINDOWS/COMMAND/ciuki-update stays for scripts and SSH. */
#include "update_centre.h"
#include "l10n.h"
#include "../desktop/protocol.h"
#include <ciuki/recovery.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

struct upd_main { struct du_window window; struct du_ui ui; struct upd_app app; uint32_t serial, pending; };
static int update_call(void *ctx, struct ciuki_update_job *j)
{
    (void)ctx;
    return ciuki_update(j) ? -errno : 0;
}
/* The desktop's orderly restart (programs are asked first), the same path as
 * the CiukiOS Update notification's Restart now; the desktop admits the
 * request from this program only (client.c). */
static int update_restart(void *ctx)
{
    struct upd_main *m = ctx;
    struct ciuki_message msg;
    if (!++m->serial) ++m->serial;
    /* No argument field: the desktop's parser refuses an empty one, which
     * silently dropped this request while the window just closed. */
    int r = desk_launch_message(&msg, m->serial, "restart", NULL);
    if (r) return r;
    if (du_window_queue(&m->window, &msg)) return -errno;
    m->pending = m->serial;
    return 0;
}
/* The desktop answers every request with a TASK_RESULT: a refusal (busy, not
 * admitted) is shown instead of leaving the window silent. */
static void update_message(struct du_window *window, const struct desk_packet *p, void *user)
{
    (void)window; struct upd_main *m = user;
    if (p->opcode != DESK_TASK_RESULT || p->request != DESK_LAUNCH || !m->pending || p->serial != m->pending) return;
    m->pending = 0;
    if (p->result) upd_restart_refused(&m->app, p->result);
}
static int update_list(void *ctx, const char *path, struct du_file_entry *out, unsigned capacity, unsigned *count)
{
    (void)ctx; *count = 0;
    DIR *dir = opendir(path); if (!dir) return -errno;
    for (struct dirent *de; (de = readdir(dir)) && *count < capacity;) {
        if (de->d_name[0] == '.' && (!de->d_name[1] || (de->d_name[1] == '.' && !de->d_name[2]))) continue;
        char full[512]; struct stat st;
        if ((size_t)snprintf(full, sizeof(full), "%s/%s", strcmp(path, "/") ? path : "", de->d_name) >= sizeof(full) || stat(full, &st)) continue;
        struct du_file_entry *e = &out[(*count)++];
        snprintf(e->name, sizeof(e->name), "%s", de->d_name); e->directory = S_ISDIR(st.st_mode); e->size = (uint64_t)st.st_size; e->attributes = 0;
    }
    closedir(dir); return 0;
}
/* Mounted drives other than C: (/mnt/<letter>), scanned on request only:
 * a floppy or CD spins up when it is read. */
static unsigned update_removable(void *ctx, char folders[][32], unsigned cap)
{
    (void)ctx; unsigned n = 0;
    for (char letter = 'a'; letter <= 'z' && n < cap; letter++) {
        if (letter == 'c') continue;
        char root[32]; struct stat st; snprintf(root, sizeof(root), "/mnt/%c", letter);
        if (!stat(root, &st) && S_ISDIR(st.st_mode)) snprintf(folders[n++], 32, "%s", root);
    }
    return n;
}
/* fx-areafix-life2: while a step runs the window tells the user it closes
 * when the step ends (upd_close_request) instead of ignoring the request. */
static int close_request(struct du_window *window,void *user)
{
    (void)window; struct upd_main *m=user;
    return upd_close_request(&m->app);
}
static void idle(void *user)
{
    struct upd_main *m = user;
    if (m->app.closing && !m->app.worker) du_window_close(&m->window);
    /* The deferred close waits for the step's result or restart answer
     * and for the desktop's reply to a Restart now request. */
    else if (!m->pending && upd_close_due(&m->app)) du_window_close(&m->window);
}
int main(int argc, char **argv)
{
    int channel, test; const char *path;
    if (acc_args(argc, argv, "update", &channel, &test, &path) || path) return 2;
    struct upd_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    if (du_window_open(&m->window, &m->ui, channel, UPD_W, UPD_H, _("CiukiOS Update"))) {
        fprintf(stderr, "update: desktop connection failed: %s\n", strerror(errno)); free(m); return 1;
    }
    m->window.close_request=close_request; m->window.user=m; m->window.message=update_message;
    static struct upd_host host;
    host = (struct upd_host){ .ctx = m, .call = update_call, .restart = update_restart, .lister = update_list, .removable = update_removable };
    du_help_topic(&m->ui, "update");
    upd_attach(&m->app, &m->ui, &host);
    if (test) du_window_move(&m->window, 24, 40);
    int r = du_run(&m->window, idle, m);
    upd_destroy(&m->app); du_window_destroy(&m->window); free(m);
    return r < 0 ? 1 : 0;
}
