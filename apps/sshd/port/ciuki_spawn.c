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
#include <ciuki/runtime.h>
#include <ciuki/security.h>
#include <ciuki/spawn.h>
/* The installed SDK copy of ciuki/abi.h may predate the remote-session
 * operation (sdk/build_sdk.py reinstalls it with the kernel headers); the
 * value is frozen in the kernel header and tests/host/abi_layout_test.c. */
#ifndef CIUKI_SECURITY_SPAWN_REMOTE
#define CIUKI_SECURITY_SPAWN_REMOTE 16u
#endif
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

/* An end the kernel did not take: still open at its number (F_GETFD). */
static int still_ours(int fd) { return fcntl(fd, F_GETFD) >= 0; }

int ciuki_ssh_env_name_valid(const char *name)
{
    size_t n = name ? strlen(name) : 0;
    if (!n || n > 31) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return 0;
    }
    return 1;
}

/* Review item 2 (lead decision): the shell and every program it starts run
 * under the authenticated administrator's own credential, so the kernel's
 * file policy applies to the remote session exactly as at the console.
 * System call 101 operation CIUKI_SECURITY_SPAWN_REMOTE (SSH lineage only)
 * takes the account credential (uid, Administrators+Users) and a pipe-only
 * descriptor map; the kernel audits the start. */
static ciuki_pid_t spawn_as_administrator(uint32_t uid, const char *path, char *const argv[], char *const envp[],
                                          const struct ciuki_spawn_fd *fds, uint32_t count)
{
    struct ciuki_credential cred;
    memset(&cred, 0, sizeof(cred));
    cred.version = CIUKI_SECURITY_VERSION; cred.size = sizeof(cred);
    cred.uid = uid; cred.primary_gid = CIUKI_GID_USERS; cred.group_count = 2;
    cred.groups[0] = CIUKI_GID_ADMINISTRATORS; cred.groups[1] = CIUKI_GID_USERS;
    struct ciuki_spawn_args spawn;
    memset(&spawn, 0, sizeof(spawn));
    spawn.size = sizeof(spawn); spawn.path = (uint32_t)(uintptr_t)path; spawn.argv = (uint32_t)(uintptr_t)argv;
    spawn.envp = (uint32_t)(uintptr_t)envp; spawn.fd_list = (uint32_t)(uintptr_t)fds; spawn.fd_count = count;
    spawn.flags = CIUKI_SPAWN_NEW_GROUP;
    struct ciuki_security_args a;
    memset(&a, 0, sizeof(a));
    a.version = CIUKI_SECURITY_VERSION; a.size = sizeof(a); a.operation = CIUKI_SECURITY_SPAWN_REMOTE;
    a.credential_address = (uint32_t)(uintptr_t)&cred; a.spawn_address = (uint32_t)(uintptr_t)&spawn;
    if (ciuki_security(&a) < 0) return -1;
    return (ciuki_pid_t)a.result;
}

int ciuki_ssh_spawn_command(const char *shell, const char *command, char *const envp[],
                            int pty, uint32_t uid, struct ciuki_ssh_child *out)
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
    ciuki_pid_t pid = spawn_as_administrator(uid, shell, argv, envp, fds, 3);
    int saved = errno;
    /* CIUKI_SECURITY_SPAWN_REMOTE moves the child's ends (in[0], outp[1],
     * err[1]) out of this process (channel_endpoint_handoff): after a
     * success they are no longer ours and are not closed here. The kernel
     * hands them over only after the image is loaded (proc_spawn_remote), so
     * a refusal leaves them in our table, except when the final liveness
     * check fails after the handoff: then they closed with the discarded
     * child. This process is single-threaded, so an end still open at its
     * number is still ours; only those are closed. */
    if (pid < 0) {
        int child_ends[3] = {in[0], outp[1], err[1]};
        for (unsigned i = 0; i < 3; i++)
            if (child_ends[i] >= 0 && still_ours(child_ends[i])) close(child_ends[i]);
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
