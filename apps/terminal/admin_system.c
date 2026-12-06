/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2 (docs/design/ssh-admin.md section 4): the system
 * commands of the command prompt that the graphical tools had alone, on the
 * tools' own code (admin_system.h names each provider):
 *   XCOPY      Windows xcopy, the copy itself is Files' copy job (COPY's path)
 *   CLEANMGR   Disk Cleanup's scan and categories (apps/files/cleanup.inc)
 *   PRINTERS   the Printers folder: printers, default, queues, jobs
 *              (switches of the Windows XP printer scripts prnmngr, prnqctl, prnjobs)
 *   STARTUP    System Configuration's Startup tab (Run keys, StartUp folders)
 *   DISPLAY3D  C:\SYSTEM\SETTINGS\display3d.cfg (agp, present_overlap, shadow, agp_rate, panel)
 *              through the SYSTEM setting service, as `ciuki-update display3d`
 *   CIUKI-ACCEL the display driver's start attempts (DM8 markers, Automatic Skip
 *              Driver records) and Control Panel's acceleration retry (fx-glacc)
 *   BOOTCFG    System Configuration's General and Advanced tabs (next start)
 *   POWERCFG   the Power Management applet: schemes, timers, alarms (the
 *              user's), power button and lid (the machine's, call 99 POWER)
 *   LOGOFF     ends this session (Windows logoff), or the console session of
 *              the same user through the console desktop
 * Windows sources: learn.microsoft.com/windows-server/administration/
 * windows-commands/xcopy, cleanmgr, prnmngr, prnqctl, prnjobs, bootcfg,
 * logoff, shutdown; Windows XP powercfg (previous-versions/windows/it-pro/
 * windows-xp/bb490920). */
