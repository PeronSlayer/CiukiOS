/* fx-ota ssh: running programs from the remote shell.
 *
 * Pass-through mode (`ssh host cmd`, scp): the child receives the shell's own
 * fds 0-2 (the session pipes), so bytes flow between the SSH channel and the
 * program with no copy; the shell waits for it. Relay mode (interactive
 * ciuki-run): the child gets fresh pipes; the shell polls them with its own
 * stdin, forwards input, converts LF to CR LF for the terminal and turns
 * Ctrl-C into ciuki_proc_terminate(SIGTERM), then SIGKILL on a second one.
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include "l10n.h"
/* console_program.h (the bundled console programs) uses only shell_link.h's
 * DESK_LINK_CONSOLE_* values; the rest of shell_link.h is the desktop
 * protocol, which this program does not link. */
#define CIUKI_SHELL_LINK_H
enum { DESK_LINK_CONSOLE_DEFAULT, DESK_LINK_CONSOLE_CLOSE, DESK_LINK_CONSOLE_KEEP };
#include "../../desktop/console_program.h"
#include <ciuki/abi.h>
#include <ciuki/proc.h>
#include <ciuki/spawn.h>
#include <ciuki/security.h>
#include <ciuki/recovery.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static int program_path(const char *name, char *out, size_t capacity)
{
    if (!name || !*name || strchr(name, '/') || strstr(name, "..")) return EINVAL;
    for (const char *p = name; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.'))
            return EINVAL;
    /* The command-line tools first (C:\WINDOWS\COMMAND: scp, ciuki-shell,
     * ciuki-update, as on Windows 98), then the programs of the Start menu. */
    static const char *const folders[] = {SHELL_COMMAND_DIR, "/Programs"};
    for (unsigned i = 0; i < sizeof(folders) / sizeof(*folders); i++) {
        int n = snprintf(out, capacity, "%s/%s", folders[i], name);
        if (n < 0 || (size_t)n >= capacity) return ENAMETOOLONG;
        struct stat st;
        if (!stat(out, &st) && (st.st_mode & S_IFREG)) return 0;
    }
    return ENOENT;
}

static int wait_status(pid_t pid, int *status)
{
    for (;;) {
        pid_t r = waitpid(pid, status, 0);
        if (r == pid) return 0;
        if (r < 0 && errno == EINTR) continue;
        return -1;
    }
}

static void relay_out(struct shell *s, int fd, bool *open)
{
    char buffer[2048];
    ssize_t n = read(fd, buffer, sizeof(buffer) - 1);
    if (n > 0) { buffer[n] = 0; shell_write(s, buffer); }
    else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) *open = false;
}

