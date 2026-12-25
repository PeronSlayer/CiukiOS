/* fx-ataerr: per-request ATA error handling as Linux v6.12 libata, one fault
 * class per case on the production SFF transport (ata.c) and the fake drive
 * of ata_test.c. The checks use only results, quarantine/stop state and
 * command counts, so the same file also runs against the sources before
 * fx-ataerr (every class then fails); the EH records are checked only when
 * ata_eh.h exists. Included by ata_test.c. SPDX-License-Identifier: GPL-2.0-only */
static unsigned ataerr_before;
static const char *ataerr_verdict(unsigned before) { return failures == before ? "PASS" : "FAIL"; }
static void ataerr_case(const char *name, unsigned before)
{
    printf("%s fx-ataerr %s\n", ataerr_verdict(before), name);
}
static bool ataerr_sectors(const uint8_t *buf, uint64_t lba, unsigned n)
{
    for (unsigned s = 0; s < n; s++)
        for (unsigned w = 0; w < 256; w++)
            if (fs_rd16(buf + s * 512 + w * 2) != sector_word(lba + s, w)) return false;
    return true;
}
/* The channel is usable after the failure: another request on the same unit
 * (outside the bad sector) and its FLUSH succeed. */
static void ataerr_usable(struct fake *f, struct blkdev *b, uint64_t lba)
{
    uint8_t buf[4 * 512];
    CHECK(!f->channel.stopped && !b->quarantined);
    memset(buf, 0, sizeof(buf));
    CHECK(b->read(b, lba, 4, buf) == 0 && ataerr_sectors(buf, lba, 4));
    fill(buf, lba, 4);
    CHECK(b->write(b, lba, 4, buf) == 0 && b->flush(b) == 0);
    CHECK(!f->channel.active && !f->channel.mutex.owner && (f->control & ATA_NIEN));
}

/* UNC on read (PIO MULTIPLE LBA28 and READ DMA EXT): AC_ERR_MEDIA, not
 * retried (ata_eh_worth_retry), no reset; the request fails with its
 * sector (MEDIUM ERROR 11/04), the channel and DMA stay. */
static void ataerr_unc_read(void)
{
    unsigned before = failures;
    uint8_t *buf = malloc(16 * 512); CHECK(buf);
    for (unsigned dma = 0; dma < 2; dma++) {
        struct fake f; struct blkdev *b;
        if (dma) b = dma_qualify(&f, true);
        else { fresh(&f, false); f.identify[0][47] = 0x8008; CHECK(ata_channel_discover(&f.channel) == 1); b = &f.channel.devices[0].block; }
        struct ata_device *d = &f.channel.devices[0];
        uint64_t base = dma ? 0x123456789ull : 0x4000;
        f.bad_lba = base + 11; f.bad_read = true; f.bad_error = 0x40; f.bad_times = UINT32_MAX;
        unsigned data = f.data_cmds, resets = f.resets;
        CHECK(b->read(b, base, 16, buf) == -FS_EIO);
        CHECK(f.data_cmds == data + 1 && f.bad_hits == 1 && f.resets == resets);
        CHECK(!f.channel.stopped && !b->quarantined && d->dma_enabled == (dma != 0));
#ifdef CIUKI_ATA_EH_H
        CHECK(d->eh.err_mask == (ATA_AC_DEV | ATA_AC_MEDIA) && d->eh.lba_valid && d->eh.lba == f.bad_lba);
        CHECK(d->eh.sense_key == ATA_SK_MEDIUM_ERROR && d->eh.asc == 0x11 && d->eh.ascq == 0x04);
        CHECK(d->eh.media_errors == 1 && !d->eh.resets && !d->eh.disabled);
#endif
        /* The sector before and the sector after read; the bad one keeps failing. */
        CHECK(b->read(b, base, 8, buf) == 0 && ataerr_sectors(buf, base, 8));
        CHECK(b->read(b, base + 12, 4, buf) == 0 && ataerr_sectors(buf, base + 12, 4));
        CHECK(b->read(b, f.bad_lba, 1, buf) == -FS_EIO && f.bad_hits == 2);
        ataerr_usable(&f, b, base + 32);
    }
    free(buf);
    ataerr_case("UNC on read (PIO MULTIPLE LBA28, DMA LBA48 with HOB): request fails with its sector, MEDIUM ERROR 11/04, no retry, no reset, channel and DMA kept", before);
}
/* UNC on write: the same media class on a WRITE (PIO and WRITE DMA). */
static void ataerr_unc_write(void)
{
    unsigned before = failures;
    uint8_t buf[8 * 512];
    for (unsigned dma = 0; dma < 2; dma++) {
        struct fake f; struct blkdev *b = dma ? dma_qualify(&f, false) : qualify(&f, false);
        f.bad_lba = 0x205; f.bad_write = true; f.bad_error = 0x40; f.bad_times = UINT32_MAX;
        fill(buf, 0x200, 8);
        unsigned data = f.data_cmds;
        CHECK(b->write(b, 0x200, 8, buf) == -FS_EIO);
        CHECK(f.data_cmds == data + 1 && f.bad_hits == 1 && !f.channel.stopped && !b->quarantined);
#ifdef CIUKI_ATA_EH_H
        CHECK((f.channel.devices[0].eh.err_mask & ATA_AC_MEDIA) && f.channel.devices[0].eh.lba == 0x205);
#endif
        ataerr_usable(&f, b, 0x300);
    }
    ataerr_case("UNC on write (PIO, WRITE DMA): the write fails once, the volume's device stays writable", before);
}
/* IDNF: AC_ERR_INVALID (ILLEGAL REQUEST 21/00); a block-layer command is
 * worth retrying (ATA_QCFLAG_IO), at most SD_MAX_RETRIES times, then fails
 * without a reset; a transient IDNF succeeds on the retry. */
