/* SPDX-License-Identifier: MIT
 * fx-sshcmd: the administrative commands the command prompt lacked for parity
 * with the graphical tools (docs/design/ssh-admin.md), on the providers those
 * tools use: the process list and End Task of Task Manager (TASKLIST,
 * TASKKILL), the power request of Shut Down (SHUTDOWN /s /r /t /a), system
 * call 97 of Date/Time Properties with the bundled zone list (TZUTIL, TIME
 * and DATE), and the facts System Information shows (SYSTEMINFO, HOSTNAME,
 * WHOAMI). Windows names, switches and messages follow the Windows command
 * reference (learn.microsoft.com/windows-server/administration/windows-commands/
 * shutdown, tasklist, taskkill, systeminfo, tzutil, time, date, hostname,
 * whoami). Every command answers /? (term_usage, one table: a lane adding a
 * command adds its row). */
#include "terminal.h"
/* The command modules (admin_users.c, admin_system.c, settings.c) are linked in the Terminal
 * and cmd; host fixtures may link the commands alone (as commands.c does for recovery/disk). */
#pragma weak term_admin_users
#pragma weak term_admin_system
#pragma weak term_settings
#pragma weak term_power_extra
#pragma weak term_users_usage
#pragma weak term_system_usage
#pragma weak term_settings_usage
#include "l10n.h"
#include "../../sdk/private/machine_folders.h"
#include "../tasks/model.h"
#include <ciuki/tzdata.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static int same(const char *a, const char *b) { return !strcasecmp(a, b); }
static void audit(struct terminal *t, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void audit(struct terminal *t, const char *format, ...)
{
    if (!t->host.audit) return;
    char text[200]; va_list ap; va_start(ap, format); vsnprintf(text, sizeof(text), format, ap); va_end(ap);
    t->host.audit(t->host.ctx, text);
}

/* ---- /? help: one row per command (struct term_usage_row: terminal.h) ---- */
static const struct term_usage_row usages[] = {
    {"DIR", N_("Lists the files and folders of a folder.\n\nDIR [drive:][path][filename] [/A[[:]attributes]] [/B] [/L] [/O[[:]sortorder]]\n    [/P] [/S] [/W] [/-C]\n\n  /A  D folders  H hidden  S system  R read-only  A archive  - prefix means not\n  /B  names only          /O  N name  E extension  G folders first  S size  D date\n  /S  every subfolder     /W  wide list   /P  one screen at a time   /-C  no separators\n")},
    {"CD", N_("Shows or changes the current folder.\n\nCD [drive:][path]\nCD ..\n")},
    {"COPY", N_("Copies files to another place.\n\nCOPY source destination\n")},
    {"MOVE", N_("Moves files and renames folders.\n\nMOVE source destination\n")},
    {"REN", N_("Renames a file or folder.\n\nREN [drive:][path]name newname\n")},
    {"DEL", N_("Deletes files.\n\nDEL [drive:][path]names\n")},
    {"MD", N_("Creates a folder.\n\nMD [drive:]path\n")},
    {"RD", N_("Removes a folder.\n\nRD [/S] [/Q] [drive:]path\n\n  /S  Removes the folder with all its files and subfolders.\n  /Q  Quiet mode: does not ask before removing a tree with /S.\n")},
    {"DELTREE", N_("Deletes a directory and all the subdirectories and files in it.\n\nDELTREE [/Y] [drive:]path [[drive:]path[...]]\n\n  /Y  Suppresses prompting to confirm you want to delete the subdirectory.\n")},
    {"TYPE", N_("Shows the contents of text files.\n\nTYPE [drive:][path]filename\n")},
    {"CLS", N_("Clears the screen.\n\nCLS\n")},
    {"ECHO", N_("Shows a message, or turns command echoing on or off.\n\nECHO [ON | OFF]\nECHO [message]\n")},
    {"VER", N_("Shows the CiukiOS version.\n\nVER\n")},
    {"HELP", N_("Lists the commands. Type a command followed by /? for its help.\n\nHELP\n")},
    {"EXIT", N_("Ends the command prompt or the current batch file.\n\nEXIT [/B] [exitcode]\n")},
    {"START", N_("Starts a program of the Start menu in its own window, or opens a file, folder, shortcut or web address as a double-click does (programs, MS-DOS programs, documents by their associated program).\n\nSTART program [file]\nSTART path | URL\n")},
    {"RUN", N_("Runs a native program with this command line as its console.\n\nRUN program [arguments]\n")},
    {"SET", N_("Shows, sets or removes environment variables.\n\nSET [variable=[string]]\n")},
    {"ATTRIB", N_("Shows or changes file attributes.\n\nATTRIB [+R | -R] [+A | -A] [+S | -S] [+H | -H] [drive:][path][filename]\n")},
    {"COMPACT", N_("Displays or alters the compression of files on NTFS partitions.\n\nCOMPACT [/C | /U] [/S[:dir]] [/A] [/I] [/F] [/Q] [filename [...]]\n\n  /C  Compresses the specified files. Directories are marked so that files added afterwards are compressed.\n  /U  Uncompresses the specified files. Directories are marked so that files added afterwards are not compressed.\n  /S  Performs the operation on files in the given directory and all subdirectories (default: the current directory).\n  /A  Displays files with the hidden or system attributes.\n  /I  Continues the operation after errors.\n  /F  Forces the compression of files already compressed (finishes an interrupted one).\n  /Q  Reports only the most essential information.\n\nWithout parameters COMPACT shows the compression state of the current directory and its files.\n")},
    {"LABEL", N_("Shows or changes the volume label of a disk.\n\nLABEL [drive:][label]\n")},
    {"VOL", N_("Shows the volume label of a disk.\n\nVOL [drive:]\n")},
    {"FIND", N_("Searches for a text string in files or in the input.\n\nFIND [/V] [/C] [/N] [/I] \"string\" [[drive:][path]filename...]\n")},
    {"SORT", N_("Sorts the lines of the input.\n\nSORT [/R] [[drive:][path]filename]\n")},
    {"MORE", N_("Shows the input one screen at a time.\n\nMORE [[drive:][path]filename]\n")},
    {"FORMAT", N_("Formats a disk.\n\nFORMAT drive: [/Q] [/FS:FAT12|FAT16|FAT32|EXFAT] [/V:label] YES\n")},
    {"REG", N_("Reads and changes the registry.\n\nREG QUERY|ADD|DELETE|IMPORT|EXPORT root\\key [name [value]]\n")},
    {"PING", N_("Checks that another computer answers on the network.\n\nPING host\n")},
    {"TRACERT", N_("Shows the route to another computer.\n\nTRACERT host\n")},
    {"IPCONFIG", N_("Shows the network configuration.\n\nIPCONFIG [/ALL | /RELEASE | /RENEW]\n")},
    {"NETSTAT", N_("Shows network connections and statistics.\n\nNETSTAT [-S]\n")},
    {"NET", N_("Network commands.\n\nNET [USE | LOGON | TIME]\n")},
    {"AUDIO", N_("Shows or changes the master volume.\n\nAUDIO [VOLUME 0..100 | MUTE | UNMUTE]\n")},
    {"MEM", N_("Shows the memory in use and free.\n\nMEM\n")},
    {"TASKS", N_("Lists the processes, or ends one.\n\nTASKS [KILL pid]\n")},
    {"DISPLAY", N_("Shows the screen mode and the available modes.\n\nDISPLAY\n")},
    {"LUA", N_("Runs a Lua script, or the interactive Lua prompt.\n\nLUA [script.lua [arguments]]\n")},
    {"SCANREG", N_("Registry Checker.\n\nSCANREG [/BACKUP] [/COMMENT=text] [/RESTORE [n]] [/FIX]\n")},
    {"SFC", N_("System File Checker.\n\nSFC [/UPDATE file | /RESTORE file source]\n")},
    /* SCANDISK (recovery.c), CHKDSK, DEFRAG, DISKPART and FSUTIL (diskcmds.c,
     * diskpart.c) print their own /? text since fx-sshdisk: no row here, so
     * that table and command never disagree. */
    {"TASKLIST", N_("Lists the running processes and the session of each (Console, SSH#n for a remote session, Services).\n\nTASKLIST [/FO TABLE|LIST|CSV] [/NH] [/FI \"IMAGENAME eq name\" | \"PID eq n\" | \"SESSION eq n\" | \"SESSIONNAME eq name\"]\n")},
    {"TASKKILL", N_("Ends one or more processes.\n\nTASKKILL {/PID pid | /IM imagename} [/T] [/F]\n  /T  also ends the processes it started\n  /F  ends the process without asking it to close\n")},
    {"SHUTDOWN", N_("Shuts down or restarts the computer.\n\nSHUTDOWN [/S | /R | /A] [/T seconds] [/F] [/C \"comment\"]\nSHUTDOWN /L | /H [/F] | /STANDBY [/F]\n  /S  shut down       /R  restart\n  /T  wait the given seconds first (0 to 315360000; Ctrl+C cancels)\n  /A  abort a shutdown that is waiting\n  /L  log off this session   /H  hibernate   /STANDBY  stand by\n  /F  with /H or /STANDBY: programs are not asked first and cannot refuse\n")},
    {"REBOOT", N_("Restarts the computer (SHUTDOWN /R /T 0).\n\nREBOOT\n")},
    {"SYSTEMINFO", N_("Shows the computer's configuration.\n\nSYSTEMINFO\n")},
    {"HOSTNAME", N_("Shows the computer name.\n\nHOSTNAME\n")},
    {"WHOAMI", N_("Shows the account of this session.\n\nWHOAMI\n")},
    {"TZUTIL", N_("Shows or sets the time zone.\n\nTZUTIL /G\nTZUTIL /L\nTZUTIL /S \"time zone ID[_dstoff]\"\n")},
    {"TIME", N_("Shows or sets the system time.\n\nTIME [/T | hh:mm[:ss]]\n")},
    {"DATE", N_("Shows or sets the system date.\n\nDATE [/T | yyyy-mm-dd | dd/mm/yyyy]\n")},
    {"CALL", N_("Runs a batch file from another one.\n\nCALL [drive:][path]filename [arguments]\n")},
    {"GOTO", N_("Continues a batch file at a label.\n\nGOTO label\n")},
    {"IF", N_("Runs a command when a condition holds.\n\nIF [NOT] ERRORLEVEL number command\nIF [NOT] string1==string2 command\nIF [NOT] EXIST filename command\n")},
    {"FOR", N_("Runs a command for each item of a set.\n\nFOR %variable IN (set) DO command\n")},
    {"SHIFT", N_("Shifts the batch file parameters.\n\nSHIFT\n")},
    {"PAUSE", N_("Waits for a key.\n\nPAUSE\n")},
    {"REM", N_("A comment in a batch file.\n\nREM [comment]\n")},
};
static const char *const aliases[][2] = {
    {"LS", "DIR"}, {"CP", "COPY"}, {"MV", "MOVE"}, {"RM", "DEL"}, {"MKDIR", "MD"}, {"RMDIR", "RD"},
    {"CAT", "TYPE"}, {"CLEAR", "CLS"}, {"CHDIR", "CD"}, {"ERASE", "DEL"}, {"RENAME", "REN"},
};
int term_usage(struct terminal *t, const char *name)
{
    for (size_t i = 0; i < sizeof(aliases) / sizeof(*aliases); i++) if (same(name, aliases[i][0])) name = aliases[i][1];
    for (size_t i = 0; i < sizeof(usages) / sizeof(*usages); i++)
        if (same(name, usages[i].name)) { term_write(t, _(usages[i].text)); return 1; }
    /* fx-sshcmd round 2: the command modules' own tables. */
    static const struct term_usage_row *const modules[] = {term_users_usage, term_system_usage, term_settings_usage};
    for (size_t m = 0; m < sizeof(modules) / sizeof(*modules); m++)
        for (const struct term_usage_row *row = modules[m]; row && row->name; row++)
            if (same(name, row->name)) {
                if (same(name,"DISPLAY3D") || same(name,"WATCHDOG")) {
                    char path[256], shown[260];
                    const char *folder=ciuki_machine_folder(CIUKI_FOLDER_SETTINGS,"/System/Settings");
                    snprintf(path,sizeof(path),"%s/%s",folder,same(name,"DISPLAY3D") ? "display3d.cfg" : "watchdog.cfg");
                    snprintf(shown,sizeof(shown),"C:%s",path);
                    for (char *p=shown;*p;p++) if (*p=='/') *p='\\';
                    term_printf(t,_(row->text),shown);
                } else term_write(t, _(row->text));
                return 1;
            }
    return 0;
}

/* ---- TASKLIST, TASKKILL ---- */
static struct tm_model *process_list(struct terminal *t, int *error)
{
    void *buffer = malloc(TM_LIST_BYTES); struct tm_model *m = calloc(1, sizeof(*m));
    if (!buffer || !m) { free(buffer); free(m); *error = -ENOMEM; return NULL; }
    tm_init(m);
    int r = t->host.processes ? t->host.processes(t->host.ctx, buffer, TM_LIST_BYTES) : -ENOSYS;
    if (r >= 0) r = tm_update(m, buffer, TM_LIST_BYTES, r);
    free(buffer);
    if (r < 0) { free(m); *error = r; return NULL; }
    *error = 0; return m;
}
static const char *image_name(const struct tm_process *p)
{
    const char *base = strrchr(p->name, '/');
    return base ? base + 1 : p->name;
}
struct filter { int field; unsigned long pid; const char *image; int negate; };   /* field: 0 none, 1 image, 2 pid, 3 session, 4 session name */
static int parse_filter(const char *text, struct filter *f)
{
    char field[16], op[4], value[64];
    if (sscanf(text, "%15s %3s %63[^\n]", field, op, value) != 3) return -EINVAL;
    if (!same(op, "eq") && !same(op, "ne")) return -EINVAL;
    f->negate = same(op, "ne");
    if (same(field, "IMAGENAME")) { static char image[64]; snprintf(image, sizeof(image), "%s", value); f->image = image; f->field = 1; return 0; }
    if (same(field, "PID")) { char *end; f->pid = strtoul(value, &end, 10); if (*end) return -EINVAL; f->field = 2; return 0; }
    /* fx-sshfix M2: tasklist's SESSION and SESSIONNAME filters. */
    if (same(field, "SESSION")) { char *end; f->pid = strtoul(value, &end, 10); if (*end || !value[0]) return -EINVAL; f->field = 3; return 0; }
    if (same(field, "SESSIONNAME")) { static char name[64]; snprintf(name, sizeof(name), "%s", value); f->image = name; f->field = 4; return 0; }
    return -EINVAL;
}
static int filter_match(const struct filter *f, const struct tm_process *p)
{
    char session[32]; tm_format_session(session, sizeof(session), p);
    int hit = f->field == 0 ? 1 : f->field == 1 ? term_wildcard(f->image, image_name(p)) :
        f->field == 3 ? p->session_known && p->session_id == f->pid : f->field == 4 ? p->session_known && term_wildcard(f->image, session) :
        p->pid == f->pid;
    return f->negate ? !hit : hit;
}
static int cmd_tasklist(struct terminal *t, int n, char **a)
{
    int format = 0, header = 1; struct filter f = {0};   /* format: 0 table, 1 list, 2 csv */
    for (int i = 1; i < n; i++) {
        if (same(a[i], "/NH")) header = 0;
        else if (same(a[i], "/FO") && i + 1 < n) { i++; format = same(a[i], "TABLE") ? 0 : same(a[i], "LIST") ? 1 : same(a[i], "CSV") ? 2 : -1; if (format < 0) return -EINVAL; }
        else if (same(a[i], "/FI") && i + 1 < n) { if (parse_filter(a[++i], &f)) { term_write(t, _("ERROR: The search filter cannot be recognized.\n")); return -EINVAL; } }
        else return -EINVAL;
    }
    if (format == 1 && !header) { term_write(t, _("ERROR: /NH is valid only with the TABLE and CSV formats.\n")); return -EINVAL; }
    int r; struct tm_model *m = process_list(t, &r);
    if (!m) return r;
    unsigned shown = 0;
    /* fx-sshfix M2: tasklist's columns, Session Name and Session# included
     * (learn.microsoft.com/windows-server/administration/windows-commands/tasklist);
     * a kernel before fx-sshfix reports no session (both left empty). */
    if (format == 0 && header) term_write(t, _("Image Name                     PID Session Name        Session#    Mem Usage\n========================= ======== ================ =========== ============\n"));
    if (format == 2 && header) term_write(t, _("\"Image Name\",\"PID\",\"Session Name\",\"Session#\",\"Mem Usage\"\n"));
    for (unsigned i = 0; i < m->count; i++) {
        const struct tm_process *p = &m->processes[i];
        if (!filter_match(&f, p)) continue;
        char memory[32], session[32], number[16];
        tm_format_k(memory, sizeof(memory), (uint64_t)p->pages * 4);
        tm_format_session(session, sizeof(session), p);
        if (p->session_known) snprintf(number, sizeof(number), "%u", (unsigned)p->session_id); else number[0] = 0;
        if (format == 0) term_printf(t, "%-25.25s %8u %-16.16s %11s %12s\n", image_name(p), p->pid, session, number, memory);
        else if (format == 2) term_printf(t, "\"%s\",\"%u\",\"%s\",\"%s\",\"%s\"\n", image_name(p), p->pid, session, number, memory);
        else term_printf(t, _("%sImage Name:   %s\nPID:          %u\nSession Name: %s\nSession#:     %s\nMem Usage:    %s\n"), shown ? "\n" : "", image_name(p), p->pid, session, number, memory);
        shown++;
    }
    free(m);
    if (!shown) term_write(t, _("INFO: No tasks are running which match the specified criteria.\n"));
    return 0;
}
/* Ends pid and, with /T, every process whose parent chain reaches it (children first). */
static int end_tree(struct terminal *t, const struct tm_model *m, uint32_t pid, int tree, int force, unsigned depth)
{
    int failed = 0;
    if (tree && depth < 16)
        for (unsigned i = 0; i < m->count; i++)
            if (m->processes[i].ppid == pid && m->processes[i].pid != pid) failed |= end_tree(t, m, m->processes[i].pid, tree, force, depth + 1);
    int r = t->host.kill ? t->host.kill(t->host.ctx, pid) : -ENOSYS;
    if (r) {
        term_printf(t, _("ERROR: The process with PID %u could not be terminated.\nReason: %s\n"), pid, term_strerror(-r));
        return 1;
    }
    if (force) term_printf(t, _("SUCCESS: The process with PID %u has been terminated.\n"), pid);
    else term_printf(t, _("SUCCESS: Sent termination signal to the process with PID %u.\n"), pid);
    return failed;
}
static int cmd_taskkill(struct terminal *t, int n, char **a)
{
    unsigned long pids[TERM_ARGS]; const char *images[TERM_ARGS]; unsigned pid_count = 0, image_count = 0; int tree = 0, force = 0;
    for (int i = 1; i < n; i++) {
        if (same(a[i], "/T")) tree = 1;
        else if (same(a[i], "/F")) force = 1;
        else if (same(a[i], "/PID") && i + 1 < n) { char *end; pids[pid_count] = strtoul(a[++i], &end, 10); if (*end || !pids[pid_count] || pids[pid_count] > INT_MAX) return -EINVAL; pid_count++; }
        else if (same(a[i], "/IM") && i + 1 < n) images[image_count++] = a[++i];
        else return -EINVAL;
    }
    if (!pid_count && !image_count) { term_write(t, _("ERROR: Invalid syntax. Neither /PID nor /IM were specified.\n")); return -EINVAL; }
    int r; struct tm_model *m = process_list(t, &r);
    if (!m) return r;
    int failed = 0, missing = 0;
    for (unsigned k = 0; k < pid_count; k++) {
        if (!tm_find(m, (uint32_t)pids[k])) { term_printf(t, _("ERROR: The process \"%lu\" not found.\n"), pids[k]); missing = 1; continue; }
        audit(t, "taskkill pid=%lu", pids[k]);   /* l10n-ignore */
        failed |= end_tree(t, m, (uint32_t)pids[k], tree, force, 0);
    }
    for (unsigned k = 0; k < image_count; k++) {
        int found = 0;
        for (unsigned i = 0; i < m->count; i++) {
            if (!term_wildcard(images[k], image_name(&m->processes[i]))) continue;
            found = 1;
            audit(t, "taskkill image=%s pid=%u", images[k], (unsigned)m->processes[i].pid);   /* l10n-ignore */
            failed |= end_tree(t, m, m->processes[i].pid, tree, force, 0);
        }
        if (!found) { term_printf(t, _("ERROR: The process \"%s\" not found.\n"), images[k]); missing = 1; }
    }
    free(m);
    return missing ? 128 : failed ? 1 : 0;   /* taskkill's exit codes: 128 not found, 1 failure */
}

/* ---- SHUTDOWN ---- */
static int cmd_shutdown(struct terminal *t, int n, char **a)
{
    unsigned action = 0; int abort = 0, delay_set = 0, extra = 0, force = 0; unsigned long delay = 0;
    if (same(a[0], "REBOOT")) { if (n != 1) return -EINVAL; action = CIUKI_POWER_REBOOT; delay_set = 1; }
    for (int i = 1; i < n; i++) {
        if (same(a[i], "/S") || same(a[i], "-S") || same(a[i], "/P")) action = CIUKI_POWER_OFF;
        else if (same(a[i], "/R") || same(a[i], "-R")) action = CIUKI_POWER_REBOOT;
        else if (same(a[i], "/A") || same(a[i], "-A")) abort = 1;
        else if (same(a[i], "/F") || same(a[i], "-F")) force = 1;   /* fx-sshfix round 3: honoured with /H and /STANDBY */
        else if ((same(a[i], "/T") || same(a[i], "-T")) && i + 1 < n) {
            char *end; delay = strtoul(a[++i], &end, 10);
            if (*end || !*a[i] || delay > 315360000ul) { term_write(t, _("The time-out is 0 to 315360000 seconds.\n")); return -EINVAL; }
            delay_set = 1;
        }
        else if ((same(a[i], "/C") || same(a[i], "-C")) && i + 1 < n) { if (strlen(a[++i]) > 512) return -EINVAL; }
        /* fx-sshcmd round 2: /L logs off this session, /H hibernates, /STANDBY (a CiukiOS switch:
         * Windows has Stand By only in its Shut Down dialog) stands by (admin_system.c). */
        else if (same(a[i], "/L") || same(a[i], "-L")) extra = TERM_POWER_LOGOFF_SELF;
        else if (same(a[i], "/H") || same(a[i], "-H")) extra = TERM_POWER_HIBERNATE;
        else if (same(a[i], "/STANDBY")) extra = TERM_POWER_STANDBY;
        else if (same(a[i], "/G") || same(a[i], "/O")) { term_printf(t, _("SHUTDOWN %s is not available on CiukiOS.\n"), a[i]); return -ENOTSUP; }
        else return -EINVAL;
    }
    if (extra) {
        if (action || abort || delay_set) return -EINVAL;   /* Windows: /l and /h take no time-out */
        /* fx-sshfix round 3: Windows "The /f switch can be used with the /h
         * switch": forces running applications "to close without warning
         * users" - for a sleep, no PBT_APMQUERYSUSPEND (admin_system.c).
         * term_power_extra is weak (fixtures without admin_system.c). */
        return term_power_extra ? term_power_extra(t, extra | (force && extra != TERM_POWER_LOGOFF_SELF ? TERM_POWER_FORCE : 0)) : -ENOTSUP;
    }
    if (abort) {
        if (action) return -EINVAL;
        /* A waiting SHUTDOWN /T belongs to its own command line, where Ctrl+C cancels it. */
        term_write(t, _("Unable to abort the system shutdown because no shutdown was in progress.(1116)\n"));
        return 1116;
    }
    if (!action) { term_usage(t, "SHUTDOWN"); return 0; }
    if (!delay_set) delay = 30;   /* the Windows default time-out */
    if (!t->host.power) return -ENOSYS;
    audit(t, "shutdown %s delay=%lu", action == CIUKI_POWER_REBOOT ? "restart" : "off", delay);   /* l10n-ignore */
    if (delay) {
        term_printf(t, action == CIUKI_POWER_REBOOT ? _("CiukiOS will restart in %lu seconds. Ctrl+C cancels.\n") : _("CiukiOS will shut down in %lu seconds. Ctrl+C cancels.\n"), delay);
        time_t start = t->host.now ? t->host.now(t->host.ctx) : time(NULL);
        for (;;) {
            if (t->host.pump) t->host.pump(t->host.ctx);
            if (t->interrupted || t->quit) { term_write(t, _("The shutdown was cancelled.\n")); audit(t, "shutdown cancelled"); return -EINTR; }   /* l10n-ignore */
            time_t now = t->host.now ? t->host.now(t->host.ctx) : time(NULL);
            if (now - start >= (time_t)delay) break;
            struct timespec pause = {.tv_sec = 0, .tv_nsec = 50000000}; nanosleep(&pause, NULL);
        }
    }
    int r = t->host.power(t->host.ctx, action);
    if (!r) term_write(t, _("Power request sent.\n"));
    return r;
}

/* ---- SYSTEMINFO, HOSTNAME, WHOAMI ---- */
static int system_info(struct terminal *t, struct term_system_info *s)
{
    memset(s, 0, sizeof(*s));
    return t->host.system_info ? t->host.system_info(t->host.ctx, s) : -ENOSYS;
}
static const char *or_na(const char *s) { return s && *s ? s : _("Not available"); }
/* fx-sshchk: one display line per field, as Windows' SYSTEMINFO prints
 * them: control bytes (the kernel's boot options carried a line break
 * before "hwprofile=0") become spaces, runs of spaces (the CPUID brand
 * string pads with them) one space, no leading or trailing space. */
static void one_line(char *s, size_t cap)
{
    if (!s || !cap) return;
    size_t w = 0; int space = 1;
    for (size_t r = 0; r < cap && s[r]; r++) {
        unsigned char c = (unsigned char)s[r];
        if (c < 0x20 || c == 0x7f) c = ' ';
        if (c == ' ') { if (space) continue; space = 1; } else space = 0;
        s[w++] = (char)c;
    }
    while (w && s[w - 1] == ' ') w--;
    s[w < cap ? w : cap - 1] = 0;
}
static void megabytes(char *out, size_t cap, uint64_t kb)
{
    char grouped[32]; tm_format_k(grouped, sizeof(grouped), kb / 1024);   /* "1,234 K" */
    char *k = strrchr(grouped, ' '); if (k) *k = 0;
    snprintf(out, cap, "%s MB", grouped);
}
static int cmd_systeminfo(struct terminal *t, int n, char **a)
{
    (void)a;
    if (n != 1) return -EINVAL;
    struct term_system_info *s = malloc(sizeof(*s));
    if (!s) return -ENOMEM;
    int r = system_info(t, s);
    if (r) { free(s); return r; }
    char *fields[] = {s->host_name, s->os_name, s->os_version, s->build, s->manufacturer, s->cpu_vendor, s->cpu_brand,
                      s->boot_options, s->time_zone, s->user};
    const size_t caps[] = {sizeof(s->host_name), sizeof(s->os_name), sizeof(s->os_version), sizeof(s->build), sizeof(s->manufacturer),
                           sizeof(s->cpu_vendor), sizeof(s->cpu_brand), sizeof(s->boot_options), sizeof(s->time_zone), sizeof(s->user)};
    for (unsigned k = 0; k < sizeof(fields) / sizeof(*fields); k++) one_line(fields[k], caps[k]);
    s->net_driver[sizeof(s->net_driver) - 1] = 0; one_line(s->net_driver, sizeof(s->net_driver));
    /* Windows: "OS Version: 5.1.2600 Service Pack 3 Build 2600"; here the
     * product version and the build identity (ciuki-status build=). */
    char version[160];
    if (s->os_version[0] && s->build[0]) snprintf(version, sizeof(version), _("%s Build %s"), s->os_version, s->build);
    else snprintf(version, sizeof(version), "%s", s->os_version);
    int e; struct tm_model *m = process_list(t, &e);
    if (m) { s->total_kb = (uint64_t)m->system.usable_pages * 4; s->free_kb = (uint64_t)m->system.free_pages * 4; free(m); }
    char boot[64] = "", up[64], total[32], available[32];
    if (s->boot_time) { time_t b = (time_t)s->boot_time; struct tm *tm = localtime(&b); if (tm) strftime(boot, sizeof(boot), "%Y-%m-%d, %H:%M:%S", tm); }
    unsigned long long sec = s->uptime_ms / 1000;
    snprintf(up, sizeof(up), "%llu h %02llu min %02llu s", sec / 3600, (sec / 60) % 60, sec % 60);
    megabytes(total, sizeof(total), s->total_kb); megabytes(available, sizeof(available), s->free_kb);
    term_printf(t, _("Host Name:                 %s\nOS Name:                   %s\nOS Version:                %s\nOS Build:                  %s\nOS Manufacturer:           %s\n"),
                or_na(s->host_name), or_na(s->os_name), or_na(version), or_na(s->build), or_na(s->manufacturer));
    term_printf(t, _("System Boot Time:          %s\nSystem Up Time:            %s\n"), or_na(boot), up);
    term_printf(t, _("Processor(s):              1 Processor(s) Installed.\n                           [01]: %s Family %u Model %u Stepping %u %s\n"),
                or_na(s->cpu_vendor), s->cpu_family, s->cpu_model, s->cpu_stepping, s->cpu_brand);
    term_printf(t, _("Total Physical Memory:     %s\nAvailable Physical Memory: %s\n"), s->total_kb ? total : _("Not available"), s->total_kb ? available : _("Not available"));
    term_printf(t, _("Boot Options:              %s\nTime Zone:                 %s\nLogged On User:            %s\n"), or_na(s->boot_options), or_na(s->time_zone), or_na(s->user));
    if (s->net_present) term_printf(t, _("Network Card(s):           %s (%s), IP address %u.%u.%u.%u\n"), s->net_driver,
                                    s->net_link ? _("connected") : _("not connected"), s->ipv4[0], s->ipv4[1], s->ipv4[2], s->ipv4[3]);
    else term_write(t, _("Network Card(s):           Not available\n"));
    free(s);
    return 0;
}
static int cmd_hostname(struct terminal *t, int n, char **a)
{
    (void)a;
    if (n != 1) { term_write(t, _("sethostname: Use the Network Control Panel Applet to set hostname.\n")); return 1; }
    struct term_system_info *s = malloc(sizeof(*s));
    if (!s) return -ENOMEM;
    int r = system_info(t, s);
    if (!r && !s->host_name[0]) r = -ENOENT;
    if (!r) term_printf(t, "%s\n", s->host_name);
    free(s); return r;
}
static int cmd_whoami(struct terminal *t, int n, char **a)
{
    (void)a;
    if (n != 1) return -EINVAL;
    struct term_system_info *s = malloc(sizeof(*s));
    if (!s) return -ENOMEM;
    int r = system_info(t, s);
    if (!r && !s->user[0]) r = -ENOENT;
    if (!r) {
        char host[64]; snprintf(host, sizeof(host), "%s", s->host_name[0] ? s->host_name : "ciukios");   /* l10n-ignore */
        for (char *p = host; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
        term_printf(t, "%s\\%s\n", host, s->user);
    }
    free(s); return r;
}

/* ---- TZUTIL, TIME, DATE (Date/Time Properties' provider) ---- */
static int time_get(struct terminal *t, struct ciuki_time_zone *q)
{
    memset(q, 0, sizeof(*q));
    return t->host.time_zone ? t->host.time_zone(t->host.ctx, q, CIUKI_TIME_GET) : -ENOSYS;
}
static int zone_index(const char *id)
{
    for (size_t i = 0; i < sizeof(ciuki_tz_zones) / sizeof(*ciuki_tz_zones); i++)
        if (!strcmp(ciuki_tz_zones[i].id, id)) return (int)i;
    return -1;
}
/* The Windows time zone ID of tzutil (the zone's Windows key name); for two
 * zones sharing a key the IANA name also selects. */
static int zone_named(const char *name)
{
    for (size_t i = 0; i < sizeof(ciuki_tz_zones) / sizeof(*ciuki_tz_zones); i++)
        if (same(ciuki_tz_zones[i].standard, name) || same(ciuki_tz_zones[i].id, name)) return (int)i;
    return -1;
}
static int cmd_tzutil(struct terminal *t, int n, char **a)
{
    if (n == 2 && same(a[1], "/L")) {
        for (size_t i = 0; i < sizeof(ciuki_tz_zones) / sizeof(*ciuki_tz_zones); i++)
            term_printf(t, "%s%s\n%s\n", i ? "\n" : "", ciuki_tz_zones[i].label, ciuki_tz_zones[i].standard);
        return 0;
    }
    if (n == 2 && same(a[1], "/G")) {
        struct ciuki_time_zone q; int r = time_get(t, &q); if (r) return r;
        int z = zone_index(q.zone);
        const char *name = z >= 0 ? ciuki_tz_zones[z].standard : q.zone;
        int dst_off = z >= 0 && ciuki_tz_zones[z].daylight[0] && !(q.flags & CIUKI_TIME_AUTO_DST);
        term_printf(t, "%s%s\n", name, dst_off ? "_dstoff" : "");   /* tzutil prints no line end; the prompt follows on its own line here */
        return 0;
    }
    if (n == 3 && same(a[1], "/S")) {
        char name[96]; snprintf(name, sizeof(name), "%s", a[2]);
        size_t length = strlen(name); int dst_off = 0;
        if (length > 7 && same(name + length - 7, "_dstoff")) { name[length - 7] = 0; dst_off = 1; }
        int z = zone_named(name);
        if (z < 0) { term_printf(t, _("Invalid time zone ID: %s. TZUTIL /L lists them.\n"), name); return -EINVAL; }
        if (!t->host.time_zone) return -ENOSYS;
        struct ciuki_time_zone q; memset(&q, 0, sizeof(q));
        snprintf(q.zone, sizeof(q.zone), "%s", ciuki_tz_zones[z].id);
        snprintf(q.rule, sizeof(q.rule), "%s", ciuki_tz_zones[z].tz);
        q.flags = !dst_off && ciuki_tz_zones[z].daylight[0] ? CIUKI_TIME_AUTO_DST : 0;   /* as Date/Time Properties' Automatically adjust */
        audit(t, "tzutil zone=%s dst=%d", ciuki_tz_zones[z].id, !dst_off);   /* l10n-ignore */
        return t->host.time_zone(t->host.ctx, &q, CIUKI_TIME_SET_ZONE);
    }
    return -EINVAL;
}
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400), doy = (153 * (m + (m > 2 ? (unsigned)-3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
static int parse_clock(const char *s, int *seconds)
{
    unsigned h, m, sec = 0; char tail;
    int k = sscanf(s, "%u:%u:%u%c", &h, &m, &sec, &tail);
    if (k < 2 || k > 3 || h > 23 || m > 59 || sec > 59) return -EINVAL;
    *seconds = (int)(h * 3600 + m * 60 + sec); return 0;
}
/* yyyy-mm-dd (the form DATE prints) or dd/mm/yyyy, dd.mm.yyyy, dd-mm-yyyy
 * (the day-month order of the Italian regional settings). */
static int parse_date(const char *s, int *y, unsigned *m, unsigned *d)
{
    unsigned a, b, c; char sep1, sep2, tail;
    if (sscanf(s, "%u%c%u%c%u%c", &a, &sep1, &b, &sep2, &c, &tail) != 5 || sep1 != sep2 || !strchr("-/.", sep1)) return -EINVAL;
    if (a >= 1000) { *y = (int)a; *m = b; *d = c; } else { *d = a; *m = b; *y = (int)c; }
    if (*y < 100) *y += *y >= 80 ? 1900 : 2000;
    static const unsigned char length[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (*y < 1980 || *y > 2099 || *m < 1 || *m > 12 || *d < 1 || *d > length[*m - 1]) return -EINVAL;
    if (*m == 2 && *d == 29 && !((*y % 4 == 0 && *y % 100) || *y % 400 == 0)) return -EINVAL;
    return 0;
}
static int cmd_clock(struct terminal *t, int n, char **a)
{
    int is_date = same(a[0], "DATE");
    if (n != 2) return -EINVAL;
    if (same(a[1], "/T")) {
        time_t now = t->host.now ? t->host.now(t->host.ctx) : time(NULL);
        struct tm *tm = localtime(&now); char s[64];
        if (!tm || !strftime(s, sizeof(s), is_date ? "%Y-%m-%d\n" : "%H:%M\n", tm)) return -EIO;
        term_write(t, s); return 0;
    }
    struct ciuki_time_zone q; int r = time_get(t, &q); if (r) return r;
    int64_t day = q.local_seconds >= 0 ? q.local_seconds / 86400 : (q.local_seconds - 86399) / 86400;
    int64_t second_of_day = q.local_seconds - day * 86400;
    if (is_date) {
        int y; unsigned m, d;
        if (parse_date(a[1], &y, &m, &d)) { term_write(t, _("The system cannot accept the date entered.\n")); return -EINVAL; }
        day = days_from_civil(y, m, d);
    } else {
        int seconds;
        if (parse_clock(a[1], &seconds)) { term_write(t, _("The system cannot accept the time entered.\n")); return -EINVAL; }
        second_of_day = seconds;
    }
    if (!(q.flags & CIUKI_TIME_AUTHORITY)) { term_write(t, _("A required privilege is not held by the client.\n")); audit(t, "refused %s set: no time authority", a[0]); return -EPERM; }   /* l10n-ignore */
    memset(&q, 0, sizeof(q));
    q.local_seconds = day * 86400 + second_of_day;
    audit(t, "%s set local=%lld", is_date ? "date" : "time", (long long)q.local_seconds);   /* l10n-ignore */
    return t->host.time_zone(t->host.ctx, &q, CIUKI_TIME_SET_LOCAL);
}

int term_admin(struct terminal *t, int n, char **a, int *result)
{
    const char *c = a[0];
    /* fx-sshcmd round 2: the command modules first (NET USER before NET's
     * network commands, SHUTDOWN stays here). */
    if ((term_admin_users && term_admin_users(t, n, a, result)) || (term_admin_system && term_admin_system(t, n, a, result)) ||
        (term_settings && term_settings(t, n, a, result))) return 1;
    if (same(c, "TASKLIST")) *result = cmd_tasklist(t, n, a);
    else if (same(c, "TASKKILL")) *result = cmd_taskkill(t, n, a);
    /* The window keeps its confirmation dialog for a bare SHUTDOWN/REBOOT (system_cmd). */
    else if (same(c, "SHUTDOWN") && (n > 1 || !t->ui)) *result = cmd_shutdown(t, n, a);
    else if (same(c, "REBOOT") && !t->ui) *result = cmd_shutdown(t, n, a);
    else if (same(c, "SYSTEMINFO")) *result = cmd_systeminfo(t, n, a);
    else if (same(c, "HOSTNAME")) *result = cmd_hostname(t, n, a);
    else if (same(c, "WHOAMI")) *result = cmd_whoami(t, n, a);
    else if (same(c, "TZUTIL")) *result = cmd_tzutil(t, n, a);
    else if ((same(c, "TIME") || same(c, "DATE")) && n > 1) *result = cmd_clock(t, n, a);
    else return 0;
    return 1;
}