#include "terminal.h"
#include "l10n.h"
#include "admin_system.h"
#include "settings.h"
#include "../files/cleanup.h"
#include "../libprint/print.h"
#include "../desktop/power_policy.h"
#include <ciuki/abi.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static int same(const char *a, const char *b) { return !strcasecmp(a, b); }
static int prefix(const char *s, const char *p) { return !strncasecmp(s, p, strlen(p)); }
static const struct term_system_host *host_of(struct terminal *t) { return t->host.system; }
static void *ctx_of(struct terminal *t) { return t->host.system ? t->host.system->ctx : NULL; }
static void audit(struct terminal *t, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void audit(struct terminal *t, const char *format, ...)
{
    if (!t->host.audit) return;
    char text[200]; va_list ap; va_start(ap, format); vsnprintf(text, sizeof(text), format, ap); va_end(ap);
    t->host.audit(t->host.ctx, text);
}
static int unavailable(struct terminal *t, const char *what)
{
    term_printf(t, _("%s is not available in this session.\n"), what);
    return -ENOSYS;
}

const struct term_usage_row term_system_usage[] = {
    {"XCOPY", N_("Copies files and folder trees.\n\nXCOPY source [destination] [/A | /M] [/D[:mm-dd-yyyy]] [/P] [/S [/E]] [/C] [/I]\n      [/Q] [/F] [/L] [/H] [/R] [/T] [/U] [/K] [/Y | /-Y] [/EXCLUDE:file1[+file2]...]\n"
                 "  /A  only files with the archive attribute, kept     /M  the same, then cleared\n"
                 "  /D  files changed on or after the date (no date: newer than the destination)\n"
                 "  /P  asks before each file    /S  folders that are not empty    /E  every folder\n"
                 "  /C  continues after errors   /I  a new destination is a folder /Q  no names\n"
                 "  /F  full source and destination names   /L  lists what would be copied\n"
                 "  /H  hidden and system files too   /R  overwrites read-only files\n"
                 "  /T  folders only, no files   /U  only files that exist in the destination\n"
                 "  /K  keeps the attributes     /Y  overwrites without asking   /-Y  asks\n"
                 "  /EXCLUDE  files listing strings; a path containing one is not copied\n")},
    {"CLEANMGR", N_("Disk Cleanup: frees space on a drive.\n\nCLEANMGR [/D drive:] [/TEMP] [/RECYCLE] [/INTERNET] [/LOWDISK | /VERYLOWDISK]\n"
                    "  without a category: lists what Disk Cleanup can remove and its size\n"
                    "  /TEMP      temporary files      /RECYCLE  the Recycle Bin\n"
                    "  /INTERNET  temporary Internet files   /LOWDISK, /VERYLOWDISK  every category\n")},
    {"PRINTERS", N_("Printers: printers, default printer and print queues.\n\n"
                    "PRINTERS [-L]                     lists the printers\n"
                    "PRINTERS -G                       shows the default printer\n"
                    "PRINTERS -T -P printer            sets the default printer\n"
                    "PRINTERS -Z | -M | -X -P printer  pauses, resumes or purges a printer\n"
                    "PRINTERS -OFFLINE | -ONLINE -P printer   uses a printer offline or online\n"
                    "PRINTERS -Q [-P printer]          lists the print jobs\n"
                    "PRINTERS -Z | -M | -X | -R -J id  pauses, resumes, cancels or restarts a job\n")},
    {"STARTUP", N_("Programs that start with CiukiOS (System Configuration, Startup).\n\n"
                   "STARTUP [LIST]\nSTARTUP ENABLE | DISABLE name\n")},
    {"DISPLAY3D", N_("3D display settings read at the next start (%s).\n\n"
                     "DISPLAY3D [AGP=AUTO|0|1] [PRESENT_OVERLAP=0|1] [SHADOW=AUTO|0|1] [AGP_RATE=AUTO|1X] [PANEL=EXPAND|CENTER]\n")},
    {"WATCHDOG", N_("Hang detection: the hardware watchdog reset (TCO) and the NMI lockup detector.\n\n"
                    "WATCHDOG    this start, how the previous start ended, the saved settings\n"
                    "WATCHDOG [TCO=0|1|DEFAULT] [NMI=0|1|DEFAULT] [LAPIC=0|1|DEFAULT]\n"
                    "            settings of the next start (%s):\n"
                    "            TCO=0 never arms the reset, TCO=1 arms it on every Intel ICH;\n"
                    "            NMI=0 turns the lockup detector off; LAPIC=1 enables a local APIC\n"
                    "            the BIOS left off\n"
                    "WATCHDOG /PROVOKE SOFT|HARD   a deliberate lockup that tests the detectors:\n"
                    "            data is written first, the hardware watchdog restarts the computer\n")},
    {"CIUKI-ACCEL", N_("Hardware acceleration of the display driver and its start attempts.\n\n"
                       "CIUKI-ACCEL [STATUS]   the bound driver, its PCI identity and, for each driver\n"
                       "                       and PCI identity, an attempt that did not finish\n"
                       "                       (retained) and its failed starts (disabled at 2)\n"
                       "CIUKI-ACCEL RETRY      tries the acceleration again at the next start\n"
                       "                       (administrators; Control Panel > Display,\n"
                       "                       Retry after restart)\n")},
    {"BOOTCFG", N_("Startup options of the next start (System Configuration).\n\n"
                   "BOOTCFG [/QUERY]\nBOOTCFG /STARTUP NORMAL | DIAGNOSTIC | SELECTIVE [+class | -class ...]\n"
                   "BOOTCFG /MENU ON|OFF    shows the Startup menu\n"
                   "BOOTCFG /SCAN ASK|ON|OFF   ScanDisk after an improper shutdown\n"
                   "BOOTCFG /SERIAL ON|OFF  the serial-port boot log\n"
                   "  classes: DISPLAY SOUND NETWORK USB PORTS POWER STARTUP\n")},
    {"POWERCFG", N_("Power Management.\n\n"
                    "POWERCFG /LIST | /QUERY [scheme] | /SETACTIVE scheme\n"
                    "POWERCFG /CREATE scheme | /DELETE scheme\n"
                    "POWERCFG /CHANGE scheme /MONITOR-TIMEOUT-AC m /MONITOR-TIMEOUT-DC m\n"
                    "         /DISK-TIMEOUT-AC m /DISK-TIMEOUT-DC m /STANDBY-TIMEOUT-AC m /STANDBY-TIMEOUT-DC m\n"
                    "POWERCFG /HIBERNATE ON|OFF                       hibernation (all users)\n"
                    "POWERCFG /BATTERYALARM LOW|CRITICAL [/ACTIVATE ON|OFF] [/LEVEL n] [/TEXT ON|OFF]\n"
                    "         [/SOUND ON|OFF] [/ACTION NONE|STANDBY|HIBERNATE|SHUTDOWN]\n"
                    "POWERCFG /GLOBALPOWERFLAG ON|OFF /OPTION BATTERYICON|RESUMEPASSWORD\n"
                    "POWERCFG /BUTTON SHUTDOWN|STANDBY|HIBERNATE    power button (all users)\n"
                    "POWERCFG /LID NONE|STANDBY|SHUTDOWN|HIBERNATE   closing the lid (all users)\n"
                    "  times are minutes, 0 is Never\n")},
    {"LOGOFF", N_("Ends a session.\n\nLOGOFF [CONSOLE] [/V]\n  without CONSOLE: this session\n  CONSOLE: the console session of the same user\n")},
    {NULL, NULL},
};

/* ================= XCOPY ================= */
enum {
    X_A = 1u << 0, X_M = 1u << 1, X_P = 1u << 2, X_S = 1u << 3, X_E = 1u << 4, X_C = 1u << 5, X_I = 1u << 6,
    X_Q = 1u << 7, X_F = 1u << 8, X_L = 1u << 9, X_H = 1u << 10, X_R = 1u << 11, X_T = 1u << 12, X_U = 1u << 13,
    X_K = 1u << 14, X_Y = 1u << 15, X_NOY = 1u << 16, X_D = 1u << 17, X_W = 1u << 18,
};
struct xcopy {
    struct terminal *t;
    unsigned flags;
    int64_t since;                 /* /D:date, 0 none */
    char pattern[FM_NAME];
    char *exclude[64]; unsigned excludes;
    unsigned files, folders, failed;
    int all, stop, error;
    char failed_dir[FM_PATH];      /* fx-sshchk item 8: the folder that could not be created */
};
struct xentry { char *name; struct fm_meta meta; };
struct xlist { struct xentry *items; unsigned count, cap; };
static int xcollect(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct xlist *l = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (l->count == l->cap) {
        unsigned cap = l->cap ? l->cap * 2 : 32;
        struct xentry *n = realloc(l->items, cap * sizeof(*n)); if (!n) return -ENOMEM;
        l->items = n; l->cap = cap;
    }
    l->items[l->count].name = strdup(name); if (!l->items[l->count].name) return -ENOMEM;
    l->items[l->count++].meta = *meta;
    return 0;
}
static void xfree(struct xlist *l) { for (unsigned i = 0; i < l->count; i++) free(l->items[i].name); free(l->items); }
static int xlist(struct terminal *t, const char *dir, struct xlist *l)
{
    memset(l, 0, sizeof(*l));
    int r = t->host.fs.list(t->host.fs.ctx, dir, FM_LIST_METADATA, xcollect, l);
    if (r) xfree(l);
    return r;
}
static int lower_contains(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    if (!n) return 0;
    for (; *hay; hay++) if (!strncasecmp(hay, needle, n)) return 1;
    return 0;
}
static void display(char *out, const char *path) { if (fm_display_path(out, path)) snprintf(out, FM_PATH, "%s", path); }
static int xexcluded(const struct xcopy *x, const char *path)
{
    char shown[FM_PATH]; display(shown, path);
    for (unsigned i = 0; i < x->excludes; i++) if (lower_contains(shown, x->exclude[i]) || lower_contains(path, x->exclude[i])) return 1;
    return 0;
}
static int xload_exclude(struct xcopy *x, const char *list)
{
    char *copy = strdup(list); if (!copy) return -ENOMEM;
    int r = 0;
    for (char *save = NULL, *file = strtok_r(copy, "+", &save); file && !r; file = strtok_r(NULL, "+", &save)) {
        char *path = malloc(FM_PATH); if (!path) { r = -ENOMEM; break; }
        r = term_path(x->t, file, path);
        int fd = r ? r : x->t->host.fs.open(x->t->host.fs.ctx, path, 0);
        free(path);
        if (fd < 0) { term_printf(x->t, _("Can't read file: %s\n"), file); r = fd; break; }
        char buffer[2048]; int n = x->t->host.fs.read(x->t->host.fs.ctx, fd, buffer, sizeof(buffer) - 1);
        x->t->host.fs.close(x->t->host.fs.ctx, fd);
        if (n < 0) { r = n; break; }
        buffer[n] = 0;
        for (char *s2 = NULL, *line = strtok_r(buffer, "\r\n", &s2); line && x->excludes < 64; line = strtok_r(NULL, "\r\n", &s2))
            if (*line && !(x->exclude[x->excludes++] = strdup(line))) { r = -ENOMEM; break; }
    }
    free(copy);
    return r;
}
static int parse_us_date(const char *s, int64_t *out)
{
    unsigned m, d, y; char a, b, tail;
    if (sscanf(s, "%u%c%u%c%u%c", &m, &a, &d, &b, &y, &tail) != 5 || a != b || (a != '-' && a != '/')) return -EINVAL;
    if (y < 100) y += y >= 80 ? 1900 : 2000;
    if (m < 1 || m > 12 || d < 1 || d > 31 || y < 1980 || y > 2099) return -EINVAL;
    struct tm tm = {.tm_year = (int)y - 1900, .tm_mon = (int)m - 1, .tm_mday = (int)d, .tm_isdst = -1};
    time_t at = mktime(&tm); if (at == (time_t)-1) return -EINVAL;
    *out = (int64_t)at; return 0;
}
/* fx-sshchk item 8: creates `path` and every missing folder above it, as
 * Windows XCOPY does for a destination whose parents do not exist
 * (xcopy C:\SIERRA C:\...\Documents\T23Backup\SIERRA /E /I with no
 * T23Backup failed with "Unable to create directory"). 0 or -errno; the
 * folder that failed is kept for the message. */
static int xmkdirs(struct xcopy *x, const char *path)
{
    struct terminal *t = x->t;
    struct fm_meta m;
    int e = t->host.fs.stat_path(t->host.fs.ctx, path, &m);
    if (!e) return m.type == FM_DIR ? 0 : -ENOTDIR;
    if (e != -ENOENT) { snprintf(x->failed_dir, sizeof(x->failed_dir), "%s", path); return e; }
    char *parent = malloc(FM_PATH);
    if (!parent) return -ENOMEM;
    if (!fm_parent(parent, path) && strcmp(parent, path) && parent[0]) e = xmkdirs(x, parent);
    else e = 0;
    free(parent);
    if (e) return e;
    if (x->flags & X_L) return 0;
    e = t->host.fs.mkdir(t->host.fs.ctx, path);
    if (e == -EEXIST) e = 0;
    if (e) snprintf(x->failed_dir, sizeof(x->failed_dir), "%s", path);
    else x->folders++;
    return e;
}
/* Copies one file; dst is the destination path (folder + name) or, for a
 * single file named on the command line, the new name. */
static int xfile(struct xcopy *x, const char *src, const struct fm_meta *meta, const char *dst_dir, const char *dst)
{
    struct terminal *t = x->t;
    if (!(x->flags & X_H) && (meta->attributes & 6)) return 0;
    if ((x->flags & (X_A | X_M)) && !(meta->attributes & 0x20)) return 0;
    if ((x->flags & X_D) && x->since && meta->modified < x->since) return 0;
    if (x->excludes && xexcluded(x, src)) return 0;
    struct fm_meta existing; int exists = !t->host.fs.stat_path(t->host.fs.ctx, dst, &existing);
    if ((x->flags & X_U) && !exists) return 0;
    if ((x->flags & X_D) && !x->since && exists && existing.modified >= meta->modified) return 0;
    char *shown = malloc(2 * FM_PATH); if (!shown) return -ENOMEM;
    char *shown_dst = shown + FM_PATH;
    display(shown, src); display(shown_dst, dst);
    int r = 0;
    if (x->flags & X_P) {
        char prompt[FM_PATH + 16]; snprintf(prompt, sizeof(prompt), _("%s (Y/N)? "), shown);
        int k = term_ask(t, prompt, 'n');
        if (k < 0) { free(shown); x->stop = 1; return k; }
        if (k != 'y' && k != 's') { free(shown); return 0; }   /* s: Italian Si */
    }
    if (exists && existing.type == FM_DIR) { term_printf(t, _("Cannot create %s: it is a folder.\n"), shown_dst); free(shown); x->failed++; if (!(x->flags & X_C)) x->stop = 1; return -EISDIR; }
    if (exists && !(x->flags & X_L)) {
        if (!(x->flags & X_Y) && !x->all) {
            char prompt[FM_PATH + 32]; snprintf(prompt, sizeof(prompt), _("Overwrite %s (Yes/No/All)? "), shown_dst);
            int k = term_ask(t, prompt, 'n');
            if (k < 0) { free(shown); x->stop = 1; return k; }
            if (k == 'a' || k == 't') x->all = 1;                 /* t: Italian Tutti */
            else if (k != 'y' && k != 's') { free(shown); return 0; }
        }
        if ((existing.attributes & 1) && !(x->flags & X_R)) {
            term_printf(t, _("Access denied: %s is read-only (use /R).\n"), shown_dst); free(shown); x->failed++; if (!(x->flags & X_C)) x->stop = 1; return -EACCES;
        }
        if ((existing.attributes & 1) && t->host.attributes) (void)t->host.attributes(t->host.ctx, dst, existing.attributes & ~1u);
        r = t->host.fs.unlink(t->host.fs.ctx, dst);
    }
    if (!(x->flags & X_Q)) {
        if (x->flags & X_F) term_printf(t, "%s -> %s\n", shown, shown_dst);
        else term_printf(t, "%s\n", shown);
    }
    free(shown);
    if (x->flags & X_L) { x->files++; return 0; }
    if (!r) r = term_transfer_file(t, 0, src, dst_dir && !strcmp(fm_basename(dst), fm_basename(src)) ? dst_dir : dst);
    if (!r && t->host.attributes) {
        uint32_t keep = meta->attributes & 0x27;
        if (!(x->flags & X_K)) keep &= ~1u;            /* a copy is writable unless /K */
        (void)t->host.attributes(t->host.ctx, dst, keep | 0x20);
        if (x->flags & X_M) (void)t->host.attributes(t->host.ctx, src, meta->attributes & ~0x20u);
    }
    if (r) {   /* fx-sshchk item 8: the message names the file */
        char *named = malloc(FM_PATH);
        if (named) display(named, dst);
        x->failed++; term_printf(t, _("File creation error - %s: %s.\n"), named ? named : dst, term_strerror(-r)); free(named);
        if (!(x->flags & X_C)) x->stop = 1;
    }
    else x->files++;
    return r;
}
static int xtree(struct xcopy *x, const char *src, const char *dst, unsigned depth, int top)
{
    struct terminal *t = x->t;
    if (depth > 32) return -ENAMETOOLONG;   /* deeper than any FAT path */
    struct xlist l; int r = xlist(t, src, &l); if (r) return r;
    int made = 0;
    if ((x->flags & (X_E | X_T)) || top) {
        r = xmkdirs(x, dst);
        made = 1;
    }
    char *child = malloc(2 * FM_PATH); if (!child) { xfree(&l); return -ENOMEM; }
    char *target = child + FM_PATH;
    for (unsigned i = 0; !r && !x->stop && i < l.count; i++) {
        if (t->host.pump) t->host.pump(t->host.ctx);
        if (t->interrupted) { x->stop = 1; r = -EINTR; break; }
        const struct xentry *e = &l.items[i];
        if ((r = fm_join(child, src, e->name)) || (r = fm_join(target, dst, e->name))) break;
        if (e->meta.type == FM_DIR) {
            if (!(x->flags & (X_S | X_E))) continue;
            if (!(x->flags & X_H) && (e->meta.attributes & 6)) continue;
            if (x->excludes && xexcluded(x, child)) continue;
            r = xtree(x, child, target, depth + 1, 0);
            continue;
        }
        if (e->meta.type != FM_FILE || (x->flags & X_T)) continue;
        if (!term_wildcard(x->pattern, e->name)) continue;
        if (!made) {
            r = xmkdirs(x, dst);
            made = 1;
            if (r) break;
        }
        int e2 = xfile(x, child, &e->meta, dst, target);
        if (e2 && !x->stop && (x->flags & X_C)) e2 = 0;
        if (e2 && x->stop) r = e2 == -EINTR ? -EINTR : 0;
    }
    free(child);
    xfree(&l);
    return r;
}
static int cmd_xcopy(struct terminal *t, int n, char **a)
{
    struct xcopy *x = calloc(1, sizeof(*x));
    char *source = malloc(3 * FM_PATH);
    if (!x || !source) { free(x); free(source); return -ENOMEM; }
    char *destination = source + FM_PATH, *base = destination + FM_PATH;
    x->t = t;
    const char *src_arg = NULL, *dst_arg = NULL, *exclude = NULL; int r = 0;
    for (int i = 1; i < n && !r; i++) {
        const char *s = a[i];
        /* CiukiOS paths may start with '/': a switch is '/' and one or two letters, with or
         * without ":value" (/-Y and /EXCLUDE:list too); "/Src" or "/a/b" is a path. */
        size_t sl = strlen(s);
        int path = s[0] != '/' || (!strchr(s, ':') && (sl > 3 || strchr(s + 1, '/')) && !same(s, "/-Y"));
        if (path) { if (!src_arg) src_arg = s; else if (!dst_arg) dst_arg = s; else r = -EINVAL; continue; }
        if (same(s, "/A")) x->flags |= X_A; else if (same(s, "/M")) x->flags |= X_M;
        else if (same(s, "/P")) x->flags |= X_P; else if (same(s, "/S")) x->flags |= X_S;
        else if (same(s, "/E")) x->flags |= X_E | X_S; else if (same(s, "/C")) x->flags |= X_C;
        else if (same(s, "/I")) x->flags |= X_I; else if (same(s, "/Q")) x->flags |= X_Q;
        else if (same(s, "/F")) x->flags |= X_F; else if (same(s, "/L")) x->flags |= X_L;
        else if (same(s, "/H")) x->flags |= X_H; else if (same(s, "/R")) x->flags |= X_R;
        else if (same(s, "/T")) x->flags |= X_T; else if (same(s, "/U")) x->flags |= X_U;
        else if (same(s, "/K")) x->flags |= X_K; else if (same(s, "/Y")) { x->flags |= X_Y; x->flags &= ~X_NOY; }
        else if (same(s, "/-Y")) { x->flags |= X_NOY; x->flags &= ~X_Y; }
        else if (same(s, "/W")) x->flags |= X_W;
        else if (same(s, "/D")) x->flags |= X_D;
        else if (prefix(s, "/D:")) { x->flags |= X_D; r = parse_us_date(s + 3, &x->since); }
        else if (prefix(s, "/EXCLUDE:")) exclude = s + 9;
        else if (same(s, "/V") || same(s, "/N") || same(s, "/Z") || same(s, "/J") || same(s, "/G") || same(s, "/O") || same(s, "/X")) {}   /* accepted, no effect on FAT volumes */
        else { term_printf(t, _("Invalid switch - %s\n"), s); r = 4; }
    }
    if (!r && !src_arg) { term_write(t, _("Invalid number of parameters\n")); r = 4; }
    if (r == -EINVAL) { term_write(t, _("Invalid parameter\n")); r = 4; }
    if (!r && exclude && (r = xload_exclude(x, exclude))) r = 4;
    if (!r && (r = term_path(t, src_arg, source))) { term_printf(t, _("Invalid path - %s\n"), src_arg); r = 4; }
    if (!r && dst_arg && (r = term_path(t, dst_arg, destination))) { term_printf(t, _("Invalid path - %s\n"), dst_arg); r = 4; }
    if (!r && !dst_arg) snprintf(destination, FM_PATH, "%s", t->cwd[0] ? t->cwd : "/");
    if (!r && !source[0]) r = 4;
    struct fm_meta sm, dm; int single = 0;
    if (!r) {
        if (!strpbrk(fm_basename(source), "*?") && !t->host.fs.stat_path(t->host.fs.ctx, source, &sm) && sm.type == FM_DIR) {
            snprintf(base, FM_PATH, "%s", source); snprintf(x->pattern, sizeof(x->pattern), "*");
        } else {
            fm_parent(base, source); snprintf(x->pattern, sizeof(x->pattern), "%s", fm_basename(source));
            single = !strpbrk(x->pattern, "*?");
            if (single && t->host.fs.stat_path(t->host.fs.ctx, source, &sm)) { term_printf(t, _("File not found - %s\n"), x->pattern); r = 1; }
        }
    }
    int dest_dir = 0;
    if (!r) {
        int de = t->host.fs.stat_path(t->host.fs.ctx, destination, &dm);
        if (!de) dest_dir = dm.type == FM_DIR;
        else if (de != -ENOENT) r = de;
        else if ((x->flags & X_I) || !single) dest_dir = 1;
        else {
            char shown[FM_PATH]; display(shown, destination);
            char prompt[FM_PATH + 96];
            snprintf(prompt, sizeof(prompt), _("Does %s specify a file name\nor directory name on the target\n(F = file, D = directory)? "), shown);
            int k = term_ask(t, prompt, 'f');
            if (k < 0) r = 2; else dest_dir = k == 'd';
        }
    }
    if (!r && (x->flags & X_W)) { int k = term_ask(t, _("Press any key when ready to begin copying file(s)"), ' '); if (k < 0) r = 2; }
    if (!r) {
        if (single && !dest_dir) {
            if (!(x->flags & X_T)) r = xfile(x, source, &sm, NULL, destination);
            if (r > 0) r = 0;
        } else {
            if (!(x->flags & X_L) && !(x->flags & X_E) && !(x->flags & X_T)) r = xmkdirs(x, destination);
            if (!r) r = xtree(x, base, destination, 0, 1);
        }
        if (r == -EINTR || t->interrupted) { term_write(t, _("^C\n")); r = 2; }
        else if (r < 0 && x->failed_dir[0]) {   /* fx-sshchk item 8: the folder and the reason */
            char *named = malloc(FM_PATH);
            if (named) display(named, x->failed_dir);
            term_printf(t, _("Unable to create directory - %s: %s\n"), named ? named : x->failed_dir, term_strerror(-r)); free(named); r = 4;
        }
        else if (r < 0) { term_printf(t, _("Unable to create directory - %s\n"), term_strerror(-r)); r = 4; }
    }
    if (!r || r == 2) {
        if (x->flags & X_L) term_printf(t, _("%u File(s)\n"), x->files);
        else if (!(x->flags & X_T)) term_printf(t, _("%u File(s) copied\n"), x->files);
        if (!r && !x->files && !(x->flags & X_T) && !x->failed) r = 1;   /* xcopy: 1 no files were found to copy */
        if (!r && x->failed) r = 5;                                        /* 5 disk write error */
    }
    for (unsigned i = 0; i < x->excludes; i++) free(x->exclude[i]);
    free(x); free(source);
    return r;
}

/* ================= CLEANMGR ================= */
static const char *const clean_names[FM_CLEAN_CATEGORIES] = {N_("Temporary files"), N_("Recycle Bin"), N_("Temporary Internet Files")};
static void size_text(char *out, size_t cap, uint64_t bytes)
{
    if (bytes >= 1024ull * 1024 * 1024) snprintf(out, cap, "%llu.%02llu GB", (unsigned long long)(bytes >> 30), (unsigned long long)(((bytes & ((1ull << 30) - 1)) * 100) >> 30));
    else if (bytes >= 1024ull * 1024) snprintf(out, cap, "%llu.%02llu MB", (unsigned long long)(bytes >> 20), (unsigned long long)(((bytes & ((1ull << 20) - 1)) * 100) >> 20));
    else snprintf(out, cap, "%llu KB", (unsigned long long)((bytes + 1023) / 1024));
}
static int cmd_cleanmgr(struct terminal *t, int n, char **a)
{
    char drive = 'C'; unsigned mask = 0;
    for (int i = 1; i < n; i++) {
        if (same(a[i], "/D") && i + 1 < n) { const char *d = a[++i]; if (!((d[0] >= 'A' && d[0] <= 'Z') || (d[0] >= 'a' && d[0] <= 'z')) || (d[1] && (d[1] != ':' || d[2]))) return -EINVAL; drive = (char)(d[0] & ~32); }
        else if (same(a[i], "/TEMP")) mask |= FM_CLEAN_MASK(FM_CLEAN_TEMP);
        else if (same(a[i], "/RECYCLE")) mask |= FM_CLEAN_MASK(FM_CLEAN_RECYCLE);
        else if (same(a[i], "/INTERNET")) mask |= FM_CLEAN_MASK(FM_CLEAN_INTERNET);
        else if (same(a[i], "/VERYLOWDISK") || same(a[i], "/LOWDISK") || same(a[i], "/AUTOCLEAN"))   /* Windows: default settings */ mask = (1u << FM_CLEAN_CATEGORIES) - 1;
        else return -EINVAL;
    }
    const struct term_system_host *h = host_of(t);
    const struct fm_vfs *fs = h && h->cleanup_vfs ? h->cleanup_vfs(h->ctx) : &t->host.fs;
    struct fm_cleanup *c = NULL;
    time_t now = t->host.now ? t->host.now(t->host.ctx) : time(NULL);
    int r = fm_cleanup_scan(fs, drive, (int64_t)now, &c);
    if (r) { term_printf(t, _("Disk Cleanup could not check drive %c: %s\n"), drive, term_strerror(-r)); return r; }
    char text[32];
    if (!mask) {
        term_printf(t, _("Disk Cleanup for drive %c: can free:\n"), drive);
        for (unsigned k = 0; k < FM_CLEAN_CATEGORIES; k++) {
            const struct fm_cleanup_category *cat = fm_cleanup_category(c, k);
            if (!cat || !cat->available) continue;
            size_text(text, sizeof(text), cat->bytes);
            term_printf(t, _("  %-26s %12s  (%u items)\n"), _(clean_names[k]), text, cat->items);
        }
        fm_cleanup_destroy(c);
        return 0;
    }
    audit(t, "cleanmgr drive=%c mask=%u", drive, mask);   /* l10n-ignore */
    r = fm_cleanup_start(c, mask);
    while (!r && fm_cleanup_step(c) == 1) {
        if (t->host.pump) t->host.pump(t->host.ctx);
        if (t->interrupted) fm_cleanup_cancel(c);
    }
    struct fm_cleanup_progress p; fm_cleanup_progress(c, &p);
    fm_cleanup_destroy(c);
    if (r) return r;
    size_text(text, sizeof(text), p.bytes);
    term_printf(t, _("Disk Cleanup freed %s on drive %c: (%u items removed, %u skipped, %u errors).\n"), text, drive, p.items, p.skipped, p.errors);
    if (p.state == FM_CLEAN_CANCELLED) return -EINTR;
    return p.errors ? 1 : 0;
}

/* ================= PRINTERS ================= */
static int printer_named(const struct cp_config *c, const char *name)
{
    for (unsigned i = 0; i < CP_PRINTERS; i++) if (c->printers[i].present && same(c->printers[i].name, name)) return (int)i;
    return -1;
}
static const char *driver_name(unsigned d) { return d == CP_POSTSCRIPT ? "PostScript" : d == CP_PCL ? "PCL" : _("Generic / Text Only"); }   /* l10n-ignore */
static const char *job_state(unsigned s)
{
    switch (s) {
    case CP_QUEUED: return _("Queued");
    case CP_PAUSED: return _("Paused");
    case CP_PRINTING: return _("Printing");
    case CP_OFFLINE: return _("Offline");
    default: return _("Error");
    }
}
static int cmd_printers(struct terminal *t, int n, char **a)
{
    const struct term_system_host *h = host_of(t);
    if (!h || !h->print_config) return unavailable(t, "PRINTERS");
    char op = 'L'; const char *printer = NULL; long job = -1;
    for (int i = 1; i < n; i++) {
        const char *s = a[i];
        if (s[0] == '/') s++; else if (s[0] == '-') s++;
        if (same(s, "L") || same(s, "LIST")) op = 'L';
        else if (same(s, "G")) op = 'G';
        else if (same(s, "T")) op = 'T';
        else if (same(s, "Z")) op = 'Z';
        else if (same(s, "M")) op = 'M';
        else if (same(s, "X")) op = 'X';
        else if (same(s, "R")) op = 'R';
        else if (same(s, "Q")) op = 'Q';
        else if (same(s, "OFFLINE")) op = 'O';
        else if (same(s, "ONLINE")) op = 'N';
        else if (same(s, "P") && i + 1 < n) printer = a[++i];
        else if (same(s, "J") && i + 1 < n) { char *end; job = strtol(a[++i], &end, 10); if (*end || job < 1 || job > (long)CP_JOBS) return -EINVAL; }
        else return -EINVAL;
    }
    struct cp_config *c = calloc(1, sizeof(*c)); if (!c) return -ENOMEM;
    int r = h->print_config(h->ctx, c);
    if (r) { free(c); return r; }
    int index = printer ? printer_named(c, printer) : -1;
    if (printer && index < 0) { term_printf(t, _("The printer \"%s\" does not exist.\n"), printer); free(c); return 1801; }   /* ERROR_INVALID_PRINTER_NAME */
    if (op == 'L') {
        unsigned shown = 0;
        for (unsigned i = 0; i < CP_PRINTERS; i++) {
            const struct cp_printer *p = &c->printers[i]; if (!p->present) continue;
            int offline = h->print_is_offline ? h->print_is_offline(h->ctx, i) : 0;
            term_printf(t, _("%sPrinter name %s\nPort name %s\nDriver name %s\nStatus %s\nDefault %s\n"), shown ? "\n" : "", p->name, p->port, driver_name(p->driver),
                        p->paused ? _("Paused") : offline > 0 ? _("Offline") : _("Idle"), i == c->default_printer ? _("Yes") : _("No"));
            shown++;
        }
        if (!shown) term_write(t, _("No printers are installed.\n"));
        term_printf(t, _("Number of local printers and connections enumerated %u\n"), shown);
    } else if (op == 'G') {
        if (c->default_printer < CP_PRINTERS && c->printers[c->default_printer].present) term_printf(t, _("The default printer is %s\n"), c->printers[c->default_printer].name);
        else { term_write(t, _("No default printer is set.\n")); r = 1; }
    } else if (op == 'Q') {
        unsigned ids[CP_JOBS]; int count = h->print_jobs ? h->print_jobs(h->ctx, ids) : -ENOSYS, shown = 0;
        if (count < 0) r = count;
        term_write(t, _("Job  Printer                  Document                         Size       Status\n"));
        for (int k = 0; !r && k < count; k++) {
            struct cp_job j; if (h->print_job(h->ctx, ids[k], &j)) continue;
            if (index >= 0 && j.printer != (unsigned)index) continue;
            const char *pn = j.printer < CP_PRINTERS && c->printers[j.printer].present ? c->printers[j.printer].name : "?";
            char size[24]; size_text(size, sizeof(size), j.bytes);
            term_printf(t, "%3u  %-24.24s %-32.32s %-10s %s\n", j.id, pn, j.title, size, job_state(j.state));
            shown++;
        }
        if (!r) term_printf(t, _("Number of print jobs enumerated %d\n"), shown);
    } else if (job > 0) {
        unsigned control = op == 'Z' ? CP_PAUSE : op == 'M' ? CP_RESUME : op == 'X' ? CP_CANCEL : op == 'R' ? CP_RESTART : 0;
        if (!control) r = -EINVAL;
        else {
            audit(t, "printers job=%ld control=%u", job, control);   /* l10n-ignore */
            r = h->print_control(h->ctx, (unsigned)job, control);
            if (!r) term_printf(t, op == 'X' ? _("Job %ld has been canceled.\n") : op == 'Z' ? _("Job %ld has been paused.\n") :
                                op == 'M' ? _("Job %ld has been resumed.\n") : _("Job %ld will print again.\n"), job);
        }
    } else {
        if (index < 0) { term_write(t, _("Name a printer with -P.\n")); free(c); return -EINVAL; }
        audit(t, "printers printer=%s op=%c", c->printers[index].name, op);   /* l10n-ignore */
        switch (op) {
        case 'T': r = h->print_default(h->ctx, (unsigned)index); if (!r) term_printf(t, _("The default printer is now %s\n"), c->printers[index].name); break;
        case 'Z': r = h->print_pause(h->ctx, (unsigned)index, 1); if (!r) term_printf(t, _("Printer %s has been paused.\n"), c->printers[index].name); break;
        case 'M': r = h->print_pause(h->ctx, (unsigned)index, 0); if (!r) term_printf(t, _("Printer %s has been resumed.\n"), c->printers[index].name); break;
        case 'X': r = h->print_purge(h->ctx, (unsigned)index); if (!r) term_printf(t, _("The documents of %s have been deleted.\n"), c->printers[index].name); break;
        case 'O': case 'N': r = h->print_offline(h->ctx, (unsigned)index, op == 'O'); if (!r) term_printf(t, op == 'O' ? _("%s is used offline.\n") : _("%s is used online.\n"), c->printers[index].name); break;
        default: r = -EINVAL;
        }
    }
    free(c);
    return r;
}

/* ================= STARTUP ================= */
static int cmd_startup(struct terminal *t, int n, char **a)
{
    const struct term_system_host *h = host_of(t);
    if (!h || !h->startup_list) return unavailable(t, "STARTUP");
    int list = n == 1 || (n == 2 && same(a[1], "LIST"));
    int enable = n >= 3 && same(a[1], "ENABLE"), disable = n >= 3 && same(a[1], "DISABLE");
    if (!list && !enable && !disable) return -EINVAL;
    struct term_startup *e = calloc(TERM_STARTUP_MAX, sizeof(*e)); if (!e) return -ENOMEM;
    int count = h->startup_list(h->ctx, e, TERM_STARTUP_MAX), r = 0;
    /* fx-sshchk: say what could not be read (an SSH session printed only
     * "startup: Broken pipe (error 32)"). */
    if (count < 0) { term_printf(t, _("The programs that start with CiukiOS could not be read: %s\n"), term_strerror(-count)); free(e); return 1; }
    if (list) {
        for (int i = 0; i < count; i++)
            term_printf(t, "%s %-24.24s %-18s %s\n", e[i].enabled ? "[x]" : "[ ]", e[i].name,
                        h->startup_source ? h->startup_source(h->ctx, e[i].source) : "", e[i].command);
        if (!count) term_write(t, _("No program starts with CiukiOS.\n"));
    } else {
        char name[TERM_STARTUP_NAME] = "";
        for (int i = 2; i < n; i++) { if (i > 2) strncat(name, " ", sizeof(name) - strlen(name) - 1); strncat(name, a[i], sizeof(name) - strlen(name) - 1); }
        int found = 0;
        for (int i = 0; i < count && !r; i++) {
            if (!same(e[i].name, name)) continue;
            found = 1;
            audit(t, "startup %s name=%s source=%u", enable ? "enable" : "disable", e[i].name, e[i].source);   /* l10n-ignore */
            r = h->startup_enable(h->ctx, &e[i], enable);
        }
        if (!found) { term_printf(t, _("No startup program is named %s.\n"), name); r = 1; }
        else if (!r) term_printf(t, enable ? _("%s will start with CiukiOS.\n") : _("%s will not start with CiukiOS.\n"), name);
    }
    free(e);
    return r;
}

/* ================= machine setting files (DISPLAY3D, POWERCFG /BUTTON /LID) ================= */
/* The value of key in key=value lines, or def. */
static int setting_value(const char *text, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    for (const char *line = text; line && *line; ) {
        const char *end = strchr(line, '\n'); size_t len = end ? (size_t)(end - line) : strlen(line);
        if (len > kl && !strncasecmp(line, key, kl) && line[kl] == '=') {
            size_t v = len - kl - 1; if (v && line[kl + v] == '\r') v--;
            if (v >= cap) v = cap - 1;
            memcpy(out, line + kl + 1, v); out[v] = 0; return 1;
        }
        line = end ? end + 1 : NULL;
    }
    return 0;
}
/* fx-q3cpu round 6: shadow=auto|0|1, X.Org's Option "ShadowStatus" for the
 * Savage shadow status page (src/kernel/include/ciuki/system_settings.h):
 * auto is the default and, like the option left unset, is not written.
 * fx-i740 round 5: agp=auto|0|1 kept as read (auto, the kernel's default, was
 * rewritten as 0 before) and agp_rate=auto|1x, Intel's Force1XRate, not
 * written while auto.
 * fx-hlshell round 2: panel=expand|center (the flat-panel Center/Expand
 * choice of system_settings.h), not written while expand and kept as read
 * when another key changes (a rewrite dropped panel=center before). */
static int cmd_display3d(struct terminal *t, int n, char **a)
{
    const struct term_system_host *h = host_of(t);
    if (!h || !h->setting_read || !h->setting_write) return unavailable(t, "DISPLAY3D");
    static const char *const agps[] = {"auto", "0", "1"};   /* l10n-ignore */
    static const char *const shadows[] = {"auto", "0", "1"};   /* l10n-ignore */
    static const char *const rates[] = {"auto", "1x"};   /* l10n-ignore */
    static const char *const panels[] = {"expand", "center"};   /* l10n-ignore */
    char text[256] = "", overlap = '0', v[8];
    const char *agp = agps[0], *shadow = shadows[0], *rate = rates[0], *panel = panels[0];
    int r = h->setting_read(h->ctx, TERM_SETTING_DISPLAY3D, text, sizeof(text));
    if (r < 0 && r != -ENOENT) return r;
    if (setting_value(text, "agp", v, sizeof(v)))   /* l10n-ignore */
        for (unsigned i = 0; i < 3; i++) if (!strcmp(v, agps[i])) agp = agps[i];
    if (setting_value(text, "present_overlap", v, sizeof(v)) && (v[0] == '0' || v[0] == '1') && !v[1]) overlap = v[0];   /* l10n-ignore */
    if (setting_value(text, "shadow", v, sizeof(v)))   /* l10n-ignore */
        for (unsigned i = 0; i < 3; i++) if (!strcmp(v, shadows[i])) shadow = shadows[i];
    if (setting_value(text, "agp_rate", v, sizeof(v)))   /* l10n-ignore */
        for (unsigned i = 0; i < 2; i++) if (!strcmp(v, rates[i])) rate = rates[i];
    if (setting_value(text, "panel", v, sizeof(v)))   /* l10n-ignore */
        for (unsigned i = 0; i < 2; i++) if (!strcmp(v, panels[i])) panel = panels[i];
    char shown[128];
    if (n == 1) { term_printf(t, "agp=%s\npresent_overlap=%c\nshadow=%s\nagp_rate=%s\npanel=%s\n", agp, overlap, shadow, rate, panel); return 0; }   /* l10n-ignore */
    for (int i = 1; i < n; i++) {
        int known = 0;
        if (!strncasecmp(a[i], "agp=", 4))   /* l10n-ignore */
            for (unsigned k = 0; k < 3; k++) if (!strcasecmp(a[i] + 4, agps[k])) { agp = agps[k]; known = 1; }
        if (!strncasecmp(a[i], "present_overlap=", 16) && (a[i][16] == '0' || a[i][16] == '1') && !a[i][17]) { overlap = a[i][16]; known = 1; }   /* l10n-ignore */
        if (!strncasecmp(a[i], "shadow=", 7))   /* l10n-ignore */
            for (unsigned s3 = 0; s3 < 3; s3++) if (!strcasecmp(a[i] + 7, shadows[s3])) { shadow = shadows[s3]; known = 1; }
        if (!strncasecmp(a[i], "agp_rate=", 9))   /* l10n-ignore */
            for (unsigned k = 0; k < 2; k++) if (!strcasecmp(a[i] + 9, rates[k])) { rate = rates[k]; known = 1; }
        if (!strncasecmp(a[i], "panel=", 6))   /* l10n-ignore */
            for (unsigned k = 0; k < 2; k++) if (!strcasecmp(a[i] + 6, panels[k])) { panel = panels[k]; known = 1; }
        if (!known) return -EINVAL;
    }
    int written = strcmp(shadow, shadows[0]) != 0, forced = strcmp(rate, rates[0]) != 0, centred = strcmp(panel, panels[0]) != 0;
    char out[128]; int len = snprintf(out, sizeof(out), "agp=%s\npresent_overlap=%c\n%s%s%s%s%s%s%s%s%s", agp, overlap,   /* l10n-ignore */
                                     written ? "shadow=" : "", written ? shadow : "", written ? "\n" : "",   /* l10n-ignore */
                                     forced ? "agp_rate=" : "", forced ? rate : "", forced ? "\n" : "",   /* l10n-ignore */
                                     centred ? "panel=" : "", centred ? panel : "", centred ? "\n" : "");   /* l10n-ignore */
    snprintf(shown, sizeof(shown), "agp=%s\npresent_overlap=%c\nshadow=%s\nagp_rate=%s\npanel=%s\n", agp, overlap, shadow, rate, panel);   /* l10n-ignore */
    audit(t, "display3d agp=%s present_overlap=%c shadow=%s agp_rate=%s panel=%s", agp, overlap, shadow, rate, panel);   /* l10n-ignore */
    r = h->setting_write(h->ctx, TERM_SETTING_DISPLAY3D, out, (size_t)len);
    if (r) { term_printf(t, _("The 3D display settings could not be saved: %s\n"), term_strerror(-r)); return r; }
    term_printf(t, _("%sThe settings apply at the next start.\n"), shown);
    return 0;
}

/* fx-hangdiag2: WATCHDOG. watchdog.cfg (kernel system_settings.h): tco, nmi
 * and lapic = 0|1, a missing key keeps the default; written through the
 * SYSTEM setting service (administrators), read at the next start. */
static int cmd_watchdog(struct terminal *t, int n, char **a)
{
    const struct term_system_host *h = host_of(t);
    if (!h || !h->setting_read || !h->setting_write) return unavailable(t, "WATCHDOG");
    if (n == 3 && same(a[1], "/PROVOKE")) {
        unsigned kind = same(a[2], "SOFT") ? TERM_HANG_SOFT : same(a[2], "HARD") ? TERM_HANG_HARD : 0;
        if (!kind) return -EINVAL;
        if (!h->hang_provoke) return unavailable(t, "WATCHDOG /PROVOKE");   /* l10n-ignore: the command name, as typed */
        audit(t, "watchdog provoke %s", kind == TERM_HANG_SOFT ? "soft" : "hard");   /* l10n-ignore */
        term_write(t, _("Saving storage, then stopping the computer; the hardware watchdog restarts it.\n"));
        int r = h->hang_provoke(h->ctx, kind);
        if (r == -ENODEV) term_write(t, _("The hardware watchdog is not armed on this computer: nothing would restart it.\n"));
        return r ? r : -EIO;
    }
    static const char *const keys[] = {"tco", "nmi", "lapic"};   /* l10n-ignore */
    char text[256] = "", values[3] = {'d', 'd', 'd'}, v[8];   /* d: the key is absent (default) */
    int r = h->setting_read(h->ctx, TERM_SETTING_WATCHDOG, text, sizeof(text));
    if (r < 0 && r != -ENOENT) return r;
    for (unsigned k = 0; k < 3; k++)
        if (setting_value(text, keys[k], v, sizeof(v)) && (v[0] == '0' || v[0] == '1') && !v[1]) values[k] = v[0];
    if (n == 1) {
        for (unsigned k = 0; k < 3; k++)
            term_printf(t, "%s=%s\n", keys[k], values[k] == 'd' ? "default" : values[k] == '1' ? "1" : "0");   /* l10n-ignore */
        struct term_hang hang; memset(&hang, 0, sizeof(hang));
        if (!h->hang_report || h->hang_report(h->ctx, &hang)) { term_write(t, _("The hang detectors are not available.\n")); return 0; }
        term_printf(t, _("This start: hardware watchdog %s, NMI lockup detector %s, lockups %u, stalls %u.\n"),
                    hang.tco ? _("armed") : _("not armed"), hang.nmi ? _("active") : _("inactive"), hang.lockups, hang.stalls);
        hang.text[sizeof(hang.text) - 1] = 0;
        if (hang.valid) term_printf(t, _("Previous start: %s.\n"), hang.text);
        else term_write(t, _("Previous start: no record of how it ended.\n"));
        return 0;
    }
    for (int i = 1; i < n; i++) {
        int known = 0;
        for (unsigned k = 0; k < 3; k++) {
            size_t kl = strlen(keys[k]);
            if (strncasecmp(a[i], keys[k], kl) || a[i][kl] != '=') continue;
            const char *value = a[i] + kl + 1;
            if ((value[0] == '0' || value[0] == '1') && !value[1]) { values[k] = value[0]; known = 1; }
            else if (same(value, "DEFAULT")) { values[k] = 'd'; known = 1; }
        }
        if (!known) return -EINVAL;
    }
    char out[64]; size_t len = 0;
    for (unsigned k = 0; k < 3; k++)
        if (values[k] != 'd') len += (size_t)snprintf(out + len, sizeof(out) - len, "%s=%c\n", keys[k], values[k]);   /* l10n-ignore */
    audit(t, "watchdog tco=%c nmi=%c lapic=%c", values[0], values[1], values[2]);   /* l10n-ignore */
    r = h->setting_write(h->ctx, TERM_SETTING_WATCHDOG, out, len);
    if (r) { term_printf(t, _("The watchdog settings could not be saved: %s\n"), term_strerror(-r)); return r; }
    for (unsigned k = 0; k < 3; k++)
        term_printf(t, "%s=%s\n", keys[k], values[k] == 'd' ? "default" : values[k] == '1' ? "1" : "0");   /* l10n-ignore */
    term_write(t, _("The settings apply at the next start.\n"));
    return 0;
}

/* ================= CIUKI-ACCEL ================= */
/* fx-glacc (T23 upd12s: Quake III in software, the Savage's attempt marker
 * left by an earlier panic): the display driver's start attempts over SSH,
 * as Control Panel > Display shows them and requests them with its "Retry
 * after restart" button (apps/control/accel_retry.h).
 * STATUS: the device list's "2D accelerator" record (driver, PCI identity,
 * readiness, the engine's reason), then each DM8 key of the SETTINGS folder:
 * accel-<key>-<vvvv>-<dddd>.cfg, nonempty while an attempt has not ended, and
 * its Automatic Skip Driver record accel-<key>-<vvvv>-<dddd>-asd.cfg
 * (failures, exempt, boot and, since fx-glacc round 2, phase: 0 held,
 * 1 counted, 2 armed, 3 activated; src/kernel/drivers/video/attempt.c), the
 * display's only ASD count. Windows 98 ASD disables a device after two failed
 * attempts (Resource Kit, chapter 27).
 * RETRY (administrators): the retry request through the SYSTEM setting
 * service (call 99 ACCEL_RETRY, the text Control Panel writes); the kernel
 * clears that key's attempt files and record at the next start. */
#define ACCEL_LIMIT 2u
struct accel_key {
    char key[24];
    unsigned vendor, device, failures, exempt, boot;
    long marker;          /* bytes of the keyed marker, -1 when absent */
    int record;
    int phase;            /* the record's phase; a round-1 record (none) is armed */
};
static const char *const accel_phases[] = {"held", "counted", "armed", "activated"};   /* l10n-ignore: attempt.c */
static int accel_hex4(const char *s, unsigned *v)
{
    *v = 0;
    for (int i = 0; i < 4; i++) {
        int c = s[i] >= 'A' && s[i] <= 'F' ? s[i] + 32 : s[i];
        if (c >= '0' && c <= '9') *v = *v * 16 + (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') *v = *v * 16 + (unsigned)(c - 'a' + 10);
        else return -EINVAL;
    }
    return 0;
}
/* accel-<key>-<vvvv>-<dddd>.cfg (a keyed marker) or ...-asd.cfg (its record). */
static int accel_leaf(const char *name, char *key, size_t cap, unsigned *vendor, unsigned *device, int *record)
{
    size_t n = strlen(name);
    if (n < 18 || strncasecmp(name, "accel-", 6)) return 0;
    *record = !strcasecmp(name + n - 8, "-asd.cfg");
    if (!*record && strcasecmp(name + n - 4, ".cfg")) return 0;
    size_t end = n - (*record ? 8 : 4);
    if (end < 17 || name[end - 10] != '-' || name[end - 5] != '-' ||
        accel_hex4(name + end - 9, vendor) || accel_hex4(name + end - 4, device)) return 0;
    size_t length = end - 10 - 6;
    if (!length || length >= cap) return 0;
    for (size_t i = 0; i < length; i++) {
        char c = name[6 + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
        key[i] = c;
    }
    key[length] = 0;
    return 1;
}
static unsigned accel_number(const char *text, const char *field)
{
    const char *at = strstr(text, field);
    return at ? (unsigned)strtoul(at + strlen(field), NULL, 10) : 0;
}
static int accel_driver_valid(const char *id)
{
    if (!id[0]) return 0;
    for (const char *c = id; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-')) return 0;
    return 1;
}
static int accel_retry(struct terminal *t, const struct term_system_host *h, const struct term_accel *e, int bound)
{
    if (!bound || !accel_driver_valid(e->driver)) {
        term_write(t, _("No display driver with a PCI identity is bound: there is nothing to retry.\n"));
        return -ENODEV;
    }
    char text[48];
    int length = snprintf(text, sizeof(text), "driver=%s\npci=%04x:%04x\n", e->driver, e->vendor & 0xffffu, e->device & 0xffffu);   /* l10n-ignore */
    if (length <= 0 || (size_t)length >= sizeof(text)) return -EINVAL;
    audit(t, "ciuki-accel retry driver=%s pci=%04x:%04x", e->driver, e->vendor & 0xffffu, e->device & 0xffffu);   /* l10n-ignore */
    int r = h->setting_write(h->ctx, TERM_SETTING_ACCEL_RETRY, text, (size_t)length);
    if (r == -EPERM || r == -EACCES) { term_write(t, _("Only administrators can retry acceleration.\n")); return r; }
    if (r) { term_printf(t, _("The retry request could not be saved: %s\n"), term_strerror(-r)); return r; }
    term_printf(t, "retry=requested driver=%s pci=%04x:%04x\n", e->driver, e->vendor & 0xffffu, e->device & 0xffffu);   /* l10n-ignore: machine-readable record */
    term_write(t, _("The display driver's acceleration is tried again at the next start.\n"));
    return 0;
}
static int cmd_accel(struct terminal *t, int n, char **a)
{
    const struct term_system_host *h = host_of(t);
    if (!h || !h->accel_info || !h->accel_files || !h->setting_write) return unavailable(t, "CIUKI-ACCEL");
    int retry = n == 2 && same(a[1], "RETRY");
    if (n > 2 || (n == 2 && !retry && !same(a[1], "STATUS"))) return -EINVAL;
    struct term_accel e;
    memset(&e, 0, sizeof(e));
    int r = h->accel_info(h->ctx, &e);
    if (r && r != -ENOENT) {
        term_printf(t, _("The display driver record is not available: %s\n"), term_strerror(-r));
        return r;
    }
    int bound = !r && e.driver[0] && e.vendor;
    if (retry) return accel_retry(t, h, &e, bound);
    static const char *const states[] = {"ready", "absent", "quarantined"};   /* l10n-ignore: CIUKI_DEVICE_* */
    if (bound)
        term_printf(t, "driver=%s pci=%04x:%04x state=%s accelerated=%d reason=%s name=\"%s\"\n",   /* l10n-ignore */
                    e.driver, e.vendor & 0xffffu, e.device & 0xffffu, e.state < 3 ? states[e.state] : "other",   /* l10n-ignore */
                    e.ready ? 1 : 0, e.reason[0] ? e.reason : "-", e.name);
    else term_write(t, "driver=none\n");   /* l10n-ignore */
    struct term_accel_file *files = calloc(TERM_ACCEL_FILES, sizeof(*files));
    struct accel_key *keys = calloc(TERM_ACCEL_FILES, sizeof(*keys));
    if (!files || !keys) { free(files); free(keys); return -ENOMEM; }
    int count = h->accel_files(h->ctx, files, TERM_ACCEL_FILES);
    if (count < 0) {
        term_printf(t, _("The display attempt files could not be read: %s\n"), term_strerror(-count));
        free(files); free(keys); return count;
    }
    unsigned used = 0;
    int legacy = 0;
    for (int i = 0; i < count && i < (int)TERM_ACCEL_FILES; i++) {
        const struct term_accel_file *f = &files[i];
        if (!strcasecmp(f->name, "accel.cfg")) { legacy = f->size > 0; continue; }   /* l10n-ignore: the shared legacy marker */
        char key[24]; unsigned vendor, device; int record;
        if (!accel_leaf(f->name, key, sizeof(key), &vendor, &device, &record)) continue;
        unsigned k = 0;
        while (k < used && (strcmp(keys[k].key, key) || keys[k].vendor != vendor || keys[k].device != device)) k++;
        if (k == used) {
            memset(&keys[used], 0, sizeof(keys[used]));
            snprintf(keys[used].key, sizeof(keys[used].key), "%s", key);
            keys[used].vendor = vendor; keys[used].device = device; keys[used].marker = -1; used++;
        }
        if (record) {
            keys[k].record = f->size > 0;
            keys[k].failures = accel_number(f->text, "failures=");   /* l10n-ignore */
            keys[k].exempt = accel_number(f->text, "exempt=");       /* l10n-ignore */
            keys[k].boot = accel_number(f->text, "boot=");           /* l10n-ignore */
            keys[k].phase = strstr(f->text, "phase=") ? (int)accel_number(f->text, "phase=") : 2;   /* l10n-ignore */
            if (keys[k].phase < 0 || keys[k].phase > 3) keys[k].phase = 2;
        } else keys[k].marker = f->size;
    }
    for (unsigned k = 0; k < used; k++) {
        const struct accel_key *x = &keys[k];
        if (x->marker <= 0 && !x->record) continue;
        int this_driver = bound && !strcmp(x->key, e.driver) && x->vendor == (e.vendor & 0xffffu) && x->device == (e.device & 0xffffu);
        /* No marker: rearming (a cut stopped the re-arm; the next start ends it
         * without a count), rearmed (the next attempt has not ended yet),
         * activated (an attempt ended since: the next clean start ends the run). */
        const char *state = x->marker > 0 ? (x->failures >= ACCEL_LIMIT ? "disabled" : this_driver && !e.ready ? "retained" : "open") :   /* l10n-ignore */
                            !x->record ? "clear" : x->phase == 1 ? "rearming" : x->phase == 3 ? "activated" : "rearmed";   /* l10n-ignore */
        term_printf(t, "attempt key=%s pci=%04x:%04x marker=%s failures=%u limit=%u exempt=%u boot=%u phase=%s state=%s\n",   /* l10n-ignore */
                    x->key, x->vendor, x->device, x->marker > 0 ? "nonempty" : x->marker == 0 ? "empty" : "absent",   /* l10n-ignore */
                    x->failures, ACCEL_LIMIT, x->exempt, x->boot, x->record ? accel_phases[x->phase] : "-", state);
    }
    if (legacy) term_write(t, "attempt file=accel.cfg marker=nonempty\n");   /* l10n-ignore */
    free(files); free(keys);
    if (bound && !strcmp(e.reason, "attempt_retained"))   /* l10n-ignore: DISPLAY_ATTEMPT_RETAINED */
        term_write(t, _("Hardware acceleration is off: an earlier start of this display driver did not finish.\n"
                        "CIUKI-ACCEL RETRY (administrators) tries it again at the next start.\n"));
    else if (bound && e.ready) term_write(t, _("Hardware acceleration is on.\n"));
    else if (bound) term_printf(t, _("Hardware acceleration is off (%s).\n"), e.reason[0] ? e.reason : "-");
    else term_write(t, _("No accelerated display driver is bound.\n"));
    return 0;
}

/* ================= BOOTCFG ================= */
static const char *const class_keys[TERM_BOOT_CLASSES] = {"DISPLAY", "SOUND", "NETWORK", "USB", "PORTS", "POWER", "STARTUP"};   /* l10n-ignore */
static int on_off(const char *s, int *v) { if (same(s, "ON")) { *v = 1; return 0; } if (same(s, "OFF")) { *v = 0; return 0; } return -EINVAL; }
static int cmd_bootcfg(struct terminal *t, int n, char **a)
{
    const struct term_system_host *h = host_of(t);
    if (!h || !h->boot_get || !h->boot_set) return unavailable(t, "BOOTCFG");
    struct term_boot old, edit; memset(&old, 0, sizeof(old));
    int r = h->boot_get(h->ctx, &old);
    if (r) return r;
    edit = old;
    int query = n == 1 || (n == 2 && (same(a[1], "/QUERY") || same(a[1], "QUERY")));   /* bootcfg query */
    for (int i = 1; !query && i < n && !r; i++) {
        if (same(a[i], "/STARTUP") && i + 1 < n) {
            const char *m = a[++i];
            if (same(m, "NORMAL")) edit.mode = 0;
            else if (same(m, "DIAGNOSTIC")) edit.mode = 1;
            else if (same(m, "SELECTIVE")) {
                edit.mode = 2;
                while (i + 1 < n && (a[i + 1][0] == '+' || a[i + 1][0] == '-')) {
                    const char *c = a[++i]; int found = 0;
                    for (unsigned k = 0; k < TERM_BOOT_CLASSES; k++) if (same(c + 1, class_keys[k])) { found = 1; if (c[0] == '+') edit.enabled |= (uint8_t)(1u << k); else edit.enabled &= (uint8_t)~(1u << k); }
                    if (!found) { term_printf(t, _("Unknown class %s.\n"), c + 1); r = -EINVAL; }
                }
            } else r = -EINVAL;
        }
        else if (same(a[i], "/MENU") && i + 1 < n) r = on_off(a[++i], &edit.menu);
        else if (same(a[i], "/SERIAL") && i + 1 < n) r = on_off(a[++i], &edit.serial);
        else if (same(a[i], "/SCAN") && i + 1 < n) { const char *v = a[++i]; edit.autoscan = same(v, "OFF") ? 0 : same(v, "ASK") ? 1 : same(v, "ON") ? 2 : -1; if (edit.autoscan < 0) r = -EINVAL; }
        else r = -EINVAL;
    }
    if (r) return r;
    if (!query) {
        if (edit.mode != old.mode || edit.enabled != old.enabled) {
            if (!old.status) { term_write(t, _("Selective and Diagnostic startup need the boot status record (reinstall from the Setup CD).\n")); return -ENODEV; }
        }
        audit(t, "bootcfg mode=%d enabled=0x%02x menu=%d scan=%d serial=%d", edit.mode, edit.enabled, edit.menu, edit.autoscan, edit.serial);   /* l10n-ignore */
        r = h->boot_set(h->ctx, &old, &edit);
        if (r) { term_printf(t, _("The settings could not be saved: %s.\n"), term_strerror(-r)); return r; }
        term_write(t, _("You must restart your computer before the new settings will take effect.\n"));
    }
    const struct term_boot *s = query ? &old : &edit;
    term_printf(t, _("Startup selection: %s\n"), s->mode == 0 ? _("Normal startup") : s->mode == 1 ? _("Diagnostic startup") : _("Selective startup"));
    if (s->mode == 2)
        for (unsigned k = 0; k < TERM_BOOT_CLASSES; k++)
            term_printf(t, "  %s %-8s %s\n", s->enabled & (1u << k) ? "[x]" : "[ ]", class_keys[k], h->boot_class ? h->boot_class(h->ctx, k) : "");
    term_printf(t, _("Startup menu:            %s\nScanDisk after an improper shutdown: %s\nSerial-port boot log:    %s\n"),
                s->menu ? _("On") : _("Off"), s->autoscan == 2 ? _("On") : s->autoscan == 1 ? _("Ask") : _("Off"), s->serial ? _("On") : _("Off"));
    return 0;
}

/* ================= POWERCFG ================= */
static int scheme_named(const struct pp_config *c, const char *name)
{
    for (unsigned i = 0; i < c->count; i++) if (same(c->schemes[i].name, name)) return (int)i;
    char *end; long k = strtol(name, &end, 10);
    return !*end && k >= 1 && (unsigned long)k <= c->count ? (int)k - 1 : -1;
}
static void minutes(char *out, size_t cap, uint32_t seconds)
{
    if (!seconds) snprintf(out, cap, "%s", _("Never"));
    else snprintf(out, cap, _("After %u mins"), (unsigned)((seconds + 59) / 60));
}
static void scheme_print(struct terminal *t, const struct pp_config *c, int i)
{
    char v[6][32];
    const struct pp_scheme *s = &c->schemes[i];
    for (int src = 0; src < PP_SOURCES; src++) {
        minutes(v[src * 3 + 0], 32, s->timer[src][PP_MONITOR]);
        minutes(v[src * 3 + 1], 32, s->timer[src][PP_DISKS]);
        minutes(v[src * 3 + 2], 32, s->timer[src][PP_STANDBY]);
    }
    term_printf(t, _("Name                    %s\nNumerical ID            %d\nTurn off monitor (AC)   %s\nTurn off monitor (DC)   %s\n"
                     "Turn off hard disks (AC) %s\nTurn off hard disks (DC) %s\nSystem standby (AC)     %s\nSystem standby (DC)     %s\n"),
                s->name, i + 1, v[0], v[3], v[1], v[4], v[2], v[5]);
}
static int parse_minutes(const char *s, uint32_t *seconds)
{
    char *end; unsigned long m = strtoul(s, &end, 10);
    if (*end || !*s || m * 60 > PP_TIMER_MAX) return -EINVAL;
    *seconds = (uint32_t)(m * 60); return 0;
}
static int machine_power(struct terminal *t, const char *key, const char *value)
{
    const struct term_system_host *h = host_of(t);
    if (!h || !h->setting_read || !h->setting_write) return unavailable(t, "POWERCFG");
    /* fx-sshfix round 3: the shared reader/writer (settings.c); a power.cfg
     * without power_hibernate takes this administrator's value as well. */
    struct pp_machine m;
    int r = term_power_machine_load(t, &m);
    if (r) return r;
    if (same(key, "BUTTON")) {
        m.power_button = same(value, "SHUTDOWN") ? PP_BUTTON_SHUTDOWN : same(value, "STANDBY") ? PP_BUTTON_STANDBY : same(value, "HIBERNATE") ? PP_BUTTON_HIBERNATE : -1;
        if (m.power_button < 0) return -EINVAL;
    } else {
        m.lid = same(value, "NONE") ? PP_LID_NONE : same(value, "STANDBY") ? PP_LID_STANDBY : same(value, "SHUTDOWN") ? PP_LID_SHUTDOWN : same(value, "HIBERNATE") ? PP_LID_HIBERNATE : -1;
        if (m.lid < 0) return -EINVAL;
    }
    audit(t, "powercfg %s=%s", key, value);   /* l10n-ignore */
    r = term_power_machine_save(t, &m);
    if (!r) term_write(t, _("The power button settings are saved for every user.\n"));
    return r;
}
static int cmd_powercfg(struct terminal *t, int n, char **a)
{
    const struct term_system_host *h = host_of(t);
    if (n < 2) return -EINVAL;
    const char *op = a[1];
    if ((same(op, "/BUTTON") || same(op, "/LID")) && n == 3) return machine_power(t, op + 1, a[2]);
    struct pp_config *c = calloc(1, sizeof(*c)); if (!c) return -ENOMEM;
    int r = term_settings_power_load(t, c), change = 0;
    if (r) { free(c); return r; }
    int active = c->active >= 0 && (unsigned)c->active < c->count ? c->active : 0;
    if ((same(op, "/LIST") || same(op, "/L")) && n == 2) {
        term_write(t, _("Existing Power Schemes (* Active)\n-----------------------------------\n"));
        for (unsigned i = 0; i < c->count; i++) term_printf(t, "%s%s\n", (int)i == active ? "* " : "  ", c->schemes[i].name);
    } else if ((same(op, "/QUERY") || same(op, "/Q")) && n <= 3) {
        int i = n == 3 ? scheme_named(c, a[2]) : active;
        if (i < 0) { term_printf(t, _("The power scheme \"%s\" does not exist.\n"), a[2]); r = 1; }
        else { term_write(t, _("Field Description          Value\n-----------------          -----\n")); scheme_print(t, c, i); }
    } else if ((same(op, "/SETACTIVE") || same(op, "/S")) && n == 3) {
        int i = scheme_named(c, a[2]);
        if (i < 0) { term_printf(t, _("The power scheme \"%s\" does not exist.\n"), a[2]); r = 1; } else { c->active = i; change = 1; }
    } else if ((same(op, "/CREATE") || same(op, "/C")) && n == 3) {
        if (!pp_name_valid(c, a[2]) || pp_scheme_save_as(c, a[2], active) < 0) { term_printf(t, _("The power scheme \"%s\" could not be created.\n"), a[2]); r = 1; } else change = 1;
    } else if ((same(op, "/DELETE") || same(op, "/D")) && n == 3) {
        int i = scheme_named(c, a[2]);
        if (i < 0 || pp_scheme_delete(c, i)) { term_printf(t, _("The power scheme \"%s\" could not be deleted.\n"), a[2]); r = 1; } else change = 1;
    } else if ((same(op, "/CHANGE") || same(op, "/X")) && n >= 5) {
        int i = scheme_named(c, a[2]);
        if (i < 0) { term_printf(t, _("The power scheme \"%s\" does not exist.\n"), a[2]); r = 1; }
        for (int k = 3; !r && k + 1 < n; k += 2) {
            const char *key = a[k]; uint32_t seconds;
            if (parse_minutes(a[k + 1], &seconds)) { r = -EINVAL; break; }
            int src = strlen(key) > 3 && same(key + strlen(key) - 3, "-AC") ? PP_AC : strlen(key) > 3 && same(key + strlen(key) - 3, "-DC") ? PP_BATTERY : -1;
            int which = prefix(key, "/MONITOR-TIMEOUT") ? PP_MONITOR : prefix(key, "/DISK-TIMEOUT") ? PP_DISKS : prefix(key, "/STANDBY-TIMEOUT") ? PP_STANDBY : -1;
            if (src < 0 || which < 0) { r = -EINVAL; break; }
            c->schemes[i].timer[src][which] = seconds; change = 1;
        }
        if (!r && (n - 3) % 2) r = -EINVAL;
    } else if ((same(op, "/HIBERNATE") || same(op, "/H")) && n == 3) {
        /* fx-sshfix round 3 (lead decision 3): a setting of the computer
         * (Windows 98's Hibernate tab; powercfg /hibernate reserves or
         * removes the one hibernation file): power.cfg, administrators. */
        int v; r = on_off(a[2], &v);
        uint32_t caps = 0;
        if (!r && v && h->power_caps && !h->power_caps(h->ctx, &caps) && !(caps & 32u /* CIUKI_POWER_CAN_HIBERNATE */)) {
            term_write(t, _("Hibernation is not supported by this computer.\n")); r = 1;
        }
        if (!r) { audit(t, "powercfg %s %s", op, a[2]); r = term_power_hibernate_set(t, v); }   /* l10n-ignore */
    } else if ((same(op, "/BATTERYALARM") || same(op, "/B")) && n >= 3) {
        struct pp_alarm *al = same(a[2], "LOW") ? &c->low : same(a[2], "CRITICAL") ? &c->critical : NULL;
        if (!al) r = -EINVAL;
        for (int k = 3; !r && k + 1 < n; k += 2) {
            const char *key = a[k], *v = a[k + 1]; int b;
            if (same(key, "/ACTIVATE")) { r = on_off(v, &b); al->enabled = b; }
            else if (same(key, "/LEVEL")) { char *end; long l = strtol(v, &end, 10); if (*end || l < 0 || l > 100) r = -EINVAL; else al->level = (int)l; }
            else if (same(key, "/TEXT")) { r = on_off(v, &b); al->message = b; }
            else if (same(key, "/SOUND")) { r = on_off(v, &b); al->sound = b; }
            else if (same(key, "/ACTION")) { al->action = same(v, "NONE") ? PP_ACTION_NONE : same(v, "STANDBY") ? PP_ACTION_STANDBY : same(v, "HIBERNATE") ? PP_ACTION_HIBERNATE : same(v, "SHUTDOWN") ? PP_ACTION_SHUTDOWN : -1; if (al->action < 0) r = -EINVAL; }
            else r = -EINVAL;
        }
        if (!r && (n - 3) % 2) r = -EINVAL;
        if (!r && n == 3) term_printf(t, _("Alarm %s: %s, level %d%%, text %s, sound %s\n"), a[2], al->enabled ? _("On") : _("Off"), al->level, al->message ? _("On") : _("Off"), al->sound ? _("On") : _("Off"));
        if (!r && n > 3) { pp_alarm_fix(c); change = 1; }
    } else if ((same(op, "/GLOBALPOWERFLAG") || same(op, "/G")) && n == 5 && same(a[3], "/OPTION")) {
        int v; r = on_off(a[2], &v);
        if (!r) { if (same(a[4], "BATTERYICON")) c->show_meter = v; else if (same(a[4], "RESUMEPASSWORD")) c->password = v; else r = -EINVAL; }
        if (!r) change = 1;
    } else r = -EINVAL;
    if (!r && change) {
        audit(t, "powercfg %s", op);   /* l10n-ignore */
        r = term_settings_power_store(t, c);
        if (r == 1) { term_write(t, _("The power settings are saved and apply the next time you log on.\n")); r = 0; }
        else if (!r) term_write(t, _("The power settings have been changed.\n"));
    }
    free(c);
    return r;
}

/* ================= LOGOFF, SHUTDOWN /L /H, stand-by ================= */
/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): an administrator's
 * Stand by and Hibernate over SSH go to the system power manager (call 73
 * SYSTEM), as on Windows, where the system, not the interactive desktop,
 * owns a power transition: with a console session (this user or another,
 * locked or not) the kernel asks its desktop, which runs its own Stand by
 * sequence (programs are asked first, PBT_APMQUERYSUSPEND with lParam 0)
 * and resumes to the lock screen; with nobody logged on the kernel sleeps
 * itself. The command waits for the outcome: the computer sleeps meanwhile,
 * and the SSH connection may not survive it. Ctrl+C withdraws a request the
 * desktop has not taken yet. */
#define SYSTEM_SLEEP_WAIT_S 180
static int power_system(struct terminal *t, struct ciuki_power_system *r)
{ return t->host.power_system ? t->host.power_system(t->host.ctx, r) : -ENOSYS; }
static const char *console_text(uint32_t state)
{
    return state == CIUKI_SECURITY_CONSOLE_USER ? "unlocked" : state == CIUKI_SECURITY_CONSOLE_TRUSTED ? "locked" : "nobody";   /* l10n-ignore: audit */
}
static int system_sleep_outcome(struct terminal *t, int hibernate, const struct ciuki_power_system *r)
{
    audit(t, "system %s request=%u result=%d", hibernate ? "hibernate" : "standby", r->serial, r->result);   /* l10n-ignore */
    switch (r->result) {
    case 0:
        term_write(t, hibernate ? _("The computer has resumed from hibernation.\n") : _("The computer has resumed from stand by.\n"));
        return 0;
    case -ECANCELED:
        term_write(t, hibernate ? _("A program on the console desktop refused hibernation (it may have unsaved work).\n") :
                   _("A program on the console desktop refused stand by (it may have unsaved work).\n"));
        return 1;
    case -EBUSY:
        term_write(t, _("The console desktop is busy (a stand-by, log-off or shut-down is in progress). Try again later.\n"));
        return 1;
    case -ENOTSUP:
        term_write(t, hibernate ? _("Hibernation is not supported by this computer.\n") : _("Stand by is not supported by this computer.\n"));
        return 1;
    case -ETIMEDOUT:
        term_write(t, _("The console desktop did not answer the request.\n"));
        return 1;
    case -EPIPE:
        term_write(t, _("The console desktop ended before the computer could sleep.\n"));
        return 1;
    default:
        term_printf(t, hibernate ? _("Hibernation failed: %s (error %d).\n") : _("Stand by failed: %s (error %d).\n"), term_strerror(-r->result), -r->result);
        return 1;
    }
}
/* -EPERM, -EINVAL or -ENOSYS: not an administrator, or a kernel without the
 * request: the caller takes the same-user console path.
 * fx-sshfix round 3: `force` (SHUTDOWN /F) asks for CIUKI_POWER_SYSTEM_FORCE:
 * the console desktop does not ask its programs (Windows shutdown /f
 * "Forces running applications to close without warning users"; the
 * forced suspend sends PBT_APMSUSPEND only). */
static int system_sleep(struct terminal *t, int action, int force)
{
    int hibernate = action == TERM_POWER_HIBERNATE;   /* "Enable hibernation": checked by term_power_extra */
    struct ciuki_power_system r; memset(&r, 0, sizeof(r));
    r.op = CIUKI_POWER_SYSTEM_REQUEST; r.action = hibernate ? CIUKI_POWER_HIBERNATE : CIUKI_POWER_STANDBY;
    r.flags = force ? CIUKI_POWER_SYSTEM_FORCE : 0;
    int e = power_system(t, &r);
    if (e == -EPERM || e == -EINVAL || e == -ENOSYS) return e;
    if (e) {
        audit(t, "system %s refused error=%d", hibernate ? "hibernate" : "standby", e);   /* l10n-ignore */
        if (e == -ENOTSUP) {
            term_write(t, hibernate ? _("Hibernation is not supported by this computer.\n") : _("Stand by is not supported by this computer.\n"));
            return 1;
        }
        if (e == -EBUSY) {
            term_write(t, _("The computer is busy: another stand-by or shut-down is running, or the console session is starting or ending. Try again later.\n"));
            return 1;
        }
        return e;
    }
    audit(t, "system %s request=%u route=%s console=%s session=%u uid=%u%s", hibernate ? "hibernate" : "standby", r.serial,   /* l10n-ignore */
          r.route == CIUKI_POWER_SYSTEM_DIRECT ? "kernel" : "desktop", console_text(r.console_state), r.console_session, r.console_uid,
          force ? " forced" : "");   /* l10n-ignore */
    if (r.state == CIUKI_POWER_SYSTEM_ENDED) return system_sleep_outcome(t, hibernate, &r);
    if (force)
        term_write(t, r.console_state == CIUKI_SECURITY_CONSOLE_USER ?
                   (hibernate ? _("The console desktop prepares the computer to hibernate without asking its programs (/F).\n") :
                                _("The console desktop prepares the computer to stand by without asking its programs (/F).\n")) :
                   (hibernate ? _("The console is locked: its desktop prepares the computer to hibernate without asking its programs (/F).\n") :
                                _("The console is locked: its desktop prepares the computer to stand by without asking its programs (/F).\n")));
    else term_write(t, r.console_state == CIUKI_SECURITY_CONSOLE_USER ?
               (hibernate ? _("The console desktop prepares the computer to hibernate; its programs are asked first.\n") :
                            _("The console desktop prepares the computer to stand by; its programs are asked first.\n")) :
               (hibernate ? _("The console is locked: its desktop prepares the computer to hibernate; its programs are asked first.\n") :
                            _("The console is locked: its desktop prepares the computer to stand by; its programs are asked first.\n")));
    time_t start = t->host.now ? t->host.now(t->host.ctx) : time(NULL);
    for (;;) {
        if (t->host.pump) t->host.pump(t->host.ctx);
        if (t->interrupted || t->quit) {
            struct ciuki_power_system c; memset(&c, 0, sizeof(c));
            c.op = CIUKI_POWER_SYSTEM_CANCEL; c.serial = r.serial;
            int ce = power_system(t, &c);
            if (!ce && c.state == CIUKI_POWER_SYSTEM_ENDED && c.result == -ECANCELED) {
                term_write(t, _("The request was withdrawn.\n"));
                audit(t, "system %s request=%u withdrawn", hibernate ? "hibernate" : "standby", r.serial);   /* l10n-ignore */
                return -EINTR;
            }
            if (ce == -EALREADY) {   /* it ended first: its outcome */
                memset(&c, 0, sizeof(c)); c.op = CIUKI_POWER_SYSTEM_STATUS; c.serial = r.serial;
                if (!power_system(t, &c) && c.state == CIUKI_POWER_SYSTEM_ENDED) return system_sleep_outcome(t, hibernate, &c);
            }
            term_write(t, _("The console desktop is already preparing the computer: the request continues.\n"));
            return -EINTR;
        }
        struct ciuki_power_system q; memset(&q, 0, sizeof(q));
        q.op = CIUKI_POWER_SYSTEM_STATUS; q.serial = r.serial;
        e = power_system(t, &q);
        if (e) { audit(t, "system request=%u status error=%d", r.serial, e); return e; }   /* l10n-ignore */
        if (q.state == CIUKI_POWER_SYSTEM_ENDED) return system_sleep_outcome(t, hibernate, &q);
        time_t now = t->host.now ? t->host.now(t->host.ctx) : time(NULL);
        if (now - start >= SYSTEM_SLEEP_WAIT_S) {
            term_write(t, _("The console desktop has not finished yet; the request continues.\n"));
            return 1;
        }
        struct timespec pause = {.tv_sec = 0, .tv_nsec = 100000000}; nanosleep(&pause, NULL);
    }
}
int term_power_extra(struct terminal *t, int action)
{
    /* fx-sshfix round 3: SHUTDOWN /F with /H or /STANDBY. */
    int force = (action & TERM_POWER_FORCE) && (action & ~TERM_POWER_FORCE) >= TERM_POWER_STANDBY;
    action &= ~TERM_POWER_FORCE;
    /* The Terminal window runs in the console session: its "current user's
     * session" is the desktop's (Windows shutdown /l in a console window). */
    if (action == TERM_POWER_LOGOFF_SELF && !t->console) action = TERM_POWER_LOGOFF_CONSOLE;
    if (action == TERM_POWER_LOGOFF_SELF) {
        audit(t, "logoff session");   /* l10n-ignore */
        if (t->capture) return -EPERM;
        t->quit = 1;
        if (t->host.quit) t->host.quit(t->host.ctx);
        return 0;
    }
    if (action == TERM_POWER_HIBERNATE && !term_power_hibernate_enabled(t)) {
        /* Windows shutdown /h: "if hibernation is enabled" - the computer's
         * setting (power.cfg, fx-sshfix round 3; POWERCFG /HIBERNATE), checked
         * here for every route: the system request, the same-user bridge
         * (the console desktop trusts the requester's check) and the kernel's
         * own path with nobody logged on. */
        term_write(t, _("Hibernation is not enabled on this computer. An administrator enables it with POWERCFG /HIBERNATE ON.\n"));
        audit(t, "refused hibernate: hibernation is disabled on this computer");   /* l10n-ignore */
        return 1;
    }
    if (action == TERM_POWER_STANDBY || action == TERM_POWER_HIBERNATE) {
        /* fx-sshfix round 2: an administrator's request works in every
         * console state; anyone else keeps the same-user console path. */
        int r = system_sleep(t, action, force);
        if (r != -EPERM && r != -EINVAL && r != -ENOSYS) return r;
    }
    int r = term_console_power(t, (action == TERM_POWER_STANDBY ? TERM_CONSOLE_STANDBY : action == TERM_POWER_HIBERNATE ? TERM_CONSOLE_HIBERNATE : TERM_CONSOLE_LOGOFF) |
                                  (force ? TERM_CONSOLE_FORCE : 0));
    if (r != -ENOENT || action == TERM_POWER_LOGOFF_CONSOLE) return r;
    /* Nobody is logged on at the console: no program to ask, the kernel's own path (an administrator's right). */
    uint32_t caps = 0;
    const struct term_system_host *h = host_of(t);
    if (h && h->power_caps && !h->power_caps(h->ctx, &caps) &&
        !(caps & (action == TERM_POWER_STANDBY ? 16u /* CIUKI_POWER_CAN_STANDBY */ : 32u /* CAN_HIBERNATE */))) {
        term_write(t, action == TERM_POWER_STANDBY ? _("Stand by is not supported by this computer.\n") : _("Hibernation is not supported by this computer.\n"));
        return 1;
    }
    if (!t->host.power) return -ENOSYS;
    audit(t, "%s with nobody logged on", action == TERM_POWER_STANDBY ? "standby" : "hibernate");   /* l10n-ignore */
    return t->host.power(t->host.ctx, action == TERM_POWER_STANDBY ? 5u /* CIUKI_POWER_STANDBY */ : 11u /* CIUKI_POWER_HIBERNATE */);
}
static int cmd_logoff(struct terminal *t, int n, char **a)
{
    int console = 0;
    for (int i = 1; i < n; i++) {
        if (same(a[i], "/V")) continue;
        if (same(a[i], "CONSOLE")) console = 1; else return -EINVAL;
    }
    return term_power_extra(t, console ? TERM_POWER_LOGOFF_CONSOLE : TERM_POWER_LOGOFF_SELF);
}

int term_admin_system(struct terminal *t, int n, char **a, int *result)
{
    const char *c = a[0];
    if (same(c, "XCOPY")) *result = cmd_xcopy(t, n, a);
    else if (same(c, "CLEANMGR")) *result = cmd_cleanmgr(t, n, a);
    else if (same(c, "PRINTERS")) *result = cmd_printers(t, n, a);
    else if (same(c, "STARTUP")) *result = cmd_startup(t, n, a);
    else if (same(c, "DISPLAY3D")) *result = cmd_display3d(t, n, a);
    else if (same(c, "WATCHDOG")) *result = cmd_watchdog(t, n, a);   /* fx-hangdiag2 */
    else if (same(c, "CIUKI-ACCEL")) *result = cmd_accel(t, n, a);   /* fx-glacc */
    else if (same(c, "BOOTCFG")) *result = cmd_bootcfg(t, n, a);
    else if (same(c, "POWERCFG")) *result = cmd_powercfg(t, n, a);
    else if (same(c, "LOGOFF")) *result = cmd_logoff(t, n, a);
    else return 0;
    (void)ctx_of;
    return 1;
}