int shell_run_program(struct shell *s, const char *name, int argc, char *argv[], bool relay)
{
    char path[160];
    int e = program_path(name, path, sizeof(path));
    if (e) {
        shell_printf(s, "%s: %s\n", name, e == ENOENT ? _("no such installed command or program") : _("invalid program name"));
        return 127;
    }
    /* fx-sshcmd round 2: a Start menu program with its own window opens on
     * the console desktop, through cmd's vector adapter and the same-user console
     * bridge (apps/terminal/settings.c): refused there, with the reason, when
     * nobody or another user is logged on at the console. The bundled
     * console programs (console_program.h) and the command-line tools keep
     * running in this session. */
    if (!strncmp(path, "/Programs/", 10) && !desk_console_program_find(name)) {
        if (argc < 0 || argc > SHELL_ARGS_MAX) return 2;
        char *start[SHELL_ARGS_MAX + 4] = {(char *)"cmd", (char *)"--console-launch", (char *)name};
        for (int i = 0; i < argc; i++) start[i + 3] = argv[i];
        start[argc + 3] = NULL;
        shell_audit(s, "run %s on the console desktop", path);  /* l10n-ignore */
        struct ciuki_spawn_fd fds[] = {{0, 0}, {1, 1}, {2, 2}};
        ciuki_pid_t pid = ciuki_spawn(SHELL_COMMAND_DIR "/cmd", start, environ, fds, 3, CIUKI_SPAWN_NEW_GROUP);
        if (pid < 0) { shell_printf(s, _("%s: cannot start: %s\n"), "cmd", ciuki_strerror(errno)); return 1; }
        int status = 0;
        if (wait_status((pid_t)pid, &status)) return 1;
        return WIFEXITED(status) ? (int)WEXITSTATUS(status) : 128 + (int)WTERMSIG(status);
    }
    char *child_argv[SHELL_ARGS_MAX + 2];
    child_argv[0] = (char *)name;
    for (int i = 0; i < argc && i < SHELL_ARGS_MAX; i++) child_argv[i + 1] = argv[i];
    child_argv[argc < SHELL_ARGS_MAX ? argc + 1 : SHELL_ARGS_MAX + 1] = NULL;
    shell_audit(s, "run %s", path);  /* l10n-ignore */
    if (!relay) {
        struct ciuki_spawn_fd fds[] = {{0, 0}, {1, 1}, {2, 2}};
        ciuki_pid_t pid = ciuki_spawn(path, child_argv, environ, fds, 3, CIUKI_SPAWN_NEW_GROUP);
        if (pid < 0) { shell_printf(s, _("%s: cannot start: %s\n"), name, ciuki_strerror(errno)); return 1; }
        int status = 0;
        if (wait_status((pid_t)pid, &status)) return 1;
        return WIFEXITED(status) ? (int)WEXITSTATUS(status) : 128 + (int)WTERMSIG(status);
    }
    int in[2], out[2];
    if (pipe(in) || pipe(out)) { shell_printf(s, _("%s: pipe: %s\n"), name, ciuki_strerror(errno)); return 1; }
    struct ciuki_spawn_fd fds[] = {{in[0], 0}, {out[1], 1}, {out[1], 2}};
    ciuki_pid_t pid = ciuki_spawn(path, child_argv, environ, fds, 3, CIUKI_SPAWN_NEW_GROUP);
    close(in[0]); close(out[1]);
    if (pid < 0) {
        shell_printf(s, _("%s: cannot start: %s\n"), name, ciuki_strerror(errno));
        close(in[1]); close(out[0]);
        return 1;
    }
    fcntl(out[0], F_SETFL, fcntl(out[0], F_GETFL, 0) | O_NONBLOCK);
    fcntl(in[1], F_SETFL, fcntl(in[1], F_GETFL, 0) | O_NONBLOCK);
    shell_printf(s, _("[%s started, pid %d; Ctrl-C ends it]\n"), name, (int)pid);
    bool child_open = true, input_open = true;
    int interrupts = 0;
    for (;;) {
        struct pollfd p[2] = {{out[0], POLLIN, 0}, {0, input_open ? POLLIN : 0, 0}};
        int status = 0;
        pid_t done = waitpid((pid_t)pid, &status, WNOHANG);
        if (done == (pid_t)pid) {
            /* drain what the program left in the pipe, at most ~2 s */
            for (unsigned i = 0; child_open && i < 2000; i++) {
                struct pollfd q = {out[0], POLLIN, 0};
                if (poll(&q, 1, 1) <= 0) { if (i > 200) break; continue; }
                relay_out(s, out[0], &child_open);
            }
            close(out[0]); close(in[1]);
            shell_printf(s, WIFEXITED(status) ? _("[%s ended: exit %d]\n") : _("[%s ended: signal %d]\n"), name,
                         WIFEXITED(status) ? (int)WEXITSTATUS(status) : (int)WTERMSIG(status));
            return WIFEXITED(status) ? (int)WEXITSTATUS(status) : 128 + (int)WTERMSIG(status);
        }
        int r = poll(p, 2, 100);
        if (r < 0 && errno != EINTR) break;
        if (r <= 0) continue;
        if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) relay_out(s, out[0], &child_open);
        if (p[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            unsigned char c;
            ssize_t n = read(0, &c, 1);
            if (n <= 0) { input_open = false; close(in[1]); in[1] = -1; continue; }
            if (c == 0x03 && s->pty) {
                interrupts++;
                shell_write(s, interrupts == 1 ? "^C [SIGTERM]\n" : "^C [SIGKILL]\n");  /* l10n-ignore */
                ciuki_proc_terminate((ciuki_pid_t)pid, interrupts == 1 ? SIGTERM : SIGKILL, -1);
                continue;
            }
            if (s->pty) { /* local echo and CR to LF for the program's line reader */
                if (c == '\r') { c = '\n'; shell_write(s, "\n"); }
                else if (c >= 0x20 || c == '\t') write(1, &c, 1);
            }
            if (in[1] >= 0) {
                /* never block the relay on a program that stopped reading:
                 * wait up to a second for space, then drop the byte */
                ssize_t w = write(in[1], &c, 1);
                if (w < 0 && errno == EAGAIN) {
                    struct pollfd q = {in[1], POLLOUT, 0};
                    if (poll(&q, 1, 1000) > 0) (void)write(in[1], &c, 1);
                }
            }
        }
    }
    ciuki_proc_terminate((ciuki_pid_t)pid, SIGKILL, -1);
    close(out[0]); if (in[1] >= 0) close(in[1]);
    return 1;
}

static int processes(struct ciuki_proc_record **out, unsigned *count)
{
    size_t bytes = sizeof(struct ciuki_proc_system) + CIUKI_PROCESS_MAX * sizeof(struct ciuki_proc_record);
    uint8_t *buffer = calloc(1, bytes);
    if (!buffer) return ENOMEM;
    int n = ciuki_proc_list(buffer, (uint32_t)bytes);
    if (n < 0) { free(buffer); return errno; }
    *out = (struct ciuki_proc_record *)(buffer + sizeof(struct ciuki_proc_system));
    *count = (unsigned)n;
    return 0;
}

int shell_list_processes(struct shell *s)
{
    struct ciuki_proc_record *r;
    unsigned count;
    int e = processes(&r, &count);
    if (e) { shell_printf(s, _("ciuki-ps: %s\n"), ciuki_strerror(e)); return 1; }
    shell_printf(s, "%6s %6s %6s %5s  %s\n", "PID", "PPID", "PGID", "STATE", "NAME");
    for (unsigned i = 0; i < count; i++)
        shell_printf(s, "%6u %6u %6u %5u  %.32s\n", r[i].pid, r[i].ppid, r[i].pgid, r[i].state, r[i].name);
    free((uint8_t *)r - sizeof(struct ciuki_proc_system));
    return 0;
}

