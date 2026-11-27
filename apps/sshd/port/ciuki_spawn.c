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
 * The child runs under the authenticated administrator's own credential
 * (review item 2) as a member of this connection's REMOTE logon session
 * (fx-sshcmd, docs/design/ssh-admin.md 5.7).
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
/* fx-sshcmd (docs/design/ssh-admin.md 5.7): the REMOTE logon session, frozen
 * in the kernel header and tests/host/abi_layout_test.c; an older installed
 * SDK header lacks both the numbers and the record. */
#ifndef CIUKI_SECURITY_REMOTE_SESSION_CREATE
#define CIUKI_SECURITY_REMOTE_SESSION_CREATE 19u
#define CIUKI_SECURITY_REMOTE_SESSION_QUERY 21u
#define CIUKI_SECURITY_SESSION_KIND_REMOTE 2u
struct ciuki_security_remote {
    uint32_t version, size, session_id, kind, uid, state, creator_pid, members;
    uint32_t console_session_id, console_uid, started_ms_lo, started_ms_hi;
    char peer[48];
    uint32_t reserved[8];
};
#endif
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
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
/* fx-sshcmd: one REMOTE logon session per authenticated connection (this
 * process), created before its first shell or command and reused by later
 * channels while it is active. The kernel ends it when this connection
 * exits, when its last process exits (a later channel then creates a new
 * one) and at shut down. The peer is the client address of CIUKI_SSH_PEER. */
static uint32_t remote_session_id;
static int refusal_stage;   /* fx-sshfix L3: 1 the REMOTE session was refused, 2 the spawn */
static const char *env_value(char *const envp[], const char *name)
{
    size_t n = strlen(name);
    for (unsigned i = 0; envp && envp[i]; i++)
        if (!strncmp(envp[i], name, n) && envp[i][n] == '=') return envp[i] + n + 1;
    return NULL;
}
static void remote_template(struct ciuki_credential *cred, uint32_t uid)
{
    memset(cred, 0, sizeof(*cred));
    cred->version = CIUKI_SECURITY_VERSION; cred->size = sizeof(*cred);
    cred->uid = uid; cred->primary_gid = CIUKI_GID_USERS; cred->group_count = 2;
    cred->groups[0] = CIUKI_GID_ADMINISTRATORS; cred->groups[1] = CIUKI_GID_USERS;
}
/* fx-sshfix L3: true when the kernel knows the REMOTE session operations:
 * QUERY (21) of the caller's own session answers on any kernel since
 * fx-sshcmd; a kernel before it answers EINVAL for an unknown operation
 * (security.c: operation above the highest), as it may for a refused
 * CREATE, so the error of CREATE alone cannot tell the two apart. */
static int remote_sessions_known(void)
{
    struct ciuki_security_remote q;
    struct ciuki_security_args a;
    memset(&q, 0, sizeof(q)); memset(&a, 0, sizeof(a));
    a.version = CIUKI_SECURITY_VERSION; a.size = sizeof(a); a.operation = CIUKI_SECURITY_REMOTE_SESSION_QUERY;
    a.output_address = (uint32_t)(uintptr_t)&q; a.output_bytes = sizeof(q);
    if (ciuki_security(&a) >= 0) return 1;
    return !(errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP);
}
static void log_refusal(const char *what, uint32_t uid, int error)
{
    char line[160];
    snprintf(line, sizeof(line), "%s for uid=%u: %s (error %d)", what, (unsigned)uid, strerror(error), error);
    ciuki_ssh_log_line(LOG_WARNING, line);
}
/* 0: no session (sessionless spawn), > 0 the session id, -1 refused (errno). */
static long remote_session_for(uint32_t uid, char *const envp[])
{
    struct ciuki_security_args a;
    if (remote_session_id) {
        struct ciuki_security_remote q;
        memset(&q, 0, sizeof(q)); memset(&a, 0, sizeof(a));
        a.version = CIUKI_SECURITY_VERSION; a.size = sizeof(a); a.operation = CIUKI_SECURITY_REMOTE_SESSION_QUERY;
        a.session_id = remote_session_id; a.output_address = (uint32_t)(uintptr_t)&q; a.output_bytes = sizeof(q);
        if (ciuki_security(&a) >= 0 && q.kind == CIUKI_SECURITY_SESSION_KIND_REMOTE && q.uid == uid &&
            q.state == CIUKI_SECURITY_SESSION_ACTIVE) return (long)remote_session_id;
        remote_session_id = 0;   /* ended (its last process exited): a new one */
    }
    struct ciuki_credential cred; remote_template(&cred, uid);
    struct ciuki_security_remote in;
    memset(&in, 0, sizeof(in));
    in.version = 1; in.size = sizeof(in);
    const char *peer = env_value(envp, "CIUKI_SSH_PEER");
    if (peer) snprintf(in.peer, sizeof(in.peer), "%s", peer);
    memset(&a, 0, sizeof(a));
    a.version = CIUKI_SECURITY_VERSION; a.size = sizeof(a); a.operation = CIUKI_SECURITY_REMOTE_SESSION_CREATE;
    a.credential_address = (uint32_t)(uintptr_t)&cred; a.spawn_address = (uint32_t)(uintptr_t)&in;
    if (ciuki_security(&a) >= 0 && a.result) { remote_session_id = a.result; return (long)a.result; }
    int error = errno ? errno : EIO;
    if ((error == EINVAL || error == ENOSYS || error == EOPNOTSUPP) && !remote_sessions_known()) {
        /* A kernel without operation 19 (before fx-sshcmd): the round-1
         * sessionless remote credential, as before. */
        char line[128];
        snprintf(line, sizeof(line), "remote session not available (operation unknown): sessionless remote shell for uid=%u", (unsigned)uid);
        ciuki_ssh_log_line(LOG_WARNING, line);
        return 0;
    }
    /* fx-sshfix L3: a kernel that knows the operation refused it (account,
     * limit, record): never a silent sessionless shell; the client is told
     * (ciuki_ssh_spawn_command). */
    log_refusal("remote session refused", uid, error);
    refusal_stage = 1;
    errno = error;
    return -1;
}

