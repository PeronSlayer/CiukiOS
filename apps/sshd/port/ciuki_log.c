/* fx-ota ssh: where Dropbear's log lines go on CiukiOS. Each line is written
 * twice: to the kernel log (system call 2, "[user <pid>] [sshd] ..." in the
 * serial capture and C:\SYSTEM\LOGS\BOOT.LOG, streamed by the netlog lane)
 * and appended to C:\SYSTEM\LOGS\SSH.LOG, the SSH service's own log that
 * `ciuki-logs ssh` prints. /System/Logs is SECRET: only the SYSTEM service
 * (the listener and its per-connection sessions) writes it. The remote shell
 * and scp run under the administrator's own credential and cannot open it,
 * so their audit lines go to the kernel log only (the first EACCES ends the
 * file attempts of that process); the kernel adds its own audit line for
 * every remote start ("[security] remote session"). The file is bounded like
 * the kernel's system logs: once it passes 256 KiB it is renamed SSH1.LOG
 * (one previous generation kept).
 * SPDX-License-Identifier: MIT */
#include "ciuki_port.h"
#include <ciuki/runtime.h>
#include <ciuki/abi.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../../sdk/private/machine_folders.h" /* fx-folderids */

#define SSH_LOG "/System/Logs/SSH.LOG"
#define SSH_LOG_PREVIOUS "/System/Logs/SSH1.LOG"
#define SSH_LOG_LIMIT (256u * 1024u)

static const char *level_name(int priority)
{
    switch (priority) {
    case 0: case 1: case 2: case 3: return "error";
    case 4: return "warning";
    case 5: return "notice";
    case 7: return "debug";
    default: return "info";
    }
}

static void kernel_line(const char *text)
{
    char line[CIUKI_DEBUG_WRITE_MAX + 1];
    int n = snprintf(line, sizeof(line), "[sshd] %s", text);
    if (n < 0) return;
    if ((size_t)n > CIUKI_DEBUG_WRITE_MAX) n = CIUKI_DEBUG_WRITE_MAX;
    (void)ciuki_syscall(CIUKI_SYS_DEBUG_WRITE, (uint32_t)(uintptr_t)line, (uint32_t)n, 0, 0, 0, 0);
}

/* fx-folderids: SSH.LOG and SSH1.LOG in the LOGS folder of this process's
 * session (the SYSTEM daemon has no profile: the compatibility spelling,
 * which the layout view resolves on a native volume). */
static char log_spelled[96], previous_spelled[96];
static const char *log_path(void) { return ciuki_logs_path(SSH_LOG, log_spelled, sizeof(log_spelled)); }
static const char *previous_path(void) { return ciuki_logs_path(SSH_LOG_PREVIOUS, previous_spelled, sizeof(previous_spelled)); }

static void rotate_if_large(void)
{
    struct stat s;
    if (stat(log_path(), &s) == 0 && s.st_size > (off_t)SSH_LOG_LIMIT) {
        unlink(previous_path());
        rename(log_path(), previous_path());
    }
}

static int file_refused;

static void file_line(int priority, const char *text)
{
    if (file_refused) return;
    rotate_if_large();
    int fd = open(log_path(), O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd < 0) {
        if (errno == EACCES || errno == EPERM) file_refused = 1; /* not the SYSTEM service */
        return;
    }
    char stamp[32] = "";
    time_t now = time(NULL);
    struct tm *tm = gmtime(&now);
    if (tm) strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", tm);
    char line[512];
    int n = snprintf(line, sizeof(line), "%s pid=%u %s: %s\n", stamp, (unsigned)getpid(), level_name(priority), text);
    if (n > 0) {
        if ((size_t)n >= sizeof(line)) n = (int)sizeof(line) - 1;
        (void)write(fd, line, (size_t)n);
    }
    close(fd);
}

void ciuki_ssh_log_line(int priority, const char *text)
{
    if (!text) return;
    char copy[400];
    snprintf(copy, sizeof(copy), "%s", text);
    ciuki_ssh_sanitize(copy);
    kernel_line(copy);
    file_line(priority, copy);
}
