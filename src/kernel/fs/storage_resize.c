/* fx-diskresize: storage side of Disk Management's Resize/Move.
 *
 * Boot (storage_resize_boot, before any partition of the disk is mounted):
 * a committed journal is replayed, a scheduled request (the system volume,
 * or a data volume that was in use) runs with progress on the boot log, and a
 * refusal is left as FAILED for Disk Management.
 *
 * Online (storage_resize_locked, partition-editor lease, namespace lock held
 * on entry): a data volume is taken offline (vfs_detach_locked: no open
 * file, directory, pagefile or transaction; clean unmount), resized by the
 * independent /System/fatresz utility through the kernel's journaled block
 * transaction (fs/fatresize.c), with only its drive reserved,
 * and published again under the same letter. The system volume and a busy
 * volume answer EBUSY with CIUKI_RESIZE_RESTART: SCHEDULE runs them at the
 * next start, as Windows 98 runs ScanDisk on a locked drive.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <ciuki/vfs_hooks.h>
#ifdef FS_HOST
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
#else
#include <ciuki/abi.h>
#endif
#include "fatresize.h"
#include "resize_records.h"
#include "scandisk.h"

extern void klog(const char *, ...) __attribute__((weak));

/* Device work without the namespace lock, as partition_editor.inc's
 * EDITOR_IO (no drive reservation is needed for raw table/disk I/O). */
#define RESIZE_IO(expression) __extension__ ({ \
    struct vfs_io_state resize_io_=vfs_io_begin_locked(&s->vfs); \
    int resize_result_=(expression); \
    vfs_io_end_locked(&s->vfs,resize_io_); resize_result_; })
static struct {
    uint32_t active, percent, abort_requested, disk;
    char phase[16];
} status;

static void copy_text(char *out, size_t n, const char *text)
{
    size_t i = 0;
    for (; text && text[i] && i + 1 < n; i++) out[i] = text[i];
    if (n) out[i] = 0;
}
static void report(void *ctx, unsigned percent, const char *phase)
{
    (void)ctx;
    unsigned before = __atomic_load_n(&status.percent, __ATOMIC_RELAXED);
    __atomic_store_n(&status.percent, percent, __ATOMIC_RELAXED);
    copy_text(status.phase, sizeof(status.phase), phase);
    if (klog && (percent / 10 != before / 10 || percent == 100))
        klog("[resize] progress disk=%u percent=%u phase=%s", status.disk, percent, phase);
}
static bool cancelled(void *ctx)
{
    (void)ctx;
    return __atomic_load_n(&status.abort_requested, __ATOMIC_RELAXED) != 0;
}
/* The read-only ScanDisk check (fs/scandisk.c) on a partition view. */
static int precheck(void *ctx, struct blkdev *disk, uint64_t start, uint64_t count)
{
    (void)ctx;
    struct blkpart *view = fs_page_alloc();
    struct ciuki_scandisk *r = fs_page_alloc();
    struct partition p = { .start = start, .count = count, .type = 0x0c };
    int e = view && r ? blkpart_init(view, disk, &p) : -FS_ENOMEM;
    if (!e) {
        memset(r, 0, sizeof(*r));
        r->version = CIUKI_SCANDISK_VERSION; r->size = sizeof(*r); r->drive = 26;
        e = scandisk_run(blkpart_device(view), r);
        if (!e && (r->flags & CIUKI_SCANDISK_ERRORS)) e = -FS_EUCLEAN;
        if (klog) klog("[resize] precheck start=%llu result=%d flags=0x%x problem=%s",
                       (unsigned long long)start, e, (unsigned)r->flags, r->first_problem);
    }
    fs_page_free(r); fs_page_free(view);
    return e;
}
/* fx-resizeowner: records bound to the volume's layout follow it inside the
 * journal or refuse the resize (resize_records.c). */
static const struct fatresize_services services = { 0, precheck, report, cancelled,
                                                    resize_records_check, resize_records_relocate };

