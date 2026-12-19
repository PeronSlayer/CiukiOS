#include <ciuki/system_settings.h>
/* Read first, then enable writing explicitly. FAT mount/ownership rules:
 * https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf
 * See tests/host/fs/STORAGE-VALIDATION.md for integration decisions.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/storage.h>
#include "../drivers/isomount.h"
#pragma weak optical_images_stop
#pragma weak optical_images_destroy
#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
#include "native_layout.h"
/* fx-usbstick round 4: the exfatprogs 1.4.5 mkfs.exfat port (fs/exfat/mkfs);
 * kernels and fixtures without it offer no exFAT FORMAT. */
#include "exfat/exfat_mkfs_bridge.h"
#pragma weak exfat_mkfs_run
bool native_migrate_hold(void) __attribute__((weak));
#ifdef FS_HOST
/* Hosted stdlib/time also define ABI clock/wait macros (disklease.c). */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
#else
#include <ciuki/abi.h>
#endif
#include <ciuki/kernel.h>
#include <ciuki/bootlog.h>
#pragma weak bootlog_activate
#pragma weak bootlog_bind_writer
#include <ciuki/blackbox.h>
#pragma weak blackbox_bind
#pragma weak blackbox_flush
#pragma weak blackbox_checkpoint
#pragma weak blackbox_reset
#pragma weak blackbox_capture
#pragma weak blackbox_serial_replay
#pragma weak blackbox_flusher_start
#pragma weak blackbox_flush_request
/* G14 boot status (core/bootstat.c): sector 9 of the same partition. */
#include <ciuki/bootstat.h>
#ifndef FS_HOST
#include "scandisk.h"
#else
/* fx-sshdisk: the offline repair is host-tested; fixtures without the
 * engine link it as an absent weak symbol. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "scandisk.h"
#pragma clang diagnostic pop
#pragma weak scandisk_run
#endif
#pragma weak bootstat_bind
#pragma weak bootstat_service
#pragma weak bootstat_reset
#include <ciuki/init.h>
#include <ciuki/vfs_hooks.h>
#include <ciuki/reboot.h>
#include <ciuki/pager.h>
#include "pagefile.h"
/* Fixtures that link mount.c without the adapter keep RAM-only commit. */
#pragma weak pagefile_init
#pragma weak pagefile_backend
#pragma weak pagefile_detach
#pragma weak pagefile_reattach
#pragma weak pagefile_close
/* f9-01: fs/cdview.c; harnesses without it never enter Setup mode. */
#pragma weak cdview_probe
#pragma weak cdview_bind
#pragma weak cdview_release
#pragma weak cdview_verify_volume
#ifndef FS_HOST
#include <ciuki/ata.h>
#include <ciuki/sync.h>
#include <ciuki/task.h>
#else
#include <time.h>
#endif
/* fx-usbstick: removable NTFS sticks reference ntfs_ops from add_removable;
 * transport-only harnesses (tests/host/usb) link no NTFS driver. Weak before
 * the first use, so every reference in this file is weak. */
#pragma weak ntfs_ops

static struct storage *system_storage;
static struct system_storage_buffers {struct storage system;struct ciuki_scandisk reports[26];} *system_storage_backing;
int storage_reserve(void)
{
    if (system_storage) return 0;
    struct system_storage_buffers *storage=kpages_alloc(sizeof(*storage));
    if (!storage) return -FS_ENOMEM;
    system_storage_backing=storage;system_storage=&storage->system;
    return 0;
}
/* fx-emptydrive: floppy drives found before storage_setup; it reserves them. */
static uint8_t floppy_reserve_pending;
/* The canonical storage instance owns the hardware sweep. Keep its cursor
 * ledger private here, without changing the frozen storage/VFS interfaces. */
static uint64_t system_sweep_writes;
static struct storage_volume *cursor_volume;
static int volume_flush(struct blkdev *);
static int volume_read(struct blkdev *,uint64_t,uint32_t,void *);
static int volume_write(struct blkdev *, uint64_t, uint32_t, const void *);
/* One pagefile per boot, on the configured fixed FAT volume. It remains
 * an active volume dependency through shutdown and standby. */
static struct pagefile *pagefile_storage;
#define system_pagefile (*pagefile_storage)
int pagefile_reserve(void)
{
    if (pagefile_storage) return 0;
    pagefile_storage=kpages_alloc(sizeof(*pagefile_storage));
    return pagefile_storage ? 0 : -FS_ENOMEM;
}
static char system_pagefile_path[32];
struct pagefile *storage_pagefile(void) { return pagefile_storage && system_pagefile.vfs ? &system_pagefile : 0; }
static bool pagefile_on(const struct storage *s, const struct fat_volume *fat)
{ return pagefile_storage && s && system_pagefile.vfs==&s->vfs && (!fat || system_pagefile.volume==fat); }
int storage_pagefile_bind(struct storage *s, unsigned d, const char *path)
{
    if (!pagefile_storage) return -FS_ENOMEM;
    struct storage_volume *v=storage_volume(s,d);
    /* Writable fixed FAT only: never removable, optical or NTFS media. */
    const char *reason=!v ? "absent" : v->error ? "error" : v->removable ? "removable" :
        !v->fat.mounted ? "unmounted" : v->fat.readonly ? "readonly" : !v->part.parent ? "unbound" : 0;
    if (reason) {
        klog("[pager] volume drive=%c usable=0 reason=%s commit=ram",'A'+(d<26?d:0),reason);
        return -FS_EROFS;
    }
    if (system_pagefile.vfs) return -FS_EBUSY;
    if (!pagefile_init || !&pagefile_backend) return -FS_EOPNOTSUPP;
    int e=pagefile_init(&system_pagefile,&s->vfs,d,path,blkpart_device(&v->part));
    if (!e && pager_attach) e=pager_attach(&pagefile_backend,&system_pagefile);
    if (e) memset(&system_pagefile,0,sizeof(system_pagefile));
    return e;
}

bool storage_volume_pagefile(const struct storage *s, const struct fat_volume *fat)
{ return pagefile_on(s,fat); }

uint64_t storage_sweep_writes(const struct storage_volume *v)
{
    return system_storage && v == &system_storage->volumes[2] ? system_sweep_writes : 0;
}

static struct blkdev *refresh_volume(struct storage_volume *v)
{
    /* Setup C: may have cached FAT/data blocks when the optical service
     * observes a replacement. Check its view before any cache hit. This
     * check issues no I/O but may wait for an in-flight CD-view reader.
     * Namespace-owned hints use lookup_cache_current() instead. */
    if (v->optical && v->part.parent && v->part.parent->media_check)
        (void)v->part.parent->media_check(v->part.parent);
    struct blkdev *p = blkpart_device(&v->part);
    if (!p) return 0;
    v->io.quarantined = p->quarantined;
    v->io.media_generation = p->media_generation;
    v->io.logical_block_size = p->logical_block_size; /* fx-usbstick r2 (I1) */
    v->io.write_cache_state = p->write_cache_state;
    v->io.write = !v->conversion && p->write ? volume_write : 0;
    v->io.flush = !v->conversion && p->flush ? volume_flush : 0;
    return p;
}
/* Expose geometry to the private layout journal and Setup cluster query.
 * Using request_parent on v->io itself would bypass volume_write's
 * gate/trace in blkdev_request. */
struct blkdev *fat_layout_backing_device(struct blkdev *d)
{
    return d && d->read==volume_read ? refresh_volume(d->ctx) : 0;
}

/* fx-bc-ntfsw: the NTFS view forwards writes and flushes only where a
 * read-write mount is allowed (never in Setup mode) and the parent has
 * them; its write-cache state follows the parent, so blkdev_durable() on
 * the view decides the mount mode exactly as for the physical disk. */
static int ntfs_write(struct blkdev *, uint64_t, uint32_t, const void *);
static int ntfs_flush(struct blkdev *);
static struct blkdev *refresh_ntfs(struct storage_ntfs *n)
{
    struct blkdev *p = blkpart_device(&n->part);
    if (p) {
        n->io.quarantined = p->quarantined;
        n->io.media_generation = p->media_generation;
        n->io.logical_block_size = p->logical_block_size; /* fx-usbstick r2 (I1) */
        n->io.write_cache_state = p->write_cache_state;
        n->io.write = n->writable_allowed && p->write ? ntfs_write : 0;
        n->io.flush = n->writable_allowed && p->flush ? ntfs_flush : 0;
    }
    return p;
}

static void refresh_cache(void *ctx, struct blkdev *dev)
{
    struct storage *s = ctx;
    for (unsigned d = 0; d < 26; d++)
        if (dev == &s->volumes[d].io) { refresh_volume(&s->volumes[d]); return; }
    for (unsigned i = 0; i < STORAGE_NTFS; i++)
        if (dev == &s->ntfs[i].io) { refresh_ntfs(&s->ntfs[i]); return; }
}

/* Namespace-owned hint checks must not enter refresh_volume(): the Setup
 * CD's media_check mutex is also held across optical transport. Compare
 * only published scalars; a stale view is refreshed by the normal I/O path. */
static bool lookup_part_current(struct blkdev *dev, const struct blkpart *part)
{
    const struct blkdev *p=part->parent;
    return p && !p->quarantined && !part->block.quarantined &&
        dev->media_generation==p->media_generation &&
        part->block.media_generation==p->media_generation;
}
static bool lookup_cache_current(void *ctx, struct blkdev *dev)
{
    const struct storage *s=ctx;
    for (unsigned d=0;d<26;d++) if (dev==&s->volumes[d].io) {
        const struct storage_volume *v=&s->volumes[d];
        if (!lookup_part_current(dev,&v->part)) return false;
        if (v->optical) {
            const struct cdview *cd=&s->boot_cd;
            return cd->bound && !cd->detached && v->part.parent==&cd->dev &&
                cd->parent && !cd->parent->quarantined &&
                cd->parent->media_generation==cd->generation;
        }
        return true;
    }
    for (unsigned i=0;i<STORAGE_NTFS;i++) if (dev==&s->ntfs[i].io)
        return lookup_part_current(dev,&s->ntfs[i].part);
    return true; /* refresh_cache is also a no-op for direct devices */
}

static int volume_read(struct blkdev *dev, uint64_t lba, uint32_t count, void *buf)
{
    struct storage_volume *v = dev->ctx;
    struct blkdev *p = refresh_volume(v);
    int e = blkdev_range(p, lba, count);
    if (!e) {
        v->reads += count;
        e = v->conversion ? fat_convert_view_read(v->conversion,lba,count,buf) : p->read(p,lba,count,buf);
    }
    refresh_volume(v);
    return e;
}
static int volume_write(struct blkdev *dev, uint64_t lba, uint32_t count, const void *buf)
{
    struct storage_volume *v = dev->ctx;
    struct blkdev *p = refresh_volume(v);
    int e = blkdev_range(p, lba, count);
    if (!e && (v->conversion || !v->read_gate || !blkdev_durable(p))) e = -FS_EROFS;
    if (!e) {
        v->writes += count;
        if (v == cursor_volume && system_storage && v == &system_storage->volumes[2])
            system_sweep_writes += count;
        e = p->write(p, lba, count, buf);
    } else v->refused++;
    refresh_volume(v);
    if (v->trace) v->trace(v, 'W', lba, e);
    return e;
}
static int volume_flush(struct blkdev *dev)
{
    struct storage_volume *v = dev->ctx;
    struct blkdev *p = refresh_volume(v);
    if (v->conversion) return -FS_EROFS;
    if (p->quarantined) return -FS_EQUARANTINED;
    if (!p->flush) return -FS_EOPNOTSUPP;
    v->flushes++;
    int e = p->flush(p);
    refresh_volume(v);
    if (v->trace) v->trace(v, 'B', 0, e);
    return e;
}

static int ntfs_read(struct blkdev *dev, uint64_t lba, uint32_t count, void *buf)
{
    struct storage_ntfs *n = dev->ctx;
    struct blkdev *p = refresh_ntfs(n);
    int e = blkdev_range(p, lba, count);
    if (!e) { n->reads += count; e = p->read(p, lba, count, buf); }
    refresh_ntfs(n);
    return e;
}
/* Counted forwarding; refused unless a read-write NTFS mount is allowed. */
static int ntfs_write(struct blkdev *dev, uint64_t lba, uint32_t count, const void *buf)
{
    struct storage_ntfs *n = dev->ctx; n->writes += count;
    struct blkdev *p = refresh_ntfs(n);
    int e = blkdev_range(p, lba, count);
    if (!e && (!n->writable_allowed || !blkdev_durable(p))) e = -FS_EROFS;
    if (!e) e = p->write(p, lba, count, buf);
    refresh_ntfs(n);
    return e;
}
static int ntfs_flush(struct blkdev *dev)
{
    struct storage_ntfs *n = dev->ctx; n->flushes++;
    struct blkdev *p = refresh_ntfs(n);
    if (!n->writable_allowed || !p || !p->flush) return -FS_EROFS;
    if (p->quarantined) return -FS_EQUARANTINED;
    int e = p->flush(p); refresh_ntfs(n); return e;
}
static int ntfs_media(struct blkdev *dev)
{
    struct storage_ntfs *n = dev->ctx; refresh_ntfs(n);
    return n->io.quarantined ? -FS_EQUARANTINED : 0;
}

int storage_setup(struct storage *s, size_t bytes)
{
    if (!s) return -FS_EINVAL;
    if (s == system_storage) system_sweep_writes = 0;
    memset(s, 0, sizeof(*s));
    int e = cache_init(&s->cache, bytes);
    if (e) return e;
    s->cache.refresh = refresh_cache; s->cache.refresh_ctx = s;
    s->cache.lookup_current = lookup_cache_current;
    /* fx-dosclose round 2: FAT16/FAT32 volumes record write faults in FAT[1]
     * and stay writable (Windows 98 VFAT/VCACHE model). */
    s->cache.write_faults = true;
    vfs_init(&s->vfs);
    s->next_drive = 3; s->ready = true;
    if (s == system_storage) {
        /* fx-emptydrive: floppy drives the controller found first own A:/B:. */
        uint8_t pending = __atomic_exchange_n(&floppy_reserve_pending, 0, __ATOMIC_ACQ_REL);
        for (unsigned d = 0; d < 2; d++) if (pending & (1u << d)) s->vfs.slot_type[d] = VFS_SLOT_FLOPPY;
    }
    return 0;
}
static bool fat_partition(uint8_t type)
{
    return type == 1 || type == 4 || type == 6 || type == 0x0b || type == 0x0c || type == 0x0e;
}
/* An MBR type 07h partition that carries an NTFS boot sector gets a drive
 * letter and a read-only mount. Other type 07h contents (exFAT, HPFS) were
 * never mounted and still consume no letter. */
/* fx-ntfsreparse: the Windows mount manager names an MBR basic volume by a
 * 12-byte unique ID, the disk signature (MBR offset 440) followed by the
 * partition's starting byte offset, both little-endian (winreg-kb
 * "Mounted devices", HKLM\SYSTEM\MountedDevices; ReactOS mountmgr keeps
 * the same IDs in each volume's remote database). A volume GUID link is
 * mapped back to a letter through it (vfs_link_locked). */
static unsigned mbr_unique_id(uint32_t signature, const struct partition *part, uint8_t id[12])
{
    uint64_t offset = part->start * 512u;
    fs_wr32(id, signature);
    fs_wr32(id + 4, (uint32_t)offset); fs_wr32(id + 8, (uint32_t)(offset >> 32));
    return 12;
}
static int ntfs_add(struct storage *s, unsigned disk, unsigned partition, struct blkdev *dev, const struct partition *part,
                    const uint32_t *signature)
{
    unsigned slot = 0;
    while (slot < STORAGE_NTFS && s->ntfs[slot].present) slot++;
    if (slot == STORAGE_NTFS) return -FS_ENOSPC;
    struct storage_ntfs *n = &s->ntfs[slot];
    memset(n, 0, sizeof(*n));
    int e = blkpart_init(&n->part, dev, part);
    if (e) { memset(n, 0, sizeof(*n)); return e; }
    n->writable_allowed = !s->setup_mode;
    n->io = (struct blkdev){ .read = ntfs_read, .write = ntfs_write, .flush = ntfs_flush, .media_check = ntfs_media,
        .capacity = part->count, .sector_size = 512, .write_cache_state = BLKDEV_CACHE_UNKNOWN, .ctx = n };
    refresh_ntfs(n);
    e = ntfs_ops.probe(&s->cache, &n->io, 0);
    if (e == -FS_EINVAL) { cache_invalidate(&s->cache, &n->io, true); memset(n, 0, sizeof(*n)); return 0; }
    if (s->next_drive >= 26) { cache_invalidate(&s->cache, &n->io, true); memset(n, 0, sizeof(*n)); return -FS_ENOSPC; }
    n->present = true; n->disk = disk; n->partition = partition; n->drive = s->next_drive++;
    if (signature) n->unique_id_length = (uint8_t)mbr_unique_id(*signature, part, n->unique_id);
    n->error = e;
    if (!e) storage_ntfs_mount(s, slot);
    return 0;
}
/* Namespace held. Editor/Setup leases reserve a physical device against
 * new mounts for their entire lifetime, including every unlocked I/O. */