static ciuki_pid_t spawn_into(uint32_t uid, long session, const char *path, char *const argv[], char *const envp[],
                              const struct ciuki_spawn_fd *fds, uint32_t count)
{
    struct ciuki_credential cred; remote_template(&cred, uid);
    struct ciuki_spawn_args spawn;
    memset(&spawn, 0, sizeof(spawn));
    spawn.size = sizeof(spawn); spawn.path = (uint32_t)(uintptr_t)path; spawn.argv = (uint32_t)(uintptr_t)argv;
    spawn.envp = (uint32_t)(uintptr_t)envp; spawn.fd_list = (uint32_t)(uintptr_t)fds; spawn.fd_count = count;
    spawn.flags = CIUKI_SPAWN_NEW_GROUP;
    struct ciuki_security_args a;
    memset(&a, 0, sizeof(a));
    a.version = CIUKI_SECURITY_VERSION; a.size = sizeof(a); a.operation = CIUKI_SECURITY_SPAWN_REMOTE;
    a.credential_address = (uint32_t)(uintptr_t)&cred; a.spawn_address = (uint32_t)(uintptr_t)&spawn;
    a.session_id = (uint32_t)session;   /* a member of this connection's REMOTE session (0: sessionless) */
    if (ciuki_security(&a) < 0) return -1;
    return (ciuki_pid_t)a.result;
}
/* fx-sshfix L2: the session can end between the check in
 * remote_session_for and the spawn (its last process exited, PID 1's poll
 * ended it): the kernel answers ESRCH and the spawn is tried once more in a
 * fresh session. */
static ciuki_pid_t spawn_as_administrator(uint32_t uid, const char *path, char *const argv[], char *const envp[],
                                          const struct ciuki_spawn_fd *fds, uint32_t count)
{
    for (unsigned attempt = 0; ; attempt++) {
        long session = remote_session_for(uid, envp);
        if (session < 0) return -1;
        ciuki_pid_t pid = spawn_into(uid, session, path, argv, envp, fds, count);
        if (pid >= 0) return pid;
        int error = errno;
        if (error == ESRCH && session > 0 && !attempt) {
            char line[128];
            snprintf(line, sizeof(line), "remote session %ld ended before the spawn: retrying in a new session", session);
            ciuki_ssh_log_line(LOG_INFO, line);
            if (remote_session_id == (uint32_t)session) remote_session_id = 0;
            continue;
        }
        log_refusal("remote spawn refused", uid, error);
        refusal_stage = 2;
        errno = error;
        return -1;
    }
}
/* fx-sshfix L3: the text the client receives when its shell or command
 * cannot start; the Dropbear port (0001-ciukios-port.patch ciuki_command)
 * sends it as one SSH_MSG_CHANNEL_EXTENDED_DATA on the stderr stream before
 * the channel request fails (RFC 4254 5.2 and 6.5). No process is started
 * for it: the SSH service's SYSTEM lineage never runs a program for the
 * client (review B). */
int ciuki_ssh_refusal_text(int error, int pty, char *out, size_t cap)
{
    if (!out || !cap) return -1;
    const char *what = refusal_stage == 1 ? "the remote logon session was refused" : "the remote shell could not start";
    int n = snprintf(out, cap, "CiukiOS: %s: %s (error %d).%s", what, strerror(error), error, pty ? "\r\n" : "\n");
    return n < 0 || (size_t)n >= cap ? -1 : n;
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
    refusal_stage = 0;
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
