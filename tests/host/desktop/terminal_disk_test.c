/* SPDX-License-Identifier: MIT
 * fx-sshdisk: the disk commands of the native command interpreter (the same
 * code the Terminal window and the SSH console run): DISKPART (list, select,
 * detail, extend, shrink, resize, cancel, create, delete, format, assign,
 * script and redirected modes, interactive prompt), CHKDSK (report, /F
 * offline repair, scheduled repair, refusal), DEFRAG (-a, run, /ALL),
 * FSUTIL VOLUME DISKFREE, the DIR footer and VOL's serial number. The ops
 * boundary is faked at Disk Management's worker calls (dm_collect,
 * dm_execute, dm_execute_resize), the ScanDisk system call and /dev/media;
 * every request the commands make is checked. */
#include "../../../apps/terminal/diskcmds.h"
#include "fake_vfs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct terminal app;
static struct du_ui ui;
static uint32_t pixels[TERM_WIDTH * TERM_HEIGHT];
#define MB 2048u
/* Disk 0: 4 GB; C: 1 GB system FAT32 at 1 MB, 1 GB free, D: 1 GB FAT32 "DATA", 1 GB free. */
static struct { uint32_t c_start, c_sectors, d_start, d_sectors; uint32_t state; int32_t error; char letter_e; uint32_t e_start, e_sectors; int e_formatted; } disk;
static struct dm_request last; static unsigned executes, resizes, collects, statuses;
static int resize_busy_d;
static void region(struct dm_snapshot *s, struct dm_region r) { s->region[s->count++] = r; }
static int collect(struct dm_snapshot *s)
{
    collects++; memset(s, 0, sizeof(*s));
    s->disk[0].present = true; s->disk[0].id.sectors = 8388608u; memcpy(s->disk[0].id.model, "  A_B=C\001\n  \0HIDDEN_\002                    ", 40);
    strcpy(s->disk[0].id.serial, "SN1"); strcpy(s->disk[0].id.firmware, "1.0");
    struct dm_region used[3]; unsigned n = 0;
    used[n++] = (struct dm_region){.disk = 0, .number = 1, .filesystem = 32, .start = disk.c_start, .sectors = disk.c_sectors, .mounted = 1, .system = 1, .active = 1, .letter = 'C', .label = "CIUKIOS", .available = 500u << 20, .space_known = 1};
    used[n++] = (struct dm_region){.disk = 0, .number = 2, .filesystem = 32, .start = disk.d_start, .sectors = disk.d_sectors, .mounted = 1, .letter = 'D', .label = "DATA"};
    if (disk.e_sectors) used[n++] = (struct dm_region){.disk = 0, .number = 3, .filesystem = 32, .start = disk.e_start, .sectors = disk.e_sectors,
            .mounted = disk.e_formatted, .letter = disk.e_formatted ? 'E' : 0, .unformatted = !disk.e_formatted};
    for (unsigned i = 0; i < n; i++) for (unsigned k = i + 1; k < n; k++) if (used[k].start < used[i].start) { struct dm_region x = used[i]; used[i] = used[k]; used[k] = x; }
    uint32_t cursor = 2048;
    for (unsigned i = 0; i < n; i++) {
        if (used[i].start > cursor) region(s, (struct dm_region){.disk = 0, .start = cursor, .sectors = used[i].start - cursor, .free = 1});
        region(s, used[i]); cursor = used[i].start + used[i].sectors;
    }
    if (cursor < 8388608u) region(s, (struct dm_region){.disk = 0, .start = cursor, .sectors = 8388608u - cursor, .free = 1});
    s->resize_state[0] = disk.state; s->resize_error[0] = disk.error;
    return 0;
}
/* The partition after r (D: for C:, E: when it follows), or the disk end. */
static uint32_t next_start(const struct dm_region *r)
{
    uint32_t next = 8388608u;
    uint32_t starts[3] = {disk.c_start, disk.d_start, disk.e_sectors ? disk.e_start : 0};
    for (unsigned i = 0; i < 3; i++) if (starts[i] > r->start && starts[i] < next) next = starts[i];
    return next;
}
static int execute(const struct dm_request *q, char *letter, int *restart)
{
    executes++; last = *q; *letter = 0; *restart = 0;
    if (q->op == DM_CREATE) { assert(q->region.free && q->kind == PT_PRIMARY); disk.e_start = q->region.start; disk.e_sectors = q->sectors; disk.e_formatted = 0; return 0; }
    if (q->op == DM_FORMAT) { assert(q->region.start == disk.e_start && !strcmp(q->label, "GAMES") && q->flags == CIUKI_FORMAT_QUICK); disk.e_formatted = 1; *letter = 'E'; return 0; }
    if (q->op == DM_DELETE) { assert(q->region.start == disk.e_start); disk.e_sectors = 0; return 0; }
    return -EINVAL;
}
static int resize(const struct dm_request *q, struct dm_resize_answer *a, int *restart)
{
    resizes++; last = *q; memset(a, 0, sizeof(*a)); *restart = 0;
    const struct dm_region *r = &q->region;
    uint32_t next = next_start(r);
    a->valid = 1; a->min_sectors = 300 * MB; a->max_sectors = next - r->start; a->cluster_bytes = 4096; a->fat_type = 32;
    if (q->op == DM_RESIZE_QUERY) return 0;
    if (q->new_start == r->start && q->sectors == r->sectors) { disk.state = 0; return 0; }   /* CANCEL */
    if (r->system || (resize_busy_d && r->letter == 'D')) { *restart = 1; disk.state = CIUKI_RESIZE_SCHEDULED; return 0; }
    if (q->new_start + q->sectors > next || q->sectors < a->min_sectors) { strcpy(a->reason, "outside the limits"); return -EINVAL; }
    disk.d_start = q->new_start; disk.d_sectors = q->sectors; a->drive = 3; return 0;
}
static int resize_status(unsigned d, struct ciuki_disk_resize *r)
{
    statuses++; assert(d == 0 && r->action == CIUKI_RESIZE_STATUS);
    r->state = disk.state; r->result = disk.error;
    if (disk.state == CIUKI_RESIZE_SCHEDULED) { r->start = disk.c_start; r->sectors = disk.c_sectors; r->new_start = last.new_start; r->new_sectors = last.sectors; }
    return 0;
}
static uint32_t scan_flags[8]; static unsigned scans;
static int scandisk(unsigned drive, uint32_t flags, struct ciuki_scandisk *r)
{
    memset(r, 0, sizeof(*r)); r->version = CIUKI_SCANDISK_VERSION; r->size = sizeof(*r); r->drive = drive;
    if (scans < 8) scan_flags[scans] = flags; scans++;
    if (drive != 2 && drive != 3) return -ENOENT;
    r->flags = CIUKI_SCANDISK_RAN | (flags & CIUKI_SCANDISK_FIX); r->fat_type = 32; r->cluster_bytes = 4096; r->clusters = 262144;
    r->free_clusters = 131072; r->directories = 30; r->files = 1000; r->directory_clusters = 30; r->file_clusters = 120000;
    if (drive == 3) {   /* D: has a lost chain */
        r->lost_chains = 1; r->lost_clusters = 2; r->flags |= CIUKI_SCANDISK_ERRORS;
        if (flags & CIUKI_SCANDISK_FIX) { r->flags |= CIUKI_SCANDISK_FIXED; r->salvaged_files = 1; strcpy(r->found, "FOUND.000"); }
    } else if (flags & CIUKI_SCANDISK_FIX) {   /* C: errors with /F: scheduled */
        r->invalid_entries = 1; r->flags |= CIUKI_SCANDISK_ERRORS | CIUKI_SCANDISK_SCHEDULED;
    }
    return 0;
}
static unsigned defrag_calls, defrag_generation_seen;
static int defrag(int step, struct ciuki_media_defrag *r)
{
    defrag_calls++; assert(r->version == CIUKI_MEDIA_VERSION && r->size == sizeof(*r));
    if (r->drive != 3) return -ENOENT;
    defrag_generation_seen = r->generation;
    if (!step) { r->files = 10; r->fragmented = 3; r->clusters = 1000; r->free_clusters = 400; r->ordinal = 0; r->finished = 0; return 0; }
    r->ordinal += 2; if (r->ordinal >= 10) { r->ordinal = 10; r->finished = 1; r->fragmented = 0; r->moved = 3; }
    return 0;
}
static int generation(unsigned drive, uint32_t *g) { *g = 40 + drive; return 0; }
static int space(unsigned drive, uint64_t *total, uint64_t *free_bytes, uint32_t *cb, int *counting)
{
    if (drive != 2 && drive != 3) return -ENOENT;
    *total = 1073741824ull; *free_bytes = drive == 2 ? 524288000ull : 1234567ull; *cb = 4096; *counting = drive == 3;
    return 0;
}
static int serial(unsigned drive, uint32_t *s) { *s = drive == 2 ? 0x1234abcdu : 0; return 0; }
static int image_mounted,image_error;
static const char *image_expected="/Documents/disc image.iso";
static int image(uint32_t op,struct ciuki_media_image *r)
{
    if (image_error) return image_error;
    if (op==MEDIA_IMAGE_MOUNT) {
        assert(!strcmp(r->path,image_expected));
        if (image_mounted) return -EBUSY;
        image_mounted=1; r->drive=4; r->generation=99; strcpy(r->label,"FIXTURE"); return 0;
    }
    if (op==MEDIA_IMAGE_LIST) {
        if (!image_mounted || r->drive>4) return -ENOENT;
        r->drive=4; r->generation=99; strcpy(r->label,"FIXTURE"); strcpy(r->path,"C:/Documents/disc image.iso"); return 0;
    }
    assert(op==MEDIA_SAFE_REMOVE && r->drive==4 && r->generation==99 && image_mounted);
    image_mounted=0; return 0;
}
static const struct term_disk_ops fake_ops = {
    .collect = collect, .execute = execute, .resize = resize, .resize_status = resize_status, .administrator = 1,
    .scandisk = scandisk, .defrag = defrag, .generation = generation, .space = space, .serial = serial,
    .image = image,
};
const struct term_disk_ops term_disk_native_ops = { .administrator = 0 };