static void ataerr_idnf(void)
{
    unsigned before = failures;
    uint8_t buf[4 * 512];
    struct fake f; struct blkdev *b = qualify(&f, false);
    f.bad_lba = 0x80; f.bad_read = true; f.bad_error = 0x10; f.bad_times = UINT32_MAX;
    unsigned data = f.data_cmds, resets = f.resets;
    CHECK(b->read(b, 0x80, 1, buf) == -FS_EIO);
    CHECK(f.data_cmds == data + 6 && f.bad_hits == 6 && f.resets == resets);
    CHECK(!f.channel.stopped && !b->quarantined);
#ifdef CIUKI_ATA_EH_H
    CHECK(f.channel.devices[0].eh.sense_key == ATA_SK_ILLEGAL_REQUEST && f.channel.devices[0].eh.asc == 0x21);
    CHECK(f.channel.devices[0].eh.retries == 5 && !f.channel.devices[0].eh.speed_downs);
#endif
    f.bad_times = 1;
    CHECK(b->read(b, 0x7f, 4, buf) == 0 && ataerr_sectors(buf, 0x7f, 4) && f.bad_hits == 7);
    ataerr_usable(&f, b, 0x100);
    ataerr_case("IDNF: retried 5 times (sd budget) then fails with ILLEGAL REQUEST 21/00, transient IDNF succeeds on retry, no reset", before);
}
/* ABRT on a data command: AC_ERR_DEV (unknown device error, ECAT_UNK_DEV),
 * retried; a drive that aborts twice then succeeds completes the request. */
static void ataerr_abrt(void)
{
    unsigned before = failures;
    uint8_t buf[8 * 512];
    struct fake f; struct blkdev *b = dma_qualify(&f, false);
    f.bad_lba = 0x40; f.bad_read = true; f.bad_write = true; f.bad_error = 0x04; f.bad_times = 2;
    unsigned data = f.data_cmds;
    memset(buf, 0, sizeof(buf));
    CHECK(b->read(b, 0x40, 8, buf) == 0 && ataerr_sectors(buf, 0x40, 8));
    CHECK(f.data_cmds == data + 3 && f.bad_hits == 2 && f.channel.devices[0].dma_enabled);
    f.bad_times = UINT32_MAX;
    fill(buf, 0x40, 8);
    CHECK(b->write(b, 0x40, 8, buf) == -FS_EIO && f.bad_hits == 8);
    CHECK(!f.channel.stopped && !b->quarantined);
#ifdef CIUKI_ATA_EH_H
    CHECK(f.channel.devices[0].eh.err_mask == ATA_AC_DEV && f.channel.devices[0].eh.sense_key == ATA_SK_ILLEGAL_REQUEST);
#endif
    f.bad_times = 0;
    ataerr_usable(&f, b, 0x40);
    ataerr_case("ABRT on READ/WRITE DMA: retried, two aborts then success; persistent abort fails after 6 attempts, channel kept", before);
}
/* Timeout (BSY, no INTRQ): AC_ERR_TIMEOUT, port frozen, softreset with the
 * 150 ms post-reset wait, revalidation (IDENTIFY), SET FEATURES of the UDMA
 * mode, SET MULTIPLE, then the command is retried and succeeds. */
