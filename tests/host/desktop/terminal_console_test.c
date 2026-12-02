/* SPDX-License-Identifier: MIT
 * fx-sshcmd: the console front-end of the command interpreter (apps/terminal/
 * console.c, /WINDOWS/COMMAND/cmd) driven through pipes as the SSH session
 * drives it: the pty line discipline (echo, editing, history, completion,
 * Ctrl+C at the prompt and during a command, CR LF), the stream mode and
 * single-command mode with their exit statuses, every command added for GUI
 * parity on fake providers (TASKLIST, TASKKILL, SHUTDOWN, SYSTEMINFO,
 * HOSTNAME, WHOAMI, TZUTIL, TIME, DATE, /?), PATH search and a program's
 * input, the audit records, and the remote-session command list shared with
 * ciuki-shell (apps/sshd/shell/remote_commands.h). */
#include "../../../apps/terminal/console.h"
#include "../../../apps/sshd/shell/remote_commands.h"
#include "../../../apps/terminal/admin_users.h"
#include "../../../apps/terminal/admin_system.h"
#include "fake_vfs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* console_pipes.c */
int console_test_pipe(int fds[2]);
long console_test_write(int fd, const void *p, unsigned long n);
int console_test_close(int fd);
int console_test_create(const char *path);
int console_test_unlink(const char *path);
char *console_test_slurp(int fd);

static struct term_console console;
static char output_path[512];
static unsigned kills, powers, zone_sets, local_sets;
static uint32_t killed[8], powered;
static char audit_log[4096], run_path[FM_PATH], run_line[256];
static struct ciuki_time_zone zone_state;
static int64_t local_set_value;

/* fx-sshfix M2: session records (CIUKI_PROC_LIST_SESSIONS) unless
 * old_records: the version-1 records of a kernel before fx-sshfix. */
static int old_records;
static int processes(void *ctx, void *buffer, unsigned size)
{
    (void)ctx; assert(size >= sizeof(struct ciuki_proc_system) + 3 * sizeof(struct ciuki_proc_session_record));
    struct ciuki_proc_system s = {.version = 1, .size = sizeof(s), .records = 3, .processes = 3, .usable_pages = 32768, .free_pages = 16384};
    memcpy(buffer, &s, sizeof(s));
    static const struct { uint32_t pid, ppid, pages, session, kind; const char *name; } rows[] = {
        {42, 2, 77, 9, CIUKI_SECURITY_SESSION_KIND_REMOTE, "/Programs/ciuknote"}, {43, 42, 10, 3, CIUKI_SECURITY_SESSION_KIND_CONSOLE, "/Programs/calc"},
        {50, 2, 300, 0, 0, "/Programs/desktop"}};
    for (unsigned i = 0; i < 3; i++) {
        struct ciuki_proc_session_record r = {.version = old_records ? 1 : CIUKI_PROC_SESSION_VERSION,
                                              .size = old_records ? (uint32_t)sizeof(struct ciuki_proc_record) : (uint32_t)sizeof(r),
                                              .pid = rows[i].pid, .ppid = rows[i].ppid, .state = CIUKI_PROC_LIVE, .resident_pages = rows[i].pages,
                                              .session_id = old_records ? 0 : rows[i].session, .session_kind = old_records ? 0 : rows[i].kind};
        snprintf(r.name, sizeof(r.name), "%s", rows[i].name);
        memcpy((char *)buffer + sizeof(s) + i * r.size, &r, r.size);
    }
    return 3;
}
static int kill_process(void *ctx, uint32_t pid) { (void)ctx; if (kills < 8) killed[kills] = pid; kills++; return pid == 50 ? -EPERM : 0; }
static int power(void *ctx, unsigned action) { (void)ctx; powers++; powered = action; return 0; }
static time_t now(void *ctx) { (void)ctx; return 1795262400; }   /* 2026-11-21 12:00:00 UTC */
static int cwd(void *ctx, const char *path) { (void)ctx; (void)path; return 0; }
static void audit(void *ctx, const char *text)
{
    (void)ctx;
    strncat(audit_log, text, sizeof(audit_log) - strlen(audit_log) - 2); strcat(audit_log, "\n");
}
static int time_zone(void *ctx, struct ciuki_time_zone *q, uint32_t operation)
{
    (void)ctx;
    if (operation == CIUKI_TIME_GET) { *q = zone_state; return 0; }
    if (!(zone_state.flags & CIUKI_TIME_AUTHORITY)) return -EPERM;
    if (operation == CIUKI_TIME_SET_ZONE) {
        zone_sets++; snprintf(zone_state.zone, sizeof(zone_state.zone), "%s", q->zone);
        zone_state.flags = (zone_state.flags & CIUKI_TIME_AUTHORITY) | (q->flags & CIUKI_TIME_AUTO_DST); return 0;
    }
    if (operation == CIUKI_TIME_SET_LOCAL) { local_sets++; local_set_value = q->local_seconds; return 0; }
    return -EINVAL;
}
static int system_info(void *ctx, struct term_system_info *s)
{
    (void)ctx;
    strcpy(s->host_name, "CIUKI-T23"); strcpy(s->os_name, "CiukiOS"); strcpy(s->os_version, "1.0 Beta"); strcpy(s->build, "b53");
    strcpy(s->cpu_vendor, "GenuineIntel"); strcpy(s->cpu_brand, "  Intel(R) Pentium(R) III Mobile CPU      1000MHz"); s->cpu_family = 6; s->cpu_model = 11;
    strcpy(s->boot_options, "safe=0 serial=1 3d=probe netlog=192.168.1.210\n hwprofile=0");   /* fx-sshchk: upd12m's record */
    s->uptime_ms = 3723000; strcpy(s->time_zone, "(GMT+01:00) Rome"); strcpy(s->user, "CiukiUser");
    s->net_present = 1; s->net_link = 1; strcpy(s->net_driver, "e100"); s->ipv4[0] = 192; s->ipv4[1] = 168; s->ipv4[2] = 1; s->ipv4[3] = 23;
    return 0;
}
/* A program reading one line from its console (PATH search hands over the full path). */
static int run(struct terminal *t, int n, char **a)
{
    snprintf(run_path, sizeof(run_path), "%s", a[0]); (void)n;
    if (!strstr(a[0], "reader")) { term_write(t, "program ran\n"); return 0; }
    assert(!term_foreground_begin(t, TERM_FOREGROUND_CHILD));
    for (unsigned i = 0; i < 2000 && !t->interrupted; i++) {
        t->host.pump(t->host.ctx);
        if (t->child_eof || memchr(t->child_input, '\n', t->child_length)) break;
    }
    int r = t->interrupted ? -EINTR : 5;
    size_t k = 0; while (k < t->child_length && t->child_input[k] != '\n' && k + 1 < sizeof(run_line)) { run_line[k] = t->child_input[k]; k++; }
    run_line[k] = 0;
    term_foreground_end(t);
    if (r > 0) term_printf(t, "got:%s\n", run_line);
    return r;
}

