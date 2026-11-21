/* SPDX-License-Identifier: MIT
 * fx-sshcmd: /WINDOWS/COMMAND/cmd, the command interpreter without a window
 * (console.h). The SSH session runs it for every command line ciuki-shell
 * does not own (apps/sshd/shell/remote_commands.h); it can also run on any
 * pair of descriptors. The providers are the Terminal window's (providers.c)
 * except the desktop requests, which a session without the console desktop
 * makes directly to the kernel, as the remote shell always did:
 *   power   ciuki_power (SHUTDOWN, REBOOT); an administrator's Stand by
 *           and Hibernate: ciuki_power_system, the system power request
 *           (fx-sshfix round 2), in every console state
 *   kill    ciuki_proc_terminate, refused for a SYSTEM process that this
 *           session did not start (ciuki-stop's rule), audited
 *   volume and START go to the console desktop through the same-user
 *           console bridge (settings.c); DOS programs need the desktop (refused).
 * In a remote session (CIUKI_SSH_USER set by the SSH service) every command
 * line and every refusal is audited in the kernel log with the remote shell's
 * prefix, and the remote-session commands (ciuki-status, ciuki-update, scp,
 * ...) run through `ciuki-shell -c`, unchanged. */
#include "console.h"
#include "l10n.h"
#include "settings.h"
#include "../sshd/shell/remote_commands.h"
#include <ciuki/abi.h>
#include <ciuki/power.h>
#include <ciuki/proc.h>
#include <ciuki/runtime.h>
#include <ciuki/security.h>
#include <ciuki/spawn.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;

struct session { const char *user, *peer; int remote, admin, help_guard; };

static void audit_text(const struct session *s, const char *text)
{
    char line[CIUKI_DEBUG_WRITE_MAX + 1];
    int n = snprintf(line, sizeof(line), "[sshd] shell user=%s peer=%s admin=%d %s", s->user, s->peer, s->admin, text);   /* l10n-ignore */
    if (n < 0) return;
    if ((size_t)n > CIUKI_DEBUG_WRITE_MAX) n = CIUKI_DEBUG_WRITE_MAX;
    for (int i = 0; i < n; i++) if ((unsigned char)line[i] < 0x20) line[i] = '.';   /* control bytes never reach the log */
    (void)ciuki_syscall(CIUKI_SYS_DEBUG_WRITE, (uint32_t)(uintptr_t)line, (uint32_t)n, 0, 0, 0, 0);
}
static void audit(void *ctx, const char *text)
{
    struct term_console *c = ctx; const struct session *s = c->owner;
    if (s->remote) audit_text(s, text);
}
static int power(void *ctx, unsigned action) { (void)ctx; return ciuki_power(action) ? -errno : 0; }
/* fx-sshfix round 2: an administrator's Stand by and Hibernate go to the
 * system power manager (call 73 SYSTEM), whatever the console's state. */
static int power_system(void *ctx, struct ciuki_power_system *r) { (void)ctx; return ciuki_power_system(r) ? -errno : 0; }

/* True when pid descends from this interpreter (at most 8 parents). */
static int descendant(uint32_t pid)
{
    size_t bytes = sizeof(struct ciuki_proc_system) + CIUKI_PROCESS_MAX * sizeof(struct ciuki_proc_record);
    uint8_t *buffer = calloc(1, bytes);
    if (!buffer) return 0;
    int n = ciuki_proc_list(buffer, (uint32_t)bytes);
    const struct ciuki_proc_record *r = (const struct ciuki_proc_record *)(buffer + sizeof(struct ciuki_proc_system));
    uint32_t me = (uint32_t)getpid(), at = pid;
    for (unsigned hop = 0; n > 0 && hop < 8 && at && at != me; hop++) {
        uint32_t parent = 0;
        for (int i = 0; i < n; i++) if (r[i].pid == at) { parent = r[i].ppid; break; }
        at = parent;
    }
    free(buffer);
    return at == me && pid != me;
}
static int kill_process(void *ctx, uint32_t pid)
{
    struct term_console *c = ctx; const struct session *s = c->owner;
    struct ciuki_credential cred; memset(&cred, 0, sizeof(cred));
    char text[96];
    if (!descendant(pid) && (ciuki_security_process(pid, &cred) != 0 || cred.uid == CIUKI_UID_SYSTEM)) {
        snprintf(text, sizeof(text), "refused stop pid=%u: SYSTEM process or unknown credential", (unsigned)pid);   /* l10n-ignore */
        if (s->remote) audit_text(s, text);
        return -EPERM;
    }
    snprintf(text, sizeof(text), "stop pid=%u", (unsigned)pid);   /* l10n-ignore */
    if (s->remote) audit_text(s, text);
    return ciuki_proc_terminate((ciuki_pid_t)pid, SIGTERM, -1) ? -errno : 0;
}
/* fx-sshcmd round 2: START and the volume go to the console desktop through
 * the same-user console bridge (settings.c, apps/desktop/console_bridge.h):
 * the program opens in the console session by the Start menu's path, the
 * volume changes as Volume Control's; refused, with the reason, when nobody
 * or another user is logged on at the console. */