static void log_result(const char *what, unsigned disk, const struct fatresize_result *r)
{
    /* fx-accextend: elapsed_ms, peak_kib (memory held at the peak) and low_free_kib (lowest free
     * physical memory after a large allocation) precede the reason, whose text may hold spaces. */
    if (klog) klog("[resize] %s disk=%u result=%d state=%u replayed=%u held=%u journal=%u records=%u runs=%u "
                   "elapsed_ms=%u peak_kib=%u low_free_kib=%u reason=%s",
                   what, disk, r->error, r->state, r->replayed, r->deferred_sectors, r->journal_sectors,
                   r->records, r->runs, r->elapsed_ms, r->peak_kib, r->low_free_kib,
                   r->reason[0] ? r->reason : "none");
}

/* Called by storage_add_disks for every fixed disk, before its partition
 * table is read for mounting. */
void storage_resize_boot(struct storage *s, unsigned disk, struct blkdev *dev)
{
    if (!s || !dev || s->setup_mode || !dev->write || !blkdev_durable(dev)) return;
    uint32_t state = 0;
    if (fatresize_pending(dev, &state, 0, 0) || !state || state == FATRESIZE_STATE_FAILED) return;
    struct fatresize_result *r = fs_page_alloc();
    if (!r) return;
    status.disk = disk; status.abort_requested = 0; status.percent = 0;
    __atomic_store_n(&status.active, 1, __ATOMIC_RELEASE);
    if (klog) klog("[resize] start-up disk=%u state=%u: %s", disk, state,
                   state == FATRESIZE_STATE_COMMITTED ? "completing an interrupted resize" : "running the scheduled resize");
    (void)fatresize_boot(dev, &services, r);
    __atomic_store_n(&status.active, 0, __ATOMIC_RELEASE);
    log_result("start-up", disk, r);
    fs_page_free(r);
}

static struct storage_volume *volume_at(struct storage *s, struct blkdev *dev, uint64_t start, uint64_t count, unsigned *drive)
{
    for (unsigned d = 2; d < 26; d++) {
        struct storage_volume *v = &s->volumes[d];
        if (v->present && !v->optical && v->part.parent == dev && v->part.start == start && v->part.block.capacity == count) {
            *drive = d; return v;
        }
    }
    return 0;
}
static uint32_t free_after(struct blkdev *dev, const struct partition_table *t, uint64_t start, uint64_t count, bool logical)
{
    uint64_t limit = dev->capacity < 0x10000000ull ? dev->capacity : 0x10000000ull, end = limit;
    for (unsigned i = 0; i < t->count; i++) {
        const struct partition *p = &t->entries[i];
        if (p->start == start && p->count == count) continue;
        if (p->logical != logical) continue;
        if (p->start >= start + count && p->start < end) end = p->start;
    }
    if (logical) return (uint32_t)count; /* no extension across EBRs: shrink/move only */
    uint64_t n = end - start;
    return n > 0xffffffffull ? 0xffffffffu : (uint32_t)n;
}

int storage_resize_status(struct storage *s, unsigned disk, struct ciuki_disk_resize *r)
{
    if (!s || disk >= STORAGE_DISKS || !s->raw[disk].dev) return -FS_ENXIO;
    if (r->action == CIUKI_RESIZE_ABORT) {
        __atomic_store_n(&status.abort_requested, 1, __ATOMIC_RELAXED);
        return 0;
    }
    struct fatresize_request q;
    uint32_t state = 0; int32_t error = 0;
    int e = fatresize_pending(s->raw[disk].dev, &state, &q, &error);
    if (e < 0 && e != -FS_EEXIST) return e;
    r->state = e ? 0 : state; r->result = state == FATRESIZE_STATE_FAILED ? error : 0;
    if (r->state) { r->start = (uint32_t)q.old_start; r->sectors = (uint32_t)q.old_count;
                    r->new_start = (uint32_t)q.new_start; r->new_sectors = (uint32_t)q.new_count; }
    if (__atomic_load_n(&status.active, __ATOMIC_ACQUIRE) && status.disk == disk) {
        r->flags |= CIUKI_RESIZE_RUNNING; r->percent = status.percent;
    }
    return 0;
}