static void setup_tree(void)
{
    fake_reset();
    assert(fake_create("/Documents", FM_DIR) >= 0);
    assert(fake_create("/WINDOWS", FM_DIR) >= 0 && fake_create("/WINDOWS/COMMAND", FM_DIR) >= 0);
    assert(fake_file("/WINDOWS/COMMAND/reader", 64, 1) >= 0 && fake_file("/WINDOWS/COMMAND/tool", 64, 2) >= 0);
    int f = fake_create("/Documents/report.txt", FM_FILE); assert(f >= 0);
    memcpy(fake_nodes[f].data, "report body\n", 12); fake_nodes[f].meta.size = 12;
}
/* fx-sshchk: the Add/Remove Programs and Startup providers as an SSH REMOTE
 * session reaches them (the production ones are admin_users_native.c and
 * admin_system_native.c, which host tests do not link). registry: 0 as the
 * fixed broker answers a REMOTE session of any user (win32_broker_test.c
 * remote_session_cases), or -EPIPE as the broker answered before
 * (ERROR_SERVICE_NOT_ACTIVE 1062 mapped to EPIPE). A Win32 program's own
 * uninstaller answers -ENOTSUP outside an interactive session. */
static const struct term_users_host *session_users;
static const struct term_system_host *session_system;
static int remote_registry, remote_removes;
static int remote_programs(void *ctx, struct desk_uninstall_entry *out, unsigned cap, int *more)
{
    (void)ctx; assert(cap >= 2); memset(out, 0, 2 * sizeof(*out)); *more = 0;
    snprintf(out[0].name, sizeof(out[0].name), "DOOM (shareware)"); out[0].kind = DESK_PROGRAM_GAME; out[0].disk_bytes = 5u * 1024 * 1024;
    if (remote_registry) return 1;   /* the provider keeps its native rows and reports the registry (programs_state) */
    snprintf(out[1].name, sizeof(out[1].name), "Half-Life"); out[1].kind = DESK_PROGRAM_WIN32; out[1].disk_bytes = 48u * 1024 * 1024;
    snprintf(out[1].key, sizeof(out[1].key), "Half-Life");
    return 2;
}
static int remote_state(void *ctx) { (void)ctx; return remote_registry; }
static int remote_remove(void *ctx, const struct desk_uninstall_entry *e)
{ (void)ctx; remote_removes++; return e->kind == DESK_PROGRAM_WIN32 ? -ENOTSUP : 0; }
static const struct term_users_host remote_users = {.programs_list = remote_programs, .program_remove = remote_remove, .programs_state = remote_state};
static int remote_startup(void *ctx, struct term_startup *out, unsigned cap)
{
    (void)ctx; assert(cap >= 1);
    if (remote_registry) return remote_registry;
    memset(out, 0, sizeof(*out)); snprintf(out->name, sizeof(out->name), "Tray"); snprintf(out->command, sizeof(out->command), "C:\\Programs\\tray.exe");
    out->source = 4; out->enabled = 1; return 1;
}
static int remote_startup_enable(void *ctx, const struct term_startup *e, int enabled) { (void)ctx; (void)e; (void)enabled; return 0; }
static const char *remote_source(void *ctx, unsigned source) { (void)ctx; return source == 4 ? "HKLM Run" : "?"; }
static const struct term_system_host remote_system = {.startup_list = remote_startup, .startup_enable = remote_startup_enable, .startup_source = remote_source};

static int dir_short_name(void *ctx, const char *path, char out[16]);   /* fx-sshchk round 3 */
/* Runs cmd with argv on `input`; returns the exit status and the output in *out (malloc'd). */
static int session(int pty, const char *input, size_t input_length, int argc, char **argv, char **out)
{
    int in[2]; assert(!console_test_pipe(in));
    assert(console_test_write(in[1], input, input_length) == (long)input_length); console_test_close(in[1]);
    int o = console_test_create(output_path); assert(o >= 0);
    struct term_host h = {0};
    h.fs = fake_vfs; h.processes = processes; h.kill = kill_process; h.power = power; h.now = now; h.cwd = cwd;
    h.audit = audit; h.time_zone = time_zone; h.system_info = system_info; h.run = run;
    h.users = session_users; h.system = session_system;   /* fx-sshchk: NULL unless a test installs them */
    h.short_name = dir_short_name;
    memset(&console, 0, sizeof(console));
    assert(!term_console_open(&console, &h, in[0], o, pty));
    int status = term_console_main(&console, argc, argv);
    term_console_close(&console);
    console_test_close(in[0]);
    *out = console_test_slurp(o); assert(*out); console_test_close(o);
    return status;
}
static int interactive(int pty, const char *input, char **out)
{
    char *argv[] = {"cmd", NULL};
    return session(pty, input, strlen(input), 1, argv, out);
}
static int single(const char *line, char **out)
{
    char *argv[] = {"cmd", "/C", (char *)line, NULL};
    return session(0, "", 0, 3, argv, out);
}
#define HAS(text, needle) do { if (!strstr(text, needle)) { fprintf(stderr, "missing [%s] in:\n%s\n", needle, text); assert(0); } } while (0)
#define LACKS(text, needle) do { if (strstr(text, needle)) { fprintf(stderr, "unexpected [%s] in:\n%s\n", needle, text); assert(0); } } while (0)

