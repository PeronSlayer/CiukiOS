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
#include "attachment_open.h"   /* fx-mail round 2: mail_link_argument */
#include "mail_print.h"   /* fx-mail round 4 (D13): plain-text messages print as CiukNote's documents */
#include <ciuki/net.h>
#include <ciuki/channel.h>
#include <ciuki/spawn.h>
#include <ciuki/surface.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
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
struct mail_main { struct du_window window; struct du_ui ui; struct mail_app app; struct cp_ui *printing; };
/* fx-mail round 4 (lead decision D13): File > Print of a plain-text message opens libprint's Print
 * dialog (cp_ui_text, as CiukNote: the same printers, page setup and spooler); the controller sees
 * every event first while its dialogs are open and is polled each turn. */
static void print_text(void *host, const char *title, const char *text, size_t bytes)
{ struct mail_main *m = host; mail_print_text(m->printing, &m->ui, title, text, bytes); }
static void print_event(struct du_ui *u, const struct du_event *e, void *arg)
{
    struct mail_app *a = arg; struct mail_main *m = a->host;
    if (!mail_print_event(m->printing, u, e)) mail_event(u, e, arg);
}
/* fx-mail round 2: the hosted NetSurf of HTML messages (mail_html.h), started as HTML Help starts it
 * (sdk/win32/help/help_browser.c) with --mail-view. */
static int view_start(void *ctx, int channel, int store, unsigned w, unsigned h)
{
    (void)ctx; char size[48]; snprintf(size, sizeof(size), "--help-view=%u,%u", w, h);
    char *argv[] = {"netsurf", size, "--channel-fd=3", "--help-store-fd=4", "--mail-view", "-f", "ciuki", "about:blank", NULL};   /* l10n-ignore: program arguments */
    char *envp[] = {NULL};
    struct ciuki_spawn_fd fds[2] = {{channel, 3}, {store, 4}};
    ciuki_pid_t pid = ciuki_spawn("/Programs/netsurf", argv, envp, fds, 2, 0);   /* l10n-ignore: program path */
    return pid > 0 ? (int)pid : pid < 0 ? (int)pid : -EIO;
}
static void view_stop(void *ctx, int pid) { (void)ctx; int status; if (!kill(pid, SIGTERM)) (void)waitpid(pid, &status, 0); }
static int view_unmap(void *p, size_t n) { return munmap(p, n); }
static const struct mail_html_ops view_ops = {view_start, view_stop, ciuki_channel_pair, ciuki_channel_send, ciuki_channel_recv,
    ciuki_surface_create, ciuki_surface_info, ciuki_surface_map, view_unmap, close, NULL};
/* A clicked http(s) link opens in the browser: DESK_LAUNCH "netsurf" <url>, admitted by the desktop
 * only for mail_link_argument URLs (attachment_open.h); round 3: a longer one as DESK_URL_OPEN chunks. */
static int open_url(void *host, const char *url)
{
    struct mail_main *m = host;
    if (!mail_link_argument(url)) return -EINVAL;
    if (!++m->window.request_serial) ++m->window.request_serial;
    if (strlen(url) <= DESK_ARG_MAX) {
        struct ciuki_message msg;
        if (desk_launch_message(&msg, m->window.request_serial, "netsurf", url)) return -EINVAL;   /* l10n-ignore: program name */
        return du_window_queue(&m->window, &msg) ? -errno : 0;
    }
    struct ciuki_message *msg = calloc(MAIL_LINK_CHUNKS, sizeof(*msg)); int e = 0;
    unsigned n = msg ? mail_link_chunks(url, m->window.request_serial, msg, MAIL_LINK_CHUNKS) : 0;
    if (!n) e = msg ? -EINVAL : -ENOMEM;
    for (unsigned i = 0; i < n && !e; i++) if (du_window_queue(&m->window, &msg[i])) e = -errno;
    free(msg); return e;
}
/* Each main-loop turn serves the view; its two channels wake the loop. */
static void idle(void *arg)
{
    struct mail_main *m = arg;
    mail_service(&m->app);
    mail_print_poll(m->printing, &m->ui);
    m->ui.wait_count = 0;
    if (m->app.html && mail_html_running(m->app.html)) { m->ui.wait_fds[0] = m->app.html->channel; m->ui.wait_fds[1] = m->app.html->store; m->ui.wait_count = 2; }
}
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
    /* fx-resize: Outlook Express is a resizable window (WS_OVERLAPPEDWINDOW). */
    if (du_window_open_resizable(&m->window, &m->ui, channel, w, h, _("Mail and News"), w < MAIL_MIN_W ? w : MAIL_MIN_W,
                                 h < MAIL_MIN_H ? h : MAIL_MIN_H)) { fprintf(stderr, "mail: desktop connection failed: %s\n", strerror(errno)); free(m); return 1; }
    mail_connector = native_connect;
    char root[256], book[256];
    const char *mail_root = profile_data(root, sizeof(root), MAIL_ROOT, 1), *book_dir = profile_data(book, sizeof(book), PEOPLE_DATA, 1);
    int e = mail_open(&m->app, mail_root, book_dir);
    m->app.quit = quit; m->app.host = m; m->app.documents = profile_home();
    m->app.temp = profile_temp(); m->app.open_file = open_file;
    m->app.html_ops = &view_ops; m->app.open_url = open_url;
    mail_attach(&m->app, &m->ui);
    if ((m->printing = mail_print_create())) { m->app.print_text = print_text; m->ui.event = print_event; }   /* no memory: Print stays HTML-only */
    du_help_topic(&m->ui, "mail");
    if (e && mail_root) du_message(&m->ui, MD_INFO, _("Mail and News"), _("The mail folders could not be opened."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
    if (attach && !e) mail_compose_attach(&m->app, attach);
    if (path && !e) {                                     /* an .eml opened from Files is copied into Inbox and shown */
        FILE *f = fopen(path, "rb"); char *data = malloc(MIME_MESSAGE_MAX); size_t n = 0;
        if (f && data) { n = fread(data, 1, MIME_MESSAGE_MAX, f); char file[24]; if (n && !store_add(&m->app.store, "Inbox", data, n, 0, file)) mail_select_node(&m->app, 1); }
        if (f) fclose(f); free(data);
    }
    /* fx-mail round 2: with background polling on, Outlook Express sends and receives at startup
     * (Windows 98 Resource Kit, chapter 22, "Checking for New E-mail"); this one may ask for passwords. */
    if (!e && !test && !attach && m->app.options.check_minutes && m->app.account_count) mail_start_job(&m->app, JOB_SEND_RECEIVE);
    du_timer_start(&m->ui, MD_TIMER, 100000000ull, 1);
    if (test) du_window_move(&m->window, 24, 48);
    int r = du_run(&m->window, idle, m);
    mail_print_destroy(m->printing);
    mail_detach(&m->app); du_window_destroy(&m->window); free(m);
    return r < 0 ? 1 : 0;
}
