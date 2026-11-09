/* fx-ota ssh: Dropbear's two fork() points on CiukiOS, which has no fork or
 * exec (sdk/libciuki/excluded.c) but ciuki_spawn() with an explicit
 * descriptor map (system call 16; the Terminal's native_commands.c is the
 * model).
 *
 * 1. The listener accepts a connection and, instead of fork() +
 *    svr_session(), starts a second copy of the service image with the
 *    accepted socket as fd 0 and the pre-authentication pipe as fd 3:
 *    `sshd -i -2 3`. Dropbear's own inetd path then runs the session on
 *    fd 0 and closes fd 3 when the user authenticates (svr-auth.c), which
 *    the listener sees as the slot becoming free, exactly as upstream.
 *    Sockets and pipes are inheritable between SYSTEM processes
 *    (proc_inherit: same credential).
 * 2. The session starts the account's shell (or `shell -c command`) over
 *    pipes, the upstream noptycommand layout: stdin from infds, stdout to
 *    outfds, stderr to errfds or merged into stdout for a pty request. The
 *    environment is Dropbear's execchild list (USER, LOGNAME, HOME, SHELL,
 *    PATH, TERM, SSH_CONNECTION, ...) built by the patched chansession and
 *    extended here with the CiukiOS session facts the shell enforces:
 *    CIUKI_SSH_USER, CIUKI_SSH_ADMIN, CIUKI_PTY, COLUMNS, LINES.
 * The child keeps the service's SYSTEM credential (design D2); the shell
 * refuses administrator actions for non-administrator accounts.
 * SPDX-License-Identifier: MIT */
#include "ciuki_port.h"
#include <ciuki/abi.h>
#include <ciuki/spawn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

pid_t ciuki_ssh_spawn_session(const char *self_path, int socket_fd, int childpipe_fd)
{
    char pipe_arg[16];
    snprintf(pipe_arg, sizeof(pipe_arg), "%d", 3);
    char *argv[] = {"sshd", "-i", "-2", pipe_arg, "-R", "-F", NULL};
    char *envp[] = {NULL};
    struct ciuki_spawn_fd fds[] = {{socket_fd, 0}, {socket_fd, 1}, {-1, 2}, {childpipe_fd, 3}};
    (void)childpipe_fd;
    ciuki_pid_t pid = ciuki_spawn(self_path, argv, envp, fds, 4, CIUKI_SPAWN_NEW_GROUP);
    return pid < 0 ? -1 : (pid_t)pid;
}

static void set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
}

static void close_pair(int p[2])
{
    if (p[0] >= 0) close(p[0]);
    if (p[1] >= 0) close(p[1]);
}

int ciuki_ssh_spawn_command(const char *shell, const char *command, char *const envp[],
                            int pty, struct ciuki_ssh_child *out)
{
    int in[2] = {-1, -1}, outp[2] = {-1, -1}, err[2] = {-1, -1};
    if (!shell || !out) { errno = EINVAL; return -1; }
    memset(out, 0, sizeof(*out));
    out->in_fd = out->out_fd = out->err_fd = -1;
    if (pipe(in) || pipe(outp) || (!pty && pipe(err))) {
        int saved = errno;
        close_pair(in); close_pair(outp); close_pair(err);
        errno = saved;
        return -1;
    }
    const char *base = strrchr(shell, '/');
    base = base ? base + 1 : shell;
    char argv0[64];
    snprintf(argv0, sizeof(argv0), command ? "%s" : "-%s", base);
    char *argv[4] = {argv0, NULL, NULL, NULL};
    if (command) { argv[1] = "-c"; argv[2] = (char *)command; }
    struct ciuki_spawn_fd fds[] = {{in[0], 0}, {outp[1], 1}, {pty ? outp[1] : err[1], 2}};
    ciuki_pid_t pid = ciuki_spawn(shell, argv, envp, fds, 3, CIUKI_SPAWN_NEW_GROUP);
    int saved = errno;
    /* The child holds its own copies; the parent keeps the far ends only. */
    close(in[0]); close(outp[1]);
    if (err[1] >= 0) close(err[1]);
    if (pid < 0) {
        close(in[1]); close(outp[0]);
        if (err[0] >= 0) close(err[0]);
        errno = saved;
        return -1;
    }
    set_nonblock(in[1]); set_nonblock(outp[0]);
    if (err[0] >= 0) set_nonblock(err[0]);
    out->in_fd = in[1];
    out->out_fd = outp[0];
    out->err_fd = err[0];
    out->pid = (pid_t)pid;
    return 0;
}
