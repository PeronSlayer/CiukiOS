/* SPDX-License-Identifier: MIT
 * /Programs/welcome: Welcome to CiukiOS (fx-bc-ux1, BT-14).
 * Usage: welcome [--channel-fd=N] [--test=welcome]
 * The settings are the user's Desktop registry root (welcome_policy.h). */
#include "welcome.h"
#include "l10n.h"
#include "../desktop/protocol.h"
#include <ciuki/registry.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct welcome_main { struct du_window window; struct du_ui ui; struct welcome_app app; uint32_t serial; };
static int load(void *ctx, int *show, struct welcome_registration *r)
{
    (void)ctx;
    struct reg_root *root = reg_open_root("Desktop"); if (!root) return -errno;
    /* fx-animfluid round 5: the three reads from one snapshot (reg_hold); a
     * refused hold reads unheld, as before. */
    int held = !reg_hold(root);
    int value;
    if (!reg_get_bool(root, WELCOME_KEY, WELCOME_SHOW_VALUE, &value)) *show = !!value;
    size_t n = sizeof(r->owner);
    if (reg_get_string(root, WELCOME_REGISTRATION_KEY, WELCOME_OWNER_VALUE, r->owner, &n)) r->owner[0] = 0;
    n = sizeof(r->organization);
    if (reg_get_string(root, WELCOME_REGISTRATION_KEY, WELCOME_ORGANIZATION_VALUE, r->organization, &n)) r->organization[0] = 0;
    if (held) reg_release(root);
    reg_close_root(root); return 0;
}
static int save_show(void *ctx, int show)
{
    (void)ctx;
    struct reg_root *root = reg_open_root("Desktop"); if (!root) return -errno;
    int r = reg_set_bool(root, WELCOME_KEY, WELCOME_SHOW_VALUE, show) ? -errno : 0;
    reg_close_root(root); return r;
}
static int save_registration(void *ctx, const struct welcome_registration *reg)
{
    (void)ctx;
    struct reg_root *root = reg_open_root("Desktop"); if (!root) return -errno;
    int r = reg_set_string(root, WELCOME_REGISTRATION_KEY, WELCOME_OWNER_VALUE, reg->owner) ||
            reg_set_string(root, WELCOME_REGISTRATION_KEY, WELCOME_ORGANIZATION_VALUE, reg->organization) ? -errno : 0;
    reg_close_root(root); return r;
}
/* A DESK_LAUNCH request; the desktop admits only Welcome's fixed requests
 * (desk_welcome_launch). */
static int launch(void *ctx, const char *program, const char *argument)
{
    struct welcome_main *m = ctx;
    size_t length = strlen(program), n = strlen(argument);
    if (n > DESK_ARG_MAX) return -EINVAL;
    struct ciuki_message msg;
    desk_message(&msg, DESK_LAUNCH, (unsigned)(12 + length + 4 + n));
    if (!++m->serial) ++m->serial;
    desk_put32(msg.data + 4, m->serial); desk_put32(msg.data + 8, (uint32_t)length);
    memcpy(msg.data + 12, program, length);
    desk_put32(msg.data + 12 + length, (uint32_t)n); memcpy(msg.data + 16 + length, argument, n);
    return du_window_queue(&m->window, &msg) ? -errno : 0;
}
static void idle(void *user)
{
    struct welcome_main *m = user;
    if (m->app.closing) du_window_close(&m->window);
}
int main(int argc, char **argv)
{
    int channel, test; const char *path;
    if (acc_args(argc, argv, "welcome", &channel, &test, &path) || path) return 2;
    struct welcome_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    if (du_window_open(&m->window, &m->ui, channel, WELCOME_W, WELCOME_H, _("Welcome to CiukiOS"))) {
        fprintf(stderr, "welcome: desktop connection failed: %s\n", strerror(errno)); free(m); return 1;
    }
    static struct welcome_host host;
    host = (struct welcome_host){ .ctx = m, .load = load, .save_show = save_show, .save_registration = save_registration, .launch = launch };
    du_help_topic(&m->ui, "welcome-screen");
    welcome_attach(&m->app, &m->ui, &host);
    if (test) du_window_move(&m->window, 24, 40);
    int r = du_run(&m->window, idle, m);
    du_window_destroy(&m->window); free(m);
    return r < 0 ? 1 : 0;
}
