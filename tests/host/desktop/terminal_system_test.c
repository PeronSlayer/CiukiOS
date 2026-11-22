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
static char setting_text[2][256];
static int setting_read(void *ctx, unsigned which, char *text, size_t cap)
{
    (void)ctx; if (!setting_text[which][0]) return -ENOENT;
    snprintf(text, cap, "%s", setting_text[which]); return (int)strlen(text);
}
static int setting_write(void *ctx, unsigned which, const char *text, size_t length)
{
    (void)ctx; snprintf(setting_text[which], sizeof(setting_text[which]), "%.*s", (int)length, text); return 0;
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
static const struct fm_vfs *cleanup_vfs(void *ctx) { (void)ctx; return &fake_vfs; }
static const struct term_system_host system_host = {
    .cleanup_vfs = cleanup_vfs,
    .print_config = print_config, .print_default = print_default, .print_pause = print_pause, .print_offline = print_offline,
    .print_is_offline = print_is_offline, .print_purge = print_purge, .print_jobs = print_jobs, .print_job = print_job,
    .print_control = print_control, .startup_list = startup_list, .startup_enable = startup_enable, .startup_source = startup_source,
    .setting_read = setting_read, .setting_write = setting_write, .boot_get = boot_get, .boot_set = boot_set, .boot_class = boot_class,
    .power_caps = power_caps,
};
/* ---- the settings module's providers: nobody is logged on at the console ---- */
static char profile_cfg[8192]; static size_t profile_length; static unsigned profile_writes;
static int console_state(void *ctx, struct term_console_state *s)
{
    (void)ctx; memset(s, 0, sizeof(*s)); s->self_uid = 1000; s->console_uid = 0xffffffffu; strcpy(s->user, "CiukiUser"); return 0;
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
    SINGLE("PRINTERS -X -J 3", 0); HAS(o, "Job 3 has been cancelled."); assert(last_control == CP_CANCEL && last_job == 3); free(o);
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
    SINGLE("STARTUP DISABLE Tray Helper", 0); HAS(o, "Tray Helper will not start with Windows."); assert(!startups[0].enabled); free(o);
    SINGLE("STARTUP ENABLE nothing", 1); HAS(o, "No startup program is named nothing."); free(o);
    HAS(audit_log, "startup disable name=Tray Helper source=4");

    SINGLE("DISPLAY3D", 0); HAS(o, "agp=0\npresent_overlap=0"); free(o);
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

int main(int argc, char **argv)
{
    snprintf(output_path, sizeof(output_path), "%s/system-out.txt", argc > 1 ? argv[1] : ".");
    test_xcopy(); puts("terminal-system: XCOPY PASS");
    test_cleanmgr(); puts("terminal-system: CLEANMGR PASS");
    test_printers(); puts("terminal-system: PRINTERS PASS");
    test_startup_display3d_bootcfg(); puts("terminal-system: STARTUP DISPLAY3D BOOTCFG PASS");
    test_powercfg_and_power(); puts("terminal-system: POWERCFG SHUTDOWN LOGOFF PASS");
    puts("terminal-system: PASS");
    return 0;
}