static void ataerr_timeout(void)
{
    unsigned before = failures;
    uint8_t *buf = malloc(32 * 512); CHECK(buf);
    for (unsigned dma = 0; dma < 2; dma++) {
        struct fake f; struct blkdev *b;
        if (dma) b = dma_qualify(&f, false);
        else { fresh(&f, true); f.identify[0][47] = 0x8010; CHECK(ata_channel_discover(&f.channel) == 1); b = &f.channel.devices[0].block; }
        f.hang_times = 1;
        unsigned resets = f.resets, data = f.data_cmds;
        uint64_t start = g_ticks;
        memset(buf, 0, 32 * 512);
        CHECK(b->read(b, 0x1000, 32, buf) == 0 && ataerr_sectors(buf, 0x1000, 32));
        CHECK(f.hangs == 1 && f.resets == resets + 1 && f.data_cmds == data + 2);
        /* 30 s command deadline, ata_sff_prereset's 10 s wait for the hung
         * drive's BSY, the 150 ms after SRST, then fast commands. */
        CHECK(g_ticks - start >= ATA_COMMAND_MS + 10000 && g_ticks - start < ATA_COMMAND_MS + 12000);
        CHECK(f.command == (dma ? 0xc8 : 0x29) && f.channel.devices[0].dma_enabled == (dma != 0));
        if (!dma) CHECK(f.multiple[0] == 16);
#ifdef CIUKI_ATA_EH_H
        CHECK(f.channel.devices[0].eh.err_mask & ATA_AC_TIMEOUT);
        CHECK(f.channel.eh_resets == 1 && f.channel.devices[0].eh.retries == 1);
#endif
        ataerr_usable(&f, b, 0x2000);
    }
    free(buf);
    ataerr_case("timeout (BSY, no INTRQ) on PIO MULTIPLE LBA48 and DMA: freeze, softreset, revalidate, mode and block size restored, retry succeeds", before);
}
/* BSY stuck through the first reset: ata_eh_reset's first try times out
 * (10 s), the second succeeds; then the command is retried. A drive that
 * never leaves BSY is given up on (all four tries): the existing channel
 * quarantine, as libata disables every device of the port. */
static void ataerr_bsy_stuck(void)
{
    unsigned before = failures;
    uint8_t buf[512];
    struct fake f; struct blkdev *b = qualify(&f, false);
    f.hang_times = 1; f.bsy_resets = 1;
    unsigned resets = f.resets;
    CHECK(b->read(b, 0x10, 1, buf) == 0 && ataerr_sectors(buf, 0x10, 1));
    CHECK(f.resets == resets + 2 && !f.channel.stopped && !b->quarantined);
    ataerr_usable(&f, b, 0x20);
    b = qualify(&f, false);
    f.hang_times = UINT32_MAX; f.bsy_resets = UINT32_MAX;
    resets = f.resets;
    uint64_t start = g_ticks;
    CHECK(b->read(b, 0x10, 1, buf) == -FS_EIO);
    CHECK(f.channel.stopped && b->quarantined && f.channel.devices[1].block.quarantined);
    CHECK(f.resets == resets + 4 && g_ticks - start >= ATA_COMMAND_MS + 60000);
    unsigned commands = f.commands;
    CHECK(b->read(b, 0, 1, buf) == -FS_EQUARANTINED && f.commands == commands);
    ataerr_case("BSY stuck: survives one reset then recovers on the second try and the read is retried; never-ready drive: four resets, then the channel quarantine", before);
}
/* DRQ protocol violation (DRQ still set after the last block): HSM class,
 * FIFO drained before the reset (ata_sff_drain_fifo), reset, retry. */
