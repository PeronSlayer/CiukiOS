/* fx-sshdisk: DISKPART for the native command interpreter (Terminal and
 * SSH). Interactive (prompt "DISKPART> "), redirected standard input, or
 * script mode (DISKPART /S file). Windows XP/Vista syntax (Microsoft Learn
 * "diskpart" command reference: list, select, detail, extend, shrink,
 * create partition, delete partition, format, assign, rescan, rem, exit),
 * plus CiukiOS "resize" for Disk Management's Resize/Move (the start moves
 * right) and "cancel" for a scheduled request. Every change is a Disk
 * Management worker request (apps/systools/diskmgmt_model.c dm_execute,
 * dm_execute_resize): the same partition-editor lease, the same kernel
 * QUERY/APPLY/SCHEDULE/CANCEL sequence; a system or busy volume is scheduled
 * for the next start (CIUKI_RESIZE_RESTART).
 * SPDX-License-Identifier: MIT */
#include "../../src/shared/device_text.h"
#include "diskcmds.h"
#include "l10n.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define DP_LINE 512u
#define MB 2048u                      /* sectors per MB (512-byte sectors) */
struct dp {
    struct terminal *t;
    const struct term_disk_ops *o;
    struct dm_snapshot *s;
    int disk;                         /* selected disk, -1 none */
    int have_region; unsigned region_disk; uint32_t region_start; int region_volume;
    const char *script; size_t script_length, pos;   /* /S file or redirected input */
    int script_mode, quit, collected;
};
static int dp_admin(struct dp *p)
{ return p->o->administrator >= 0 ? p->o->administrator : p->o->is_administrator ? p->o->is_administrator() : 0; }
static int refresh(struct dp *p)
{
    if (!p->o->collect) return -ENOSYS;
    int e = p->o->collect(p->s); p->collected = !e || p->s->count;
    return e;
}
static int volume_region(const struct dm_region *r) { return !r->free && !r->container && (r->filesystem || r->letter); }
/* The selected region in the current snapshot, or NULL. */
static struct dm_region *focus(struct dp *p)
{
    if (!p->have_region) return NULL;
    for (unsigned i = 0; i < p->s->count; i++) {
        struct dm_region *r = &p->s->region[i];
        if (!r->free && r->disk == p->region_disk && r->start == p->region_start) return r;
    }
    return NULL;
}
static void set_focus(struct dp *p, const struct dm_region *r, int volume)
{ p->have_region = 1; p->region_disk = r->disk; p->region_start = r->start; p->region_volume = volume; p->disk = (int)r->disk; }
static const char *kind(const struct dm_region *r)
{ return r->container ? _("Extended") : r->logical ? _("Logical") : _("Primary"); }
static const char *fs_name(const struct dm_region *r)
{
    if (r->unformatted) return "RAW";
    switch (r->filesystem) { case 12: return "FAT"; case 16: return "FAT"; case 32: return "FAT32"; case 7: return "NTFS"; default: return ""; }
}
static void size_text(uint64_t sectors, char out[24]) { term_size(sectors * 512u, out, 24); }
static int error_text(struct dp *p, int e, const char *reason)
{
    if (e == -EPERM || e == -EACCES) term_write(p->t, _("DiskPart needs an administrator. Log on as an administrator and try again.\n"));
    else if (e == -EAGAIN) term_write(p->t, _("The disk changed since it was read. Type RESCAN and select the partition again.\n"));
    else if (reason && reason[0]) term_printf(p->t, _("DiskPart has encountered an error: %s (error %d).\n"), reason, -e);
    else term_printf(p->t, _("DiskPart has encountered an error: %s (error %d).\n"), term_strerror(e), -e);
    return e;
}
static int need_disk(struct dp *p)
{
    if (p->disk >= 0 && p->disk < (int)DISK_SLOTS && p->s->disk[p->disk].present) return 0;
    term_write(p->t, _("There is no disk selected.\nPlease select a disk and try again.\n")); return -EINVAL;
}
static struct dm_region *need_region(struct dp *p, int volume)
{
    struct dm_region *r = focus(p);
    if (r) return r;
    term_write(p->t, volume ? _("There is no volume selected.\nPlease select a volume and try again.\n") :
                              _("There is no partition selected.\nPlease select a partition and try again.\n"));
    return NULL;
}
/* name=value argument (case-insensitive name); NULL when absent. */
static const char *value(int n, char **a, const char *name)
{
    size_t k = strlen(name);
    for (int i = 0; i < n; i++) if (!strncasecmp(a[i], name, k) && a[i][k] == '=') return a[i] + k + 1;
    return NULL;
}
static int flag(int n, char **a, const char *name)
{ for (int i = 0; i < n; i++) if (!strcasecmp(a[i], name)) return 1; return 0; }
static int megabytes(const char *s, uint32_t *out)
{
    char *end; if (!s || !*s || *s == '-') return -EINVAL;
    errno = 0; unsigned long long v = strtoull(s, &end, 10);
    if (*end || errno || v > 0xffffffffull / MB) return -EINVAL;
    *out = (uint32_t)v; return 0;
}
/* ---- list / select / detail --------------------------------------------- */
static void list_disk(struct dp *p)
{
    term_write(p->t, _("  Disk ###  Status      Size     Free     Model\n  --------  ----------  -------  -------  --------------------\n"));
    for (unsigned d = 0; d < DISK_SLOTS; d++) {
        const struct disk_entry *e = &p->s->disk[d];
        if (!e->present) continue;
        uint64_t unallocated = 0;
        for (unsigned i = 0; i < p->s->count; i++) if (p->s->region[i].disk == d && p->s->region[i].free && !p->s->region[i].logical) unallocated += p->s->region[i].sectors;
        char model[41]; device_text_display(model,sizeof(model),e->id.model,40);
        char size[24], left[24]; size_text(e->id.sectors, size); size_text(unallocated, left);
        term_printf(p->t, "%c Disk %-3u  %-10s  %7s  %7s  %.20s\n", (int)d == p->disk ? '*' : ' ', d,
                    e->table_error ? _("Error") : _("Online"), size, left, model);
    }
}
static void volume_row(struct dp *p, unsigned number, const struct dm_region *r)
{
    char size[24]; size_text(r->sectors, size);
    const char *info = r->system ? _("System") : "";
    uint32_t state = r->disk < DISK_SLOTS ? p->s->resize_state[r->disk] : 0;
    if (state == CIUKI_RESIZE_SCHEDULED || state == CIUKI_RESIZE_COMMITTED) info = r->system ? _("System, resize at restart") : _("Resize at restart");
    struct dm_region *f = focus(p);
    int selected = f && f->disk == r->disk && f->start == r->start;
    term_printf(p->t, "%c Volume %-3u %c    %-11.11s  %-5s  %-9s  %7s  %-9s  %s\n", selected ? '*' : ' ', number,
                r->letter ? r->letter : ' ', r->label, fs_name(r), _("Partition"), size,
                !r->mounted && r->letter ? _("Offline") : r->unformatted ? _("Unformatted") : _("Healthy"), info);
}
static void list_volume(struct dp *p)
{
    term_write(p->t, _("  Volume ###  Ltr  Label        Fs     Type        Size     Status     Info\n  ----------  ---  -----------  -----  ----------  -------  ---------  --------\n"));
    unsigned number = 0;
    for (unsigned i = 0; i < p->s->count; i++) if (volume_region(&p->s->region[i])) volume_row(p, number++, &p->s->region[i]);
    if (!number) term_write(p->t, _("There are no volumes.\n"));
}
static void list_partition(struct dp *p)
{
    if (need_disk(p)) return;
    term_write(p->t, _("  Partition ###  Type              Size     Offset\n  -------------  ----------------  -------  -------\n"));
    unsigned shown = 0; struct dm_region *f = focus(p);
    for (unsigned i = 0; i < p->s->count; i++) {
        const struct dm_region *r = &p->s->region[i];
        if (r->free || r->disk != (unsigned)p->disk) continue;
        char size[24], offset[24]; size_text(r->sectors, size); size_text(r->start, offset);
        int selected = f && f->disk == r->disk && f->start == r->start;
        term_printf(p->t, "%c Partition %-3u  %-16s  %7s  %7s\n", selected ? '*' : ' ', r->number, kind(r), size, offset);
        shown++;
    }
    if (!shown) term_write(p->t, _("There are no partitions on this disk to show.\n"));
}
static void pending_lines(struct dp *p, unsigned disk)
{
    struct ciuki_disk_resize r; memset(&r, 0, sizeof(r)); r.action = CIUKI_RESIZE_STATUS;
    int e = p->o->resize_status ? p->o->resize_status(disk, &r) : -ENOSYS;
    uint32_t state = e ? p->s->resize_state[disk] : r.state;
    int32_t result = e ? p->s->resize_error[disk] : r.result;
    if (!state) { term_write(p->t, _("Resize request : none\n")); return; }
    char from[24], to[24];
    size_text(r.sectors, from); size_text(r.new_sectors, to);
    if (state == CIUKI_RESIZE_FAILED)
        term_printf(p->t, _("Resize request : refused at the last start (%s, error %d); the partition is unchanged\n"), term_strerror(result), -result);
    else if (!e && r.new_sectors)
        term_printf(p->t, _("Resize request : %s at the next start: start sector %u -> %u, %s -> %s\n"),
                    state == CIUKI_RESIZE_COMMITTED ? _("completes") : _("scheduled"), r.start, r.new_start, from, to);
    else term_printf(p->t, _("Resize request : %s at the next start\n"), state == CIUKI_RESIZE_COMMITTED ? _("completes") : _("scheduled"));
    if (!e && (r.flags & CIUKI_RESIZE_RUNNING)) term_printf(p->t, _("Resize running : %u%%\n"), r.percent);
}
static void detail_region(struct dp *p, const struct dm_region *r)
{
    char size[24], available[24]; size_text(r->sectors, size);
    term_printf(p->t, _("Partition %u\nType    : %s (%s)\nActive  : %s\nOffset in sectors: %u\nSize    : %s\n"), r->number, kind(r),
                fs_name(r)[0] ? fs_name(r) : "-", r->active ? _("Yes") : _("No"), r->start, size);
    if (volume_region(r)) {
        term_printf(p->t, _("Volume  : %c%s  %s  %s\n"), r->letter ? r->letter : '-', r->letter ? ":" : "", fs_name(r), r->label);
        if (r->space_known) { term_size(r->available, available, sizeof(available)); term_printf(p->t, _("Free    : %s\n"), available); }
        term_printf(p->t, _("System  : %s\n"), r->system ? _("Yes (resized at the next start)") : _("No"));
    }
    pending_lines(p, r->disk);
}
static int detail(struct dp *p, int n, char **a)
{
    if (n < 2) { term_write(p->t, _("DETAIL DISK | VOLUME | PARTITION\n")); return -EINVAL; }
    if (!strcasecmp(a[1], "DISK")) {
        if (need_disk(p)) return -EINVAL;
        const struct disk_entry *e = &p->s->disk[p->disk];
        char model[41], serial[21], firmware[9];
        device_text_display(model,sizeof(model),e->id.model,40);
        device_text_display(serial,sizeof(serial),e->id.serial,20);
        device_text_display(firmware,sizeof(firmware),e->id.firmware,8);
        char size[24]; size_text(e->id.sectors, size);
        term_printf(p->t, _("%s\nDisk %d  Size: %s  Serial: %s  Firmware: %s\nType    : ATA  Partition table: MBR%s\n"),
                    model, p->disk, size, serial, firmware, e->table_error ? _(" (damaged)") : "");
        unsigned number = 0;
        term_write(p->t, "\n");
        for (unsigned i = 0; i < p->s->count; i++) if (volume_region(&p->s->region[i])) {
            if (p->s->region[i].disk == (unsigned)p->disk) volume_row(p, number, &p->s->region[i]);
            number++;
        }
        pending_lines(p, (unsigned)p->disk);
        return 0;
    }
    int volume = !strcasecmp(a[1], "VOLUME");
    if (!volume && strcasecmp(a[1], "PARTITION")) { term_printf(p->t, _("Invalid parameter - %s\n"), a[1]); return -EINVAL; }
    struct dm_region *r = need_region(p, volume); if (!r) return -EINVAL;
    detail_region(p, r); return 0;
}
static int select_cmd(struct dp *p, int n, char **a)
{
    if (n != 3) { term_write(p->t, _("SELECT DISK n | VOLUME n|letter | PARTITION n\n")); return -EINVAL; }
    char *end; unsigned long k = strtoul(a[2], &end, 10); int number = a[2][0] && !*end;
    if (!strcasecmp(a[1], "DISK")) {
        if (!number || k >= DISK_SLOTS || !p->s->disk[k].present) { term_write(p->t, _("The disk you specified is not valid.\nThere is no disk selected.\n")); p->disk = -1; p->have_region = 0; return -EINVAL; }
        p->disk = (int)k; p->have_region = 0;
        term_printf(p->t, _("Disk %lu is now the selected disk.\n"), k); return 0;
    }
    if (!strcasecmp(a[1], "VOLUME")) {
        char letter = !number && isalpha((unsigned char)a[2][0]) && (!a[2][1] || (a[2][1] == ':' && !a[2][2])) ? (char)toupper((unsigned char)a[2][0]) : 0;
        unsigned at = 0;
        for (unsigned i = 0; i < p->s->count; i++) {
            const struct dm_region *r = &p->s->region[i]; if (!volume_region(r)) continue;
            if ((number && at == k) || (letter && r->letter == letter)) {
                set_focus(p, r, 1); term_printf(p->t, _("Volume %u is the selected volume.\n"), at); return 0;
            }
            at++;
        }
        term_write(p->t, _("The volume you selected is not valid or does not exist.\n")); p->have_region = 0; return -EINVAL;
    }
    if (!strcasecmp(a[1], "PARTITION")) {
        if (need_disk(p)) return -EINVAL;
        for (unsigned i = 0; number && i < p->s->count; i++) {
            const struct dm_region *r = &p->s->region[i];
            if (!r->free && r->disk == (unsigned)p->disk && r->number == k) {
                set_focus(p, r, 0); term_printf(p->t, _("Partition %lu is now the selected partition.\n"), k); return 0;
            }
        }
        term_write(p->t, _("The specified partition is not valid.\nPlease select a valid partition.\n")); p->have_region = 0; return -EINVAL;
    }
    term_printf(p->t, _("Invalid parameter - %s\n"), a[1]); return -EINVAL;
}
/* ---- resize: extend, shrink, resize, cancel ------------------------------- */
static struct dm_request request_for(struct dp *p, enum dm_operation op, const struct dm_region *r)
{
    struct dm_request q; memset(&q, 0, sizeof(q));
    q.op = op; q.region = *r; q.identity = p->s->disk[r->disk].id; q.sectors = r->sectors; q.new_start = r->start;
    return q;
}
static int query(struct dp *p, const struct dm_region *r, struct dm_resize_answer *answer)
{
    if (!p->o->resize) return -ENOSYS;
    if (r->filesystem != 16 && r->filesystem != 32) {
        term_write(p->t, _("Only FAT16 and FAT32 volumes can be extended, shrunk or moved.\n")); return -EINVAL;
    }
    struct dm_request q = request_for(p, DM_RESIZE_QUERY, r); int restart = 0;
    int e = p->o->resize(&q, answer, &restart);
    return e ? error_text(p, e, answer->reason) : 0;
}
static int apply(struct dp *p, const struct dm_region *r, uint32_t new_start, uint32_t sectors, const char *done)
{
    struct dm_request q = request_for(p, DM_RESIZE, r); struct dm_resize_answer answer; int restart = 0;
    q.new_start = new_start; q.sectors = sectors;
    if (p->t->host.pump) p->t->host.pump(p->t->host.ctx);
    if (new_start != r->start || sectors != r->sectors)
        term_write(p->t, r->system ? _("Scheduling the change of the system volume...\n") : _("Resizing... This can take several minutes. Do not turn off the computer.\n"));
    int e = p->o->resize(&q, &answer, &restart);
    (void)refresh(p);
    if (e) return error_text(p, e, answer.reason);
    if (restart) {
        term_write(p->t, r->system ?
            _("C: is the system volume: the change is scheduled.\nCiukiOS resizes the partition the next time it starts. Type REBOOT to restart now.\n") :
            _("The volume is in use: the change is scheduled.\nCiukiOS resizes the partition the next time it starts. Type REBOOT to restart now.\n"));
    } else term_write(p->t, done);
    /* The focus follows the moved partition. */
    if (!restart && new_start != r->start) p->region_start = new_start;
    return 0;
}
static int extend(struct dp *p, int n, char **a)
{
    struct dm_region *r = need_region(p, 1); if (!r) return -EINVAL;
    struct dm_region region = *r; struct dm_resize_answer answer; uint32_t mb = 0;
    const char *size = value(n, a, "size");
    if (size && (megabytes(size, &mb) || !mb)) { term_write(p->t, _("The size must be a whole number of MB.\n")); return -EINVAL; }
    int e = query(p, &region, &answer); if (e) return e;
    uint64_t target = size ? (uint64_t)region.sectors + (uint64_t)mb * MB : answer.max_sectors;
    if (target > answer.max_sectors || answer.max_sectors <= region.sectors) {
        char most[24]; size_text(answer.max_sectors > region.sectors ? answer.max_sectors - region.sectors : 0, most);
        term_printf(p->t, _("There is not enough usable free space after this volume to extend it by that much.\nThe most it can grow is %s.\n"), most);
        return -ENOSPC;
    }
    return apply(p, &region, region.start, (uint32_t)target, _("DiskPart successfully extended the volume.\n"));
}
static int shrink(struct dp *p, int n, char **a)
{
    struct dm_region *r = need_region(p, 1); if (!r) return -EINVAL;
    struct dm_region region = *r; struct dm_resize_answer answer; uint32_t desired = 0, minimum = 0;
    const char *want = value(n, a, "desired"), *least = value(n, a, "minimum");
    if ((want && (megabytes(want, &desired) || !desired)) || (least && megabytes(least, &minimum))) {
        term_write(p->t, _("The size must be a whole number of MB.\n")); return -EINVAL;
    }
    int e = query(p, &region, &answer); if (e) return e;
    uint32_t reclaimable = region.sectors > answer.min_sectors ? region.sectors - answer.min_sectors : 0;
    if (flag(n, a, "querymax")) {
        char most[24]; size_text(reclaimable, most);
        term_printf(p->t, _("The maximum number of reclaimable bytes is: %s\n"), most); return 0;
    }
    uint64_t take = want ? (uint64_t)desired * MB : reclaimable / MB * MB;
    if (take > reclaimable) take = least && (uint64_t)minimum * MB <= reclaimable ? reclaimable / MB * MB : 0;
    if (!take) {
        term_write(p->t, _("The specified shrink size is too big and will cause the volume to be smaller than the minimum volume size.\n"));
        return -ENOSPC;
    }
    char by[24]; size_text(take, by);
    char done[96]; snprintf(done, sizeof(done), _("DiskPart successfully shrunk the volume by: %s\n"), by);
    return apply(p, &region, region.start, (uint32_t)(region.sectors - take), done);
}
static int resize(struct dp *p, int n, char **a)
{
    struct dm_region *r = need_region(p, 1); if (!r) return -EINVAL;
    struct dm_region region = *r; struct dm_resize_answer answer; uint32_t start = 0, before = 0, mb = 0;
    const char *at = value(n, a, "start"), *gap = value(n, a, "before"), *size = value(n, a, "size");
    if ((at && megabytes(at, &start)) || (gap && megabytes(gap, &before)) || (size && (megabytes(size, &mb) || !mb)) || (at && gap)) {
        term_write(p->t, _("RESIZE [START=MB | BEFORE=MB] [SIZE=MB]: whole MB, START or BEFORE, not both.\n")); return -EINVAL;
    }
    int e = query(p, &region, &answer); if (e) return e;
    uint64_t new_start = at ? (uint64_t)start * MB : (uint64_t)region.start + (uint64_t)before * MB;
    if (new_start < region.start) { term_write(p->t, _("The start of a partition can only move right (to a higher offset).\n")); return -EINVAL; }
    if (region.system && new_start != region.start) { term_write(p->t, _("The start of the system drive cannot move. Use EXTEND or SHRINK.\n")); return -EINVAL; }
    uint64_t gap_sectors = new_start - region.start, limit = answer.max_sectors;
    uint64_t remaining = gap_sectors <= limit ? limit - gap_sectors : 0;
    /* As Disk Management: the current size or the whole remaining space are exact sector counts, anything else whole MB. */
    uint64_t sectors = !size ? (gap_sectors ? (region.sectors <= remaining ? region.sectors : remaining) : region.sectors) :
        (!gap_sectors && mb == region.sectors / MB) ? region.sectors : (mb == remaining / MB ? remaining : (uint64_t)mb * MB);
    if (gap_sectors > limit || sectors > remaining || sectors < answer.min_sectors || new_start + sectors > 0xffffffffull) {
        char lo[24], hi[24]; size_text(answer.min_sectors, lo); size_text(limit, hi);
        term_printf(p->t, _("The new extent is outside the limits: the size must be at least %s, and the space before it plus the size at most %s.\n"), lo, hi);
        return -EINVAL;
    }
    return apply(p, &region, (uint32_t)new_start, (uint32_t)sectors, _("DiskPart successfully resized the volume. The data on the partition is unchanged.\n"));
}
static int cancel(struct dp *p)
{
    struct dm_region *r = need_region(p, 1); if (!r) return -EINVAL;
    struct dm_region region = *r;
    if (!p->s->resize_state[region.disk]) { term_write(p->t, _("No resize is scheduled on this disk.\n")); return 0; }
    return apply(p, &region, region.start, region.sectors, _("The scheduled resize was withdrawn.\n"));
}
/* ---- create, delete, format, assign --------------------------------------- */
static int run(struct dp *p, const struct dm_request *q, const char *done)
{
    if (!p->o->execute) return -ENOSYS;
    if (!dp_admin(p)) return error_text(p, -EPERM, NULL);
    char letter = 0; int restart = 0;
    int e = p->o->execute(q, &letter, &restart);
    (void)refresh(p);
    if (e == -EBUSY) { term_write(p->t, _("The partition is in use, active or the system partition: it cannot be changed.\n")); return e; }
    if (e) return error_text(p, e, NULL);
    term_write(p->t, done);
    if (letter) term_printf(p->t, _("The new volume is drive %c:.\n"), letter);
    if (restart) term_write(p->t, _("Restart the computer to use the new drive.\n"));
    return 0;
}
static int create(struct dp *p, int n, char **a)
{
    if (n < 3 || strcasecmp(a[1], "PARTITION")) { term_write(p->t, _("CREATE PARTITION PRIMARY | EXTENDED | LOGICAL [SIZE=MB]\n")); return -EINVAL; }
    if (need_disk(p)) return -EINVAL;
    enum pt_kind k = !strcasecmp(a[2], "PRIMARY") ? PT_PRIMARY : !strcasecmp(a[2], "EXTENDED") ? PT_EXTENDED :
        !strcasecmp(a[2], "LOGICAL") ? PT_LOGICAL : (enum pt_kind)-1;
    if ((int)k < 0) { term_printf(p->t, _("Invalid parameter - %s\n"), a[2]); return -EINVAL; }
    uint32_t mb = 0; const char *size = value(n, a, "size");
    if (size && (megabytes(size, &mb) || !mb)) { term_write(p->t, _("The size must be a whole number of MB.\n")); return -EINVAL; }
    if (k != PT_EXTENDED && size && mb < 33) { term_write(p->t, _("A FAT32 partition needs at least 33 MB.\n")); return -EINVAL; }
    const struct dm_region *best = NULL;
    for (unsigned i = 0; i < p->s->count; i++) {
        const struct dm_region *r = &p->s->region[i];
        if (!r->free || r->disk != (unsigned)p->disk || r->logical != (k == PT_LOGICAL)) continue;
        if (size ? (uint64_t)mb * MB <= (uint64_t)r->sectors + MB - 1 : (!best || r->sectors > best->sectors)) { best = r; if (size) break; }
    }
    if (!best) {
        term_write(p->t, k == PT_LOGICAL ? _("There is not enough free space in the extended partition for the operation.\n") :
                                           _("There is not enough usable free space on the selected disk for the operation.\n"));
        return -ENOSPC;
    }
    struct dm_region region = *best;
    struct dm_request q = request_for(p, DM_CREATE, &region); q.kind = k;
    q.sectors = !size || (uint64_t)mb * MB >= region.sectors ? region.sectors : mb * MB;
    int e = run(p, &q, _("DiskPart succeeded in creating the specified partition.\n"));
    if (!e) for (unsigned i = 0; i < p->s->count; i++) {
        const struct dm_region *r = &p->s->region[i];
        if (!r->free && r->disk == region.disk && r->start == region.start) { set_focus(p, r, 0); break; }
    }
    return e;
}
static int delete(struct dp *p, int n, char **a)
{
    if (n < 2 || strcasecmp(a[1], "PARTITION")) { term_write(p->t, _("DELETE PARTITION\n")); return -EINVAL; }
    struct dm_region *r = need_region(p, 0); if (!r) return -EINVAL;
    struct dm_region region = *r;
    if (region.system || region.active || region.mounted) {
        term_write(p->t, region.system || region.active ? _("Cannot delete a protected partition (the system or active partition).\n") :
                         _("Cannot delete a mounted volume: this is the drive of a published letter.\n"));
        return -EBUSY;
    }
    struct dm_request q = request_for(p, DM_DELETE, &region);
    int e = run(p, &q, _("DiskPart successfully deleted the selected partition.\n"));
    if (!e) p->have_region = 0;
    return e;
}
static int format(struct dp *p, int n, char **a)
{
    struct dm_region *r = need_region(p, 0); if (!r) return -EINVAL;
    struct dm_region region = *r;
    const char *fs = value(n, a, "fs"), *label = value(n, a, "label");
    if (fs && strcasecmp(fs, "FAT32")) { term_write(p->t, _("Disk Management formats partitions as FAT32 only (FS=FAT32).\n")); return -EINVAL; }
    if (label && (strlen(label) > 11 || strpbrk(label, "*?.,;:/\\|+=<>[]\""))) { term_write(p->t, _("The label must be at most 11 characters, without * ? . , ; : / \\ | + = < > [ ] \".\n")); return -EINVAL; }
    for (int i = 1; i < n; i++) if (strncasecmp(a[i], "fs=", 3) && strncasecmp(a[i], "label=", 6) && strcasecmp(a[i], "quick") && strcasecmp(a[i], "noerr")) {
        term_printf(p->t, _("Invalid parameter - %s\n"), a[i]); return -EINVAL;
    }
    if (region.container || region.mounted || region.system) {
        term_write(p->t, region.mounted ? _("The volume is mounted (it has a drive letter in use). Only an unmounted or new partition can be formatted here; use FORMAT drive: for a mounted removable drive.\n") :
                         _("This partition cannot be formatted.\n"));
        return -EBUSY;
    }
    struct dm_request q = request_for(p, DM_FORMAT, &region);
    q.flags = flag(n, a, "quick") ? CIUKI_FORMAT_QUICK : 0;
    if (label) snprintf(q.label, sizeof(q.label), "%s", label);
    term_write(p->t, q.flags ? _("Formatting (quick)...\n") : _("Formatting with a full surface check... This can take several minutes.\n"));
    return run(p, &q, _("100 percent completed\n\nDiskPart successfully formatted the volume.\n"));
}
static int assign(struct dp *p, int n, char **a)
{
    struct dm_region *r = need_region(p, 1); if (!r) return -EINVAL;
    const char *letter = value(n, a, "letter");
    if (letter && (!isalpha((unsigned char)letter[0]) || (letter[1] && (letter[1] != ':' || letter[2])))) { term_printf(p->t, _("Invalid parameter - %s\n"), letter); return -EINVAL; }
    char want = letter ? (char)toupper((unsigned char)letter[0]) : 0;
    if (r->letter && (!want || want == r->letter)) { term_printf(p->t, _("The volume already has drive letter %c:.\n"), r->letter); return 0; }
    term_write(p->t, r->letter ?
        _("CiukiOS assigns drive letters itself, in the Windows 98 order (C: and D: the first primaries, then logical drives); a letter cannot be changed.\n") :
        _("This partition has no file system CiukiOS can mount. FORMAT FS=FAT32 gives it a drive letter.\n"));
    return -EOPNOTSUPP;
}
/* ---- the interpreter -------------------------------------------------------- */
static const char help[] = N_(
"Microsoft-compatible DiskPart commands (CiukiOS):\n\n"
"LIST DISK | VOLUME | PARTITION      Lists the objects (* is the selected one).\n"
"SELECT DISK n | VOLUME n|letter | PARTITION n   Moves the focus.\n"
"DETAIL DISK | VOLUME | PARTITION    Shows the object, a scheduled resize and the last result.\n"
"EXTEND [SIZE=MB]                    Grows the selected volume into the free space after it.\n"
"SHRINK [DESIRED=MB] [MINIMUM=MB]    Shrinks it (SHRINK QUERYMAX: how much it can).\n"
"RESIZE [START=MB | BEFORE=MB] [SIZE=MB]   Moves the start right and/or resizes (Disk\n"
"                                    Management's Resize/Move; START is the offset from\n"
"                                    the disk start, BEFORE the free space left before it).\n"
"CANCEL                              Withdraws a resize scheduled for the next start.\n"
"CREATE PARTITION PRIMARY | EXTENDED | LOGICAL [SIZE=MB]\n"
"DELETE PARTITION                    Deletes the selected (unmounted) partition.\n"
"FORMAT [FS=FAT32] [LABEL=text] [QUICK]   Formats the selected unmounted partition.\n"
"ASSIGN [LETTER=x]                   Shows the drive letter CiukiOS gave the volume.\n"
"RESCAN                              Reads the disks again.\n"
"REM text                            A comment (scripts).\n"
"EXIT                                Leaves DiskPart.\n\n"
"C: (the system volume) or a volume in use is changed the next time CiukiOS starts.\n"
"DISKPART /S file runs a script; it stops at the first error unless the command has NOERR.\n");
static int execute(struct dp *p, char *line)
{
    char *a[TERM_ARGS]; int n = term_parse(line, a);
    if (n < 0) { term_write(p->t, _("The command line is not valid.\n")); return n; }
    if (!n || !strcasecmp(a[0], "REM") || a[0][0] == '#') return 0;
    if (!p->collected && strcasecmp(a[0], "EXIT") && strcasecmp(a[0], "HELP") && strcmp(a[0], "?")) {
        int e = refresh(p); if (e && !p->s->count) return error_text(p, e, NULL);
    }
    int e;
    if (!strcasecmp(a[0], "EXIT")) { p->quit = 1; e = 0; }
    else if (!strcasecmp(a[0], "HELP") || !strcmp(a[0], "?")) { term_write(p->t, _(help)); e = 0; }
    else if (!strcasecmp(a[0], "LIST")) {
        if (n == 2 && !strcasecmp(a[1], "DISK")) list_disk(p);
        else if (n == 2 && !strcasecmp(a[1], "VOLUME")) list_volume(p);
        else if (n == 2 && !strcasecmp(a[1], "PARTITION")) { if (need_disk(p)) return -EINVAL; list_partition(p); }
        else { term_write(p->t, _("LIST DISK | VOLUME | PARTITION\n")); return -EINVAL; }
        e = 0;
    }
    else if (!strcasecmp(a[0], "SELECT")) e = select_cmd(p, n, a);
    else if (!strcasecmp(a[0], "DETAIL")) e = detail(p, n, a);
    else if (!strcasecmp(a[0], "RESCAN")) { e = refresh(p); if (!e) term_write(p->t, _("DiskPart has finished scanning your configuration.\n")); else e = error_text(p, e, NULL); }
    else if (!strcasecmp(a[0], "EXTEND")) e = extend(p, n, a);
    else if (!strcasecmp(a[0], "SHRINK")) e = shrink(p, n, a);
    else if (!strcasecmp(a[0], "RESIZE")) e = resize(p, n, a);
    else if (!strcasecmp(a[0], "CANCEL")) e = cancel(p);
    else if (!strcasecmp(a[0], "CREATE")) e = create(p, n, a);
    else if (!strcasecmp(a[0], "DELETE")) e = delete(p, n, a);
    else if (!strcasecmp(a[0], "FORMAT")) e = format(p, n, a);
    else if (!strcasecmp(a[0], "ASSIGN")) e = assign(p, n, a);
    else { term_printf(p->t, _("The command %s is not a DiskPart command. Type HELP for the list.\n"), a[0]); return -EINVAL; }
    return e && flag(n, a, "noerr") ? 0 : e;
}
/* One line of input: the script, redirected standard input, or the
 * keyboard (the console's foreground input, as FTP and TELNET read it). */
