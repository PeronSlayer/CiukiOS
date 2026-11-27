/* fx-ota ssh: the shell's built-in commands and the administrator rule.
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include "l10n.h"
#include <ciuki/abi.h>
#include <ciuki/power.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define IS(name) shell_name_equal(c, name)
#include <sys/stat.h>
#include <unistd.h>

/* fx-sshcmd: the commands this shell owns (remote_commands.h); every other
 * command line runs in the command prompt (cmd), whose HELP ends with this list. */
static const char help_text[] =
    N_("CiukiOS remote session commands\n"
    "  whoami                    the account and its authority\n"
    "  ciuki-status              image/build identity, installed identity, uptime, network\n"
    "  ciuki-logs [list|boot|boot1|boot2|ssh|<name>]   BOOT*.LOG and the system logs\n"
    "  ciuki-update <args>       the CiukiOS Update command (stage|status|confirm|cancel|rollback|trial)\n"
    "  ciuki-run <program> [args]  start an installed command or program and relay\n"
    "                            its console (Ctrl-C stops it)\n"
    "  ciuki-run --list          the tools and programs; ciuki-ps lists the running processes\n"
    "  ciuki-ps --wait|--blocked the kernel's task-state dump (every task, or the blocked ones)\n"
    "  ciuki-stop <pid|name>     end a process\n"
    "  ciuki-screenshot <file>   save the panel as a 24-bit BMP\n"
    "  ciuki-areatest run|start|wait|report|status|shots|cancel   the area self-test (trial machines;\n"
    "                            report and screenshots in Documents > SelfTest)\n"
    "  reboot (ciuki-reboot)     restart the machine now  shutdown   power off now\n"
    "Every other command is the CiukiOS command prompt's (HELP, DIR, COPY, TASKLIST, SHUTDOWN /R /T 60,\n"
    "SYSTEMINFO, TZUTIL, REG, ...; command /? for its help); exit ends the session.\n"
    "The session runs under your administrator account: the kernel refuses SECRET system paths and\n"
    "writes to SEALED ones, as at the console (system files change only through ciuki-update).\n"
    "scp and ciuki-screenshot read and write wherever your account may (C:\\ as C$), protected paths excepted.\n"
    "No network access in a remote session (sockets and network paths need a console session; beta).\n");

static int protected_path(struct shell *s, const char *what, const char *path)
{
    shell_printf(s, _("%s: %s: protected system path (use ciuki-update for system files, ciuki-logs for logs)\n"), what, path);
    shell_audit(s, "refused %s %s", what, path);  /* l10n-ignore */
    return 126;
}

static int cmd_dir(struct shell *s, const char *path)
{
    if (!shell_path_readable(path)) return protected_path(s, "dir", path);
    DIR *d = opendir(path);
    if (!d) { shell_printf(s, _("dir: %s: %s\n"), path, ciuki_strerror(errno)); return 1; }
    struct dirent *e;
    unsigned count = 0;
    while ((e = readdir(d))) {
        char full[512];
        struct stat st;
        snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (stat(full, &st) == 0 && (st.st_mode & S_IFDIR)) shell_printf(s, "%12s  %s/\n", "<DIR>", e->d_name) /* l10n-ignore */;
        else if (stat(full, &st) == 0) shell_printf(s, "%12lld  %s\n", (long long)st.st_size, e->d_name);
        else shell_printf(s, "%12s  %s\n", "?", e->d_name);
        count++;
    }
    closedir(d);
    shell_printf(s, P_("%u entry\n", "%u entries\n", count), count);
    return 0;
}

static int cmd_type(struct shell *s, const char *path)
{
    if (!shell_path_readable(path)) return protected_path(s, "type", path);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { shell_printf(s, _("type: %s: %s\n"), path, ciuki_strerror(errno)); return 1; }
    static char buffer[4096];
    ssize_t n;
    bool first = true;
    while ((n = read(fd, buffer, sizeof(buffer) - 1)) > 0) {
        if (first && memchr(buffer, 0, (size_t)n)) {
            close(fd);
            shell_printf(s, _("type: %s: binary file (use scp)\n"), path);
            return 1;
        }
        first = false;
        /* bytes, not a C string: a NUL later in the file does not stop the copy */
        for (ssize_t i = 0; i < n; i++) if (!buffer[i]) buffer[i] = '.';
        buffer[n] = 0;
        shell_write(s, buffer);
    }
    close(fd);
    shell_write(s, "\n");
    return 0;
}

/* The client's scp server side: `scp -t <dir>` (upload) or `-f <path>`
 * (download). scp runs under the administrator's credential, so the kernel
 * refuses protected paths; paths.c refuses them first with a message
 * (fx-sshchk item 8 and round 3 decision 3: downloads and uploads,
 * recursive ones too, wherever the administrator may read or write). Every spelling
 * reaches this check: SCP, ciuki-run scp, ciuki-run SCP. The path is the
 * last word (shell_scp_split keeps "/Program Files" whole) in cmd's
 * namespace (shell_scp_path: C:\Games, ~/Documents); scp gets its POSIX
 * form. */