static void ataerr_drq(void)
{
    unsigned before = failures;
    uint8_t buf[4 * 512];
    struct fake f; struct blkdev *b = qualify(&f, false);
    f.drq_times = 1;
    unsigned resets = f.resets, data = f.data_cmds;
    CHECK(b->read(b, 0x30, 4, buf) == 0 && ataerr_sectors(buf, 0x30, 4));
    CHECK(f.resets == resets + 1 && f.data_cmds == data + 2 && f.drained == 256);
    ataerr_usable(&f, b, 0x40);
    ataerr_case("DRQ protocol violation after the data: FIFO drained, softreset, retry succeeds", before);
}
/* Two disks on one cable: a media error on the master leaves the slave and
 * the master's other sectors in service; a revalidation that finds another
 * disk after a reset (ata_dev_same_device -> ENODEV) disables that unit
 * only (ata_dev_disable), not the channel. */
static void ataerr_peer(void)
{
    unsigned before = failures;
    uint8_t buf[512];
    struct fake f; fresh(&f, false); f.kind[1] = DISK;
    CHECK(ata_channel_discover(&f.channel) == 2);
    struct blkdev *b0 = &f.channel.devices[0].block, *b1 = &f.channel.devices[1].block;
    f.bad_lba = 7; f.bad_read = true; f.bad_error = 0x40; f.bad_times = UINT32_MAX;
    CHECK(b0->read(b0, 7, 1, buf) == -FS_EIO);
    f.bad_times = 0;
    CHECK(b1->read(b1, 7, 1, buf) == 0 && ataerr_sectors(buf, 7, 1) && !b0->quarantined && !b1->quarantined);
    /* The master hangs, and after the reset it answers with another serial. */
    f.hang_times = 1;
    f.identify[0][10] = 0x5858;
    CHECK(b0->read(b0, 8, 1, buf) == -FS_EIO);
    CHECK(b0->quarantined && !b1->quarantined && !f.channel.stopped);
    CHECK(b1->read(b1, 9, 1, buf) == 0 && ataerr_sectors(buf, 9, 1));
    unsigned commands = f.commands;
    CHECK(b0->read(b0, 9, 1, buf) == -FS_EQUARANTINED && f.commands == commands);
    ataerr_case("peer unit: master media error leaves the slave in service; a changed master after reset is disabled alone", before);
}
/* FLUSH CACHE: a device error is reported at once (no retry, cached data
 * lost); a timeout is reset, retried inside EH (ata_eh_maybe_retry_flush)
 * and by the midlayer, and succeeds. */
static void ataerr_flush(void)
{
    unsigned before = failures;
    struct fake f; struct blkdev *b = qualify(&f, true);
    f.fault = BAD_FLUSH;
    unsigned flushes = f.flushes;
    CHECK(b->flush(b) == -FS_EIO && f.flushes == flushes + 1 && !b->quarantined && !f.channel.stopped);
    f.fault = GOOD;
    f.hang_times = 1;
    flushes = f.flushes;
    unsigned resets = f.resets;
    CHECK(b->flush(b) == 0 && f.resets == resets + 1 && f.flushes == flushes + 3);
    ataerr_usable(&f, b, 0x50);
    ataerr_case("FLUSH: device error reported once without retry; timeout reset, retried in EH and by the midlayer", before);
}
/* Repeated interface CRC errors (ICRC|ABRT on UDMA): AC_ERR_ATA_BUS, reset
 * and retry each time; libata's speed-down rules lower the PIIX unit from
 * UDMA5 to UDMA4 (more than 3 ATA_BUS errors, ATA_DNXFER_DMA), then to
 * UDMA2 (ATA_DNXFER_40C), then to PIO (rule 3, more than 6 errors with
 * spdn_cnt 2: ATA_DNXFER_FORCE_PIO). Each step reprograms the chipset
 * timing and SET FEATURES; data stays correct throughout. fx-piixmwdma:
 * the drive also reports MWDMA0-2 (word 63); Linux v6.12
 * ata_down_xfermask_limit never moves a UDMA unit to MWDMA. */
