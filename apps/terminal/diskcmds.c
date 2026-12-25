/* fx-sshdisk: CHKDSK, DEFRAG and FSUTIL VOLUME DISKFREE of the native
 * command interpreter (Terminal window and SSH), on the existing services:
 * the ScanDisk engine (system call 99 SCANDISK: the check, the offline
 * repair of a data volume not in use, the boot-time repair of C: or of a
 * volume in use) and Disk Defragmenter (MEDIA_DEFRAG_ANALYZE/STEP).
 * References (docs/validation/fx-sshdisk.md): Windows XP CHKDSK, DEFRAG and
 * FSUTIL command-line reference (Microsoft Learn), Windows 98 Resource Kit
 * ch. 10 "Command-Line Switches for Disk Utilities" and Table 10.7.
 * SPDX-License-Identifier: MIT */
#include "diskcmds.h"
#include "l10n.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const struct term_disk_ops *ops_now;
void term_disk_set_ops(const struct term_disk_ops *o) { ops_now = o; }
const struct term_disk_ops *term_disk_ops(void) { return ops_now ? ops_now : &term_disk_native_ops; }

void term_group(uint64_t value, char *out, size_t cap)
{
    /* TRANSLATORS: thousands separator of numbers in command output (1,234,567). */
    const char *sep = C_("number grouping", ",");
    char digits[24]; int n = snprintf(digits, sizeof(digits), "%llu", (unsigned long long)value);
    size_t at = 0, sl = strlen(sep);
    for (int i = 0; i < n && at + 1 < cap; i++) {
        out[at++] = digits[i];
        int left = n - i - 1;
        if (left > 0 && left % 3 == 0) for (size_t k = 0; k < sl && at + 1 < cap; k++) out[at++] = sep[k];
    }
    out[at < cap ? at : cap - 1] = 0;
}
void term_size(uint64_t bytes, char *out, size_t cap)
{
    /* DiskPart's column: the largest unit that keeps at least two digits. */
    static const char *const unit[] = { "B", "KB", "MB", "GB", "TB" };
    unsigned u = 0; uint64_t v = bytes;
    while (u < 4 && v >= 10240u) { v /= 1024u; u++; }
    if (u == 0 && v >= 1024u) { v /= 1024u; u = 1; }
    snprintf(out, cap, "%llu %s", (unsigned long long)v, unit[u]);
}
static int drive_arg(const char *s, unsigned *drive)
{
    if (strlen(s) != 2 || s[1] != ':' || !isalpha((unsigned char)s[0])) return 0;
    *drive = (unsigned)(toupper((unsigned char)s[0]) - 'A'); return 1;
}
static unsigned current_drive(const struct terminal *t)
{
    return !strncmp(t->cwd, "/mnt/", 5) && isalpha((unsigned char)t->cwd[5]) ? (unsigned)(toupper((unsigned char)t->cwd[5]) - 'A') : 2;
}
static int is_help(const char *s) { return !strcmp(s, "/?") || !strcmp(s, "-?"); }
int term_disk_free(struct terminal *t, const char *path, uint64_t *free_bytes)
{
    (void)t;
    unsigned drive = !strncmp(path, "/mnt/", 5) && isalpha((unsigned char)path[5]) &&
        (!path[6] || path[6] == '/') ? (unsigned)(toupper((unsigned char)path[5]) - 'A') : path[0] == '/' ? 2u : 26u;
    if (drive >= 26) return -EINVAL;
    const struct term_disk_ops *o = term_disk_ops();
    uint64_t total; uint32_t cb; int counting;
    if (o->space) return o->space(drive, &total, free_bytes, &cb, &counting);
    if (t->host.space) return t->host.space(t->host.ctx, drive, &total, free_bytes);
    return -ENOSYS;
}
uint32_t term_disk_serial(unsigned drive)
{
    const struct term_disk_ops *o = term_disk_ops(); uint32_t serial = 0;
    return o->serial && !o->serial(drive, &serial) ? serial : 0;
}
static void serial_line(struct terminal *t, unsigned drive)
{
    uint32_t serial = term_disk_serial(drive);
    if (serial) term_printf(t, _(" Volume Serial Number is %04X-%04X\n"), (unsigned)(serial >> 16), (unsigned)(serial & 0xffffu));
}