static int host_space(void *ctx, unsigned drive, uint64_t *total, uint64_t *free_bytes)
{ (void)ctx; if (drive >= 26) return -EINVAL; *total = 1000000; *free_bytes = 1234567; return 0; }
static int label_get(void *ctx, unsigned drive, char out[33]) { (void)ctx; strcpy(out, drive == 2 ? "CIUKIOS" : ""); return 0; }
static char *pending_keys; static unsigned pumps;
static void pump(void *ctx)
{
    (void)ctx; pumps++;
    if (app.foreground == TERM_FOREGROUND_CHILD && pending_keys && *pending_keys) {
        char *nl = strchr(pending_keys, '\n'); size_t n = nl ? (size_t)(nl - pending_keys) + 1 : strlen(pending_keys);
        memcpy(app.child_input + app.child_length, pending_keys, n); app.child_length += n; pending_keys += n;
    }
}
static char *run(const char *line, int expected)
{
    int error; char *out = term_capture(&app, line, &error);
    if (error != expected || !out) { fprintf(stderr, "run [%s]: error=%d expected=%d output=[%s]\n", line, error, expected, out ? out : "NULL"); abort(); }
    return out;
}
static void has(const char *line, int expected, const char *const *parts)
{
    char *out = run(line, expected);
    for (; *parts; parts++) if (!strstr(out, *parts)) { fprintf(stderr, "[%s] missing [%s] in (%zu bytes):\n%s\n", line, *parts, strlen(out), out); abort(); }
    if(!strcmp(line,"DISKPART /S grow.txt")){
        const char *first=strstr(out,"  A_B=C??");assert(first);
        const char *second=strstr(first+9,"  A_B=C??");assert(second);
        assert(!strstr(second+9,"  A_B=C??")); /* list and detail each convert */
    }
    assert(!strstr(out,"HIDDEN_")&&!strstr(out,"A B=C")&&!strstr(out,"A_B=C\001"));
    free(out);
}
#define HAS(line, expected, ...) has(line, expected, (const char *const[]){__VA_ARGS__, NULL})
static void lacks(const char *line, int expected, const char *part)
{
    char *out = run(line, expected);
    if (strstr(out, part)) { fprintf(stderr, "[%s] unexpected [%s] in:\n%s\n", line, part, out); abort(); }
    free(out);
}
static void file(const char *path, const char *s)
{ int n = fake_file(path, (unsigned)strlen(s), 0); memcpy(fake_nodes[n].data, s, strlen(s)); }
static void reset_disk(void)
{
    memset(&disk, 0, sizeof(disk)); disk.c_start = 2048; disk.c_sectors = 1024 * MB; disk.d_start = 2048 + 2048 * MB; disk.d_sectors = 1024 * MB;
}

