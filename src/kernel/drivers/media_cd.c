/* f5-12B2 CD audio devctls on /dev/media, addressed by optical slot (an
 * audio-only disc has no drive letter). Records are copied in and out; every
 * request is checked against the cached TOC and the drive's media generation
 * before any packet (optical_cd.c). Contract: docs/design/f4-audio-media-contract.md
 * "CD audio transport", research: docs/validation/f5-12b2-cd-audio.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/storage.h>
#include <ciuki/ata.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>

static struct ata_device *cd_device(struct storage *s, uint32_t slot)
{ return s && s->ready && !s->stopped && slot < STORAGE_DISKS ? s->optical_bindings[slot].device : 0; }

/* Driver results to errno: no medium wins, then a generation change (the
 * caller re-reads STATE/TOC), then the request's own refusal codes. A drive
 * that is present but not ready (spin-up, unit attention) is EAGAIN as well:
 * the caller retries after the next STATE. */
static int cd_error(const struct ata_device *d, uint32_t generation, int e)
{
    if (!e) return 0;
    if (d->media == ATAPI_NO_MEDIUM) return -ENXIO;
    if (e == -FS_ENOENT || e == -FS_EAGAIN || d->block.media_generation != generation) return -EAGAIN;
    if (e == -FS_EIO && !d->block.quarantined && d->sense_key == 5 && (d->asc == 0x64 || d->asc == 0x21)) return -EINVAL;
    if (e == -FS_EINVAL || e == -FS_EOPNOTSUPP) return e;
    return px_error(e);
}
static int cd_header(uint32_t address, uint32_t bytes, uint32_t expected, void *out)
{
    if (bytes != expected) return -EINVAL;
    int e = copy_from_user(out, address, bytes); if (e) return e;
    const uint32_t *h = out; /* version, size, slot lead every CD record */
    if (h[0] != CIUKI_MEDIA_CD_VERSION) return -EOPNOTSUPP;
    if (h[1] != bytes || h[2] >= STORAGE_DISKS) return -EINVAL;
    return 0;
}

