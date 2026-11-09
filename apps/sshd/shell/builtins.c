/* fx-ota ssh: the shell's built-in commands and the administrator rule.
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include <ciuki/abi.h>
#include <ciuki/power.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char help_text[] =
    "CiukiOS remote shell commands\n"
    "  help                      this list\n"
    "  whoami                    the account and its authority\n"
    "  ciuki-status              image/build identity, installed identity, uptime, network\n"
    "  ciuki-logs [list|boot|boot1|boot2|ssh|<name>]   BOOT*.LOG and the system logs\n"
    "  dir [path]                list a folder            type <file>   print a file\n"
    "  exit                      end the session\n"
    "Administrator accounts only:\n"
    "  ciuki-update <args>       the CiukiOS Update command (stage|status|confirm|cancel|rollback|trial)\n"
    "  ciuki-run <program> [args]  start /Programs/<program> and relay its console (Ctrl-C stops it)\n"
    "  ciuki-run --list          the programs; ciuki-ps lists the running processes\n"
    "  ciuki-stop <pid|name>     end a process\n"
    "  ciuki-screenshot <file>   save the panel as a 24-bit BMP\n"
    "  reboot (ciuki-reboot)     restart the machine        shutdown   power off\n"
    "  <program> [args]          any other /Programs name runs as a program\n";

static int refused(struct shell *s, const char *what)
{
    shell_printf(s, "%s: administrator account required\n", what);
    shell_audit(s, "refused %s", what);
    return 126;
}

static int cmd_dir(struct shell *s, const char *path)
{
    DIR *d = opendir(path);
    if (!d) { shell_printf(s, "dir: %s: %s\n", path, strerror(errno)); return 1; }
    struct dirent *e;
    unsigned count = 0;
    while ((e = readdir(d))) {
        char full[512];
        struct stat st;
        snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (stat(full, &st) == 0 && (st.st_mode & S_IFDIR)) shell_printf(s, "%12s  %s/\n", "<DIR>", e->d_name);
        else if (stat(full, &st) == 0) shell_printf(s, "%12lld  %s\n", (long long)st.st_size, e->d_name);
        else shell_printf(s, "%12s  %s\n", "?", e->d_name);
        count++;
    }
    closedir(d);
    shell_printf(s, "%u entries\n", count);
    return 0;
}

static int cmd_type(struct shell *s, const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) { shell_printf(s, "type: %s: %s\n", path, strerror(errno)); return 1; }
    static char buffer[4096];
    ssize_t n;
    while ((n = read(fd, buffer, sizeof(buffer) - 1)) > 0) {
        buffer[n] = 0;
        shell_write(s, buffer);
    }
    close(fd);
    shell_write(s, "\n");
    return 0;
}

static int power(struct shell *s, uint32_t action, const char *what)
{
    shell_audit(s, "%s requested", what);
    shell_printf(s, "%s: requested\n", what);
    if (ciuki_power(action) < 0) {
        shell_printf(s, "%s: %s\n", what, strerror(errno));
        return 1;
    }
    s->quit = true;
    return 0;
}

int shell_execute(struct shell *s, int argc, char *argv[])
{
    const char *c = argv[0];
    if (!strcmp(c, "help") || !strcmp(c, "?")) { shell_write(s, help_text); return 0; }
    if (!strcmp(c, "exit") || !strcmp(c, "logout") || !strcmp(c, "quit")) { s->quit = true; return 0; }
    if (!strcmp(c, "whoami")) {
        shell_printf(s, "%s (%s) from %s\n", s->user, s->admin ? "administrator" : "standard account", s->peer);
        return 0;
    }
    if (!strcmp(c, "ciuki-status") || !strcmp(c, "status")) return shell_status(s);
    if (!strcmp(c, "ciuki-logs")) return shell_logs(s, argc > 1 ? argv[1] : "boot");
    if (!strcmp(c, "dir") || !strcmp(c, "ls")) return cmd_dir(s, argc > 1 ? argv[1] : "/");
    if (!strcmp(c, "type") || !strcmp(c, "cat")) {
        if (argc < 2) { shell_printf(s, "usage: type <file>\n"); return 2; }
        return cmd_type(s, argv[1]);
    }
    if (!strcmp(c, "cd")) { shell_write(s, "cd: the remote shell has no working folder; use full paths\n"); return 1; }
    /* Administrator actions. */
    if (!s->admin) return refused(s, c);
    if (!strcmp(c, "reboot") || !strcmp(c, "ciuki-reboot")) return power(s, CIUKI_POWER_REBOOT, "reboot");
    if (!strcmp(c, "shutdown") || !strcmp(c, "poweroff") || !strcmp(c, "ciuki-shutdown"))
        return power(s, CIUKI_POWER_OFF, "shutdown");
    if (!strcmp(c, "ciuki-screenshot")) {
        if (argc < 2) { shell_printf(s, "usage: ciuki-screenshot <file.bmp>\n"); return 2; }
        return shell_screenshot(s, argv[1]);
    }
    if (!strcmp(c, "ciuki-stop")) {
        if (argc < 2) { shell_printf(s, "usage: ciuki-stop <pid|name>\n"); return 2; }
        return shell_stop(s, argv[1]);
    }
    if (!strcmp(c, "ciuki-ps") || !strcmp(c, "ps")) return shell_list_processes(s);
    if (!strcmp(c, "ciuki-run")) {
        if (argc < 2) { shell_printf(s, "usage: ciuki-run <program> [args] | ciuki-run --list\n"); return 2; }
        if (!strcmp(argv[1], "--list")) return cmd_dir(s, "/Programs");
        return shell_run_program(s, argv[1], argc - 2, argv + 2, true);
    }
    if (!strcmp(c, "ciuki-update")) return shell_run_program(s, "ciuki-update", argc - 1, argv + 1, s->pty);
    /* Any other name: a program under /Programs (scp -t ... arrives here). */
    return shell_run_program(s, c, argc - 1, argv + 1, s->pty);
}