static void test_pty_editing(void)
{
    char *o;
    /* echo, CR LF, the prompt */
    assert(interactive(1, "ECHO hello\r", &o) == 0);
    HAS(o, "ECHO hello\r\nhello\r\n"); HAS(o, "> ");
    free(o);
    /* Left, Left, insert; Backspace; Home and Delete (ESC [ 3 ~); End */
    assert(interactive(1, "ECHO abc\x1b[D\x1b[D" "X\r" "ECHO abcd\x7f\r" "XECHO q\x1b[H\x1b[3~\x1b[F!\r", &o) == 0);
    HAS(o, "aXbc\r\n"); HAS(o, "abc\r\n"); HAS(o, "q!\r\n");
    free(o);
    /* history: Up recalls the last line; Ctrl+C cancels the line being typed */
    assert(interactive(1, "ECHO one\r\x1b[A\rECHO two\x03" "ECHO three\r", &o) == 0);
    const char *first = strstr(o, "one\r\n"); assert(first && strstr(first + 1, "one\r\n"));
    HAS(o, "^C\r\n"); HAS(o, "three\r\n"); LACKS(o, "two\r\n");
    free(o);
    /* Tab completes a file name of the current folder */
    assert(interactive(1, "TYPE rep\t\r", &o) == 0);
    HAS(o, "report.txt"); HAS(o, "report body\r\n");
    free(o);
    /* Ctrl+D on an empty line ends the session with status 0; EXIT 3 with 3 */
    assert(interactive(1, "\x04" "ECHO never\r", &o) == 0); LACKS(o, "never\r\n"); free(o);
    assert(interactive(1, "EXIT 3\rECHO never\r", &o) == 3); LACKS(o, "never\r\n"); free(o);
    /* a name that is not a command: the Windows message and ERRORLEVEL 9009 */
    assert(interactive(1, "nosuch\rECHO %ERRORLEVEL%\r", &o) == 0);
    HAS(o, "'nosuch' is not recognized as an internal or external command,\r\noperable program or batch file.\r\n");
    HAS(o, "9009\r\n");
    free(o);
}
static void test_running_command_input(void)
{
    char *o;
    /* PAUSE: any key continues; Ctrl+C interrupts; an ended input returns */
    assert(interactive(1, "PAUSE\rkECHO after\r", &o) == 0); HAS(o, "Press any key to continue"); HAS(o, "after\r\n"); free(o);
    assert(interactive(1, "PAUSE\r\x03" "ECHO after\r", &o) == 0); HAS(o, "^C\r\n"); HAS(o, "after\r\n"); free(o);
    assert(interactive(0, "PAUSE\n", &o) == 0); HAS(o, "Press any key"); free(o);
    /* PATH search: a bare name runs C:\WINDOWS\COMMAND\<name>; its console input is the edited line */
    run_path[0] = 0;
    assert(interactive(1, "reader\rhi ther\x7fre\rECHO %ERRORLEVEL%\r", &o) == 0);
    assert(!strcmp(run_path, "/WINDOWS/COMMAND/reader"));
    HAS(o, "got:hi there\r\n"); HAS(o, "5\r\n"); LACKS(o, "Process exited");
    free(o);
    /* stream mode: the program reads the bytes as they come */
    assert(interactive(0, "reader\nraw line\n", &o) == 0); HAS(o, "got:raw line\n"); LACKS(o, "\r\n"); free(o);
    /* Ctrl+C while a program reads */
    assert(interactive(1, "reader\rab\x03" "ECHO back\r", &o) == 0); HAS(o, "back\r\n"); LACKS(o, "got:"); free(o);
}
static void test_single_command(void)
{
    char *o;
    assert(single("ECHO hi", &o) == 0); assert(!strcmp(o, "hi\n")); free(o);
    assert(single("\"ECHO quoted\"", &o) == 0); HAS(o, "quoted\n"); free(o);
    assert(single("nosuch arg", &o) == 127); HAS(o, "'nosuch' is not recognized"); free(o);
    assert(single("TYPE C:\\Documents\\report.txt", &o) == 0); HAS(o, "report body\n"); free(o);
    assert(single("TYPE /Documents/missing.txt", &o) == 1); HAS(o, "TYPE: "); free(o);
    assert(single("CD a b c", &o) == 2); free(o);
    assert(single("tool", &o) == 0); HAS(o, "program ran\n"); assert(!strcmp(run_path, "/WINDOWS/COMMAND/tool")); free(o);
    assert(single("ECHO piped | FIND \"piped\"", &o) == 0); HAS(o, "piped\n"); free(o);
    assert(term_console_status(0) == 0 && term_console_status(7) == 7 && term_console_status(1116) == 1);
    assert(term_console_status(TERM_NOT_RECOGNIZED) == 127 && term_console_status(-EACCES) == 126 && term_console_status(-EPERM) == 126);
    assert(term_console_status(-EINVAL) == 2 && term_console_status(-ENOENT) == 1);
}
static void test_admin_commands(void)
{
    char *o;
    assert(single("TASKLIST", &o) == 0);
    HAS(o, "Image Name                     PID Session Name        Session#    Mem Usage\n"
           "========================= ======== ================ =========== ============\n");
    HAS(o, "ciuknote                        42 SSH#9                      9        308 K\n");
    HAS(o, "calc                            43 Console                    3         40 K\n");
    HAS(o, "desktop                         50 Services                   0      1,200 K\n");
    HAS(o, "System Idle Process              0 Services                   0"); free(o);
    assert(single("TASKLIST /FO CSV /NH /FI \"IMAGENAME eq calc\"", &o) == 0);
    assert(!strcmp(o, "\"calc\",\"43\",\"Console\",\"3\",\"40 K\"\n")); free(o);
    assert(single("TASKLIST /FO CSV /FI \"SESSIONNAME eq SSH#9\"", &o) == 0);
    assert(!strcmp(o, "\"Image Name\",\"PID\",\"Session Name\",\"Session#\",\"Mem Usage\"\n\"ciuknote\",\"42\",\"SSH#9\",\"9\",\"308 K\"\n")); free(o);
    assert(single("TASKLIST /FO CSV /NH /FI \"SESSION eq 3\"", &o) == 0); assert(!strcmp(o, "\"calc\",\"43\",\"Console\",\"3\",\"40 K\"\n")); free(o);
    assert(single("TASKLIST /FO CSV /NH /FI \"SESSION ne 0\"", &o) == 0); HAS(o, "\"ciuknote\""); HAS(o, "\"calc\""); assert(!strstr(o, "desktop")); free(o);
    assert(single("TASKLIST /FI \"SESSION eq x\"", &o) != 0); HAS(o, "ERROR: The search filter cannot be recognized."); free(o);
    assert(single("TASKLIST /FO LIST /FI \"PID eq 50\"", &o) == 0);
    HAS(o, "Image Name:   desktop\nPID:          50\nSession Name: Services\nSession#:     0\nMem Usage:    1,200 K\n"); free(o);
    /* A kernel before fx-sshfix reports no session: both columns empty. */
    old_records = 1;
    assert(single("TASKLIST /FO CSV /NH /FI \"IMAGENAME eq calc\"", &o) == 0);
    assert(!strcmp(o, "\"calc\",\"43\",\"\",\"\",\"40 K\"\n")); free(o);
    old_records = 0;
    assert(single("TASKLIST /FI \"PID eq 999\"", &o) == 0); HAS(o, "INFO: No tasks"); free(o);
    kills = 0;
    assert(single("TASKKILL /PID 42 /T", &o) == 0);
    assert(kills == 2 && killed[0] == 43 && killed[1] == 42);   /* the child first */
    HAS(o, "SUCCESS: Sent termination signal to the process with PID 43."); free(o);
    kills = 0;
    assert(single("TASKKILL /IM desktop /F", &o) == 1); assert(kills == 1 && killed[0] == 50); HAS(o, "could not be terminated"); free(o);
    assert(single("TASKKILL /IM nosuch", &o) == 128); HAS(o, "ERROR: The process \"nosuch\" not found."); free(o);
    assert(single("TASKKILL", &o) == 2); free(o);
    HAS(audit_log, "taskkill pid=42");
    /* SHUTDOWN: no switch prints its help; /a has nothing to abort; /r /t 0 restarts; /t with Ctrl+C cancels */
    powers = 0;
    assert(single("SHUTDOWN", &o) == 0); HAS(o, "SHUTDOWN [/S | /R | /A]"); free(o);
    assert(single("SHUTDOWN /a", &o) == 1); HAS(o, "(1116)"); free(o);
    assert(single("SHUTDOWN /t 99999999999", &o) == 2); free(o);
    assert(single("SHUTDOWN /r /t 0", &o) == 0 && powers == 1 && powered == CIUKI_POWER_REBOOT); free(o);
    assert(single("REBOOT", &o) == 0 && powers == 2 && powered == CIUKI_POWER_REBOOT); free(o);
    char *argv[] = {"cmd", NULL};
    assert(session(1, "SHUTDOWN /s /t 30\r\x03", 19, 1, argv, &o) == 0 && powers == 2);
    /* fx-usspell: UI uses US spelling; the audit protocol stays unchanged. */
    HAS(o, "will shut down in 30 seconds"); HAS(o, "canceled"); free(o);
    HAS(audit_log, "shutdown restart delay=0"); HAS(audit_log, "shutdown cancelled");
    /* SYSTEMINFO, HOSTNAME, WHOAMI */
    assert(single("SYSTEMINFO", &o) == 0);
    HAS(o, "Host Name:                 CIUKI-T23\n"); HAS(o, "Total Physical Memory:     128 MB\n"); HAS(o, "Available Physical Memory: 64 MB\n");
    HAS(o, "System Up Time:            1 h 02 min 03 s\n"); HAS(o, "192.168.1.23");
    /* fx-sshchk: version and build (never BUILD.TXT's "schema=1"), every field one line */
    HAS(o, "OS Version:                1.0 Beta Build b53\n"); LACKS(o, "schema=");
    HAS(o, "Boot Options:              safe=0 serial=1 3d=probe netlog=192.168.1.210 hwprofile=0\n");
    HAS(o, "Stepping 0 Intel(R) Pentium(R) III Mobile CPU 1000MHz\n");
    free(o);
    assert(single("HOSTNAME", &o) == 0 && !strcmp(o, "CIUKI-T23\n")); free(o);
    assert(single("HOSTNAME x", &o) == 1); free(o);
    assert(single("WHOAMI", &o) == 0 && !strcmp(o, "ciuki-t23\\CiukiUser\n")); free(o);
    /* TZUTIL on Date/Time Properties' provider */
    memset(&zone_state, 0, sizeof(zone_state)); strcpy(zone_state.zone, "Europe/Rome"); zone_state.flags = CIUKI_TIME_AUTO_DST | CIUKI_TIME_AUTHORITY;
    zone_state.local_seconds = 1795266000;   /* 2026-11-21 13:00:00 local */
    assert(single("TZUTIL /G", &o) == 0 && !strcmp(o, "W. Europe Standard Time\n")); free(o);
    assert(single("TZUTIL /L", &o) == 0); HAS(o, "(GMT+01:00) Amsterdam, Berlin, Bern, Rome, Stockholm, Vienna\nW. Europe Standard Time\n"); free(o);
    assert(single("TZUTIL /S \"GMT Standard Time_dstoff\"", &o) == 0 && zone_sets == 1); free(o);
    assert(!strcmp(zone_state.zone, "Europe/London") && !(zone_state.flags & CIUKI_TIME_AUTO_DST));
    assert(single("TZUTIL /G", &o) == 0 && !strcmp(o, "GMT Standard Time_dstoff\n")); free(o);
    assert(single("TZUTIL /S Nowhere", &o) == 2 && zone_sets == 1); free(o);
    /* TIME and DATE: /T, setting through SET_LOCAL, refused without the time authority */
    assert(single("TIME /T", &o) == 0); free(o);
    assert(single("TIME 08:30", &o) == 0 && local_sets == 1); free(o);
    assert(local_set_value == 1795266000 - 13 * 3600 + 8 * 3600 + 30 * 60);
    assert(single("DATE 24/12/2026", &o) == 0 && local_sets == 2); free(o);
    assert(local_set_value == 1795266000 + 33 * 86400);
    assert(single("DATE 2026-02-30", &o) == 2 && local_sets == 2); HAS(o, "cannot accept the date"); free(o);
    assert(single("TIME 25:00", &o) == 2); free(o);
    zone_state.flags &= ~CIUKI_TIME_AUTHORITY;
    assert(single("TIME 09:00", &o) == 126 && local_sets == 2); HAS(o, "privilege"); free(o);
    HAS(audit_log, "refused TIME set");
    /* /? on every kind of command */
    assert(single("TASKKILL /?", &o) == 0); HAS(o, "TASKKILL {/PID pid | /IM imagename}"); assert(kills == 1); free(o);
    assert(single("DIR /?", &o) == 0); HAS(o, "DIR [drive:]"); free(o);
    assert(single("IF /?", &o) == 0); HAS(o, "IF [NOT] ERRORLEVEL"); free(o);
    assert(single("ls /?", &o) == 0); HAS(o, "DIR [drive:]"); free(o);
}
static void test_audit(void)
{
    char *o; audit_log[0] = 0;
    assert(interactive(1, "ECHO audited\r", &o) == 0); free(o);
    HAS(audit_log, "cmd ECHO audited\n");
}
static void test_remote_list(void)
{
    char word[64];
    assert(ssh_remote_first_word("ciuki-update stage /Documents/Updates/x.cup", word, sizeof(word)) == 3 && !strcmp(word, "ciuki-update"));
    assert(ssh_remote_first_word("  \"ciuki-status\"  ", word, sizeof(word)) == 1 && !strcmp(word, "ciuki-status"));
    static const char *const owned[] = {"ciuki-status", "CIUKI-STATUS", "ciuki-update", "ciuki-reboot", "ciuki-logs", "ciuki-areatest", "scp", "SCP", "whoami", "ciuki-run", "ciuki-help"};
    for (size_t i = 0; i < sizeof(owned) / sizeof(*owned); i++) assert(ssh_remote_command(owned[i], 2));
    assert(ssh_remote_command("reboot", 1) && ssh_remote_command("shutdown", 1));
    assert(!ssh_remote_command("shutdown", 3) && !ssh_remote_command("reboot", 2));   /* shutdown /r /t 60 is cmd's */
    static const char *const prompt[] = {"dir", "type", "cd", "help", "exit", "TASKLIST", "md", "copy", ""};
    for (size_t i = 0; i < sizeof(prompt) / sizeof(*prompt); i++) assert(!ssh_remote_command(prompt[i], 1));
}
/* fx-sshchk: STARTUP and PROGRAMS, the commands whose providers reach the
 * Win32 registry broker or the window station, in single-command mode and
 * interactively (pty and stream), as the SSH session runs them. */