/* ---- CHKDSK ------------------------------------------------------------ */
static const char chkdsk_help[] = N_(
"Checks a disk and displays a status report.\n\n"
"CHKDSK [drive:] [/F] [/R]\n\n"
"  drive:  The drive to check (default: the current drive).\n"
"  /F      Fixes errors on the disk. A data drive that is not in use is\n"
"          taken offline and repaired now; C: or a drive in use is checked\n"
"          the next time CiukiOS starts.\n"
"  /R      Locates bad sectors and recovers readable information (implies /F).\n"
"  /X      Same as /F (the drive is taken offline first).\n\n"
"Without /F, CHKDSK only reports problems (read-only check). SCANDISK is the\n"
"Windows 98 name of the same check.\n");
static void kb_line(struct terminal *t, const char *format, uint64_t bytes, uint64_t count, int with_count)
{
    char a[32], b[32]; term_group((bytes + 1023u) / 1024u, a, sizeof(a)); term_group(count, b, sizeof(b));
    if (with_count) term_printf(t, format, a, b); else term_printf(t, format, a);
}
static void chkdsk_details(struct terminal *t, const struct ciuki_scandisk *r, int fixed)
{
    if (r->lost_chains) {
        term_printf(t, _("%u lost allocation units found in %u chains.\n"), r->lost_clusters, r->lost_chains);
        if (fixed && r->salvaged_files) term_printf(t, _("%u recovered files saved in \\%s.\n"), r->salvaged_files, r->found);
        else if (fixed) term_write(t, _("The lost allocation units were freed.\n"));
    }
    if (r->crosslinked_files) term_printf(t, _("%u cross-linked files; %u copied.\n"), r->crosslinked_files, r->crosslinks_fixed);
    if (r->invalid_chains) term_printf(t, _("%u invalid allocation chains %s.\n"), r->invalid_chains, fixed ? _("ended") : _("found"));
    if (r->size_mismatches) term_printf(t, _("%u file sizes %s.\n"), r->size_mismatches, fixed ? _("corrected") : _("are wrong"));
    if (r->invalid_entries) term_printf(t, _("%u invalid directory entries %s.\n"), r->invalid_entries, fixed ? _("corrected") : _("found"));
    if (r->fat_mismatches) term_printf(t, _("The copies of the file allocation table differ in %u sectors.\n"), r->fat_mismatches);
    if (r->bad_sectors) term_printf(t, _("%u bad sectors found; %u free units marked bad, %u units moved.\n"), r->bad_sectors, r->bad_marked, r->relocated);
    if (r->first_problem[0]) term_printf(t, _("First damaged entry: %s\n"), r->first_problem);
}
static int chkdsk(struct terminal *t, int n, char **a)
{
    unsigned drive = current_drive(t), have = 0; uint32_t flags = 0;
    for (int i = 1; i < n; i++) {
        unsigned d;
        if (is_help(a[i])) { term_write(t, _(chkdsk_help)); return 0; }
        if (drive_arg(a[i], &d) && !have) { drive = d; have = 1; }
        else if (!strcasecmp(a[i], "/F") || !strcasecmp(a[i], "/X")) flags |= CIUKI_SCANDISK_FIX;
        else if (!strcasecmp(a[i], "/R")) flags |= CIUKI_SCANDISK_FIX | CIUKI_SCANDISK_THOROUGH;
        else if (!strcasecmp(a[i], "/V")) continue;
        else { term_printf(t, _("Invalid parameter - %s\n"), a[i]); return -EINVAL; }
    }
    if (drive >= 26) return -EINVAL;
    const struct term_disk_ops *o = term_disk_ops();
    if (!o->scandisk) return -ENOSYS;
    struct ciuki_scandisk *r = calloc(1, sizeof(*r));
    if (!r) return -ENOMEM;
    if (flags & CIUKI_SCANDISK_THOROUGH) term_write(t, _("CHKDSK is verifying files, folders and every sector (/R). This can take a long time...\n"));
    else term_write(t, _("CHKDSK is verifying files and folders...\n"));
    if (t->host.pump) t->host.pump(t->host.ctx);
    int e = o->scandisk(drive, flags, r);
    if (e) {
        if (e == -ENOENT || e == -ENODEV) term_printf(t, _("Cannot open drive %c: for direct access (not a mounted FAT drive).\n"), 'A' + drive);
        else if (e == -EPERM || e == -EACCES) term_write(t, _("Access denied: CHKDSK /F needs an administrator.\n"));
        free(r); return e;
    }
    term_printf(t, _("The type of the file system is FAT%u.\n"), r->fat_type);
    serial_line(t, drive);
    term_write(t, _("File and folder verification is complete.\n"));
    int errors = !!(r->flags & CIUKI_SCANDISK_ERRORS), fixed = !!(r->flags & CIUKI_SCANDISK_FIXED);
    int status = 0;
    if (r->result) { term_printf(t, _("The check stopped: %s (error %d).\n"), term_strerror(r->result), -r->result); status = 3; }
    else if (!errors) term_write(t, _("CiukiOS has checked the file system and found no problems.\n"));
    else {
        chkdsk_details(t, r, fixed);
        if (fixed) { term_write(t, _("CiukiOS has made corrections to the file system.\n")); status = 1; }
        else if (r->flags & CIUKI_SCANDISK_SCHEDULED) {
            term_printf(t, drive == 2 ?
                _("Chkdsk cannot repair drive %c: while CiukiOS runs from it.\nThis volume will be checked and repaired the next time the system restarts.\nType REBOOT to restart now.\n") :
                _("Chkdsk cannot lock drive %c: because it is in use (open files or a current folder).\nThis volume will be checked and repaired the next time the system restarts.\nType REBOOT to restart now, or close the files and run CHKDSK /F again.\n"), 'A' + drive);
            status = 3;
        } else if (!(flags & CIUKI_SCANDISK_FIX)) {
            term_write(t, _("CiukiOS found problems with the file system.\nRun CHKDSK with the /F (fix) option to correct these.\n"));
            status = 3;
        } else { term_write(t, _("Some problems could not be corrected.\n")); status = 3; }
    }
    uint64_t cb = r->cluster_bytes, total = (uint64_t)r->clusters * cb;
    term_write(t, "\n");
    kb_line(t, _("%14s KB total disk space.\n"), total, 0, 0);
    kb_line(t, _("%14s KB in %s folders.\n"), (uint64_t)r->directory_clusters * cb, r->directories, 1);
    kb_line(t, _("%14s KB in %s files.\n"), (uint64_t)r->file_clusters * cb, r->files, 1);
    kb_line(t, _("%14s KB in bad sectors.\n"), (uint64_t)r->bad_clusters * cb, 0, 0);
    kb_line(t, _("%14s KB are available.\n"), (uint64_t)r->free_clusters * cb, 0, 0);
    char x[32];
    term_write(t, "\n");
    term_group(cb, x, sizeof(x)); term_printf(t, _("%14s bytes in each allocation unit.\n"), x);
    term_group(r->clusters, x, sizeof(x)); term_printf(t, _("%14s total allocation units on disk.\n"), x);
    term_group(r->free_clusters, x, sizeof(x)); term_printf(t, _("%14s allocation units available on disk.\n"), x);
    free(r);
    return status;
}