static void ataerr_speed_down(void)
{
    unsigned before = failures;
    uint8_t *buf = malloc(8 * 512); CHECK(buf);
    struct fake f; chip_fixture(&f, ATA_CHIP_PIIX, 0);
    f.identify[0][63] = 0x0007;
    CHECK(ata_channel_discover(&f.channel) == 1);
    struct ata_device *d = &f.channel.devices[0];
    struct blkdev *b = &d->block;
    CHECK(d->dma_enabled && d->udma_mode == 5);
    CHECK(!b->read(b, 0, 8, buf));                    /* verifies the transfer */
    f.bad_lba = 0x60; f.bad_read = true; f.bad_dma_only = true; f.bad_error = 0x84;
    f.bad_times = 4;
    memset(buf, 0, 8 * 512);
    CHECK(b->read(b, 0x60, 8, buf) == 0 && ataerr_sectors(buf, 0x60, 8));
    CHECK(d->dma_enabled && d->udma_mode == 4 && f.bad_hits == 4);
    CHECK((chip_model.regs[0][0x4a] & 3) == 2 && (chip_model.regs[0][0x54] & 1) && !(chip_model.regs[0][0x55] & 0x10));
    CHECK((f.identify[0][88] >> 8) == (1u << 4));
    f.bad_times = 4;
    CHECK(b->read(b, 0x60, 8, buf) == 0 && ataerr_sectors(buf, 0x60, 8));
    CHECK(d->dma_enabled && d->udma_mode == 2 && f.bad_hits == 8);
    CHECK((chip_model.regs[0][0x4a] & 3) == 2 && !(chip_model.regs[0][0x54] & 1));
    /* Rule 5 still says SPEED_DOWN at the 4th error but spdn_cnt is 2: no
     * lower mode is tried; rule 3 (more than 6 errors) falls back to PIO. */
    f.bad_times = 5;
    CHECK(b->read(b, 0x60, 8, buf) == 0 && d->dma_enabled && d->udma_mode == 2 && f.bad_hits == 13);
    f.bad_times = 2;
    CHECK(b->read(b, 0x60, 8, buf) == 0 && ataerr_sectors(buf, 0x60, 8));
    CHECK(!d->dma_enabled && f.bad_hits == 15 && f.command == 0x20);
    CHECK(!f.channel.stopped && !b->quarantined && !d->mwdma && !f.mwdma_sets);
#ifdef CIUKI_ATA_EH_H
    CHECK(d->eh.speed_downs == 3 && !d->eh.xfer.udma_mask);
#endif
    ataerr_usable(&f, b, 0x80);
    free(buf);
    ataerr_case("repeated ICRC errors: speed-down UDMA5 -> UDMA4 -> UDMA2 -> PIO with chipset reprogramming, data intact, no quarantine", before);
}
/* A reset for the disk also resets the packet unit on the same cable:
 * libata revalidates it (IDENTIFY PACKET) and clears the UNIT ATTENTION the
 * reset raised (atapi_eh_clear_ua: TEST UNIT READY, REQUEST SENSE), so the
 * optical medium is not reported as changed; the disk's read is retried. */
static void ataerr_atapi_peer(void)
{
    unsigned before = failures;
    struct packet_fake f; packet_fresh(&f, 12);
    f.responses = true; f.sense_in_error = true;
    struct blkdev *disk = &f.disk.channel.devices[0].block;
    struct ata_device *cd = &f.disk.channel.devices[1];
    uint32_t generation = cd->block.media_generation;
    f.disk.hang_times = 1; f.attentions = 1;          /* the reset's power-on/reset UA (06/29) */
    unsigned packets = f.packets, resets = f.disk.resets;
    uint8_t buf[512];
    CHECK(disk->read(disk, 0x10, 1, buf) == 0 && ataerr_sectors(buf, 0x10, 1));
    CHECK(f.disk.resets == resets + 1 && !f.attentions && f.packets == packets + 3);
    CHECK(cd->block.media_generation == generation && !cd->block.quarantined && !disk->quarantined);
    CHECK(!f.disk.channel.stopped);
    ataerr_case("ATAPI peer after a disk reset: IDENTIFY PACKET revalidation, UNIT ATTENTION cleared (TUR, REQUEST SENSE), medium not changed, disk read retried", before);
}