static int cd_state(struct storage *s, uint32_t address, uint32_t bytes)
{
    struct ciuki_media_cd_state r;
    int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
    if (!s || !s->ready) return -ENODEV;
    struct ata_device *d = cd_device(s, r.slot);
    uint32_t slot = r.slot; memset(&r, 0, sizeof(r));
    r.version = CIUKI_MEDIA_CD_VERSION; r.size = sizeof(r); r.slot = slot; r.drive = 26; r.letter = 26;
    if (d) {
        r.present = 1; r.generation = d->block.media_generation;
        r.fault = d->block.quarantined;   /* fx-endsave: an ATA failure() quarantines the whole channel */
        r.state = d->media == ATAPI_READY ? CIUKI_CD_READY : d->media == ATAPI_NO_MEDIUM ? CIUKI_CD_NO_MEDIUM : CIUKI_CD_NOT_READY;
        r.audio_ready = d->media == ATAPI_READY && d->toc.valid && d->toc.generation == r.generation && d->toc.first_audio;
        vfs_lock(&s->vfs, 0);
        r.letter = s->optical_bindings[slot].drive >= 3 && s->optical_bindings[slot].drive < 26 ?
            s->optical_bindings[slot].drive : 26;
        for (unsigned drive = 3; drive < 26; drive++)
            if (s->vfs.ro_volumes[drive] == &s->optical[slot] && s->optical[slot].mounted &&
                s->optical[slot].mount_generation == r.generation) { r.mounted = 1; r.drive = drive; }
        vfs_unlock(&s->vfs);
    }
    return copy_to_user(address, &r, sizeof(r));
}
static int cd_info(struct storage *s, uint32_t address, uint32_t bytes)
{
    struct ciuki_media_cd_info r;
    int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
    struct ata_device *d = cd_device(s, r.slot); if (!d) return -ENODEV;
    if (r.generation && r.generation != d->block.media_generation) return -EAGAIN;
    uint32_t slot = r.slot; memset(&r, 0, sizeof(r));
    r.version = CIUKI_MEDIA_CD_VERSION; r.size = sizeof(r); r.slot = slot;
    r.packet_bytes = d->packet_bytes; r.max_read_sectors = ATAPI_CD_READ_MAX;
    memcpy(r.model, d->model, sizeof(r.model));
    if (d->media == ATAPI_READY) (void)atapi_cd_caps(d); /* page 2Ah needs a ready unit; cached per drive */
    r.generation = d->block.media_generation;
    if (d->cd_caps_valid) {
        r.capabilities = CIUKI_CD_CAP_REPORTED | (d->cd_caps[4] & 1 ? CIUKI_CD_CAP_AUDIO_PLAY : 0) |
            (d->cd_caps[5] & 1 ? CIUKI_CD_CAP_CDDA_READ : 0) | (d->cd_caps[5] & 2 ? CIUKI_CD_CAP_CDDA_ACCURATE : 0) |
            (d->cd_caps[6] & 8 ? CIUKI_CD_CAP_EJECT : 0) | (d->cd_caps[7] & 1 ? CIUKI_CD_CAP_SEPARATE_VOLUME : 0);
        r.volume_levels = (uint32_t)d->cd_caps[10] << 8 | d->cd_caps[11];
    }
    /* Same live admission state as ata.c:packet_uses_dma. Small/control
     * packets still use PIO; this describes the adapter's block-read path. */
    if (d->dma_enabled && d->channel->dma.ops) r.capabilities |= CIUKI_CD_CAP_PACKET_DMA;
    return copy_to_user(address, &r, sizeof(r));
}
static int cd_toc(struct storage *s, uint32_t address, uint32_t bytes)
{
    struct ciuki_media_cd_toc r; /* Per caller: packet I/O can yield. */
    int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
    struct ata_device *d = cd_device(s, r.slot); if (!d) return -ENODEV;
    uint32_t slot = r.slot, wanted = r.generation;
    if (d->media == ATAPI_NO_MEDIUM) return -ENXIO;
    if (d->media != ATAPI_READY) return -EAGAIN;
    if (wanted && wanted != d->block.media_generation) return -EAGAIN;
    e = atapi_cd_toc(d, false); if (e) return cd_error(d, d->block.media_generation, e);
    memset(&r, 0, sizeof(r)); r.version = CIUKI_MEDIA_CD_VERSION; r.size = sizeof(r); r.slot = slot;
    r.generation = d->toc.generation; r.first = d->toc.first; r.last = d->toc.last;
    r.count = d->toc.count; r.leadout_lba = d->toc.leadout;
    for (unsigned i = 0; i < d->toc.count && i < CIUKI_CD_TRACKS_MAX; i++) {
        r.tracks[i].number = d->toc.number[i]; r.tracks[i].control = d->toc.control[i];
        r.tracks[i].adr = d->toc.adr[i]; r.tracks[i].start_lba = d->toc.start[i];
    }
    return copy_to_user(address, &r, sizeof(r));
}

/* READ CD: the PIO loop must not fault on user pages while it owns the
 * channel, and no mutex may be held across copy_to_user (a fault can page
 * through any channel, whose mutex address order is not ours). The bounce is
 * therefore a transient physically contiguous run, reached through the
 * direct map, owned by this call alone; ENOMEM tells the reader to ask for
 * fewer sectors. */
static int cd_read_audio(struct process *p, struct storage *s, uint32_t address, uint32_t bytes)
{
    struct ciuki_media_cd_read r;
    int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
    struct ata_device *d = cd_device(s, r.slot); if (!d) return -ENODEV;
    if (!r.sectors || r.sectors > ATAPI_CD_READ_MAX || !r.buffer) return -EINVAL;
    uint32_t count = r.sectors * ATAPI_CD_SECTOR;
    /* The user range is checked before the packet, so a bad buffer never
     * costs a drive command; the copy itself runs after the transfer. */
    if (!ua_range(p->memory, r.buffer, count, PROT_READ | PROT_WRITE)) return -EFAULT;
    e = atapi_cd_read_check(d, r.generation, r.lba, r.sectors);
    if (e) return cd_error(d, r.generation, e);
    uint32_t pages = (count + PAGE_SIZE - 1) / PAGE_SIZE;
    uint32_t phys = pmm_alloc_contig(pages);
    if (!phys) return -ENOMEM;
    void *bounce = P2V(phys);
    e = cd_error(d, r.generation, atapi_cd_read_audio(d, r.generation, r.lba, r.sectors, bounce));
    if (!e) e = copy_to_user(r.buffer, bounce, count);
    for (uint32_t i = 0; i < pages; i++) pmm_free(phys + i * PAGE_SIZE);
    if (e) return e;
    r.done = count;
    return copy_to_user(address, &r, sizeof(r));
}