/* Namespace lock held; the caller holds the partition-editor lease of
 * `disk` with io_active raised. */
int storage_resize_locked(struct storage *s, unsigned disk, struct ciuki_disk_resize *r)
{
    struct blkdev *dev = s->raw[disk].dev;
    if (!dev) return -FS_ENXIO;
    struct partition_table *t = fs_page_alloc();
    struct fatresize_result *res = fs_page_alloc();
    struct storage_volume *saved = fs_page_alloc();
    _Static_assert(sizeof(struct partition_table) <= 4096, "partition table page");
    _Static_assert(sizeof(struct fatresize_result) <= 4096, "resize result page");
    int e = t && res && saved ? RESIZE_IO(partition_scan(dev, t)) : -FS_ENOMEM;
    const struct partition *part = 0;
    for (unsigned i = 0; !e && i < t->count; i++)
        if (t->entries[i].start == r->start && t->entries[i].count == r->sectors) part = &t->entries[i];
    if (!e && (!part || !partition_fat_type(part->type))) e = -FS_EINVAL;
    unsigned d = 0;
    struct storage_volume *v = !e ? volume_at(s, dev, part->start, part->count, &d) : 0;
    bool system = v ? d == 2 : (part && !part->logical && disk == 0 && part->bootable);
    if (!e && v && !v->fat.mounted) v = 0; /* an unmounted record: nothing to take offline */
    memset(res, 0, sizeof(*res));
    struct fatresize_request q = { 0, 0, r->start, r->sectors, r->new_start, r->new_sectors };
    /* fx-resizeowner: the system volume's identity is its first LBA << 32 |
     * serial (owner_system_boot, Setup's bootstrap.state, every ACCOUNT and
     * OWNER record), and its reserved area holds the crash recorder and the
     * boot status: its start never moves (Windows Disk Management extends
     * and shrinks a volume at its end only). */
    if (!e && system && (r->action == CIUKI_RESIZE_SCHEDULE || r->action == CIUKI_RESIZE_APPLY) &&
        r->new_start != r->start) {
        copy_text(res->reason, sizeof(res->reason), "the start of the system drive cannot move");
        e = -FS_EOPNOTSUPP;
    }
    if (!e && r->action == CIUKI_RESIZE_QUERY) {
        struct fatresize_info info;
        if (v) e = -FS_EBUSY; /* the mounted volume answers through the busy/restart flag below */
        if (!e) e = RESIZE_IO(fatresize_query(dev, r->start, r->sectors, &info, res));
        if (e == -FS_EBUSY && v) {
            /* Mounted: libparted cannot open a live file system. Its limits
             * still follow from the live FAT (used clusters). */
            /* fx-sshdisk: while the free count is still being counted it is
             * only an upper bound; the limit then assumes the volume full. */
            bool known = false; uint32_t free = fat_free_estimate(&v->fat, &known);
            uint64_t used = (uint64_t)(v->fat.clusters - (known && free <= v->fat.clusters ? free : 0)) * v->fat.spc;
            info.fat_type = v->fat.type; info.cluster_bytes = v->fat.spc * 512u;
            info.min_sectors = used + used / 8 + v->fat.data_sector + 65536; /* estimate; APPLY rechecks exactly */
            /* fx-accextend: a FAT32 volume below 65525 clusters is FAT16 by Microsoft's FAT specification 1.03; the
             * resizer never computes one, so neither does the limit shown to DISKPART and Disk Management. */
            if (v->fat.type == 32) {
                uint64_t fat32_floor = fatresize_fat32_floor(v->fat.spc, v->fat.reserved);
                if (info.min_sectors < fat32_floor) info.min_sectors = fat32_floor;
            }
            if (info.min_sectors > r->sectors) info.min_sectors = r->sectors;
            info.clean = !(v->fat.ro_reasons & (FAT_RO_DIRTY | FAT_RO_IO_FLAG));
            e = 0;
        }
        if (!e) {
            r->fat_type = info.fat_type; r->cluster_bytes = info.cluster_bytes;
            r->min_sectors = (uint32_t)info.min_sectors;
            r->max_sectors = free_after(dev, t, r->start, r->sectors, part->logical);
            r->flags = (info.clean ? CIUKI_RESIZE_CLEAN : 0) | (system ? CIUKI_RESIZE_RESTART : 0);
        }
    } else if (!e && r->action == CIUKI_RESIZE_CANCEL) {
        e = RESIZE_IO(fatresize_cancel(dev));
    } else if (!e && r->action == CIUKI_RESIZE_SCHEDULE) {
        e = RESIZE_IO(fatresize_schedule(dev, &q, res));
        if (klog) klog("[resize] scheduled disk=%u %u+%u -> %u+%u result=%d", disk, r->start, r->sectors,
                       r->new_start, r->new_sectors, e);
    } else if (!e && r->action == CIUKI_RESIZE_APPLY) {
        if (system) { r->flags |= CIUKI_RESIZE_RESTART; e = -FS_EBUSY; }
        if (!e && v) {
            vfs_reserve_locked(&s->vfs, vfs_drive_mask(d));
            bool busy = v->formatting || s->vfs.transaction_users[d] || vfs_identity_busy(&s->vfs, &v->fat) ||
                        storage_volume_pagefile(s, &v->fat) || v->fat.census;
            for (unsigned i = 0; !busy && i < VFS_TABLES; i++)
                if (s->vfs.tables[i] && s->vfs.tables[i]->cwd_cluster[d]) busy = true;
            if (busy) { r->flags |= CIUKI_RESIZE_RESTART; e = -FS_EBUSY; }
            if (!e) e = vfs_detach_locked(&s->vfs, d); /* open files refuse; clean unmount */
            if (e == -FS_EBUSY) r->flags |= CIUKI_RESIZE_RESTART;
            if (!e) {
                /* Forget the record; it is published again below. */
                *saved = *v;
                fat_census_end(&v->fat);
                cache_invalidate(&s->cache, &v->io, true);
                memset(v, 0, sizeof(*v));
            }
        }
        if (!e) {
            status.disk = disk; status.abort_requested = 0; status.percent = 0;
            __atomic_store_n(&status.active, 1, __ATOMIC_RELEASE);
            e = RESIZE_IO(fatresize_run(dev, &q, &services, res));
            __atomic_store_n(&status.active, 0, __ATOMIC_RELEASE);
            log_result("online", disk, res);
            if (d) {
                /* Publish again: the new extent, or the old one after a refusal. */
                struct partition_table *after = t;
                int scan = RESIZE_IO(partition_scan(dev, after));
                uint64_t start = e ? r->start : r->new_start, count = e ? r->sectors : r->new_sectors;
                for (unsigned i = 0; !scan && i < after->count; i++) {
                    struct partition *np = &after->entries[i];
                    if (np->start != start || np->count != count) continue;
                    uint32_t reasons = 0;
                    int published = RESIZE_IO(storage_writer_start(s));
                    if (!published) published = storage_publish_locked(s, disk, d, np, &reasons);
                    if (!published) { s->volumes[d].partition = i + 1; r->drive = d; }
                    else if (klog) klog("[resize] republish drive=%c result=%d", 'A' + d, published);
                    break;
                }
            }
        }
    } else if (!e) e = -FS_EINVAL;
    if (res && res->reason[0]) copy_text(r->reason, sizeof(r->reason), res->reason);
    r->result = e;
    fs_page_free(saved); fs_page_free(res); fs_page_free(t);
    return e;
}
