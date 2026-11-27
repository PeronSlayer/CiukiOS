/* fx-ota ssh: pseudo-terminal emulation for Dropbear's pty requests.
 *
 * CiukiOS has no tty layer (no pty device, termios, SIGWINCH or job control;
 * docs/design/ciukios-update.md, SSH lane D5). A "pty" here is the pair of
 * kernel pipes the session gives to the shell as its stdin and merged
 * stdout/stderr, plus the window size the client sent, which the shell
 * receives in COLUMNS/LINES. The shell (/WINDOWS/COMMAND/ciuki-shell) knows it is on
 * such a terminal from CIUKI_PTY=1 and does the line discipline itself: echo,
 * backspace, Ctrl-C (ETX) to cancel a line or stop the running program,
 * Ctrl-D (EOT) on an empty line to exit, CR LF line ends.
 *
 * Dropbear's chansess keeps one `master` fd for both directions; the port
 * patch (svr-chansession.c) uses ciuki_ssh_spawn_command() and sets
 * channel->readfd/writefd to the two pipe ends, so `master` is only a handle
 * for the window size table below. tcgetattr/tcsetattr report ENOTTY: the
 * client's terminal modes (RFC 4254 8) are decoded and dropped.
 * SPDX-License-Identifier: MIT */
#include "ciuki_port.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define PTY_MAX 8
static struct { int used; int master; unsigned rows, cols, xpixel, ypixel; } ptys[PTY_MAX];
static int next_handle = 1000;

int ciuki_pty_open(int *master, int *slave, char *name, size_t namelen)
{
    for (unsigned i = 0; i < PTY_MAX; i++) {
        if (ptys[i].used) continue;
        ptys[i].used = 1;
        ptys[i].master = next_handle++;
        ptys[i].rows = 24; ptys[i].cols = 80; ptys[i].xpixel = ptys[i].ypixel = 0;
        *master = ptys[i].master;
        *slave = -1; /* the pipes are created when the command is spawned */
        if (name && namelen) snprintf(name, namelen, "/dev/pty%u", i);
        return 0;
    }
    errno = EAGAIN;
    return -1;
}

static int find(int master)
{
    for (unsigned i = 0; i < PTY_MAX; i++) if (ptys[i].used && ptys[i].master == master) return (int)i;
    return -1;
}

void ciuki_pty_close(int master)
{
    int i = find(master);
    if (i >= 0) memset(&ptys[i], 0, sizeof(ptys[i]));
}

void ciuki_pty_window(int master, unsigned rows, unsigned cols, unsigned xpixel, unsigned ypixel)
{
    int i = find(master);
    if (i < 0) return;
    if (rows) ptys[i].rows = rows;
    if (cols) ptys[i].cols = cols;
    ptys[i].xpixel = xpixel; ptys[i].ypixel = ypixel;
}

int ciuki_pty_window_get(int master, unsigned *rows, unsigned *cols)
{
    int i = find(master);
    if (i < 0) return -1;
    if (rows) *rows = ptys[i].rows;
    if (cols) *cols = ptys[i].cols;
    return 0;
}

/* No terminal attributes exist on a pipe pair. */
int tcgetattr(int fd, struct termios *out) { (void)fd; (void)out; errno = ENOTTY; return -1; }
int tcsetattr(int fd, int actions, const struct termios *in) { (void)fd; (void)actions; (void)in; errno = ENOTTY; return -1; }
speed_t cfgetispeed(const struct termios *t) { return t ? t->c_ispeed : 0; }
speed_t cfgetospeed(const struct termios *t) { return t ? t->c_ospeed : 0; }
int cfsetispeed(struct termios *t, speed_t speed) { if (t) t->c_ispeed = speed; return 0; }
int cfsetospeed(struct termios *t, speed_t speed) { if (t) t->c_ospeed = speed; return 0; }