/* ---- DEFRAG ------------------------------------------------------------ */
static const char defrag_help[] = N_(
"Disk Defragmenter: locates and consolidates fragmented files on a drive.\n\n"
"DEFRAG drive: [-a] [-f] [-v]\n"
"DEFRAG drive: | /ALL [/F | /U | /Q] [/NOPROMPT] [/CONCISE | /DETAILED]\n\n"
"  -a         Analyze only: report the fragmentation, move nothing.\n"
"  -f         Defragment even when free space is low.\n"
"  -v, /DETAILED  Report every pass.\n"
"  /ALL       Every local fixed drive.\n"
"  /F, /U, /Q, /NOPROMPT, /CONCISE  Accepted for Windows 98 batch files.\n");
static void defrag_report(struct terminal *t, const struct ciuki_media_defrag *r, const char *title)
{
    uint64_t pct_free = r->clusters ? (uint64_t)r->free_clusters * 100u / r->clusters : 0;
    uint64_t pct_frag = r->files ? (uint64_t)r->fragmented * 100u / r->files : 0;
    char files[32], frag[32]; term_group(r->files, files, sizeof(files)); term_group(r->fragmented, frag, sizeof(frag));
    term_printf(t, "%s\n", title);
    term_printf(t, _("    %s files, %s fragmented (%llu%%), %llu%% free space\n"), files, frag,
                (unsigned long long)pct_frag, (unsigned long long)pct_free);
}
static int defrag_drive(struct terminal *t, unsigned drive, int analyze, int verbose)
{
    const struct term_disk_ops *o = term_disk_ops();
    if (!o->defrag) return -ENOSYS;
    uint32_t generation = 0;
    if (o->generation) { int g = o->generation(drive, &generation); if (g) return g; }
    struct ciuki_media_defrag *r = calloc(1, sizeof(*r));
    if (!r) return -ENOMEM;
    r->version = CIUKI_MEDIA_VERSION; r->size = sizeof(*r); r->drive = drive; r->generation = generation;
    term_printf(t, _("CiukiOS Disk Defragmenter, drive %c:\n"), 'A' + drive);
    int e = o->defrag(0, r);
    if (!e) defrag_report(t, r, _("Analysis report"));
    if (!e && analyze) {
        term_write(t, r->fragmented ? _("You should defragment this volume.\n") : _("You do not need to defragment this volume.\n"));
        free(r); return 0;
    }
    unsigned restarts = 0, last = 101, steps = 0;
    while (!e && !r->finished) {
        if (t->interrupted || t->quit) { e = -EINTR; break; }
        e = o->defrag(1, r);
        if (e == -EAGAIN && restarts++ < 16) { term_write(t, _("The drive changed; Disk Defragmenter starts again.\n")); e = o->defrag(0, r); continue; }
        unsigned percent = r->files ? (unsigned)((uint64_t)(r->ordinal < r->files ? r->ordinal : r->files) * 100u / r->files) : 100u;
        if (!e && (verbose || percent / 10 != last / 10)) {
            term_printf(t, _("Defragmenting: %u%% (%u files moved)\n"), percent, r->moved);
            last = percent;
        }
        if (t->host.pump && !(++steps % 8)) t->host.pump(t->host.ctx);
    }
    if (!e) { defrag_report(t, r, _("Defragmentation report")); term_write(t, _("Defragmentation is complete.\n")); }
    else if (e == -EINTR) term_write(t, _("Defragmentation was stopped. The files already moved are safe.\n"));
    free(r); return e;
}
static int defrag(struct terminal *t, int n, char **a)
{
    unsigned drive = 26; int analyze = 0, verbose = 0, all = 0;
    for (int i = 1; i < n; i++) {
        unsigned d;
        if (is_help(a[i])) { term_write(t, _(defrag_help)); return 0; }
        if (drive_arg(a[i], &d) && drive == 26) drive = d;
        else if (!strcasecmp(a[i], "-a")) analyze = 1;
        else if (!strcasecmp(a[i], "-v") || !strcasecmp(a[i], "/DETAILED")) verbose = 1;
        else if (!strcasecmp(a[i], "/ALL")) all = 1;
        else if (!strcasecmp(a[i], "-f") || !strcasecmp(a[i], "/F") || !strcasecmp(a[i], "/U") || !strcasecmp(a[i], "/Q") ||
                 !strcasecmp(a[i], "/NOPROMPT") || !strcasecmp(a[i], "/CONCISE")) continue;
        else { term_printf(t, _("Invalid parameter - %s\n"), a[i]); return -EINVAL; }
    }
    if (drive == 26 && !all) { term_write(t, _(defrag_help)); return -EINVAL; }
    if (!all) return defrag_drive(t, drive, analyze, verbose);
    const struct term_disk_ops *o = term_disk_ops(); int first = 0, done = 0;
    for (unsigned d = 2; d < 26; d++) {
        uint64_t total, free_bytes; uint32_t cb; int counting;
        if (!o->space || o->space(d, &total, &free_bytes, &cb, &counting)) continue;
        int e = defrag_drive(t, d, analyze, verbose); done++;
        if (e && !first) first = e;
        if (e == -EINTR) break;
    }
    return done ? first : -ENODEV;
}

