/* SPDX-License-Identifier: MIT
 * v2 toolkit popup lifetime across a process boundary. The tray callback's
 * menu opening is injected; private UI coverage also clicks the real icon. */
#include "popup_process.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <errno.h>
#include <poll.h>
#include <fcntl.h>
static struct du_window window;
static struct du_ui ui;
static int selected, poll_error;
int __real_poll(struct pollfd *, nfds_t, int);
int __wrap_poll(struct pollfd *fds, nfds_t n, int ms)
{
    if (poll_error) { errno = poll_error; poll_error = 0; return -1; }
    return __real_poll(fds, n, ms);
}
static void event(struct du_ui *u, const struct du_event *e, void *ctx)
{ (void)u; (void)ctx; if (e->type == DU_EV_ACTIVATE) selected = e->id; }
static struct popup_status pump(int control)
{
    struct popup_status s = {0};
    for (unsigned i = 0; i < 12; i++) {
        s = popup_step(control, POPUP_PUMP, 0);
        int r = du_window_turn(&window, s.now);
        if (r < 0) fprintf(stderr, "popup loop: error=%d\n", window.error);
        assert(r > 0 && !window.closed && !window.error);
        assert(!du_window_wait(&window, 0));
    }
    return s;
}
static int client(int channel, int control)
{
    assert(!du_window_open(&window, &ui, channel, 400, 260, "Tray fixture"));
    ui.event = event; pump(control);
    ui.dirty = 0;
    poll_error = EAGAIN; assert(!du_window_wait(&window, 0) && !poll_error && !window.closed);
    poll_error = ENOMEM; assert(!du_window_wait(&window, 0) && !poll_error && !window.closed);
    static const struct du_menu_item items[] = {{"Open", 10, 0, 0, 0}, {"Mute", 11, 0, 0, 0}, {"Quit", 12, 0, 0, 0}};
    for (int path = 0; path < 6; path++) {
        selected = 0; du_popup(&ui, items, 3, 200, 100, 0); assert(pump(control).popups == 1);
        if (path < 3) popup_step(control, POPUP_SELECT, path);
        else if (path == 3) popup_step(control, POPUP_OUTSIDE, 0);
        else if (path == 4) popup_step(control, POPUP_ESC, 0);
        else {
            for (int i = 0; i < 60; i++) { popup_step(control, POPUP_IDLE, 0); pump(control); }
            assert(ui.popup); /* Menus have no automatic expiry. */
            popup_step(control, POPUP_OUTSIDE, 0);
        }
        struct popup_status s = pump(control);
        fprintf(stderr, "toolkit path=%d popup=%d server-popups=%u owner=%d selected=%d\n", path, !!ui.popup, s.popups, s.owner, selected);
        assert(!ui.popup && !s.popups && s.owner);
        assert(selected == (path < 3 ? 10 + path : 0));
    }
    popup_send_error = EAGAIN;
    du_popup(&ui, items, 3, 200, 100, 0);
    assert(du_window_turn(&window, ui.now + 1) == 1 && window.count);
    int queued = -1;
    for (unsigned i = 0; i < window.count; i++) {
        struct ciuki_message *m = &window.tx[(window.head + i) % DU_TX_MAX];
        if (m->data[3] && m->data[1] == DESK_CREATE_WINDOW) queued = m->fds[0];
    }
    assert(queued >= 0);
    du_menu_close(&ui);
    assert(du_window_turn(&window, ui.now + 1) == 1 && !window.closed);
    assert(fcntl(queued, F_GETFD) >= 0); /* FIFO retains it after local free. */
    popup_send_error = 0; assert(!pump(control).popups);
    assert(fcntl(queued, F_GETFD) == -1 && errno == EBADF);
    popup_step(control, POPUP_DISCONNECT, 0);
    assert(!du_window_turn(&window, ui.now + 1) && window.closed);
    du_window_destroy(&window); puts("PASS separate-process toolkit tray popup: selections, outside, Esc, idle, reopen, backpressure and desktop loss"); return 0;
}
int main(int argc, char **argv) { setvbuf(stdout, NULL, _IOLBF, 0); assert(argc == 2); return popup_process_run(client, argv[1]); }
