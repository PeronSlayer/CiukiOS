/* SPDX-License-Identifier: MIT
 * /Programs/update: CiukiOS Update, the update centre (fx-bc-ux1, SY-14).
 * Start > CiukiOS Update and Start > Settings > CiukiOS Update open it, as
 * Windows 98's Windows Update shortcuts. Usage: update [--channel-fd=N] [--test=update]
 * [--page=install] [<package.cup>]; update --agent runs the session's Automatic
 * Updates agent (fx-updatedist, apps/update/agent.c) without a window.
 * The console command /WINDOWS/COMMAND/ciuki-update stays for scripts and SSH. */
#include "update_centre.h"
#include "l10n.h"
#include "../desktop/protocol.h"
#include "../mail/attachment_open.h"   /* mail_link_chunks: a release notes URL longer than a launch argument */
#include "../update/ota_native.h"
#include <ciuki/recovery.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

struct upd_main { struct du_window window; struct du_ui ui; struct upd_app app; uint32_t serial, pending, notes; };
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
    if (p->opcode != DESK_TASK_RESULT || p->request != DESK_LAUNCH) return;
    if (m->notes && p->serial == m->notes) {   /* fx-updatedist: the release notes */
        m->notes = 0;
        if (p->result < 0) upd_notes_refused(&m->app, p->result);
        return;
    }
    if (!m->pending || p->serial != m->pending) return;
    m->pending = 0;
    if (p->result) upd_restart_refused(&m->app, p->result);
}
/* ---- fx-updatedist: the online client (apps/update/ota.h, ota_native.h) ---- */
static void online_config(void *ctx, struct update_config *c) { (void)ctx; ota_native_config(c); }
static int online_save(void *ctx, const struct update_config *c) { (void)ctx; return ota_native_save_config(c); }
static int online_admin(void *ctx) { (void)ctx; return ota_native_admin(); }
static int online_local(void *ctx, struct ota_local *l) { (void)ctx; return ota_native_local(l); }
static enum ota_status online_check(void *ctx, volatile int *cancel, const struct update_config *c, const struct ota_local *l,
                                    struct ota_check *out)
{
    (void)ctx;
    struct ota_native *n = ota_native_open(cancel, NULL, NULL);
    if (!n) { memset(out, 0, sizeof(*out)); out->status = OTA_SYSTEM; return OTA_SYSTEM; }
    enum ota_status s = ota_check(ota_native_io(n), c, l, out);
    ota_native_close(n);
    return s;
}
static enum ota_status online_download(void *ctx, volatile int *cancel, void (*progress)(void *, uint32_t, uint32_t), void *progress_ctx,
                                       const struct update_config *c, const struct update_feed_record *r,
                                       struct ciuki_update_cache *state, char reason[96])
{
    (void)ctx;
    struct ota_native *n = ota_native_open(cancel, progress, progress_ctx);
    if (!n) { snprintf(reason, 96, "out of memory"); return OTA_SYSTEM; }   /* l10n-ignore: log words */
    enum ota_status s = ota_download(ota_native_io(n), c, r, state, reason);
    ota_native_close(n);
    return s;
}
static int online_cached(void *ctx, const struct update_config *c, const struct update_feed_record *r, struct ciuki_update_cache *state)
{
    (void)ctx;
    struct ota_native *n = ota_native_open(NULL, NULL, NULL);
    if (!n) return -ENOMEM;
    int complete = ota_cached(ota_native_io(n), c, r, state);
    ota_native_close(n);
    return complete;
}
/* Round 2: the downloaded package of the record the window shows (its SHA-256 goes to the kernel, which stages
 * it only if the accepted feed still offers it), after the free-space check. */