static bool disk_mount_reserved(const struct storage *s,const struct blkdev *dev)
{
    for (unsigned i=0;dev && i<STORAGE_DISKS;i++) {
        const struct storage_lease *l=&s->raw[i].lease;
        if (s->raw[i].dev==dev && (l->state==CIUKI_DISK_LEASE_HELD ||
            l->state==CIUKI_DISK_LEASE_PUBLISHED || l->io_active)) return true;
    }
    return false;
}
int storage_ntfs_mount(struct storage *s, unsigned slot)
{
    if (!s || !s->ready || s->stopped || slot >= STORAGE_NTFS || !s->ntfs[slot].present) return -FS_EINVAL;
    struct storage_ntfs *n = &s->ntfs[slot];
    vfs_lock(&s->vfs,0);
    if (!n->present || n->mounting || disk_mount_reserved(s,n->part.parent)) { vfs_unlock(&s->vfs); return -FS_EBUSY; }
    for (unsigned d=3;d<26;d++) if (s->vfs.ro_volumes[d]==&n->ro) { vfs_unlock(&s->vfs); return -FS_EBUSY; }
    if (n->ro.mounted) { vfs_unlock(&s->vfs); return -FS_EBUSY; }
    unsigned d = n->drive;
    if (d < 3 || d >= 26 || vfs_letter_taken(&s->vfs, d)) {
        d = 3; while (d < 26 && vfs_letter_taken(&s->vfs, d)) d++;
        if (d >= 26) { n->error=-FS_ENOSPC; vfs_unlock(&s->vfs); return n->error; }
    }
    vfs_reserve_locked(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
    if (s->stopped || !n->present || n->ro.mounted || n->mounting || disk_mount_reserved(s,n->part.parent) ||
        vfs_drive_present(&s->vfs,d)) { vfs_unlock(&s->vfs); return -FS_EBUSY; }
    n->mounting=true;
    n->drive=d; /* also serializes concurrent preparation of this slot */
    refresh_ntfs(n);
    int e = VFS_IO(&s->vfs,fs_ro_mount(&n->ro, &ntfs_ops, &s->cache, &n->io, 0, n->io.capacity));
    if (!e) e = vfs_attach_ro_locked(&s->vfs, d, &n->ro);
    if (!e) vfs_volume_id_set_locked(&s->vfs, d, n->unique_id, n->unique_id_length);
    if (e && n->ro.mounted) VFS_IO_VOID(&s->vfs,fs_ro_unmount(&n->ro));
    n->mounting=false;
    n->error = e;
    vfs_unlock(&s->vfs); return e ? e : (int)d;
}
int storage_ntfs_unmount(struct storage *s, unsigned slot)
{
    if (!s || !s->ready || slot >= STORAGE_NTFS || !s->ntfs[slot].present) return -FS_EINVAL;
    struct storage_ntfs *n = &s->ntfs[slot];
    for (;;) {
        vfs_lock(&s->vfs,0); unsigned d=n->drive;
        vfs_reserve_locked(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
        if (n->drive==d) break;
        vfs_unlock(&s->vfs);
    }
    if (!n->ro.mounted) { vfs_unlock(&s->vfs); return 0; }
    for (unsigned d = 3; d < 26; d++) if (s->vfs.ro_volumes[d] == &n->ro) {
        int e=vfs_detach_locked(&s->vfs,d); vfs_unlock(&s->vfs); return e;
    }
    VFS_IO_VOID(&s->vfs,fs_ro_unmount(&n->ro)); vfs_unlock(&s->vfs);
    return 0;
}
/* A boot scan owns its partition metadata until all fixed disks have been
 * enumerated. One allocation fits the small heap; no large kernel stack. */
struct boot_disk_scan {
    struct partition_table table;
    uint32_t boot_start,boot_count;
    uint32_t signature; /* fx-ntfsreparse: MBR disk signature (unique IDs) */
    bool superfloppy;
    bool eligible[PARTITION_MAX];
};
_Static_assert(sizeof(struct boot_disk_scan)<=KHEAP_MAX_REQUEST,"boot disk scan must fit the small heap");
static int scan_disk(struct storage *s,unsigned disk,struct blkdev *dev,struct boot_disk_scan *scan,bool classify)
{
    s->disks[disk]=true;s->raw[disk].dev=dev;
    int e = partition_scan(dev, &scan->table);
    if (e && (disk==s->system_disk || e != -FS_EINVAL)) return s->disk_errors[disk] = e;
    uint8_t mbr[512];
    int read = dev->read(dev, 0, 1, mbr);
    if (read) return s->disk_errors[disk] = read;
    /* Nonboot whole-disk FAT volumes have no partition table. The header
     * only selects the candidate; fat_mount performs every BPB/scan check.
     * Never hide GPT, EBR limits or issued I/O errors behind this fallback.
     * Microsoft FAT spec: Boot Sector/BPB and FAT Type Determination. */
    scan->superfloppy = disk!=s->system_disk && !scan->table.count && !scan->table.ebr_reads && fs_rd16(mbr + 510) == 0xaa55 &&
        fs_rd16(mbr + 11) == 512 && (mbr[0] == 0xe9 || (mbr[0] == 0xeb && mbr[2] == 0x90));
    if (scan->superfloppy) {
        scan->table.count = 1;
        scan->table.entries[0] = (struct partition){ .start = 0, .count = dev->capacity };
    } else if (e) return s->disk_errors[disk] = e;
    scan->boot_start=fs_rd32(mbr+454);scan->boot_count=fs_rd32(mbr+458);
    scan->signature=fs_rd32(mbr+440);
    for(unsigned i=0;i<scan->table.count;i++) {
        const struct partition *p=&scan->table.entries[i];
        scan->eligible[i]=scan->superfloppy || fat_partition(p->type);
        /* Type 07h also contains HPFS/exFAT. As in ntfs_ops.probe, only
         * an NTFS signature may nominate a primary for the first pass. */
        if(classify && p->type==7) {
            int probe=dev->read(dev,p->start,1,mbr);
            if(probe)return s->disk_errors[disk]=probe;
            scan->eligible[i]=!memcmp(mbr+3,"NTFS    ",8) && fs_rd16(mbr+510)==0xaa55;
        }
    }
    return 0;
}
static int add_scanned_partition(struct storage *s,unsigned disk,struct blkdev *dev,
                                 struct boot_disk_scan *scan,unsigned i)
{
    struct partition *part=&scan->table.entries[i];int e;
    if (!scan->superfloppy && part->type == 0x07) {
        e = ntfs_add(s, disk, i + 1, dev, part, &scan->signature);
        if (e) return s->disk_errors[disk] = e;
        return 0;
    }
    if (!scan->superfloppy && !fat_partition(part->type)) return 0;
    /* f9-01: in Setup mode C: is the boot CD's image; disk 0 is data. */
    bool boot = !s->setup_mode && disk==s->system_disk && !part->logical && part->start == scan->boot_start && part->count == scan->boot_count;
    /* Raw replay precedes FAT scanning and every writable activation. */
    unsigned d = boot ? 2 : s->next_drive++;
    if (d >= 26) return s->disk_errors[disk] = -FS_ENOSPC;
    struct storage_volume *v = &s->volumes[d];
    v->present = true; v->drive = d; v->disk = disk; v->partition = scan->superfloppy ? 0 : i + 1;
    e = blkpart_init(&v->part, dev, part);
    if (e) { v->error = e; return 0; }
    v->io = (struct blkdev){ .read = volume_read, .write = volume_write,
        .capacity = part->count, .sector_size = 512, .ctx = v };
    refresh_volume(v);
    /* G29b: a committed conversion locator blocks ordinary FAT parsing.
     * Replay is idempotent and must precede dirty-volume recovery. */
    e = scan->superfloppy ? 0 : s->setup_mode ?
        fat_convert_view_open(dev,part->start,part->count,&v->conversion) :
        fat_convert_recover(dev,part->start,part->count);
    refresh_volume(v);
    bool pending=false;
    if (!e && boot) e=fat_convert_boot_pending(dev,part->start,part->count,&pending);
    if (!e) e = fat_mount_lazy(&v->fat, &s->cache, &v->io, 0, part->count);
    if (!e && pending) {
        int conversion=fat_convert_boot(&v->fat,dev,part->start);
        fat_census_end(&v->fat);
        cache_invalidate(&s->cache,&v->io,true);
        e=conversion;
        if (conversion && !fat_convert_boot_cancel(dev,part->start)) e=0;
        if (!e) e=fat_mount(&v->fat,&s->cache,&v->io,0,part->count,false);
        klog("[storage] boot FAT32 conversion result=%d mount=%d",conversion,e);
    }
    /* fx-t23logs D3: a large FAT32 whose last session ended cleanly is
     * trusted as Windows 98 trusts it (FAT[1] clean, FSInfo's free count):
     * writable at the boot services with no census and no ScanDisk notice.
     * A dirty or hard-error volume keeps the census, and the loader's
     * scheduled check still runs (boot_scandisk). */
    if (!e && v->fat.mount_pending && !s->setup_mode) (void)fat_trust_clean(&v->fat);
    if (!e && boot && s==system_storage && blackbox_bind)
        blackbox_bind(dev,part->start,part->count,blackbox_serial_replay);
    if (!e && boot && s==system_storage && bootstat_bind && v->fat.type==32) {
        int status=bootstat_bind(dev,part->start,part->count);
        if (status) klog("[bootstat] unavailable error=%d",status);
    }
    v->writes_before_gate = v->writes;
    if (!e) {
        v->read_gate = !(v->fat.ro_reasons & ~(FAT_RO_REQUEST | FAT_RO_DURABILITY | FAT_RO_DIRTY | FAT_RO_LOST | FAT_RO_IO_FLAG |
            (v->conversion ? FAT_RO_WRITE_PROTECTED : 0)));
        if (v->read_gate) v->read_sequence = ++s->sequence;
        e = vfs_attach(&s->vfs, d, &v->fat);
        if (!e && !scan->superfloppy) {
            uint8_t id[12]; unsigned k = mbr_unique_id(scan->signature, part, id);
            vfs_lock(&s->vfs,0); vfs_volume_id_set_locked(&s->vfs, d, id, k); vfs_unlock(&s->vfs);
        }
    }
    v->error = e;
    return 0;
}
int storage_add_disk(struct storage *s,unsigned disk,struct blkdev *dev)
{
    if(!s || !s->ready || s->stopped || disk>=STORAGE_DISKS || !dev || s->disks[disk])return -FS_EINVAL;
    struct boot_disk_scan scan;int e=scan_disk(s,disk,dev,&scan,false);
    for(unsigned i=0;!e && i<scan.table.count;i++)e=add_scanned_partition(s,disk,dev,&scan,i);
    return e;
}
/* IO.SYS order (Microsoft Q51978): a primary on each physical disk,
 * logical drives on each disk, then additional primaries. Optical and
 * removable enumeration follows this complete fixed-disk pass. */
/* fx-diskresize (fs/storage_resize.c): an interrupted or scheduled resize
 * completes before the disk's table is read for mounting. */
void storage_resize_boot(struct storage *, unsigned, struct blkdev *) __attribute__((weak));
void resize_program_source(struct blkdev *) __attribute__((weak));
/* Match the volume the loader actually read through BIOS DL. Numbers from
 * BIOS and ATA enumeration are intentionally never compared. No write here. */
static int resolve_boot_disk(struct storage *s,struct blkdev *const devices[STORAGE_DISKS])
{
    if(s->setup_mode || !s->boot_identity)return 0;
    if(!s->boot_partition_count || !s->boot_partition_start)return -FS_EINVAL;
    unsigned found=STORAGE_DISKS;
    for(unsigned d=0;d<STORAGE_DISKS;d++)if(devices[d]) {
        struct blkdev *dev=devices[d];uint8_t sector[512];
        if(dev->sector_size!=512)continue;
        int e=dev->read(dev,0,1,sector);
        if(e) { s->disk_errors[d]=e;continue; }
        if(fs_rd16(sector+510)!=0xaa55 || fs_rd32(sector+440)!=s->boot_signature ||
           fs_rd32(sector+454)!=s->boot_partition_start || fs_rd32(sector+458)!=s->boot_partition_count)continue;
        struct fat_convert_view *view=0;
        e=fat_convert_view_open(dev,s->boot_partition_start,s->boot_partition_count,&view);
        if(!e)e=view ? fat_convert_view_read(view,0,1,sector) : dev->read(dev,s->boot_partition_start,1,sector);
        fat_convert_view_close(view);
        if(e) { s->disk_errors[d]=e;continue; }
        if(fs_rd16(sector+510)!=0xaa55 || fs_rd16(sector+11)!=512 || fs_rd32(sector+(fs_rd16(sector+22) ? 39 : 67))!=s->boot_volume_id)continue;
        if(found!=STORAGE_DISKS)return -FS_EINVAL; /* cloned identity: ambiguous */
        found=d;
    }
    if(found==STORAGE_DISKS)return -FS_ENXIO;
    s->system_disk=found;
    return 0;
}
int storage_add_disks(struct storage *s,struct blkdev *const devices[STORAGE_DISKS])
{
    if(!s || !s->ready || s->stopped || !devices)return -FS_EINVAL;
    int identity=resolve_boot_disk(s,devices);if(identity)return identity;
    /* fx-isoresize + fx-isosata: FATRESZ is read from the disk the loader
     * booted from (resolved above), not from slot 0; none when ambiguous. */
    if(resize_program_source)resize_program_source(s->system_disk<STORAGE_DISKS ? devices[s->system_disk] : 0);
    if(storage_resize_boot)for(unsigned d=0;d<STORAGE_DISKS;d++)if(devices[d] && !s->disks[d])storage_resize_boot(s,d,devices[d]);
    struct boot_disk_scan *scans[STORAGE_DISKS]={0};unsigned primary[STORAGE_DISKS];
    int error=0;
    for(unsigned d=0;d<STORAGE_DISKS;d++)if(devices[d]) {
        if(s->disks[d]){error=-FS_EINVAL;goto done;}
        scans[d]=fs_alloc(sizeof(*scans[d]));if(!scans[d]){error=-FS_ENOMEM;goto done;}
    }
    for(unsigned d=0;d<STORAGE_DISKS;d++)if(scans[d]) {
        struct boot_disk_scan *scan=scans[d];primary[d]=PARTITION_MAX;
        if(scan_disk(s,d,devices[d],scan,true))continue;
        for(unsigned pass=0;pass<2 && primary[d]==PARTITION_MAX;pass++)
            for(unsigned i=0;i<scan->table.count;i++) {
                const struct partition *p=&scan->table.entries[i];
                if(!p->logical && scan->eligible[i] && (pass || p->bootable)) {
                    primary[d]=i;break;
                }
            }
        /* The verified boot disk supplies C: from MBR entry 1, regardless of active bits. */
        if(!s->setup_mode && d==s->system_disk)for(unsigned i=0;i<scan->table.count;i++) {
            const struct partition *p=&scan->table.entries[i];
            if(!p->logical && p->start==scan->boot_start && p->count==scan->boot_count && fat_partition(p->type))primary[d]=i;
        }
    }
    for(unsigned phase=0;phase<3;phase++)for(unsigned d=0;d<STORAGE_DISKS;d++) {
        if(!scans[d] || s->disk_errors[d])continue;
        struct boot_disk_scan *scan=scans[d];
        for(unsigned i=0;i<scan->table.count;i++) {
            const struct partition *p=&scan->table.entries[i];
            bool selected=phase==0 ? i==primary[d] : phase==1 ? p->logical : !p->logical && i!=primary[d];
            if(selected && add_scanned_partition(s,d,devices[d],scan,i))break;
        }
    }
done:
    for(unsigned d=0;d<STORAGE_DISKS;d++)fs_free(scans[d]);
    return error;
}
/* f9-02 DISK_PUBLISH: mount primary partition 1 of a leased disk at the
 * reserved free letter d with the same read gate as storage_add_disk, then
 * open its write session (a dirty or lost-cluster volume is repaired by
 * fat_enable_write as at boot). Nothing is published on failure. Only the
 * lease path calls this; namespace lock held and d reserved by the caller. */
int storage_publish_locked(struct storage *s, unsigned disk, unsigned d,
                           const struct partition *part, uint32_t *reasons)
{
    if (!s || disk >= STORAGE_DISKS || !s->raw[disk].dev || d < 3 || d >= 26 || !part) return -FS_EINVAL;
    struct storage_volume *v = &s->volumes[d];
    if (s->stopped || v->present || vfs_drive_present(&s->vfs, d)) return -FS_EBUSY;
    memset(v, 0, sizeof(*v));
    v->drive = d; v->disk = disk; v->partition = 1;
    int e = blkpart_init(&v->part, s->raw[disk].dev, part);
    if (e) { memset(v, 0, sizeof(*v)); return e; }
    v->io = (struct blkdev){ .read = volume_read, .write = volume_write,
        .capacity = part->count, .sector_size = 512, .ctx = v };
    refresh_volume(v);
    cache_invalidate(&s->cache, &v->io, true);
    e = s->raw[disk].lease.partition_tool ?
        VFS_IO(&s->vfs, fat_mount_lazy(&v->fat, &s->cache, &v->io, 0, part->count)) :
        VFS_IO(&s->vfs, fat_mount(&v->fat, &s->cache, &v->io, 0, part->count, false));
    struct storage_lease *lease=&s->raw[disk].lease;
    if (!e && v->fat.mount_pending && lease->partition_tool && lease->formatted &&
        lease->format_start==part->start && lease->format_sectors==part->count &&
        lease->format_generation==s->raw[disk].dev->media_generation &&
        !(v->fat.ro_reasons&~FAT_RO_REQUEST)) {
        /* The same exclusive lease durably wrote both empty FATs, the
         * single root cluster and boot-last metadata. That construction
         * proves the empty volume without rereading millions of zeros.
         * No intervening raw data write or competing mount is authorized. */
        lease->formatted=false;
        fat_census_end(&v->fat);v->fat.mount_pending=false;v->fat.scan_deferred=false;
        v->fat.scan_complete=v->fat.scan_fast=true;
    }
    if (!e) {
        if (reasons) *reasons = v->fat.ro_reasons;
        v->writes_before_gate = v->writes;
        v->read_gate = !(v->fat.ro_reasons & ~(FAT_RO_REQUEST | FAT_RO_DURABILITY | FAT_RO_DIRTY | FAT_RO_LOST | FAT_RO_IO_FLAG));
        if (!v->read_gate || v->writes_before_gate) e = -FS_EROFS;
    }
    if (!e) {
        v->read_sequence = ++s->sequence; v->present = true;
        refresh_volume(v);
        v->write_requested=true;v->write_generation=v->io.media_generation;
        v->fat.skip_recovery=s->scandisk_skip;
        if (!v->fat.mount_pending) e = VFS_IO(&s->vfs, fat_enable_write(&v->fat));
    }
    if (!e) {
        if (!v->fat.readonly) v->write_sequence = ++s->sequence;
        e = vfs_attach_locked(&s->vfs, d, &v->fat);
    }
    if (e) {
        fat_census_end(&v->fat);
        v->fat.mounted = false;
        cache_invalidate(&s->cache, &v->io, true);
        memset(v, 0, sizeof(*v));
    }
    return e;
}
/* Preparation does not expose a FAT volume or hold shared storage locks
 * across device I/O. Only reservation/publication take the namespace lock. */
static int removable_lock(struct storage *s, bool (*cancel)(void *), void (*pause)(void *), void *ctx)
{
    if (!cancel) { vfs_lock(&s->vfs,0); return 0; }
    while (!cancel(ctx)) {
        if (fs_lock_try_take(&s->vfs.lock)) return 0;
        pause(ctx);
    }
    return -FS_EAGAIN;
}
int storage_add_removable(struct storage *s, struct blkdev *dev)
{ return storage_add_removable_bounded(s,dev,0,0,0); }
static int add_removable(struct storage *,struct blkdev *,bool (*)(void *),void (*)(void *),void *,unsigned);
int storage_add_removable_bounded(struct storage *s, struct blkdev *dev,
                                  bool (*cancel)(void *), void (*pause)(void *), void *ctx)
{ return add_removable(s,dev,cancel,pause,ctx,UINT32_MAX); }
int storage_add_blank_floppy(struct storage *s,struct blkdev *dev,unsigned drive)
{
    if (!s || !s->ready || s->stopped || !dev || drive>=2 || dev->sector_size!=512 ||
        !dev->capacity || dev->capacity>5760 || !dev->media_generation || dev->quarantined) return -FS_EINVAL;
    vfs_lock(&s->vfs,0);
    struct storage_volume *v=&s->volumes[drive];
    int e=v->present || v->formatting || v->fat.preparing || vfs_drive_present(&s->vfs,drive) ? -FS_EBUSY : 0;
    if (!e) {
        vfs_reserve_locked(&s->vfs,vfs_drive_mask(drive));
        if (v->present || v->formatting || v->fat.preparing || vfs_drive_present(&s->vfs,drive)) e=-FS_EBUSY;
    }
    if (!e) {
        cache_invalidate(&s->cache,&v->io,true);
        struct partition part={.count=dev->capacity}; e=blkpart_init(&v->part,dev,&part);
        if (!e) {
            v->io=(struct blkdev){.read=volume_read,.write=volume_write,.capacity=dev->capacity,.sector_size=512,.ctx=v};
            v->drive=drive; v->disk=UINT32_MAX; v->partition=0;
            v->present=v->removable=v->unformatted=true; v->safely_removed=false;
            v->fat.mounted=false; v->fat.preparing=false; v->fat.type=0; v->fat.spc=0; v->fat.media=0xf0; v->fat.volume_serial=0;
            memset(v->fat.volume_label,0,sizeof(v->fat.volume_label)); refresh_volume(v); namespace_changed();
        }
    }
    vfs_unlock(&s->vfs); return e;
}
int storage_add_floppy(struct storage *s, struct blkdev *dev, unsigned drive)
{ return drive<2 ? add_removable(s,dev,0,0,0,drive) : -FS_EINVAL; }
/* fx-usbstick: what a removable partition holds. MBR FAT system IDs are
 * FAT (fat_prepare_removable proves the BPB). Type 07h, a GPT Basic Data
 * partition and a table-less medium are classified by their boot sector:
 * exFAT (Microsoft exFAT specification 3.1.1-3.1.2: JumpBoot EB 76 90,
 * FileSystemName "EXFAT   ", signature 55AAh), NTFS ("NTFS    " OEM ID,
 * read through the existing NTFS path, f4-04/fx-bc-ntfsw), otherwise a FAT
 * boot sector (jump, 512 bytes per sector, as the superfloppy test below).
 * Windows gives a letter to a GPT Basic Data partition only, never to an
 * EFI System or other GPT type on removable media. exFAT needs the ported
 * driver; a kernel or fixture without it leaves the partition unmounted. */
extern const struct fs_ro_ops exfat_ops __attribute__((weak));
enum removable_kind { REMOVABLE_SKIP, REMOVABLE_FAT, REMOVABLE_EXFAT, REMOVABLE_NTFS };
/* fx-usbstick round 2 (I1): a FAT boot sector's bytes per sector, as
 * Linux v6.12 fs/fat/inode.c fat_read_bpb accepts them (512 to 4096); fat.c
 * mount_volume refuses one below the device's logical block. */
static bool fat_sector_size(uint16_t bps) { return bps==512 || bps==1024 || bps==2048 || bps==4096; }
static enum removable_kind removable_classify(const uint8_t *b, const struct partition *p, bool whole)
{
    bool signed_boot = fs_rd16(b + 510) == 0xaa55;
    if (!whole && !p->gpt && fat_partition(p->type)) return REMOVABLE_FAT;
    if (!whole && !p->gpt && p->type != 0x07) return REMOVABLE_SKIP;
    if (p->gpt && !p->basic_data) return REMOVABLE_SKIP;
    if (signed_boot && !memcmp(b + 3, "EXFAT   ", 8) && b[0] == 0xeb && b[1] == 0x76 && b[2] == 0x90)
        return &exfat_ops ? REMOVABLE_EXFAT : REMOVABLE_SKIP;
    if (signed_boot && !memcmp(b + 3, "NTFS    ", 8)) return &ntfs_ops ? REMOVABLE_NTFS : REMOVABLE_SKIP;
    if (!whole && !p->gpt) return REMOVABLE_SKIP; /* 07h: HPFS or unknown */
    if (signed_boot && fat_sector_size(fs_rd16(b + 11)) && (b[0] == 0xe9 || (b[0] == 0xeb && b[2] == 0x90))) return REMOVABLE_FAT;
    return REMOVABLE_SKIP;
}
/* Namespace held. A free storage_ntfs slot for a removable fs_ro volume. */
static struct storage_ntfs *removable_ro_slot(struct storage *s, struct blkdev *dev, const struct partition *p,
                                              const struct fs_ro_ops *ops, unsigned d, unsigned partition)
{
    unsigned slot = 0;
    while (slot < STORAGE_NTFS && (s->ntfs[slot].present || s->ntfs[slot].mounting || s->ntfs[slot].ro.mounted)) slot++;
    if (slot == STORAGE_NTFS) return 0;
    struct storage_ntfs *n = &s->ntfs[slot];
    /* fx-usbstick round 2: a slot freed by surprise removal or a media
     * change kept its lost cache state (cache_media_lost); the new medium
     * starts from a forgotten one, as a new media generation allows. */
    cache_invalidate(&s->cache, &n->io, true);
    memset(n, 0, sizeof(*n));
    if (blkpart_init(&n->part, dev, p)) { memset(n, 0, sizeof(*n)); return 0; }
    n->io = (struct blkdev){ .read = ntfs_read, .write = ntfs_write, .flush = ntfs_flush, .media_check = ntfs_media,
        .capacity = p->count, .sector_size = 512, .write_cache_state = BLKDEV_CACHE_UNKNOWN, .ctx = n };
    refresh_ntfs(n);
    n->present = true; n->removable = true; n->ops = ops; n->drive = d;
    n->disk = UINT32_MAX; n->partition = partition; n->writable_allowed = !s->setup_mode;
    return n;
}
static void removable_ro_release(struct storage *s, struct storage_volume *v)
{
    struct storage_ntfs *n = v->rofs;
    if (!n) return;
    cache_invalidate(&s->cache, &n->io, true);
    memset(n, 0, sizeof(*n));
    v->rofs = 0;
}
static const char *removable_fs_name(const struct storage_volume *v)
{
    return v->rofs && v->rofs->ops && v->rofs->ops->name ? v->rofs->ops->name : "fat";
}
/* fx-usbstick round 3: the partitions add_removable mounts from a removable
 * medium (or A:/B: when fixed<2): the MBR/GPT table, else one table-less
 * FAT or exFAT boot sector (superfloppy), else a blank medium (no 55AAh
 * signature), which keeps a letter without a mount. b receives block 0.
 * storage_removable_verify derives the same list again from the medium. */
static int removable_table(struct blkdev *dev, unsigned fixed, struct partition_table *table, uint8_t b[512],
                           bool *whole, bool *blank)
{
    /* fx-usbstick: removable media keep 32-bit MBR LBAs and GPT; A:/B:
     * keep the fixed-disk rules (a diskette never carries either). */
    int e=fixed<2 ? partition_scan(dev,table) : partition_scan_removable(dev,table);
    if (e && e!=-FS_EINVAL) return e;
    int r=dev->read(dev,0,1,b); if (r) return r;
    *whole=!table->count && !table->ebr_reads && fs_rd16(b+510)==0xaa55 &&
        ((fat_sector_size(fs_rd16(b+11)) && (b[0]==0xe9 || (b[0]==0xeb && b[2]==0x90))) ||
         (fixed>=2 && !memcmp(b+3,"EXFAT   ",8))); /* fx-usbstick: exFAT superfloppy (no BPB at 11) */
    if (*whole) { table->count=1; table->entries[0]=(struct partition){.count=dev->capacity}; e=0; }
    /* Blank superfloppies retain a letter without inventing a FAT mount.
     * A signed but malformed table is refused, never erased as blank media. */
    *blank=!table->count && !table->ebr_reads && fs_rd16(b+510)!=0xaa55;
    if (*blank) { table->count=1; table->entries[0]=(struct partition){.count=dev->capacity}; *whole=true; e=0; }
    if (fixed<2 && !*whole) return -FS_EINVAL;
    return e;
}
/* fx-usbstick round 3: struct storage_identity (storage.h). A source is a
 * volume's extent: its own cached view when mounted (start 0), the driver's
 * direct probe at the partition's start when verified. */
struct identity_src { struct blkdev *dev; uint64_t start, count; };
static int identity_read(const struct identity_src *src, uint64_t lba, uint32_t n, void *buf)
{
    if (lba>=src->count || n>src->count-lba) return -FS_EIO;
    return src->dev->read(src->dev,src->start+lba,n,buf);
}
/* Sector 0 of the source into b (512 bytes): boot0 when the caller already
 * read it for the mount (add_removable), else from the medium. */
static int identity_boot(const struct identity_src *src, const uint8_t *boot0, uint8_t *b)
{
    if (!boot0) return identity_read(src,0,1,b);
    memcpy(b,boot0,512);
    return 0;
}
/* The label search reads at most this much of the root directory, one
 * 512-byte sector per request: the snapshot runs inside the USB bind
 * (20 s deadline, single-sector publication reads, f1-62/f1-74), where 128
 * reads cost about 0.4 s on a full-speed UHCI stick. FastFAT has no such
 * bound (FatLocateVolumeLabel at mount and FatVerifyVolume walk the whole
 * root chain); a label past it is recorded unreadable on both sides, so a
 * mount and its verify still agree. Windows FORMAT, LABEL on a fresh
 * volume and mkfs.fat/mkfs.exfat put the label in the root's first entry. */
#define IDENTITY_DIR_SECTORS 128u
/* FastFAT FatSearchBufferForLabel over n sectors from lba: the first entry
 * whose attributes without ARCHIVE are VOLUME_ID and which is not deleted
 * (E5h); its 11 bytes with 05h read as E5h and trailing 00h/20h dropped.
 * Deviation: an entry starting with 00h ends the search of the directory
 * (Microsoft FAT specification section 6: "no allocated directory entries
 * after this one"), where FastFAT ends only the current cluster's buffer.
 * budget: IDENTITY_DIR_SECTORS left; spent, the label is unreadable. */
static int identity_fat_scan(struct storage_identity *id, const struct identity_src *src, uint64_t lba, uint64_t n,
                             uint8_t *b, bool *end, unsigned *budget)
{
    for (uint64_t i=0;i<n;i++) {
        if (!*budget) { id->label_state=STORAGE_LABEL_UNREADABLE; *end=true; return 0; }
        --*budget;
        int e=identity_read(src,lba+i,1,b); if (e) return e;
        for (unsigned at=0;at<512;at+=32) {
            const uint8_t *d=b+at;
            if (!d[0]) { *end=true; return 0; }
            if ((d[11]&(uint8_t)~0x20)!=0x08 || d[0]==0xe5) continue;
            unsigned len=11;
            memcpy(id->label,d,11); if (id->label[0]==0x05) id->label[0]=0xe5;
            while (len && (id->label[len-1]==0 || id->label[len-1]==0x20)) len--;
            id->label_state=STORAGE_LABEL_PRESENT; id->label_len=(uint8_t)len; *end=true;
            return 0;
        }
    }
    return 0;
}
/* FastFAT FatVerifyVolume: the boot sector's serial (FAT32 BS_VolID at 67,
 * FAT12/16 at 39) and BPB (bytes 11-35, FAT32 11-51; LargeSectors zeroed
 * when Sectors is set), then the root directory's label: FAT12/16's fixed
 * root region, FAT32's root cluster chain through the first FAT
 * (FatVerifyLookupFatEntry). A broken chain records the label unreadable. */
static int identity_fat(struct storage_identity *id, const struct identity_src *src, uint8_t *b, const uint8_t *boot0)
{
    int e=identity_boot(src,boot0,b); if (e) return e;
    uint32_t bps=fs_rd16(b+11), spc=b[13], reserved=fs_rd16(b+14), fats=b[16], entries=fs_rd16(b+17);
    uint32_t fat16=fs_rd16(b+22), fatsz=fat16 ? fat16 : fs_rd32(b+36), root_cluster=fs_rd32(b+44)&0x0fffffffu;
    uint64_t total=fs_rd16(b+19) ? fs_rd16(b+19) : fs_rd32(b+32);
    if (fs_rd16(b+510)!=0xaa55 || !fat_sector_size((uint16_t)bps) || !spc || (spc&(spc-1)) || !reserved || !fats ||
        !fatsz || !total) return -FS_EINVAL;
    bool fat32=!fat16;
    unsigned n=fat32 ? 41 : 25;
    memcpy(id->boot,b+11,n);
    if (fs_rd16(b+19)) memset(id->boot+21,0,4);
    memcpy(id->boot+n,b+(fat32 ? 67 : 39),4);
    id->boot_len=(uint8_t)(n+4); id->kind=STORAGE_IDENTITY_FAT;
    uint64_t k=bps/512, root=(reserved+(uint64_t)fats*fatsz)*k, roots=((uint64_t)entries*32+bps-1)/bps*k;
    uint64_t data=root+roots, cs=spc*k; total*=k;
    if (data>=total || total>src->count) { id->label_state=STORAGE_LABEL_UNREADABLE; return 0; }
    bool end=false;
    unsigned budget=IDENTITY_DIR_SECTORS;
    if (!fat32) return identity_fat_scan(id,src,root,roots,b,&end,&budget);
    uint64_t clusters=(total-data)/cs;
    while (!end) {
        if (root_cluster<2 || root_cluster-2>=clusters) { id->label_state=STORAGE_LABEL_UNREADABLE; break; }
        e=identity_fat_scan(id,src,data+(root_cluster-2)*cs,cs,b,&end,&budget); if (e || end) return e;
        uint64_t at=reserved*k*512+(uint64_t)root_cluster*4;
        e=identity_read(src,at/512,1,b); if (e) return e;
        uint32_t next=fs_rd32(b+at%512)&0x0fffffffu;
        if (next>=0x0ffffff8u) break; /* end of the root directory's chain */
        root_cluster=next;
    }
    return 0;
}
/* Microsoft exFAT specification 3.1: JumpBoot, FileSystemName, signature;
 * fields 3.1.5-3.1.12 (PartitionOffset through FileSystemRevision, bytes
 * 64-105) and 3.1.14-3.1.16 (BytesPerSectorShift, SectorsPerClusterShift,
 * NumberOfFats, bytes 108-110); VolumeFlags and PercentInUse change while
 * mounted and are not compared. Label: section 7.3, the root directory's
 * Volume Label entry (EntryType 83h, CharacterCount at 1, UTF-16 at 2),
 * found through the FAT chain of FirstClusterOfRootDirectory; EntryType 00h
 * ends the directory (6.2.1.1). */
static int identity_exfat(struct storage_identity *id, const struct identity_src *src, uint8_t *b, const uint8_t *boot0)
{
    int e=identity_boot(src,boot0,b); if (e) return e;
    unsigned bs=b[108], cs=b[109];
    if (fs_rd16(b+510)!=0xaa55 || memcmp(b+3,"EXFAT   ",8) || b[0]!=0xeb || b[1]!=0x76 || b[2]!=0x90 ||
        bs<9 || bs>12 || cs>25-bs || !b[110] || b[110]>2) return -FS_EINVAL;
    memcpy(id->boot,b+64,42); memcpy(id->boot+42,b+108,3);
    id->boot_len=45; id->kind=STORAGE_IDENTITY_EXFAT;
    uint64_t k=1ull<<(bs-9), fat=(uint64_t)fs_rd32(b+80)*k, heap=(uint64_t)fs_rd32(b+88)*k, per=(1ull<<cs)*k;
    uint32_t count=fs_rd32(b+92), cluster=fs_rd32(b+96);
    unsigned budget=IDENTITY_DIR_SECTORS;
    for (;;) {
        if (cluster<2 || cluster-2>=count) { id->label_state=STORAGE_LABEL_UNREADABLE; return 0; }
        for (uint64_t i=0;i<per;i++) {
            if (!budget--) { id->label_state=STORAGE_LABEL_UNREADABLE; return 0; }
            e=identity_read(src,heap+(uint64_t)(cluster-2)*per+i,1,b); if (e) return e;
            for (unsigned at=0;at<512;at+=32) {
                const uint8_t *d=b+at;
                if (!d[0]) return 0;
                if (d[0]!=0x83) continue;
                if (d[1]>11) { id->label_state=STORAGE_LABEL_UNREADABLE; return 0; }
                id->label_len=(uint8_t)(d[1]*2u); memcpy(id->label,d+2,id->label_len);
                id->label_state=STORAGE_LABEL_PRESENT; return 0;
            }
        }
        uint64_t at=fat*512+(uint64_t)cluster*4;
        e=identity_read(src,at/512,1,b); if (e) return e;
        uint32_t next=fs_rd32(b+at%512);
        if (next>=0xfffffff8u) return 0;
        cluster=next;
    }
}
/* NTFS (Linux v6.12 fs/ntfs3/ntfs.h struct NTFS_BOOT, MFT_REC_VOL 3,
 * ATTR_LABEL 60h; super.c ntfs_init_from_boot; the same bounds as this
 * tree's ntfs_ro.c mount): bytes per sector, sectors per cluster, media,
 * total sectors, MFT and MFT mirror LCN, record and index sizes, the 64-bit
 * serial; label: the resident $VOLUME_NAME of MFT record 3 after the update
 * sequence fixups (512-byte strides, ntfs_fix_post_read). Record 3 lies in
 * the MFT's first extent with records 0-3 that $MFTMirr mirrors. */
static int identity_ntfs(struct storage_identity *id, const struct identity_src *src, uint8_t *page, const uint8_t *boot0)
{
    int e=identity_boot(src,boot0,page); if (e) return e;
    uint32_t bps=fs_rd16(page+11), spc=page[13];
    if (fs_rd16(page+510)!=0xaa55 || memcmp(page+3,"NTFS    ",8) || !fat_sector_size((uint16_t)bps) ||
        !spc || (spc&(spc-1)) || spc*bps>65536) return -FS_EINVAL;
    uint8_t *o=id->boot;
    memcpy(o,page+11,3); o[3]=page[21]; memcpy(o+4,page+40,24); o[28]=page[64]; o[29]=page[68]; memcpy(o+30,page+72,8);
    id->boot_len=38; id->kind=STORAGE_IDENTITY_NTFS;
    uint64_t cluster=(uint64_t)spc*bps, mft=fs_rd32(page+48)|(uint64_t)fs_rd32(page+52)<<32;
    uint8_t rs=page[64];
    uint64_t record=rs<128 ? rs*cluster : (256u-rs)<=30 ? 1ull<<(256u-rs) : 0;
    if (!record || (record&(record-1)) || record<512 || record>4096 || mft>UINT64_MAX/cluster/4 ||
        mft*cluster+3*record>src->count*512) { id->label_state=STORAGE_LABEL_UNREADABLE; return 0; }
    e=identity_read(src,(mft*cluster+3*record)/512,(uint32_t)(record/512),page); if (e) return e;
    uint32_t off=fs_rd16(page+4), usa=fs_rd16(page+6), size=(uint32_t)record;
    bool ok=!memcmp(page,"FILE",4) && usa==size/512+1 && off>=42 && !(off&1) && off+usa*2<=510;
    uint16_t mark=ok ? fs_rd16(page+off) : 0;
    if (!mark || mark==0xffff) ok=false;
    for (uint32_t i=1;ok && i<usa;i++) if (fs_rd16(page+i*512-2)!=mark) ok=false;
    for (uint32_t i=1;ok && i<usa;i++) memcpy(page+i*512-2,page+off+i*2,2);
    uint32_t used=ok ? fs_rd32(page+24) : 0, at=ok ? fs_rd16(page+20) : 0;
    if (!ok || !(fs_rd16(page+22)&1) || used>size || at<42 || at>=used) { id->label_state=STORAGE_LABEL_UNREADABLE; return 0; }
    while (at+8<=used) {
        uint32_t type=fs_rd32(page+at), len=fs_rd32(page+at+4);
        if (type==0xffffffffu || type>0x60) return 0;
        if (len<24 || len>used-at) break;
        if (type==0x60) {
            uint32_t vlen=fs_rd32(page+at+16), voff=fs_rd16(page+at+20);
            if (page[at+8] || voff>len || vlen>len-voff) break;
            id->label_len=(uint8_t)(vlen<STORAGE_IDENTITY_LABEL ? vlen : STORAGE_IDENTITY_LABEL);
            memcpy(id->label,page+at+voff,id->label_len);
            id->label_state=STORAGE_LABEL_PRESENT; return 0;
        }
        at+=len;
    }
    id->label_state=STORAGE_LABEL_UNREADABLE; return 0;
}
/* 0 with *id filled, -FS_EINVAL when the medium does not hold that kind,
 * or the read error. page: one 4 KiB scratch page. */
static int identity_take(struct storage_identity *id, unsigned kind, const struct identity_src *src, uint8_t *page,
                         const uint8_t *boot0)
{
    memset(id,0,sizeof(*id));
    int e;
    switch (kind) {
    case STORAGE_IDENTITY_FAT: e=identity_fat(id,src,page,boot0); break;
    case STORAGE_IDENTITY_EXFAT: e=identity_exfat(id,src,page,boot0); break;
    case STORAGE_IDENTITY_NTFS: e=identity_ntfs(id,src,page,boot0); break;
    case STORAGE_IDENTITY_BLANK:
        e=identity_boot(src,boot0,page);
        if (!e && fs_rd16(page+510)==0xaa55) e=-FS_EINVAL; /* add_removable's blank rule */
        if (!e) id->kind=STORAGE_IDENTITY_BLANK;
        break;
    default: e=-FS_EINVAL; break;
    }
    if (e) memset(id,0,sizeof(*id));
    return e;
}
/* FatVerifyVolume's decision: the same boot fields and the same label. A
 * FAT label changed through fat_set_label since the identity was taken
 * (fat.volume_label differs from the recorded one) is also accepted: that
 * label is what this system wrote (FastFAT keeps Vpb->VolumeLabel current
 * in FatSetFsLabelInfo the same way). */
static bool identity_same(const struct storage_identity *was, const struct storage_identity *now, const char *fat_label)
{
    if (!was->kind || was->kind!=now->kind || was->boot_len!=now->boot_len || memcmp(was->boot,now->boot,was->boot_len))
        return false;
    if (was->label_state==now->label_state && was->label_len==now->label_len && !memcmp(was->label,now->label,was->label_len))
        return true;
    if (was->kind!=STORAGE_IDENTITY_FAT || !strncmp(was->fat_label,fat_label,sizeof(was->fat_label))) return false;
    size_t n=0; while (n<11 && fat_label[n]) n++;
    if (!n) return now->label_state==STORAGE_LABEL_ABSENT;
    return now->label_state==STORAGE_LABEL_PRESENT && now->label_len==n && !memcmp(now->label,fat_label,n);
}
/* add_removable, before publication (no lock: the volume is reserved and
 * not visible): the identity of a USB volume, read through its own
 * forwarding view (device reads, like the preparation's: the boot sector
 * and the root directory's first sectors, as FastFAT FatMountVolume reads
 * the label with FatLocateVolumeLabel). Not taken: kind 0, never verified. */
static void identity_snapshot(struct storage_volume *v, bool blank, enum removable_kind kind, const uint8_t *boot0)
{
    memset(&v->identity,0,sizeof(v->identity));
    uint8_t *page=fs_page_alloc(); if (!page) return;
    struct blkdev *io=v->rofs ? &v->rofs->io : &v->io;
    struct identity_src src={io,0,io->capacity};
    unsigned want=blank ? STORAGE_IDENTITY_BLANK : kind==REMOVABLE_EXFAT ? STORAGE_IDENTITY_EXFAT :
        kind==REMOVABLE_NTFS ? STORAGE_IDENTITY_NTFS : STORAGE_IDENTITY_FAT;
    if (!identity_take(&v->identity,want,&src,page,boot0) && want==STORAGE_IDENTITY_FAT)
        memcpy(v->identity.fat_label,v->fat.volume_label,sizeof(v->identity.fat_label));
    fs_page_free(page);
}
struct identity_volume {
    unsigned drive, partition;
    uint64_t start, count;
    struct storage_identity identity;
    char fat_label[12];
};
_Static_assert(22*sizeof(struct identity_volume)<=4096,"letters D:-Z: of one device fit one page");
int storage_removable_verify(struct storage *s, struct blkdev *dev, struct blkdev *probe,
                             bool (*cancel)(void *), void (*pause)(void *), void *ctx)
{
    if (!s || !s->ready || s->stopped || !dev || !probe || !probe->read || (cancel && !pause)) return -FS_EINVAL;
    struct identity_volume *was=fs_page_alloc();
    struct partition_table *table=fs_page_alloc();
    uint8_t *page=fs_page_alloc();
    _Static_assert(sizeof(struct partition_table)<=4096,"partition table fits one page");
    int e=!was || !table || !page ? -FS_ENOMEM : removable_lock(s,cancel,pause,ctx);
    unsigned count=0;
    const char *why="same";
    if (!e) {
        for (unsigned d=0;d<26;d++) {
            const struct storage_volume *v=&s->volumes[d];
            if (!v->removable || v->part.parent!=dev) continue;
            if (v->fat.preparing || v->formatting) e=-FS_EBUSY;
            if (!v->present || count>=22) continue;
            struct identity_volume *w=&was[count++];
            w->drive=d; w->partition=v->partition; w->start=v->part.start; w->count=v->part.block.capacity;
            w->identity=v->identity;
            memset(w->fat_label,0,sizeof(w->fat_label));
            if (!v->rofs) memcpy(w->fat_label,v->fat.volume_label,sizeof(w->fat_label)-1);
        }
        if (!e && (s->stopped || dev->quarantined)) e=-FS_EIO;
        vfs_unlock(&s->vfs);
    }
    if (!e && !count) { e=-STORAGE_WRONG_VOLUME; why="no_volume"; }
    bool whole=false, blank=false;
    if (!e) {
        e=removable_table(probe,UINT32_MAX,table,page,&whole,&blank);
        if (e==-FS_EINVAL) { e=-STORAGE_WRONG_VOLUME; why="table"; }
    }
    for (unsigned i=0;!e && i<count;i++) {
        const struct identity_volume *w=&was[i];
        const struct partition *p=whole ? &table->entries[0] : w->partition && w->partition<=table->count ?
            &table->entries[w->partition-1] : 0;
        if (!w->identity.kind) { e=-STORAGE_WRONG_VOLUME; why="no_identity"; break; }
        if (!p || whole!=!w->partition || p->start!=w->start || p->count!=w->count) { e=-STORAGE_WRONG_VOLUME; why="partition"; break; }
        struct identity_src src={probe,p->start,p->count};
        struct storage_identity now;
        e=identity_take(&now,w->identity.kind,&src,page,0);
        if (e==-FS_EINVAL || (!e && !identity_same(&w->identity,&now,w->fat_label))) {
            why=!e && now.boot_len==w->identity.boot_len && !memcmp(now.boot,w->identity.boot,now.boot_len) ? "label" : "boot";
            e=-STORAGE_WRONG_VOLUME; break;
        }
        if (!e && cancel && cancel(ctx)) e=-FS_EAGAIN;
    }
    if (e && e!=-STORAGE_WRONG_VOLUME) why="error";
    klog("[usb-storage] verify volumes=%u generation=%u result=%d reason=%s",count,dev->media_generation,e,why);
    fs_page_free(page); fs_page_free(table); fs_page_free(was);
    return e;
}
static unsigned removable_letter_locked(struct storage *, struct blkdev *);
static void removable_empty_locked(struct storage *, struct blkdev *, unsigned);
static int add_removable(struct storage *s, struct blkdev *dev,
                         bool (*cancel)(void *), void (*pause)(void *), void *ctx, unsigned fixed)
{
    if (!s || !s->ready || s->stopped || !dev || dev->sector_size!=512 || (cancel && !pause)) return -FS_EINVAL;
    int e=removable_lock(s,cancel,pause,ctx); if (e) return e;
    if (fixed<2 && (vfs_drive_present(&s->vfs,fixed) || s->volumes[fixed].fat.preparing || s->volumes[fixed].formatting)) {
        vfs_unlock(&s->vfs); return -FS_EBUSY;
    }
    for (unsigned d=0;d<26;d++) if ((s->volumes[d].present || s->volumes[d].fat.preparing || s->volumes[d].formatting) &&
        s->volumes[d].removable && s->volumes[d].part.parent==dev) {
        vfs_unlock(&s->vfs); return -FS_EBUSY;
    }
    /* fx-usbstick round 2 (I2): a card reader bound without a card (Linux
     * sd: media_present=0, capacity 0) publishes its empty letter, as
     * Windows 98 lists a removable drive with no media. */
    unsigned reader=fixed>=2 ? removable_letter_locked(s,dev) : 26;
    if (fixed>=2 && !dev->capacity) {
        if (reader<26) { vfs_unlock(&s->vfs); return -FS_EBUSY; }
        if (s->next_drive<4) s->next_drive=4;
        while (s->next_drive<26 && vfs_letter_taken(&s->vfs,s->next_drive)) s->next_drive++;
        unsigned d=s->next_drive;
        if (d<26) { s->next_drive++; removable_empty_locked(s,dev,d); }
        vfs_unlock(&s->vfs);
        klog("[usb-storage] volume drive=%c state=no_media result=%d",d<26 ? 'A'+d : '-',d<26 ? 0 : -FS_ENOSPC);
        return d<26 ? 0 : -FS_ENOSPC;
    }
    /* The reader's letter, empty since its card left, takes the first volume. */
    if (reader<26 && !storage_removable_empty_locked(s,reader)) reader=26;
    vfs_unlock(&s->vfs);
    struct partition_table table;
    uint8_t b[512];
    bool whole=false, blank=false;
    int r;
    e=removable_table(dev,fixed,&table,b,&whole,&blank);
    if (e) return e;
    unsigned prepared[26], count=0, attempted[26], attempts=0;
    for (unsigned i=0;i<table.count;i++) {
        struct partition *p=&table.entries[i];
        enum removable_kind kind=REMOVABLE_FAT;
        /* fx-usbstick round 3: boot, when read here or by the FAT mount,
         * is also the identity's sector 0 (no second read in the bind). */
        uint8_t boot[512];
        bool have_boot=blank;
        if (blank) memcpy(boot,b,sizeof(boot));
        if (!blank) {
            have_boot=true;
            if (whole) memcpy(boot,b,sizeof(boot));
            else if (!fat_partition(p->type) || p->gpt) { r=dev->read(dev,p->start,1,boot); if (r) return r; }
            else { memset(boot,0,sizeof(boot)); have_boot=false; }
            kind=removable_classify(boot,p,whole);
            if (kind==REMOVABLE_SKIP) continue;
            if (fixed<2 && kind!=REMOVABLE_FAT) continue;
        }
        r=removable_lock(s,cancel,pause,ctx); if (r) return r;
        if (s->stopped || dev->quarantined) { vfs_unlock(&s->vfs); return -FS_EIO; }
        unsigned d=fixed;
        if (fixed==UINT32_MAX && reader<26 && storage_removable_empty_locked(s,reader)==dev) {
            d=reader; reader=26;
            /* The old medium's blocks were dropped as lost (media change);
             * this generation starts from a forgotten cache state, as A:/B:
             * do for a proved new diskette. */
            cache_invalidate(&s->cache,&s->volumes[d].io,true);
        } else if (fixed==UINT32_MAX) {
            if (s->next_drive<4) s->next_drive=4;
            /* fx-emptydrive: an empty CD-ROM drive keeps its letter. */
            while (s->next_drive<26 && vfs_letter_taken(&s->vfs,s->next_drive)) s->next_drive++;
            d=s->next_drive++;
        } else if (vfs_drive_present(&s->vfs,d) || s->volumes[d].fat.preparing || s->volumes[d].formatting) {
            vfs_unlock(&s->vfs); return -FS_EBUSY;
        }
        if (d>=26) { vfs_unlock(&s->vfs); return -FS_ENOSPC; }
        struct storage_volume *v=&s->volumes[d];
        attempted[attempts++]=d;
        v->quiet_armed=v->quiet_pending=false; /* fx-usbstick round 2 */
        v->safely_removed=false; v->unformatted=blank;
        if (blank) { v->fat.type=0; v->fat.spc=0; v->fat.media=0xf0; v->fat.volume_serial=0; memset(v->fat.volume_label,0,sizeof(v->fat.volume_label)); }
        v->removable=true; v->drive=d; v->disk=UINT32_MAX; v->partition=whole ? 0 : i+1;
        v->part_type=whole || p->gpt ? 0 : p->type; /* fx-usbstick round 4 */
        r=blkpart_init(&v->part,dev,p);
        if (!r && fixed<2) v->fat.preparing=true; /* reserve A:/B: before the first unlocked wait */
        v->rofs=0;
        if (!r && (kind==REMOVABLE_EXFAT || kind==REMOVABLE_NTFS)) {
            /* The slot is taken now; the fs_ro mount runs at publication
             * under the namespace lock (fs_ro.h: driver calls serialize
             * there), like storage_ntfs_mount. */
            v->rofs=removable_ro_slot(s,dev,p,kind==REMOVABLE_EXFAT ? &exfat_ops : &ntfs_ops,d,v->partition);
            if (!v->rofs) r=-FS_ENOSPC;
        }
        vfs_unlock(&s->vfs);
        if (!r && fixed<2 && v->io.ctx) {
            /* A:/B: reuse their retained view, unlike USB's never-reused
             * letters. Forget a lost cache epoch only for a proved new
             * media generation; same-medium errors remain sticky. Old
             * handles retain their expired VFS/identity generation. */
            struct cache_completion previous={0};
            int status=cache_completion(&s->cache,&v->io,&previous);
            if (previous.generation && previous.generation!=dev->media_generation)
                cache_invalidate(&s->cache,&v->io,true);
            else if (status || previous.error) r=status ? status : previous.error;
        }
        if (!r) {
            v->io=(struct blkdev){.read=volume_read,.write=volume_write,.capacity=p->count,.sector_size=512,.ctx=v};
            refresh_volume(v);
            if (v->rofs) { v->fat.mounted=false; v->fat.type=0; }
            else {
                r=blank ? 0 : fat_prepare_removable_boot(&v->fat,&s->cache,&v->io,0,p->count,fixed>=2 ? boot : 0);
                if (!r && !blank) have_boot=true;
                v->fat.write_through=true;
                /* fx-usbstick round 4: an MBR FAT system ID whose volume is
                 * exFAT or NTFS (mkfs.exfat on Linux, or CiukiOS FORMAT,
                 * which never rewrites the table): Windows' file system
                 * recognizers and Linux identify a volume by its boot
                 * sector, not by the partition type. The failed FAT mount
                 * read that sector (boot); no further bind read in the FAT
                 * case. */
                if (r && fixed>=2 && !blank && !whole && !p->gpt && fat_partition(p->type)) {
                    struct partition by_boot={.start=p->start,.count=p->count,.type=0x07};
                    enum removable_kind k=removable_classify(boot,&by_boot,false);
                    if (k==REMOVABLE_EXFAT || k==REMOVABLE_NTFS) {
                        vfs_lock(&s->vfs,0);
                        v->rofs=removable_ro_slot(s,dev,p,k==REMOVABLE_EXFAT ? &exfat_ops : &ntfs_ops,d,v->partition);
                        vfs_unlock(&s->vfs);
                        r=v->rofs ? 0 : -FS_ENOSPC;
                        if (!r) { kind=k; have_boot=true; v->fat.mounted=false; v->fat.type=0; }
                        klog("[usb-storage] volume drive=%c part=%u type=%02x fs=%s by=boot_sector result=%d",
                             'A'+d,v->partition,p->type,k==REMOVABLE_EXFAT ? "exfat" : "ntfs",r);
                    }
                }
            }
        }
        /* fx-usbstick round 3: what a UNIT ATTENTION's verify compares. */
        if (fixed>=2) {
            if (!r) identity_snapshot(v,blank,kind,have_boot ? boot : 0);
            else memset(&v->identity,0,sizeof(v->identity));
        }
        v->writes_before_gate=v->writes;
        if (!r && (s->stopped || dev->quarantined || (cancel && cancel(ctx)))) r=-FS_EIO;
        if (!r) {
            v->read_gate=v->rofs || !(v->fat.ro_reasons & ~(FAT_RO_REQUEST|FAT_RO_DURABILITY|FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG));
            if (v->read_gate) v->read_sequence=++s->sequence;
        }
        /* No parser I/O remains: publish using the one shared cache. Failure
         * leaves an unpublished retained record, never an uncertain mount. */
        v->fat.preparing=false;
        v->error=r;
        if (!r) prepared[count++]=d;
        if (r) { v->fat.mounted=false; if (v->rofs) { vfs_lock(&s->vfs,0); removable_ro_release(s,v); vfs_unlock(&s->vfs); } }
        if (r && !e) e=r;
        if (cancel && cancel(ctx)) { e=-FS_EAGAIN; break; }
        if (dev->quarantined) { e=-FS_EIO; break; }
    }
    if (!count && !e) e=-FS_ENOENT;
    if (!e) e=removable_lock(s,cancel,pause,ctx);
    if (!e) {
        if (s->stopped || dev->quarantined) e=-FS_EIO;
        for (unsigned i=0;!e && i<count;i++) {
            unsigned d=prepared[i];struct storage_volume *v=&s->volumes[d];
            if (v->rofs) {
                struct storage_ntfs *n=v->rofs;
                vfs_reserve_locked(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
                n->mounting=true; refresh_ntfs(n);
                e=s->stopped || dev->quarantined ? -FS_EIO :
                    VFS_IO(&s->vfs,fs_ro_mount(&n->ro,n->ops,&s->cache,&n->io,0,n->io.capacity));
                if (!e) e=vfs_attach_ro_locked(&s->vfs,d,&n->ro);
                if (e && n->ro.mounted && s->vfs.ro_volumes[d]!=&n->ro) VFS_IO_VOID(&s->vfs,fs_ro_unmount(&n->ro));
                n->mounting=false; n->error=e;
                klog("[usb-storage] volume drive=%c part=%u fs=%s mode=%s label=%s error=%d reason=%s",
                     'A'+d,v->partition,n->ops->name,n->ro.writable ? "rw" : "ro",n->ro.volume_label,e,
                     n->ro.ro_reason ? n->ro.ro_reason : n->ro.diagnostic ? n->ro.diagnostic : "none");
            } else e=v->unformatted ? 0 : vfs_attach_locked(&s->vfs,d,&v->fat);
            if (!e) { v->present=true;s->vfs.drive_flags[d]|=VFS_DRIVE_REMOVABLE; if (v->unformatted) namespace_changed(); }
            if (!e && v->no_media) { v->no_media=false; namespace_changed(); } /* the reader's card is in */
        }
        /* All letters appear together. An attach refusal rolls back namespace
         * pointers without issuing a flush or presenting an uncertain medium. */
        if (e) for (unsigned i=0;i<count;i++) {
            unsigned d=prepared[i];struct storage_volume *v=&s->volumes[d];
            if (s->vfs.volumes[d]==&v->fat) {s->vfs.volumes[d]=0;s->vfs.generation[d]++;s->vfs.drive_flags[d]=0;namespace_changed();}
            if (v->rofs) {
                if (s->vfs.ro_volumes[d]==&v->rofs->ro) { vfs_ro_expire_locked(&s->vfs,d); s->vfs.drive_flags[d]=0; }
                removable_ro_release(s,v);
            }
            v->present=false;
            if (vfs_drive_slot(&s->vfs,d)==VFS_SLOT_REMOVABLE) v->no_media=true; /* the reader's letter stays */
        }
        vfs_unlock(&s->vfs);
    }
    if (e) for (unsigned i=0;i<count;i++) {
        struct storage_volume *v=&s->volumes[prepared[i]];v->error=e;v->fat.mounted=false;
        if (v->rofs && !v->present) { vfs_lock(&s->vfs,0); removable_ro_release(s,v); vfs_unlock(&s->vfs); }
    }
    /* Successful volume records belong to the caller, after it ends binding.
     * Failed candidates stay visible as diagnostics without a namespace. */
    for (unsigned i=0;e && i<attempts;i++) {
        struct storage_volume *v=&s->volumes[attempted[i]];
        klog("[usb-storage] volume drive=%c part=%u fs=%s fat=%u mode=%s dirty=%u error=%d mount_ms=%u repair_ms=%u clusters=%u spc=%u",
             'A'+v->drive,v->partition,removable_fs_name(v),v->fat.type,v->fat.readonly ? "ro" : "rw",
             !!(v->fat.ro_reasons & FAT_RO_DIRTY),v->error,v->fat.mount_ms,v->fat.repair_ms,v->fat.clusters,v->fat.spc);
    }
    return e;
}
/* fx-usbstick round 2 (I2): the letter a removable device keeps across media
 * changes: its card-reader letter (VFS_SLOT_REMOVABLE) if it has one, else
 * its lowest published volume; 26 if none. Namespace lock held. */
static unsigned removable_letter_locked(struct storage *s, struct blkdev *dev)
{
    for (unsigned d=0;d<26;d++)
        if (vfs_drive_slot(&s->vfs,d)==VFS_SLOT_REMOVABLE && s->volumes[d].removable && s->volumes[d].part.parent==dev) return d;
    for (unsigned d=3;d<26;d++)
        if (s->volumes[d].present && s->volumes[d].removable && s->volumes[d].part.parent==dev) return d;
    return 26;
}
/* Namespace lock held, no volume of dev published at d. Letter d becomes the
 * reader's empty letter: Windows 98 lists a removable drive without media at
 * its letter and answers "not ready" (vfs.c/posixpath.c ENXIO for an owned
 * letter without a volume, win32 GetDriveType DRIVE_REMOVABLE). The record
 * keeps the old medium's partition view, whose I/O the media generation
 * already fences; a new medium reinitializes it (add_removable). */
static void removable_empty_locked(struct storage *s, struct blkdev *dev, unsigned d)
{
    struct storage_volume *v=&s->volumes[d];
    if (v->part.parent!=dev) {
        cache_invalidate(&s->cache,&v->io,true); /* a retained record of another device */
        memset(&v->part,0,sizeof(v->part)); memset(&v->io,0,sizeof(v->io));
        v->part.parent=dev; v->io.ctx=v;
    }
    v->present=false; v->removable=true; v->no_media=true; v->unformatted=false; v->safely_removed=false;
    v->drive=d; v->disk=UINT32_MAX; v->partition=0; v->error=0; v->rofs=0;
    v->fat.mounted=false; v->fat.type=0; v->fat.volume_serial=0;
    memset(v->fat.volume_label,0,sizeof(v->fat.volume_label));
    v->quiet_armed=v->quiet_pending=false;
    s->vfs.slot_type[d]=(uint8_t)VFS_SLOT_REMOVABLE; s->vfs.drive_flags[d]=0;
    namespace_changed();
}
struct blkdev *storage_removable_empty_locked(struct storage *s, unsigned d)
{
    if (!s || !s->ready || d<3 || d>=26 || vfs_drive_slot(&s->vfs,d)!=VFS_SLOT_REMOVABLE) return 0;
    struct storage_volume *v=&s->volumes[d];
    if (!v->no_media || v->present || !v->removable || vfs_drive_present(&s->vfs,d)) return 0;
    return v->part.parent && !v->part.parent->quarantined ? v->part.parent : 0;
}
/* Namespace held: reserve the whole device and test every live reference
 * without synchronizing or detaching it. PC Card Stop preflights all channels
 * before entering the upstream void remove callbacks. */
int storage_preflight_removable_locked(struct storage *s, struct blkdev *dev)
{
    if (!s || !s->ready || !dev) return -FS_EINVAL;
    uint32_t mask=0;
    for (unsigned d=0;d<26;d++) if (s->volumes[d].removable && s->volumes[d].part.parent==dev) mask|=1u<<d;
    vfs_reserve_locked(&s->vfs,mask);
    /* Preflight the entire physical device before flushing/cleaning ANY FAT. */
    for (unsigned d=0;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (!v->present || !v->removable || v->part.parent!=dev) continue;
        if (s->vfs.transaction_users[d]) return -FS_EBUSY;
        if (v->rofs) {
            /* fx-usbstick: the same refusal as vfs_detach_locked, before any
             * volume of the device is synchronized or detached. */
            struct fs_ro_volume *ro=&v->rofs->ro;
            if (s->vfs.ro_volumes[d]!=ro) continue;
            for (unsigned i=0;i<VFS_NODES;i++) if (s->vfs.nodes[i].refs && s->vfs.nodes[i].ro==ro && s->vfs.nodes[i].generation==s->vfs.generation[d]) return -FS_EBUSY;
            if (px_ro_busy && px_ro_busy(&s->vfs,ro)) return -FS_EBUSY;
            for (unsigned i=0;i<VFS_TABLES;i++) if (s->vfs.tables[i] && s->vfs.tables[i]->cwd_cluster[d]) return -FS_EBUSY;
            int e=cache_error(&s->cache,&v->rofs->io); if (e) return e;
            continue;
        }
        if (pagefile_on(s,&v->fat)) return -FS_EBUSY; /* live slots or I/O depend on it */
        for (unsigned i=0;i<VFS_NODES;i++) if (s->vfs.nodes[i].refs && s->vfs.nodes[i].volume==&v->fat) return -FS_EBUSY;
        if (px_volume_busy && px_volume_busy(&s->vfs,&v->fat)) return -FS_EBUSY;
        if (vfs_identity_busy(&s->vfs,&v->fat)) return -FS_EBUSY;
        for (unsigned i=0;i<VFS_TABLES;i++) if (s->vfs.tables[i] && s->vfs.tables[i]->cwd_cluster[d]) return -FS_EBUSY;
        refresh_volume(v);
        int e=cache_error(&s->cache,&v->io); if (e) return e;
    }
    return 0;
}
/* Complete every fallible step while mounts remain published. The caller
 * of a multi-device Stop retains the entire union of drive reservations,
 * with the non-reader-compatible mount tag, until all devices commit. */
int storage_prepare_removable_locked(struct storage *s, struct blkdev *dev)
{
    int e=storage_preflight_removable_locked(s,dev); if (e) return e;
    vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
    for (unsigned d=0;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (!v->present || !v->removable || v->part.parent!=dev) continue;
        if (v->rofs && v->rofs->ro.mounted && v->rofs->ro.writable) {
            e=VFS_IO(&s->vfs,fs_ro_sync(&v->rofs->ro)); if (e) return e;
            e=VFS_IO(&s->vfs,cache_barrier(&s->cache,&v->rofs->io)); if (e) return e;
        } else if (!v->rofs && v->fat.mounted) {
            e=VFS_IO(&s->vfs,fat_prepare_unmount(&v->fat)); if (e) return e;
        }
    }
    if (dev->flush && dev->capacity) {
        struct vfs_io_state io=vfs_io_begin_locked(&s->vfs);
        e=dev->flush(dev); vfs_io_end_locked(&s->vfs,io); if (e) return e;
    }
    return 0;
}
/* keep_letter (fx-usbstick round 2, media change): the device stays bound,
 * only its medium is gone. Its volumes are lost exactly as by surprise
 * removal (cached blocks dropped, identities and handles expired, letters
 * withdrawn), but the device is neither quarantined nor its queue cancelled
 * (the reader serves the next card), and its card-reader letter is kept. */
static int remove_locked(struct storage *s, struct blkdev *dev, bool surprise, bool keep_letter, bool prepared)
{
    if (!s || !s->ready || !dev) return -FS_EINVAL;
    if (surprise && !keep_letter) {
        dev->quarantined=true;
        blk_queue_cancel_device(dev->queue,dev); /* leaves issued pins with the controller */
    }
    if (surprise) {
        /* Publish loss before waiting for active volume operations. Their
         * barriers must wake with EIO, never flush a vanished medium. */
        for (unsigned d=0;d<26;d++) {
            struct storage_volume *v=&s->volumes[d];
            if (!v->present || !v->removable || v->part.parent!=dev) continue;
            if (v->rofs) {
                /* fx-usbstick: an exFAT/NTFS medium is gone: its cached
                 * blocks are lost, never written back to another medium. */
                refresh_ntfs(v->rofs); cache_media_lost(&s->cache,&v->rofs->io);
                klog("[storage] completion drive=%c kind=durable result=%d incomplete=1 fs=%s",'A'+d,-FS_EIO,removable_fs_name(v));
                continue;
            }
            v->io.quarantined=true;
            if (pagefile_on(s,&v->fat)) { system_pagefile.lost=true; if (pager_media_lost) pager_media_lost(); }
            cache_completion(&s->cache,&v->io,&v->fat.completion);
            v->fat.completion.error=-FS_EIO; v->fat.completion.incomplete=true;
            cache_media_lost(&s->cache,&v->io);
            vfs_identity_expire(&s->vfs,&v->fat);
            klog("[storage] completion drive=%c kind=durable result=%d incomplete=1 generation=%u accepted=%llu durable=%llu",
                 'A'+d,-FS_EIO,v->fat.completion.generation,
                 (unsigned long long)v->fat.completion.accepted,(unsigned long long)v->fat.completion.durable);
        }
    }
    uint32_t mask=0;
    for (unsigned d=0;d<26;d++) if (s->volumes[d].removable && s->volumes[d].part.parent==dev) mask|=1u<<d;
    vfs_reserve_locked(&s->vfs,mask); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
    if (!surprise && !prepared) { int e=storage_prepare_removable_locked(s,dev); if (e) return e; }
    for (unsigned d=0;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (!v->present || !v->removable || v->part.parent!=dev) continue;
        if (v->rofs) {
            if (s->vfs.ro_volumes[d]==&v->rofs->ro) {
                if (surprise) vfs_ro_expire_locked(&s->vfs,d);
                else vfs_detach_prepared_locked(&s->vfs,d);
            } else if (v->rofs->ro.mounted) VFS_IO_VOID(&s->vfs,fs_ro_unmount(&v->rofs->ro));
            s->vfs.drive_flags[d]=0;
            if (!surprise) cache_invalidate(&s->cache,&v->rofs->io,true);
            memset(v->rofs,0,sizeof(*v->rofs)); v->rofs=0;
            v->fat.mounted=false; v->present=false; v->unformatted=false;
            continue;
        }
        if (s->vfs.volumes[d]) {
            if (surprise) {
                if (px_volume_detached) px_volume_detached(&s->vfs,d);
                s->vfs.volumes[d]=0; s->vfs.generation[d]++; namespace_changed();
                v->fat.readonly=true; v->io.quarantined=true;
                for (unsigned i=0;i<VFS_TABLES;i++) if (s->vfs.tables[i]) {
                    memcpy(s->vfs.tables[i]->cwd[d],"/",2); s->vfs.tables[i]->cwd_cluster[d]=0;
                }
            } else vfs_detach_prepared_locked(&s->vfs,d);
        }
        /* Loss was published before waiting for this reservation. Active
         * operations have drained: release the session without FAT I/O,
         * before mounted is cleared (including a FAT not attached to VFS). */
        if (surprise) VFS_IO_VOID(&s->vfs,fat_commit_unmount(&v->fat));
        if (!surprise) cache_invalidate(&s->cache,&v->io,true);
        s->vfs.drive_flags[d]=0;
        fat_census_end(&v->fat); /* fx-17b: a removed medium cancels its count */
        v->fat.mounted=false; v->present=false; v->unformatted=false;
    }
    if (!surprise) for (unsigned d=0;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (v->removable && v->part.parent==dev) v->safely_removed=true;
    }
    /* fx-usbstick round 2 (I2): a reader unplugged or safely removed takes
     * its letter with it (Windows 98: the drive disappears with the device). */
    if (!keep_letter) for (unsigned d=0;d<26;d++) {
        struct storage_volume *v=&s->volumes[d];
        if (!v->removable || v->part.parent!=dev || vfs_drive_slot(&s->vfs,d)!=VFS_SLOT_REMOVABLE) continue;
        s->vfs.slot_type[d]=0; v->no_media=false; namespace_changed();
    }
    return 0;
}
int storage_remove_removable_locked(struct storage *s, struct blkdev *dev, bool surprise)
{ return remove_locked(s,dev,surprise,false,false); }
void storage_commit_removable_locked(struct storage *s, struct blkdev *dev)
{
    /* Validated inputs and the complete reservation set are retained from
     * preparation. The prepared path has no fallible checks or FAT I/O. */
    (void)remove_locked(s,dev,false,false,true);
}
/* fx-usbstick round 2 (I2), storage.h. The driver revalidated the reader
 * (Linux sd_check_events/sd_revalidate_disk) and set capacity and a new
 * media_generation. The old card's volumes are lost exactly as by surprise
 * removal, the reader keeps its letter (empty: Windows 98 "removable drive,
 * no media"), and a new card is published as a stick inserted now: the
 * first volume on that letter, AutoPlay and Computer from the new mount
 * generation, then the writable activation (fx-17) the driver's bind does. */
int storage_removable_media_changed(struct storage *s, struct blkdev *dev,
                                    bool (*cancel)(void *), void (*pause)(void *), void *ctx)
{
    if (!s || !s->ready || s->stopped || !dev || dev->sector_size!=512 || (cancel && !pause)) return -FS_EINVAL;
    int e=removable_lock(s,cancel,pause,ctx); if (e) return e;
    for (unsigned d=0;!e && d<26;d++) {
        const struct storage_volume *v=&s->volumes[d];
        if (v->removable && v->part.parent==dev && (v->fat.preparing || v->formatting)) e=-FS_EBUSY;
    }
    if (!e && (s->stopped || dev->quarantined)) e=-FS_EIO;
    unsigned d=e ? 26 : removable_letter_locked(s,dev);
    if (!e && d==26) {
        /* A reader whose first card got no letter (no usable volume). */
        if (s->next_drive<4) s->next_drive=4;
        while (s->next_drive<26 && vfs_letter_taken(&s->vfs,s->next_drive)) s->next_drive++;
        d=s->next_drive; if (d<26) s->next_drive++; else e=-FS_ENOSPC;
    }
    if (!e) e=remove_locked(s,dev,true,true,false);
    if (!e) removable_empty_locked(s,dev,d);
    vfs_unlock(&s->vfs);
    if (!e && dev->capacity) {
        e=add_removable(s,dev,cancel,pause,ctx,UINT32_MAX);
        if (!e) (void)storage_activate_removable(s,dev);
    }
    klog("[usb-storage] media drive=%c sectors=%llu generation=%u state=%s result=%d",d<26 ? 'A'+d : '-',
         (unsigned long long)dev->capacity,dev->media_generation,!dev->capacity ? "no_media" : e ? "unreadable" : "mounted",e);
    return e;
}
int storage_remove_removable(struct storage *s, struct blkdev *dev, bool surprise)
{
    if (!s) return -FS_EINVAL;
    vfs_lock(&s->vfs,0);
    int e=storage_remove_removable_locked(s,dev,surprise);
    vfs_unlock(&s->vfs); return e;
}

/* G29/G29c: no partition changes or raw fixed-disk access. Full floppy
 * format optionally uses the existing FDC FORMAT TRACK service.
 * BPB/FAT/FSInfo: Microsoft FAT specification, sections 3-6; see
 * docs/design/removable-format.md. All buffers are private to this call. */
/* fx-usbstick round 3: every count here (sectors, fat, root, data, spc,
 * reserved) is in the volume's own logical sector of bps bytes, the BPB's
 * BPB_BytsPerSec; the partition view keeps 512-byte LBAs (format_sectors
 * converts). */
struct removable_geometry {
    uint32_t sectors, fat, clusters, root, data;
    unsigned type, spc, reserved, entries, bps;
};
static uint32_t format_family(unsigned type)
{ return type==12 ? CIUKI_FORMAT_FAT12 : type==16 ? CIUKI_FORMAT_FAT16 : type==32 ? CIUKI_FORMAT_FAT32 : 0; }
/* units: the volume's size in 512-byte units. bps: the disk's logical block
 * size (blkdev_logical_block_size), used as the BPB sector as dosfstools
 * 4.2 mkfs.fat does (src/mkfs.fat.c main: sector_size = the device's
 * BLKSSZGET logical sector size; setup_tables: reserved sectors, root
 * directory sectors cdiv(root_dir_entries*32, sector_size) and FAT length
 * cdiv((clusters+2)*bits/8, sector_size) in that sector; a smaller -S is
 * raised to it: "sector size was set to %d (minimal for this device)"). Linux
 * fs/fat refuses a BPB sector below the logical block (fat_fill_super),
 * as fat.c does. The cluster size keeps the fatgen103 (and Microsoft
 * "Default cluster size for NTFS, FAT, and exFAT") choice by volume size in
 * bytes, at least one sector and at most 32 KiB, so a 4 KiB-block disk
 * gets the cluster a 512-byte disk of the same size gets; mkfs.fat applies
 * its FAT32 table to the sector count instead, which multiplies the cluster
 * by bps/512 (see docs/design/removable-format.md). bps 512 gives exactly
 * the former geometry. Diskettes are 512-byte only. */
static bool format_geometry(uint64_t units, unsigned type, bool floppy, unsigned bps, struct removable_geometry *g)
{
    if (!format_family(type) || units>UINT32_MAX || units<64 || bps<512 || bps>4096 || (bps&(bps-1)) ||
        (floppy && bps!=512)) return false;
    uint64_t sectors=units/(bps/512);
    unsigned reserved=type==32 ? 32 : 1, entries=type==32 ? 0 : floppy ? 224 : 512;
    uint32_t root=(entries*32u+bps-1)/bps;
    if (sectors<=reserved+root+2u) return false;
    /* fatgen103 p.20: inclusive upper bounds in 512-byte volume sectors.
     * Data formatting shares this policy across libdisk, FORMAT and Files;
     * Setup's pinned loader geometry is a separate contract. */
    unsigned first=type!=32 ? 1 : units<=66600 ? 0 : units<=532480 ? 1 :
        units<=16777216 ? 8 : units<=33554432 ? 16 : units<=67108864 ? 32 : 64;
    if (!first) return false;
    for (unsigned bytes=first*512u<bps ? bps : first*512u;bytes<=32768u;bytes*=2) {
        unsigned spc=bytes/bps;
        /* Start with the FAT large enough for all data before subtracting
         * either FAT. The final cluster count can only be smaller. */
        uint64_t max=(sectors-reserved-root)/spc;
        uint64_t fat=((max+2)*type+8ull*bps-1)/(8ull*bps);
        if (!fat || (type!=32 && fat>65535) || sectors<=reserved+root+2*fat) continue;
        uint64_t clusters=(sectors-reserved-root-2*fat)/spc;
        /* Keep the specification's recommended 16-cluster margin. */
        if ((type==12 && (!clusters || clusters>4068)) ||
            (type==16 && (clusters<4101 || clusters>65508)) ||
            (type==32 && (clusters<65541 || clusters>0x0fffffedu))) {
            if (type==32) return false; /* never silently change the default */
            continue;
        }
        *g=(struct removable_geometry){(uint32_t)sectors,(uint32_t)fat,(uint32_t)clusters,
            root,(uint32_t)(reserved+2*fat+root),type,spc,reserved,entries,bps};
        return true;
    }
    return false;
}
static int format_label(const char label[12], char padded[11])
{
    unsigned n=0;
    for (;n<12 && label[n];n++) {
        unsigned char c=(unsigned char)label[n];
        if (n==11 || c<32 || c>126) return -FS_EINVAL;
        for (const char *bad="*?.,;:/\\|+=<>[]\"";*bad;bad++) if (c==(unsigned char)*bad) return -FS_EINVAL;
        padded[n]=(char)(c>='a' && c<='z' ? c-32 : c);
    }
    if (n==12) return -FS_EINVAL;
    for (;n<11;n++) padded[n]=' ';
    return 0;
}
static void format_progress(struct storage_volume *v,uint32_t phase,uint64_t completed,uint64_t total)
{
    __atomic_add_fetch(&v->format_sequence,1,__ATOMIC_ACQ_REL);
    __atomic_store_n(&v->format_phase,phase,__ATOMIC_RELAXED);
    __atomic_store_n(&v->format_completed,completed,__ATOMIC_RELAXED);
    __atomic_store_n(&v->format_total,total,__ATOMIC_RELAXED);
    __atomic_add_fetch(&v->format_sequence,1,__ATOMIC_RELEASE);
}
static int format_live(struct storage_volume *v, uint32_t generation)
{
    struct blkdev *dev=v->part.parent;
    int e=fs_request_check();
    if (e) return e;
    if (!dev || dev->quarantined || dev->media_generation!=generation) return -FS_EIO;
    if (v->formatting && __atomic_load_n(&v->format_generation,__ATOMIC_ACQUIRE)==generation &&
        __atomic_load_n(&v->format_state,__ATOMIC_ACQUIRE)==CIUKI_FORMAT_CANCEL_REQUESTED) return -CIUKI_ECANCELED;
    return 0;
}
static int format_transfer(struct storage_volume *v, uint32_t generation, uint64_t lba,
                           unsigned n, void *buf, bool write)
{
    int e=format_live(v,generation); if (e) return e;
    struct blkdev *dev=blkpart_device(&v->part);
    e=write ? dev->write(dev,lba,n,buf) : dev->read(dev,lba,n,buf);
    return e ? e : format_live(v,generation);
}
/* fx-usbstick round 3: n whole logical sectors of g->bps bytes from the
 * volume's sector (BPB numbering); buf holds n*g->bps bytes. A 4 KiB-block
 * disk so receives whole blocks only (no read-modify-write in the driver). */
static int format_sectors(struct storage_volume *v, uint32_t generation, const struct removable_geometry *g,
                          uint32_t sector, unsigned n, void *buf, bool write)
{
    unsigned k=g->bps/512;
    return format_transfer(v,generation,sector*k,n*k,buf,write);
}
static int format_flush(struct storage_volume *v, uint32_t generation)
{
    int e=format_live(v,generation); if (e) return e;
    struct blkdev *dev=blkpart_device(&v->part);
    e=dev->flush ? dev->flush(dev) : blkdev_durable(dev) ? 0 : -FS_EROFS;
    return e ? e : format_live(v,generation);
}
static int format_invalidate(struct storage_volume *v,uint32_t generation,uint8_t *buffer)
{
    struct blkdev *dev=v->part.parent;
    if (!dev || dev->quarantined || dev->media_generation!=generation) return -FS_EIO;
    struct blkdev *view=blkpart_device(&v->part);
    /* fx-usbstick round 3: the whole first logical block (buffer: a page). */
    unsigned k=blkdev_logical_block_size(view)/512;
    memset(buffer,0,k*512);
    int e=view->write(view,0,k,buffer);
    if (!e && !dev->quarantined && dev->media_generation==generation && view->flush) e=view->flush(view);
    return e;
}
/* fx-sshchk: the volume serial FORMAT gives a volume, as MS-DOS 4.0 and later
 * and Windows compute it: from the date and time of the format (Microsoft,
 * "FAT: General Overview of On-Disk Format", BS_VolID: "usually
 * generated by simply combining the current date and time into a 32-bit
 * value"). The combination is FORMAT's: low word (month<<8|day) +
 * (seconds<<8|hundredths), high word (hours<<8|minutes) + year. The
 * former rule (previous serial + 1) gave every volume formatted from the
 * same image the same sequence. A reformat in the same hundredth of a second
 * still changes the serial. */
uint32_t storage_format_serial(uint32_t previous)
{
    uint16_t date=0,time=0; uint8_t tenths=0; fs_timestamp(&date,&time,&tenths);
    unsigned year=1980u+(date>>9), month=(date>>5)&15u, day=date&31u;
    unsigned hour=time>>11, minute=(time>>5)&63u, second=(time&31u)*2u+tenths/100u, hundredths=tenths%100u;
    uint16_t low=(uint16_t)(((month<<8)|day)+((second<<8)|hundredths));
    uint16_t high=(uint16_t)(((hour<<8)|minute)+year);
    uint32_t serial=(uint32_t)high<<16|low;
    if (serial==previous) serial++;
    return serial ? serial : 1;
}
/* b: g->bps bytes. fx-usbstick round 3: BPB_BytsPerSec is the logical
 * sector; the boot sector's 512 bytes start it, the rest is zero, and the
 * 55AAh signature stays at 510 (fatgen103: "If BPB_BytsPerSec is greater
 * than 512, the offsets of these signature bytes do not change"; dosfstools
 * mkfs.fat writes its 512-byte boot sector into a zeroed logical sector the
 * same way). BPB_HiddSec counts logical sectors too. */
static void format_boot(uint8_t *b, const struct removable_geometry *g,
                        const struct storage_volume *v, const char label[11], uint32_t serial,
                        uint16_t sectors_per_track, uint16_t heads)
{
    memset(b,0,g->bps);
    b[0]=0xeb; b[1]=0xfe; b[2]=0x90; /* deliberately nonbootable */
    memcpy(b+3,"CIUKIOS ",8); fs_wr16(b+11,(uint16_t)g->bps); b[13]=(uint8_t)g->spc;
    fs_wr16(b+14,(uint16_t)g->reserved); b[16]=2; fs_wr16(b+17,(uint16_t)g->entries);
    if (g->sectors<=65535) fs_wr16(b+19,(uint16_t)g->sectors);
    else fs_wr32(b+32,g->sectors);
    b[21]=v->drive<2 ? (v->fat.media ? v->fat.media : 0xf0) : 0xf8;
    if (g->type!=32) fs_wr16(b+22,(uint16_t)g->fat);
    /* Retain the mounted floppy's actual geometry (including 720K/1.2M).
     * USB CHS fields are advisory; LBA fields delimit all transfers. */
    fs_wr16(b+24,sectors_per_track);
    fs_wr16(b+26,heads);
    fs_wr32(b+28,(uint32_t)(v->part.start/(g->bps/512)));
    unsigned ext=36;
    if (g->type==32) {
        fs_wr32(b+36,g->fat); fs_wr32(b+44,2); fs_wr16(b+48,1); fs_wr16(b+50,6); ext=64;
    }
    b[ext]=v->drive<2 ? (uint8_t)v->drive : 0x80; b[ext+2]=0x29;
    fs_wr32(b+ext+3,serial);
    memcpy(b+ext+7,label,11);
    if (!memcmp(label,"           ",11)) memcpy(b+ext+7,"NO NAME    ",11);
    memcpy(b+ext+18,g->type==12 ? "FAT12   " : g->type==16 ? "FAT16   " : "FAT32   ",8);
    b[510]=0x55; b[511]=0xaa;
}
/* Platform optional in hosted/storage-only links. */
int floppy_format_track(struct blkdev *, unsigned, unsigned) __attribute__((weak));
static int format_bad_fat(struct storage_volume *v, const struct ciuki_media_format *r,
                          const struct removable_geometry *g, const uint8_t bad[512], uint8_t *b)
{
    for (uint32_t cluster=2;cluster<g->clusters+2;cluster++) {
        if (!(bad[cluster/8]&(1u<<(cluster%8)))) continue;
        uint32_t offset=cluster+cluster/2, sector=offset/512;
        for (unsigned copy=0;copy<2;copy++) {
            uint32_t lba=g->reserved+copy*g->fat+sector;
            unsigned n=offset%512==511 ? 2 : 1;
            int e=format_transfer(v,r->generation,lba,n,b,false); if (e) return e;
            unsigned at=offset%512; uint16_t value=fs_rd16(b+at);
            value=cluster&1 ? (uint16_t)((value&15)|0xff70) : (uint16_t)((value&0xf000)|0xff7);
            fs_wr16(b+at,value);
            e=format_transfer(v,r->generation,lba,n,b,true); if (e) return e;
        }
    }
    return 0;
}
/* FM-33 and whole-diskette copy share the durable final publication.
 * fx-usbstick round 3: boot and check hold one logical sector of bps bytes. */
static int format_publish_boot(struct storage_volume *v,uint32_t generation,const uint8_t *boot,uint8_t *check,
                               unsigned bps)
{
    unsigned k=bps/512;
    int e=format_flush(v,generation);
    if (!e) e=format_transfer(v,generation,0,k,(void *)boot,true);
    if (!e) e=format_flush(v,generation);
    if (!e) e=format_transfer(v,generation,0,k,check,false);
    if (!e && memcmp(boot,check,bps)) e=-FS_EIO;
    if (e) {
        memset(check,0,bps);
        if (!format_transfer(v,generation,0,k,check,true)) (void)format_flush(v,generation);
    }
    return e;
}
/* b: one page (4096 bytes); check: one logical sector for the boot
 * sector's read-back. fx-usbstick round 3: every transfer is whole logical
 * sectors (format_sectors), at most a page at a time. */
static int format_write_sectors(struct storage_volume *v, const struct ciuki_media_format *r,
                                const struct removable_geometry *g, const char label[11], uint8_t *b, uint8_t *check,
                                uint32_t previous)
{
    uint8_t bad[512]={0};
    const unsigned bps=g->bps, per=4096u/bps;
    /* Standard FDC media capacities: 360K/720K, 1.2M, 1.44M and 2.88M. */
    uint16_t sectors_per_track=g->sectors==720 || g->sectors==1440 ? 9 :
        g->sectors==2400 ? 15 : g->sectors==5760 ? 36 : 18, heads=2;
    int e=0;
    if (r->flags&CIUKI_FORMAT_LOW_LEVEL) {
        if (!floppy_format_track || g->type!=12) return -FS_EOPNOTSUPP;
        format_progress(v,CIUKI_FORMAT_PHASE_TRACKS,0,g->sectors);
        for (unsigned track=0;track<g->sectors/sectors_per_track;track++) {
            e=format_live(v,r->generation); if (e) return e;
            e=floppy_format_track(v->part.parent,track/heads,track%heads);
            /* A failed track may contain usable sectors. The following
             * read pass diagnoses metadata and marks only bad data. */
            if (e && e!=-FS_EIO) return e;
            if ((e=format_live(v,r->generation))) return e;
            format_progress(v,CIUKI_FORMAT_PHASE_TRACKS,(track+1)*sectors_per_track,g->sectors);
            fs_service();
        }
    }
    e=format_sectors(v,r->generation,g,0,1,b,false);
    if (e) return e;
    if (v->drive>=2) {
        sectors_per_track=fs_rd16(b+24); heads=fs_rd16(b+26);
        /* Blank fixed/USB partitions have no previous BPB geometry.
         * Saturated LBA-assist CHS is advisory; all I/O remains bounded LBA. */
        if (!sectors_per_track || sectors_per_track>63) sectors_per_track=63;
        if (!heads || heads>255) heads=255;
    }
    else if (!(r->flags&CIUKI_FORMAT_LOW_LEVEL) && fs_rd16(b+11)==512 && fs_rd16(b+26)==2 &&
             (fs_rd16(b+24)==9 || fs_rd16(b+24)==15 || fs_rd16(b+24)==18 || fs_rd16(b+24)==36))
        sectors_per_track=fs_rd16(b+24);
    if (!(r->flags&CIUKI_FORMAT_QUICK)) {
        format_progress(v,CIUKI_FORMAT_PHASE_SCAN,0,g->sectors);
        for (uint32_t lba=0;lba<g->sectors;) {
            unsigned n=v->drive<2 ? 1 : g->sectors-lba<per ? g->sectors-lba : per;
            e=format_sectors(v,r->generation,g,lba,n,b,false);
            if (e) {
                if (e!=-FS_EIO || v->drive>=2 || g->type!=12 || lba<g->data ||
                    lba>=g->data+g->clusters*g->spc || format_live(v,r->generation)) return e;
                unsigned cluster=2+(lba-g->data)/g->spc;
                bad[cluster/8]|=(uint8_t)(1u<<(cluster%8));
            }
            lba+=n; format_progress(v,CIUKI_FORMAT_PHASE_SCAN,lba,g->sectors); fs_service();
        }
    }
    memset(b,0,bps);
    uint32_t end=g->data+(g->type==32 ? g->spc : 0);
    format_progress(v,CIUKI_FORMAT_PHASE_METADATA,0,end);
    e=format_sectors(v,r->generation,g,0,1,b,true);
    if (!e) e=format_flush(v,r->generation);
    if (e) return e;
    /* Reserved sectors, both FATs and the root directory/cluster. */
    memset(b,0,4096);
    for (uint32_t lba=1;lba<end;) {
        unsigned n=end-lba<per ? end-lba : per;
        e=format_sectors(v,r->generation,g,lba,n,b,true); if (e) return e;
        lba+=n; format_progress(v,CIUKI_FORMAT_PHASE_METADATA,lba,end); fs_service();
    }
    for (unsigned copy=0;copy<2;copy++) {
        memset(b,0,bps);
        unsigned media=v->drive<2 ? (v->fat.media ? v->fat.media : 0xf0) : 0xf8;
        if (g->type==12) { b[0]=(uint8_t)media; b[1]=0xff; b[2]=0xff; }
        else if (g->type==16) { fs_wr16(b,(uint16_t)(0xff00u|media)); fs_wr16(b+2,0xffff); }
        else { fs_wr32(b,0x0fffff00u|media); fs_wr32(b+4,0x0fffffff); fs_wr32(b+8,0x0fffffff); }
        e=format_sectors(v,r->generation,g,g->reserved+copy*g->fat,1,b,true); if (e) return e;
    }
    /* Bad clusters exist only on diskettes (512-byte sectors). */
    if (g->type==12 && bps==512) { e=format_bad_fat(v,r,g,bad,b); if (e) return e; }
    if (memcmp(label,"           ",11)) {
        memset(b,0,bps); memcpy(b,label,11); b[11]=8;
        uint32_t root=g->type==32 ? g->data : g->reserved+2*g->fat;
        e=format_sectors(v,r->generation,g,root,1,b,true); if (e) return e;
    }
    if (g->type==32) {
        /* FSInfo: its fields are in the sector's first 512 bytes whatever
         * its size (fatgen103 FSInfo offsets; mkfs.fat writes 512 bytes
         * of it into the zeroed logical sector). */
        memset(b,0,bps); fs_wr32(b,0x41615252); fs_wr32(b+484,0x61417272);
        fs_wr32(b+488,g->clusters-1); fs_wr32(b+492,3); fs_wr32(b+508,0xaa550000);
        e=format_sectors(v,r->generation,g,1,1,b,true);
        if (!e) e=format_sectors(v,r->generation,g,7,1,b,true);
        if (e) return e;
    }
    uint32_t serial=storage_format_serial(previous);
    format_boot(b,g,v,label,serial,sectors_per_track,heads);
    if (g->type==32) e=format_sectors(v,r->generation,g,6,1,b,true);
    if (!e && v->formatting && __atomic_load_n(&v->format_generation,__ATOMIC_ACQUIRE)==r->generation) {
        uint32_t running=CIUKI_FORMAT_RUNNING;
        if (!__atomic_compare_exchange_n(&v->format_state,&running,CIUKI_FORMAT_COMMITTING,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
            e=running==CIUKI_FORMAT_CANCEL_REQUESTED ? -CIUKI_ECANCELED : -FS_EBUSY;
    }
    if (!e) format_progress(v,CIUKI_FORMAT_PHASE_COMMIT,0,1);
    if (!e) fs_service();
    if (!e) e=format_publish_boot(v,r->generation,b,check,bps);
    if (!e) format_progress(v,CIUKI_FORMAT_PHASE_COMMIT,1,1);
    return e;
}
static int format_write(struct storage_volume *v, const struct ciuki_media_format *r,
                         const struct removable_geometry *g, const char label[11], uint8_t *b, uint32_t previous)
{
    /* The read-back shares b's page while two sectors fit in it. */
    uint8_t *spare=g->bps*2u>4096u ? fs_page_alloc() : 0;
    if (g->bps*2u>4096u && !spare) return -FS_ENOMEM;
    int e=format_write_sectors(v,r,g,label,b,spare ? spare : b+g->bps,previous);
    if (spare) fs_page_free(spare);
    return e;
}
/* fx-usbstick round 4: exFAT FORMAT. The volume is made by the unmodified
 * exfatprogs 1.4.5 mkfs.exfat (third_party/exfatprogs, the port in
 * fs/exfat/mkfs, exfat_mkfs_bridge.h), run as
 *   mkfs.exfat -q -F -P none -i <serial> [-L <label>] <volume>
 * over the services below: whole logical sectors of the volume's partition
 * view (format_transfer, the FAT formatter's fenced device path), partial
 * sectors read-modified-written through one page. The Main and Backup Boot
 * Sectors (logical sectors 0 and 12, Microsoft exFAT specification section
 * 3, Table 2, and 3.1) are held and the device keeps zeros there until mkfs.exfat has
 * finished: the backup is then written and the main one published last with
 * format_publish_boot's flush, write, flush and read-back, as the FAT
 * formatter publishes its boot sector; a failure or cancellation before that
 * leaves no recognizable volume (format_invalidate). The surface check of a
 * full FORMAT reads the volume first, as for FAT on USB media. */
struct exfat_format {
    struct storage_volume *v;
    uint32_t generation;
    unsigned bps;
    uint8_t *page;              /* partial sectors and copies (one page) */
    uint8_t *held[2];           /* logical sectors 0 and 12 */
    uint64_t written, estimate;
};
#define EXFAT_FORMAT_BACKUP 12u
static uint8_t *exfat_held(struct exfat_format *f, uint64_t sector)
{ return sector==0 ? f->held[0] : sector==EXFAT_FORMAT_BACKUP ? f->held[1] : 0; }
static int exfat_format_sectors(struct exfat_format *f, uint64_t sector, unsigned n, bool write)
{
    unsigned k=f->bps/512;
    /* fx-usbstick round 5: 64-bit LBAs (blkdev, usb_storage READ(16)/WRITE(16));
     * the partition view bounds them by its capacity. */
    if (n>4096u/f->bps) return -FS_EINVAL;
    return format_transfer(f->v,f->generation,sector*k,n*k,f->page,write);
}
static int exfat_svc_io(struct exfat_format *f, uint64_t offset, uint8_t *in, const uint8_t *out, uint32_t bytes)
{
    const unsigned bps=f->bps, per=4096u/bps;
    while (bytes) {
        uint64_t sector=offset/bps;
        unsigned at=(unsigned)(offset%bps), n=bps-at<bytes ? bps-at : bytes;
        uint8_t *held=exfat_held(f,sector);
        int e=0;
        if (held) {
            if (out) memcpy(held+at,out,n); else memcpy(in,held+at,n);
        } else if (!at && n==bps) {
            /* A run of whole sectors, at most a page, none of them held. */
            unsigned count=1;
            while (count<per && (uint64_t)(count+1)*bps<=bytes && !exfat_held(f,sector+count)) count++;
            n=count*bps;
            if (out) { memcpy(f->page,out,n); e=exfat_format_sectors(f,sector,count,true); }
            else { e=exfat_format_sectors(f,sector,count,false); if (!e) memcpy(in,f->page,n); }
        } else {
            e=exfat_format_sectors(f,sector,1,false);
            if (!e && out) { memcpy(f->page+at,out,n); e=exfat_format_sectors(f,sector,1,true); }
            else if (!e) memcpy(in,f->page+at,n);
        }
        if (e) return e;
        if (out) {
            f->written+=n;
            format_progress(f->v,CIUKI_FORMAT_PHASE_METADATA,f->written<f->estimate ? f->written : f->estimate,f->estimate);
            fs_service();
        }
        offset+=n; bytes-=n;
        if (in) in+=n;
        if (out) out+=n;
    }
    return 0;
}
static int exfat_svc_read(void *ctx, uint64_t offset, void *buf, uint32_t bytes)
{ return exfat_svc_io(ctx,offset,buf,0,bytes); }
static int exfat_svc_write(void *ctx, uint64_t offset, const void *buf, uint32_t bytes)
{ return exfat_svc_io(ctx,offset,0,buf,bytes); }
static int exfat_svc_flush(void *ctx) { struct exfat_format *f=ctx; return format_flush(f->v,f->generation); }
static void *exfat_svc_alloc(void *ctx, uint32_t bytes)
{
    (void)ctx;
    if (bytes<=KHEAP_MAX_REQUEST) { void *p=fs_alloc(bytes); if (p) memset(p,0,bytes); return p; }
    return fs_contig_alloc(bytes); /* zeroed */
}
static void exfat_svc_free(void *ctx, void *p, uint32_t bytes)
{ (void)ctx; if (bytes<=KHEAP_MAX_REQUEST) fs_free(p); else fs_contig_free(p,bytes); }
/* FILETIME (100 ns since 1601) to nanoseconds since 1970. */
static uint64_t exfat_svc_clock(void *ctx, bool monotonic)
{
    (void)ctx;
    if (monotonic) return (uint64_t)fs_now_ms()*1000000u;
    uint64_t ft=fs_filetime_now();
    return ft>116444736000000000ull ? (ft-116444736000000000ull)*100u : 0;
}
static void exfat_svc_log(void *ctx, const char *line)
{ struct exfat_format *f=ctx; klog("[format] drive=%c mkfs.exfat: %s",'A'+f->v->drive,line); }
/* The exFAT label rule (Microsoft exFAT specification 7.3.3: the FileName
 * invalid characters of 7.7.3, Table 35; at most 11 UTF-16 units): UTF-8
 * (RFC 3629), no character below 20h, none of " * / : < > ? \ |. Case is
 * kept. fx-usbstick round 5: at most 11 UTF-16 units, a character above
 * U+FFFF counting two (exfatprogs exfat_utf16_enc, VOLUME_LABEL_MAX_LEN),
 * so up to 33 bytes from long_label; label[] holds at most 11 bytes.
 * label: NUL-terminated (format_request_label). */
static int exfat_format_label(const char *label)
{
    unsigned n=0,units=0;
    while (label[n]) n++;
    for (unsigned i=0;i<n;) {
        const uint8_t *p=(const uint8_t *)label+i;
        uint32_t c=p[0]; unsigned len=1;
        if (c>=0x80) {
            len=c>=0xf0 && c<=0xf4 ? 4 : c>=0xe0 && c<0xf0 ? 3 : c>=0xc2 && c<0xe0 ? 2 : 0;
            if (!len || i+len>n) return -FS_EINVAL;
            c&=0x7fu>>len;
            for (unsigned j=1;j<len;j++) { if ((p[j]&0xc0)!=0x80) return -FS_EINVAL; c=c<<6|(p[j]&0x3fu); }
            if ((len==3 && c<0x800) || (len==4 && (c<0x10000 || c>0x10ffff)) || (c>=0xd800 && c<=0xdfff)) return -FS_EINVAL;
        }
        if (c<0x20) return -FS_EINVAL;
        for (const char *bad="\"*/:<>?\\|";*bad;bad++) if (c==(uint8_t)*bad) return -FS_EINVAL;
        units+=c>0xffff ? 2 : 1;
        if (units>11) return -FS_EINVAL;
        i+=len;
    }
    return 0;
}
/* fx-usbstick round 5: the request's label (abi.h MEDIA_FORMAT): long_label
 * with CIUKI_FORMAT_LONG_LABEL in a 104-byte record, label[] otherwise; 0
 * when its field holds no NUL. */
static const char *format_request_label(const struct ciuki_media_format *r)
{
    bool wide=r->size==sizeof(*r) && (r->flags&CIUKI_FORMAT_LONG_LABEL);
    const char *l=wide ? r->long_label : r->label;
    size_t size=wide ? sizeof(r->long_label) : sizeof(r->label);
    for (size_t i=0;i<size;i++) if (!l[i]) return l;
    return 0;
}
/* The FAT rule on a request label: at most 11 bytes (format_label). */
static int format_request_fat_label(const char *label, char padded[11])
{
    char field[12]={0};
    size_t n=0;
    while (label[n]) if (++n>11) return -FS_EINVAL;
    memcpy(field,label,n);
    return format_label(field,padded);
}
/* GET and FORMAT answers of both record sizes: label[] the whole characters
 * that fit in 11 bytes, sectors saturated; size 104 also the whole label and
 * the 64-bit capacity. */
static void format_answer(struct ciuki_media_format *r, uint64_t units, const char *label)
{
    r->sectors=units>UINT32_MAX ? UINT32_MAX : (uint32_t)units;
    memset(r->label,0,sizeof(r->label));
    fs_ro_label_copy(r->label,sizeof(r->label),label);
    if (r->size==sizeof(*r)) {
        r->total_sectors=units;
        memset(r->long_label,0,sizeof(r->long_label));
        fs_ro_label_copy(r->long_label,sizeof(r->long_label),label);
    }
}
/* exfatprogs exfat_set_default_cluster_size: Microsoft's exFAT table
 * ("Default cluster size for NTFS, FAT, and exFAT"). Progress only. */
static uint64_t exfat_format_estimate(uint64_t bytes, unsigned bps)
{
    uint64_t cluster=bytes<(7ull<<20) ? 512 : bytes<=(256ull<<20) ? 4096 : bytes<=(32ull<<30) ? 32768 : 131072;
    return 65536+48ull*bps+bytes/cluster/8+3*cluster;
}
/* Windows formats exFAT from 7 MB to 256 TB (the same table: 128 KiB
 * clusters from 32 GB; its row above 256 TB is "not supported"). With
 * exfatprogs' default 128 KiB cluster that is 2^31 clusters, inside the
 * specification's 2^32-11 (EXFAT_MAX_NUM_CLUSTER). fx-usbstick round 5: the
 * 104-byte record carries the 64-bit capacity; round 4 stopped at 2 TiB. */
#define EXFAT_FORMAT_MAX_UNITS ((256ull<<40)/512)
static bool exfat_format_fits(uint64_t units)
{ return units>=(7ull<<20)/512 && units<=EXFAT_FORMAT_MAX_UNITS; }
static int format_exfat(struct storage_volume *v, const struct ciuki_media_format *r, const char *label, uint32_t previous,
                        uint8_t *b)
{
    struct blkdev *view=blkpart_device(&v->part);
    unsigned bps=blkdev_logical_block_size(view);
    uint64_t sectors=v->part.block.capacity/(bps/512);
    struct exfat_format f={v,r->generation,bps,b,{0,0},0,exfat_format_estimate(sectors*bps,bps)};
    if (!sectors) return -FS_EINVAL;
    int e=0;
    if (!(r->flags&CIUKI_FORMAT_QUICK)) {
        const unsigned per=4096u/bps;
        format_progress(v,CIUKI_FORMAT_PHASE_SCAN,0,sectors);
        for (uint64_t at=0;at<sectors && !e;) {
            unsigned n=sectors-at<per ? (unsigned)(sectors-at) : per;
            e=exfat_format_sectors(&f,at,n,false);
            at+=n; format_progress(v,CIUKI_FORMAT_PHASE_SCAN,at,sectors); fs_service();
        }
        if (e) return e;
    }
    f.held[0]=fs_page_alloc(); f.held[1]=fs_page_alloc();
    uint8_t *check=fs_page_alloc();
    if (!f.held[0] || !f.held[1] || !check) e=-FS_ENOMEM;
    format_progress(v,CIUKI_FORMAT_PHASE_METADATA,0,f.estimate);
    /* No recognizable boot sector from here until the publication. */
    if (!e) { memset(b,0,bps); e=exfat_format_sectors(&f,0,1,true); }
    if (!e && sectors>EXFAT_FORMAT_BACKUP) { memset(b,0,bps); e=exfat_format_sectors(&f,EXFAT_FORMAT_BACKUP,1,true); }
    if (!e) e=format_flush(v,r->generation);
    if (!e) {
        struct exfat_mkfs_request q={.bytes=sectors*bps,.start_bytes=v->part.start*512,.sector_size=bps,
            .serial=storage_format_serial(previous),.partition=v->partition!=0,.removable=true,.label=label};
        struct exfat_mkfs_services svc={&f,exfat_svc_alloc,exfat_svc_free,exfat_svc_read,exfat_svc_write,exfat_svc_flush,
            exfat_svc_clock,exfat_svc_log};
        e=exfat_mkfs_run(&q,&svc);
        klog("[format] drive=%c fs=exfat bytes=%llu bps=%u serial=%08x written=%llu result=%d",'A'+v->drive,
             (unsigned long long)q.bytes,bps,q.serial,(unsigned long long)f.written,e);
    }
    const uint8_t *boot=f.held[0];
    if (!e && (fs_rd16(boot+510)!=0xaa55 || memcmp(boot+3,"EXFAT   ",8) || boot[108]!=__builtin_ctz(bps) ||
               memcmp(boot,f.held[1],bps))) e=-FS_EIO;
    if (!e && v->formatting && __atomic_load_n(&v->format_generation,__ATOMIC_ACQUIRE)==r->generation) {
        uint32_t running=CIUKI_FORMAT_RUNNING;
        if (!__atomic_compare_exchange_n(&v->format_state,&running,CIUKI_FORMAT_COMMITTING,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
            e=running==CIUKI_FORMAT_CANCEL_REQUESTED ? -CIUKI_ECANCELED : -FS_EBUSY;
    }
    if (!e) { format_progress(v,CIUKI_FORMAT_PHASE_COMMIT,0,1); fs_service(); }
    if (!e) { memcpy(b,f.held[1],bps); e=exfat_format_sectors(&f,EXFAT_FORMAT_BACKUP,1,true); }
    if (!e) e=format_publish_boot(v,r->generation,boot,check,bps);
    if (!e) format_progress(v,CIUKI_FORMAT_PHASE_COMMIT,1,1);
    if (!e) memcpy(b,boot,512); /* the caller's identity snapshot reads it */
    fs_page_free(check); fs_page_free(f.held[1]); fs_page_free(f.held[0]);
    return e;
}
/* Namespace held, volume reserved, v detached. Mount v's partition through
 * a removable fs_ro slot (exfat_ops or ntfs_ops) and attach it at its letter,
 * as add_removable publishes such a volume. boot0: its boot sector or 0. */
static int format_attach_ro(struct storage *s, struct storage_volume *v, struct blkdev *dev, const struct fs_ro_ops *ops,
                            const uint8_t *boot0)
{
    unsigned d=v->drive;
    struct partition p={.start=v->part.start,.count=v->part.block.capacity,.type=v->part_type};
    v->rofs=removable_ro_slot(s,dev,&p,ops,d,v->partition);
    if (!v->rofs) return -FS_ENOSPC;
    struct storage_ntfs *n=v->rofs;
    v->io=(struct blkdev){.read=volume_read,.write=volume_write,.capacity=p.count,.sector_size=512,.ctx=v};
    refresh_volume(v);
    v->fat.mounted=false; v->fat.type=0; v->fat.preparing=false;
    n->mounting=true; refresh_ntfs(n);
    int e=dev->quarantined ? -FS_EIO : VFS_IO(&s->vfs,fs_ro_mount(&n->ro,n->ops,&s->cache,&n->io,0,n->io.capacity));
    if (!e && d>=2) VFS_IO_VOID(&s->vfs,identity_snapshot(v,false,ops==&exfat_ops ? REMOVABLE_EXFAT : REMOVABLE_NTFS,boot0));
    if (!e) e=vfs_attach_ro_locked(&s->vfs,d,&n->ro);
    if (e && n->ro.mounted && s->vfs.ro_volumes[d]!=&n->ro) VFS_IO_VOID(&s->vfs,fs_ro_unmount(&n->ro));
    n->mounting=false; n->error=e;
    klog("[usb-storage] volume drive=%c part=%u fs=%s mode=%s label=%s error=%d reason=format",
         'A'+d,v->partition,ops->name,n->ro.writable ? "rw" : "ro",n->ro.volume_label,e);
    if (e) { removable_ro_release(s,v); return e; }
    v->read_gate=true; v->read_sequence=++s->sequence;
    v->present=true; v->unformatted=false; s->vfs.drive_flags[d]|=VFS_DRIVE_REMOVABLE;
    return 0;
}
/* mkfs.exfat runs once at a time (exfat_mkfs_bridge.h) and VFS_IO gives
 * the namespace up: a second exFAT FORMAT is refused before its volume is
 * detached. Namespace lock. */
static bool exfat_format_running;
/* The FAT family of an MBR system ID (partition.h fat_partition). */
static unsigned format_partition_family(uint8_t type)
{ return type==0x0b || type==0x0c ? 32 : type==0x0e || type==0x06 || type==0x04 ? 16 : type==0x01 ? 12 : 0; }
/* Typed metadata only. Mount a private read-only view with the existing FAT
 * parser; expose no file contents or raw data. Namespace is held on entry. */
int storage_partition_info(struct storage *s,unsigned disk,const struct partition *p,struct ciuki_disk_format *r)
{
    struct storage_volume *v=fs_page_alloc(); if(!v)return -FS_ENOMEM;
    memset(v,0,sizeof(*v));
    int e=blkpart_init(&v->part,s->raw[disk].dev,p);
    struct blkdev *view=e ? 0 : blkpart_device(&v->part);
    if(!e) {
        struct vfs_io_state io=vfs_io_begin_locked(&s->vfs);
        e=fat_mount_lazy(&v->fat,&s->cache,view,0,p->count);
        vfs_io_end_locked(&s->vfs,io);
    }
    r->filesystem=e ? 0 : v->fat.type;memset(r->label,0,sizeof(r->label));
    if(!e) memcpy(r->label,v->fat.volume_label,11);
    fat_census_end(&v->fat);if(view)cache_invalidate(&s->cache,view,true);fs_page_free(v);
    return e==-FS_EINVAL ? 0 : e;
}
/* Namespace held by disklease.c, which validates the exact live partition
 * and excludes every mounted/active/system extent under the editor lease.
 * Reuse the removable formatter's geometry, surface check and boot-last
 * publication on a private bounded blkpart; never publish a transient FAT. */
int storage_format_partition(struct storage *s,unsigned disk,const struct partition *p,struct ciuki_disk_format *r)
{
    unsigned family=p->type==0x0b || p->type==0x0c ? 32 : p->type==0x0e || p->type==6 || p->type==4 ? 16 : p->type==1 ? 12 : 0;
    struct removable_geometry g;
    char label[11];
    if ((r->filesystem!=32 && (!family || r->filesystem!=family)) || (r->flags&~CIUKI_FORMAT_QUICK) ||
        format_label(r->label,label) ||
        !format_geometry(p->count,r->filesystem,false,blkdev_logical_block_size(s->raw[disk].dev),&g)) return -FS_EINVAL;
    _Static_assert(sizeof(struct storage_volume)<=4096,"format view fits one page");
    struct storage_volume *v=fs_page_alloc();
    uint8_t *buffer=fs_page_alloc();
    if (!v || !buffer) { fs_page_free(v); fs_page_free(buffer); return -FS_ENOMEM; }
    memset(v,0,sizeof(*v)); v->drive=4;
    int e=blkpart_init(&v->part,s->raw[disk].dev,p);
    struct ciuki_media_format f={.generation=s->raw[disk].dev->media_generation,.flags=r->flags};
    if (!e) {
        struct vfs_io_state io=vfs_io_begin_locked(&s->vfs);
        e=format_write(v,&f,&g,label,buffer,0);   /* fx-sshchk: the old rule gave every partition serial 1 */
        vfs_io_end_locked(&s->vfs,io);
    }
    fs_page_free(buffer); fs_page_free(v);
    return e;
}
int storage_format_removable(struct storage *s, struct ciuki_media_format *r, bool execute)
{
    /* fx-usbstick round 5: the 104-byte record or its 52-byte first part
     * (abi.h MEDIA_FORMAT); a 52-byte record is never read or written past
     * reserved. */
    if (!r || r->version!=CIUKI_MEDIA_VERSION || (r->size!=sizeof(*r) && r->size!=CIUKI_MEDIA_FORMAT_V1_SIZE) ||
        r->drive>=26 || !r->generation || r->reserved) return -FS_EINVAL;
    if (!s || !s->ready || s->stopped) return -FS_ENOENT;
    if (s->setup_mode || r->drive==2 || r->drive==3) return -FS_EROFS;
    unsigned d=r->drive;
    bool wide=r->size==sizeof(*r);
    struct removable_geometry g;
    char label[11];
    /* fx-usbstick round 4: exFAT (exfatprogs mkfs.exfat, format_exfat). */
    bool exfat=r->filesystem==CIUKI_FORMAT_FS_EXFAT;
    const char *request_label=format_request_label(r);
    if (execute && ((r->flags&~(CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LOW_LEVEL|(wide ? CIUKI_FORMAT_LONG_LABEL : 0))) ||
        (!exfat && !format_family(r->filesystem)) || !request_label ||
        (exfat ? exfat_format_label(request_label) : format_request_fat_label(request_label,label)))) return -FS_EINVAL;
    vfs_lock(&s->vfs,0);
    struct storage_volume *v=&s->volumes[d];
    struct blkdev *dev=v->part.parent;
    /* A mounted FAT, a mounted exFAT/NTFS USB volume (fs_ro) or retained
     * unformatted media. */
    bool mounted_ro=v->rofs && s->vfs.ro_volumes[d]==&v->rofs->ro && v->rofs->ro.mounted;
    int e=!v->present || (!v->unformatted && !mounted_ro && (s->vfs.volumes[d]!=&v->fat || !v->fat.mounted)) ? -FS_ENOENT :
        !v->removable ? -FS_EROFS : !dev || dev->quarantined || dev->media_generation!=r->generation ? -FS_EIO : 0;
    if (!e && execute && (r->flags&CIUKI_FORMAT_LOW_LEVEL) && (d>=2 || (r->flags&CIUKI_FORMAT_QUICK) || exfat)) e=-FS_EINVAL;
    if (!e && (!dev->read || !blkdev_durable(dev))) e=-FS_EROFS;
    uint32_t mask=0;
    for (unsigned i=0;!e && i<26;i++) if (s->volumes[i].removable && s->volumes[i].part.parent==dev) {
        if (i!=d && (s->volumes[i].present || s->volumes[i].formatting || s->volumes[i].fat.preparing)) e=-FS_EBUSY;
        /* Include retained letters too: remove_removable reserves this
         * same union, so no late extension can enter a waiting path. */
        mask|=vfs_drive_mask(i);
    }
    /* A capacity over 32 bits needs the 104-byte record (total_sectors). */
    if (!e && !wide && v->part.block.capacity>UINT32_MAX) e=-FS_EOPNOTSUPP;
    /* fx-usbstick round 3: a disk with larger logical blocks (4 KiB-sector
     * USB disks) is formatted with its own sector size (format_geometry), as
     * mkfs.fat does; round 2 refused it. */
    unsigned bps=dev ? blkdev_logical_block_size(dev) : 512;
    if (!e && d<2 && bps!=512) e=-FS_EOPNOTSUPP;
    /* A partitioned volume keeps its FAT family: the mounted FAT's, or for an
     * exFAT/NTFS volume the one its MBR system ID names (none for 07h or
     * GPT). fx-usbstick round 4: exFAT for every USB volume of 7 MB or more
     * (Windows' exFAT table) when the kernel has the mkfs and driver ports. */
    unsigned keep=!v->partition ? 0 : mounted_ro ? format_partition_family(v->part_type) : v->fat.type;
    uint32_t supported=0;
    static const unsigned families[]={12,16,32};
    for (unsigned i=0;!e && i<3;i++) {
        unsigned type=families[i];
        if (v->partition && type!=keep) continue;
        if (format_geometry(v->part.block.capacity,type,d<2,bps,&g)) supported|=format_family(type);
    }
    if (!e && d>=2 && &exfat_mkfs_run && &exfat_ops && exfat_format_fits(v->part.block.capacity)) supported|=CIUKI_FORMAT_EXFAT;
    if (!e && execute && !(supported&(exfat ? CIUKI_FORMAT_EXFAT : format_family(r->filesystem)))) e=-FS_EOPNOTSUPP;
    if (!e && !execute) {
        /* Blank media (and an NTFS volume, which FORMAT cannot recreate):
         * FAT32 where it fits, exFAT above 32 GiB as Windows proposes. */
        unsigned proposed=d<2 ? 12 : (supported&CIUKI_FORMAT_EXFAT) && (v->part.block.capacity>(32ull<<30)/512 ||
            !(supported&(CIUKI_FORMAT_FAT32|CIUKI_FORMAT_FAT16|CIUKI_FORMAT_FAT12))) ? CIUKI_FORMAT_FS_EXFAT :
            (supported&CIUKI_FORMAT_FAT32) ? 32 : (supported&CIUKI_FORMAT_FAT16) ? 16 : 12;
        bool is_exfat=mounted_ro && v->rofs->ops==&exfat_ops;
        r->filesystem=v->unformatted || (mounted_ro && !is_exfat) ? proposed : is_exfat ? CIUKI_FORMAT_FS_EXFAT : v->fat.type;
        r->flags=v->unformatted ? CIUKI_FORMAT_UNFORMATTED : 0;
        r->cluster_bytes=is_exfat && v->identity.kind==STORAGE_IDENTITY_EXFAT ?
            1u<<(v->identity.boot[42]+v->identity.boot[43]) : mounted_ro ? 0 : (uint32_t)v->fat.spc*512;
        r->supported_filesystems=supported;
        /* The fs_ro label is UTF-8 (format_answer keeps whole characters). */
        char fat_label[12]={0}; memcpy(fat_label,v->fat.volume_label,11);
        format_answer(r,v->part.block.capacity,mounted_ro ? v->rofs->ro.volume_label : fat_label);
    }
    if (!e && execute) {
        vfs_reserve_locked(&s->vfs,mask);
        /* Recheck after reservation waits: safe/surprise removal may have
         * changed publication while we yielded the namespace. */
        mounted_ro=v->rofs && s->vfs.ro_volumes[d]==&v->rofs->ro && v->rofs->ro.mounted;
        if (!v->present || (!v->unformatted && !mounted_ro && s->vfs.volumes[d]!=&v->fat) || dev!=v->part.parent ||
            dev->quarantined || dev->media_generation!=r->generation) e=-FS_EIO;
        uint8_t *buffer=0; bool detached=false,claimed=false; uint32_t previous_serial=0;
        const struct fs_ro_ops *was_ro=mounted_ro ? v->rofs->ops : 0;
        if (!e) { buffer=fs_page_alloc(); if (!buffer) e=-FS_ENOMEM; }
        if (!e && !exfat && !format_geometry(v->part.block.capacity,r->filesystem,d<2,bps,&g)) e=-FS_EINVAL;
        if (!e && exfat && exfat_format_running) e=-FS_EBUSY;
        bool exfat_owner=!e && exfat;
        if (exfat_owner) exfat_format_running=true;
        if (!e) {
            v->formatting=true;
            claimed=true;
            __atomic_store_n(&v->format_generation,r->generation,__ATOMIC_RELEASE);
            __atomic_store_n(&v->format_error,0,__ATOMIC_RELAXED);
            format_progress(v,CIUKI_FORMAT_PHASE_NONE,0,0);
            __atomic_store_n(&v->format_state,CIUKI_FORMAT_RUNNING,__ATOMIC_RELEASE);
            previous_serial=v->unformatted || mounted_ro ? 0 : v->fat.volume_serial;   /* fx-sshchk: before the removal clears it */
            e=storage_remove_removable_locked(s,dev,false);
            detached=!e;
        }
        if (!e) {
            v->safely_removed=false;
            if (exfat) {
                e=VFS_IO(&s->vfs,format_exfat(v,r,request_label,previous_serial,buffer));
                if (!e) e=format_live(v,r->generation);
                if (!e) e=format_attach_ro(s,v,dev,&exfat_ops,buffer);
                if (!e) {
                    r->cluster_bytes=v->identity.kind==STORAGE_IDENTITY_EXFAT ? 1u<<(v->identity.boot[42]+v->identity.boot[43]) : 0;
                    r->supported_filesystems=supported;
                    format_answer(r,v->part.block.capacity,v->rofs->ro.volume_label);
                } else { v->error=e; v->read_gate=false; }
            } else {
                e=VFS_IO(&s->vfs,format_write(v,r,&g,label,buffer,previous_serial));
                if (!e) {
                    refresh_volume(v);
                    e=VFS_IO(&s->vfs,fat_prepare_removable(&v->fat,&s->cache,&v->io,0,v->io.capacity));
                    v->fat.preparing=false;
                    v->fat.write_through=true;
                }
                if (!e) { v->read_gate=true; e=VFS_IO(&s->vfs,fat_enable_write_removable(&v->fat)); }
                if (!e) e=format_live(v,r->generation);
                /* fx-usbstick round 3: the new volume's identity (serial, BPB,
                 * label) is what a later UNIT ATTENTION's verify compares. */
                if (!e && d>=2) VFS_IO_VOID(&s->vfs,identity_snapshot(v,false,REMOVABLE_FAT,0));
                if (!e) e=vfs_attach_locked(&s->vfs,d,&v->fat);
                if (!e) {
                    v->present=true; v->unformatted=false; s->vfs.drive_flags[d]|=VFS_DRIVE_REMOVABLE;
                    /* sectors: 512-byte units, as GET reports the capacity. */
                    char fat_label[12]={0}; memcpy(fat_label,v->fat.volume_label,11);
                    r->cluster_bytes=g.spc*g.bps; r->supported_filesystems=supported;
                    format_answer(r,(uint64_t)g.sectors*(g.bps/512),fat_label);
                } else {
                    v->error=e; v->fat.mounted=false; v->read_gate=false;
                    cache_invalidate(&s->cache,&v->io,true);
                }
            }
        }
        if (e && detached && dev==v->part.parent && !dev->quarantined && dev->media_generation==r->generation &&
            ((r->flags&CIUKI_FORMAT_LOW_LEVEL) || __atomic_load_n(&v->format_phase,__ATOMIC_ACQUIRE)>=CIUKI_FORMAT_PHASE_METADATA)) {
            /* A partial FAT must not survive as mountable. Cancellation is
             * deliberately ignored only for this boot-sector invalidation.
             * fx-usbstick round 4: an exFAT attempt also clears the Backup
             * Boot Sector (logical sector 12). */
            int invalid=VFS_IO(&s->vfs,format_invalidate(v,r->generation,buffer));
            if (!invalid && exfat && v->part.block.capacity/(bps/512)>EXFAT_FORMAT_BACKUP) {
                struct exfat_format f={v,r->generation,bps,buffer,{0,0},0,0};
                memset(buffer,0,bps);
                invalid=VFS_IO(&s->vfs,exfat_format_sectors(&f,EXFAT_FORMAT_BACKUP,1,true));
                if (!invalid) invalid=VFS_IO(&s->vfs,format_flush(v,r->generation));
            }
            if (invalid) { e=invalid; v->error=e; }
            v->unformatted=true; v->fat.mounted=false; v->read_gate=false;
            v->present=dev==v->part.parent && !dev->quarantined && dev->media_generation==r->generation;
            if (v->present) s->vfs.drive_flags[d]|=VFS_DRIVE_REMOVABLE;
            else s->vfs.drive_flags[d]&=~VFS_DRIVE_REMOVABLE;
            cache_invalidate(&s->cache,&v->io,true); namespace_changed();
        } else if (e && detached && dev==v->part.parent && !dev->quarantined && dev->media_generation==r->generation) {
            /* A surface-read cancellation has not changed the filesystem.
             * Restore the old mount rather than invalidating its data
             * (fx-usbstick round 4: an exFAT/NTFS one through fs_ro). */
            int restored=0;
            if (was_ro) restored=format_attach_ro(s,v,dev,was_ro,0);
            else if (!v->unformatted) {
                refresh_volume(v);
                restored=VFS_IO(&s->vfs,fat_prepare_removable(&v->fat,&s->cache,&v->io,0,v->io.capacity));
                v->fat.preparing=false; v->fat.write_through=true;
                if (!restored) { v->read_gate=true; restored=VFS_IO(&s->vfs,fat_enable_write_removable(&v->fat)); }
                if (!restored && dev->media_generation==r->generation && !dev->quarantined) restored=vfs_attach_locked(&s->vfs,d,&v->fat);
                else if (!restored) restored=-FS_EIO;
            }
            if (!restored) { v->present=true; s->vfs.drive_flags[d]|=VFS_DRIVE_REMOVABLE; namespace_changed(); }
            else { v->present=false; v->read_gate=false; v->fat.mounted=false; cache_invalidate(&s->cache,&v->io,true); }
        }
        if (claimed) {
            __atomic_store_n(&v->format_error,e ? (uint32_t)-e : 0,__ATOMIC_RELAXED);
            __atomic_store_n(&v->format_state,e==-CIUKI_ECANCELED ? CIUKI_FORMAT_CANCELLED : e ? CIUKI_FORMAT_FAILED : CIUKI_FORMAT_DONE,__ATOMIC_RELEASE);
        }
        v->formatting=false;
        if (exfat_owner) exfat_format_running=false;
        if (buffer) fs_page_free(buffer);
    }
    vfs_unlock(&s->vfs);
    return e;
}
int storage_format_status(struct storage *s,struct ciuki_media_format_status *r,bool cancel)
{
    if (!r || r->version!=CIUKI_MEDIA_VERSION || r->size!=sizeof(*r) || r->drive>=26 || !r->generation || r->reserved) return -FS_EINVAL;
    if (!s || !s->ready || s->stopped) return -FS_ENOENT;
    vfs_lock(&s->vfs,0);
    struct storage_volume *v=&s->volumes[r->drive]; struct blkdev *dev=v->part.parent;
    int e=!v->removable || !dev ? -FS_ENOENT : dev->quarantined || dev->media_generation!=r->generation ? -FS_EIO : 0;
    if (!e && cancel) {
        if (s->setup_mode || !v->formatting || __atomic_load_n(&v->format_generation,__ATOMIC_ACQUIRE)!=r->generation) e=-FS_ENOENT;
        else {
            uint32_t state=CIUKI_FORMAT_RUNNING;
            if (!__atomic_compare_exchange_n(&v->format_state,&state,CIUKI_FORMAT_CANCEL_REQUESTED,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) && state!=CIUKI_FORMAT_CANCEL_REQUESTED) e=-FS_EBUSY;
        }
    }
    if (!e) {
        int copied=0;
        for (unsigned attempt=0;attempt<8 && !copied;attempt++) {
            uint32_t sequence=__atomic_load_n(&v->format_sequence,__ATOMIC_ACQUIRE);
            if (sequence&1) continue;
            r->phase=__atomic_load_n(&v->format_phase,__ATOMIC_RELAXED);
            r->completed=__atomic_load_n(&v->format_completed,__ATOMIC_RELAXED);
            r->total=__atomic_load_n(&v->format_total,__ATOMIC_RELAXED);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            copied=sequence==__atomic_load_n(&v->format_sequence,__ATOMIC_ACQUIRE);
        }
        if (!copied) e=-FS_EAGAIN;
        r->state=__atomic_load_n(&v->format_state,__ATOMIC_ACQUIRE);
        r->error=__atomic_load_n(&v->format_error,__ATOMIC_RELAXED);
        if (__atomic_load_n(&v->format_generation,__ATOMIC_ACQUIRE)!=r->generation) {
            r->state=r->phase=r->error=0; r->completed=r->total=0;
        }
    }
    vfs_unlock(&s->vfs); return e;
}
/* Whole-diskette operations: retained physical view, exclusive namespace,
 * source snapshot before any destination write, exact capacity and read-back. */
int storage_floppy_copy(struct storage *s, struct ciuki_floppy_image *r, storage_floppy_copy_fn copy, void *ctx, bool write)
{
    if (!s || !s->ready || s->stopped || !r || !copy || r->version!=CIUKI_MEDIA_VERSION ||
        r->size!=sizeof(*r) || r->drive>=2 || !r->generation || r->reserved ||
        (r->flags && (!write || r->flags!=CIUKI_FLOPPY_COMPARE)) ||
        !r->sectors || r->sectors>5760) return -FS_EINVAL;
    unsigned d=r->drive;
    vfs_lock(&s->vfs,0);
    vfs_reserve_locked(&s->vfs,vfs_drive_mask(d));
    struct storage_volume *v=&s->volumes[d]; struct blkdev *dev=v->part.parent;
    int e=!v->present || !v->removable || v->formatting ? -FS_EBUSY :
        !dev || dev->capacity!=r->sectors || v->partition ? -FS_EINVAL : format_live(v,r->generation);
    if (!e && r->flags==CIUKI_FLOPPY_COMPARE && v->unformatted) e=-FS_EINVAL;
    if (!e && write && !blkdev_durable(dev)) e=-FS_EROFS;
    uint8_t *check=0,*buffer=0,*boot=0;
    if (!e) {
        check=fs_page_alloc(); buffer=fs_page_alloc(); if (write) boot=fs_page_alloc();
        if (!check || !buffer || (write && !boot)) e=-FS_ENOMEM;
    }
    /* Retain the complete source boot sector before touching the medium.
     * A failed user copy must not invalidate an otherwise usable disk. */
    if (!e && write) e=copy(ctx,0,boot,512,false);
    bool held=false,claimed=false,blank=v->unformatted,readonly=v->fat.readonly;
    if (!e) {
        v->formatting=true; claimed=true;
        e=storage_remove_removable_locked(s,dev,false);
        if (!e) { held=true; v->safely_removed=false; }
    }
    if (!e && write && blank && floppy_format_track) {
        unsigned sectors=r->sectors==720 || r->sectors==1440 ? 9 : r->sectors==2400 ? 15 : r->sectors==5760 ? 36 : 18;
        for (unsigned track=0;!e && track<r->sectors/sectors;track++) {
            e=VFS_IO(&s->vfs,format_live(v,r->generation));
            if (!e) e=VFS_IO(&s->vfs,floppy_format_track(dev,track/2,track%2));
        }
    }
    bool boot_touched=false;
    if (!e && write && r->flags==CIUKI_FLOPPY_COMPARE) {
        for (uint32_t lba=0;!e && lba<r->sectors;) {
            unsigned n=r->sectors-lba<8 ? r->sectors-lba : 8;
            e=copy(ctx,(r->sectors+lba)*512,buffer,n*512,false);
            if (!e) e=VFS_IO(&s->vfs,format_transfer(v,r->generation,lba,n,check,false));
            if (!e && memcmp(check,buffer,n*512)) e=-FS_EAGAIN;
            lba+=n;
        }
    }
    if (!e && write) {
        memset(buffer,0,512); boot_touched=true;
        e=VFS_IO(&s->vfs,format_transfer(v,r->generation,0,1,buffer,true));
        if (!e) e=VFS_IO(&s->vfs,format_flush(v,r->generation));
        if (!e) e=VFS_IO(&s->vfs,format_transfer(v,r->generation,0,1,check,false));
        if (!e && memcmp(check,buffer,512)) e=-FS_EIO;
    }
    for (uint32_t lba=write ? 1 : 0;!e && lba<r->sectors;) {
        unsigned n=r->sectors-lba<8 ? r->sectors-lba : 8;
        if (write) e=copy(ctx,lba*512,buffer,n*512,false);
        if (!e) e=VFS_IO(&s->vfs,format_transfer(v,r->generation,lba,n,buffer,write));
        if (!e && !write) e=copy(ctx,lba*512,buffer,n*512,true);
        if (!e && write) e=VFS_IO(&s->vfs,format_flush(v,r->generation));
        if (!e && write) e=VFS_IO(&s->vfs,format_transfer(v,r->generation,lba,n,check,false));
        if (!e && write && memcmp(check,buffer,n*512)) e=-FS_EIO;
        lba+=n;
    }
    /* Only verified, durable data may become bootable. Publish sector zero
     * as a single sector, then verify it like every other transfer. */
    if (!e && write) {
        e=VFS_IO(&s->vfs,format_publish_boot(v,r->generation,boot,check,512));
    }
    /* Failed writes leave an unpublished raw identity for an explicit
     * retry/format; never remount a partially copied FAT as usable. */
    bool remounted=false;
    if (held && (!e || (write && !boot_touched))) {
        int deferred=e;
        refresh_volume(v);
        e=VFS_IO(&s->vfs,fat_prepare_removable(&v->fat,&s->cache,&v->io,0,v->io.capacity));
        v->fat.preparing=false; v->fat.write_through=true;
        /* Reading a write-protected source must not require a new write
         * session. Preserve its original read-only mount on return. */
        if (!e && (write || !readonly)) { v->read_gate=true; e=VFS_IO(&s->vfs,fat_enable_write_removable(&v->fat)); }
        if (!e) e=format_live(v,r->generation);
        if (!e) e=vfs_attach_locked(&s->vfs,d,&v->fat);
        if (!e) { v->present=true; v->unformatted=false; s->vfs.drive_flags[d]|=VFS_DRIVE_REMOVABLE; remounted=true; e=deferred; }
    }
    if (held && e && !remounted) {
        if (write && boot_touched) {
            /* Also undo publication when readback or FAT remount fails. The
             * generation gate prevents touching a replacement diskette. A
             * device that refuses writes/flushes cannot promise durability;
             * preserve the original error and keep the volume unpublished. */
            memset(buffer,0,512);
            if (!VFS_IO(&s->vfs,format_transfer(v,r->generation,0,1,buffer,true)))
                (void)VFS_IO(&s->vfs,format_flush(v,r->generation));
        }
        v->present=true; v->unformatted=true; v->fat.mounted=false; v->read_gate=false; cache_invalidate(&s->cache,&v->io,true);
    }
    if (claimed) v->formatting=false;
    if (check) fs_page_free(check);
    if (buffer) fs_page_free(buffer);
    if (boot) fs_page_free(boot);
    vfs_unlock(&s->vfs);
    return e;
}
void storage_reserve_slot_locked(struct storage *s, unsigned d, unsigned type)
{
    if (!s || !s->ready || d>=26 || !type || s->vfs.slot_type[d]==type) return;
    /* No media event here: the optical service's first record (same pass)
     * wakes /dev/media observers; floppy types follow the controller. */
    s->vfs.slot_type[d]=(uint8_t)type;
}
void storage_reserve_floppy(unsigned d)
{
    struct storage *s=system_storage;
    if (d>=2) return;
    /* Before storage_setup the bit waits for it; recheck so a setup that
     * consumed the mask meanwhile cannot lose this drive. */
    __atomic_fetch_or(&floppy_reserve_pending,(uint8_t)(1u<<d),__ATOMIC_ACQ_REL);
    if (!s || !__atomic_load_n(&s->ready,__ATOMIC_ACQUIRE)) return;
    uint8_t pending=__atomic_exchange_n(&floppy_reserve_pending,0,__ATOMIC_ACQ_REL);
    vfs_lock(&s->vfs,0);
    for (unsigned k=0;k<2;k++) if (pending & (1u<<k)) storage_reserve_slot_locked(s,k,VFS_SLOT_FLOPPY);
    vfs_unlock(&s->vfs);
}
int storage_add_ro_locked(struct storage *s, unsigned slot, struct blkdev *dev, uint64_t session)
{
    if (!s || !s->ready || s->stopped || slot>=STORAGE_DISKS || !dev) return -FS_EINVAL;
    if (session >= dev->capacity) return -FS_EINVAL;
    struct fs_ro_volume *ro=&s->optical[slot];
    for (unsigned d=3;d<26;d++) if (s->vfs.ro_volumes[d]==ro) return -FS_EBUSY;
    if (ro->mounted) return -FS_EBUSY;
    /* fx-emptydrive: a disc mounts at the letter its drive owns; without one
     * (Setup's boot CD, before the first service pass) or if that letter is
     * held by another volume, the next free letter that no drive owns. */
    unsigned d=s->optical_bindings[slot].drive;
    if (d<3 || d>=26 || vfs_drive_present(&s->vfs,d)) {
        d=s->next_drive;
        while (d<26 && vfs_letter_taken(&s->vfs,d)) d++;
    }
    if (d>=26) return -FS_ENOSPC;
    vfs_reserve_locked(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
    if (s->stopped || vfs_drive_present(&s->vfs,d) || ro->mounted) return -FS_EBUSY;
    int e=VFS_IO(&s->vfs,fs_ro_mount(ro,&iso9660_ops,&s->cache,dev,session,dev->capacity-session));
    if (!e) e=vfs_attach_ro_locked(&s->vfs,d,ro);
    if (e && ro->mounted) VFS_IO_VOID(&s->vfs,fs_ro_unmount(ro));
    return e ? e : (int)d;
}
int storage_add_ro(struct storage *s, unsigned slot, struct blkdev *dev, uint64_t session)
{
    if (!s) return -FS_EINVAL;
    vfs_lock(&s->vfs,0);
    int e=storage_add_ro_locked(s,slot,dev,session);
    vfs_unlock(&s->vfs); return e;
}
void storage_refresh_ro(struct storage *s)
{
    if (!s || !s->ready || s->stopped) return;
    for (unsigned d=3; d<26; d++) {
        vfs_lock(&s->vfs,vfs_drive_mask(d));
        if (s->vfs.ro_volumes[d]) vfs_ro_check_locked(&s->vfs,d);
        vfs_unlock(&s->vfs);
    }
}
struct storage_volume *storage_volume(struct storage *s, unsigned d)
{
    if (!s || !s->ready || d >= 26 || !s->volumes[d].present) return 0;
    struct storage_volume *v = &s->volumes[d];
    refresh_volume(v);
    return v;
}
static int log_directory(struct fat_volume *fat)
{
    /* The image supplies SYSTEM. Create LOGS only after the write gate,
     * under the namespace lock; never put a full VFS table on the stack. */
    struct fat_entry directory;
    int e = fat_lookup(fat, fat->type == 32 ? fat->root : 0, "SYSTEM", &directory);
    if (e) return e;
    if (!(directory.attr & FAT_ATTR_DIR)) return -FS_ENOTDIR;
    uint32_t parent = directory.first;
    /* fx-layout R3-1: a layout-1 volume (the sealed baseline marker in the
     * bootstrap anchor) keeps its logs in \CiukiOS\System\Logs, where the
     * view of /System/Logs leads; nothing but loader inputs enters the anchor. */
    struct fat_entry marker;
    if (!fat_lookup(fat, parent, "UPDATE", &marker) && (marker.attr & FAT_ATTR_DIR) &&
        !fat_lookup(fat, marker.first, "NATIVE.LAY", &marker) && !(marker.attr & FAT_ATTR_DIR)) {
        e = fat_lookup(fat, fat->type == 32 ? fat->root : 0, "CIUKIOS", &directory);
        if (!e && (directory.attr & FAT_ATTR_DIR)) e = fat_lookup(fat, directory.first, "SYSTEM", &directory);
        if (e) return e;
        if (!(directory.attr & FAT_ATTR_DIR)) return -FS_ENOTDIR;
        parent = directory.first;
    }
    e = fat_lookup(fat, parent, "LOGS", &directory);
    if (e == -FS_ENOENT) return fat_create(fat, parent, "LOGS", FAT_ATTR_DIR, &directory);
    if (!e && !(directory.attr & FAT_ATTR_DIR)) e = -FS_ENOTDIR;
    return e;
}
/* Reload a volume from disk after the engine wrote it (storage_boot_cfg's
 * pattern): the VFS keeps its mount, identity and publication epochs. */
static int remount_from_disk(struct storage *s, struct storage_volume *v)
{
    uint32_t identity_epoch=v->fat.identity_mount_generation, generation=v->io.media_generation;
    uint64_t groups=v->fat.publication_count, frontier=v->fat.publication_frontier;
    struct cache_completion completion=v->fat.completion;
    void (*changed)(void *,struct fat_volume *,const struct fat_entry *,const struct fat_entry *,enum fat_identity_change)=v->fat.identity_changed;
    void *identity_ctx=v->fat.identity_ctx;
    void (*observer)(void *,uint64_t,enum fat_publication_stage,char,int)=v->fat.publication_observer;
    void *observer_ctx=v->fat.publication_ctx;
    cache_invalidate(&s->cache, &v->io, true);
    vfs_chains_moved_locked(&s->vfs,&v->fat); /* fx-chainwalk: the checker rewrote chains */
    /* fx-chainwalk round 3: the kept epochs include the chain stamps; a
     * restart from zero could reissue a generation a kept copy still holds. */
    uint64_t stamp=v->fat.chain_stamp;
    int e=VFS_IO(&s->vfs,fat_mount(&v->fat,&s->cache,&v->io,0,v->io.capacity,false));
    if (!e && generation!=v->io.media_generation) e=-FS_EIO;
    if (e) { vfs_identity_expire(&s->vfs,&v->fat); return e; }
    if (v->fat.chain_stamp<stamp) v->fat.chain_stamp=stamp;
    v->fat.identity_mount_generation=identity_epoch;
    v->fat.identity_changed=changed; v->fat.identity_ctx=identity_ctx;
    v->fat.publication_count=v->fat.publication_group=v->fat.publication_durable=groups;
    v->fat.publication_frontier=frontier; v->fat.publication_generation=generation;
    v->fat.completion=completion;
    v->fat.publication_observer=observer; v->fat.publication_ctx=observer_ctx;
    v->read_gate = !(v->fat.ro_reasons & ~(FAT_RO_REQUEST | FAT_RO_DURABILITY | FAT_RO_DIRTY | FAT_RO_LOST | FAT_RO_IO_FLAG));
    if (v->read_gate && !v->read_sequence) v->read_sequence = ++s->sequence;
    return 0;
}
/* fx-sshdisk (CHKDSK /F, ScanDisk "Automatically fix errors"): a data
 * volume is repaired now, taken offline as Windows XP CHKDSK /F dismounts
 * a volume it can lock and Windows 98 ScanDisk locks the drive it fixes.
 * Namespace and drive lock held (storage_scandisk). The volume must not be
 * in use: an open file, a current folder, a transaction, the pagefile, a
 * format or a running count answers EBUSY (the caller then schedules the
 * check for the next start, as both systems do for a volume in use).
 * Offline: vfs_detach_locked (clean unmount), the ScanDisk engine with FIX
 * on the partition, the full remount (storage_publish_locked's gate: an
 * exact free count, dirty recovery) and publication under the same letter.
 * Never the system volume. *r: the engine's report of the repair. */
static bool scandisk_in_use(struct storage *s, struct storage_volume *v, unsigned d)
{
    if (v->formatting || s->vfs.transaction_users[d] || vfs_identity_busy(&s->vfs,&v->fat) ||
        storage_volume_pagefile(s,&v->fat) || v->fat.census || v->fat.mount_pending) return true;
    for (unsigned i=0;i<VFS_TABLES;i++)
        if (s->vfs.tables[i] && s->vfs.tables[i]->cwd_cluster[d]) return true; /* XP: "Cannot lock current drive" */
    return false;
}
int storage_scandisk_offline_locked(struct storage *s, unsigned d, struct ciuki_scandisk *r)
{
    struct storage_volume *v = storage_volume(s, d);
    if (!v || d==2 || d>=26 || !v->fat.mounted || v->error || v->optical || s->setup_mode || s->stopped)
        return -FS_EINVAL;
    if (!blkdev_durable(&v->io) && !blkdev_durable(blkpart_device(&v->part))) return -FS_EROFS;
    if (scandisk_in_use(s, v, d)) return -FS_EBUSY;
#ifdef FS_HOST
    if (!&scandisk_run) return -FS_EOPNOTSUPP;
#endif
    bool writable = !v->fat.readonly;
    int e = vfs_detach_locked(&s->vfs, d); /* open files refuse; clean unmount */
    if (e) return e;
    klog("[scandisk] offline drive=%c", 'A' + d);
    refresh_volume(v);
    cache_invalidate(&s->cache, &v->io, true);
    uint32_t keep = r->flags & (CIUKI_SCANDISK_THOROUGH | CIUKI_SCANDISK_FREE_LOST | CIUKI_SCANDISK_NO_COPY);
    r->drive = d; r->flags = keep | CIUKI_SCANDISK_FIX;
    int checked = VFS_IO(&s->vfs, scandisk_run(&v->io, r)); /* drive reserved, namespace free */
    e = remount_from_disk(s, v);
    if (!e && writable && v->read_gate) {
        v->fat.skip_recovery = false;
        e = VFS_IO(&s->vfs, v->removable ? fat_enable_write_removable(&v->fat) : fat_enable_write(&v->fat));
        if (!e && v->fat.free_unknown && !v->fat.census) (void)VFS_IO(&s->vfs, fat_census_start(&v->fat));
    }
    int attached = e ? e : vfs_attach_locked(&s->vfs, d, &v->fat);
    if (e && v->fat.mounted) attached = vfs_attach_locked(&s->vfs, d, &v->fat); /* read-only, still present */
    if (attached) v->error = attached;
    bool known = false; uint32_t left = v->fat.mounted ? fat_free_estimate(&v->fat, &known) : 0;
    klog("[scandisk] online drive=%c repair=%d remount=%d attach=%d mode=%s free=%u known=%u", 'A' + d, checked, e,
         attached, v->fat.readonly ? "ro" : "rw", left, known ? 1u : 0u);
    fs_event_wake(&s->vfs.volume_changed);
    return checked ? checked : e ? e : attached;
}
#ifndef FS_HOST
/* G14 ScanDisk at start (docs/design/startup-recovery.md 2.4): the reports
 * of this start, one per drive, for system call 99's REPORT. */
#define scandisk_reports (system_storage_backing->reports)
static bool scandisk_ran[26], scandisk_busy;
static bool boot_option(const char *token)
{
    size_t n = strlen(token);
    for (unsigned i = 0; i < sizeof(g_boot.options) && g_boot.options[i];) {
        unsigned first = i;
        while (i < sizeof(g_boot.options) && g_boot.options[i] && g_boot.options[i] != ' ' &&
               g_boot.options[i] != '\r' && g_boot.options[i] != '\n') i++;
        if (i - first == n && !memcmp(g_boot.options + first, token, n)) return true;
        if (i < sizeof(g_boot.options) && g_boot.options[i]) i++;
    }
    return false;
}
/* Namespace and volume lock held, before the FAT write session opens. A
 * fixed volume marked unclean or with a hard error, or every fixed volume
 * when the check was scheduled, unless Esc, autoscan=0, a test request. */
static void boot_scandisk(struct storage *s, struct storage_volume *v, unsigned d)
{
    if (s != system_storage || d >= 26 || scandisk_ran[d] || v->removable || v->optical || s->setup_mode) return;
    uint32_t flags = g_boot.flags;
    if ((flags & (CBI_F_TEST_REQUEST | CBI_F_SCANDISK_SKIP)) || boot_option("autoscan=0")) return;
    bool unclean = (v->fat.ro_reasons & (FAT_RO_DIRTY | FAT_RO_IO_FLAG | FAT_RO_CORRUPT | FAT_RO_COPIES | FAT_RO_LOST)) != 0;
    if (!unclean && !(flags & CBI_F_SCANDISK)) return;
    if (!blkdev_durable(blkpart_device(&v->part))) return;
    scandisk_ran[d] = true;
    struct ciuki_scandisk *r = &scandisk_reports[d];
    memset(r, 0, sizeof(*r));
    r->drive = d;
    r->flags = CIUKI_SCANDISK_FIX | CIUKI_SCANDISK_AT_START |
        ((flags & CBI_F_SCANDISK_THOROUGH) || (v->fat.ro_reasons & FAT_RO_IO_FLAG) ? CIUKI_SCANDISK_THOROUGH : 0);
    klog("[scandisk] start drive=%c reasons=0x%x scheduled=%u thorough=%u", 'A' + d, v->fat.ro_reasons,
         !!(flags & CBI_F_SCANDISK), !!(r->flags & CIUKI_SCANDISK_THOROUGH));
    /* A deferred (census) mount is replaced by remount_from_disk's full
     * mount: release its census state first. */
    fat_census_end(&v->fat);
    refresh_volume(v);
    cache_invalidate(&s->cache, &v->io, true);
    (void)scandisk_run(&v->io, r);
    int e = remount_from_disk(s, v);
    if (e) { v->error = e; klog("[scandisk] remount drive=%c error=%d", 'A' + d, e); }
}
int storage_scandisk_report(unsigned d, struct ciuki_scandisk *out)
{
    if (!system_storage) return -FS_ENOMEM;
    if (d >= 26) return -FS_EINVAL;
    vfs_lock(&system_storage->vfs,0);
    if (scandisk_ran[d]) *out = scandisk_reports[d];
    else { memset(out, 0, sizeof(*out)); out->version = CIUKI_SCANDISK_VERSION; out->size = sizeof(*out); out->drive = d; }
    vfs_unlock(&system_storage->vfs);
    return 0;
}
/* On demand (ScanDisk, Check Now, CHKDSK): a read-only check of a mounted
 * FAT drive after its writes are durable, the drive locked for the duration.
 * fx-sshdisk: with FIX, errors on a data volume not in use are repaired now
 * offline (storage_scandisk_offline_locked); the fix the system volume or a
 * fixed volume in use needs is scheduled for the next start. */
int storage_scandisk(unsigned d, struct ciuki_scandisk *r, bool *schedule)
{
    struct storage *s = system_storage;
    if (!s) return -FS_ENOMEM;
    *schedule = false;
    if (d >= 26) return -FS_EINVAL;
    vfs_lock(&s->vfs,0);
    struct storage_volume *v = storage_volume(s, d);
    bool ok = v && !v->error && v->fat.mounted && !v->optical && !s->stopped;
    bool busy = scandisk_busy;
    if (ok && !busy) scandisk_busy = true;
    vfs_unlock(&s->vfs);
    if (!ok) return -FS_ENOENT; /* not a mounted FAT drive */
    if (busy) return -FS_EBUSY;
    uint32_t wanted = r->flags;
    vfs_lock(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"scandisk"); vfs_site_locked(&s->vfs,"mount");
    int e = v->fat.readonly ? 0 : VFS_IO(&s->vfs,fat_commit(&v->fat));
    if (!e) {
        refresh_volume(v);
        r->drive = d;
        r->flags = wanted & ~(uint32_t)CIUKI_SCANDISK_FIX;
        e = scandisk_run(&v->io, r);
    }
    /* fx-sshdisk: errors on a data volume not in use are repaired now,
     * offline; the system volume or a volume in use is scheduled. */
    bool offline = false;
    if (!e && (wanted & CIUKI_SCANDISK_FIX) && (r->flags & CIUKI_SCANDISK_ERRORS) && d != 2) {
        struct ciuki_scandisk *fix = fs_page_alloc();
        int o = fix ? 0 : -FS_ENOMEM;
        if (fix) { memset(fix, 0, sizeof(*fix)); fix->version = r->version; fix->size = r->size; fix->flags = wanted; }
        if (!o) o = storage_scandisk_offline_locked(s, d, fix);
        if (o != -FS_EBUSY && o != -FS_EROFS && fix) {
            /* System call 99 reports the check's outcome in r->result: a
             * failed remount or publication after the repair shows there. */
            *r = *fix; offline = true; e = o;
            if (e && !r->result) r->result = e;
        }
        if (fix) fs_page_free(fix);
    }
    vfs_unlock(&s->vfs);
    vfs_lock(&s->vfs,0); scandisk_busy = false; vfs_unlock(&s->vfs);
    fs_service();
    if (!e && !offline && (wanted & CIUKI_SCANDISK_FIX) && (r->flags & CIUKI_SCANDISK_ERRORS) && !v->removable) *schedule = true;
    r->flags |= wanted & CIUKI_SCANDISK_FIX;
    return e;
}
#endif

void storage_scandisk_policy(struct storage *s, uint32_t flags, bool autoscan_disabled)
{
    s->scandisk_skip=!!(flags & CBI_F_SCANDISK_SKIP) || autoscan_disabled;
    /* fx-diskresize: name the source; a bare state=2 hid the loader Esc. */
    if (s->scandisk_skip)
        klog("[scandisk] policy skip=1 source=%s; repair omitted, consistency proof kept",
             (flags & CBI_F_SCANDISK_SKIP) ? "loader_esc" : "autoscan=0");
}
static void scan_state(struct storage_volume *v, unsigned state, int result)
{
    v->scan_state=state;v->scan_result=result;
    v->scan_elapsed_ms=fs_now_ms()-v->scan_started_ms;
    if (state==CIUKI_SCAN_READY) v->scan_percent=100;
    klog("[scandisk] progress drive=%c state=%u percent=%u elapsed_ms=%u result=%d",
         'A'+v->drive,state,v->scan_percent,v->scan_elapsed_ms,result);
}
int storage_scan_progress(struct storage *s, unsigned d, struct ciuki_scan_progress *r)
{
    if (!s || !r || d>=26 || r->action>CIUKI_SCAN_START) return -FS_EINVAL;
    if (!s->ready) return -FS_ENOENT;
    unsigned action=r->action;
    vfs_lock(&s->vfs,vfs_drive_mask(d));
    struct storage_volume *v=storage_volume(s,d);
    int e=0;
    if (!v || (!v->fat.mounted && !(action==CIUKI_SCAN_QUERY && v->scan_state==CIUKI_SCAN_FAILED)) ||
        v->removable || v->optical || s->stopped) e=-FS_ENOENT;
    else if (action!=CIUKI_SCAN_QUERY) {
        if (s->setup_mode || s->writer_error || v->error || v->formatting ||
            v->fat.writable_session || !v->fat.readonly || !v->write_requested ||
            !v->part.parent || v->write_generation!=v->part.parent->media_generation)
            e=-FS_EBUSY;
        else if (action==CIUKI_SCAN_SKIP) {
            if (v->scan_state!=CIUKI_SCAN_CHECKING && v->scan_state!=CIUKI_SCAN_SKIPPED) e=-FS_EINVAL;
            /* fx-diskresize: Skip omits the repair; the read-only proof
             * continues. A repair already under way (proof complete) is
             * ordered and bounded: it finishes rather than stop half done. */
            else if (!(v->fat.mount_pending && v->fat.scan_complete && !v->fat.skip_recovery)) {
                v->fat.skip_recovery=true;scan_state(v,CIUKI_SCAN_SKIPPED,0);
            }
        } else if (v->scan_state>CIUKI_SCAN_FAILED || v->scan_state==CIUKI_SCAN_READY) e=-FS_EINVAL;
        else {
            /* Start: a skipped, running, failed or never-started check of a
             * read-only fixed volume repairs now. Hard causes still refuse
             * write admission at the end (the census never clears them). */
            bool running=v->fat.mount_pending && (v->scan_state==CIUKI_SCAN_CHECKING || v->scan_state==CIUKI_SCAN_SKIPPED);
            e=v->fat.type==32 ? fat_check_start(&v->fat) : 0;
            if (!e) {
                if (!running) { v->scan_started_ms=fs_now_ms(); v->scan_percent=0; }
                v->fat.skip_recovery=false;v->census_next_ms=0;
                scan_state(v,CIUKI_SCAN_CHECKING,0);
            }
        }
    }
    if (!e) {
        memset(r,0,sizeof(*r));r->version=CIUKI_SCAN_PROGRESS_VERSION;r->size=sizeof(*r);
        r->drive=d;r->action=action;r->state=v->scan_state;r->percent=v->scan_percent;
        r->result=v->scan_result;
        r->elapsed_ms=v->scan_state==CIUKI_SCAN_CHECKING ? fs_now_ms()-v->scan_started_ms : v->scan_elapsed_ms;
        bool finished=r->state==CIUKI_SCAN_READY || (r->state==CIUKI_SCAN_SKIPPED && r->percent==100);
        if (finished && (v->error || v->fat.readonly)) {
            r->state=CIUKI_SCAN_FAILED;r->result=v->error ? v->error : -FS_EROFS;
        }
    }
    vfs_unlock(&s->vfs);
    if (!e && action!=CIUKI_SCAN_QUERY) { fs_event_wake(&s->vfs.volume_changed);cache_writer_kick(&s->cache); }
    return e;
}
int storage_enable_write(struct storage *s, unsigned d)
{
    struct storage_volume *v = storage_volume(s, d);
    if (!v || s->stopped) return -FS_ENOENT;
    /* f9-01 (D2): no fixed volume becomes writable in Setup mode; f9-02's
     * destination publication is the only later exception. */
    if (s->setup_mode && !v->removable) { v->refused++; return -FS_EROFS; }
    if (s->writer_error) return s->writer_error;
    if (v->error) return v->error;
    if (v->writes_before_gate) { v->refused++; return -FS_EROFS; }
    /* fx-quiesce2 (acc-t23 B10 d4150b8e, beta-download-small/-chunked: no
     * "[storage] writeback drained" record in any test-selector boot): a
     * probe boot starts storage read-only without the writer (f9-01
     * storage_start_policy), and a probe that opened this gate then wrote
     * behind with nobody to write its debt, finish a deferred gate's census
     * or publish the record. Windows 98's lazy writer serves every writable
     * volume (Resource Kit ch. 10, VCACHE). As for disk leases (f9-02),
     * reserve/start the writer before exposing a writable volume, so a
     * failure publishes nothing. Idempotent: ordinary boots have it. */
    if (!s->setup_mode) { int writer=storage_writer_start(s); if (writer) return writer; }
    /* Large fixed volumes publish their read-only header mount now. The
     * worker opens the write session only after the full integrity gate. */
    vfs_lock(&s->vfs,vfs_drive_mask(d));
    refresh_volume(v);
    if (v->write_requested && v->write_generation!=v->io.media_generation) {
        vfs_unlock(&s->vfs);return -FS_EIO;
    }
    /* A repeated activation never undoes Skip: the running proof (worker
     * turns for a deferred volume) or its retained outcome stays. */
    if (!v->removable && v->scan_state==CIUKI_SCAN_SKIPPED) { vfs_unlock(&s->vfs);return 0; }
    if (!v->removable && v->scan_state==CIUKI_SCAN_IDLE) v->fat.skip_recovery=s->scandisk_skip;
    v->write_requested=true;v->write_generation=v->io.media_generation;
    bool pending=v->fat.mount_pending, skipped=false;
    if (!v->removable && v->scan_state==CIUKI_SCAN_IDLE && (pending || (s->scandisk_skip &&
        (v->fat.ro_reasons&(FAT_RO_DIRTY|FAT_RO_IO_FLAG|FAT_RO_LOST))))) {
        v->scan_started_ms=fs_now_ms();v->scan_percent=0;
        /* fx-diskresize (Windows 98 Resource Kit ch. 10, AutoScan): Skip
         * omits the repair, never the read-only consistency proof, and
         * never leaves a consistent volume read-only. The proof runs now
         * (immediate volume) or in the worker's bounded turns (deferred). */
        skipped=s->scandisk_skip;
        scan_state(v,skipped ? CIUKI_SCAN_SKIPPED : CIUKI_SCAN_CHECKING,0);
    }
    vfs_unlock(&s->vfs);
#ifndef FS_HOST
    /* fx-diskresize: the system volume above the deferred-mount size (a C:
     * grown by Disk Management) keeps the Windows 98 order: the real
     * ScanDisk engine repairs it before anything starts when the loader
     * scheduled it (unclean shutdown or "Restart and repair"); the census
     * cannot repair cross-links or FAT copies. Data volumes keep the
     * background census. */
    if (pending && d==2 && !skipped && (g_boot.flags & CBI_F_SCANDISK)) {
        vfs_lock(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
        boot_scandisk(s, v, d);
        pending=v->fat.mount_pending;
        if (!pending && v->scan_state==CIUKI_SCAN_CHECKING) scan_state(v,v->error ? CIUKI_SCAN_FAILED : CIUKI_SCAN_IDLE,v->error);
        vfs_unlock(&s->vfs);
        if (v->error) return v->error;
    }
#endif
    if (pending) return 0;
#ifndef FS_HOST
    /* G14: ScanDisk repairs what the read gate would refuse (cross-links,
     * FAT copies) and the dirty volume, before any write session. */
    vfs_lock(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
    boot_scandisk(s, v, d);
    vfs_unlock(&s->vfs);
    if (v->error) return v->error;
#endif
    if (!v->read_gate) {
        v->refused++;
        if (skipped) { vfs_lock(&s->vfs,vfs_drive_mask(d)); scan_state(v,CIUKI_SCAN_FAILED,-FS_EROFS); vfs_unlock(&s->vfs); }
        return -FS_EROFS;
    }
    vfs_lock(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
    refresh_volume(v);
    int e = VFS_IO(&s->vfs,fat_enable_write(&v->fat));
    /* fx-sshdisk Part B: a writable fixed volume never keeps an unknown
     * free count without a count in progress (as removable media, fx-17b):
     * small FATs are counted now, a large FAT32 by the census worker. */
    if (!e && v->fat.free_unknown && !v->fat.census) (void)VFS_IO(&s->vfs,fat_census_start(&v->fat));
    if (!e && !v->write_sequence) v->write_sequence = ++s->sequence;
    if (!e && d == 2) e = VFS_IO(&s->vfs,log_directory(&v->fat));
    if (skipped) {
        /* SKIPPED at 100%: writable, repair skipped, dirty indication kept
         * for the next start. Otherwise the retained cause is reported and
         * Start (the logon's "Run ScanDisk now") may repair it online. */
        if (!e && !v->fat.readonly) { v->scan_percent=100; scan_state(v,CIUKI_SCAN_SKIPPED,0); }
        else scan_state(v,CIUKI_SCAN_FAILED,e<0 ? e : -FS_EROFS);
    }
    vfs_unlock(&s->vfs);
    /* FAT census/repair already services every 128 entries. This outer
     * checkpoint must follow release of namespace and volume locks. */
    fs_service();
    return e;
}
int storage_activate_removable(struct storage *s, struct blkdev *dev)
{
    if (!s || !s->ready || s->stopped || !dev) return 0;
    int writable=0;
    for (unsigned d=0;d<26;d++) {
        vfs_lock(&s->vfs,0);
        struct storage_volume *v=&s->volumes[d];
        bool candidate=v->present && v->removable && v->part.parent==dev && v->fat.mounted && v->fat.readonly &&
            !v->error && v->read_gate && !v->writes_before_gate && !s->setup_mode && !s->writer_error;
        vfs_unlock(&s->vfs);
        if (!candidate) continue;
        /* fx-quiesce2: a removable volume written behind needs the writer
         * too (probe boots start without it); none, no writable volume. */
        int writer=storage_writer_start(s);
        if (writer) {
            klog("[storage] removable drive=%c mode=ro reason=writer_unavailable result=%d",'A'+d,writer);
            continue;
        }
        vfs_lock(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
        int e=-FS_ENOENT; bool dirty=false;
        if (v->present && v->part.parent==dev && v->fat.mounted) {
            dirty=(v->fat.ro_reasons&(FAT_RO_DIRTY|FAT_RO_IO_FLAG))!=0;
            refresh_volume(v);
            e=VFS_IO(&s->vfs,fat_enable_write_removable(&v->fat));
            if (!e && !v->write_sequence) v->write_sequence=++s->sequence;
            if (e) v->refused++;
            if (v->fat.free_unknown && !v->fat.census) (void)VFS_IO(&s->vfs,fat_census_start(&v->fat));
        }
        if (v->fat.census) klog("[storage] removable drive=%c mode=%s dirty=%u reason=%s free=counting census_ms=%u result=%d",
             'A'+d,v->fat.readonly ? "ro" : "rw",dirty,v->fat.readonly ? fat_readonly_reason(&v->fat) : "writable",v->fat.repair_ms,e);
        else klog("[storage] removable drive=%c mode=%s dirty=%u reason=%s free=%u census_ms=%u result=%d",
             'A'+d,v->fat.readonly ? "ro" : "rw",dirty,v->fat.readonly ? fat_readonly_reason(&v->fat) : "writable",
             v->fat.free_clusters,v->fat.repair_ms,e);
        vfs_unlock(&s->vfs);
        fs_service();
        if (!e) writable++;
    }
    if (writable) fs_event_wake(&s->vfs.volume_changed);
    return writable;
}
/* fx-23: background free-count steps are maintenance I/O: their FAT reads
 * queue behind foreground reads and stay at the cold end of the cache, and
 * a step is not taken while a foreground caller waits for the drive (the
 * next turn retries). Windows 98 runs such work "while the computer is
 * idle" (Resource Kit ch. 10, Task Scheduler and Compression Agent). */
static uint64_t census_now(void *arg) { (void)arg; return (uint64_t)fs_now_ms()*1000u; } /* microseconds */
static void census_pause(void *arg)
{
    (void)arg;
#ifdef FS_HOST
    struct timespec t={0,1000000}; nanosleep(&t,0);
#else
    task_sleep_ms(1);
#endif
}
static const struct vfs_request census_request={.deadline=UINT64_MAX/2,.now=census_now,.pause=census_pause,
    .operation="census",.site="mount",.background=true};
#define CENSUS_YIELD_MS 20u
/* Namespace + drive reservation held. A repair authorization never follows
 * a replaced medium, a detached volume, another disk owner, or Setup. */
static bool census_owned(struct storage *s,struct storage_volume *v,unsigned d)
{
    if (s->setup_mode || s->writer_error || v->error || v->formatting || v->optical ||
        !v->present || !v->fat.mounted || s->vfs.volumes[d]!=&v->fat || !v->part.parent ||
        v->part.parent->quarantined || v->writes_before_gate) return false;
    for (unsigned i=0;i<STORAGE_DISKS;i++) if (s->raw[i].dev==v->part.parent &&
        (s->raw[i].lease.state==CIUKI_DISK_LEASE_HELD ||
         s->raw[i].lease.state==CIUKI_DISK_LEASE_PUBLISHED || s->raw[i].lease.io_active)) return false;
    bool admission=v->fat.mount_pending || (v->scan_state==CIUKI_SCAN_CHECKING && v->fat.type!=32);
    return !admission || (v->write_requested && v->disk<STORAGE_DISKS &&
        s->raw[v->disk].dev==v->part.parent && v->write_generation==v->part.parent->media_generation);
}
/* Run only after publication and without namespace/volume locks. Taking the
 * pending flags once avoids repeating service initialization on later turns. */
void storage_boot_services_service(struct storage *s)
{
    if (!s || !s->ready || s->stopped || s->setup_mode) return;
    /* fx-layout-exec: no log or pagefile is opened on the system volume
     * until the layout executor has had its turn (it moves their folder). */
    if (native_migrate_hold && native_migrate_hold()) return;
    if (!__atomic_load_n(&s->bootlog_pending,__ATOMIC_RELAXED) &&
        !__atomic_load_n(&s->pagefile_pending,__ATOMIC_RELAXED)) return;
    const struct system_perf *perf=system_performance ? system_performance() : 0;
    unsigned paging_drive=perf && perf->vm==1 ? perf->swap_drive : 2;
    if (paging_drive<2 || paging_drive>=26) paging_drive=2;
    vfs_lock(&s->vfs,0);
    struct storage_volume *v=&s->volumes[2];
    bool ready=(s->bootlog_pending || s->pagefile_pending) && !s->writer_error &&
        v->present && !v->error && s->vfs.volumes[2]==&v->fat && !v->fat.readonly;
    bool logging=ready && s->bootlog_pending,paging=ready && s->pagefile_pending;
    struct storage_volume *target=&s->volumes[paging_drive];
    /* A large data volume may still be proving integrity. Keep the request
     * pending until its existing write gate has finished. */
    if (paging && target->present && !target->error && target->fat.mounted &&
        target->fat.readonly && target->fat.mount_pending && target->write_requested) paging=false;
    if (paging) s->pagefile_pending=false;
    if (logging) {
        vfs_reserve_locked(&s->vfs,vfs_drive_mask(2));
        s->bootlog_pending=false;
        int e=VFS_IO(&s->vfs,log_directory(&v->fat));
        if (e) klog("[storage] log_directory result=%d",e);
    }
    vfs_unlock(&s->vfs);
    if (logging && bootlog_activate) {
        int e=bootlog_activate(&s->vfs,true,s->sequence);
        if (!e && bootlog_bind_writer) bootlog_bind_writer(&s->vfs,&s->cache);
        klog("[storage] disk_log=%s error=%d",e ? "unavailable" : "available",e);
    }
    if (paging && (!perf || perf->vm!=2)) {
        /* fx-folderids: the system volume's page file is in the SYSTEM folder (ID 45). */
        if (paging_drive==2) {
            if (!folder_path(system_pagefile_path,sizeof(system_pagefile_path),"C:",FOLDER_ID_SYSTEM,"PAGEFILE.SWP")) system_pagefile_path[0]=0;
        } else { memcpy(system_pagefile_path,"D:/PAGEFILE.SWP",sizeof("D:/PAGEFILE.SWP")); system_pagefile_path[0]=(char)('A'+paging_drive); }
        int e=storage_pagefile_bind(s,paging_drive,system_pagefile_path);
        klog("[storage] pagefile drive=%c result=%d",'A'+paging_drive,e);
    }
}
void storage_boot_services_start(struct storage *s,bool disk_log,bool paging)
{
    if (!s || !s->ready || s->stopped || s->setup_mode) return;
    vfs_lock(&s->vfs,0);
    s->bootlog_pending|=disk_log;s->pagefile_pending|=paging;
    vfs_unlock(&s->vfs);
    storage_boot_services_service(s);
}
/* img35 (owner's 1 GiB trial image, 2026-11-10): a FAT32 volume above
 * 1048576 sectors mounts read-only behind the background integrity census.
 * On the system volume C: the accounts first boot (bootstrap.sid) and sshd's
 * host key then met EROFS about 1 s before the census opened the write
 * session, and neither retries EROFS. Windows 98 has the boot volume
 * writable before any service starts, so C: finishes the same bounded
 * census steps here, before the boot services, and gets its log directory
 * as the small-volume path in storage_enable_write does. Other volumes keep
 * the background census. fx-t23logs D3: only a volume that was not shut down
 * properly (or saw a hard error) still has a census here; a clean one was
 * trusted at mount (fat_trust_clean), as Windows 98 trusts it. */
void storage_system_volume_settle(struct storage *s, struct storage_volume *v)
{
    if (!s || !v || !v->fat.mount_pending || !v->write_requested) return;
    /* fx-diskresize: Skip omits the repair only; C:'s consistency proof
     * still finishes here, before logon, so a consistent C: is writable. */
    uint32_t began=fs_now_ms(), steps=0;
    /* Ownership walks directories as well as FAT sectors. A FAT-size turn
     * estimate can stop a healthy dirty volume before its proof finishes.
     * Each resumable step already bounds its work and chain traversal. */
    while (v->fat.mount_pending && v->fat.census) {
        v->census_next_ms=0;
        if (!storage_census_service(s,fs_now_ms()) && v->fat.mount_pending) break;
        steps++;
    }
    int e=0;
    if (!v->fat.mount_pending && !v->fat.readonly) {
        vfs_lock(&s->vfs,vfs_drive_mask(2)); vfs_tag_locked(&s->vfs,"mount"); vfs_site_locked(&s->vfs,"mount");
        e=VFS_IO(&s->vfs,log_directory(&v->fat));
        vfs_unlock(&s->vfs);
        fs_service();
    }
    klog("[storage] system volume settle drive=C pending=%u mode=%s steps=%u ms=%u log_dir=%d",
         v->fat.mount_pending?1u:0u,v->fat.readonly?"ro":"rw",steps,fs_now_ms()-began,e);
}
uint32_t storage_writer_wait_ms(struct storage *s, uint32_t now)
{
    uint32_t wait=250;
    if (!s || !s->ready || s->stopped || s->setup_mode) return wait;
    vfs_lock(&s->vfs,0);
    for (unsigned d=0;d<26;d++) {
        const struct storage_volume *v=&s->volumes[d];
        bool small_resume=v->scan_state==CIUKI_SCAN_CHECKING && v->fat.type!=32;
        if (!v->present || (!v->fat.census && !v->fat.layout_probe_pending && !small_resume) || !v->fat.mounted) continue;
        int32_t left=(int32_t)(v->census_next_ms-now);
        uint32_t delay=!v->census_next_ms || left<=0 ? 1u : (uint32_t)left;
        if (delay<wait) wait=delay;
    }
    /* fx-usbstick round 2: a pending quick-removal clean keeps its deadline. */
    for (unsigned d=0;d<26;d++) {
        const struct storage_volume *v=&s->volumes[d];
        if (!v->present || !v->removable || !v->quiet_pending) continue;
        int32_t left=(int32_t)(v->quiet_due-now);
        uint32_t delay=left<=0 ? 1u : (uint32_t)left;
        if (delay<wait) wait=delay;
    }
    vfs_unlock(&s->vfs);
    return wait;
}
unsigned storage_census_service(struct storage *s, uint32_t now)
{
    if (!s || !s->ready || s->stopped || s->setup_mode) return 0;
    unsigned running=0;
    for (unsigned d=0;d<26;d++) {
        /* fx-fsload: an absent letter costs no namespace turn (see below). */
        if (!__atomic_load_n(&s->volumes[d].present,__ATOMIC_RELAXED)) continue;
        vfs_lock(&s->vfs,0);
        struct storage_volume *v=&s->volumes[d];
        /* fx-diskresize: a skipped check keeps its proof-only turns (no
         * repair: skip_recovery); only the repair is omitted. */
        bool small_resume=v->scan_state==CIUKI_SCAN_CHECKING && v->fat.type!=32;
        bool work=v->fat.census || v->fat.layout_probe_pending || small_resume;
        bool due=v->present && work && v->fat.mounted &&
            (!v->census_next_ms || (int32_t)(now-v->census_next_ms)>=0);
        bool counting=v->present && work;
        bool contended=due && s->vfs.diagnostic_waiters[d];
        if (contended) { v->census_next_ms=now+CENSUS_YIELD_MS; v->census_yields++; }
        vfs_unlock(&s->vfs);
        if (!due || contended) { running+=counting; continue; }
        vfs_lock(&s->vfs,vfs_drive_mask(d)); vfs_tag_locked(&s->vfs,"census"); vfs_site_locked(&s->vfs,"mount");
        int e=1; uint32_t began=fs_now_ms();
        bool integrity=v->fat.mount_pending || small_resume;
        if ((v->fat.census || v->fat.layout_probe_pending || small_resume) && census_owned(s,v,d)) {
            refresh_volume(v);
            struct fs_request_scope scope; fs_request_enter(&scope,&census_request);
            e=small_resume ? VFS_IO(&s->vfs,fat_enable_write(&v->fat)) :
                VFS_IO(&s->vfs,fat_census_step(&v->fat,64));
            if (integrity && e<0) v->error=e;
            if (integrity && !v->fat.mount_pending) {
                v->read_gate=!(v->fat.ro_reasons&~(FAT_RO_REQUEST|FAT_RO_DURABILITY|FAT_RO_DIRTY|FAT_RO_LOST|FAT_RO_IO_FLAG));
                if (e>=0 && v->read_gate && v->write_requested) {
                    e=VFS_IO(&s->vfs,fat_enable_write(&v->fat));
                    if (!e && !v->write_sequence) v->write_sequence=++s->sequence;
                }
                fs_event_wake(&s->vfs.volume_changed);
            }
            if (integrity) {
                unsigned previous=v->scan_percent;
                unsigned percent=fat_census_percent(&v->fat);
                if (percent>99) percent=99;
                if (percent>v->scan_percent) v->scan_percent=percent;
                bool skip=v->scan_state==CIUKI_SCAN_SKIPPED;
                if (e<0 || (!v->fat.mount_pending && v->fat.readonly))
                    scan_state(v,CIUKI_SCAN_FAILED,e<0 ? e : -FS_EROFS);
                else if (!v->fat.mount_pending && skip) { v->scan_percent=100; scan_state(v,CIUKI_SCAN_SKIPPED,0); }
                else if (!v->fat.mount_pending) scan_state(v,CIUKI_SCAN_READY,0);
                else if (previous/10!=v->scan_percent/10 || !(v->scan_elapsed_ms/2000==
                         (fs_now_ms()-v->scan_started_ms)/2000)) scan_state(v,skip ? CIUKI_SCAN_SKIPPED : CIUKI_SCAN_CHECKING,0);
            }
            fs_request_leave(&scope);
            if (e<0) {
                klog("[storage] free_count drive=%c result=%d state=abandoned",'A'+d,e);
                fat_census_end(&v->fat);
                if (integrity) { v->fat.mount_pending=false;v->fat.scan_deferred=true; }
            }
        } else if (integrity && v->write_requested &&
            (v->scan_state==CIUKI_SCAN_CHECKING || v->scan_state==CIUKI_SCAN_SKIPPED) &&
            (v->error || s->writer_error || !v->part.parent || v->part.parent->quarantined ||
             v->write_generation!=v->part.parent->media_generation)) {
            /* A replaced/failed device cannot acquire authorization later.
             * Report a terminal outcome instead of a permanent pending gate.
             * Disk editor leases remain temporary and retry after release. */
            if (!v->error) v->error=-FS_EIO;
            scan_state(v,CIUKI_SCAN_FAILED,v->error);
            fat_census_end(&v->fat);v->fat.mount_pending=false;
        }
        uint32_t spent=fs_now_ms()-began;
        /* Write admission is visible foreground work. Yield one tick after
         * each bounded turn; a waiting drive user still wins above. An
         * ordinary free-count census keeps its 25% maintenance duty. */
        v->census_next_ms=fs_now_ms()+(integrity ? 1u : 3*spent+20);
        if (!e) running++;
        vfs_unlock(&s->vfs);
        fs_service();
    }
    return running;
}
/* fx-usbstick round 2: quick removal (storage.h STORAGE_QUIET_MS). The
 * change signature of a volume: every FAT publication bumps a counter (the
 * metadata sequence or the publication count of data-only groups), every
 * fs_ro mutation wrapper call bumps ro.mutations. A clean's own writes are
 * absorbed by sampling the signature again after it. */
static uint64_t quiet_signature(const struct storage_volume *v)
{
    return v->rofs ? v->rofs->ro.mutations : v->fat.mutation_sequence+v->fat.publication_count;
}
/* Namespace held. A writable removable volume with its medium present. */
static bool quiet_eligible(struct storage *s, struct storage_volume *v, unsigned d)
{
    if (!v->present || !v->removable || v->error || v->formatting || v->fat.preparing || v->unformatted ||
        !v->part.parent || v->part.parent->quarantined || s->setup_mode || s->writer_error) return false;
    if (v->rofs) {
        const struct fs_ro_volume *ro=&v->rofs->ro;
        return s->vfs.ro_volumes[d]==ro && ro->mounted && ro->writable && !v->rofs->mounting;
    }
    return s->vfs.volumes[d]==&v->fat && v->fat.mounted && !v->fat.readonly && v->fat.writable_session &&
        v->fat.removable_trusted && !v->fat.mount_pending;
}
static const struct vfs_request quiet_request={.deadline=UINT64_MAX/2,.now=census_now,.pause=census_pause,
    .operation="quiet",.site="mount",.background=true};
unsigned storage_quiet_service(struct storage *s, uint32_t now)
{
    if (!s || !s->ready || s->stopped || s->setup_mode) return 0;
    unsigned waiting=0;
    for (unsigned d=0;d<26;d++) {
        if (!__atomic_load_n(&s->volumes[d].present,__ATOMIC_RELAXED)) continue;
        vfs_lock(&s->vfs,0);
        struct storage_volume *v=&s->volumes[d];
        uint32_t mask=vfs_drive_mask(d);
        if (!quiet_eligible(s,v,d)) { v->quiet_armed=v->quiet_pending=false; vfs_unlock(&s->vfs); continue; }
        uint64_t seen=quiet_signature(v);
        if (!v->quiet_armed || seen!=v->quiet_seen) {
            /* A FAT session was marked in use when it became writable
             * (fat_enable_write_removable), so its first pass arms a clean;
             * an fs_ro volume marks itself dirty only on its first change
             * (its count starts at zero with the mount). */
            v->quiet_pending=v->quiet_armed || !v->rofs || seen;
            v->quiet_armed=true; v->quiet_seen=seen; v->quiet_due=now+STORAGE_QUIET_MS;
        }
        bool due=v->quiet_pending && (int32_t)(now-v->quiet_due)>=0;
        /* Never wait for the drive here: the holder of its writer turn or
         * reservation may itself wait for this writer's write-back (as the
         * census, fx-23). A FAT transaction still in flight (a data writer
         * that gave its turn up around a device wait, a reader) postpones
         * the clean as well (FastFAT FatCleanVolumeDpc re-arms 2 s while
         * dirty data remains). */
        bool busy=due && (((s->vfs.reserved|s->vfs.mutating)&mask) || s->vfs.next[d]!=s->vfs.serving[d] ||
            s->vfs.turn_depth[d] || s->vfs.turn_waiters[d] || s->vfs.diagnostic_waiters[d] ||
            (!v->rofs && v->fat.transactions));
        if (busy) v->quiet_due=now+STORAGE_QUIET_RETRY_MS;
        if (!due || busy) { waiting+=v->quiet_pending; vfs_unlock(&s->vfs); continue; }
        uint32_t turn=0; int e=vfs_turn_take_locked(&s->vfs,mask,&turn); /* free: does not wait */
        if (!e) { vfs_reserve_locked(&s->vfs,mask); vfs_tag_locked(&s->vfs,"quiet"); vfs_site_locked(&s->vfs,"mount"); }
        int marked=0; uint32_t began=fs_now_ms();
        if (!e && quiet_eligible(s,v,d) && quiet_signature(v)==v->quiet_seen) {
            struct fs_request_scope scope; fs_request_enter(&scope,&quiet_request);
            if (v->rofs) {
                /* The safe-removal sequence without the detach: the driver's
                 * sync (Linux exfat_sync_fs: block device written back, then
                 * VolumeDirty cleared; NTFS pending lengths and flush), then
                 * the view's barrier. */
                e=VFS_IO(&s->vfs,fs_ro_sync(&v->rofs->ro));
                if (!e) e=VFS_IO(&s->vfs,cache_barrier(&s->cache,&v->rofs->io));
            } else {
                refresh_volume(v);
                marked=VFS_IO(&s->vfs,fat_removable_quiet_clean(&v->fat));
                e=marked<0 ? marked : 0;
            }
            fs_request_leave(&scope);
            v->quiet_seen=quiet_signature(v); v->quiet_error=e;
            if (!e) { v->quiet_pending=false; v->quiet_cleans++; }
            else v->quiet_due=fs_now_ms()+STORAGE_QUIET_RETRY_MS;
            klog("[storage] quick_removal drive=%c fs=%s result=%d marked_clean=%d cleans=%u ms=%u",'A'+d,
                 removable_fs_name(v),e,marked>0,v->quiet_cleans,fs_now_ms()-began);
        } else v->quiet_due=now+STORAGE_QUIET_RETRY_MS;
        waiting+=v->quiet_pending;
        vfs_turn_drop_locked(&s->vfs,turn);
        vfs_unlock(&s->vfs);
        fs_service();
    }
    return waiting;
}
/* fx-23: a drive reservation still held after STORAGE_HOLD_REPORT_MS is
 * named while it is held (the release-time vfs_hold record is budgeted and
 * never appears for a hold that outlives the session), once per hold. */
#define STORAGE_HOLD_REPORT_MS 2000u
unsigned storage_hold_watch(struct storage *s, uint32_t now)
{
    if (!s || !s->ready) return 0;
    struct hold_report { struct vfs_hold_info owner; uint32_t ms, waiters; char drive; } found[4];
    unsigned n=0;
    vfs_lock(&s->vfs,0);
    for (unsigned d=0;d<26 && n<4;d++) {
        if (!(s->vfs.reserved&(1u<<d))) { s->hold_reported[d]=0; continue; }
        struct vfs_hold_info *h=&s->vfs.holds[d];
        uint32_t ms=now-h->started;
        if (ms<STORAGE_HOLD_REPORT_MS || s->hold_reported[d]==h->started+1u) continue;
        s->hold_reported[d]=h->started+1u;
        found[n++]=(struct hold_report){*h,ms,s->vfs.diagnostic_waiters[d],(char)('A'+d)};
    }
    vfs_unlock(&s->vfs);
    for (unsigned i=0;i<n;i++)
        klog("[storage] vfs_hold_long drive=%c ms=%u task=%s#%u op=%s site=%s waiters=%u",
             found[i].drive,found[i].ms,found[i].owner.task.name[0] ? found[i].owner.task.name : "none",
             found[i].owner.task.id,found[i].owner.op[0] ? found[i].owner.op : "metadata",
             found[i].owner.site[0] ? found[i].owner.site : "vfs",found[i].waiters);
    return n;
}
#ifdef FS_HOST
#include <stdio.h>
#define stall_format snprintf
#else
#define stall_format ksnprintf
/* T23 trial 2ca3b0b6: storage writer progress (storage.h). The stamp and
 * stage are written by the system writer only and read by cpustat. */
static uint32_t writer_beat, writer_passes;
static const char *writer_stage = "start";
static struct task *writer_task;
void storage_writer_progress(struct storage *s, const char *stage)
{
    if (!s || s != system_storage) return;
    if (!strncmp(stage, "start", 6)) {
        /* The stall poll's persistence runs on its own flusher (blackbox.c).
         * fx-quiesce2: a probe boot's writer opens no disk sink. */
        if (blackbox_flusher_start && !s->probe_boot) (void)blackbox_flusher_start();
        __atomic_store_n(&writer_task, g_current, __ATOMIC_RELEASE);
    }
    else if (!strncmp(stage, "stop", 5)) __atomic_store_n(&writer_task, (struct task *)0, __ATOMIC_RELEASE);
    else if (!strncmp(stage, "idle", 5)) __atomic_add_fetch(&writer_passes, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&writer_stage, stage, __ATOMIC_RELEASE);
    __atomic_store_n(&writer_beat, (uint32_t)fs_now_ms(), __ATOMIC_RELEASE);
}
#endif
bool storage_stall_due(uint32_t now, uint32_t beat, uint32_t *reported)
{
    if (now - beat < STORAGE_STALL_MS) { *reported = 0; return false; }
    if (*reported && now - *reported < STORAGE_STALL_REPEAT_MS) return false;
    *reported = now ? now : 1u; /* zero means nothing reported */
    return true;
}
static void stall_name(char out[20], const struct fs_task_identity *t)
{
    if (!t->name[0]) { memcpy(out, "none", 5); return; }
    stall_format(out, 20, "%s#%u", t->name, t->id);
}
int storage_stall_describe(const struct storage *s, uint32_t now, const char *stage, uint32_t age,
                           unsigned passes, const char *writer_wait, unsigned part, char *line, size_t size)
{
    const struct vfs *v = &s->vfs;
    char owner[20]; int n;
    if (!part) {
        const struct vfs_hold_info *o = &v->namespace_owner;
        stall_name(owner, &o->task);
        n = stall_format(line, size, "[storage] writer_stall ms=%u stage=%s passes=%u wait=%s namespace=%s ns_held=%u op=%s site=%s",
                      age, stage ? stage : "none", passes, writer_wait ? writer_wait : "unknown", owner,
                      fs_lock_holder((fs_lock *)&v->lock) != 0, o->op[0] ? o->op : "-", o->site[0] ? o->site : "-");
    } else {
        const unsigned d = 2; const struct vfs_hold_info *h = &v->holds[d];
        stall_name(owner, &h->task);
        const char *state = (v->mutating & (1u << d)) ? "mutating" : (v->reserved & (1u << d)) ? "reserved" : "free";
        n = stall_format(line, size, "[storage] writer_stall drive=C state=%s hold=%s op=%s hold_ms=%u turn=%u/%u gate=%u queued=%u readers=%u cache_held=%u dirty=%u batch=%u",
                      state, owner, h->op[0] ? h->op : "-", h->task.name[0] ? now - h->started : 0u,
                      v->turn_depth[d], v->turn_waiters[d], v->publish_waiting[d], v->next[d] - v->serving[d],
                      v->readers[d], fs_lock_holder((fs_lock *)&s->cache.lock) != 0, s->cache.dirty_bytes,
                      (unsigned)s->cache.batch_busy);
    }
    return n > 0 && (size_t)n < size ? n : 0;
}
#ifndef FS_HOST
unsigned storage_stall_poll(uint32_t now)
{
    static uint32_t reported;
    struct storage *s = system_storage;
    struct task *w = __atomic_load_n(&writer_task, __ATOMIC_ACQUIRE);
    if (!s || !s->ready || s->stopped || !w) return 0;
    uint32_t beat = __atomic_load_n(&writer_beat, __ATOMIC_ACQUIRE);
    if (!storage_stall_due(now, beat, &reported)) return 0;
    /* One consistent uniprocessor snapshot; nothing is taken or waited for. */
    char wait[48], a[240], b[240];
    uint32_t f = irq_save();
    const struct task *owner = w->waiting_on ? w->waiting_on->owner : 0;
    if (owner) ksnprintf(wait, sizeof(wait), "lock:%s#%u", owner->name, owner->id);
    else if (w->depends_on) ksnprintf(wait, sizeof(wait), "%s:%s#%u", w->depend_reason == FS_DEPEND_CACHE ? "cache" :
                                      w->depend_reason == FS_DEPEND_IO ? "io" : "drive", w->depends_on->name, w->depends_on->id);
    else ksnprintf(wait, sizeof(wait), "%s", w->state == T_BLOCKED ? "blocked" : w->state == T_READY ? "ready" : "running");
    int na = storage_stall_describe(s, now, __atomic_load_n(&writer_stage, __ATOMIC_ACQUIRE), now - beat,
                                    __atomic_load_n(&writer_passes, __ATOMIC_RELAXED), wait, 0, a, sizeof(a));
    int nb = storage_stall_describe(s, now, 0, now - beat, 0, 0, 1, b, sizeof(b));
    irq_restore(f);
    /* Never waits (review P1): the periodic path drops on a full UART queue
     * instead of sleeping for capacity, and "[storage] writer_stall" is a
     * protected boot-log record. The black box's sectors are written by its
     * own flusher on request; this task only increments and wakes. */
    if (na) klog_periodic("%s", a);
    if (nb) klog_periodic("%s", b);
    if (blackbox_flush_request) blackbox_flush_request();
    return 1;
}
#endif
/* fx-quiesce (acc-t23 B6 2bcc4822, beta-download-cancel): with FAT metadata
 * written behind (fx-vcache) NetSurf's unlink of its staging file was still
 * in the cache when the runner's QMP quit cut the power; Windows 98 loses the
 * same work when power fails within VCACHE's lazy-write delay (Resource Kit
 * ch. 10). "[storage] writeback drained" tells an observer of the serial wire
 * that nothing remains to be written: cache_quiesce_check publishes it under
 * the cache lock, so a line published before it whose producer's writes
 * completed first is covered, and none published after it is. Without debt
 * it is published when the writer saw debt (the debt reached zero) or after
 * any other serial line (an observer waiting after a line gets one), at most
 * once a second (the desktop lazy-write age), and once more when Shut Down
 * stopped storage (state=stopped: nothing can be written in this boot).
 * Serial wire only: a disk log or black-box copy would itself be written. */
#pragma weak serial_write_ticket
#pragma weak serial_snapshot
#define STORAGE_DRAINED_MIN_MS 1000u
struct drained_request { struct storage *s; uint32_t now; bool final; };
static uint64_t drained_publish(void *arg, const struct cache_quiesce *q)
{
    const struct drained_request *r=arg; struct storage *s=r->s;
    if (!serial_write_ticket || !serial_snapshot || s->drained_final) return 0;
    uint32_t now=r->now;
    if (!r->final) {
        struct serial_stats wire; serial_snapshot(&wire);
        if (!q->debt_seen && wire.accepted==s->drained_ticket) return 0;
        if (s->drained_seq && (uint32_t)(now-s->drained_ms)<STORAGE_DRAINED_MIN_MS) return 0;
    }
    char line[160];
    int n=stall_format(line,sizeof(line),"[storage] writeback drained seq=%u state=%s errors=%u accepted=%llu tick_ms=%u\n",
                       s->drained_seq+1,r->final ? "stopped" : "idle",q->errors,(unsigned long long)q->accepted,now);
    if (n<=0 || (size_t)n>=sizeof(line)) return 0;
    uint64_t ticket=serial_write_ticket(line,(size_t)n);
    if (ticket) { s->drained_ticket=ticket; s->drained_ms=now; s->drained_seq++; s->drained_final=r->final; }
    return ticket;
}
static void storage_drained(struct storage *s, bool final, uint32_t now)
{
    struct drained_request r={s,now,final};
    (void)cache_quiesce_check(&s->cache,drained_publish,&r);
}
int storage_writeback(struct storage *s, uint32_t now)
{
    if (!s || !s->ready || s->stopped) return -FS_EINVAL;
    vfs_lock(&s->vfs,0);
    if (s->stopped || s->writer_running || s->writer_quiescing) {
        vfs_unlock(&s->vfs); return -FS_EBUSY;
    }
    s->writer_running=true;
    /* Cache writeback has its own block reservations and may span devices;
     * it never manipulates FAT metadata. Its refresh callback runs under cache. */
    struct vfs_io_state io_mask=vfs_io_begin_locked(&s->vfs);
#ifndef FS_HOST
    struct mm_ledger memory; ledger_snapshot(&memory);
    cache_adaptive_tick(&s->cache,now,memory.zone[ZONE_NORMAL].free,memory.high,ledger_pressure());
#endif
    int e = cache_writeback_tick(&s->cache, now);
    struct cache_stats stats;
    if (cache_writeback_report(&s->cache,now,&stats))
        klog("[storage] writeback dirty_bytes=%u budget_bytes=%u throttle_bytes=%u flushed_bytes=%u max_flush_ms=%u cache_sync_evictions=%llu writer_waits=%llu writer_wait_ms=%llu",
            stats.dirty_bytes,stats.dirty_budget,stats.throttle_bytes,stats.tick_flushed,stats.max_flush_ms,
            (unsigned long long)stats.cache_sync_evictions,(unsigned long long)stats.writer_waits,
            (unsigned long long)stats.writer_wait_ms);
    storage_drained(s,false,now);   /* fx-quiesce */
#ifndef FS_HOST
    if (!ledger_pressure()) cache_prefetch_tick(&s->cache);
#endif
    vfs_io_end_locked(&s->vfs,io_mask);
    s->writer_ticks++;
    /* cache_error is sticky per device. Do not turn one removable-media
     * failure into a global writer-service failure on every volume. */
    vfs_unlock(&s->vfs);
    /* Delayed failures revoke the mount immediately, not just next commit.
     * fx-fsload: this writer pass runs about 100 times a second; it took
     * and released the namespace for each of the 26 letters here and in
     * the census (5200 vfs_lock/vfs_unlock pairs a second, each unlock
     * walking 26 drives), most of them for absent letters. present changes
     * only under the namespace lock and is checked again under it; a
     * letter that has just appeared waits for the next pass. */
    for (unsigned d = 0; d < 26; d++) {
        if (!__atomic_load_n(&s->volumes[d].present,__ATOMIC_RELAXED)) continue;
        vfs_lock(&s->vfs,0);
        struct storage_volume *v = &s->volumes[d];
        if (!v->present) { vfs_unlock(&s->vfs); continue; }
        int error = cache_error(&s->cache, &v->io);
        /* fx-dosclose round 2: a recorded write fault leaves the volume
         * writable; name it once on the serial wire (the QEMU failure case
         * waits for these lines), with the hard-error state for ScanDisk. */
        struct cache_fault_state faults;
        bool fault_state=!error && !cache_fault_state(&s->cache,&v->io,&faults);
        if (fault_state && (faults.faults<v->faults_logged || faults.lost<v->lost_logged)) {
            /* A new medium or device epoch restarted the counters. */
            v->faults_logged=faults.faults; v->lost_logged=faults.lost;
        } else if (fault_state && (faults.faults!=v->faults_logged || faults.lost!=v->lost_logged)) {
            /* fx-dosclose round 3: resident = given-up metadata sectors the
             * cache keeps until unmount (cache.h CACHE_LOST_RESIDENT). */
            klog("[storage] write fault drive=%c disk=%u faults=%u lost=%u hard_error=%s scope=sector fallback=%s resident=%u",
                 'A'+d,v->disk,faults.faults,faults.lost,faults.marked ? "recorded" : "pending",
                 faults.lost!=v->lost_logged ? "lost" : "retry",faults.resident);
            v->faults_logged=faults.faults; v->lost_logged=faults.lost;
        }
        /* Healthy volume reservations may be held by a throttled writer
         * waiting for this service. Reserve only to publish an actual error. */
        if (!fs_error_device(error)) { vfs_unlock(&s->vfs); continue; }
        vfs_reserve_locked(&s->vfs,vfs_drive_mask(d));
        if (!v->present || !v->fat.mounted) { vfs_unlock(&s->vfs); continue; }
        error=cache_error(&s->cache,&v->io);
        if (fs_error_device(error)) {
            if (!(v->fat.ro_reasons & FAT_RO_WRITE_ERROR))
                klog("[storage] failure stage=writeback drive=%c disk=%u result=%d scope=volume fallback=readonly",
                     'A'+d,v->disk,error);
            v->fat.ro_reasons |= FAT_RO_WRITE_ERROR;
            v->fat.operation_file[0]=0; /* delayed cache error has no file owner */
            VFS_IO_VOID(&s->vfs,fat_revoke_write(&v->fat,"writeback_error",0));
        }
        vfs_unlock(&s->vfs);
    }
    vfs_lock(&s->vfs,0); s->writer_running=false; vfs_unlock(&s->vfs);
    fs_event_wake(&s->vfs.volume_changed);
    return e;
}
static int shutdown_volumes(struct storage *s);
/* fx-reboot-busy (QEMU fx-ota end-to-end, image acaf5993: "[storage]
 * shutdown busy drive=C holder=identity result=-16" after ciuki-reboot over
 * SSH, no process named): every preflight refusal records its holder, and
 * the power sequence (core/power.c, proc/power_end.c) reads it to end the
 * process that holds the volume, or to log why it may not. */
static struct vfs_holder last_holder;
static bool last_holder_valid;
static void holder_text(char *out, size_t bytes, const char *text)
{
    size_t n=0;
    while (text && text[n] && n+1<bytes) { char c=text[n]; out[n]=c>=32 && c<127 && c!=' ' ? c : '_'; n++; }
    out[n]=0;
}
static void holder_begin(struct storage *s, const char *kind, unsigned drive)
{
    if (!s || s!=system_storage) return;
    memset(&last_holder,0,sizeof(last_holder));
    holder_text(last_holder.kind,sizeof(last_holder.kind),kind);
    last_holder.drive=drive; last_holder_valid=true;
}
bool storage_last_holder(struct vfs_holder *out)
{
    if (!last_holder_valid || !out) return false;
    *out=last_holder; return true;
}
/* "open": a VFS table handle (DOS VM, Win32 find, kernel service). The node
 * test is shutdown_volumes' own; the description names the owner kind. */
static void open_holder(struct storage *s, unsigned node_index, struct vfs_holder *h)
{
    const struct vfs_node *node=&s->vfs.nodes[node_index];
    holder_text(h->file,sizeof(h->file),node->entry.name[0] ? node->entry.name : "(root)");
    holder_text(h->owner,sizeof(h->owner),"kernel");
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) {
        const struct vfs_description *d=&s->vfs.descriptions[i];
        if (!d->refs || d->node!=node) continue;
        holder_text(h->owner,sizeof(h->owner),d->owner_type==VFS_OWNER_DOS ? "dos" :
                    d->owner_type==VFS_OWNER_WIN32 ? "win32" : d->owner ? "native" : "kernel");
        if (d->owner_type==VFS_OWNER_WIN32 && d->owner && proc_object_holder)
            proc_object_holder(0,(uint32_t)d->owner,&h->pid,h->process);
        break;
    }
}
/* sec-wire: the kernel's own background reader of C: (the DOS base image
 * check, vm/dosvm_image.c) holds a VFS handle; it is stopped before the
 * preflight like the pagefile and resumed when the shutdown is refused.
 * Weak: host storage harnesses without the DOS VM keep the plain path. */
extern int dosvm_image_shutdown(uint32_t wait_ms) __attribute__((weak));
extern void dosvm_image_shutdown_resume(void) __attribute__((weak));
extern uint32_t storage_shutdown_wait_ms;
/* fx-reboot-busy: a power request's one deadline (core/power.c through
 * storage_sync_within) bounds every shutdown wait: the DOS image check
 * stop, the namespace and reservation preflight, the boot log's drain. */
static bool shutdown_budgeted;
static uint64_t shutdown_budget_end_ms;
static uint32_t shutdown_wait(void)
{
    if (!shutdown_budgeted) return storage_shutdown_wait_ms;
    uint64_t now=fs_now_ms();
    uint64_t left=shutdown_budget_end_ms>now ? shutdown_budget_end_ms-now : 0;
    return left<storage_shutdown_wait_ms ? (uint32_t)left : storage_shutdown_wait_ms;
}
int storage_shutdown(struct storage *s)
{
    if (!s || !s->ready) return -FS_EINVAL;
    if (optical_images_stop) {
        int image=optical_images_stop(s);
        if (image) { vfs_lock(&s->vfs,0); s->images_stopping=false; vfs_unlock(&s->vfs); return image; }
    }
    bool readers=s==system_storage && dosvm_image_shutdown;
    if (readers) {
        uint32_t wait_ms=shutdown_wait();
        int e=dosvm_image_shutdown(wait_ms);
        if (e) {
            holder_begin(s,"dos-image-check",2);
            klog("[storage] shutdown busy holder=dos-image-check wait_ms=%u result=%d",wait_ms,-FS_EBUSY);
            if (dosvm_image_shutdown_resume) dosvm_image_shutdown_resume();
            vfs_lock(&s->vfs,0); s->images_stopping=false; vfs_unlock(&s->vfs);
            return -FS_EBUSY;
        }
    }
    /* The pagefile handle is the volume dependency: page-out and growth
     * stop and in-flight page I/O retires before detach may proceed. Live
     * slots stay readable through their runs; a refused shutdown resumes. */
    bool paged=pagefile_on(s,0) && !system_pagefile.detached;
    if (paged) {
        int e=pager_shutdown ? pager_shutdown() : pagefile_detach ? pagefile_detach(&system_pagefile) : 0;
        if (e) { holder_begin(s,"pagefile",2); if (readers && dosvm_image_shutdown_resume) dosvm_image_shutdown_resume(); vfs_lock(&s->vfs,0); s->images_stopping=false; vfs_unlock(&s->vfs); return e; }
    }
    int e=shutdown_volumes(s);
    /* fx-quiesce: every volume committed and detached, storage stopped. */
    if (!e && s->stopped) storage_drained(s,true,(uint32_t)fs_now_ms());
    if (e && !s->stopped && paged) { if (pager_resume) pager_resume(); else if (pagefile_reattach) pagefile_reattach(&system_pagefile); }
    if (e && !s->stopped && readers && dosvm_image_shutdown_resume) dosvm_image_shutdown_resume();
    if (!s->stopped) { vfs_lock(&s->vfs,0); s->images_stopping=false; vfs_unlock(&s->vfs); }
    return e;
}
/* T23 trial c42f556e: the shutdown preflight waits for the namespace, for
 * the storage writer's batch and for every drive reservation (a reader of a
 * 48 MB installer, a stuck holder) at most this long; past it the call is a
 * refusal before any change (EBUSY), as a busy volume already was, so call
 * 73 always returns and the desktop can offer Force and, past that, the
 * forced restart. Writable for host tests. */
uint32_t storage_shutdown_wait_ms=5000u;
static uint64_t shutdown_now(void *arg) { (void)arg; return (uint64_t)fs_now_ms()*1000u; } /* microseconds */
static void shutdown_pause(void *arg)
{
    (void)arg;
#ifdef FS_HOST
    struct timespec t={0,1000000}; nanosleep(&t,0);
#else
    task_sleep_ms(1);
#endif
}
static int shutdown_volumes(struct storage *s)
{
    /* Reserve all letters before preflight, excluding opens through durable
     * detach while allowing media snapshots during commit/device waits. */
    uint32_t wait_ms=shutdown_wait();
    struct vfs_request request={.deadline=shutdown_now(0)+(uint64_t)wait_ms*1000u,
        .now=shutdown_now,.pause=shutdown_pause,.operation="shutdown",.site="mount"};
    if (vfs_admit(&s->vfs,0,&request)) {
        holder_begin(s,"namespace",26);
        klog("[storage] shutdown busy holder=namespace wait_ms=%u result=%d",wait_ms,-FS_EBUSY);
        return -FS_EBUSY;
    }
    if (s->writer_quiescing) { vfs_unlock(&s->vfs); return -FS_EBUSY; }
    s->writer_quiescing=true;
    struct fs_request_scope scope; fs_request_enter(&scope,&request);
    int waited=0;
    while (s->writer_running && !waited) waited=fs_event_wait_request(&s->vfs.volume_changed,&s->vfs.lock,VFS_WAIT_VOLUME);
    fs_request_leave(&scope);
    if (!waited) waited=vfs_reserve_request_locked(&s->vfs,VFS_ALL_DRIVES,&request);
    if (waited) {
        holder_begin(s,s->writer_running ? "writer" : "reservation",26);
        klog("[storage] shutdown busy holder=%s wait_ms=%u result=%d",s->writer_running ? "writer" : "reservation",
             wait_ms,-FS_EBUSY);
        s->writer_quiescing=false; vfs_unlock(&s->vfs); fs_event_wake(&s->vfs.volume_changed); return -FS_EBUSY;
    }
    /* Unlike an ordinary commit, dismount cannot admit data readers during
     * its unlocked I/O phases. They would acquire new lifetime pins after
     * preflight, making detach fail after storage was already stopped. */
    vfs_tag_locked(&s->vfs,"shutdown"); vfs_site_locked(&s->vfs,"mount");
    /* fx-5: the first holder is recorded; the refusal changes nothing. */
    const char *busy = 0; unsigned busy_drive = 0, busy_node = 0; bool busy_ro = false;
    /* A suspended lookup/transaction can own no node or identity at all.
     * vfs_detach_locked checks this lifetime counter too: refuse here,
     * while the writer and all mounts can still serve a retry. */
    for (unsigned d=0;d<26 && !busy;d++)
        if (vfs_drive_present(&s->vfs,d) && s->vfs.transaction_users[d]) { busy="transaction"; busy_drive=d; }
    for (unsigned i = 0; i < VFS_NODES && !busy; i++) if (s->vfs.nodes[i].refs && (!s->vfs.nodes[i].ro || s->vfs.nodes[i].generation==s->vfs.generation[s->vfs.nodes[i].drive]))
        { busy = "open"; busy_drive = s->vfs.nodes[i].drive; busy_node = i; }
    for (unsigned d=0;d<26 && !busy;d++) if (s->vfs.volumes[d] && vfs_identity_busy(&s->vfs,s->vfs.volumes[d])) { busy="identity"; busy_drive=d; }
    for (unsigned d = 0; d < 26 && !busy; d++)
        if (s->vfs.volumes[d] && px_volume_busy && px_volume_busy(&s->vfs, s->vfs.volumes[d])) { busy = "posix"; busy_drive = d; }
    for (unsigned d=3; d<26 && !busy; d++)
        if (s->vfs.ro_volumes[d] && px_ro_busy && px_ro_busy(&s->vfs,s->vfs.ro_volumes[d])) { busy="posix_ro"; busy_drive=d; busy_ro=true; }
    if (busy) {
        /* fx-reboot-busy: name the holder (process, pid, file), still under
         * the namespace lock that keeps the description lists stable. An
         * identity with no description left is a transient kernel reader or
         * writer (executable snapshot, FAT transaction): owner=kernel. */
        struct vfs_holder h={0};
        holder_text(h.kind,sizeof(h.kind),busy); h.drive=busy_drive<26 ? busy_drive : 25;
        if (busy[0]=='t') {
            holder_text(h.owner,sizeof(h.owner),"kernel");
            for (const struct vfs_lifetime *pin=s->vfs.lifetimes;pin;pin=pin->next) if (pin->drive==h.drive) {
                holder_text(h.process,sizeof(h.process),pin->owner.task.name);
                holder_text(h.file,sizeof(h.file),pin->file);
                klog("[storage] shutdown transaction drive=%c task=%s#%u op=%s site=%s file=%s",
                     'A'+h.drive,pin->owner.task.name,pin->owner.task.id,pin->owner.op,pin->owner.site,
                     pin->file[0] ? pin->file : "-");
                break;
            }
        }
        else if (busy[0]=='o') open_holder(s,busy_node,&h);
        else if (!px_volume_holder || !px_volume_holder(&s->vfs,busy_ro ? 0 : s->vfs.volumes[h.drive],
                                                         busy_ro ? s->vfs.ro_volumes[h.drive] : 0,&h))
            holder_text(h.owner,sizeof(h.owner),"kernel");
        if (s==system_storage) { last_holder=h; last_holder_valid=true; }
        klog("[storage] shutdown busy drive=%c holder=%s pid=%u process=%s owner=%s file=%s result=%d",
             'A'+h.drive, busy, h.pid, h.process[0] ? h.process : "-", h.owner[0] ? h.owner : "-",
             h.file[0] ? h.file : "-", -FS_EBUSY);
        s->writer_quiescing=false; vfs_unlock(&s->vfs); return -FS_EBUSY;
    }
    if (s==system_storage) last_holder_valid=false;
    s->stopped = true;
    s->writer_quiescing=false;
    uint32_t log_dirty=__atomic_load_n(&s->shutdown_log_dirty,__ATOMIC_ACQUIRE);
    for (unsigned d=0;d<26;d++) if ((log_dirty&vfs_drive_mask(d)) && s->vfs.volumes[d] &&
        s->vfs.volumes[d]->writable_session) s->vfs.volumes[d]->dirty_preserved=true;
    int result = s->writer_error;
    /* Preflight all volumes before setting ANY clean flag. */
    for (unsigned d = 0; d < 26; d++) {
        struct storage_volume *v = &s->volumes[d];
        if (!v->present || !v->fat.mounted) continue;
        refresh_volume(v);
        int e = VFS_IO(&s->vfs,fat_commit(&v->fat));
        klog("[storage] completion drive=%c kind=durable result=%d incomplete=%u generation=%u group=%llu accepted=%llu durable=%llu buffered_completions=%llu durable_completions=%llu",
             'A'+d,e,v->fat.completion.incomplete,v->fat.completion.generation,
             (unsigned long long)v->fat.completion.group,(unsigned long long)v->fat.completion.accepted,
             (unsigned long long)v->fat.completion.durable,(unsigned long long)v->fat.completion.buffered_completions,
             (unsigned long long)v->fat.completion.durable_completions);
        if (e && !result) result = e;
    }
    if (!result) for (unsigned d = 0; d < 26; d++) if (vfs_drive_present(&s->vfs,d)) {
        result = vfs_detach_locked(&s->vfs, d);
        if (result) {
            klog("[storage] shutdown detach drive=%c result=%d transactions=%u holder=detach-invariant",
                 'A'+d,result,s->vfs.transaction_users[d]);
            break;
        }
    }
    vfs_unlock(&s->vfs);
    return result;
}
void storage_destroy(struct storage *s)
{
    if (s && s==system_storage && blackbox_reset) blackbox_reset();
    if (s && s==system_storage && bootstat_reset) bootstat_reset();
    if (!s || !s->ready) return;
    if (optical_images_destroy && optical_images_destroy(s)) return;
    if (pagefile_on(s,0) && !pager_attach && pagefile_close) { pagefile_close(&system_pagefile); memset(&system_pagefile,0,sizeof(system_pagefile)); }
    for (unsigned i=0; i<STORAGE_DISKS; i++) if (s->optical[i].mounted) fs_ro_unmount(&s->optical[i]);
    for (unsigned i=0; i<STORAGE_NTFS; i++) if (s->ntfs[i].ro.mounted) fs_ro_unmount(&s->ntfs[i].ro);
    for (unsigned d=0; d<26; d++) {
        fat_census_end(&s->volumes[d].fat);
        fat_convert_view_close(s->volumes[d].conversion); s->volumes[d].conversion=0;
    }
    vfs_destroy(&s->vfs); cache_destroy(&s->cache); s->ready = false;
    if (cdview_release) cdview_release(&s->boot_cd);
}
struct storage *storage_get(void) { return system_storage_backing ? &system_storage_backing->system : 0; }
bool storage_readonly_info(unsigned drive, char *text, unsigned bytes)
{
    if (!text || !bytes || drive>=26 || (!system_storage || !system_storage->ready)) return false;
    const struct storage_volume *v=&system_storage->volumes[drive];
    if (!v->present || (!v->error && !v->fat.readonly)) return false;
    /* An intentional read-only probe/reopen is not a failed write gate
     * (lead review of fx-scandiskskip: keep the exemption, or every
     * requested read-only volume appears quarantined in the inventory). */
    if (!v->error && v->fat.ro_reasons==FAT_RO_REQUEST && !v->fat.readonly_reason &&
        v->scan_state==CIUKI_SCAN_IDLE) return false;
    ksnprintf(text,bytes,"%s; cluster=%u; file=%s",v->fat.readonly_reason ? fat_readonly_reason(&v->fat) :
        v->error==-FS_EIO ? "metadata_unreadable" : v->error ? "mount_failed" :
        v->fat.mount_pending ? "integrity_pending" :
        v->scan_state==CIUKI_SCAN_SKIPPED ? "scandisk_skipped" : fat_readonly_reason(&v->fat),
        v->fat.readonly_cluster,v->fat.readonly_file[0] ? v->fat.readonly_file : "volume");
    return true;
}

int storage_boot_cfg(struct storage *s, const char *request)
{
    /* Quiescent sweep task only. No general write gate, log directory or sink.
     * Use the same volume/cache/barrier, including after a probe's shutdown. */
    unsigned request_len = 0;
    if (request) while (request_len <= 64 && request[request_len]) request_len++;
    if (request_len > 64) return -FS_EINVAL;
    for (unsigned i = 0; i < request_len; i++)
        if ((uint8_t)request[i] < 32 || (uint8_t)request[i] > 126) return -FS_EINVAL;
    struct storage_volume *v = storage_volume(s, 2);
    if (!v || v->error || !v->read_gate || s->writer_error ||
        !blkdev_durable(blkpart_device(&v->part))) return -FS_EROFS;
    vfs_lock(&s->vfs,vfs_drive_mask(2)); vfs_tag_locked(&s->vfs,"write"); vfs_site_locked(&s->vfs,"mount");
    vfs_lookup_changed_locked(&s->vfs); /* raw rewrite/remount can reset FAT sequences */
    bool mounted = v->fat.mounted, readonly = v->fat.readonly;
    int e = 0;
    if (!mounted) e = VFS_IO(&s->vfs,fat_mount(&v->fat, &s->cache, &v->io, 0, v->io.capacity, false));
    struct fat_entry directory, file;
    char original[128], output[128]; size_t done = 0;
    unsigned used = 0, lines = 0;
    if (!e) e = VFS_IO(&s->vfs,fat_lookup(&v->fat, v->fat.type == 32 ? v->fat.root : 0, "SYSTEM", &directory));
    if (!e && !(directory.attr & FAT_ATTR_DIR)) e = -FS_ENOTDIR;
    if (!e) e = VFS_IO(&s->vfs,fat_lookup(&v->fat, directory.first, "BOOT.CFG", &file));
    if (!e && (file.attr & (FAT_ATTR_RO | FAT_ATTR_DIR) || file.size > 127)) e = -FS_EROFS;
    /* fx-chainwalk round 3: the rewrite below relocates the chain (COW
     * truncate) outside the legacy and px paths: never while it is open. */
    for (unsigned i = 0; !e && i < VFS_NODES; i++) {
        const struct vfs_node *n = &s->vfs.nodes[i];
        if (n->refs && n->volume == &v->fat && n->entry.parent == file.parent && n->entry.index == file.index) e = -FS_EBUSY;
    }
    if (!e && px_legacy_busy && px_legacy_busy(&s->vfs, &v->fat, &file)) e = -FS_EBUSY;
    if (!e && px_legacy_image && px_legacy_image(&s->vfs, &v->fat, &file)) e = -FS_EBUSY; /* fx-hlacc3 */
    struct fat_entry before = {0}; bool rewritten = false;
    if (!e && file.size) e = VFS_IO(&s->vfs,fat_read(&v->fat, &file, 0, original, file.size, &done));
    if (!e && done != file.size) e = -FS_EIO;
    if (!e) for (unsigned i = 0; i < file.size;) {
        unsigned begin = i;
        while (i < file.size && original[i] != '\n' && original[i] != '\r') i++;
        unsigned end = i;
        while (i < file.size && (original[i] == '\n' || original[i] == '\r')) i++;
        unsigned token = begin;
        while (token < end && original[token] == ' ') token++;
        if (end - token >= 6 && !memcmp(original + token, "probe=", 6)) { lines++; continue; }
        if (used + i - begin > 127) { e = -FS_EFBIG; break; }
        memcpy(output + used, original + begin, i - begin); used += i - begin;
    }
    if (!e && lines > 1) e = -FS_EINVAL;
    if (!e && request) {
        if (used && output[used - 1] != '\n' && output[used - 1] != '\r') output[used++] = '\n';
        if (used + request_len + 7 > 127) e = -FS_EFBIG;
        else {
            memcpy(output + used, "probe=", 6); used += 6;
            memcpy(output + used, request, request_len); used += request_len;
            output[used++] = '\n';
        }
    }
    /* Drain a prior writable workload before attributing any writes to the
     * cursor. This barrier is outside the cursor ledger, even on failure. */
    if (!e && mounted && !readonly) e = VFS_IO(&s->vfs,fat_commit(&v->fat));
    if (!e) cursor_volume = v;
    if (!e) v->fat.skip_recovery=s->scandisk_skip;
    if (!e) e = VFS_IO(&s->vfs,fat_enable_write(&v->fat));
    bool recovered = v->fat.dirty_recovered;
    if (!e) { before = file; rewritten = true; }
    if (!e && used) {
        e = VFS_IO(&s->vfs,fat_write(&v->fat, &file, 0, output, used, &done));
        if (!e && done != used) e = -FS_EIO;
    }
    if (!e) e = VFS_IO(&s->vfs,fat_truncate(&v->fat, &file, used));
    /* A closed px node of BOOT.CFG takes the new entry and chain generation. */
    if (rewritten && px_legacy_changed) px_legacy_changed(&s->vfs, &v->fat, &before, &file, true);
    if (!e) e = VFS_IO(&s->vfs,fat_commit(&v->fat));
    /* Restore a closed gate. Never set a clean flag following an I/O error. */
    if (!e && (!mounted || readonly)) {
        e = VFS_IO(&s->vfs,fat_unmount(&v->fat));
        if (!e && mounted) {
            /* Closing the write gate reloads FAT geometry, not the VFS mount.
             * Keep its identity and group epochs across fat_mount's reset. */
            uint32_t identity_epoch=v->fat.identity_mount_generation, generation=v->io.media_generation;
            uint64_t groups=v->fat.publication_count, frontier=v->fat.publication_frontier;
            struct cache_completion completion=v->fat.completion;
            void (*changed)(void *,struct fat_volume *,const struct fat_entry *,const struct fat_entry *,enum fat_identity_change)=v->fat.identity_changed;
            void *identity_ctx=v->fat.identity_ctx;
            void (*observer)(void *,uint64_t,enum fat_publication_stage,char,int)=v->fat.publication_observer;
            void *observer_ctx=v->fat.publication_ctx;
            uint64_t stamp=v->fat.chain_stamp; /* fx-chainwalk round 3, as remount_from_disk */
            e=VFS_IO(&s->vfs,fat_mount(&v->fat,&s->cache,&v->io,0,v->io.capacity,false));
            if (!e && generation!=v->io.media_generation) e=-FS_EIO;
            if (!e) {
                v->fat.skip_recovery=s->scandisk_skip;
                if (v->fat.chain_stamp<stamp) v->fat.chain_stamp=stamp;
                v->fat.identity_mount_generation=identity_epoch;
                v->fat.identity_changed=changed; v->fat.identity_ctx=identity_ctx;
                v->fat.publication_count=v->fat.publication_group=v->fat.publication_durable=groups;
                v->fat.publication_frontier=frontier; v->fat.publication_generation=generation;
                v->fat.completion=completion;
                v->fat.publication_observer=observer; v->fat.publication_ctx=observer_ctx;
            } else vfs_identity_expire(&s->vfs,&v->fat);
        }
        if (!e && mounted) v->fat.dirty_recovered = recovered;
    } else if (e && readonly) {
        v->fat.readonly = true;
    }
    cursor_volume = 0;
    vfs_unlock(&s->vfs);
    return e;
}

bool storage_setup_media_ready(void) { return system_storage && system_storage->boot_cd.bound; }
int storage_setup_identify(struct storage *s, unsigned slot, struct blkdev *optical, uint64_t session,
                           const char *options, size_t options_size, const struct cdview_identity *kid)
{
    if (!s || !s->ready || s->stopped || !s->setup_mode || slot >= STORAGE_DISKS || !optical) return -FS_EINVAL;
    if (!cdview_probe || !cdview_bind || !cdview_release || !cdview_verify_volume) return -FS_EOPNOTSUPP;
    if (s->boot_cd.bound || s->volumes[2].present || s->next_drive != 3 ||
        vfs_drive_present(&s->vfs, 3)) return -FS_EBUSY;
    const char *reason = "memory";
    struct cdview_boot_record record = { 0 };
    int iso_drive = -1;
    struct storage_volume *v = &s->volumes[2];
    void *block = fs_page_alloc();
    int e = block ? cdview_probe(optical, session, block, &record, &reason) : -FS_ENOMEM;
    if (block) fs_page_free(block);
    if (!e) { reason = "view"; e = cdview_bind(&s->boot_cd, optical, record.load_rba, record.image_sectors); }
    if (!e) {
        memset(v, 0, sizeof(*v));
        struct partition part = { .start = record.part_start, .count = record.part_count, .type = CDVIEW_PART_TYPE };
        reason = "partition";
        e = blkpart_init(&v->part, &s->boot_cd.dev, &part);
        if (!e) {
            v->io = (struct blkdev){ .read = volume_read, .write = volume_write,
                .capacity = part.count, .sector_size = 512, .ctx = v };
            refresh_volume(v);
            reason = "fat";
            e = fat_mount(&v->fat, &s->cache, &v->io, 0, part.count, false);
        }
        if (!e) e = cdview_verify_volume(&v->fat, options, options_size, kid, &reason);
        /* Qualify both namespaces before publishing C:. Without the ISO
         * tree's licences and sources the disc is not a usable Setup CD. */
        if (!e) {
            reason = "iso";
            iso_drive = storage_add_ro(s, slot, optical, session);
            if (iso_drive < 0) e = iso_drive;
        }
        if (!e) {
            v->present = true; v->drive = 2; v->disk = slot; v->partition = 1; v->optical = true;
            v->writes_before_gate = v->writes;
            v->read_gate = !(v->fat.ro_reasons & ~(FAT_RO_REQUEST | FAT_RO_DURABILITY | FAT_RO_DIRTY | FAT_RO_LOST | FAT_RO_IO_FLAG));
            if (v->read_gate) v->read_sequence = ++s->sequence;
            e = vfs_attach(&s->vfs, 2, &v->fat);
            reason = e ? "attach" : "ok";
        }
        if (e) {
            if (iso_drive >= 0) (void)vfs_detach(&s->vfs, (unsigned)iso_drive);
            if (v->fat.mounted) fat_unmount(&v->fat);
            cache_invalidate(&s->cache, &v->io, true);
            memset(v, 0, sizeof(*v));
            cdview_release(&s->boot_cd);
        }
    }
    klog("[setup] candidate slot=%u session=%llu catalog=%u image_block=%u image_sectors=%u result=%d reason=%s",
         slot, (unsigned long long)session, record.catalog_block, record.load_rba, record.image_sectors, e, reason);
    if (e) return e;
    s->boot_cd_slot = slot;
    klog("[setup] media bound slot=%u system=C iso=%c result=0", slot, 'A' + iso_drive);
    return 2;
}
void storage_setup_finish(struct storage *s)
{
    if (!s || !s->setup_mode) return;
    if (!s->boot_cd.bound) klog("[setup] media missing");
    /* Plan 3.3: C: image, D: ISO tree, E: onward the read-only ATA volumes. */
    if (s->next_drive < 4) s->next_drive = 4;
}

bool storage_probe_readonly(const char *selector, unsigned length)
{
    /* Every test starts without a disk sink or a writable mount. Destructive
     * probes explicitly open their gates, F0 panic never starts a writer. */
    return selector && length != 0;
}
int storage_sync_until(struct storage *s, const struct vfs_request *request)
{
    if (!s || !s->ready) return 0;
    if (!request || !request->now || !request->pause) return -FS_EINVAL;
    struct fs_request_scope scope;
    fs_request_enter(&scope, request);
    int result = fs_request_check();
    /* Do not close open files, detach a pagefile, mark FAT clean, or drain
     * raw logs through their unbounded shutdown paths on suspend. Every
     * mounted writable drive gets its normal durable publication barrier. */
    for (unsigned d = 0; !result && d < 26; d++) {
        result = fs_request_check();
        if (result) break;
        result = vfs_flush_volume_until(&s->vfs, d, request);
        if (result == -FS_ENOENT) result = 0;
    }
    if (!result) result = fs_request_check();
    fs_request_leave(&scope);
    return result;
}

/* A failed diagnostic is not a veto on the power request. Retain the
 * in-use FAT indication even when the remaining data barriers succeed;
 * ENOENT is not a hardware I/O error and must not forge that separate bit. */
static void shutdown_log_failure(struct storage *s, const char *stage, int error, uint32_t drives)
{
    /* Do not add an unbounded namespace wait to an advisory error path.
     * shutdown_volumes applies this under its existing bounded reservation. */
    __atomic_fetch_or(&s->shutdown_log_dirty,drives,__ATOMIC_RELEASE);
    klog("[storage] shutdown log_error stage=%s result=%d action=continue dirty=retained",stage,error);
}
/* G29d at shutdown: the starts still queued for CIUKIST.LOG are written
 * (best effort, advisory). It never waits for a flush in progress: that
 * flush holds the log open, or is about to open it, and may be stalled in a
 * C: commit. The shutdown is then refused with EBUSY before any change, as
 * for the boot log, and the desktop retries (250 ms, up to 5 s). */
int storage_startup_log_shutdown(struct storage *s)
{
    if (!s || !s->ready || s->stopped) return 0;
    int e=vfs_startup_flush(&s->vfs,false);
    if (e<0 && e!=-FS_EBUSY) shutdown_log_failure(s,"startup-log",e,VFS_ALL_DRIVES);
    return e==-FS_EBUSY ? e : 0;
}
int storage_sync_within(uint32_t budget_ms)
{
    shutdown_budgeted=true; shutdown_budget_end_ms=(uint64_t)fs_now_ms()+budget_ms;
    int e=storage_sync();
    shutdown_budgeted=false;
    return e;
}
int storage_sync(void)
{
    if (!system_storage) return -FS_ENOMEM;
    static const char marker[]="[storage] shutdown requested\n";
    if (blackbox_capture) blackbox_capture(marker,sizeof(marker)-1);
    int e=blackbox_checkpoint ? blackbox_checkpoint() : 0;
    if (e==-FS_EBUSY) { klog("[storage] shutdown refused stage=blackbox result=%d",e); return e; }
    if (e) shutdown_log_failure(system_storage,"blackbox",e,vfs_drive_mask(2));
    e=storage_startup_log_shutdown(system_storage);
    if (e) { holder_begin(system_storage,"startup-log",2); klog("[storage] shutdown refused stage=startup-log result=%d",e); return e; }
    /* T23 c42f556e: the log's last writes wait for C: at most
     * storage_shutdown_wait_ms (a stuck holder of the drive); a timeout is a
     * refusal like EBUSY, not a log failure. */
    {
        struct vfs_request request={.deadline=shutdown_now(0)+(uint64_t)shutdown_wait()*1000u,
            .now=shutdown_now,.pause=shutdown_pause,.operation="shutdown",.site="mount"};
        struct fs_request_scope scope; fs_request_enter(&scope,&request);
        e = bootlog_shutdown();
        fs_request_leave(&scope);
    }
    /* fx-5: EBUSY is a refusal before any change (bootlog_shutdown waited
     * for the drain owner first): the writer, cache and mounts continue and
     * call 73 may retry. Latching `stopped` here ended the storage writer
     * after the first, refused, T23 power-off (image 9a60215f). Once the
     * log owner has retired, an error is advisory: commit/detach still run. */
    if (e==-FS_EBUSY) {
        holder_begin(system_storage,"bootlog",2);
        klog("[storage] shutdown refused stage=bootlog result=%d",e);
        return e;
    }
    if (e) shutdown_log_failure(system_storage,"bootlog",e,vfs_drive_mask(2));
    e=storage_shutdown(system_storage);
    if (e) klog("[storage] shutdown refused stage=volumes result=%d",e);
    if (!e) {
        static const char complete[]="[storage] shutdown complete\n";
        if (blackbox_capture) blackbox_capture(complete,sizeof(complete)-1);
        if (blackbox_checkpoint) {
            int log_error=blackbox_checkpoint();
            if (log_error) klog("[storage] shutdown log_error stage=blackbox-final result=%d action=continue",log_error);
        }
    }
    return e;
}
#ifndef FS_HOST
static bool initialized;
static void storage_timer(void *arg)
{
    struct storage *s = arg;
    uint32_t last_raw=0, window=(uint32_t)fs_now_ms(), passes=0;
    uint32_t kicks=__atomic_load_n(&s->cache.writer_kicks,__ATOMIC_RELAXED);
    uint32_t wakes=__atomic_load_n(&s->cache.writer_wakes,__ATOMIC_RELAXED);
    storage_writer_progress(s,"start");
    while (!s->stopped) {
        storage_writer_progress(s,"idle");
        cache_writer_wait(&s->cache,storage_writer_wait_ms(s,(uint32_t)fs_now_ms()));
        uint64_t now=fs_now_ms();
        storage_writer_progress(s,"window");
        /* Admission must progress even when boot-log/pagefile setup or a
         * writeback window is expensive. All volumes were authorized before
         * C:'s startup settle, and every call gives each due drive a turn. */
        storage_writer_progress(s,"census");
        if (!s->stopped) (void)storage_census_service(s,(uint32_t)fs_now_ms());
        /* fx-usbstick round 2: quick removal of removable media. */
        storage_writer_progress(s,"quiet");
        if (!s->stopped) (void)storage_quiet_service(s,(uint32_t)fs_now_ms());
        /* fx-idle43: idle housekeeping coalesces to 250 ms; census and dirty
         * writeback retain earlier deadlines, and publisher kicks wake it.
         * A window far above active census cadence means a kick loop. */
        passes++;
        if ((uint32_t)now-window>=2000) {
            uint32_t k=__atomic_load_n(&s->cache.writer_kicks,__ATOMIC_RELAXED);
            uint32_t w=__atomic_load_n(&s->cache.writer_wakes,__ATOMIC_RELAXED);
            /* fx-t31-ui: wakes are the kicks that walked the wait queue. */
            if (passes>600) klog("[storage] writer_busy passes=%u kicks=%u wakes=%u window_ms=%u",
                                 passes,k-kicks,w-wakes,(uint32_t)now-window);
            (void)storage_hold_watch(s,(uint32_t)now);
            window=(uint32_t)now; passes=0; kicks=k; wakes=w;
        }
        /* Service startup is its own turn, after a completed census has
         * released its request and reservation. Never hide log reservation
         * or pagefile setup inside the final bounded integrity step. */
        storage_writer_progress(s,"boot-services");
        storage_boot_services_service(s);
        /* fx-quiesce2: a probe boot's writer (started by a probe's write
         * gate) keeps the probe contract: no black box, boot status or boot
         * log writes from this task; a probe that activates the boot log
         * drains it itself (f3-48 dos-conformance, f1 bootlog). */
        bool sinks=!s->probe_boot;
        bool log_due=sinks && bootlog_due((uint32_t)now);
        /* fx-testerlogs: diagnostic logging writes the raw black box every 250 ms (the writer's idle cadence). */
        bool due = sinks && (cache_writeback_due(&s->cache, now) || log_due ||
                             (uint32_t)(now-last_raw)>=(bootlog_diagnostic() ? 250u : 1000u));
        if (due && !s->stopped) {
            /* Disk waits/writeback run on this P_DEVICE task, never on the
             * shared bounded work queue. fs_service/ATA yield within work. */
            storage_writer_progress(s,"blackbox");
            if (blackbox_flush) blackbox_flush();
            last_raw=(uint32_t)now;
            storage_writer_progress(s,"bootstat");
            if (bootstat_service) (void)bootstat_service();
            storage_writer_progress(s,"bootlog");
            if (log_due) bootlog_drain();
        }
        /* The writer_running reservation covers resize/prefetch too, so
         * shutdown quiesces every cache user before destroying its pages. */
        storage_writer_progress(s,"writeback");
        /* fx-sessionr2 (audit of the fx-shutdownfix class): while Shut Down
         * quiesces the writer (shutdown_volumes: writer_quiescing) or
         * another cache user holds writer_running, the writeback answers
         * EBUSY before cache_writeback_tick moves its deadline, so the
         * writeback stays due, cache_writer_wait above returns at once and
         * this P_DEVICE task looped without a scheduling point. The P_NORMAL
         * shutdown task that clears the flag, and the reservation holders it
         * waits for, never ran: "Saving your settings" crawled or hung.
         * EBUSY sleeps a tick so they run whatever their priority. */
        if (!s->stopped && storage_writeback(s,fs_now_ms())==-FS_EBUSY && !s->stopped) task_sleep_ms(1);
    }
    storage_writer_progress(s,"stop");
    task_exit(0);
}
/* G29d: program starts reach CIUKIST.LOG on this task, never inside exec
 * (Windows 98's Task Monitor records application starts asynchronously).
 * fx-launch: starts are written once no start has been queued for 10 s (the
 * launch, its DLLs and its first frame are over), at the latest 60 s after
 * the first, so a burst costs one log write and commit away from the
 * launch; a queue 3/4 full is written at once, Shut Down and the
 * defragmenter's analysis flush it themselves. A failed flush drops its
 * starts (no retry loop); an error is logged when it first appears, not
 * again until a flush succeeds. */
#define STARTUP_LOG_QUIET_MS 10000u
#define STARTUP_LOG_MAX_MS 60000u
static void startup_log_main(void *arg)
{
    struct storage *s = arg;
    int reported = 0;
    while (!s->stopped) {
        if (!vfs_startup_wait(&s->vfs) || s->stopped) continue;
        vfs_startup_settle(&s->vfs, STARTUP_LOG_QUIET_MS, STARTUP_LOG_MAX_MS);
        if (s->stopped) break;
        int e = vfs_startup_flush(&s->vfs, true);
        if (e < 0 && e != reported) klog("[storage] startup_log error=%d dropped=%u failed=%u", e,
                                         s->vfs.startup_dropped, s->vfs.startup_failed);
        reported = e < 0 ? e : 0;
    }
    task_exit(0);
}
/* f9-02: a published destination needs the writer even when the boot
 * started storage read-only (Setup mode). Idempotent; never in ordinary
 * boots, whose writer is created by storage_init. */
int storage_writer_start(struct storage *s)
{
    if (!s || s != system_storage) return 0;
    vfs_lock(&s->vfs,0);
    bool start = s->ready && !s->stopped && !s->cache.writer_online;
    if (start) s->cache.writer_online = true;
    vfs_unlock(&s->vfs);
    if (!start) return 0;
    struct task *timer = task_create_kernel("storage-writer", storage_timer, s, P_DEVICE);
    if (!timer) {
        vfs_lock(&s->vfs,0); s->cache.writer_online = false; vfs_unlock(&s->vfs);
        return -FS_ENOMEM;
    }
    task_start(timer);
    return 0;
}
void storage_init(void)
{
    if (initialized) return;
    initialized = true;
    fs_calendar_init();
    struct storage *s = system_storage;
    if (!s) { klog("[storage] unavailable error=%d", -FS_ENOMEM); return; }
    struct mm_ledger memory; ledger_snapshot(&memory);
    uint32_t cache_bytes=cache_initial_bytes(memory.zone[ZONE_NORMAL].usable,
        memory.zone[ZONE_NORMAL].free,memory.high);
    int e=cache_bytes ? storage_setup(s,cache_bytes) : -FS_ENOMEM;
    if (!e) e=cache_adaptive_enable(&s->cache,memory.zone[ZONE_NORMAL].usable);
    if (e) { klog("[storage] unavailable error=%d", e); return; }
    bool probe = (g_boot.flags & CBI_F_TEST_REQUEST) && storage_probe_readonly(g_boot.test_request, g_boot.test_request_len);
    s->probe_boot = probe;   /* fx-quiesce2 */
    s->setup_mode = storage_setup_requested();
    s->boot_identity=g_boot.version>=4;
    s->boot_signature=g_boot.disk_signature;s->boot_volume_id=g_boot.volume_id;
    s->boot_partition_start=g_boot.partition_lba;
    s->boot_partition_count=g_boot.disk_id_tag==CBI_DISK_ID_TAG ? g_boot.partition_count : 0;
    if(s->boot_identity)s->system_disk=STORAGE_DISKS;
    storage_scandisk_policy(s,g_boot.flags,boot_option("autoscan=0"));
    struct storage_start_policy policy = storage_start_policy(probe, s->setup_mode);
    struct task *timer = 0, *starts = 0;
    if (policy.writer) {
        timer = task_create_kernel("storage-writer", storage_timer, s, P_DEVICE);
        if (!timer) s->writer_error = -FS_ENOMEM;
        else s->cache.writer_online=true;
        starts = timer ? task_create_kernel("startup-log", startup_log_main, s, P_NORMAL) : 0;
        if (timer && !starts) klog("[storage] startup_log unavailable error=%d", -FS_ENOMEM);
    }
    struct ata_device *devices[STORAGE_DISKS];
    for (unsigned slot = 0; slot < STORAGE_DISKS; slot++)
        devices[slot] = ata_device_get(slot / 2, slot % 2);
    if (s->setup_mode) storage_setup_media(s, devices);
    struct blkdev *fixed[STORAGE_DISKS]={0};
    for(unsigned slot=0;slot<STORAGE_DISKS;slot++)if(devices[slot] && !devices[slot]->atapi)fixed[slot]=&devices[slot]->block;
    for(unsigned slot=0;slot<STORAGE_DISKS;slot++)if(fixed[slot]) {
        struct ata_device *d=devices[slot];struct ata_channel *c=d->channel;
        struct storage_disk *r=&s->raw[slot];
        memcpy(r->model,d->model,sizeof(r->model));memcpy(r->serial,d->serial,sizeof(r->serial));
        memcpy(r->firmware,d->firmware,sizeof(r->firmware));r->lba48=d->lba48;
        r->controller=c->pci ? 1u+((uint32_t)c->pci->bus<<8)+((uint32_t)c->pci->dev<<3)+c->pci->fn : 0;
        r->hardware=c->pci ? c->pci->vendor|((uint32_t)c->pci->device<<16) : 0;
        r->channel=c->pci ? c->chipset.channel : c->index;r->unit=d->unit;
        r->taskfile=c->base;r->control=c->control;r->install_refused=!ata_setup_install_allowed(d);
    }
    e=storage_add_disks(s,fixed);
    /* It fails only before any disk is scanned (no scan memory): each fixed
     * disk records that scan failure, as a per-disk error did before the
     * one-call enumeration, and optical media, the identity record, boot
     * services and the already created writer tasks still start. */
    if(e){
        klog("[storage] fixed enumeration unavailable error=%d",e);
        for(unsigned slot=0;slot<STORAGE_DISKS;slot++)if(fixed[slot] && !s->disk_errors[slot])s->disk_errors[slot]=e;
    }
    for (unsigned slot = 0; slot < STORAGE_DISKS; slot++) {
        struct ata_device *dev = devices[slot];
        if (!dev || dev->atapi) continue;
        e = s->disk_errors[slot];
        /* f9-02 DISK_GET_INFO identity, copied once (data only). */
        memcpy(s->raw[slot].model, dev->model, sizeof(s->raw[slot].model));
        memcpy(s->raw[slot].serial, dev->serial, sizeof(s->raw[slot].serial));
        memcpy(s->raw[slot].firmware, dev->firmware, sizeof(s->raw[slot].firmware));
        s->raw[slot].lba48 = dev->lba48;
        drivers_storage_add((struct activation_entry){ .kind = ACTIVATION_STORAGE,
            .disk = slot, .error = e, .readonly = true, .reason = "disk_scan" });
    }
    /* The boot volume's raw recorder is bound by enumeration. Persist the
     * RAM prefix before the integrity walk: a failure inside that walk
     * must leave evidence even though logical log paths cannot open yet. */
    if (policy.bootlog && blackbox_checkpoint) {
        klog("[storage] mounted volumes; checkpoint before integrity");
        int checkpoint=blackbox_checkpoint();
        if (checkpoint) klog("[storage] mount checkpoint result=%d",checkpoint);
    }
    for (unsigned d=2;d<26;d++) {
        struct storage_volume *v=storage_volume(s,d);
        if (v && policy.enable_write && !v->error) storage_enable_write(s,d);
    }
    if (policy.enable_write) storage_system_volume_settle(s,&s->volumes[2]);
    for (unsigned d = 2; d < 26; d++) {
        struct storage_volume *v = storage_volume(s, d);
        if (!v) continue;
        drivers_storage_add((struct activation_entry){ .kind = ACTIVATION_MOUNT,
            .drive = d, .disk = v->disk, .partition = v->partition, .type = v->fat.type,
            .readonly = v->fat.readonly, .reasons = v->fat.ro_reasons, .error = v->error,
            .read_gate = v->read_gate, .read_sequence = v->read_sequence,
            .writes = v->writes, .writes_before_gate = v->writes_before_gate,
            .reason = v->fat.dirty_recovered && !v->fat.readonly ? "dirty_recovered" :
                (v->fat.ro_reasons & FAT_RO_IO_FLAG) ? "error-flag" : "mount", .qualified = false });
        if (!v->partition)
            klog("[storage] kind=%u disk=%u part=0 layout=superfloppy drive=%c mode=%s error=%d",
                 ACTIVATION_MOUNT, v->disk, 'A' + d, v->fat.readonly ? "ro" : "rw", v->error);
    }
    for (unsigned i=0; i<STORAGE_NTFS; i++) {
        struct storage_ntfs *n=&s->ntfs[i];
        if (!n->present) continue;
        klog("[storage] ntfs slot=%u disk=%u part=%u drive=%c mode=%s result=%d reason=%s ro_reason=%s",
             i,n->disk,n->partition,n->error ? '-' : 'A'+n->drive,n->ro.writable ? "rw" : "ro",n->error,
             n->ro.diagnostic ? n->ro.diagnostic : "unavailable",n->ro.ro_reason ? n->ro.ro_reason : "none");
    }
    for (unsigned slot=0; slot<STORAGE_DISKS; slot++) {
        struct ata_device *dev=devices[slot];
        if (!dev || !dev->atapi || s->optical_bindings[slot].device) continue;
        optical_bind(s,slot,dev);
    }
    optical_service(s,fs_now_ms());
    /* Record the loader-to-native volume resolution (or the old handoff policy). */
    drivers_storage_add((struct activation_entry){ .kind = ACTIVATION_STORAGE_IDENTITY,
        .disk = s->system_disk, .partition = 1, .readonly = true,
        .reason = s->boot_identity ? (s->system_disk<STORAGE_DISKS ? "loader_volume_identity" : "loader_identity_missing_or_ambiguous") : "loader_fingerprints_absent" });
    if (s->setup_mode) storage_setup_records(devices);
    if (policy.optical_poller) optical_start_service(s);
    /* core/init.c starts named-file services after migration and view binding.
     * Leave both pending flags clear while the writer runs before that point. */
    if (policy.writer) {
        if (timer) task_start(timer);
        else klog("[storage] writeback unavailable; volumes read-only error=%d", s->writer_error);
        if (starts) task_start(starts);
    }
}
#else
void storage_init(void) { }
/* Host builds have no ATA/ATAPI driver: Setup mode is never requested here
 * (the kernel's definitions are in core/setup_mode.c). */
bool storage_setup_requested(void) { return false; }
void storage_setup_media(struct storage *s, struct ata_device *devices[STORAGE_DISKS]) { (void)s; (void)devices; }
void storage_setup_records(struct ata_device *devices[STORAGE_DISKS]) { (void)devices; }
/* fx-quiesce2: the same reservation as the kernel's; the task is the
 * harness's (storage_host_writer_create), and without one nothing changes. */
int storage_writer_start(struct storage *s)
{
    if (!storage_host_writer_create || !s || s != system_storage) return 0;
    vfs_lock(&s->vfs,0);
    bool start = s->ready && !s->stopped && !s->cache.writer_online;
    if (start) s->cache.writer_online = true;
    vfs_unlock(&s->vfs);
    if (!start) return 0;
    int e = storage_host_writer_create(s);
    if (e) { vfs_lock(&s->vfs,0); s->cache.writer_online = false; vfs_unlock(&s->vfs); }
    return e;
}
#endif

/* G29b: per-file exclusive maintenance; requests never borrow userspace
 * cluster addresses. The sequence joins successive reservations and detects
 * intervening publishers. Reads and writes outside the reservation wait. */
int storage_defrag(struct storage *s, struct ciuki_media_defrag *r, bool step)
{
    if (!r || r->version!=CIUKI_MEDIA_VERSION || r->size!=sizeof(*r) ||
        r->drive>=26 || (r->flags&~(CIUKI_DEFRAG_CHECK|CIUKI_DEFRAG_STARTUP))) return -FS_EINVAL;
    if (!s || !s->ready || s->stopped) return -FS_ENOENT;
    if (s->setup_mode) return -FS_EBUSY;
    unsigned d=r->drive;
    /* G29d: the analysis of "rearrange program files" sees every start so
     * far, also those still queued for the start-log task. A flush already
     * in progress holds the log open (and may be stalled in a commit): the
     * analysis is refused with EBUSY instead of waiting for it. */
    if (!step && (r->flags&CIUKI_DEFRAG_STARTUP) && vfs_startup_flush(&s->vfs,false)==-FS_EBUSY) return -FS_EBUSY;
    vfs_lock(&s->vfs,0); vfs_reserve_locked(&s->vfs,vfs_drive_mask(d));
    struct storage_volume *v=&s->volumes[d];
    struct blkdev *dev=v->part.parent;
    int e=!v->present || s->vfs.volumes[d]!=&v->fat || !v->fat.mounted ? -FS_ENOENT :
        !dev || dev->quarantined || ((step || r->generation) && dev->media_generation!=r->generation) ? -FS_EIO : 0;
    if (!e && step) {
        if (pagefile_on(s,&v->fat) || vfs_identity_busy(&s->vfs,&v->fat)) e=-FS_EBUSY;
        for (unsigned i=0;!e && i<VFS_NODES;i++)
            if (s->vfs.nodes[i].refs && s->vfs.nodes[i].volume==&v->fat) e=-FS_EBUSY;
        if (!e && px_volume_busy && px_volume_busy(&s->vfs,&v->fat)) e=-FS_EBUSY;
        /* fx-chainwalk round 3: nor while a named file is resolved, retained
         * or awaiting its delete; their entries would name the old chain. */
        if (!e && vfs_chains_pinned_locked(&s->vfs,&v->fat)) e=-FS_EBUSY;
        for (unsigned i=0;!e && i<VFS_TABLES;i++)
            if (s->vfs.tables[i] && s->vfs.tables[i]->cwd_cluster[d]) e=-FS_EBUSY;
        if (!e && v->fat.readonly) e=-FS_EROFS;
        bool moved=false;
        /* fx-inuse round 3: the step leaves restart-pinned objects in place */
        if (!e && !vfs_relocation_locked(&s->vfs,&v->fat,true)) e=-FS_ENOMEM;
        if (!e) {
            if (r->flags&CIUKI_DEFRAG_STARTUP) {
                uint32_t previous=r->placement;
                e=VFS_IO(&s->vfs,fat_defrag_startup_step(&v->fat,r->ordinal,r->sequence,&r->placement,&moved));
                if (!e && moved && previous!=r->placement) r->profiled++;
            } else e=VFS_IO(&s->vfs,fat_defrag_step(&v->fat,r->ordinal,r->sequence,&moved));
            r->finished=e==1; if (e==1) e=0;
            r->moved=moved;
            /* fx-chainwalk: a moved chain records no location change and no
             * closed node's entry follows it (round 3). */
            if (moved) vfs_chains_moved_locked(&s->vfs,&v->fat);
            /* fx-inuse round 3: the record goes after every step */
            vfs_relocation_locked(&s->vfs,&v->fat,false);
            if (!e && !r->finished) r->ordinal++;
        }
    } else if (!e) {
        struct fat_defrag_info info;
        if (r->flags&CIUKI_DEFRAG_CHECK) e=VFS_IO(&s->vfs,fat_scan(&v->fat));
        if (!e && (v->fat.ro_reasons&(FAT_RO_CORRUPT|FAT_RO_COPIES|FAT_RO_LOST))) e=-FS_EIO;
        if (!e) e=VFS_IO(&s->vfs,fat_defrag_analyze(&v->fat,&info));
        if (!e) {
            r->files=info.files; r->fragmented=info.fragmented;
            r->clusters=info.clusters; r->free_clusters=info.free_clusters;
            memcpy(r->map,info.map,sizeof(r->map)); r->ordinal=0; r->moved=0; r->finished=0; r->placement=2; r->profiled=0;
        }
    }
    if (!e) { r->sequence=v->fat.mutation_sequence; r->generation=dev->media_generation; }
    vfs_unlock(&s->vfs);
    return e;
}

int storage_convert(struct storage *s, struct ciuki_media_convert *r, bool execute)
{
    if (!r || r->version!=CIUKI_MEDIA_VERSION || r->size!=sizeof(*r) ||
        r->drive>=26 || (r->reserved&~CIUKI_CONVERT_NEXT_BOOT)) return -FS_EINVAL;
    if (!s || !s->ready || s->stopped) return -FS_ENOENT;
    unsigned d=r->drive;
    if (s->setup_mode) return -FS_EROFS;
    if (d==2 && execute && !(r->reserved&CIUKI_CONVERT_NEXT_BOOT)) return -FS_EROFS;
    if (d!=2 && r->reserved) return -FS_EINVAL;
    vfs_lock(&s->vfs,0); vfs_reserve_locked(&s->vfs,vfs_drive_mask(d));
    struct storage_volume *v=&s->volumes[d]; struct blkdev *dev=v->part.parent;
    int e=!v->present || !v->fat.mounted || s->vfs.volumes[d]!=&v->fat ? -FS_ENOENT :
        v->removable || !v->partition ? -FS_EROFS :
        !dev || dev->quarantined || ((execute || r->generation) && dev->media_generation!=r->generation) ? -FS_EIO : 0;
    if (!e && (!dev->write || !blkdev_durable(dev))) e=-FS_EROFS;
    if (!e && v->disk<STORAGE_DISKS && s->raw[v->disk].lease.holder) e=-FS_EBUSY;
    uint32_t bytes=0;
    if (!e) e=fat_convert_plan(&v->fat,&bytes);
    if (!e && d==2) {
        if (v->fat.spc>64) e=-FS_EOPNOTSUPP;
        if (!e) e=VFS_IO(&s->vfs,fat_convert_boot_prepare(&v->fat,dev,v->part.start,v->part.block.capacity,execute));
        if (!e && execute) {
            e=VFS_IO(&s->vfs,fat_convert_boot_schedule(&v->fat,dev,v->part.start));
            cache_invalidate(&s->cache,&v->io,true);
        }
        if (!e) { r->reserved=CIUKI_CONVERT_NEXT_BOOT; r->generation=dev->media_generation;
            r->filesystem=16; r->cluster_bytes=bytes; r->sectors=(uint32_t)v->part.block.capacity; }
        vfs_unlock(&s->vfs); return e;
    }
    if (!e && execute) {
        for (unsigned i=0;!e && i<26;i++)
            if (s->volumes[i].part.parent==dev && s->volumes[i].formatting) e=-FS_EBUSY;
        if (pagefile_on(s,&v->fat) || vfs_identity_busy(&s->vfs,&v->fat)) e=-FS_EBUSY;
        for (unsigned i=0;!e && i<VFS_TABLES;i++)
            if (s->vfs.tables[i] && s->vfs.tables[i]->cwd_cluster[d]) e=-FS_EBUSY;
        if (!e) { v->formatting=true; e=vfs_detach_locked(&s->vfs,d); } /* refuses open native/legacy files */
        if (!e) {
            bool was_writable=!v->fat.readonly;
            cache_invalidate(&s->cache,&v->io,true); v->formatting=true;
            e=VFS_IO(&s->vfs,fat_prepare(&v->fat,&s->cache,&v->io,0,v->io.capacity));
            if (!e) {
                v->fat.preparing=false; /* old read-only FAT may use the shared read cache */
                e=VFS_IO(&s->vfs,fat_convert(&v->fat,dev,v->part.start));
            }
            cache_invalidate(&s->cache,&v->io,true);
            if (!e) {
                v->fat.mounted=false;
                e=VFS_IO(&s->vfs,fat_prepare(&v->fat,&s->cache,&v->io,0,v->io.capacity));
                if (!e) v->fat.skip_recovery=s->scandisk_skip;
                if (!e && was_writable) e=VFS_IO(&s->vfs,fat_enable_write(&v->fat));
                v->fat.preparing=false;
                if (!e) e=vfs_attach_locked(&s->vfs,d,&v->fat);
            }
            /* Failure deliberately stays detached. A locator-bearing volume
             * must be replayed on reboot before any filesystem access. */
            if (e) { v->present=false; v->fat.mounted=false; v->read_gate=false; v->error=e; }
        }
        v->formatting=false;
    }
    if (!e) { r->generation=dev->media_generation; r->filesystem=execute ? 32 : 16; r->cluster_bytes=bytes; r->sectors=(uint32_t)v->part.block.capacity; }
    vfs_unlock(&s->vfs); return e;
}