static void test_remote_session_registry(void)
{
    char *o;
    session_users = &remote_users; session_system = &remote_system; remote_registry = 0;
    static const char *const lines[] = {"STARTUP", "STARTUP LIST", "PROGRAMS", "PROGRAMS LIST"};
    for (unsigned k = 0; k < sizeof(lines) / sizeof(*lines); k++) {
        assert(single(lines[k], &o) == 0); LACKS(o, "Broken pipe"); LACKS(o, "error 32");
        HAS(o, k < 2 ? "[x] Tray" : "Half-Life"); free(o);
        char line[64]; snprintf(line, sizeof(line), "%s\r", lines[k]);
        assert(interactive(1, line, &o) == 0); LACKS(o, "Broken pipe"); HAS(o, k < 2 ? "HKLM Run" : "DOOM (shareware)"); free(o);
        snprintf(line, sizeof(line), "%s\nECHO %%ERRORLEVEL%%\n", lines[k]);
        assert(interactive(0, line, &o) == 0); HAS(o, "> 0\n"); LACKS(o, "Broken pipe"); free(o);
    }
    assert(single("STARTUP DISABLE Tray", &o) == 0); HAS(o, "Tray will not start with CiukiOS."); free(o);
    /* A Windows program's own uninstaller needs the console desktop. */
    remote_removes = 0;
    assert(single("PROGRAMS UNINSTALL Half-Life /Y", &o) == 1); HAS(o, "runs on the CiukiOS desktop"); free(o);
    assert(single("PROGRAMS UNINSTALL DOOM* /Y", &o) == 0); HAS(o, "was removed."); free(o);
    assert(remote_removes == 2);
    /* The registry unreachable: STARTUP fails with the error, PROGRAMS keeps
     * its native rows and says the Windows ones are missing (exit 1). */
    remote_registry = -EPIPE;
    assert(single("STARTUP", &o) == 1); HAS(o, "The programs that start with CiukiOS could not be read: Broken pipe"); free(o);
    assert(single("PROGRAMS", &o) == 1); HAS(o, "DOOM (shareware)"); HAS(o, "The installed Windows programs could not be read"); LACKS(o, "No programs are installed"); free(o);
    remote_registry = 0; session_users = NULL; session_system = NULL;
}
/* fx-sshchk round 3 decision 6: DIR /Q (owner), /X (8.3 short names), /T:C|A|W (time field shown and
 * sorted by), and the session user's own Regional Settings (the session's desktop.cfg). */