int shell_scp_command(struct shell *s, int argc, char *argv[])
{
    const char *path, *why;
    char converted[512];
    if (!s->admin) { shell_printf(s, _("%s: administrator account required\n"), argv[0]); return 126; }
    if (argc >= 2 && argv[argc - 1][0] != '-') {
        if (shell_scp_path(argv[argc - 1], converted, sizeof(converted))) {
            shell_printf(s, _("scp: refused: %s\n"), _("invalid path (.. or no home folder)"));
            shell_audit(s, "refused scp invalid path");  /* l10n-ignore */
            return 126;
        }
        argv[argc - 1] = converted;
    }
    if (!shell_scp_allowed(argc - 1, argv + 1, &path, &why)) {
        shell_printf(s, _("scp: refused: %s\n"), _(why));
        shell_audit(s, "refused scp %s", why);  /* l10n-ignore */
        return 126;
    }
    shell_audit(s, "scp %s %s", argv[1], path);  /* l10n-ignore */
    return shell_run_program(s, "scp", argc - 1, argv + 1, false);
}

static int power(struct shell *s, uint32_t action, const char *what)
{
    shell_audit(s, "%s requested", what);
    shell_printf(s, _("%s: requested\n"), what);
    if (ciuki_power(action) < 0) {
        shell_printf(s, "%s: %s\n", what, ciuki_strerror(errno));
        return 1;
    }
    s->quit = true;
    return 0;
}

int shell_execute(struct shell *s, int argc, char *argv[])
{
    const char *c = argv[0];
    /* fx-sshchk item 8: scp's path may be a drive letter path (C:\\x); its own checks follow the conversion */
    if (IS("scp")) return shell_scp_command(s, argc, argv);
    if (IS("ciuki-run") && argc > 1 && shell_name_equal(argv[1], "scp")) return shell_scp_command(s, argc - 1, argv + 1);
    /* Program arguments are data, as in Run (URLs, switches and DOS paths).
     * Other built-ins retain their early path restrictions. SCP above still
     * applies its own path checks. The kernel credential is the boundary. */
    for (int i = 1; i < argc; i++)
        if (!IS("ciuki-run") && !shell_argument_clean(argv[i])) {
            shell_printf(s, _("%s: argument %d refused (\\, : or ..)\n"), c, i);
            shell_audit(s, "refused argument %s", c);  /* l10n-ignore */
            return 126;
        }
    if (IS("help") || IS("?") || IS("ciuki-help")) { shell_write(s, _(help_text)); return 0; }
    if (IS("exit") || IS("logout") || IS("quit")) { s->quit = true; return 0; }
    if (IS("whoami")) {
        shell_printf(s, _("%s (%s) from %s\n"), s->user, s->admin ? _("administrator") : _("standard account"), s->peer);
        return 0;
    }
    if (IS("ciuki-status") || IS("status")) return shell_status(s);
    if (IS("ciuki-logs")) return shell_logs(s, argc > 1 ? argv[1] : "boot");
    if (IS("dir") || IS("ls")) return cmd_dir(s, argc > 1 ? argv[1] : "/");
    if (IS("type") || IS("cat")) {
        if (argc < 2) { shell_write(s, _("usage: type <file>\n")); return 2; }
        return cmd_type(s, argv[1]);
    }
    if (IS("cd")) { shell_write(s, _("cd: the remote shell has no working folder; use full paths\n")); return 1; }
    if (!s->admin) { shell_printf(s, _("%s: administrator account required\n"), c); return 126; }
    if (IS("reboot") || IS("ciuki-reboot")) return power(s, CIUKI_POWER_REBOOT, "reboot");
    if (IS("shutdown") || IS("poweroff") || IS("ciuki-shutdown"))
        return power(s, CIUKI_POWER_OFF, "shutdown");
    if (IS("ciuki-screenshot")) {
        if (argc < 2) { shell_write(s, _("usage: ciuki-screenshot <file.bmp>\n")); return 2; }
        if (!shell_path_uploadable(argv[1])) return protected_path(s, "ciuki-screenshot", argv[1]);   /* round 3 decision 3 */
        return shell_screenshot(s, argv[1]);
    }
    if (IS("ciuki-stop")) {
        if (argc < 2) { shell_write(s, _("usage: ciuki-stop <pid|name>\n")); return 2; }
        return shell_stop(s, argv[1]);
    }
    if (IS("ciuki-ps") || IS("ps")) return argc > 1 ? shell_task_dump(s, argv[1]) : shell_list_processes(s);   /* fx-hungdump */
    if (IS("ciuki-areatest")) return shell_areatest(s, argc, argv);   /* fx-area-selftest */
    if (IS("ciuki-run")) {
        if (argc < 2) { shell_write(s, _("usage: ciuki-run <program> [args] | ciuki-run --list\n")); return 2; }
        if (!strcmp(argv[1], "--list")) { int e = cmd_dir(s, SHELL_COMMAND_DIR); return cmd_dir(s, "/Programs") | e; }
        return shell_run_program(s, argv[1], argc - 2, argv + 2, true);
    }
    if (IS("ciuki-update")) return shell_run_program(s, "ciuki-update", argc - 1, argv + 1, s->pty);
    /* Any other name: a tool under /WINDOWS/COMMAND or a program under /Programs. */
    return shell_run_program(s, c, argc - 1, argv + 1, s->pty);
}
