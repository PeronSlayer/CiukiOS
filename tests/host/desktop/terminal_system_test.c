/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: the system commands of the command prompt
 * (apps/terminal/admin_system.c) driven through cmd's console front-end, as an
 * SSH session runs them, on fake providers (admin_system.h, settings.h):
 * XCOPY with its switches, prompts and exit codes on the fake file tree
 * (Files' copy job), CLEANMGR on Disk Cleanup's own scan, PRINTERS, STARTUP,
 * DISPLAY3D, BOOTCFG, POWERCFG (user schemes saved for the next logon when
 * nobody is at the console; power button and lid through the SYSTEM setting
 * service), SHUTDOWN /H and /L, LOGOFF, the /? rows and the audit records. */
#include "../../../apps/terminal/console.h"
#include "../../../apps/terminal/admin_system.h"
#include "../../../apps/terminal/settings.h"
#include "../../../apps/libprint/print.h"
#include "../../../apps/desktop/power_policy.h"
#include "fake_vfs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int console_test_pipe(int fds[2]);
long console_test_write(int fd, const void *p, unsigned long n);
int console_test_close(int fd);
int console_test_create(const char *path);
char *console_test_slurp(int fd);

#define NOW 1795262400   /* 2026-11-21 12:00:00 UTC */
static struct term_console console;
static char output_path[512], audit_log[8192];
static unsigned powers; static uint32_t powered;

static int power(void *ctx, unsigned action) { (void)ctx; powers++; powered = action; return 0; }
static time_t now(void *ctx) { (void)ctx; return NOW; }
static int cwd(void *ctx, const char *path) { (void)ctx; (void)path; return 0; }
static void audit(void *ctx, const char *text) { (void)ctx; strncat(audit_log, text, sizeof(audit_log) - strlen(audit_log) - 2); strcat(audit_log, "\n"); }
static int attributes(void *ctx, const char *path, uint32_t value)
{
    (void)ctx; int i = fake_lookup(path); if (i < 0) return -ENOENT;
    fake_nodes[i].meta.attributes = value; return 0;
}

/* ---- printers ---- */
static struct cp_config printers;
static struct cp_job jobs[2];
static unsigned last_control, last_job;
static int print_config(void *ctx, struct cp_config *c) { (void)ctx; *c = printers; return 0; }
static int print_default(void *ctx, unsigned p) { (void)ctx; printers.default_printer = p; return 0; }
static int print_pause(void *ctx, unsigned p, int pause) { (void)ctx; printers.printers[p].paused = (uint32_t)pause; return 0; }
static int offline_state;
static int print_offline(void *ctx, unsigned p, int offline) { (void)ctx; (void)p; offline_state = offline; return 0; }
static int print_is_offline(void *ctx, unsigned p) { (void)ctx; (void)p; return offline_state; }
static unsigned purged = 99;
static int print_purge(void *ctx, unsigned p) { (void)ctx; purged = p; return 0; }
static int print_jobs(void *ctx, unsigned *ids) { (void)ctx; ids[0] = 3; ids[1] = 4; return 2; }
static int print_job(void *ctx, unsigned id, struct cp_job *j) { (void)ctx; *j = jobs[id == 3 ? 0 : 1]; return 0; }
static int print_control(void *ctx, unsigned id, unsigned control) { (void)ctx; last_control = control; last_job = id; return 0; }
/* ---- startup ---- */
static struct term_startup startups[2];
static int startup_list(void *ctx, struct term_startup *out, unsigned cap) { (void)ctx; assert(cap >= 2); memcpy(out, startups, sizeof(startups)); return 2; }
static int startup_enable(void *ctx, const struct term_startup *e, int enabled)
{
    (void)ctx;
    for (unsigned i = 0; i < 2; i++) if (!strcmp(startups[i].name, e->name)) { startups[i].enabled = enabled; return 0; }
    return -ENOENT;
}
static const char *startup_source(void *ctx, unsigned s) { (void)ctx; return s == 6 ? "StartUp folder" : "HKLM Run"; }
/* ---- SYSTEM setting files ---- */
static char setting_text[4][256];   /* TERM_SETTING_DISPLAY3D, _POWER, _WATCHDOG, _ACCEL_RETRY */
static int setting_read(void *ctx, unsigned which, char *text, size_t cap)
{
    (void)ctx; if (!setting_text[which][0]) return -ENOENT;
    snprintf(text, cap, "%s", setting_text[which]); return (int)strlen(text);
}
static int setting_write_error;   /* fx-sshfix round 3: -EPERM, the kernel's answer to a non-administrator */
static unsigned setting_writes;
static int setting_write(void *ctx, unsigned which, const char *text, size_t length)
{
    (void)ctx; if (setting_write_error) return setting_write_error;
    setting_writes++; snprintf(setting_text[which], sizeof(setting_text[which]), "%.*s", (int)length, text); return 0;
}
/* ---- boot ---- */
static struct term_boot boot_state = {.mode = 0, .enabled = 0x7f, .menu = 0, .autoscan = 1, .serial = 0, .status = 1};
static unsigned boot_sets;
static int boot_get(void *ctx, struct term_boot *b) { (void)ctx; *b = boot_state; return 0; }
static int boot_set(void *ctx, const struct term_boot *old, const struct term_boot *edit)
{ (void)ctx; assert(old->mode == boot_state.mode); boot_sets++; boot_state = *edit; return 0; }
static const char *boot_class(void *ctx, unsigned i) { (void)ctx; static const char *const l[] = {"Display", "Sound", "Network", "USB", "Ports", "Power", "Startup"}; return l[i]; }
static uint32_t caps = 0x30;   /* CAN_STANDBY | CAN_HIBERNATE */
static int power_caps(void *ctx, uint32_t *flags) { (void)ctx; *flags = caps; return 0; }
/* fx-hangdiag2: call 99 CIUKI_RECOVERY_HANG / HANG_PROVOKE as the kernel answers them. */
static struct term_hang hang_state;
static int hang_provoke_result; static unsigned provokes, provoked;
static int hang_report(void *ctx, struct term_hang *out) { (void)ctx; *out = hang_state; return 0; }
static int hang_provoke(void *ctx, unsigned kind) { (void)ctx; provokes++; provoked = kind; return hang_provoke_result; }
/* fx-glacc: the device list's "2D accelerator" record and the SETTINGS
 * folder's accel*.cfg files, as the T23 showed them on upd12s. */
static struct term_accel accel_state;
static int accel_info_result, accel_files_result, accel_dir_count;
static struct term_accel_file accel_dir[8];
static int accel_info(void *ctx, struct term_accel *out) { (void)ctx; if (accel_info_result) return accel_info_result; *out = accel_state; return 0; }
static int accel_files(void *ctx, struct term_accel_file *out, unsigned cap)
{
    (void)ctx; if (accel_files_result) return accel_files_result;
    assert(cap >= (unsigned)accel_dir_count); memcpy(out, accel_dir, sizeof(*out) * (size_t)accel_dir_count); return accel_dir_count;
}
static void accel_file(const char *name, const char *text, long size)
{
    assert(accel_dir_count < 8); struct term_accel_file *f = &accel_dir[accel_dir_count++];
    memset(f, 0, sizeof(*f)); snprintf(f->name, sizeof(f->name), "%s", name); snprintf(f->text, sizeof(f->text), "%s", text);
    f->size = size >= 0 ? size : (long)strlen(text);
}
static const struct fm_vfs *cleanup_vfs(void *ctx) { (void)ctx; return &fake_vfs; }
static const struct term_system_host system_host = {
    .cleanup_vfs = cleanup_vfs,
    .print_config = print_config, .print_default = print_default, .print_pause = print_pause, .print_offline = print_offline,
    .print_is_offline = print_is_offline, .print_purge = print_purge, .print_jobs = print_jobs, .print_job = print_job,
    .print_control = print_control, .startup_list = startup_list, .startup_enable = startup_enable, .startup_source = startup_source,
    .setting_read = setting_read, .setting_write = setting_write, .boot_get = boot_get, .boot_set = boot_set, .boot_class = boot_class,
    .power_caps = power_caps,
    .hang_report = hang_report, .hang_provoke = hang_provoke,
    .accel_info = accel_info, .accel_files = accel_files,   /* fx-glacc */
};
/* ---- the settings module's providers: nobody is logged on at the console
 * (fx-sshfix round 2: or this user, another user, locked) ---- */
static char profile_cfg[8192]; static size_t profile_length; static unsigned profile_writes;
enum { WHO_NOBODY, WHO_SAME, WHO_OTHER };
static int console_who = WHO_NOBODY; static uint32_t console_lock = 0;
static int console_state(void *ctx, struct term_console_state *s)
{
    (void)ctx; memset(s, 0, sizeof(*s)); s->self_uid = 1000; s->console_uid = 0xffffffffu; strcpy(s->user, "CiukiUser");
    if (console_who != WHO_NOBODY) {
        s->console_session_id = 3; s->console_uid = console_who == WHO_SAME ? 1000 : 1001;
        s->console_state = console_lock ? CIUKI_SECURITY_CONSOLE_TRUSTED : CIUKI_SECURITY_CONSOLE_USER;
    }
    return 0;
}
/* ---- fx-sshfix round 2: the kernel's system power request (call 73 SYSTEM)
 * as an administrator's SSH session sees it. psys_request answers REQUEST;
 * STATUS answers RUNNING psys_running times, then ENDED with psys_result. ---- */
static int psys_admin, psys_request = 0, psys_running, psys_interrupt, psys_cancel_error;
static int32_t psys_result;
static unsigned psys_requests, psys_statuses, psys_cancels;
static uint32_t psys_action, psys_flags;
static int power_system(void *ctx, struct ciuki_power_system *r)
{
    (void)ctx;
    uint32_t state = console_who == WHO_NOBODY ? 0 : console_lock ? CIUKI_SECURITY_CONSOLE_TRUSTED : CIUKI_SECURITY_CONSOLE_USER;
    if (r->op == CIUKI_POWER_SYSTEM_REQUEST) {
        psys_requests++; psys_action = r->action; psys_flags = r->flags;
        if (psys_request) return psys_request;
        r->serial = 40 + psys_requests; r->console_state = state;
        r->console_session = console_who == WHO_NOBODY ? 0 : 3; r->console_uid = console_who == WHO_NOBODY ? 0xffffffffu : console_who == WHO_SAME ? 1000 : 1001;
        r->route = console_who == WHO_NOBODY ? CIUKI_POWER_SYSTEM_DIRECT : CIUKI_POWER_SYSTEM_DESKTOP;
        r->state = console_who == WHO_NOBODY ? CIUKI_POWER_SYSTEM_ENDED : CIUKI_POWER_SYSTEM_POSTED;
        r->result = console_who == WHO_NOBODY ? psys_result : 0;
        return 0;
    }
    if (r->op == CIUKI_POWER_SYSTEM_STATUS) {
        psys_statuses++; assert(r->serial == 40 + psys_requests);
        if (psys_interrupt) { console.t.interrupted = 1; psys_interrupt = 0; }
        r->state = psys_running ? (psys_running--, CIUKI_POWER_SYSTEM_RUNNING) : CIUKI_POWER_SYSTEM_ENDED;
        r->result = r->state == CIUKI_POWER_SYSTEM_ENDED ? psys_result : 0;
        return 0;
    }
    if (r->op == CIUKI_POWER_SYSTEM_CANCEL) {
        psys_cancels++;
        if (psys_cancel_error) return psys_cancel_error;
        r->state = CIUKI_POWER_SYSTEM_ENDED; r->result = -ECANCELED; return 0;
    }
    return -EINVAL;
}
static const char *profile_settings(void *ctx) { (void)ctx; return "/Profile/Settings/desktop.cfg"; }
static int read_file(void *ctx, const char *path, char *out, size_t cap, size_t *length)
{
    (void)ctx; (void)path; if (!profile_length) return -ENOENT;
    if (profile_length >= cap) return -EOVERFLOW;
    memcpy(out, profile_cfg, profile_length); out[profile_length] = 0; *length = profile_length; return 0;
}
static int write_file(void *ctx, const char *path, const char *text, size_t length)
{
    (void)ctx; (void)path; assert(length < sizeof(profile_cfg)); memcpy(profile_cfg, text, length); profile_length = length; profile_cfg[length] = 0; profile_writes++; return 0;
}
static const struct term_settings_host settings_host = {
    .console = console_state, .profile_settings = profile_settings, .read_file = read_file, .write_file = write_file,
};

static void reset_tree(void)
{
    fake_reset();
    assert(fake_create("/Documents", FM_DIR) >= 0 && fake_create("/Src", FM_DIR) >= 0);
    assert(fake_file("/Src/a.txt", 100, 1) >= 0 && fake_file("/Src/b.log", 200, 2) >= 0);
    assert(fake_create("/Src/sub", FM_DIR) >= 0 && fake_file("/Src/sub/c.txt", 300, 3) >= 0);
    assert(fake_create("/Src/empty", FM_DIR) >= 0);
    int h = fake_file("/Src/hidden.txt", 50, 4); assert(h >= 0); fake_nodes[h].meta.attributes = 2;
    for (unsigned i = 0; i < FAKE_NODES; i++) if (fake_nodes[i].live && fake_nodes[i].meta.type == FM_FILE && !fake_nodes[i].meta.modified) fake_nodes[i].meta.modified = NOW - 3600;
    int x = fake_create("/Documents/skip.lst", FM_FILE); assert(x >= 0);
    memcpy(fake_nodes[x].data, ".log\n", 5); fake_nodes[x].meta.size = 5;
}
static int session(const char *input, int argc, char **argv, char **out)
{
    int in[2]; assert(!console_test_pipe(in));
    size_t n = strlen(input);
    assert(console_test_write(in[1], input, n) == (long)n); console_test_close(in[1]);
    int o = console_test_create(output_path); assert(o >= 0);
    struct term_host h = {0};
    h.fs = fake_vfs; h.power = power; h.now = now; h.cwd = cwd; h.audit = audit; h.attributes = attributes;
    h.system = &system_host; h.settings = &settings_host;
    if (psys_admin) h.power_system = power_system;   /* console_main.c: an administrator's SSH session */
    memset(&console, 0, sizeof(console));
    assert(!term_console_open(&console, &h, in[0], o, 0));
    int status = term_console_main(&console, argc, argv);
    term_console_close(&console);
    console_test_close(in[0]);
    *out = console_test_slurp(o); assert(*out); console_test_close(o);
    return status;
}
static int single(const char *line, char **out) { char *argv[] = {"cmd", "/C", (char *)line, NULL}; return session("", 3, argv, out); }
static int typed(const char *input, char **out) { char *argv[] = {"cmd", NULL}; return session(input, 1, argv, out); }
static void expect_status(int got, int want, const char *line, const char *o)
{
    if (got != want) { fprintf(stderr, "[%s] status %d, expected %d; output:\n%s\n", line, got, want, o); assert(0); }
}
#define SINGLE(line, want) do { int st_ = single(line, &o); expect_status(st_, want, line, o); } while (0)
#define TYPED(line, want) do { int st_ = typed(line, &o); expect_status(st_, want, line, o); } while (0)
#define HAS(text, needle) do { if (!strstr(text, needle)) { fprintf(stderr, "missing [%s] in:\n%s\n", needle, text); assert(0); } } while (0)
#define LACKS(text, needle) do { if (strstr(text, needle)) { fprintf(stderr, "unexpected [%s] in:\n%s\n", needle, text); assert(0); } } while (0)

static void test_xcopy(void)
{
    char *o;
    reset_tree();
    SINGLE("XCOPY /Src /Dst /S /I /Y", 0);
    HAS(o, "3 File(s) copied");
    assert(fake_lookup("/Dst/a.txt") >= 0 && fake_lookup("/Dst/b.log") >= 0 && fake_lookup("/Dst/sub/c.txt") >= 0);
    assert(fake_lookup("/Dst/empty") < 0 && fake_lookup("/Dst/hidden.txt") < 0);
    assert(!memcmp(fake_nodes[fake_lookup("/Dst/sub/c.txt")].data, fake_nodes[fake_lookup("/Src/sub/c.txt")].data, 300));
    free(o);
    SINGLE("XCOPY /Src /Dst2 /E /H /I /Q", 0);
    HAS(o, "4 File(s) copied"); LACKS(o, "a.txt");
    assert(fake_lookup("/Dst2/empty") >= 0 && fake_lookup("/Dst2/hidden.txt") >= 0);
    free(o);
    /* /L lists and copies nothing; a wildcard pattern applies in every folder. */
    SINGLE("XCOPY /Src/*.txt /Dst3 /S /I /L", 0);
    HAS(o, "C:\\Src\\a.txt"); HAS(o, "C:\\Src\\sub\\c.txt"); LACKS(o, "b.log"); HAS(o, "2 File(s)");
    assert(fake_lookup("/Dst3") < 0);
    free(o);
    /* /EXCLUDE: a path containing a listed string is not copied. */
    SINGLE("XCOPY /Src /Dst4 /I /Y /EXCLUDE:/Documents/skip.lst", 0);
    HAS(o, "1 File(s) copied"); assert(fake_lookup("/Dst4/b.log") < 0 && fake_lookup("/Dst4/a.txt") >= 0);
    free(o);
    /* The overwrite prompt (Yes/No/All): No keeps the file, All copies the rest. */
    int k = fake_lookup("/Dst/a.txt"); fake_nodes[k].data[0] ^= 0xff;
    TYPED("XCOPY /Src /Dst /S\nn\n", 0);
    HAS(o, "Overwrite C:\\Dst\\a.txt (Yes/No/All)? n"); HAS(o, "0 File(s) copied");
    assert(fake_nodes[fake_lookup("/Dst/a.txt")].data[0] != fake_nodes[fake_lookup("/Src/a.txt")].data[0]);
    free(o);
    TYPED("XCOPY /Src /Dst /S\na\n", 0);
    HAS(o, "(Yes/No/All)? a"); HAS(o, "3 File(s) copied");
    assert(fake_nodes[fake_lookup("/Dst/a.txt")].data[0] == fake_nodes[fake_lookup("/Src/a.txt")].data[0]);
    free(o);
    /* A read-only destination needs /R. */
    k = fake_lookup("/Dst/b.log"); fake_nodes[k].meta.attributes = 1;
    SINGLE("XCOPY /Src/b.log /Dst /Y", 5);
    HAS(o, "is read-only (use /R)"); free(o);
    SINGLE("XCOPY /Src/b.log /Dst /Y /R", 0);
    HAS(o, "1 File(s) copied"); assert(!(fake_nodes[fake_lookup("/Dst/b.log")].meta.attributes & 1)); free(o);
    /* /U copies only files the destination has; /M clears the source's archive bit. */
    int a = fake_lookup("/Src/a.txt"); fake_nodes[a].meta.attributes = 0x20;
    SINGLE("XCOPY /Src /Dst5 /M /I /Y", 0);
    HAS(o, "1 File(s) copied"); assert(!(fake_nodes[fake_lookup("/Src/a.txt")].meta.attributes & 0x20)); free(o);
    /* A single file to a new name asks file or folder; F names a file. */
    TYPED("XCOPY /Src/a.txt /Documents/copy.txt\nf\n", 0);
    HAS(o, "(F = file, D = directory)? f"); assert(fake_lookup("/Documents/copy.txt") >= 0); free(o);
    /* Exit codes: 1 nothing found, 4 bad syntax. */
    SINGLE("XCOPY /Src/*.zzz /Dst6 /I", 1); HAS(o, "0 File(s) copied"); free(o);
    SINGLE("XCOPY", 4); HAS(o, "Invalid number of parameters"); free(o);
    SINGLE("XCOPY /Src /Dst7 /Q:x", 4); HAS(o, "Invalid switch - /Q:x"); free(o);
    SINGLE("XCOPY /?", 0); HAS(o, "/EXCLUDE"); free(o);
    /* fx-sshchk item 8: /I creates the whole destination path, as Windows (T23Backup did not exist) */
    SINGLE("XCOPY /Src /Documents/T23Backup/Deep/SRC /E /I /H /Y", 0);
    HAS(o, "4 File(s) copied"); assert(fake_lookup("/Documents/T23Backup/Deep/SRC/sub/c.txt") >= 0 && fake_lookup("/Documents/T23Backup/Deep/SRC/empty") >= 0);
    free(o);
    SINGLE("XCOPY /Src/a.txt /Documents/New1/New2/ /I /Y", 0);   /* a single file into a new folder chain */
    HAS(o, "1 File(s) copied"); assert(fake_lookup("/Documents/New1/New2/a.txt") >= 0); free(o);
    /* the errors name the folder or the file */
    assert(fake_create("/RO", FM_DIR) >= 0); snprintf(fake_readonly, sizeof(fake_readonly), "/RO");
    SINGLE("XCOPY /Src /RO/x/y /E /I /Y", 4); HAS(o, "Unable to create directory - C:\\RO\\x: "); free(o);
    SINGLE("XCOPY /Src/a.txt C:\\RO /Y", 5); HAS(o, "File creation error - C:\\RO\\a.txt: "); free(o);
    fake_readonly[0] = 0;
}
static void test_cleanmgr(void)
{
    char *o;
    reset_tree();
    assert(fake_create("/tmp", FM_DIR) >= 0);
    int f = fake_file("/tmp/old.tmp", 5000, 9); assert(f >= 0); fake_nodes[f].meta.modified = NOW - 30 * 86400;
    int g = fake_file("/tmp/new.tmp", 100, 9); assert(g >= 0); fake_nodes[g].meta.modified = NOW - 60;
    SINGLE("CLEANMGR", 0);
    HAS(o, "Disk Cleanup for drive C: can free:"); HAS(o, "Temporary files"); HAS(o, "5 KB"); HAS(o, "(1 items)");
    free(o);
    SINGLE("CLEANMGR /D C: /TEMP", 0);
    HAS(o, "Disk Cleanup freed"); HAS(o, "1 items removed");
    assert(fake_lookup("/tmp/old.tmp") < 0 && fake_lookup("/tmp/new.tmp") >= 0);
    HAS(audit_log, "cleanmgr drive=C mask=1");
    free(o);
    SINGLE("CLEANMGR /D 7:", 2); free(o);
}
static void test_printers(void)
{
    char *o;
    memset(&printers, 0, sizeof(printers));
    printers.printers[0].present = 1; strcpy(printers.printers[0].name, "LaserJet"); strcpy(printers.printers[0].port, "LPT1:"); printers.printers[0].driver = CP_PCL;
    printers.printers[1].present = 1; strcpy(printers.printers[1].name, "Office"); strcpy(printers.printers[1].port, "\\\\SERVER\\office"); printers.printers[1].driver = CP_POSTSCRIPT;
    jobs[0] = (struct cp_job){.id = 3, .printer = 0, .state = CP_QUEUED, .bytes = 2048}; strcpy(jobs[0].title, "letter.txt");
    jobs[1] = (struct cp_job){.id = 4, .printer = 1, .state = CP_PAUSED, .bytes = 4096}; strcpy(jobs[1].title, "plan.ps");
    SINGLE("PRINTERS", 0);
    HAS(o, "Printer name LaserJet\nPort name LPT1:\nDriver name PCL\nStatus Idle\nDefault Yes"); HAS(o, "Printer name Office");
    HAS(o, "enumerated 2"); free(o);
    SINGLE("PRINTERS -T -P Office", 0); HAS(o, "The default printer is now Office"); assert(printers.default_printer == 1); free(o);
    SINGLE("PRINTERS -G", 0); HAS(o, "The default printer is Office"); free(o);
    SINGLE("PRINTERS -Q", 0); HAS(o, "letter.txt"); HAS(o, "plan.ps"); HAS(o, "Paused"); HAS(o, "enumerated 2"); free(o);
    SINGLE("PRINTERS -Q -P LaserJet", 0); HAS(o, "letter.txt"); LACKS(o, "plan.ps"); free(o);
    /* fx-usspell: the user message uses US spelling. */
    SINGLE("PRINTERS -X -J 3", 0); HAS(o, "Job 3 has been canceled."); assert(last_control == CP_CANCEL && last_job == 3); free(o);
    SINGLE("PRINTERS -Z -P LaserJet", 0); assert(printers.printers[0].paused == 1); free(o);
    SINGLE("PRINTERS -X -P LaserJet", 0); assert(purged == 0); free(o);
    SINGLE("PRINTERS -OFFLINE -P Office", 0); HAS(o, "Office is used offline."); assert(offline_state == 1); free(o);
    SINGLE("PRINTERS -T -P Nobody", 1); HAS(o, "The printer \"Nobody\" does not exist."); free(o);
    HAS(audit_log, "printers job=3 control=3"); HAS(audit_log, "printers printer=Office op=T");
}
static void test_startup_display3d_bootcfg(void)
{
    char *o;
    memset(startups, 0, sizeof(startups));
    strcpy(startups[0].name, "Tray Helper"); strcpy(startups[0].command, "/Programs/trayhelp"); startups[0].source = 4; startups[0].enabled = 1;
    strcpy(startups[1].name, "notes.lnk"); strcpy(startups[1].command, "/WINDOWS/Start Menu/Programs/StartUp/notes.lnk"); startups[1].source = 6; startups[1].enabled = 1;
    SINGLE("STARTUP", 0); HAS(o, "[x] Tray Helper"); HAS(o, "HKLM Run"); HAS(o, "StartUp folder"); free(o);
    SINGLE("STARTUP DISABLE Tray Helper", 0); HAS(o, "Tray Helper will not start with CiukiOS."); assert(!startups[0].enabled); free(o);
    SINGLE("STARTUP ENABLE nothing", 1); HAS(o, "No startup program is named nothing."); free(o);
    HAS(audit_log, "startup disable name=Tray Helper source=4");

    char *saved_profile=getenv("USERPROFILE") ? strdup(getenv("USERPROFILE")) : NULL;
    unsetenv("USERPROFILE"); SINGLE("DISPLAY3D /?",0); HAS(o,"C:\\System\\Settings\\display3d.cfg"); free(o);
    assert(!setenv("USERPROFILE","/CiukiOS/Users/u000003e8",1));
    SINGLE("DISPLAY3D /?",0); HAS(o,"C:\\CiukiOS\\System\\Settings\\display3d.cfg"); free(o);
    SINGLE("WATCHDOG /?",0); HAS(o,"C:\\CiukiOS\\System\\Settings\\watchdog.cfg"); free(o);
    if (saved_profile) { assert(!setenv("USERPROFILE",saved_profile,1)); free(saved_profile); } else unsetenv("USERPROFILE");
    SINGLE("DISPLAY3D", 0); HAS(o, "agp=auto\npresent_overlap=0\nshadow=auto\nagp_rate=auto\n"); free(o);   /* fx-i740 round 5: the kernel's defaults */
    SINGLE("DISPLAY3D agp=1", 0); HAS(o, "apply at the next start"); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=1\npresent_overlap=0\n")); free(o);
    SINGLE("DISPLAY3D PRESENT_OVERLAP=1", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=1\npresent_overlap=1\n")); free(o);
    SINGLE("DISPLAY3D agp=2", 2); free(o);
    /* fx-q3cpu round 6: shadow=auto|0|1 (X.Org Option "ShadowStatus"),
     * shown as auto by default and never written while auto. */
    SINGLE("DISPLAY3D", 0); HAS(o, "agp=1\npresent_overlap=1\nshadow=auto\n"); free(o);
    SINGLE("DISPLAY3D shadow=0", 0); HAS(o, "shadow=0\n"); HAS(o, "apply at the next start");
    assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=1\npresent_overlap=1\nshadow=0\n")); free(o);
    HAS(audit_log, "display3d agp=1 present_overlap=1 shadow=0");
    SINGLE("DISPLAY3D", 0); HAS(o, "shadow=0\n"); free(o);
    SINGLE("DISPLAY3D AGP=0 SHADOW=1", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=0\npresent_overlap=1\nshadow=1\n")); free(o);
    SINGLE("DISPLAY3D shadow=AUTO", 0); HAS(o, "shadow=auto\n");
    assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=0\npresent_overlap=1\n")); free(o);
    SINGLE("DISPLAY3D shadow=2", 2); free(o);
    SINGLE("DISPLAY3D shadow=", 2); free(o);
    assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=0\npresent_overlap=1\n"));
    /* fx-i740 round 5: agp=auto is kept as read (it was rewritten as 0) and
     * agp_rate=auto|1x (Intel's Force1XRate) is written only when not auto. */
    SINGLE("DISPLAY3D AGP=AUTO", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=1\n")); free(o);
    SINGLE("DISPLAY3D shadow=1", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=1\nshadow=1\n")); free(o);
    SINGLE("DISPLAY3D AGP_RATE=1X", 0); HAS(o, "agp_rate=1x\n"); HAS(o, "apply at the next start");
    assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=1\nshadow=1\nagp_rate=1x\n")); free(o);
    HAS(audit_log, "display3d agp=auto present_overlap=1 shadow=1 agp_rate=1x");
    SINGLE("DISPLAY3D", 0); HAS(o, "agp=auto\npresent_overlap=1\nshadow=1\nagp_rate=1x\n"); free(o);
    SINGLE("DISPLAY3D present_overlap=0", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=0\nshadow=1\nagp_rate=1x\n")); free(o);
    SINGLE("DISPLAY3D agp_rate=2x", 2); free(o);
    SINGLE("DISPLAY3D agp_rate=auto shadow=auto", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=0\n")); free(o);
    /* fx-hlshell round 2 (H6): panel=expand|center is kept as read when
     * another key changes (DISPLAY3D rebuilt the file from the keys it knew
     * and dropped panel=center), written only when center. */
    strcpy(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=0\npanel=center\n");
    SINGLE("DISPLAY3D", 0); HAS(o, "agp_rate=auto\npanel=center\n"); free(o);
    SINGLE("DISPLAY3D shadow=1", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=0\nshadow=1\npanel=center\n")); free(o);
    HAS(audit_log, "display3d agp=auto present_overlap=0 shadow=1 agp_rate=auto panel=center");
    SINGLE("DISPLAY3D panel=stretch", 2); free(o);
    SINGLE("DISPLAY3D PANEL=EXPAND SHADOW=AUTO", 0); HAS(o, "panel=expand\n");
    assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=0\n")); free(o);
    SINGLE("DISPLAY3D panel=center", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=0\npanel=center\n")); free(o);
    SINGLE("DISPLAY3D panel=expand", 0); assert(!strcmp(setting_text[TERM_SETTING_DISPLAY3D], "agp=auto\npresent_overlap=0\n")); free(o);

    SINGLE("BOOTCFG", 0); HAS(o, "Startup selection: Normal startup"); HAS(o, "ScanDisk after an improper shutdown: Ask"); free(o);
    SINGLE("BOOTCFG /STARTUP SELECTIVE -NETWORK -SOUND /MENU ON", 0);
    HAS(o, "You must restart your computer"); HAS(o, "[ ] NETWORK  Network"); HAS(o, "[x] DISPLAY  Display"); HAS(o, "Startup menu:            On");
    assert(boot_state.mode == 2 && boot_state.enabled == (0x7f & ~0x06) && boot_state.menu == 1 && boot_sets == 1); free(o);
    SINGLE("BOOTCFG /STARTUP SELECTIVE -FLOPPY", 2); HAS(o, "Unknown class FLOPPY."); free(o);
    boot_state.status = 0;
    SINGLE("BOOTCFG /STARTUP DIAGNOSTIC", 1); HAS(o, "need the boot status record"); free(o);
    boot_state.status = 1;
}
static void test_powercfg_and_power(void)
{
    char *o;
    profile_length = 0; profile_writes = 0;
    SINGLE("POWERCFG /LIST", 0); HAS(o, "Existing Power Schemes (* Active)"); HAS(o, "Home/Office Desk"); free(o);
    SINGLE("POWERCFG /CHANGE \"Home/Office Desk\" /MONITOR-TIMEOUT-AC 15 /STANDBY-TIMEOUT-DC 0", 0);
    HAS(o, "apply the next time you log on"); assert(profile_writes == 1); HAS(profile_cfg, "power_"); free(o);
    SINGLE("POWERCFG /QUERY \"Home/Office Desk\"", 0); HAS(o, "Turn off monitor (AC)   After 15 mins"); HAS(o, "System standby (DC)     Never"); free(o);
    SINGLE("POWERCFG /CREATE Gaming", 0); free(o);
    SINGLE("POWERCFG /SETACTIVE Gaming", 0); free(o);
    SINGLE("POWERCFG /LIST", 0); HAS(o, "* Gaming"); free(o);
    SINGLE("POWERCFG /DELETE \"Home/Office Desk\"", 1); HAS(o, "could not be deleted"); free(o);   /* a built-in scheme */
    SINGLE("POWERCFG /BATTERYALARM LOW /ACTIVATE ON /LEVEL 12 /ACTION STANDBY", 0); free(o);
    SINGLE("POWERCFG /BATTERYALARM LOW", 0); HAS(o, "Alarm LOW: On, level 12%"); free(o);
    caps = 0x10;
    SINGLE("POWERCFG /HIBERNATE ON", 1); HAS(o, "Hibernation is not supported"); free(o);
    caps = 0x30;
    SINGLE("POWERCFG /BUTTON STANDBY", 0); HAS(o, "saved for every user"); HAS(setting_text[TERM_SETTING_POWER], "power_button="); free(o);
    SINGLE("POWERCFG /LID SHUTDOWN", 0); HAS(setting_text[TERM_SETTING_POWER], "power_lid="); free(o);
    SINGLE("POWERCFG /LID SIDEWAYS", 2); free(o);
    HAS(audit_log, "powercfg /CHANGE"); HAS(audit_log, "powercfg BUTTON=STANDBY");
    /* Nobody is logged on at the console: SHUTDOWN /H uses the kernel's own path. */
    powers = 0;
    SINGLE("SHUTDOWN /H", 0); assert(powers == 1 && powered == 11u); free(o);
    caps = 0;
    SINGLE("SHUTDOWN /STANDBY", 1); HAS(o, "Stand by is not supported"); free(o);
    caps = 0x30;
    SINGLE("SHUTDOWN /H /T 5", 2); free(o);
    /* SHUTDOWN /L and LOGOFF end this session; LOGOFF CONSOLE needs the console user. */
    TYPED("SHUTDOWN /L\nECHO after\n", 0); LACKS(o, "after"); free(o);
    TYPED("LOGOFF\nECHO after\n", 0); LACKS(o, "after"); free(o);
    assert(single("LOGOFF CONSOLE", &o) != 0); free(o);
    HAS(audit_log, "logoff session");
    SINGLE("SHUTDOWN /?", 0); HAS(o, "/L  log off this session"); free(o);
    SINGLE("POWERCFG /?", 0); HAS(o, "/BATTERYALARM"); free(o);
}
/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): an administrator's
 * SHUTDOWN /STANDBY and /H go to the system power manager in every console
 * state; anyone else keeps the same-user console path and its refusals. */
static void test_system_power(void)
{
    char *o; unsigned before;
    psys_admin = 1; psys_request = 0; psys_running = 0; psys_result = 0; psys_requests = psys_statuses = psys_cancels = 0;
    profile_length = 0; caps = 0x30;
    /* Nobody logged on: the kernel sleeps itself; the request returns after the resume. */
    console_who = WHO_NOBODY; powers = 0; audit_log[0] = 0;
    SINGLE("SHUTDOWN /STANDBY", 0); HAS(o, "The computer has resumed from stand by."); free(o);
    assert(psys_requests == 1 && psys_action == 5u && !psys_statuses && !powers);
    HAS(audit_log, "system standby request=41 route=kernel console=nobody session=0"); HAS(audit_log, "system standby request=41 result=0");
    /* The console locked (another user's session): its desktop prepares, the command waits for the outcome. */
    console_who = WHO_OTHER; console_lock = 1; psys_running = 2; psys_statuses = 0;
    SINGLE("SHUTDOWN /H", 0); HAS(o, "The console is locked: its desktop prepares the computer to hibernate");
    HAS(o, "The computer has resumed from hibernation."); free(o);
    assert(psys_requests == 2 && psys_action == 11u && psys_statuses == 3 && !powers);
    HAS(audit_log, "system hibernate request=42 route=desktop console=locked session=3 uid=1001");
    /* This user's own session, locked: the same path (no bridge request). */
    console_who = WHO_SAME; psys_running = 0;
    SINGLE("SHUTDOWN /STANDBY", 0); HAS(o, "The console is locked: its desktop prepares the computer to stand by"); free(o);
    HAS(audit_log, "route=desktop console=locked session=3 uid=1000");
    /* This user's own session, unlocked: a program refuses. */
    console_lock = 0; psys_result = -ECANCELED;
    SINGLE("SHUTDOWN /STANDBY", 1); HAS(o, "The console desktop prepares the computer to stand by");
    HAS(o, "A program on the console desktop refused stand by"); free(o);
    HAS(audit_log, "route=desktop console=unlocked session=3 uid=1000"); HAS(audit_log, "result=-125");
    /* Another user's session, unlocked: the desktop did not answer. */
    console_who = WHO_OTHER; psys_result = -ETIMEDOUT;
    SINGLE("SHUTDOWN /H", 1); HAS(o, "The console desktop did not answer the request."); free(o);
    psys_result = -EPIPE; SINGLE("SHUTDOWN /H", 1); HAS(o, "ended before the computer could sleep"); free(o);
    psys_result = -EBUSY; SINGLE("SHUTDOWN /STANDBY", 1); HAS(o, "The console desktop is busy"); free(o);
    psys_result = -EIO; SINGLE("SHUTDOWN /STANDBY", 1); HAS(o, "Stand by failed:"); HAS(o, "(error 5)"); free(o);
    psys_result = 0;
    /* Refused by the kernel before anything starts. */
    psys_request = -ENOTSUP; SINGLE("SHUTDOWN /H", 1); HAS(o, "Hibernation is not supported by this computer."); free(o);
    psys_request = -EBUSY; SINGLE("SHUTDOWN /STANDBY", 1); HAS(o, "The computer is busy"); free(o);
    HAS(audit_log, "system standby refused error=-16");
    psys_request = 0;
    /* Ctrl+C while the desktop has not taken it: withdrawn. */
    psys_running = 3; psys_interrupt = 1; before = psys_cancels;
    SINGLE("SHUTDOWN /STANDBY", 1); HAS(o, "The request was withdrawn."); free(o);
    assert(psys_cancels == before + 1); HAS(audit_log, "withdrawn"); psys_running = 0;
    /* Ctrl+C after the desktop took it: it continues; after it ended: its outcome. */
    psys_running = 1; psys_interrupt = 1; psys_cancel_error = -EBUSY;
    SINGLE("SHUTDOWN /STANDBY", 1); HAS(o, "already preparing the computer: the request continues"); free(o);
    psys_running = 1; psys_interrupt = 1; psys_cancel_error = -EALREADY;
    SINGLE("SHUTDOWN /STANDBY", 0); HAS(o, "The computer has resumed from stand by."); LACKS(o, "withdrawn"); free(o);
    psys_cancel_error = 0; psys_running = 0;
    /* The computer's "Enable hibernation" off (fx-sshfix round 3: power.cfg):
     * refused before any request (Windows shutdown /h). */
    SINGLE("POWERCFG /HIBERNATE OFF", 0); HAS(o, "Hibernation is disabled for every user of this computer."); free(o);
    HAS(setting_text[TERM_SETTING_POWER], "power_hibernate=0\n");
    before = psys_requests;
    SINGLE("SHUTDOWN /H", 1); HAS(o, "Hibernation is not enabled on this computer. An administrator enables it with POWERCFG /HIBERNATE ON."); free(o);
    assert(psys_requests == before); HAS(audit_log, "refused hibernate: hibernation is disabled on this computer");
    SINGLE("POWERCFG /HIBERNATE ON", 0); free(o); HAS(setting_text[TERM_SETTING_POWER], "power_hibernate=1\n");
    /* A kernel without the request (EINVAL) or an account the kernel does not
     * take as an administrator (EPERM): the same-user console path, unchanged. */
    console_who = WHO_NOBODY; psys_request = -EINVAL; powers = 0;
    SINGLE("SHUTDOWN /STANDBY", 0); assert(powers == 1 && powered == 5u); free(o);
    psys_request = -EPERM; console_who = WHO_OTHER; console_lock = 1;
    SINGLE("SHUTDOWN /STANDBY", 126); HAS(o, "Another user is logged on at the console"); free(o);
    psys_request = 0;
    /* Not an administrator (no system request in the session): the refusals stay as they were. */
    psys_admin = 0; before = psys_requests;
    console_who = WHO_OTHER; console_lock = 0;
    SINGLE("SHUTDOWN /H", 126); HAS(o, "Another user is logged on at the console"); free(o);
    console_who = WHO_SAME; console_lock = 1;
    SINGLE("SHUTDOWN /STANDBY", 126); HAS(o, "The console is locked or shows the logon screen"); free(o);
    HAS(audit_log, "refused console power 1: console locked");
    console_who = WHO_NOBODY; console_lock = 0; powers = 0;
    SINGLE("SHUTDOWN /STANDBY", 0); assert(powers == 1 && powered == 5u); free(o);
    assert(psys_requests == before);
    /* POWERCFG works in every console state (settings, and button/lid for every user). */
    console_who = WHO_SAME; console_lock = 1;
    SINGLE("POWERCFG /BUTTON STANDBY", 0); HAS(o, "saved for every user"); free(o);
    console_who = WHO_NOBODY; console_lock = 0;
}
/* fx-sshfix round 3 (lead decisions 2 and 3): SHUTDOWN /F with /H or
 * /STANDBY asks for CIUKI_POWER_SYSTEM_FORCE (programs are not asked); the
 * computer's "Enable hibernation" lives in power.cfg, migrated once from
 * the administrator who first writes a record without it, and POWERCFG,
 * SETTINGS power and SHUTDOWN /H read and write that one value. */
static void test_round3(void)
{
    char *o; unsigned before;
    psys_admin = 1; psys_request = 0; psys_running = 0; psys_result = 0; caps = 0x30; setting_write_error = 0;
    /* A power.cfg written before the change, and the administrator's own value off. */
    strcpy(setting_text[TERM_SETTING_POWER], "power_button=standby\npower_lid=shutdown\n");
    strcpy(profile_cfg, "power_hibernate=0\n"); profile_length = strlen(profile_cfg); profile_writes = 0;
    console_who = WHO_OTHER; console_lock = 1;
    before = psys_requests;
    SINGLE("SHUTDOWN /H", 1); HAS(o, "Hibernation is not enabled on this computer"); free(o);   /* own value until migrated */
    assert(psys_requests == before);
    SINGLE("SETTINGS power GET hibernate", 0); HAS(o, "hibernate=0"); free(o);
    /* The first machine write migrates that value; the buttons are kept. */
    SINGLE("POWERCFG /BUTTON SHUTDOWN", 0); free(o);
    assert(!strcmp(setting_text[TERM_SETTING_POWER], "power_button=shutdown\npower_lid=shutdown\npower_hibernate=0\n"));
    /* From now on the machine's value wins over the user's own. */
    strcpy(profile_cfg, "power_hibernate=1\n"); profile_length = strlen(profile_cfg);
    SINGLE("SHUTDOWN /H", 1); HAS(o, "Hibernation is not enabled on this computer"); free(o);
    SINGLE("SETTINGS power GET hibernate", 0); HAS(o, "hibernate=0"); free(o);
    SINGLE("SETTINGS power", 0); HAS(o, "power_hibernate=0"); free(o);
    /* POWERCFG /HIBERNATE and SETTINGS power hibernate write the machine's value, not the profile. */
    SINGLE("POWERCFG /HIBERNATE ON", 0); HAS(o, "Hibernation is enabled for every user of this computer."); free(o);
    assert(!strcmp(setting_text[TERM_SETTING_POWER], "power_button=shutdown\npower_lid=shutdown\npower_hibernate=1\n") && !profile_writes);
    SINGLE("SETTINGS power SET hibernate=0", 0); HAS(o, "disabled for every user"); free(o);
    HAS(setting_text[TERM_SETTING_POWER], "power_hibernate=0\n"); assert(!profile_writes);
    SINGLE("SETTINGS power SET hibernate=maybe", 2); free(o);   /* EINVAL */
    SINGLE("SETTINGS power SET hibernate=1", 0); free(o); HAS(audit_log, "power hibernate=1 machine result=0");
    /* Someone the kernel does not take as an administrator: refused, nothing changes. */
    setting_write_error = -EPERM; before = setting_writes;
    SINGLE("POWERCFG /HIBERNATE OFF", 1); HAS(o, "Only an administrator can enable or disable hibernation"); free(o);
    SINGLE("SETTINGS power SET hibernate=0", 1); HAS(o, "Only an administrator"); free(o);
    assert(setting_writes == before); HAS(setting_text[TERM_SETTING_POWER], "power_hibernate=1\n"); setting_write_error = 0;
    /* /F: the request carries FORCE; the console desktop does not ask its programs. */
    psys_flags = 0xff;
    SINGLE("SHUTDOWN /H /F", 0); HAS(o, "The console is locked: its desktop prepares the computer to hibernate without asking its programs (/F)."); free(o);
    assert(psys_action == 11u && psys_flags == CIUKI_POWER_SYSTEM_FORCE);
    HAS(audit_log, "route=desktop console=locked session=3 uid=1001 forced");
    console_who = WHO_SAME; console_lock = 0;
    SINGLE("SHUTDOWN /STANDBY /F", 0); HAS(o, "The console desktop prepares the computer to stand by without asking its programs (/F)."); free(o);
    assert(psys_action == 5u && psys_flags == CIUKI_POWER_SYSTEM_FORCE);
    SINGLE("SHUTDOWN /F /STANDBY", 0); free(o); assert(psys_flags == CIUKI_POWER_SYSTEM_FORCE);   /* any order */
    SINGLE("SHUTDOWN /STANDBY", 0); HAS(o, "its programs are asked first"); free(o); assert(!psys_flags);
    SINGLE("SHUTDOWN /H /F /T 5", 2); free(o);   /* still no time-out with /H */
    SINGLE("SHUTDOWN /?", 0); HAS(o, "/F  with /H or /STANDBY: programs are not asked first"); free(o);
    /* Not an administrator: the same-user bridge and the kernel's own path
     * (nobody logged on) check the computer's setting too, before anything. */
    psys_admin = 0; powers = 0;
    strcpy(setting_text[TERM_SETTING_POWER], "power_hibernate=0\n");
    console_who = WHO_SAME; console_lock = 0; audit_log[0] = 0;
    SINGLE("SHUTDOWN /H /F", 1); HAS(o, "Hibernation is not enabled on this computer"); free(o);
    LACKS(audit_log, "console power"); assert(!powers);
    console_who = WHO_NOBODY;
    SINGLE("SHUTDOWN /H", 1); HAS(o, "Hibernation is not enabled on this computer"); free(o); assert(!powers);
    strcpy(setting_text[TERM_SETTING_POWER], "power_hibernate=1\n");
    SINGLE("SHUTDOWN /H", 0); free(o); assert(powers == 1 && powered == 11u);
    profile_length = 0; console_who = WHO_NOBODY; console_lock = 0;
}

/* fx-hangdiag2: WATCHDOG reads the detectors' state and the previous start's
 * end, saves watchdog.cfg through the SYSTEM setting service (administrators)
 * and asks for a deliberate lockup only through call 99 (the kernel refuses
 * it without an armed TCO). */
static void test_watchdog(void)
{
    char *o;
    audit_log[0] = 0; setting_text[TERM_SETTING_WATCHDOG][0] = 0; setting_write_error = 0;
    hang_state = (struct term_hang){.valid = 1, .tco = 1, .nmi = 0, .end = 2, .lockups = 0, .stalls = 1};
    strcpy(hang_state.text, "hardware watchdog reset after 3D (quake3.e), hard lockup (interrupts off)");
    SINGLE("WATCHDOG", 0); HAS(o, "tco=default\nnmi=default\nlapic=default\n");
    HAS(o, "This start: hardware watchdog armed, NMI lockup detector inactive, lockups 0, stalls 1.");
    HAS(o, "Previous start: hardware watchdog reset after 3D (quake3.e), hard lockup (interrupts off)."); free(o);
    SINGLE("WATCHDOG TCO=0 nmi=0", 0); HAS(o, "The settings apply at the next start.");
    assert(!strcmp(setting_text[TERM_SETTING_WATCHDOG], "tco=0\nnmi=0\n")); free(o);
    SINGLE("WATCHDOG LAPIC=1 TCO=DEFAULT", 0); assert(!strcmp(setting_text[TERM_SETTING_WATCHDOG], "nmi=0\nlapic=1\n")); free(o);
    SINGLE("WATCHDOG", 0); HAS(o, "tco=default\nnmi=0\nlapic=1\n"); free(o);
    HAS(audit_log, "watchdog tco=d nmi=0 lapic=1");
    unsigned writes = setting_writes;
    SINGLE("WATCHDOG TCO=2", 2); free(o);
    SINGLE("WATCHDOG SPEED=1", 2); free(o);
    assert(setting_writes == writes);
    setting_write_error = -EPERM;
    SINGLE("WATCHDOG TCO=1", 126); HAS(o, "The watchdog settings could not be saved"); free(o);   /* a refusal keeps 126 */
    setting_write_error = 0;
    hang_state.valid = 0; hang_state.nmi = 1;
    SINGLE("WATCHDOG", 0); HAS(o, "NMI lockup detector active"); HAS(o, "Previous start: no record of how it ended."); free(o);
    hang_provoke_result = -ENODEV; provokes = 0;
    SINGLE("WATCHDOG /PROVOKE SOFT", 1); HAS(o, "Saving storage"); HAS(o, "not armed on this computer");
    assert(provokes == 1 && provoked == TERM_HANG_SOFT); free(o);
    hang_provoke_result = -EPERM;
    SINGLE("WATCHDOG /PROVOKE hard", 126); assert(provokes == 2 && provoked == TERM_HANG_HARD); free(o);
    SINGLE("WATCHDOG /PROVOKE MEDIUM", 2); assert(provokes == 2); free(o);
    HAS(audit_log, "watchdog provoke soft"); HAS(audit_log, "watchdog provoke hard");
}

/* fx-glacc: CIUKI-ACCEL. STATUS reads the "2D accelerator" record and the DM8
 * attempt files per driver and PCI identity; RETRY writes Control Panel's
 * request through the SYSTEM setting service (administrators). The first
 * case is the T23 on upd12s: the Savage retained after boot 73's panic. */
static void test_accel(void)
{
    char *o;
    audit_log[0] = 0; setting_write_error = 0; accel_info_result = accel_files_result = 0; accel_dir_count = 0;
    setting_text[TERM_SETTING_ACCEL_RETRY][0] = 0;
    accel_state = (struct term_accel){.driver = "s3savage", .name = "S3 Savage", .reason = "attempt_retained",
                                      .vendor = 0x5333, .device = 0x8c2e, .state = 0, .ready = 0};
    /* A session-only ASD hold keeps 2D ready but offers the same retry text. */
    accel_state.ready=1;
    SINGLE("ciuki-accel", 0);
    HAS(o, "an earlier start of this display driver did not finish.");
    HAS(o, "CIUKI-ACCEL RETRY"); free(o);
    accel_state.ready=0;
    accel_file("accel-s3savage-5333-8c2e.cfg", "accel=attempt\n", -1);
    accel_file("accel-3d-s3savage-5333-8c2e.cfg", "", 0);
    accel_file("accel-retry.cfg", "", 0);
    accel_file("accel.cfg", "", 0);
    SINGLE("ciuki-accel", 0);
    HAS(o, "driver=s3savage pci=5333:8c2e state=ready accelerated=0 reason=attempt_retained name=\"S3 Savage\"\n");
    HAS(o, "attempt key=s3savage pci=5333:8c2e marker=nonempty failures=0 limit=2 exempt=0 boot=0 phase=- state=retained\n");
    HAS(o, "Hardware acceleration is off: an earlier start of this display driver did not finish.");
    LACKS(o, "key=3d-s3savage"); LACKS(o, "accel.cfg"); free(o);
    SINGLE("CIUKI-ACCEL STATUS", 0); HAS(o, "state=retained"); free(o);
    /* RETRY: exactly Control Panel's request (apps/control/accel_retry.h), which
     * the kernel's DM8 registry matches (tests/host/display_attempt_test.c). */
    unsigned writes = setting_writes;
    SINGLE("ciuki-accel retry", 0);
    assert(!strcmp(setting_text[TERM_SETTING_ACCEL_RETRY], "driver=s3savage\npci=5333:8c2e\n") && setting_writes == writes + 1);
    HAS(o, "retry=requested driver=s3savage pci=5333:8c2e\n"); HAS(o, "tried again at the next start"); free(o);
    HAS(audit_log, "ciuki-accel retry driver=s3savage pci=5333:8c2e");
    setting_write_error = -EPERM; writes = setting_writes;
    SINGLE("CIUKI-ACCEL RETRY", 126); HAS(o, "Only administrators can retry acceleration."); assert(setting_writes == writes); free(o);
    setting_write_error = 0;
    /* The Automatic Skip Driver records: disabled at two failed starts, other
     * keys of the same card, the legacy shared marker, FAT's uppercase names. */
    accel_dir_count = 0;
    accel_file("accel-s3savage-5333-8c2e.cfg", "accel=attempt\nstatus=deadbeef\n", -1);
    accel_file("accel-s3savage-5333-8c2e-asd.cfg", "failures=02\nexempt=0\nboot=0000000012\nphase=0\n", -1);
    accel_file("ACCEL-3D-S3SAVAGE-5333-8C2E.CFG", "accel=attempt\n", -1);
    accel_file("accel.cfg", "accel=attempt\n", -1);
    accel_file("accel-trident-1023-8820-asd.cfg", "failures=01\nexempt=1\nboot=0000000077\n", -1);   /* round 1: no phase */
    accel_file("accel-trident-1023-8820.cfg", "", 0);
    accel_file("accel-x.cfg", "y\n", -1);
    SINGLE("ciuki-accel", 0);
    HAS(o, "attempt key=s3savage pci=5333:8c2e marker=nonempty failures=2 limit=2 exempt=0 boot=12 phase=held state=disabled\n");
    HAS(o, "attempt key=3d-s3savage pci=5333:8c2e marker=nonempty failures=0 limit=2 exempt=0 boot=0 phase=- state=open\n");
    HAS(o, "attempt key=trident pci=1023:8820 marker=empty failures=1 limit=2 exempt=1 boot=77 phase=armed state=rearmed\n");
    HAS(o, "attempt file=accel.cfg marker=nonempty\n"); LACKS(o, "accel-x"); free(o);
    /* fx-glacc round 2: the record's phase without a marker. */
    static const char *const phased[][2] = {{"1", "phase=counted state=rearming"}, {"2", "phase=armed state=rearmed"},
                                            {"3", "phase=activated state=activated"}, {"9", "phase=armed state=rearmed"}};
    for (unsigned i = 0; i < 4; i++) {
        char text[64];
        snprintf(text, sizeof(text), "failures=01\nexempt=0\nboot=0000000005\nphase=%s\n", phased[i][0]);
        accel_dir_count = 0; accel_file("accel-s3savage-5333-8c2e-asd.cfg", text, -1);
        SINGLE("ciuki-accel", 0);
        HAS(o, "attempt key=s3savage pci=5333:8c2e marker=absent failures=1 limit=2 exempt=0 boot=5 ");
        HAS(o, phased[i][1]); free(o);
    }
    /* Accelerated; another reason; no accelerator; errors and usage. */
    accel_state.ready = 1; snprintf(accel_state.reason, sizeof(accel_state.reason), "accelerated"); accel_dir_count = 0;
    SINGLE("ciuki-accel", 0); HAS(o, "accelerated=1 reason=accelerated"); HAS(o, "Hardware acceleration is on."); free(o);
    accel_state.ready = 0; snprintf(accel_state.reason, sizeof(accel_state.reason), "start_failed");
    SINGLE("ciuki-accel", 0); HAS(o, "Hardware acceleration is off (start_failed)."); free(o);
    accel_info_result = -ENOENT; writes = setting_writes;
    SINGLE("ciuki-accel", 0); HAS(o, "driver=none\n"); HAS(o, "No accelerated display driver is bound."); free(o);
    SINGLE("ciuki-accel retry", 1); HAS(o, "nothing to retry"); assert(setting_writes == writes); free(o);
    accel_info_result = -EIO;
    SINGLE("ciuki-accel", 1); HAS(o, "The display driver record is not available"); free(o);
    accel_info_result = 0; accel_files_result = -EIO;
    SINGLE("ciuki-accel status", 1); HAS(o, "could not be read"); free(o);
    accel_files_result = 0;
    SINGLE("ciuki-accel enable", 2); free(o);
    SINGLE("ciuki-accel retry now", 2); free(o);
    SINGLE("ciuki-accel /?", 0); HAS(o, "CIUKI-ACCEL RETRY"); HAS(o, "Retry after restart"); free(o);
}

int main(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);   /* preserve completed assertions when a sanitizer cannot finish in the host sandbox */
    snprintf(output_path, sizeof(output_path), "%s/system-out.txt", argc > 1 ? argv[1] : ".");
    test_xcopy(); puts("terminal-system: XCOPY PASS");
    test_cleanmgr(); puts("terminal-system: CLEANMGR PASS");
    test_printers(); puts("terminal-system: PRINTERS PASS");
    test_startup_display3d_bootcfg(); puts("terminal-system: STARTUP DISPLAY3D BOOTCFG PASS");
    test_watchdog(); puts("terminal-system: fx-hangdiag2 WATCHDOG PASS");
    test_accel(); puts("terminal-system: fx-glacc CIUKI-ACCEL PASS");
    test_powercfg_and_power(); puts("terminal-system: POWERCFG SHUTDOWN LOGOFF PASS");
    test_system_power(); puts("terminal-system: fx-sshfix round 2 system power request in every console state PASS");
    test_round3(); puts("terminal-system: fx-sshfix round 3 SHUTDOWN /F and the computer's hibernation setting PASS");
    puts("terminal-system: PASS");
    return 0;
}
