/* ATAPI media lifecycle; shared ATA owner, ISO read-only namespace.
 * SFF-8020i 10.6 / 10.8.26.1: docs/design/optical-drive-binding.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/ata.h>
#include <ciuki/storage.h>
#include <ciuki/vfs_hooks.h>
#include <ciuki/media_events.h>
#include "isomount.h"
#pragma weak optical_image_eject
#pragma weak optical_image_eject_as
#pragma weak optical_images_service

#define OPTICAL_POLL_MS 1000u
/* fx-emptydrive: the drive owns one letter from its first service pass, with
 * or without a disc: storage_init runs that pass after the hard-disk volumes
 * took theirs and before USB media can, so the CD-ROM follows the last hard-
 * disk letter (D: on a one-partition machine), as Windows 98 and MSCDEX
 * assign it. A disc mounted before the pass (Setup's boot CD) keeps its
 * letter. Namespace lock held. */
static unsigned optical_letter_locked(struct storage *s, unsigned slot)
{
    struct optical_binding *b = &s->optical_bindings[slot];
    if (b->drive) return b->drive;
    unsigned d = 3;
    while (d < 26 && s->vfs.ro_volumes[d] != &s->optical[slot]) d++;
    if (d >= 26) {
        d = s->next_drive < 3 ? 3 : s->next_drive;
        while (d < 26 && vfs_letter_taken(&s->vfs, d)) d++;
        if (d >= 26) return 0;
        s->next_drive = d + 1;
    }
    b->drive = d;
    storage_reserve_slot_locked(s, d, VFS_SLOT_OPTICAL);
    klog("[optical] bind slot=%u stage=letter drive=%c result=0", slot, 'A' + d);
    return d;
}
int optical_bind(struct storage *s, unsigned slot, struct ata_device *d)
{
    if (!s || !s->ready || s->stopped || slot >= STORAGE_DISKS || !d) return -FS_EINVAL;
    int e = !d->identified || !d->atapi || d->packet_type != 5 ||
        (d->packet_bytes != 12 && d->packet_bytes != 16) ? -FS_EOPNOTSUPP :
        d->block.quarantined || d->channel->stopped || d->channel->quiescing ? -FS_EQUARANTINED : 0;
    klog("[optical] bind slot=%u channel=%u unit=%u identified=%u type=%u packet_bytes=%u dma=%u mode=%s%u sector_size=%u blkpart=skip result=%d",
         slot, d->channel->index, d->unit, d->identified, d->packet_type,
         d->packet_bytes, d->dma_enabled, d->dma_enabled ? (d->mwdma ? "mwdma" : "udma") : "pio", d->dma_enabled ? d->udma_mode : d->pio_mode,
         d->block.sector_size, e);
    if (e) return e;
    if (s->optical_bindings[slot].device) return -FS_EBUSY;
    s->optical_bindings[slot].device = d;
    return 0;
}
bool media_cd_mcn_disabled(unsigned slot) __attribute__((weak));
void media_cd_speed_media_changed(unsigned,struct ata_device *) __attribute__((weak));
void optical_service(struct storage *s, uint64_t now)
{
    if (!s || !s->ready || s->stopped) return;
    if (optical_images_service) optical_images_service(s);
    for (unsigned slot = 0; slot < STORAGE_DISKS; slot++) {
        struct optical_binding *b = &s->optical_bindings[slot];
        struct ata_device *d = b->device;
        if (!d || now < b->next_poll) continue;
        if(media_cd_mcn_disabled && media_cd_mcn_disabled(slot))continue;
        /* fx-syswait: the readiness poll (TEST UNIT READY, bounded by
         * ATAPI_COMMAND_MS) runs outside the drive reservation. Windows 98
         * detects media change in the block-device layers below the file
         * system (RK ch. 10 wrkc10_7.htm: CDFS "has the same
         * responsibilities for a CD-ROM device as VFAT has for a standard
         * hard disk", the CD-ROM type-specific driver below it in IOS;
         * wrkc10_5.htm: geometry is recalculated "every time a media change
         * is detected"); a file system request on the disc is not queued
         * behind a whole-drive lock for the poll. The channel mutex orders the packet with the
         * readers' packets; a changed medium bumps media_generation, which
         * every reader checks (fs_ro_check). The reservation is taken below
         * only to expire or publish a mount. Before, the 1 s poll held the
         * whole letter across the packet (T23 run d040c98b: 661 ms). */
        /* A busy master must not starve a slave's media checks. Once a
         * full interval overdue, join the channel's normal FIFO turn.
         * next_poll 0 means never polled: that first check is not an
         * overdue turn, so it does not count as forced. */
        int e;
        if (now - b->next_poll >= OPTICAL_POLL_MS) {
            if (b->next_poll) d->channel->poll_forced++;
            e = atapi_ready(d);
        } else {
            e = atapi_poll_ready(d);
            if (e == -FS_EBUSY) continue; /* still due on the next service turn */
        }
        b->next_poll = now + OPTICAL_POLL_MS;
        if(!e&&media_cd_speed_media_changed)media_cd_speed_media_changed(slot,d);
        vfs_lock(&s->vfs,0);
        if (s->stopped) { vfs_unlock(&s->vfs); return; }
        unsigned letter=optical_letter_locked(s,slot);
        uint32_t mask=letter ? vfs_drive_mask(letter) : 0;
        for (unsigned drive=3;drive<26;drive++) if (s->vfs.ro_volumes[drive]==&s->optical[slot]) mask|=1u<<drive;
        if (!mask) { unsigned drive=s->next_drive; while (drive<26 && vfs_letter_taken(&s->vfs,drive)) drive++; mask=vfs_drive_mask(drive); }
        bool stale = false;
        for (unsigned drive = 3; drive < 26; drive++)
            if (s->vfs.ro_volumes[drive] == &s->optical[slot] &&
                (e || s->optical[slot].mount_generation != d->block.media_generation)) stale = true;
        if (stale || (!e && !s->optical[slot].mounted && b->attempted_generation != d->block.media_generation))
            vfs_reserve_locked(&s->vfs,mask);
        for (unsigned drive = 3; drive < 26; drive++)
            if (s->vfs.ro_volumes[drive] == &s->optical[slot] &&
                (e || s->optical[slot].mount_generation != d->block.media_generation)) {
                /* Failed readiness must expire the old mount even when a
                 * device reports an unclassified medium error. */
                vfs_ro_expire_locked(&s->vfs, drive);
                klog("[optical] bind slot=%u stage=detach drive=%c generation=%u result=%d",
                     slot, 'A' + drive, d->block.media_generation, e);
            }
        if (!e && d->toc.valid && d->toc.first_audio) {
            /* f5-12B2: an audio-first disc is ready for /dev/media CD audio
             * only; nothing is mounted and no ISO descriptor is probed. */
            if (b->attempted_generation != d->block.media_generation) {
                b->attempted_generation = d->block.media_generation;
                klog("[optical] bind slot=%u stage=audio generation=%u tracks=%u audio_only=%u result=0 reason=audio_cd",
                     slot, d->block.media_generation, d->toc.count, d->toc.audio_only);
            }
        } else if (!e && !s->optical[slot].mounted && b->attempted_generation != d->block.media_generation) {
            b->attempted_generation = d->block.media_generation;
            /* Expiration and a new mount are separate operations. Do not
             * borrow another letter while holding the old reservation: a
             * pending shutdown can already have queued that letter. */
            vfs_unlock(&s->vfs);
            e = storage_add_ro(s, slot, &d->block, d->session_lba);
            vfs_lock(&s->vfs,0);
            klog("[optical] bind slot=%u stage=iso drive=%c mode=ro generation=%u session=%u result=%d reason=%s",
                 slot, e >= 3 ? 'A' + e : '-', d->block.media_generation, d->session_lba, e,
                 e >= 3 ? "mounted" : s->optical[slot].diagnostic ? s->optical[slot].diagnostic : "mount_refused");
        } else if (!e && s->optical[slot].mounted) {
            for (unsigned drive = 3; drive < 26; drive++)
                if (s->vfs.ro_volumes[drive] == &s->optical[slot]) { e = (int)drive; break; }
        } else if (!e) e = b->result; /* retain a refusal for this generation */
        if (b->observed_generation != d->block.media_generation || b->result != e) {
            /* fx-emptydrive: an empty drive reports the letter it keeps. */
            klog("[storage] optical slot=%u drive=%c mode=ro generation=%u result=%d reason=%s",
                 slot, e >= 3 ? 'A' + e : b->drive ? 'A' + b->drive : '-', d->block.media_generation, e,
                 e >= 3 ? "mounted" : d->media == ATAPI_NO_MEDIUM ? "no_medium" :
                 !e && d->toc.valid && d->toc.first_audio ? "audio_cd" :
                 d->ready_error ? d->ready_stage : s->optical[slot].diagnostic ? s->optical[slot].diagnostic : "unavailable");
            b->observed_generation = d->block.media_generation; b->result = e;
            /* Audio-only discs have no namespace publication to wake AutoPlay. */
            media_notify_changed();
        }
        vfs_unlock(&s->vfs);
    }
}
int optical_eject_as(struct storage *s, unsigned drive, uint32_t generation, const struct security_subject *subject)
{
    if (!s || !s->ready || s->stopped || drive < 3 || drive >= 26 || !generation) return -FS_EINVAL;
    if (optical_image_eject) {
        int image=subject && optical_image_eject_as ? optical_image_eject_as(s,drive,generation,subject) :
            optical_image_eject(s,drive,generation,false);
        if (image!=-FS_ENOENT) return image;
    }
    vfs_lock(&s->vfs,vfs_drive_mask(drive));
    int e = -FS_ENOENT;
    struct ata_device *tray = 0; unsigned tray_slot = 0;
    for (unsigned slot = 0; slot < STORAGE_DISKS; slot++) {
        struct ata_device *d = s->optical_bindings[slot].device;
        struct fs_ro_volume *ro = &s->optical[slot];
        if (!d || s->vfs.ro_volumes[drive] != ro) continue;
        if (generation != d->block.media_generation || VFS_IO(&s->vfs,fs_ro_check(ro))) { e = -FS_EIO; break; }
        e = 0;
        for (unsigned i = 0; i < VFS_NODES; i++)
            if (s->vfs.nodes[i].refs && s->vfs.nodes[i].drive == drive &&
                s->vfs.nodes[i].generation == s->vfs.generation[drive]) e = -FS_EBUSY;
        if (px_ro_busy && px_ro_busy(&s->vfs, ro)) e = -FS_EBUSY;
        if (!e) e = vfs_detach_locked(&s->vfs, drive);
        if (!e) {
            /* fx-ejectui: the detach above is the commit point (the letter
             * has no volume, media_state_changed has told the observers:
             * Windows' DBT_DEVICEREMOVECOMPLETE with DBTF_MEDIA and the
             * shell's SHCNE_MEDIAREMOVED). The mechanical START STOP UNIT
             * (LoEj) runs below, outside the drive reservation: on the T23
             * it took 2.3 s (upd12p boot-000065: vfs_hold drive=D ms=2629
             * blocked_ms=2295), and every metadata call on D: from another
             * program (the desktop's folder worker: vfs_wait ms=2245) queued
             * behind it. A call now finds the empty letter at once, as
             * optical_service's readiness poll already runs its TEST UNIT
             * READY outside the reservation (fx-syswait); the channel mutex
             * orders the packets. This generation stays attempted, so the
             * poller does not publish the disc again while the tray opens. */
            s->optical_bindings[slot].attempted_generation = generation;
            tray = d; tray_slot = slot;
        } else klog("[optical] media slot=%u stage=eject drive=%c generation=%u result=%d",
                    slot, 'A' + drive, generation, e);
        break;
    }
    vfs_unlock(&s->vfs);
    if (!tray) return e;
    e = atapi_eject(tray);
    /* A failed eject leaves the disc unmounted. Let readiness publish it
     * again on the next service turn (a successful one bumped the media
     * generation: the poller sees the empty drive). */
    vfs_lock(&s->vfs,0);
    s->optical_bindings[tray_slot].attempted_generation = 0;
    vfs_unlock(&s->vfs);
    klog("[optical] media slot=%u stage=eject drive=%c generation=%u result=%d",
         tray_slot, 'A' + drive, generation, e);
    return e;
}
int optical_eject(struct storage *s,unsigned drive,uint32_t generation)
{ return optical_eject_as(s,drive,generation,0); }
#if !defined(FS_HOST) || defined(CIUKI_OPTICAL_HOST_LIFECYCLE)
static void optical_task(void *arg)
{
    struct storage *s = arg;
    while (!s->stopped) { optical_service(s, deadline_after_ms(0)); task_sleep_ms(100); }
    task_exit(0);
}
void optical_start_service(struct storage *s)
{
    if (s->optical_service_running) return;
    /* Also retires file-backed media after their owning session ends,
     * including machines with no physical optical drive. */
    struct task *t = task_create_kernel("optical-media", optical_task, s, P_DEVICE);
    if (t) { s->optical_service_running=true; task_start(t); }
    klog("[optical] bind stage=poller interval_ms=%u result=%d", OPTICAL_POLL_MS, t ? 0 : -FS_ENOMEM);
}

#endif