/* XP IOCTL_STORAGE_MEDIA_REMOVAL counts physical-device locks, unlike
 * SPTI's literal PREVENT/ALLOW command. Outer mutex precedes ATA admission;
 * neither user-copy nor filesystem locks span the command. */
static struct kmutex cd_removal_mutex = KMUTEX_CLASS("cd-removal", KMUTEX_LEVEL_OUTER);
static struct { struct ata_device *device; uint32_t count; } cd_removal[STORAGE_DISKS];
int media_cd_removal_devctl(struct process *p, struct storage *s, uint32_t address, uint32_t bytes, bool admin)
{
    (void)p;
    struct ciuki_media_cd_tray r;
    int e=cd_header(address,bytes,sizeof(r),&r);if(e)return e;
    if(r.action>1)return -EINVAL;
    if(!admin)return -EPERM;
    struct ata_device *d=cd_device(s,r.slot);if(!d)return -ENODEV;
    kmutex_lock(&cd_removal_mutex);
    uint32_t generation=d->block.media_generation;
    if(r.generation && r.generation!=generation){kmutex_unlock(&cd_removal_mutex);return -EAGAIN;}
    /* UNIT ATTENTION changes the medium, not the physical-device lock
     * count. Keep matching ALLOWs even after a generation advance. */
    if(cd_removal[r.slot].device!=d){
        cd_removal[r.slot].device=d;cd_removal[r.slot].count=0;
    }
    uint32_t old=cd_removal[r.slot].count;
    if(r.action && old==UINT32_MAX){kmutex_unlock(&cd_removal_mutex);return -EOVERFLOW;}
    uint32_t next=r.action ? old+1 : old ? old-1 : 0;
    if((!old && next)||(old && !next)){
        uint8_t cdb[12]={0x1e,0,0,0,next?1:0};struct atapi_passthrough result;
        e=atapi_passthrough_full(d,cdb,12,0,0,false,0,&result);
        if(e==-FS_EIO && result.sense_bytes>=14 && (result.sense[2]&15)==5){
            if(result.sense[12]==0x20)e=-FS_EOPNOTSUPP;
            else if(result.sense[12]==0x24)e=-FS_EINVAL;
        }
        if(e)e=cd_error(d,generation,e);
    }
    if(!e)cd_removal[r.slot].count=next;
    kmutex_unlock(&cd_removal_mutex);
    return e;
}
static int cd_tray(struct storage *s, uint32_t address, uint32_t bytes)
{
    struct ciuki_media_cd_tray r;
    int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
    struct ata_device *d = cd_device(s, r.slot); if (!d) return -ENODEV;
    if (r.generation && r.generation != d->block.media_generation) return -EAGAIN;
    if (r.action == CIUKI_CD_TRAY_CLOSE) return cd_error(d, d->block.media_generation, atapi_cd_load(d));
    if (r.action != CIUKI_CD_TRAY_OPEN) return -EINVAL;
    if (d->cd_playing) return -EBUSY;
    /* A mounted data session goes through the F2-74 preflight (open handles
     * refuse with EBUSY); an audio disc has no letter to detach. */
    unsigned drive = 26; uint32_t generation = d->block.media_generation;
    vfs_lock(&s->vfs, 0);
    for (unsigned i = 3; i < 26; i++) if (s->vfs.ro_volumes[i] == &s->optical[r.slot]) drive = i;
    vfs_unlock(&s->vfs);
    if (drive < 26) return px_error(optical_eject(s, drive, generation));
    e = atapi_eject(d);
    s->optical_bindings[r.slot].attempted_generation = 0;
    unsigned letter = s->optical_bindings[r.slot].drive; /* fx-emptydrive: kept while empty */
    klog("[optical] media slot=%u stage=eject drive=%c generation=%u result=%d", r.slot,
         letter >= 3 && letter < 26 ? 'A' + letter : '-', generation, e);
    return e == -FS_EINVAL ? -EINVAL : px_error(e);
}

/* fx-safedisc: MEDIA_CD_SCSI, one read-only packet for the Win32 ASPI
 * layer (abi.h). The bounce follows cd_read_audio: no user page is touched
 * while the channel is owned. A CHECK CONDITION is an answer, not an error:
 * the record carries the drive's sense (SafeDisc's original discs answer
 * their mastered unreadable sectors with a MEDIUM ERROR, fx-safedisc.md). */
