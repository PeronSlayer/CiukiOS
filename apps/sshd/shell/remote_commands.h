/* fx-sshcmd: the remote-session commands that ciuki-shell itself runs, with
 * the output format and exit codes the trial scripts depend on
 * (scripts/ciuki_deploy.py: ciuki-update, ciuki-reboot, ciuki-logs,
 * ciuki-status; scripts/test/t23_games.py: ciuki-areatest; scp). Every other
 * command line goes to the command interpreter, /WINDOWS/COMMAND/cmd
 * (apps/terminal/console.c), the same engine as the Terminal window. One list
 * for both directions: ciuki-shell sends a line it does not own to cmd, and
 * cmd sends a line it does not own back to `ciuki-shell -c`, so a line is
 * never passed back and forth.
 *
 * Bare `reboot` and `shutdown` keep the remote shell's immediate meaning;
 * with switches (`shutdown /r /t 60`) they are the Windows SHUTDOWN of cmd.
 * dir, type, cd, help and exit are the command prompt's own (Windows) commands;
 * cmd's HELP in a remote session ends with `ciuki-shell -c ciuki-help`, the
 * list of the commands below.
 * No SDK dependency: the host tests and the console include it.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_SSH_REMOTE_COMMANDS_H
#define CIUKI_SSH_REMOTE_COMMANDS_H
#include <stddef.h>
#define SSH_SHELL_PATH "/WINDOWS/COMMAND/ciuki-shell"
#define SSH_CMD_PATH "/WINDOWS/COMMAND/cmd"
static inline int ssh_remote_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static inline int ssh_remote_same(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = ssh_remote_lower((unsigned char)*a), y = ssh_remote_lower((unsigned char)*b);
        if (x != y) return 0;
        if (!x) return 1;
    }
}
/* 1 when ciuki-shell runs the command named `name` given with argc words
 * (the name included). */
static inline int ssh_remote_command(const char *name, int argc)
{
    static const char *const owned[] = {
        "whoami", "ciuki-status", "status", "ciuki-logs", "ciuki-update", "ciuki-run", "ciuki-stop",
        "ciuki-ps", "ps", "ciuki-screenshot", "ciuki-areatest", "ciuki-reboot", "ciuki-shutdown",
        "poweroff", "scp", "ciuki-help",
    };
    if (!name || !*name) return 0;
    for (size_t i = 0; i < sizeof(owned) / sizeof(*owned); i++) if (ssh_remote_same(name, owned[i])) return 1;
    return argc == 1 && (ssh_remote_same(name, "reboot") || ssh_remote_same(name, "shutdown"));
}
/* The first word of a command line (quotes removed) and the word count. */
static inline int ssh_remote_first_word(const char *line, char *out, size_t capacity)
{
    size_t n = 0; int words = 0, in_word = 0, quote = 0;
    if (!capacity) return 0;
    out[0] = 0;
    for (const char *p = line; *p; p++) {
        int space = !quote && (*p == ' ' || *p == '\t');
        if (*p == '"') { quote = !quote; if (!in_word) { in_word = 1; words++; } continue; }
        if (space) { in_word = 0; continue; }
        if (!in_word) { in_word = 1; words++; }
        if (words == 1 && n + 1 < capacity) out[n++] = *p;
    }
    out[n] = 0;
    return words;
}
#endif
