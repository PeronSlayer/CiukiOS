/* SPDX-License-Identifier: MIT
 * /Programs/mail: CiukiOS Mail and News (NW-9).
 * Usage: mail [--channel-fd=N] [--test=mail] [message.eml].
 * The network connector resolves with the system resolver (HOSTS, DNS,
 * NetBIOS) and opens a TCP connection with a 15-second deadline; it runs on
 * the program's worker thread. */
#include "mail.h"
#include "l10n.h"
#include "../accessories/acc.h"
#include "../accessories/send.h"
#include "../desktop/profile.h"
#include <ciuki/net.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int native_connect(void *ctx, const char *host, unsigned port, int *fd)
{
    (void)ctx;
    struct ciuki_resolve_query q = {0};
    if (ciuki_resolve4_begin(host, &q)) return -EHOSTUNREACH;
    for (unsigned waited = 0; q.status == 4; waited += 10) {
        if (waited > 15000) { q.action = CIUKI_RESOLVE_CANCEL; (void)ciuki_resolve4_query(&q); return -ETIMEDOUT; }
        struct timespec delay = {.tv_nsec = 10000000}; nanosleep(&delay, NULL);
        q.action = CIUKI_RESOLVE_POLL; if (ciuki_resolve4_query(&q)) return -EHOSTUNREACH;
    }
    if (q.status) return -EHOSTUNREACH;
    struct sockaddr_in peer = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr = {.s_addr = q.address}};
    int s = socket(AF_INET, SOCK_STREAM, 0); if (s < 0) return -errno;
    int flags = fcntl(s, F_GETFL, 0), e = 0;
    if (flags < 0 || fcntl(s, F_SETFL, flags | O_NONBLOCK) < 0) e = -errno;
    if (!e && connect(s, (const void *)&peer, sizeof(peer))) {
        if (errno != EINPROGRESS) e = -errno;
        else {
            struct pollfd p = {s, POLLOUT, 0}; int n = poll(&p, 1, 15000);
            if (n <= 0) e = n ? -errno : -ETIMEDOUT;
            else { int error = 0; socklen_t len = sizeof(error); if (getsockopt(s, SOL_SOCKET, SO_ERROR, &error, &len)) e = -errno; else if (error) e = -error; }
        }
    }
    if (e) { close(s); return e; }
    *fd = s; return 0;
}
struct mail_main { struct du_window window; struct du_ui ui; struct mail_app app; };
static void quit(void *host) { du_window_close(&((struct mail_main *)host)->window); }
/* fx-mail: File > Open Attachment hands the temporary copy to the shell's open (DESK_LAUNCH "shell-open",
 * admitted by the desktop only for <TEMP>/ciuki-mail-XXXXXX/<name>, apps/mail/attachment_open.h). */
static int open_file(void *host, const char *path)
{
    struct mail_main *m = host; struct ciuki_message msg;
    static const char program[] = "shell-open";   /* l10n-ignore: desktop launch name */
    size_t length = sizeof(program) - 1, n = strlen(path);
    if (!n || n > DESK_ARG_MAX || path[0] != '/') return -EINVAL;
    desk_message(&msg, DESK_LAUNCH, (unsigned)(12 + length + 4 + n));
    if (!++m->window.request_serial) ++m->window.request_serial;
    desk_put32(msg.data + 4, m->window.request_serial); desk_put32(msg.data + 8, (uint32_t)length);
    memcpy(msg.data + 12, program, length);
    desk_put32(msg.data + 12 + length, (uint32_t)n); memcpy(msg.data + 16 + length, path, n);
    return du_window_queue(&m->window, &msg) ? -errno : 0;
}
int main(int argc, char **argv)
{
    int channel, test; const char *path, *attach = NULL;
    /* --attach=<file>: Paint's and WordPad's File > Send start a new message with the file attached (accessories/send.h). */
    for (int i = 1; i < argc; i++) if (acc_send_argument(argv[i])) {
        attach = acc_send_argument(argv[i]);
        for (int k = i; k < argc; k++) argv[k] = argv[k + 1];
        argc--; break;
    }
    if (acc_args(argc, argv, "mail", &channel, &test, &path)) return 2;
    struct mail_main *m = calloc(1, sizeof(*m)); if (!m) return 1;
    int w, h; acc_window_size(MAIL_W, MAIL_H, &w, &h);
    if (du_window_open(&m->window, &m->ui, channel, w, h, _("Mail and News"))) { fprintf(stderr, "mail: desktop connection failed: %s\n", strerror(errno)); free(m); return 1; }
    mail_connector = native_connect;
    char root[256], book[256];
    const char *mail_root = profile_data(root, sizeof(root), MAIL_ROOT, 1), *book_dir = profile_data(book, sizeof(book), PEOPLE_DATA, 1);
    int e = mail_open(&m->app, mail_root, book_dir);
    m->app.quit = quit; m->app.host = m; m->app.documents = profile_home();
    m->app.temp = profile_temp(); m->app.open_file = open_file;
    mail_attach(&m->app, &m->ui);
    du_help_topic(&m->ui, "mail");
    if (e && mail_root) du_message(&m->ui, MD_INFO, _("Mail and News"), _("The mail folders could not be opened."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
    if (attach && !e) mail_compose_attach(&m->app, attach);
    if (path && !e) {                                     /* an .eml opened from Files is copied into Inbox and shown */
        FILE *f = fopen(path, "rb"); char *data = malloc(MIME_MESSAGE_MAX); size_t n = 0;
        if (f && data) { n = fread(data, 1, MIME_MESSAGE_MAX, f); char file[24]; if (n && !store_add(&m->app.store, "Inbox", data, n, 0, file)) mail_select_node(&m->app, 1); }
        if (f) fclose(f); free(data);
    }
    du_timer_start(&m->ui, MD_TIMER, 100000000ull, 1);
    if (test) du_window_move(&m->window, 24, 48);
    int r = du_run(&m->window, NULL, NULL);
    mail_detach(&m->app); du_window_destroy(&m->window); free(m);
    return r < 0 ? 1 : 0;
}