static enum ota_status online_install(void *ctx, const struct update_config *c, const struct update_feed_record *r,
                                      struct ciuki_update_cache *state, uint64_t *needed)
{
    (void)ctx;
    struct ota_native *n = ota_native_open(NULL, NULL, NULL);
    if (!n) { memset(state, 0, sizeof(*state)); state->error = -ENOMEM; return OTA_SYSTEM; }
    enum ota_status s = ota_install(ota_native_io(n), c, r, state, needed);
    ota_native_close(n);
    return s;
}
static int online_url(void *ctx, const struct update_config *c, const char *relative, char *out, size_t cap)
{ (void)ctx; return ota_url_text(c, relative, out, cap) ? 0 : -ENAMETOOLONG; }
/* The release notes in the browser: a DESK_LAUNCH of NetSurf with the URL (the desktop admits CiukiOS Update's
 * http/https link, client.c), as Mail's links; a longer one travels as DESK_URL_OPEN chunks. */
static int online_open(void *ctx, const char *url)
{
    struct upd_main *m = ctx;
    if (!mail_link_argument(url)) return -EINVAL;
    if (!++m->serial) ++m->serial;
    if (strlen(url) <= DESK_ARG_MAX) {
        struct ciuki_message msg;
        int r = desk_launch_message(&msg, m->serial, "netsurf", url);
        if (r) return r;
        if (du_window_queue(&m->window, &msg)) return -errno;
    } else {
        static struct ciuki_message chunks[MAIL_LINK_CHUNKS];
        unsigned n = mail_link_chunks(url, m->serial, chunks, MAIL_LINK_CHUNKS);
        if (!n) return -E2BIG;
        for (unsigned k = 0; k < n; k++) if (du_window_queue(&m->window, &chunks[k])) return -errno;
    }
    m->notes = m->serial;
    return 0;
}
/* fx-updatedist round 7: APPLIED.TXT is in the SYSTEM-only C:\SYSTEM\UPDATE;
 * the kernel reads it for this session (op UPDATE_CACHE READ). */
static int online_history(void *ctx, char *text, size_t cap)
{
    (void)ctx;
    size_t n = 0;
    if (cap > CIUKI_UPDATE_CACHE_FEED_MAX) cap = CIUKI_UPDATE_CACHE_FEED_MAX;
    if (!cap) return 0;
    if (ciuki_update_read("APPLIED.TXT", text, cap, &n, NULL, NULL)) return -errno;
    return (int)n;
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
    /* fx-updatedist: --agent (the desktop starts it after the print spooler) runs the Automatic Updates agent
     * without a window; --page=install opens on the update found or ready to install; a path is a .cup file
     * opened from Files (the CiukiOS.Update association). */
    int install_page = 0, kept = 1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--agent")) return argc == 2 ? ota_agent_main() : 2;
        if (!strcmp(argv[i], "--page=install")) install_page = 1;
        else argv[kept++] = argv[i];
    }
    argc = kept; argv[argc] = NULL;
    int channel, test; const char *path;
    if (acc_args(argc, argv, "update", &channel, &test, &path) || (path && install_page)) return 2;
    struct upd_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    if (du_window_open(&m->window, &m->ui, channel, UPD_W, UPD_H, _("CiukiOS Update"))) {
        fprintf(stderr, "update: desktop connection failed: %s\n", strerror(errno)); free(m); return 1;
    }
    m->window.close_request=close_request; m->window.user=m; m->window.message=update_message;
    static struct upd_host host;
    host = (struct upd_host){ .ctx = m, .call = update_call, .restart = update_restart, .removable = update_removable,
                              /* fx-bigfolders round 2: the toolkit's own stream of a folder (any size, read
                               * progressively by the dialog) replaces a fixed-array lister of this program */
                              .list_each = du_posix_list_each,
                              .config = online_config, .save_config = online_save, .admin = online_admin, .local = online_local,
                              .check = online_check, .download = online_download, .cached = online_cached,
                              .install = online_install,
                              .url_text = online_url, .open_url = online_open, .history = online_history };
    du_help_topic(&m->ui, "update");
    upd_attach(&m->app, &m->ui, &host);
    if (install_page) upd_open_install(&m->app);
    else if (path) upd_open_file(&m->app, path);
    if (test) du_window_move(&m->window, 24, 40);
    int r = du_run(&m->window, idle, m);
    upd_destroy(&m->app); du_window_destroy(&m->window); free(m);
    return r < 0 ? 1 : 0;
}