static int dir_short_name(void *ctx, const char *path, char out[16])
{
    (void)ctx;
    if (strstr(path, "Program Files")) { snprintf(out, 16, "PROGRA~1"); return 0; }
    if (strstr(path, "Progress.txt")) { snprintf(out, 16, "PROGRE~1.TXT"); return 0; }
    if (strstr(path, "report.txt")) { snprintf(out, 16, "REPORT.TXT"); return 0; }   /* already 8.3: no short name shown */
    return -ENOENT;
}
static int dir_long_owner;   /* round 4: an account name that makes the owner longer than 23 columns */
static int dir_accounts(void *ctx, struct cpa_request *q, struct cpa_view *v)
{
    (void)ctx; assert(q->action == CPA_READ); memset(v, 0, sizeof(*v));
    v->count = 2; v->records[0].uid = 1000; snprintf(v->records[0].name, CPA_NAME, dir_long_owner == 2 ? "Niccol\xc3\xb2" : dir_long_owner == 3 ? "Administrat\xc3\xb2reBis" : dir_long_owner ? "AdministratorePrincipale" : "CiukiUser");
    v->records[1].uid = 1001; snprintf(v->records[1].name, CPA_NAME, "Guest"); v->valid = 1;
    return 0;
}
static const struct term_users_host dir_users = {.accounts = dir_accounts};
static void dir_round3(void)
{
    char *o;
    int a = fake_create("/Documents/Progress.txt", FM_FILE); if (a < 0) a = fake_lookup("/Documents/Progress.txt");
    int b = fake_lookup("/Documents/report.txt"); assert(a >= 0 && b >= 0);
    /* Progress.txt: written 2026-11-21 14:16, created 2026-11-01 09:05, accessed 2026-11-20 00:00 (UTC) */
    fake_nodes[a].meta.modified = 1795270560; fake_nodes[a].meta.created = 1793523900; fake_nodes[a].meta.accessed = 1795132800;
    fake_nodes[a].meta.time_mask = FM_TIME_CREATED | FM_TIME_ACCESSED; fake_nodes[a].meta.uid = 1000; fake_nodes[a].meta.owner_known = 1;
    /* report.txt: written 2026-11-21 08:00, created 2026-11-10 10:00, no access time kept */
    fake_nodes[b].meta.modified = 1795248000; fake_nodes[b].meta.created = 1794650400; fake_nodes[b].meta.time_mask = FM_TIME_CREATED;
    fake_nodes[b].meta.uid = 0; fake_nodes[b].meta.owner_known = 1;
    int c = fake_lookup("/Documents/Program Files"); assert(c >= 0); fake_nodes[c].meta.uid = 4242; fake_nodes[c].meta.owner_known = 1;
    /* the session user's Regional Settings: en_US pictures from the session's desktop.cfg */
    char cfg[512]; const char *tmp = getenv("TMPDIR"); snprintf(cfg, sizeof(cfg), "%s/desktop.cfg", tmp ? tmp : ".");
    FILE *f = fopen(cfg, "w"); assert(f);
    fputs("regional_locale=en_US\nregional_date=M/d/yy\nregional_time=h:mm:ss tt\n", f); fclose(f);
    setenv("CIUKI_PROFILE_SETTINGS", cfg, 1); setenv("LC_ALL", "C", 1);   /* spawn's LC_ALL=C must not decide DIR's format */
    assert(single("DIR /A-D Progress.txt", &o) == 0); HAS(o, "11/21/2026  02:16 PM               123 Progress.txt\n"); free(o);
    f = fopen(cfg, "w"); assert(f); fputs("regional_locale=it_IT\n", f); fclose(f);
    assert(single("DIR /A-D Progress.txt", &o) == 0); HAS(o, "21/11/2026  14:16               123 Progress.txt\n"); free(o);
    /* /T:C, /T:A, /T:W and /T alone; an unknown field is an invalid switch */
    assert(single("DIR /T:C Progress.txt", &o) == 0); HAS(o, "01/11/2026  09:05               123 Progress.txt\n"); free(o);
    assert(single("DIR /TA Progress.txt", &o) == 0); HAS(o, "20/11/2026  00:00               123 Progress.txt\n"); free(o);
    assert(single("DIR /T:W Progress.txt", &o) == 0); HAS(o, "21/11/2026  14:16               123 Progress.txt\n"); free(o);
    assert(single("DIR /T report.txt", &o) == 0); HAS(o, "21/11/2026  08:00                12 report.txt\n"); free(o);
    assert(single("DIR /T:A report.txt", &o) == 0); HAS(o, "21/11/2026  08:00                12 report.txt\n"); free(o);   /* no access time kept: last write */
    assert(single("DIR /T:Z", &o) == 1); HAS(o, "Invalid switch"); free(o);
    /* /O:D sorts by the /T field: by last write report.txt (08:00) comes first, by creation Progress.txt (1 Nov) */
    assert(single("DIR /B /A-D /OD", &o) == 0); HAS(o, "report.txt\nProgress.txt\n"); free(o);
    assert(single("DIR /B /A-D /OD /T:C", &o) == 0); HAS(o, "Progress.txt\nreport.txt\n"); free(o);
    /* /Q: the owner as LookupAccountSid names it (computer\\account, NT AUTHORITY\\SYSTEM, empty when unknown) */
    session_users = &dir_users;
    assert(single("DIR /Q", &o) == 0);
    HAS(o, "               123 CIUKI-T23\\CiukiUser    Progress.txt\n");
    HAS(o, "                12 NT AUTHORITY\\SYSTEM    report.txt\n");
    HAS(o, "    <DIR>                                 Program Files\n");   /* uid 4242: no such account */
    free(o);
    assert(single("DIR /Q /W", &o) == 0); LACKS(o, "CiukiUser"); HAS(o, "[Program Files]"); free(o);   /* /W drops /Q */
    session_users = NULL;
    /* /X: the short name in 13 columns before the long name, blank for a name that is already 8.3 */
    assert(single("DIR /X", &o) == 0);
    HAS(o, "    <DIR>          PROGRA~1     Program Files\n");
    HAS(o, "               123 PROGRE~1.TXT Progress.txt\n");
    HAS(o, "                12              report.txt\n");
    free(o);
    assert(single("DIR /X /B", &o) == 0); LACKS(o, "PROGRA~1"); free(o);   /* /B drops /X */
    assert(single("DIR /X /W", &o) == 0); HAS(o, "PROGRA~1     Program Files\n"); LACKS(o, "[Program Files]"); free(o);   /* /X drops /W */
    session_users = &dir_users;
    /* round 4 decision 3: the owner (23 columns, cut) first, the short name right before the long name, as Windows */
    assert(single("DIR /X /Q Progress.txt", &o) == 0); HAS(o, "               123 CIUKI-T23\\CiukiUser    PROGRE~1.TXT Progress.txt\n"); free(o);
    assert(single("DIR /Q /X", &o) == 0);
    HAS(o, "    <DIR>                                 PROGRA~1     Program Files\n");   /* unknown owner: 23 blank columns */
    HAS(o, "                12 NT AUTHORITY\\SYSTEM                 report.txt\n");   /* already 8.3: 13 blank columns */
    free(o);
    dir_long_owner = 1;   /* an owner longer than 23 columns is cut, the name follows with no separator */
    assert(single("DIR /Q Progress.txt", &o) == 0); HAS(o, "               123 CIUKI-T23\\AdministratorProgress.txt\n"); free(o);
    assert(single("DIR /Q /X Progress.txt", &o) == 0); HAS(o, "               123 CIUKI-T23\\AdministratorPROGRE~1.TXT Progress.txt\n"); free(o);
    /* UTF-8 owners: padded and cut by characters, never inside one */
    dir_long_owner = 2;
    assert(single("DIR /Q Progress.txt", &o) == 0); HAS(o, "               123 CIUKI-T23\\Niccol\xc3\xb2      Progress.txt\n"); free(o);
    dir_long_owner = 3;
    assert(single("DIR /Q Progress.txt", &o) == 0); HAS(o, "               123 CIUKI-T23\\Administrat\xc3\xb2rProgress.txt\n"); free(o);
    dir_long_owner = 0;
    session_users = NULL;
    unsetenv("CIUKI_PROFILE_SETTINGS"); unsetenv("LC_ALL"); remove(cfg);
}

