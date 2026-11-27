/* fx-sshcmd: the split between ciuki-shell and the command prompt
 * (apps/sshd/shell/remote_commands.h). Every command line the trial scripts
 * send stays with ciuki-shell, whose output and exit codes they parse
 * (scripts/ciuki_deploy.py, scripts/test/t23_games.py, the lead's t23.sh);
 * the Windows commands go to cmd.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/sshd/shell/remote_commands.h"
#include <stdio.h>
#include <string.h>

static int owned(const char *line)
{
    char word[64];
    int words = ssh_remote_first_word(line, word, sizeof(word));
    return words && ssh_remote_command(word, words);
}
int main(void)
{
    static const char *const scripts[] = {
        "ciuki-status", "ciuki-update status", "ciuki-update stage /Documents/Updates/ciukios-b53.cup",
        "ciuki-update confirm", "ciuki-reboot", "ciuki-logs", "ciuki-logs boot1", "ciuki-areatest run only=games.q3",
        "scp -t /Documents/Updates/", "scp -f /Documents/SelfTest/report.txt", "SCP -t /Documents/", "whoami",
        "ciuki-run --list", "ciuki-ps", "ciuki-stop 42", "ciuki-screenshot /Documents/shot.bmp", "reboot", "shutdown",
        "ciuki-help", "\"ciuki-status\"",
    };
    static const char *const prompt[] = {
        "dir /Documents", "type C:\\Documents\\a.txt", "cd \\", "help", "exit", "TASKLIST /FO CSV", "taskkill /PID 42",
        "shutdown /r /t 60", "reboot now", "SYSTEMINFO", "tzutil /g", "reg query HKLM\\Software", "mkdir -p /Documents/Updates",
        "copy a b", "ipconfig /all", "", "   ",
    };
    for (size_t i = 0; i < sizeof(scripts) / sizeof(*scripts); i++)
        if (!owned(scripts[i])) { fprintf(stderr, "not ciuki-shell's: %s\n", scripts[i]); return 1; }
    for (size_t i = 0; i < sizeof(prompt) / sizeof(*prompt); i++)
        if (owned(prompt[i])) { fprintf(stderr, "not the prompt's: %s\n", prompt[i]); return 1; }
    char word[8];
    if (ssh_remote_first_word("ciuki-update-long-name x", word, sizeof(word)) != 2 || strcmp(word, "ciuki-u")) return 1;   /* truncated, never overflows */
    if (ssh_remote_command("ciuki-u", 2)) return 1;
    puts("remote commands: PASS");
    return 0;
}