/* fx-ataerr round 2. The request engine's completed prefix and read-ahead
 * flag exist only with round 2 (blkdev_request_ex, BLKDEV_FAILFAST): against
 * earlier sources the request reports nothing completed and is not a
 * read-ahead, so these cases fail there. */
#ifndef ATA_EH_SR_MAX_RETRIES
#define ATA_EH_SR_MAX_RETRIES 3u
#endif
static int ataerr_request(struct blkdev *b, bool write, uint64_t lba, uint32_t n, void *buf, bool failfast, uint32_t *done)
{
#ifdef BLKDEV_FAILFAST
    return blkdev_request_ex(b, write ? BLK_WRITE : BLK_READ, lba, n, buf, BLK_DEMAND, 0, failfast ? BLKDEV_FAILFAST : 0, done);
#else
    (void)failfast; *done = 0;
    return write ? b->write(b, lba, n, buf) : b->read(b, lba, n, buf);
#endif
}
/* Partial completion (Linux v6.12 drivers/scsi/sd.c sd_completed_bytes,
 * scsi_lib.c scsi_io_completion): a failed READ/WRITE whose final sense is
 * MEDIUM ERROR completes the sectors before the LBA of the result taskfile,
 * at most what crossed the bus (PIO: whole DRQ blocks; DMA: the command);
 * other senses, one-sector requests and a disabled unit complete nothing. */
static void ataerr_partial(void)
{
    unsigned before = failures;
    uint8_t *buf = malloc(16 * 512); CHECK(buf);
    uint32_t done;
    for (unsigned dma = 0; dma < 2; dma++) {
        struct fake f; struct blkdev *b;
        if (dma) b = dma_qualify(&f, true);
        else { fresh(&f, false); f.identify[0][47] = 0x8008; CHECK(ata_channel_discover(&f.channel) == 1); b = &f.channel.devices[0].block; }
        uint64_t base = dma ? 0x123456789ull : 0x4000;
        f.bad_lba = base + 11; f.bad_read = true; f.bad_error = 0x40; f.bad_times = UINT32_MAX;
        memset(buf, 0, 16 * 512);
        /* PIO MULTIPLE 8: the error is posted before the second DRQ block,
         * so 8 sectors crossed the bus; DMA moves the whole command: 11. */
        CHECK(ataerr_request(b, false, base, 16, buf, false, &done) == -FS_EIO);
        CHECK(done == (dma ? 11u : 8u) && ataerr_sectors(buf, base, dma ? 11 : 8));
        CHECK(!f.channel.stopped && !b->quarantined);
        CHECK(ataerr_request(b, false, f.bad_lba, 1, buf, false, &done) == -FS_EIO && !done);
        /* IDNF (ILLEGAL REQUEST 21/00) is not a partial success. */
        f.bad_error = 0x10;
        CHECK(ataerr_request(b, false, base, 16, buf, false, &done) == -FS_EIO && !done);
        f.bad_times = 0;
        ataerr_usable(&f, b, base + 32);
    }
    for (unsigned dma = 0; dma < 2; dma++) {
        uint8_t w[8 * 512];
        struct fake f; struct blkdev *b = dma ? dma_qualify(&f, false) : qualify(&f, false);
        f.bad_lba = 0x205; f.bad_write = true; f.bad_error = 0x40; f.bad_times = UINT32_MAX;
        fill(w, 0x200, 8);
        CHECK(ataerr_request(b, true, 0x200, 8, w, false, &done) == -FS_EIO && done == 5);
        f.bad_times = 0;
        ataerr_usable(&f, b, 0x300);
    }
    /* Across the commands of one request: 0x200 sectors split at 256. */
    {
        struct fake f; struct blkdev *b = dma_qualify(&f, false);
        uint8_t *big = malloc(300 * 512); CHECK(big);
        f.bad_lba = 0x1000 + 260; f.bad_read = true; f.bad_error = 0x40; f.bad_times = UINT32_MAX;
        CHECK(ataerr_request(b, false, 0x1000, 300, big, false, &done) == -FS_EIO && done == 260);
        CHECK(ataerr_sectors(big, 0x1000, 260));
        free(big);
    }
    free(buf);
    ataerr_case("round 2 partial completion: the sectors before a media error complete (PIO whole blocks, DMA, writes, split commands); IDNF and one-sector requests complete nothing", before);
}
/* Read-ahead (REQ_RAHEAD -> REQ_FAILFAST_MASK, scsi_noretry_cmd): EH still
 * runs (revalidation, reset) but the request is not retried. */
