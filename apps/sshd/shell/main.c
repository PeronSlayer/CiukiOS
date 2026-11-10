/* fx-ota ssh: /WINDOWS/COMMAND/ciuki-shell entry point (see shell.h).
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include "l10n.h"
#include <ciuki/abi.h>
#include <ciuki/security.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

static int run_line(struct shell *s, char *line)
{
    char *argv[SHELL_ARGS_MAX];
    int argc = shell_split(line, argv, SHELL_ARGS_MAX);
    if (argc < 0) { shell_write(s, _("ciuki-shell: too many arguments\n")); return 2; }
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
     * else as well, SYSTEM included: the kernel's file policy must apply. */
    struct ciuki_credential self;
    memset(&self, 0, sizeof(self));
    bool member = false;
    if (ciuki_security_self(&self) == 0 && self.uid != CIUKI_UID_SYSTEM && !self.session_id)
        for (uint32_t i = 0; i < self.group_count && i < 8; i++) if (self.groups[i] == CIUKI_GID_ADMINISTRATORS) member = true;
    if (!member) {
        shell_audit(&s, "refused: not running under an administrator credential (uid=%u)", (unsigned)self.uid);  /* l10n-ignore */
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
        int status = run_line(&s, line);
        return status & 0xff;
    }
    if (argc >= 2 && strcmp(argv[1], "-i")) {
        fprintf(stderr, "usage: ciuki-shell [-c command]\n");
        return 2;
    }
    shell_audit(&s, "login shell%s", s.pty ? " (pty)" : "");  /* l10n-ignore */
    shell_printf(&s, _("CiukiOS remote shell. Administrator account %s. Type help for the commands.\n"), s.user);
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
