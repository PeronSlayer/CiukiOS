/* SPDX-License-Identifier: MIT
 * Production desktop in the parent; toolkit/application in a separate child.
 * SOCK_SEQPACKET + SCM_RIGHTS preserve FIFO and descriptor ownership. */
#include "desktop.h"
#include "popup_process.h"
#include "../../../apps/libdeskui/deskui.h"
#include <ciuki/channel.h>
#include <ciuki/surface.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static const char *scratch_dir;
int popup_send_error;
int ciuki_channel_pair(int fd[2]) { return socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fd); }
int ciuki_channel_send(int fd, const struct ciuki_message *input, uint32_t flags)
{
    if (popup_send_error) { errno = popup_send_error; return -1; }
    struct ciuki_message m = *input;
    m.sender_pid = (uint32_t)getpid(); m.sender_tid = m.sender_pid;
    char ancillary[CMSG_SPACE(4 * sizeof(int))] = {0};
    struct iovec iov = {&m, sizeof m}; struct msghdr msg = {.msg_iov = &iov, .msg_iovlen = 1};
    if (m.fd_count) {
        assert(m.fd_count <= 4); msg.msg_control = ancillary; msg.msg_controllen = CMSG_SPACE(m.fd_count * sizeof(int));
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(m.fd_count * sizeof(int)); memcpy(CMSG_DATA(c), m.fds, m.fd_count * sizeof(int));
    }
    return sendmsg(fd, &msg, MSG_NOSIGNAL | ((flags & DONTWAIT) ? MSG_DONTWAIT : 0)) == sizeof m ? 0 : -1;
}
int ciuki_channel_recv(int fd, struct ciuki_message *m, uint32_t flags)
{
    char ancillary[CMSG_SPACE(4 * sizeof(int))] = {0}; struct iovec iov = {m, sizeof *m};
    struct msghdr msg = {.msg_iov = &iov, .msg_iovlen = 1, .msg_control = ancillary, .msg_controllen = sizeof ancillary};
    ssize_t n = recvmsg(fd, &msg, (flags & DONTWAIT) ? MSG_DONTWAIT : 0);
    if (n <= 0) return (int)n;
    assert(n == sizeof *m && !(msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)));
    memset(m->fds, 0, sizeof m->fds); unsigned received = 0;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        assert(c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS);
        received = (unsigned)((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
        assert(received <= 4); memcpy(m->fds, CMSG_DATA(c), received * sizeof(int));
    }
    assert(received == m->fd_count); return 1;
}
int ciuki_surface_create(uint32_t w, uint32_t h, uint32_t format)
{
    char path[1024]; snprintf(path, sizeof path, "%s/popup-surface-XXXXXX", scratch_dir);
    int fd = mkstemp(path); if (fd < 0) return -1; unlink(path);
    struct ciuki_surface_info s = {sizeof s, w, h, w * 4, format, (w * h * 4 + 4095) & ~4095u};
    assert(!ftruncate(fd, 4096 + s.allocation_bytes)); assert(pwrite(fd, &s, sizeof s, 0) == sizeof s); return fd;
}
int ciuki_surface_info(int fd, struct ciuki_surface_info *s)
{ return pread(fd, s, sizeof *s, 0) == sizeof *s ? 0 : -1; }
void *ciuki_surface_map(int fd, int prot)
{ struct ciuki_surface_info s; if (ciuki_surface_info(fd, &s)) return MAP_FAILED; return mmap(NULL, s.allocation_bytes, prot, MAP_SHARED, fd, 4096); }
static int present(int display, int surface, const struct ciuki_rect *r)
{ (void)display; (void)surface; (void)r; return 0; }
static const struct desk_ops ops = {ciuki_channel_send, ciuki_surface_info, ciuki_surface_map, munmap, close, present};
struct command { enum popup_action action; int argument; };
struct popup_status popup_step(int fd, enum popup_action action, int argument)
{
    struct command c = {action, argument}; struct popup_status s;
    assert(write(fd, &c, sizeof c) == sizeof c);
    assert(read(fd, &s, sizeof s) == sizeof s); return s;
}
static struct desktop *desktop;
static void point(int x, int y)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_MOTION, .source = DESK_ACCESS_SOURCE, .value = x - desktop->mouse_x,
        .value2 = y - desktop->mouse_y, .monotonic_ns = desktop->now_ns}; desk_input(desktop, &e);
}
static void click(int x, int y, int button)
{
    point(x, y); struct ciuki_input_event e = {.type = CIUKI_INPUT_BUTTON, .code = button, .value = 1,
        .monotonic_ns = desktop->now_ns}; desk_input(desktop, &e); e.value = 0; desk_input(desktop, &e);
}
static int popup_slot(void)
{
    for (int i = 0; i < DESK_CLIENTS; i++) if (desktop->clients[i].window && desk_noactivate(&desktop->clients[i])) return i;
    return -1;
}
int popup_process_run(int (*client)(int, int), const char *scratch)
{
    scratch_dir = scratch; int wire[2], control[2]; assert(!ciuki_channel_pair(wire) && !ciuki_channel_pair(control));
    fflush(NULL); pid_t pid = fork(); assert(pid >= 0);
    if (!pid) {
        close(wire[0]); close(control[0]); int result = client(wire[1], control[1]);
        close(control[1]); return result;
    }
    close(wire[1]); close(control[1]);
    desktop = calloc(1, sizeof *desktop); assert(desktop); desk_init(desktop, &ops, 800, 600);
    desktop->now_ns = du_now(); desktop->pixels = calloc(800 * 600, 4); assert(desktop->pixels);
    desk_shell_enable(desktop);
    int anchor = desk_add_client(desktop, wire[0]); assert(anchor >= 0);
    for (;;) {
        struct command cmd; ssize_t n = read(control[0], &cmd, sizeof cmd);
        if (!n) break;
        assert(n == sizeof cmd); desktop->now_ns += cmd.action == POPUP_IDLE ? 1000000000ull : 1000000ull;
        struct ciuki_message m;
        while (desktop->clients[anchor].channel >= 0 && ciuki_channel_recv(wire[0], &m, DONTWAIT) == 1) desk_receive(desktop, anchor, &m);
        int p = popup_slot();
        if (cmd.action == POPUP_TRAY) {
            assert(desktop->sh.program_tray[0].window);
            struct desk_box b = desk_shell_tray_box(desktop); click(b.x + SH_TRAY_MARGIN + 4, b.y + 6, CIUKI_BUTTON_RIGHT);
        } else if (cmd.action == POPUP_SELECT) {
            assert(p >= 0); struct desk_box b = desk_content(&desktop->clients[p]);
            click(b.x + 35, b.y + 3 + cmd.argument * DU_MENU_ITEM_H + DU_MENU_ITEM_H / 2, CIUKI_BUTTON_LEFT);
        } else if (cmd.action == POPUP_OUTSIDE) click(2, 200, CIUKI_BUTTON_LEFT);
        else if (cmd.action == POPUP_ESC) {
            struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = DU_KEY_ESC, .value = 1, .monotonic_ns = desktop->now_ns};
            desk_input(desktop, &e); e.value = 0; desk_input(desktop, &e);
        } else if (cmd.action == POPUP_DISCONNECT && desktop->clients[anchor].channel >= 0) desk_drop_client(desktop, anchor);
        desk_heartbeat(desktop, desktop->now_ns);
        for (int i = 0; i < DESK_CLIENTS; i++) desk_flush(desktop, i);
        struct popup_status s = {.now = desktop->now_ns, .owner = desktop->clients[anchor].window};
        for (int i = 0; i < DESK_CLIENTS; i++) if (desktop->clients[i].window &&
            desktop->clients[i].v3_peer == (unsigned)anchor + 1 && desktop->clients[i].v3_id == 1) s.owner = 1;
        for (int i = 0; i < DESK_CLIENTS; i++) s.popups += desktop->clients[i].window && desk_noactivate(&desktop->clients[i]);
        assert(write(control[0], &s, sizeof s) == sizeof s);
    }
    if (desktop->clients[anchor].channel >= 0) desk_drop_client(desktop, anchor);
    close(control[0]); int status; assert(waitpid(pid, &status, 0) == pid);
    desk_render_release(desktop); /* Remaining shell caches have process lifetime. */
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