static void cd_scsi_refused(struct ata_device *d, uint32_t slot, uint8_t opcode)
{
    if (!atapi_opcode_once(d->passthrough_refused, opcode)) return;   /* round 5 (R2-6) */
    klog("[optical] scsi slot=%u opcode=%02x stage=refused", slot, opcode);
}
/* Round 3: one limit. WNASPI32's host adapter inquiry declares
 * CIUKI_CD_SCSI_MAX_BYTES as its Maximum Transfer Length (HA_Unique bytes
 * 4-7) and answers SS_BUFFER_TO_BIG ("The ASPI manager cannot handle the
 * given transfer size", Windows 95 DDK, Execute SCSI I/O) above it; the
 * kernel's E2BIG for a command whose own transfer exceeds it and the
 * driver's packet limit are that same number. */
_Static_assert(CIUKI_CD_SCSI_MAX_BYTES == ATAPI_MAX_BYTES, "MEDIA_CD_SCSI limit is the ATAPI packet limit");
_Static_assert(CIUKI_CD_SCSI_TIMEOUT_MAX == ATAPI_PT_TIMEOUT_MAX_S, "MEDIA_CD_SCSI TimeOutValue limit is the driver's");
/* Round 4 (lead decision, Windows XP SPTI): `admin` is the caller's
 * security_storage_admin role (media_dev.c). An administrator sends any
 * command in either direction (atapi_passthrough_full); every other caller
 * keeps the read-only list and DATA_IN, a DATA_OUT record being EPERM. */
static int cd_scsi(struct process *p, struct storage *s, uint32_t address, uint32_t bytes, bool admin)
{
    struct ciuki_media_cd_scsi r;
    int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
    struct ata_device *d = cd_device(s, r.slot); if (!d) return -ENODEV;
    if (!r.cdb_length || r.cdb_length > CIUKI_CD_SCSI_CDB_MAX || r.buffer_bytes > CIUKI_CD_SCSI_MAX_BYTES ||
        (r.buffer_bytes && !r.buffer) || r.direction > CIUKI_CD_SCSI_DATA_OUT || r.reserved ||
        r.timeout_seconds > CIUKI_CD_SCSI_TIMEOUT_MAX) return -EINVAL;
    unsigned length = d->packet_bytes == 16 ? 16 : 12;
    uint8_t packet[CIUKI_CD_SCSI_CDB_MAX] = {0};
    for (unsigned i = 0; i < r.cdb_length; i++) {
        if (i >= length && r.cdb[i]) return -EINVAL;
        if (i < length) packet[i] = r.cdb[i];
    }
    bool out = r.direction == CIUKI_CD_SCSI_DATA_OUT, listed = atapi_passthrough_allowed(packet, r.cdb_length);
    if (!admin && (!listed || out)) { cd_scsi_refused(d, r.slot, packet[0]); return -EPERM; }
    if (listed && out && r.buffer_bytes) return -EINVAL;   /* a read-only command has no data-out */
    if (listed && atapi_passthrough_transfer(packet, length) > CIUKI_CD_SCSI_MAX_BYTES) return -E2BIG;
    /* Round 4: the kernel only reads a data-out buffer, so read access is
     * enough (a const parameter list); a data-in buffer must be writable. */
    if (r.buffer_bytes && !ua_range(p->memory, r.buffer, r.buffer_bytes, out ? PROT_READ : PROT_READ | PROT_WRITE)) return -EFAULT;
    uint32_t pages = (r.buffer_bytes + PAGE_SIZE - 1) / PAGE_SIZE, phys = 0;
    void *bounce = 0;
    if (pages) {
        if (!(phys = pmm_alloc_contig(pages))) return -ENOMEM;
        bounce = P2V(phys);
        /* Round 2 (F1): defence in depth, as Linux sg zeroes its reserve
         * buffer (CVE-2017-14991): only bytes the drive sent leave the
         * kernel, and no stale page content could even if a count were
         * wrong. */
        memset(bounce, 0, (size_t)pages * PAGE_SIZE);
        /* Round 4: data-out bytes are copied in before the channel is
         * taken; no user page is touched while it is owned. */
        if (out && (e = copy_from_user(bounce, r.buffer, r.buffer_bytes))) {
            for (uint32_t i = 0; i < pages; i++) pmm_free(phys + i * PAGE_SIZE);
            return e;
        }
    }
    /* Round 3: no per-process channel budget (Windows 98 has none). A
     * command keeps its drive's deadline; atapi_passthrough hands the channel
     * to the requests queued meanwhile (the system disk's among them) before
     * the caller's next command. */
    struct atapi_passthrough pt;
    /* Round 5 (review R2-4): an administrator's TimeOutValue goes with the
     * command; every other caller keeps the kernel's deadline. */
    e = admin ? atapi_passthrough_full(d, packet, length, bounce, r.buffer_bytes, out, r.timeout_seconds, &pt)
              : atapi_passthrough(d, packet, length, bounce, r.buffer_bytes, &pt);
    bool check = e == -FS_EIO && pt.sense_bytes;
    if (check) { e = 0; pt.done = pt.overrun = 0; }
    else if (e == -FS_EOPNOTSUPP) e = -EPERM;
    else if (e == -FS_EFBIG) e = -E2BIG;
    else if (e) e = e == -FS_EINVAL ? -EINVAL : -EIO;
    if (!e && pt.done > r.buffer_bytes) e = -EIO;
    if (!e && pt.done && !out) e = copy_to_user(r.buffer, bounce, pt.done);
    for (uint32_t i = 0; i < pages; i++) pmm_free(phys + i * PAGE_SIZE);
    if (e) return e;
    r.done = pt.done;
    r.overrun = pt.overrun;
    r.status = check ? CIUKI_CD_SCSI_CHECK_CONDITION : CIUKI_CD_SCSI_GOOD;
    r.sense_bytes = check ? pt.sense_bytes : 0;
    memset(r.sense, 0, sizeof(r.sense));
    memcpy(r.sense, pt.sense, r.sense_bytes);
    r.generation = d->block.media_generation;
    return copy_to_user(address, &r, sizeof(r));
}