/* fx-sshchk item 7: cmd's completion (first full match, quoted, Tab cycles, Shift+Tab = ESC [ Z
 * goes back, folders only after CD/MD/RD) and cmd's DIR (header, dates, switches, internal folders). */
static void test_completion_and_dir(void)
{
    char *o, stamp[48];
    /* the date and time column: regional order and separator, dd/MM and yyyy as cmd, 12/24-hour clock */
    struct tm tm; memset(&tm, 0, sizeof(tm)); tm.tm_year = 126; tm.tm_mon = 10; tm.tm_mday = 21; tm.tm_hour = 15; tm.tm_min = 16;
    /* round 3: the Regional Settings pictures themselves (regional_model.h), not the process locale */
    term_dir_stamp("dd/MM/yyyy", "HH:mm:ss", "", "", &tm, stamp, sizeof(stamp)); HAS(stamp, "21/11/2026  15:16");          /* it_IT */
    term_dir_stamp("M/d/yy", "h:mm:ss tt", "AM", "PM", &tm, stamp, sizeof(stamp)); HAS(stamp, "11/21/2026  03:16 PM");  /* en_US */
    term_dir_stamp("yyyy-MM-dd", "HH:mm", "", "", &tm, stamp, sizeof(stamp)); HAS(stamp, "2026-11-21  15:16");
    term_dir_stamp("dd.MM.yyyy", "H.mm.ss", "", "", &tm, stamp, sizeof(stamp)); HAS(stamp, "21.11.2026  15:16");
    term_dir_stamp("'Day' d/M/yy", "hh:mm tt", "", "", &tm, stamp, sizeof(stamp)); HAS(stamp, "21/11/2026  03:16 PM");   /* quoted text skipped */
    tm.tm_hour = 0; term_dir_stamp("M/d/yyyy", "h:mm:ss tt", "AM", "PM", &tm, stamp, sizeof(stamp)); HAS(stamp, "11/21/2026  12:16 AM");
    assert(fake_create("/Documents/Program Files", FM_DIR) >= 0 && fake_create("/Documents/Programs", FM_DIR) >= 0);
    int f = fake_create("/Documents/Progress.txt", FM_FILE); assert(f >= 0);
    fake_nodes[f].meta.size = 123; fake_nodes[f].meta.modified = 1795270560;   /* 2026-11-21 14:16 UTC */
    /* the first full match (not the common prefix "Program"), quoted because of the space */
    assert(interactive(1, "ECHO Prog\t\r", &o) == 0); HAS(o, "ECHO \"Program Files\""); free(o);
    assert(interactive(1, "ECHO Prog\t\t\r", &o) == 0); HAS(o, "\r\nPrograms\r\n"); free(o);
    assert(interactive(1, "ECHO Prog\t\t\t\r", &o) == 0); HAS(o, "\r\nProgress.txt\r\n"); free(o);
    assert(interactive(1, "ECHO Prog\t\t\t\t\r", &o) == 0); HAS(o, "\r\nProgram Files\r\n"); LACKS(o, "\r\nPrograms\r\n"); free(o);   /* wraps */
    assert(interactive(1, "ECHO Prog\t\t\x1b[Z\r", &o) == 0); HAS(o, "\r\nProgram Files\r\n"); free(o);   /* Shift+Tab */
    assert(interactive(1, "ECHO Prog\x1b[Z\r", &o) == 0); HAS(o, "\r\nProgress.txt\r\n"); free(o);   /* Shift+Tab first: the last match */
    /* editing the line starts a new list */
    assert(interactive(1, "ECHO Prog\t\x7f\x7f\x7f\x7f\x7f\x7f\x7f\x7f\x7f\x7f\x7f\x7f\x7f\x7f\x7f" "rep\t\r", &o) == 0); HAS(o, "\r\nreport.txt\r\n"); free(o);
    /* CD: folders only (Progress.txt is skipped) */
    assert(interactive(1, "CD Prog\t\t\t\rCD\r", &o) == 0); HAS(o, "C:\\Documents\\Program Files\r\n"); free(o);
    assert(interactive(1, "CD Programs\rCD ..\rCD Prog\t\t\rCD\r", &o) == 0); HAS(o, "C:\\Documents\\Programs\r\n"); free(o);
    /* DIR: cmd's header, date and time columns, sizes with separators, summary */
    assert(single("DIR", &o) == 0);
    HAS(o, " Volume in drive C has no label.\n"); HAS(o, " Directory of C:\\Documents\n\n");
    HAS(o, "    <DIR>          Program Files\n"); HAS(o, "               123 Progress.txt\n");   /* thousands separators: terminal_disk_test.c */
    HAS(o, "                12 report.txt\n"); HAS(o, " File(s) "); HAS(o, "               2 Dir(s)");
    free(o);
    assert(single("DIR /-C Progress.txt", &o) == 0); HAS(o, "               123 Progress.txt\n"); HAS(o, "               1 File(s)            123 bytes\n"); free(o);
    assert(single("DIR /B", &o) == 0); HAS(o, "report.txt\nProgram Files\n"); LACKS(o, "Volume"); free(o);   /* no /O: the folder's own order, as FAT */
    assert(single("DIR /B /ON", &o) == 0); HAS(o, "Program Files\nPrograms\nProgress.txt\nreport.txt\n"); free(o);
    assert(single("DIR /B /O", &o) == 0); HAS(o, "Program Files\nPrograms\n.terminal_history\nProgress.txt\nreport.txt\n"); free(o);   /* folders first */
    assert(single("DIR /B /O-N", &o) == 0); HAS(o, "report.txt\nProgress.txt\nPrograms\nProgram Files\n"); free(o);
    assert(single("DIR /B /OS /A-D", &o) == 0); HAS(o, "report.txt\nProgress.txt\n"); free(o);
    assert(single("DIR /B /A-D /ON", &o) == 0); HAS(o, "Progress.txt\nreport.txt\n"); LACKS(o, "Programs"); free(o);
    assert(single("DIR /B /AD /ON", &o) == 0); HAS(o, "Program Files\nPrograms\n"); LACKS(o, "report"); free(o);
    assert(single("DIR /W", &o) == 0); HAS(o, "[Program Files]"); HAS(o, "[Programs]"); free(o);
    assert(single("DIR /Z", &o) == 1); HAS(o, "Invalid switch - \"Z\"."); free(o);
    assert(single("DIR nosuch.zzz", &o) == 1); HAS(o, "File Not Found"); free(o);
    /* DIR /S (round 1: "Invalid argument (error 22)"): every folder with matches, then the totals */
    int g = fake_create("/Documents/Programs/deep.txt", FM_FILE); assert(g >= 0); fake_nodes[g].meta.size = 5;
    assert(single("DIR /S *.txt", &o) == 0);
    HAS(o, " Directory of C:\\Documents\\Programs\n\n"); HAS(o, " deep.txt\n"); HAS(o, "     Total Files Listed:\n");
    HAS(o, "               3 File(s)            140 bytes\n");
    free(o);
    assert(single("DIR /S /B *.txt", &o) == 0); HAS(o, "C:\\Documents\\Programs\\deep.txt\n"); HAS(o, "C:\\Documents\\report.txt\n"); free(o);
    /* the internal POSIX folders at the root of C: are hidden+system: only with /A, never walked by /S */
    assert(fake_create("/dev", FM_DIR) >= 0 && fake_create("/mnt", FM_DIR) >= 0 && fake_create("/mnt/d", FM_DIR) >= 0);
    assert(fake_create("/Games", FM_DIR) >= 0);
    assert(single("DIR /B C:\\", &o) == 0); HAS(o, "Games\n"); LACKS(o, "dev\n"); LACKS(o, "mnt\n"); free(o);
    assert(single("DIR /B /A C:\\", &o) == 0); HAS(o, "dev\n"); HAS(o, "mnt\n"); HAS(o, "Games\n"); free(o);
    assert(single("DIR /B /AHS C:\\", &o) == 0); HAS(o, "dev\n"); LACKS(o, "Games"); free(o);
    assert(single("DIR /S /B /A C:\\", &o) == 0); LACKS(o, "C:\\mnt\\d"); HAS(o, "C:\\Documents\\Programs\\deep.txt"); free(o);
    dir_round3();
}