/* ---- FSUTIL VOLUME DISKFREE -------------------------------------------- */
static int fsutil(struct terminal *t, int n, char **a)
{
    unsigned drive;
    if (n == 1 || is_help(a[1])) {
        term_write(t, _("FSUTIL VOLUME DISKFREE drive:   Free space of a volume.\nOther FSUTIL commands are not supported.\n")); return n == 1 ? -EINVAL : 0;
    }
    if (strcasecmp(a[1], "VOLUME")) { term_printf(t, _("Invalid parameter - %s\n"), a[1]); return -EINVAL; }
    if (n < 3 || is_help(a[2]) || strcasecmp(a[2], "DISKFREE")) {
        term_write(t, _("FSUTIL VOLUME DISKFREE drive:   Free space of a volume.\n")); return n < 3 || !is_help(a[2]) ? -EINVAL : 0;
    }
    if (n != 4 || !drive_arg(a[3], &drive)) { term_write(t, _("Usage: FSUTIL VOLUME DISKFREE drive:\n")); return -EINVAL; }
    const struct term_disk_ops *o = term_disk_ops();
    uint64_t total = 0, free_bytes = 0; uint32_t cb = 0; int counting = 0, e;
    if (o->space) e = o->space(drive, &total, &free_bytes, &cb, &counting);
    else e = t->host.space ? t->host.space(t->host.ctx, drive, &total, &free_bytes) : -ENOSYS;
    if (e) return e;
    term_printf(t, _("Total # of free bytes        : %llu\n"), (unsigned long long)free_bytes);
    term_printf(t, _("Total # of bytes             : %llu\n"), (unsigned long long)total);
    term_printf(t, _("Total # of avail free bytes  : %llu\n"), (unsigned long long)free_bytes);
    if (counting) term_write(t, _("(The free space is still being counted; the figure is an upper bound.)\n"));
    return 0;
}

