/* fx-ota ssh: /WINDOWS/COMMAND/ciuki-shell entry point (see shell.h).
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include "l10n.h"
#include "remote_commands.h"
#include <ciuki/spawn.h>
#include <errno.h>
#include <sys/wait.h>
#include <ciuki/abi.h>
#include <ciuki/security.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
/* fx-sshcmd (docs/design/ssh-admin.md 5.7): the REMOTE logon session; an
 * older installed SDK header lacks the numbers and the record. */
#ifndef CIUKI_SECURITY_REMOTE_SESSION_QUERY
#define CIUKI_SECURITY_REMOTE_SESSION_QUERY 21u
#define CIUKI_SECURITY_SESSION_KIND_REMOTE 2u
struct ciuki_security_remote {
    uint32_t version, size, session_id, kind, uid, state, creator_pid, members;
    uint32_t console_session_id, console_uid, started_ms_lo, started_ms_hi;
    char peer[48];
    uint32_t reserved[8];
};
#endif

/* fx-sshcmd: true when self's session is an active REMOTE logon session of
 * the same user (the SSH service creates one per connection); the kernel
 * answers, never the environment. */
static bool remote_session_member(const struct ciuki_credential *self)
{
    struct ciuki_security_remote q;
    struct ciuki_security_args a;
    memset(&q, 0, sizeof(q)); memset(&a, 0, sizeof(a));
    a.version = CIUKI_SECURITY_VERSION; a.size = sizeof(a); a.operation = CIUKI_SECURITY_REMOTE_SESSION_QUERY;
    a.output_address = (uint32_t)(uintptr_t)&q; a.output_bytes = sizeof(q);
    return ciuki_security(&a) >= 0 && q.kind == CIUKI_SECURITY_SESSION_KIND_REMOTE && q.session_id == self->session_id &&
           q.uid == self->uid && q.state == CIUKI_SECURITY_SESSION_ACTIVE;
}

void shell_audit(const struct shell *s, const char *format, ...)
{
    char text[400];
    int n = snprintf(text, sizeof(text), "shell user=%s peer=%s admin=%u ", s->user, s->peer, s->admin ? 1u : 0u);  /* l10n-ignore */
    if (n < 0 || (size_t)n >= sizeof(text)) return;
    va_list ap;
    va_start(ap, format);
    vsnprintf(text + n, sizeof(text) - (size_t)n, format, ap);
    va_end(ap);
    ciuki_ssh_log_line(6, text);
}

static unsigned env_unsigned(const char *name, unsigned fallback)
{
    const char *v = getenv(name);
    if (!v || !*v) return fallback;
    char *end;
    unsigned long value = strtoul(v, &end, 10);
    return *end || !value || value > 1000 ? fallback : (unsigned)value;
}

extern char **environ;

/* fx-sshcmd: a command line ciuki-shell does not own (remote_commands.h) runs
 * in the command interpreter, /WINDOWS/COMMAND/cmd, with the session's
 * descriptors: `cmd /C line` for one command, `cmd` for the interactive
 * prompt. The interpreter is the Terminal window's engine; it audits each
 * line it reads and sends the remote-session commands back here. Returns the
 * interpreter's exit status, or -1 when it could not start (the caller then
 * keeps the built-in behaviour). */
static int run_interpreter(struct shell *s, const char *line)
{
    char *argv[] = {(char *)"cmd", (char *)(line ? "/C" : NULL), (char *)line, NULL};   /* l10n-ignore */
    struct ciuki_spawn_fd fds[] = {{0, 0}, {1, 1}, {2, 2}};
    ciuki_pid_t pid = ciuki_spawn(SSH_CMD_PATH, argv, environ, fds, 3, 0);
    if (pid < 0) {
        shell_audit(s, "cmd unavailable: %s", ciuki_strerror(errno));  /* l10n-ignore */
        return -1;
    }
    int status = 0;
    for (;;) {
        pid_t r = waitpid((pid_t)pid, &status, 0);
        if (r == (pid_t)pid) break;
        if (r < 0 && errno == EINTR) continue;
        return 1;
    }
    return WIFEXITED(status) ? (int)WEXITSTATUS(status) : 128 + (int)WTERMSIG(status);
}