/* fx-sshchk item 8: RD /S [/Q] and DELTREE [/Y] remove a tree (Files' delete job, permanent), audited. */
static void make_tree(const char *root)
{
    char p[FM_PATH];
    assert(fake_create(root, FM_DIR) >= 0);
    snprintf(p, sizeof(p), "%s/sub", root); assert(fake_create(p, FM_DIR) >= 0);
    snprintf(p, sizeof(p), "%s/sub/deep.txt", root); assert(fake_create(p, FM_FILE) >= 0);
    snprintf(p, sizeof(p), "%s/top.txt", root); assert(fake_create(p, FM_FILE) >= 0);
}
static void test_tree_removal(void)
{
    char *o;
    make_tree("/Documents/Tree");
    assert(single("RD /Documents/Tree", &o) != 0); assert(fake_lookup("/Documents/Tree/top.txt") >= 0); free(o);   /* not empty */
    audit_log[0] = 0;
    assert(single("RD /S /Q /Documents/Tree", &o) == 0); free(o);
    assert(fake_lookup("/Documents/Tree") < 0 && fake_lookup("/Documents/Tree/sub/deep.txt") < 0);
    HAS(audit_log, "rd /s C:\\Documents\\Tree result=0");
    /* without /Q: cmd's question; No keeps the tree, Yes removes it */
    make_tree("/Documents/Tree");
    assert(interactive(0, "RD /S Tree\nn\n", &o) == 0); HAS(o, "C:\\Documents\\Tree, Are you sure (Y/N)? "); free(o);
    assert(fake_lookup("/Documents/Tree/sub/deep.txt") >= 0);
    assert(interactive(0, "rmdir /s Tree\ny\n", &o) == 0); free(o);
    assert(fake_lookup("/Documents/Tree") < 0);
    assert(single("RD /S /Q /Documents/NoSuch", &o) == 2); HAS(o, "The system cannot find the file specified."); free(o);
    assert(single("RD /S /Q C:\\", &o) != 0); free(o);   /* never a drive root */
    /* DELTREE: Windows 98's question, /Y, files and wildcards */
    make_tree("/Documents/Old1"); make_tree("/Documents/Old2");
    assert(interactive(0, "DELTREE Old1\nn\n", &o) == 0); HAS(o, "Delete directory \"Old1\" and all its subdirectories? [yn] "); free(o);
    assert(fake_lookup("/Documents/Old1/top.txt") >= 0);
    audit_log[0] = 0;
    assert(single("DELTREE /Y /Documents/Old*", &o) == 0); HAS(o, "Deleting Old1..."); HAS(o, "Deleting Old2..."); free(o);
    assert(fake_lookup("/Documents/Old1") < 0 && fake_lookup("/Documents/Old2") < 0);
    HAS(audit_log, "deltree C:\\Documents\\Old1 result=0"); HAS(audit_log, "deltree C:\\Documents\\Old2 result=0");
    assert(fake_create("/Documents/loose.tmp", FM_FILE) >= 0);
    assert(single("DELTREE /Y C:\\Documents\\loose.tmp", &o) == 0); free(o); assert(fake_lookup("/Documents/loose.tmp") < 0);
    assert(single("DELTREE", &o) != 0); HAS(o, "The syntax of the command is incorrect."); free(o);
    assert(single("DELTREE /?", &o) == 0); HAS(o, "DELTREE [/Y]"); free(o);
    assert(single("RD /?", &o) == 0); HAS(o, "RD [/S] [/Q]"); free(o);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    snprintf(output_path, sizeof(output_path), "%s/console-output", tmp ? tmp : ".");
    setup_tree();
    test_pty_editing();
    test_running_command_input();
    test_single_command();
    test_admin_commands();
    test_audit();
    test_remote_list();
    test_remote_session_registry();
    test_completion_and_dir();
    test_tree_removal();
    console_test_unlink(output_path);
    puts("terminal-console: PASS");
    return 0;
}
