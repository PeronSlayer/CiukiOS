/* SPDX-License-Identifier: MIT
 * /Programs/dcc: Direct Cable Connection (desktop client, protocol v2).
 * Usage: dcc [--channel-fd=N] [--test=dcc] */
#include "dcc.h"
#include "l10n.h"
#include "../desktop/protocol.h"
#include "../netshare/share.h"
#include <ciuki/net.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
struct dcc_main { struct du_window window; struct du_ui ui; struct dcc_app app; int udp; uint32_t serial; };
static int call(void *ctx, unsigned op, struct ciuki_dialup *r)
{ (void)ctx; return ciuki_dialup_control(op, r) ? -errno : 0; }
static int query(void *ctx, uint32_t peer, const uint8_t *data, size_t n)
{
    struct dcc_main *x = ctx;
    if (x->udp < 0) x->udp = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (x->udp < 0) return -errno;
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(137), .sin_addr = { .s_addr = peer } };
    return sendto(x->udp, data, n, 0, (const struct sockaddr *)&to, sizeof(to)) < 0 ? -errno : 0;
}
static int answer(void *ctx, uint8_t *data, size_t n)
{
    struct dcc_main *x = ctx; if (x->udp < 0) return -EAGAIN;
    ssize_t got = recv(x->udp, data, n, 0); return got < 0 ? -errno : (int)got;
}
static int open_host(void *ctx, const char *unc)
{
    struct dcc_main *x = ctx; struct ciuki_message m; size_t n = strlen(unc);
    desk_message(&m, DESK_LAUNCH, (unsigned)(21 + n));
    desk_put32(m.data + 4, ++x->serial); desk_put32(m.data + 8, 5); memcpy(m.data + 12, "files", 5);
    desk_put32(m.data + 17, (uint32_t)n); memcpy(m.data + 21, unc, n);
    return du_window_queue(&x->window, &m) ? -errno : 0;
}
/* Read-only look at the sharing record: File and Printer Sharing on? */
static int sharing(void *ctx)
{
    (void)ctx; struct ns_config *c = malloc(sizeof(*c)); if (!c) return -1;
    FILE *f = fopen(NS_CONFIG, "rb"); int result = 0;
    if (!f) result = errno == ENOENT ? 0 : -1;
    else { result = fread(c, 1, sizeof(*c), f) == sizeof(*c) && c->magic == 0x31534e43 && c->version == 2 ? (c->files || c->printers) : -1; fclose(f); }
    memset(c, 0, sizeof(*c)); free(c); return result;
}
static int settings_path(char *out, size_t cap)
{
    const char *home = getenv("HOME"); if (!home || !*home) return -ENOENT;
    int n = snprintf(out, cap, "%s/DCC.CFG", home); return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
static int load(void *ctx, char *out, size_t cap)
{
    (void)ctx; char path[512]; if (settings_path(path, sizeof(path))) return -ENOENT;
    FILE *f = fopen(path, "rb"); if (!f) return -errno;
    size_t n = fread(out, 1, cap, f); fclose(f); return (int)n;
}
static int save(void *ctx, const char *text)
{
    (void)ctx; char path[512], stage[540]; if (settings_path(path, sizeof(path))) return -ENOENT;
    snprintf(stage, sizeof(stage), "%s.new", path);
    FILE *f = fopen(stage, "wb"); if (!f) return -errno;
    size_t n = strlen(text); int e = fwrite(text, 1, n, f) == n ? 0 : -EIO;
    if (fflush(f) || fsync(fileno(f))) e = e ? e : -errno;
    if (fclose(f) && !e) e = -errno;
    if (!e && rename(stage, path)) e = -errno;
    if (e) remove(stage);
    return e;
}
static int close_request(struct du_window *w, void *user) { (void)w; return dcc_close(&((struct dcc_main *)user)->app); }
static void on_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct dcc_main *x = user; dcc_event(u, e, &x->app);
    if (e->type == DU_EV_ACTIVATE && e->id == DCC_CLOSE) du_window_close(&x->window);
}
int main(int argc, char **argv)
{
    int channel, test; const char *path;
    if (acc_args(argc, argv, "dcc", &channel, &test, &path) || path) return 2;
    struct dcc_main *x = calloc(1, sizeof(*x)); if (!x) return 1;
    x->udp = -1;
    static struct dcc_backend backend;
    backend = (struct dcc_backend){ call, query, answer, open_host, sharing, load, save, x };
    if (du_window_open(&x->window, &x->ui, channel, DCC_W, DCC_H, _("Direct Cable Connection"))) {
        fprintf(stderr, "dcc: desktop connection failed: %s\n", strerror(errno)); free(x); return 1;
    }
    du_help_topic(&x->ui, "network");
    x->window.close_request = close_request; x->window.user = x;
    dcc_attach(&x->app, &x->ui, &backend);
    x->ui.event = on_event; x->ui.user = x;
    if (test) du_window_move(&x->window, 24, 48);
    int r = du_run(&x->window, NULL, NULL);
    dcc_close(&x->app);
    if (x->udp >= 0) close(x->udp);
    du_window_destroy(&x->window); memset(x, 0, sizeof(*x)); free(x);
    return r < 0 ? 1 : 0;
}