static void ataerr_failfast(void)
{
    unsigned before = failures;
    uint8_t buf[8 * 512]; uint32_t done;
    struct fake f; struct blkdev *b = dma_qualify(&f, false);
    f.bad_lba = 0x40; f.bad_read = true; f.bad_error = 0x04; f.bad_times = UINT32_MAX;
    unsigned data = f.data_cmds;
    CHECK(ataerr_request(b, false, 0x40, 8, buf, true, &done) == -FS_EIO && f.data_cmds == data + 1);
    data = f.data_cmds;
    CHECK(ataerr_request(b, false, 0x40, 8, buf, false, &done) == -FS_EIO && f.data_cmds == data + 6);
    f.bad_times = 0; f.hang_times = 1;
    unsigned resets = f.resets; data = f.data_cmds;
    CHECK(ataerr_request(b, false, 0x40, 8, buf, true, &done) == -FS_EIO && f.resets == resets + 1 && f.data_cmds == data + 1);
    CHECK(!f.channel.stopped && !b->quarantined);
    ataerr_usable(&f, b, 0x80);
    ataerr_case("round 2 read-ahead: an ABRT or a timeout of a failfast read is handled by EH but not retried; a demand read gets the sd budget", before);
}
/* ATAPI under libata EH (ata_scsi_translate queues every packet as a qc): a
 * READ(10) that hangs once is frozen, the channel reset, both units
 * revalidated, the reset's UNIT ATTENTION cleared, and the block layer's
 * READ(10) retried (sr MAX_RETRIES); no channel quarantine. A passthrough
 * packet and a read-ahead READ(10) are not retried. */
static void ataerr_atapi_timeout(void)
{
    unsigned before = failures;
    static struct packet_fake f; static uint8_t data[8 * 2048];
    packet_fresh(&f, 12); f.disk.channel.ops = &packet_burst_ops; f.responses = true; f.sense_in_error = true;
    f.synthetic_blocks = 1000;
    struct ata_device *cd = &f.disk.channel.devices[1];
    struct blkdev *disk = &f.disk.channel.devices[0].block;
    CHECK(!atapi_ready(cd) && cd->block.capacity == 1000);
    uint32_t gen = cd->block.media_generation;
    f.hang_packets = 1; f.attentions = 1;
    unsigned resets = f.disk.resets;
    memset(data, 0, sizeof(data));
    CHECK(!cd->block.read(&cd->block, 100, 4, data));
    for (unsigned i = 0; i < 4 * 2048; i++) if (data[i] != packet_lba_byte(100 + i / 2048, i % 2048)) { CHECK(!"retried READ(10) data"); break; }
    CHECK(f.disk.resets == resets + 1 && !f.attentions && cd->block.media_generation == gen);
    CHECK(!cd->block.quarantined && !disk->quarantined && !f.disk.channel.stopped);
#ifdef CIUKI_ATA_EH_H
    CHECK((cd->eh.err_mask & ATA_AC_TIMEOUT) && cd->eh.retries == 1);
#endif
    uint8_t sector[512]; CHECK(!disk->read(disk, 0x10, 1, sector) && ataerr_sectors(sector, 0x10, 1));
    /* A passthrough READ(10) (atapi_packet) is not retried. */
    uint8_t p[12] = { 0x28, 0, 0, 0, 0, 100, 0, 0, 1 }; uint32_t done;
    f.hang_packets = 1; f.attentions = 1; resets = f.disk.resets;
    CHECK(atapi_packet(cd, p, sizeof(p), data, 2048, &done) == -FS_EIO && !done);
    CHECK(f.disk.resets == resets + 1 && !cd->block.quarantined && !f.disk.channel.stopped);
    CHECK(!atapi_packet(cd, p, sizeof(p), data, 2048, &done) && done == 2048);
    /* A read-ahead READ(10) is not retried either. */
    f.hang_packets = 1; f.attentions = 1; resets = f.disk.resets;
    CHECK(ataerr_request(&cd->block, false, 100, 4, data, true, &done) == -FS_EIO);
    CHECK(f.disk.resets == resets + 1 && !cd->block.quarantined && !f.disk.channel.stopped);
    CHECK(!cd->block.read(&cd->block, 100, 4, data));
    ataerr_case("round 2 ATAPI timeout: EH reset, IDENTIFY PACKET, UNIT ATTENTION cleared, sr READ(10) retried; passthrough and read-ahead not retried; no channel quarantine", before);
}
/* drivers/scsi/sr.c sr_done: a READ(10) that ends in MEDIUM ERROR with the
 * information field completes the blocks before that block (PIO: no more
 * than the DRQ phases moved); within 75 blocks of the end the capacity is
 * trimmed to the failing block. */