static int run_line(struct shell *s, char *line)
{
    char *argv[SHELL_ARGS_MAX];
    /* fx-sshchk item 8: an scp client's line keeps its path whole ("/Program Files", C:\Games) */
    const char *w = line; while (*w == ' ' || *w == '\t') w++;
    if ((w[0] | 0x20) == 's' && (w[1] | 0x20) == 'c' && (w[2] | 0x20) == 'p' && (w[3] == ' ' || w[3] == '\t')) {
        int n = shell_scp_split(line, argv, SHELL_ARGS_MAX);
        if (n < 0) { shell_write(s, _("ciuki-shell: too many arguments\n")); return 2; }
        return shell_scp_command(s, n, argv);
    }
    int argc = shell_split(line, argv, SHELL_ARGS_MAX);
    if (argc < 0) { shell_write(s, _("ciuki-shell: invalid quoting or too many arguments\n")); return 2; }
    if (!argc) return 0;
    return shell_execute(s, argc, argv);
}

int main(int argc, char **argv)
{
    struct shell s = {0};
    const char *user = getenv("CIUKI_SSH_USER"), *admin = getenv("CIUKI_SSH_ADMIN"), *pty = getenv("CIUKI_PTY"),
               *peer = getenv("CIUKI_SSH_PEER");
    s.user = user && *user ? user : "?";
    s.peer = peer && *peer ? peer : "-";
    s.admin = admin && !strcmp(admin, "1");
    s.pty = pty && !strcmp(pty, "1");
    s.columns = env_unsigned("COLUMNS", 80);
    s.lines = env_unsigned("LINES", 24);
    signal(SIGPIPE, SIG_IGN);
    /* The service authenticates enabled administrator accounts only
     * (ciuki_auth.c) and starts this shell under that account's own kernel
     * credential (CIUKI_SECURITY_SPAWN_REMOTE). The shell refuses anything
     * else as well, SYSTEM included: the kernel's file policy must apply.
     * fx-sshcmd: the credential is sessionless (round 1, older kernel) or a
     * member of the connection's REMOTE logon session, never a console one. */
    struct ciuki_credential self;
    memset(&self, 0, sizeof(self));
    bool member = false;
    if (ciuki_security_self(&self) == 0 && self.uid != CIUKI_UID_SYSTEM &&
        (!self.session_id || remote_session_member(&self)))
        for (uint32_t i = 0; i < self.group_count && i < 8; i++) if (self.groups[i] == CIUKI_GID_ADMINISTRATORS) member = true;
    if (!member) {
        shell_audit(&s, "refused: not running under an administrator credential (uid=%u session=%u)", (unsigned)self.uid,  /* l10n-ignore */
                    (unsigned)self.session_id);
        shell_write(&s, _("ciuki-shell: must run under the authenticated administrator's credential\n"));
        return 126;
    }
    if (!s.admin) {
        shell_audit(&s, "refused: not an administrator account");  /* l10n-ignore */
        shell_write(&s, _("ciuki-shell: administrator account required\n"));
        return 126;
    }
    if (argc >= 3 && !strcmp(argv[1], "-c")) {
        char line[SHELL_LINE_MAX];
        snprintf(line, sizeof(line), "%s", argv[2]);
        shell_audit(&s, "exec %s", line);  /* l10n-ignore */
        char word[64];
        int words = ssh_remote_first_word(line, word, sizeof(word));
        if (words && !ssh_remote_command(word, words)) {
            int status = run_interpreter(&s, line);
            if (status >= 0) return status & 0xff;
        }
        int status = run_line(&s, line);
        return status & 0xff;
    }
    if (argc >= 2 && strcmp(argv[1], "-i")) {
        fprintf(stderr, "usage: ciuki-shell [-c command]\n");
        return 2;
    }
    shell_audit(&s, "login shell%s", s.pty ? " (pty)" : "");  /* l10n-ignore */
    shell_printf(&s, _("CiukiOS remote shell. Administrator account %s. Type help for the commands.\n"), s.user);
    /* fx-sshcmd: the session's prompt is the command interpreter's; the loop
     * below remains for an image without it. */
    if (run_interpreter(&s, NULL) >= 0) { shell_audit(&s, "logout"); return 0; }  /* l10n-ignore */
    char line[SHELL_LINE_MAX];
    while (!s.quit) {
        shell_printf(&s, "%s@ciuki# ", s.user);
        int n = shell_read_line(&s, line, sizeof(line));
        if (n == -1) break;
        if (n == -2) continue;
        if (!n) continue;
        shell_audit(&s, "cmd %s", line);  /* l10n-ignore */
        s.status = run_line(&s, line);
        if (s.status && !s.quit) shell_printf(&s, "[exit %d]\n", s.status);
    }
    shell_audit(&s, "logout");
    return 0;
}