static void units(void)
{
    char s[32];
    term_size(512, s, sizeof(s)); assert(!strcmp(s, "512 B"));
    term_size(65536, s, sizeof(s)); assert(!strcmp(s, "64 KB"));
    term_size(1023ull << 20, s, sizeof(s)); assert(!strcmp(s, "1023 MB"));
    term_size(4ull << 30, s, sizeof(s)); assert(!strcmp(s, "4096 MB"));
    term_size(465ull << 30, s, sizeof(s)); assert(!strcmp(s, "465 GB"));
    term_group(1234567, s, sizeof(s)); assert(!strcmp(s, "1,234,567"));
    term_group(12, s, sizeof(s)); assert(!strcmp(s, "12"));
}
static void diskpart(void)
{
    reset_disk();
    /* Script file: the trial machine's end-to-end request (move D:'s start right, extend C:). */
    file("/Documents/grow.txt", "rem grow C: into the space freed before D:\r\nlist disk\nselect disk 0\ndetail disk\nselect volume d\nresize before=512\nselect volume C\nextend size=512\ndetail volume\nexit\n");
    HAS("DISKPART /S grow.txt", 0, "Disk 0", "  A_B=C??", "4096 MB", "Volume 1 is the selected volume.",
        "DiskPart successfully resized the volume.", "Volume 0 is the selected volume.", "C: is the system volume: the change is scheduled.",
        "Type REBOOT", "Resize request : scheduled at the next start", "System  : Yes");
    assert(disk.d_start == 2048 + 2560 * MB && disk.d_sectors == 1024 * MB);        /* D: moved 512 MB right, same size */
    assert(last.op == DM_RESIZE && last.region.system && last.new_start == 2048 && last.sectors == 1536 * MB);
    assert(disk.state == CIUKI_RESIZE_SCHEDULED);
    /* Redirected input, list volume shows the pending request; cancel withdraws it. */
    file("/Documents/cancel.txt", "list volume\nselect volume 0\ncancel\ndetail partition\n");
    HAS("DISKPART < cancel.txt", 0, "DISKPART> list volume", "Volume 0", "CIUKIOS", "FAT32", "System, resize at restart",
        "Volume 1", "DATA", "The scheduled resize was withdrawn.", "Resize request : none");
    assert(!disk.state);
    /* Limits and refusals. */
    file("/Documents/bad.txt", "select volume C\nextend size=999999\n");
    HAS("DISKPART /S bad.txt", -ENOSPC, "not enough usable free space", "DiskPart stopped the script");
    file("/Documents/noerr.txt", "select volume C\nextend size=999999 noerr\nshrink querymax\n");
    HAS("DISKPART /S noerr.txt", 0, "The maximum number of reclaimable bytes is: 724 MB");
    file("/Documents/move.txt", "select volume C\nresize before=10\n");
    HAS("DISKPART /S move.txt", -EINVAL, "The start of the system drive cannot move.");
    file("/Documents/left.txt", "select volume D\nresize start=1\n");
    HAS("DISKPART /S left.txt", -EINVAL, "can only move right");
    file("/Documents/nosel.txt", "extend\n");
    HAS("DISKPART /S nosel.txt", -EINVAL, "There is no volume selected.");
    file("/Documents/shrink.txt", "select volume D\nshrink desired=100\n");
    HAS("DISKPART /S shrink.txt", 0, "DiskPart successfully shrunk the volume by: 100 MB");
    assert(disk.d_sectors == 924 * MB);
    /* D: in use: scheduled. */
    resize_busy_d = 1;
    file("/Documents/busy.txt", "select volume D\nextend size=10\n");
    HAS("DISKPART /S busy.txt", 0, "The volume is in use: the change is scheduled.");
    resize_busy_d = 0; disk.state = 0;
    /* Create, format, assign, delete on the free space after D:. */
    file("/Documents/new.txt", "select disk 0\ncreate partition primary size=500\nformat fs=fat32 label=GAMES quick\nlist partition\nselect volume E\nassign\nassign letter=F\n");
    HAS("DISKPART /S new.txt", -EOPNOTSUPP, "Disk 0 is now the selected disk.", "DiskPart succeeded in creating the specified partition.",
        "DiskPart successfully formatted the volume.", "The new volume is drive E:.", "Partition 3", "Primary",
        "The volume already has drive letter E:.", "CiukiOS assigns drive letters itself");
    assert(disk.e_sectors == 500 * MB && disk.e_start == 2048 + 1024 * MB && disk.e_formatted);
    file("/Documents/del.txt", "select disk 0\nselect partition 3\ndelete partition\n");
    HAS("DISKPART /S del.txt", -EBUSY, "Cannot delete a mounted volume");
    disk.e_formatted = 0;
    HAS("DISKPART /S del.txt", 0, "DiskPart successfully deleted the selected partition.");
    assert(!disk.e_sectors && last.op == DM_DELETE);
    file("/Documents/sys.txt", "select disk 0\nselect partition 1\ndelete partition\n");
    HAS("DISKPART /S sys.txt", -EBUSY, "Cannot delete a protected partition");
    /* Syntax, help, missing script. */
    HAS("DISKPART /?", 0, "DISKPART [/S script]");
    file("/Documents/help.txt", "help\nfoo\n");
    HAS("DISKPART < help.txt", 0, "LIST DISK | VOLUME | PARTITION", "RESIZE [START=MB | BEFORE=MB] [SIZE=MB]", "is not a DiskPart command");
    HAS("DISKPART /S missing.txt", -ENOENT, "cannot open the script");
    HAS("DISKPART /X", -EINVAL, "Invalid parameter - /X");
    /* Interactive: the prompt, keyboard lines through the console input. */
    pending_keys = (char[]){"select volume D\ndetail volume\nexit\n"};
    unsigned before = collects;
    int error; char *out = NULL;
    app.capture = malloc(TERM_CAPTURE + 1); app.captured = 0; app.capture_error = 0; app.capture[0] = 0;
    error = term_command(&app, "DISKPART");
    out = app.capture; app.capture = NULL;
    assert(!error && strstr(out, "DISKPART> ") && strstr(out, "Volume 1 is the selected volume.") && strstr(out, "Partition 2") &&
           strstr(out, "Leaving DiskPart...") && collects > before && app.foreground == TERM_FOREGROUND_NONE);
    free(out);
    assert(resizes > 10 && statuses >= 2 && executes == 3 && pumps);
    puts("terminal-disk DISKPART: PASS script/redirected/interactive; resize/extend/shrink/cancel/create/format/delete/assign; limits and refusals");
}
static void chkdsk(void)
{
    scans = 0;
    HAS("CHKDSK C:", 0, "The type of the file system is FAT32.", "Volume Serial Number is 1234-ABCD", "found no problems",
        "1,048,576 KB total disk space.", "120 KB in 30 folders.", "480,000 KB in 1,000 files.", "524,288 KB are available.",
        "4,096 bytes in each allocation unit.", "262,144 total allocation units on disk.", "131,072 allocation units available on disk.");
    assert(scan_flags[0] == 0);
    HAS("CHKDSK D:", 3, "2 lost allocation units found in 1 chains.", "Run CHKDSK with the /F (fix) option");
    HAS("CHKDSK D: /F", 1, "1 recovered files saved in \\FOUND.000.", "CiukiOS has made corrections to the file system.");
    assert(scan_flags[2] == CIUKI_SCANDISK_FIX);
    HAS("CHKDSK C: /F", 3, "while CiukiOS runs from it", "checked and repaired the next time the system restarts");
    HAS("CHKDSK D: /R", 1, "every sector");
    assert(scan_flags[4] == (CIUKI_SCANDISK_FIX | CIUKI_SCANDISK_THOROUGH));
    HAS("CHKDSK X:", -ENOENT, "not a mounted FAT drive");
    HAS("CHKDSK /Z", -EINVAL, "Invalid parameter - /Z");
    HAS("CHKDSK /?", 0, "CHKDSK [drive:] [/F] [/R]");
    /* ERRORLEVEL carries the XP exit code (3: errors not fixed, 1: fixed). */
    free(run("CHKDSK D:", 3)); assert(app.errorlevel == 3);
    puts("terminal-disk CHKDSK: PASS report, /F offline repair, C: scheduled, /R thorough, refusals, help");
}
static void defrag_and_space(void)
{
    defrag_calls = 0;
    HAS("DEFRAG D: -a", 0, "Analysis report", "10 files, 3 fragmented (30%), 40% free space", "You should defragment this volume.");
    assert(defrag_calls == 1 && defrag_generation_seen == 43);
    HAS("DEFRAG D:", 0, "Defragmenting: 20%", "Defragmenting: 100% (3 files moved)", "Defragmentation is complete.");
    HAS("DEFRAG D: -v", 0, "Defragmenting: 40%", "Defragmentation report");
    HAS("DEFRAG", -EINVAL, "DEFRAG drive: [-a] [-f] [-v]");
    HAS("DEFRAG /ALL -a", -ENOENT, "drive C:", "drive D:");
    HAS("DEFRAG D: /Z", -EINVAL, "Invalid parameter - /Z");
    HAS("FSUTIL VOLUME DISKFREE C:", 0, "Total # of free bytes        : 524288000", "Total # of bytes             : 1073741824",
        "Total # of avail free bytes  : 524288000");
    HAS("FSUTIL VOLUME DISKFREE D:", 0, "still being counted");
    HAS("FSUTIL VOLUME DISKFREE", -EINVAL, "Usage: FSUTIL VOLUME DISKFREE drive:");
    HAS("FSUTIL FSINFO DRIVES", -EINVAL, "Invalid parameter - FSINFO");
    /* fx-sshchk item 7: cmd's header (label, serial), size column with separators, summary */
    HAS("DIR /Documents", 0, " Volume in drive C is CIUKIOS\n Volume Serial Number is 1234-ABCD\n\n Directory of C:\\Documents\n\n",
        "                 6 one.txt\n", "  14 File(s)            697 bytes", "   0 Dir(s)       1,234,567 bytes free");
    HAS("DIR /Documents/one.txt", 0, "   1 File(s)              6 bytes");
    HAS("DIR /-C /Documents", 0, "   0 Dir(s)         1234567 bytes free", "  14 File(s)            697 bytes");
    HAS("VOL", 0, " Volume in drive C is CIUKIOS", " Volume Serial Number is 1234-ABCD");
    lacks("VOL D:", 0, "Serial Number");
    puts("terminal-disk DEFRAG/FSUTIL/DIR/VOL: PASS analyze/run/progress/ALL, diskfree exact and counting, DIR footer, VOL serial");
}
int main(void)
{
    fake_reset(); assert(fake_create("/Documents", FM_DIR) >= 0); assert(fake_create("/mnt", FM_DIR) >= 0); assert(fake_create("/mnt/d", FM_DIR) >= 0);
    file("/Documents/one.txt", "first\n");
    struct term_host host = {.fs = fake_vfs, .space = host_space, .label_get = label_get, .pump = pump};
    du_init(&ui, pixels, TERM_WIDTH, TERM_HEIGHT); assert(!term_attach(&app, &ui, &host));
    strcpy(app.cwd, "/Documents");
    term_disk_set_ops(&fake_ops);
    units(); diskpart(); chkdsk(); defrag_and_space();
    HAS("IMGMOUNT /LIST",0,"No disc images are mounted.");
    HAS("IMGMOUNT \"disc image.iso\"",0,"Mounted as CD-ROM E: (FIXTURE).");
    HAS("IMGMOUNT /LIST",0,"E:  FIXTURE  C:/Documents/disc image.iso");
    HAS("IMGMOUNT \"disc image.iso\"",-EBUSY,"image or drive is in use");
    HAS("IMGMOUNT /EJECT E:",0,"Drive E: ejected.");
    HAS("IMGMOUNT /EJECT E:",-ENOENT,"No such file or directory");
    image_error=-EINVAL; HAS("IMGMOUNT \"disc image.iso\"",-EINVAL,"not a supported ISO 9660");
    image_error=-ENOSPC; HAS("IMGMOUNT \"disc image.iso\"",-ENOSPC,"No drive letter or image slot");
    image_error=0; HAS("IMGMOUNT /?",0,"IMGMOUNT path.iso | /LIST | /EJECT drive:");
    HAS("HELP",0,"IMGMOUNT path.iso | /LIST | /EJECT drive:");
    image_expected="/mnt/e/disc.iso";
    HAS("IMGMOUNT /mnt/e/disc.iso",0,"Mounted as CD-ROM E: (FIXTURE).");
    HAS("IMGMOUNT /EJECT E:",0,"Drive E: ejected.");
    HAS("IMGMOUNT E:/disc.iso",0,"Mounted as CD-ROM E: (FIXTURE).");
    HAS("IMGMOUNT /EJECT E:",0,"Drive E: ejected.");
    puts("PASS IMGMOUNT Terminal/SSH: quoted relative path, mount/list/eject, sharing/format/capacity refusals and HELP");
    term_detach(&app); du_release(&ui);
    puts("terminal-disk: PASS");
    return 0;
}
