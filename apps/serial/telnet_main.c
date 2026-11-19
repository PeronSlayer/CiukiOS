/* SPDX-License-Identifier: MIT
 * /Programs/telnet: CiukiOS Telnet (NW-10), the equivalent of Windows 98
 * C:\WINDOWS\TELNET.EXE. Usage: telnet [--channel-fd=N] [--test=telnet] [host [port]].
 * Preferences and the recent connections are saved per user in
 * <Application Data>/CiukiOS/Telnet/telnet.cfg. */
#include "telnet.h"
#include "l10n.h"
#include "../accessories/acc.h"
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
    volatile int *cancel = ctx;
    struct ciuki_resolve_query q = {0};
    if (ciuki_resolve4_begin(host, &q)) return -EHOSTUNREACH;
    for (unsigned waited = 0; q.status == 4; waited += 10) {
        if (waited > 15000 || *cancel) { q.action = CIUKI_RESOLVE_CANCEL; (void)ciuki_resolve4_query(&q); return *cancel ? -ECANCELED : -ETIMEDOUT; }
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
        else for (unsigned waited = 0; !e; waited += 100) {
            if (*cancel) { e = -ECANCELED; break; }
            struct pollfd p = {s, POLLOUT, 0}; int n = poll(&p, 1, 100);
            if (n < 0 && errno != EINTR) e = -errno;
            else if (n > 0) { int error = 0; socklen_t len = sizeof(error); if (getsockopt(s, SOL_SOCKET, SO_ERROR, &error, &len)) e = -errno; else if (error) e = -error; break; }
            else if (waited > 15000) e = -ETIMEDOUT;
        }
    }
    if (e) { close(s); return e; }
    *fd = s; return 0;
}
struct telnet_main { struct du_window window; struct du_ui ui; struct telnet_app app; };
static void quit(void *host) { du_window_close(&((struct telnet_main *)host)->window); }
static void title(void *host, const char *text)
{
    static char last[200]; struct telnet_main *m = host;
    if (strcmp(last, text)) { snprintf(last, sizeof(last), "%s", text); (void)du_window_set_title(&m->window, text); }
}
int main(int argc, char **argv)
{
    int channel = 3, test = 0; const char *host = NULL, *port = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "--channel-fd=", 13)) { char *end; long n = strtol(argv[i] + 13, &end, 10); if (!argv[i][13] || *end || n < 3 || n >= 128) return 2; channel = (int)n; }
        else if (!strcmp(argv[i], "--test=telnet")) test = 1;
        else if (argv[i][0] == '-' || (host && port)) return 2;
        else if (!host) host = argv[i]; else port = argv[i];
    }
    struct telnet_main *m = calloc(1, sizeof(*m)); if (!m) return 1;
    telnet_init(&m->app.s);
    char dir[256]; const char *data = profile_data(dir, sizeof(dir), "CiukiOS/Telnet", 1);   /* l10n-ignore */
    if (data) { snprintf(m->app.prefs_path, sizeof(m->app.prefs_path), "%s/telnet.cfg", data); (void)telnet_prefs_load(&m->app.s.prefs, m->app.prefs_path); }
    /* fx-gap61 (NW-10): the fixed-pitch faces of the font store; the window fits the chosen face. */
    telnet_font_init(&m->app.font); (void)telnet_font_scan(&m->app.font, "/System/fonts");   /* l10n-ignore: path */
    telnet_use_font(&m->app);
    struct du_rect grid = telnet_grid_box(&m->app);
    int width = grid.x + grid.w + 4 > TELNET_W ? grid.x + grid.w + 4 : TELNET_W, height = grid.y + grid.h + 28 > TELNET_H ? grid.y + grid.h + 28 : TELNET_H;
    if (du_window_open_resizable(&m->window, &m->ui, channel, width, height, _("Telnet - (None)"), 320, 200)) { fprintf(stderr, "telnet: desktop connection failed: %s\n", strerror(errno)); telnet_font_close(&m->app.font); free(m); return 1; }
    m->app.s.connect = native_connect; m->app.s.connect_ctx = (void *)&m->app.s.cancel;
    m->app.quit = quit; m->app.host = m; m->app.title = title; m->app.documents = profile_home();
    telnet_attach(&m->app, &m->ui);
    du_help_topic(&m->ui, "telnet");
    if (host) {
        unsigned number = port ? telnet_port_number(port) : 23;
        int e = number ? telnet_connect(&m->app.s, host, number, m->app.s.prefs.emulation == SCREEN_VT52 ? "vt52" : "vt100") : -EINVAL;   /* l10n-ignore */
        if (e) snprintf(m->app.s.message, sizeof(m->app.s.message), "%s", ciuki_strerror(-e));
    }
    du_timer_start(&m->ui, TV_TIMER, 20000000ull, 1);
    if (test) du_window_move(&m->window, 24, 48);
    int r = du_run(&m->window, NULL, NULL);
    telnet_disconnect(&m->app.s); telnet_log_stop(&m->app.s);
    du_window_destroy(&m->window); telnet_font_close(&m->app.font); free(m);
    return r < 0 ? 1 : 0;
}