static void ataerr_atapi_medium(void)
{
    unsigned before = failures;
    static struct packet_fake f; static uint8_t data[32 * 2048];
    packet_fresh(&f, 12); f.disk.channel.ops = &packet_burst_ops; f.responses = true;
    f.synthetic_blocks = 1000;
    struct ata_device *cd = &f.disk.channel.devices[1];
    CHECK(!atapi_ready(cd) && cd->block.capacity == 1000);
    uint32_t done;
    f.read_phase_bytes = 32766; f.fail_after_phase = 1; f.sense_key = 3; f.asc = 0x11;
    f.sense_info_valid = true; f.sense_info = 200 + 15;
    memset(data, 0, sizeof(data));
    CHECK(ataerr_request(&cd->block, false, 200, 32, data, false, &done) == -FS_EIO && done == 15);
    for (unsigned i = 0; i < 15 * 2048; i++) if (data[i] != packet_lba_byte(200 + i / 2048, i % 2048)) { CHECK(!"sr partial data"); break; }
    CHECK(cd->block.capacity == 1000 && !cd->block.quarantined && !f.disk.channel.stopped);
    /* The bad block reported beyond what the phases moved: bounded by them. */
    f.fail_after_phase = 1; f.sense_info = 200 + 20;
    CHECK(ataerr_request(&cd->block, false, 200, 32, data, false, &done) == -FS_EIO && done == 15);
    /* Near the end (run-out area): the capacity becomes the failing block. */
    f.fail_after_phase = 1; f.sense_info = 960 + 15;
    CHECK(ataerr_request(&cd->block, false, 960, 32, data, false, &done) == -FS_EIO && done == 15);
    CHECK(cd->block.capacity == 975 && !cd->block.quarantined);
    f.sense_info_valid = false; f.read_phase_bytes = 0;
    CHECK(!cd->block.read(&cd->block, 100, 4, data));
    ataerr_case("round 2 ATAPI MEDIUM ERROR: sr_done completes the blocks before the information field (bounded by the DRQ phases) and trims the capacity in the last 75 blocks", before);
}
static void test_ataerr(void)
{
    ataerr_before = failures;
    ataerr_unc_read(); ataerr_unc_write(); ataerr_idnf(); ataerr_abrt(); ataerr_timeout();
    ataerr_bsy_stuck(); ataerr_drq(); ataerr_peer(); ataerr_flush(); ataerr_speed_down(); ataerr_atapi_peer();
    ataerr_partial(); ataerr_failfast(); ataerr_atapi_timeout(); ataerr_atapi_medium();
    printf("%s fx-ataerr ATA error handling per request (libata v6.12 classes)\n", ataerr_verdict(ataerr_before));
}