static int launch(void *ctx, const char *name, const char *path)
{
    int r = term_console_launch(&((struct term_console *)ctx)->t, name, path);
    return r < 0 ? r : 0;
}
static int volume(void *ctx, uint32_t l, uint32_t r, uint32_t mute)
{
    return term_console_volume(&((struct term_console *)ctx)->t, l, r, mute);
}
static int wait_child(ciuki_pid_t pid)
{
    int status = 0;
    for (;;) {
        pid_t r = waitpid((pid_t)pid, &status, 0);
        if (r == (pid_t)pid) break;
        if (r < 0 && errno == EINTR) continue;
        return 1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
/* A remote-session command: `ciuki-shell -c line`. On the terminal itself it
 * gets the session's descriptors (its console relay, CR LF and Ctrl+C stay as
 * they were); inside a pipe or a redirection it runs as a program whose
 * output the line captures, without the pty conversions. */
static int remote(struct terminal *t, const char *line, int *status)
{
    struct term_console *c = (struct term_console *)t; struct session *s = c->owner;
    if (!s->remote) return 0;
    char word[64]; int words = ssh_remote_first_word(line, word, sizeof(word));
    if (ssh_remote_same(word, "logout") || ssh_remote_same(word, "quit")) {   /* the remote shell's names for EXIT */
        t->quit = 1; *status = 0; return 1;
    }
    if ((ssh_remote_same(word, "help") || ssh_remote_same(word, "?")) && words == 1 && !s->help_guard) {
        s->help_guard = 1; (void)term_command(t, "HELP"); s->help_guard = 0;
        term_write(t, _("\nRemote session commands (ciuki-shell):\n"));
    } else if (!ssh_remote_command(word, words)) return 0;
    char *argv[] = {(char *)SSH_SHELL_PATH, (char *)"-c", (char *)line, NULL};
    if (ssh_remote_same(word, "help") || ssh_remote_same(word, "?")) argv[2] = (char *)"ciuki-help";
    if (t->capture || t->in_data || t->in_finite) {
        (void)term_setenv(t, "CIUKI_PTY", "0");
        int r = t->host.run ? t->host.run(t, 3, argv) : -ENOSYS;
        (void)term_setenv(t, "CIUKI_PTY", NULL);
        *status = r;
        return 1;
    }
    argv[0] = (char *)"ciuki-shell";   /* l10n-ignore */
    struct ciuki_spawn_fd fds[] = {{c->in, 0}, {c->out, 1}, {c->out, 2}};
    ciuki_pid_t pid = ciuki_spawn(SSH_SHELL_PATH, argv, environ, fds, 3, 0);
    if (pid < 0) { *status = -errno; return 1; }
    *status = wait_child(pid);
    return 1;
}
static unsigned env_flag(const char *name) { const char *v = getenv(name); return v && !strcmp(v, "1"); }
int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    struct session s = {0};
    const char *user = getenv("CIUKI_SSH_USER"), *peer = getenv("CIUKI_SSH_PEER");
    s.remote = user && *user;
    s.user = s.remote ? user : "-";
    s.peer = peer && *peer ? peer : "-";
    s.admin = (int)env_flag("CIUKI_SSH_ADMIN");
    struct term_console *c = calloc(1, sizeof(*c));
    if (!c) return 1;
    c->owner = &s;
    struct term_host h = {0};
    term_native_providers(&h);
    h.power = power; h.kill = kill_process; h.launch = launch; h.volume = volume; h.audit = audit; h.remote = remote;
    if (s.remote && s.admin) h.power_system = power_system;   /* the kernel checks the authority again */
    int pty = s.remote ? (int)env_flag("CIUKI_PTY") : term_io_terminal(0);
    if (term_console_open(c, &h, 0, 1, pty)) { free(c); return 1; }
    c->banner = !s.remote;   /* the SSH session's ciuki-shell has greeted the user */
    int status = term_console_main(c, argc, argv);
    term_console_close(c);
    free(c);
    return status;
}