/* fx-hungdump: ciuki-ps --wait (every task, as Alt+SysRq+T at the
 * keyboard) or --blocked (only the tasks in a dependent wait, Alt+SysRq+W):
 * the kernel's task-state dump (call 99 TASK_DUMP), which the kernel also
 * writes to the serial line, the boot log and the network log when its log
 * gate admits it (one logged dump every 5 s). */
int shell_task_dump(struct shell *s, const char *option)
{
    uint32_t flags = CIUKI_TASK_DUMP_LOG;
    if (!strcmp(option, "--blocked")) flags |= CIUKI_TASK_DUMP_BLOCKED;
    else if (strcmp(option, "--wait")) { shell_write(s, _("usage: ciuki-ps [--wait | --blocked]\n")); return 2; }
    char *text = malloc(CIUKI_TASK_DUMP_TEXT_MAX);
    if (!text) { shell_printf(s, _("ciuki-ps: %s\n"), ciuki_strerror(ENOMEM)); return 1; }
    struct ciuki_task_dump d;
    if (ciuki_task_dump(flags, text, CIUKI_TASK_DUMP_TEXT_MAX, &d)) {
        int e = errno;
        free(text);
        shell_printf(s, _("ciuki-ps: %s\n"), ciuki_strerror(e));
        return 1;
    }
    text[d.bytes < CIUKI_TASK_DUMP_TEXT_MAX ? d.bytes : CIUKI_TASK_DUMP_TEXT_MAX - 1] = 0;
    shell_write(s, text);
    free(text);
    shell_printf(s, _("ciuki-ps: %u tasks, %u in a dependent wait; %u hung-task and %u desktop-stall reports this boot; %s\n"),
                 d.tasks, d.blocked, d.hung, d.stalls,
                 (d.flags & CIUKI_TASK_DUMP_LOGGED) ? _("also written to the system logs") :
                 _("not logged (one logged dump every 5 seconds)"));
    if (d.flags & CIUKI_TASK_DUMP_TRUNCATED) shell_printf(s, _("ciuki-ps: the dump was cut short (%u of %u bytes)\n"), d.bytes, d.total);
    return 0;
}

/* True when pid descends from this shell (through at most 8 parents). */
static bool descendant(uint32_t pid)
{
    struct ciuki_proc_record *r;
    unsigned count;
    if (processes(&r, &count)) return false;
    uint32_t me = (uint32_t)getpid(), at = pid;
    bool found = false;
    for (unsigned hop = 0; hop < 8 && at && at != me; hop++) {
        uint32_t parent = 0;
        for (unsigned i = 0; i < count; i++) if (r[i].pid == at) { parent = r[i].ppid; break; }
        at = parent;
    }
    found = at == me && pid != me;
    free((uint8_t *)r - sizeof(struct ciuki_proc_system));
    return found;
}

int shell_stop(struct shell *s, const char *what)
{
    char *end;
    unsigned long pid = strtoul(what, &end, 10);
    if (*end || !pid) {
        struct ciuki_proc_record *r;
        unsigned count;
        int e = processes(&r, &count);
        if (e) { shell_printf(s, _("ciuki-stop: %s\n"), ciuki_strerror(e)); return 1; }
        pid = 0;
        for (unsigned i = 0; i < count; i++) {
            const char *base = strrchr(r[i].name, '/');
            base = base ? base + 1 : r[i].name;
            if (!strncmp(base, what, 32)) { pid = r[i].pid; break; }
        }
        free((uint8_t *)r - sizeof(struct ciuki_proc_system));
        if (!pid) { shell_printf(s, _("ciuki-stop: no process named %s\n"), what); return 1; }
    }
    /* SYSTEM processes (uid 0: the kernel roles, the services, this shell's
     * own lineage) are never ended from the remote shell unless the shell
     * itself started them (a ciuki-run descendant). */
    struct ciuki_credential cred;
    memset(&cred, 0, sizeof(cred));
    if (!descendant((uint32_t)pid) && (ciuki_security_process((uint32_t)pid, &cred) != 0 || cred.uid == CIUKI_UID_SYSTEM)) {
        shell_printf(s, _("ciuki-stop: pid %lu is a SYSTEM process or its credential is unknown; refused\n"), pid);
        shell_audit(s, "refused stop pid=%lu", pid);  /* l10n-ignore */
        return 126;
    }
    shell_audit(s, "stop pid=%lu", pid);  /* l10n-ignore */
    if (ciuki_proc_terminate((ciuki_pid_t)pid, SIGTERM, -1) < 0) {
        shell_printf(s, _("ciuki-stop: pid %lu: %s\n"), pid, ciuki_strerror(errno));
        return 1;
    }
    shell_printf(s, _("ciuki-stop: SIGTERM sent to pid %lu\n"), pid);
    return 0;
}