int term_diskpart(struct terminal *, int, char **); /* diskpart.c */
static int imgmount(struct terminal *t,int n,char **a)
{
    if (n==2 && !strcmp(a[1],"/?")) {
        term_write(t,_("IMGMOUNT path.iso | /LIST | /EJECT drive:\n")); return 0;
    }
    const struct term_disk_ops *o=term_disk_ops();
    if (!o->image) return -ENOSYS;
    struct ciuki_media_image r={.version=CIUKI_MEDIA_IMAGE_VERSION,.size=sizeof(r)};
    int e=0;
    if (n==1 || (n==2 && !strcasecmp(a[1],"/LIST"))) {
        unsigned count=0;
        while (!(e=o->image(MEDIA_IMAGE_LIST,&r))) {
            term_printf(t,"%c:  %s  %s\n",'A'+r.drive,r.label,r.path);
            count++; if (++r.drive>=26) break;
        }
        if (e && e!=-ENOENT) return e;
        if (!count) term_write(t,_("No disc images are mounted.\n"));
        return 0;
    }
    if (n==3 && !strcasecmp(a[1],"/EJECT") && drive_arg(a[2],&r.drive)) {
        unsigned drive=r.drive;
        e=o->image(MEDIA_IMAGE_LIST,&r);
        if (!e && r.drive!=drive) e=-ENOENT;
        if (!e) e=o->image(MEDIA_SAFE_REMOVE,&r);
        if (!e) term_printf(t,_("Drive %c: ejected.\n"),'A'+drive);
    } else if (n==2 && strcasecmp(a[1],"/EJECT")) {
        char path[FM_PATH]; e=term_path(t,a[1],path);
        if (!e && (!path[0] || strlen(path)>=sizeof(r.path))) e=-ENAMETOOLONG;
        if (!e) { strcpy(r.path,path); e=o->image(MEDIA_IMAGE_MOUNT,&r); }
        if (!e) term_printf(t,_("Mounted as CD-ROM %c: (%s).\n"),'A'+r.drive,r.label);
    } else { term_write(t,_("IMGMOUNT path.iso | /LIST | /EJECT drive:\n")); return -EINVAL; }
    if (e==-EINVAL) term_write(t,_("The file is not a supported ISO 9660 disc image.\n"));
    else if (e==-EBUSY) term_write(t,_("The image or drive is in use. Close its files and try again.\n"));
    else if (e==-ENOSPC) term_write(t,_("No drive letter or image slot is available.\n"));
    return e;
}
int term_diskcmd(struct terminal *t, int n, char **a, int *result)
{
    if (!strcasecmp(a[0], "IMGMOUNT")) *result = imgmount(t,n,a);
    else if (!strcasecmp(a[0], "DISKPART")) *result = term_diskpart(t, n, a);
    else if (!strcasecmp(a[0], "CHKDSK")) *result = chkdsk(t, n, a);
    else if (!strcasecmp(a[0], "DEFRAG")) *result = defrag(t, n, a);
    else if (!strcasecmp(a[0], "FSUTIL")) *result = fsutil(t, n, a);
    else return 0;
    return 1;
}