static int read_line(struct dp *p, char *out, size_t cap)
{
    struct terminal *t = p->t; size_t n = 0;
    for (;;) {
        int c = -1;
        if (p->script) { if (p->pos < p->script_length) c = (unsigned char)p->script[p->pos++]; }
        else if (t->child_length) { c = (unsigned char)t->child_input[0]; memmove(t->child_input, t->child_input + 1, --t->child_length); }
        else if (!t->child_eof) {
            if (t->interrupted || t->quit) return -EINTR;
            if (t->host.pump) t->host.pump(t->host.ctx);
            if (t->interrupted || t->quit) return -EINTR;
            if (!t->child_length) { struct timespec delay = {.tv_nsec = 10000000}; nanosleep(&delay, NULL); }
            continue;
        }
        if (c < 0 || c == '\n') { out[n] = 0; return c < 0 && !n ? 0 : 1; }
        if (c == '\r') continue;
        if (n + 1 >= cap) return -E2BIG;
        out[n++] = (char)c;
    }
}
static int load_script(struct terminal *t, const char *name, char **out, size_t *length)
{
    char path[FM_PATH]; int e = term_path(t, name, path); if (e) return e;
    struct fm_meta m; if ((e = t->host.fs.stat_path(t->host.fs.ctx, path, &m))) return e;
    if (m.type != FM_FILE) return -EISDIR;
    if (m.size > 65536) return -EFBIG;
    char *data = malloc((size_t)m.size + 1); if (!data) return -ENOMEM;
    int fd = t->host.fs.open(t->host.fs.ctx, path, 0); if (fd < 0) { free(data); return fd; }
    size_t used = 0;
    while (used < m.size) {
        int r = t->host.fs.read(t->host.fs.ctx, fd, data + used, (size_t)m.size - used);
        if (r < 0) { e = r; break; } if (!r) break; used += (size_t)r;
    }
    int c = t->host.fs.close(t->host.fs.ctx, fd); if (!e) e = c;
    if (e) { free(data); return e; }
    data[used] = 0; *out = data; *length = used; return 0;
}
int term_diskpart(struct terminal *t, int n, char **a)
{
    const char *script_name = NULL;
    for (int i = 1; i < n; i++) {
        if (!strcmp(a[i], "/?") || !strcmp(a[i], "-?")) { term_write(t, _("DISKPART [/S script]\n\nWithout /S DiskPart reads commands from the keyboard (prompt DISKPART>) or from\nredirected input. Type HELP at the prompt for the commands.\n")); return 0; }
        if (!strcasecmp(a[i], "/S") && i + 1 < n && !script_name) script_name = a[++i];
        else { term_printf(t, _("Invalid parameter - %s\n"), a[i]); return -EINVAL; }
    }
    struct dp *p = calloc(1, sizeof(*p)); struct dm_snapshot *s = malloc(sizeof(*s));
    char *line = malloc(DP_LINE), *loaded = NULL;
    if (!p || !s || !line) { free(p); free(s); free(line); return -ENOMEM; }
    memset(s, 0, sizeof(*s));
    p->t = t; p->o = term_disk_ops(); p->s = s; p->disk = -1;
    int e = 0, interactive = 0, foreground = 0;
    if (script_name) {
        e = load_script(t, script_name, &loaded, &p->script_length);
        if (e) term_printf(t, _("DiskPart cannot open the script %s: %s.\n"), script_name, term_strerror(e));
        p->script = loaded; p->script_mode = 1;
    } else if (t->in_data || t->in_finite) { p->script = t->in_data ? t->in_data : ""; p->script_length = t->in_length; }
    else {
        interactive = 1;
        if (t->foreground == TERM_FOREGROUND_NONE) { e = term_foreground_begin(t, TERM_FOREGROUND_CHILD); foreground = !e; }
    }
    if (!e) term_write(t, _("\nCiukiOS DiskPart (Microsoft DiskPart command syntax)\n\n"));
    int last = 0;
    while (!e && !p->quit) {
        if (interactive || !p->script_mode) term_write(t, "DISKPART> ");
        int got = read_line(p, line, DP_LINE);
        if (got < 0) { if (got == -EINTR) term_write(t, "\n"); else e = got; break; }
        if (!got) { if (interactive) term_write(t, "\n"); break; }
        if (!interactive && !p->script_mode) { term_write(t, line); term_write(t, "\n"); }
        int r = execute(p, line);
        if (t->host.pump) t->host.pump(t->host.ctx);
        last = r;
        if (r && p->script_mode) { term_printf(t, _("DiskPart stopped the script at an error (%d). Add NOERR to a command to continue past it.\n"), -r); e = r; }
        if (!interactive) term_write(t, "\n");
    }
    if (!e && !script_name) term_write(t, _("Leaving DiskPart...\n"));
    if (foreground) term_foreground_end(t);
    free(loaded); free(line); free(s); free(p);
    (void)last;
    return e;
}