int media_cd_devctl(struct process *p, struct storage *s, uint32_t op, uint32_t address, uint32_t bytes)
{
    switch (op) {
    case MEDIA_CD_SCSI: return cd_scsi(p, s, address, bytes, false);
    case MEDIA_CD_STATE: return cd_state(s, address, bytes);
    case MEDIA_CD_INFO: return cd_info(s, address, bytes);
    case MEDIA_CD_TOC: return cd_toc(s, address, bytes);
    case MEDIA_CD_READ_AUDIO: return cd_read_audio(p, s, address, bytes);
    case MEDIA_CD_TRAY: return cd_tray(s, address, bytes);
    case MEDIA_CD_PLAY: {
        struct ciuki_media_cd_play r;
        int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
        struct ata_device *d = cd_device(s, r.slot); if (!d) return -ENODEV;
        return cd_error(d, r.generation, atapi_cd_play(d, r.generation, r.start_lba, r.end_lba));
    }
    case MEDIA_CD_PAUSE: {
        struct ciuki_media_cd_pause r;
        int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
        struct ata_device *d = cd_device(s, r.slot); if (!d) return -ENODEV;
        if (r.action > CIUKI_CD_ACTION_STOP || r.reserved) return -EINVAL;
        return cd_error(d, r.generation, r.action == CIUKI_CD_ACTION_STOP ? atapi_cd_stop(d, r.generation) :
                        atapi_cd_pause(d, r.generation, r.action == CIUKI_CD_ACTION_RESUME));
    }
    case MEDIA_CD_POSITION: {
        struct ciuki_media_cd_position r;
        int e = cd_header(address, bytes, sizeof(r), &r); if (e) return e;
        struct ata_device *d = cd_device(s, r.slot); if (!d) return -ENODEV;
        uint8_t status = 0, track = 0, index = 0; uint32_t absolute = 0, relative = 0;
        e = atapi_cd_position(d, r.generation, &status, &track, &index, &absolute, &relative);
        if (e) return cd_error(d, r.generation, e);
        r.audio_status = status; r.track = track; r.index = index; r.absolute_lba = absolute; r.relative_lba = relative;
        memset(r.reserved, 0, sizeof(r.reserved));
        return copy_to_user(address, &r, sizeof(r));
    }
    }
    return -ENOTTY;
}
/* Round 4: MEDIA_CD_SCSI with the caller's role (media_dev.c passes
 * security_storage_admin of the calling subject). */
int media_cd_scsi_devctl(struct process *p, struct storage *s, uint32_t address, uint32_t bytes, bool admin)
{
    return cd_scsi(p, s, address, bytes, admin);
}
