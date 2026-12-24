/* fx-ataerr: Linux v6.12 libata error-handling policy (see ata_eh.h). Each
 * function names its donor; the code keeps the donor's order of tests so a
 * reader can compare it line by line with drivers/ata/libata-eh.c,
 * libata-core.c and libata-scsi.c at tag v6.12. Donor licence:
 * GPL-2.0-or-later (libata-eh.c: Tejun Heo; libata-core.c/libata-scsi.c:
 * Jeff Garzik, Red Hat), used here under GPL-2.0.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/ata_eh.h>

/* libata-eh.c ata_eh_reset_timeouts[]: 10 s, 10 s, 35 s, 5 s, then give up. */
static const uint32_t reset_timeouts[ATA_EH_RESET_TRIES] = { 10000u, 10000u, 35000u, 5000u };
uint32_t ata_eh_reset_timeout(unsigned attempt)
{
    return attempt < ATA_EH_RESET_TRIES ? reset_timeouts[attempt] : 0;
}

/* libata-eh.c ata_eh_analyze_tf, ATA_DEV_ATA case. The ATA_SENSE status bit
 * (sense data reporting, ACS-2) is not consulted: the 1998-2004 baseline
 * predates it and bit 1 was IDX there. ATAPI sense stays with the packet
 * path (REQUEST SENSE under the same owner mutex). */
uint32_t ata_eh_analyze_tf(uint8_t status, uint8_t error, bool atapi, uint32_t *err_mask)
{
    uint32_t action = 0;
    if ((status & (ATA_EH_ST_BSY | ATA_EH_ST_DRQ | ATA_EH_ST_DRDY)) != ATA_EH_ST_DRDY) {
        *err_mask |= ATA_AC_HSM;
        return ATA_EH_ACT_RESET;
    }
    if (status & (ATA_EH_ST_ERR | ATA_EH_ST_DF)) *err_mask |= ATA_AC_DEV;
    else return 0;
    if (!atapi) {
        if (error & ATA_EH_ER_ICRC) *err_mask |= ATA_AC_ATA_BUS;
        if (error & (ATA_EH_ER_UNC | ATA_EH_ER_AMNF)) *err_mask |= ATA_AC_MEDIA;
        if (error & ATA_EH_ER_IDNF) *err_mask |= ATA_AC_INVALID;
    }
    if (*err_mask & (ATA_AC_HSM | ATA_AC_TIMEOUT | ATA_AC_ATA_BUS)) action |= ATA_EH_ACT_RESET;
    return action;
}

/* libata-eh.c ata_eh_categorize_error. */
int ata_eh_categorize_error(uint32_t eflags, uint32_t err_mask, int *xfer_ok)
{
    int base = 0;
    if (!(eflags & ATA_EFLAG_DUBIOUS_XFER)) *xfer_ok = 1;
    if (!*xfer_ok) base = ATA_ECAT_DUBIOUS_NONE;
    if (err_mask & ATA_AC_ATA_BUS) return base + ATA_ECAT_ATA_BUS;
    if (err_mask & ATA_AC_TIMEOUT) return base + ATA_ECAT_TOUT_HSM;
    if (eflags & ATA_EFLAG_IS_IO) {
        if (err_mask & ATA_AC_HSM) return base + ATA_ECAT_TOUT_HSM;
        if ((err_mask & (ATA_AC_DEV | ATA_AC_MEDIA | ATA_AC_INVALID)) == ATA_AC_DEV)
            return base + ATA_ECAT_UNK_DEV;
    }
    return 0;
}

/* libata-eh.c ata_ering_record / ata_ering_top / ata_ering_map / ata_ering_clear. */
void ata_ering_record(struct ata_ering *ering, uint32_t eflags, uint32_t err_mask, uint64_t now_ms)
{
    ering->cursor = (ering->cursor + 1) % ATA_ERING_SIZE;
    struct ata_ering_entry *ent = &ering->ring[ering->cursor];
    ent->eflags = eflags;
    ent->err_mask = err_mask;
    ent->timestamp_ms = now_ms;
}
struct ata_ering_entry *ata_ering_top(struct ata_ering *ering)
{
    struct ata_ering_entry *ent = &ering->ring[ering->cursor % ATA_ERING_SIZE];
    return ent->err_mask ? ent : 0;
}
void ata_ering_clear(struct ata_ering *ering)
{
    unsigned idx = ering->cursor % ATA_ERING_SIZE;
    do {
        struct ata_ering_entry *ent = &ering->ring[idx];
        if (!ent->err_mask) break;
        ent->eflags |= ATA_EFLAG_OLD_ER;
        idx = (idx + ATA_ERING_SIZE - 1) % ATA_ERING_SIZE;
    } while (idx != ering->cursor % ATA_ERING_SIZE);
}

/* libata-eh.c speed_down_verdict_cb over ata_ering_map. */
static void verdict_scan(const struct ata_ering *ering, uint64_t since, int nr_errors[ATA_ECAT_NR])
{
    int xfer_ok = 0;
    unsigned idx = ering->cursor % ATA_ERING_SIZE;
    for (unsigned i = 0; i < ATA_ECAT_NR; i++) nr_errors[i] = 0;
    do {
        const struct ata_ering_entry *ent = &ering->ring[idx];
        if (!ent->err_mask) break;
        if ((ent->eflags & ATA_EFLAG_OLD_ER) || ent->timestamp_ms < since) break;
        nr_errors[ata_eh_categorize_error(ent->eflags, ent->err_mask, &xfer_ok)]++;
        idx = (idx + ATA_ERING_SIZE - 1) % ATA_ERING_SIZE;
    } while (idx != ering->cursor % ATA_ERING_SIZE);
}

/* libata-eh.c ata_eh_speed_down_verdict. The donor's comment for rule 3 says
 * "more than 8"; its code tests "> 6", which is what is copied. */
uint32_t ata_eh_speed_down_verdict(const struct ata_ering *ering, uint64_t now_ms)
{
    const uint64_t five = 5ull * 60u * 1000u, ten = 10ull * 60u * 1000u;
    int nr[ATA_ECAT_NR];
    uint32_t verdict = 0;
    verdict_scan(ering, now_ms - (now_ms < five ? now_ms : five), nr);
    if (nr[ATA_ECAT_DUBIOUS_ATA_BUS] + nr[ATA_ECAT_DUBIOUS_TOUT_HSM] > 1)
        verdict |= ATA_EH_SPDN_SPEED_DOWN | ATA_EH_SPDN_FALLBACK_TO_PIO | ATA_EH_SPDN_KEEP_ERRORS;
    if (nr[ATA_ECAT_DUBIOUS_TOUT_HSM] + nr[ATA_ECAT_DUBIOUS_UNK_DEV] > 1)
        verdict |= ATA_EH_SPDN_NCQ_OFF | ATA_EH_SPDN_KEEP_ERRORS;
    if (nr[ATA_ECAT_ATA_BUS] + nr[ATA_ECAT_TOUT_HSM] + nr[ATA_ECAT_UNK_DEV] > 6)
        verdict |= ATA_EH_SPDN_FALLBACK_TO_PIO;
    verdict_scan(ering, now_ms - (now_ms < ten ? now_ms : ten), nr);
    if (nr[ATA_ECAT_TOUT_HSM] + nr[ATA_ECAT_UNK_DEV] > 3)
        verdict |= ATA_EH_SPDN_NCQ_OFF;
    if (nr[ATA_ECAT_ATA_BUS] + nr[ATA_ECAT_TOUT_HSM] > 3 || nr[ATA_ECAT_UNK_DEV] > 6)
        verdict |= ATA_EH_SPDN_SPEED_DOWN;
    return verdict;
}

/* libata-eh.c ata_eh_identify_timeouts, ata_eh_other_timeouts (SET
 * FEATURES), ata_eh_flush_timeouts; UINT_MAX terminators dropped. */
static const uint32_t identify_timeouts[] = { 5000u, 10000u, 30000u };
static const uint32_t other_timeouts[] = { 5000u, 10000u };
static const uint32_t flush_timeouts[] = { 15000u, 15000u, 30000u };
static int timeout_class(uint8_t command, const uint32_t **table, unsigned *count)
{
    switch (command) {
    case 0xec: case 0xa1: *table = identify_timeouts; *count = 3; return 0;
    case 0xef: *table = other_timeouts; *count = 2; return 1;
    case 0xe7: case 0xea: *table = flush_timeouts; *count = 3; return 2;
    default: return -1;
    }
}
uint32_t ata_eh_cmd_timeout(const struct ata_eh_device *dev, uint8_t command)
{
    const uint32_t *table; unsigned count;
    int ent = timeout_class(command, &table, &count);
    if (ent < 0) return 5000u; /* ATA_TMOUT_INTERNAL_QUICK */
    unsigned idx = dev->timeout_idx[ent];
    return table[idx < count ? idx : count - 1];
}
void ata_eh_cmd_timed_out(struct ata_eh_device *dev, uint8_t command)
{
    const uint32_t *table; unsigned count;
    int ent = timeout_class(command, &table, &count);
    if (ent >= 0 && dev->timeout_idx[ent] + 1u < count) dev->timeout_idx[ent]++;
}

static int fls8(unsigned v) { int n = 0; while (v) { n++; v >>= 1; } return n; }
/* libata-core.c ata_down_xfermask_limit on (pio, mwdma, udma); MWDMA is
 * negotiated only on PIIX/ICH (fx-piixmwdma). A transport without PIO
 * timing control (pio_fixed) has nothing to lower for ATA_DNXFER_PIO/
 * FORCE_PIO0, one that keeps the firmware's UDMA timing (udma_fixed)
 * nothing for ATA_DNXFER_DMA and 40C: -ENOENT, so no reset is spent on a
 * limit nobody applies. ATA_DNXFER_FORCE_PIO (DMA off) is always available.
 * As the donor, ATA_DNXFER_DMA never moves a UDMA unit to MWDMA: it drops
 * the highest UDMA mode and refuses to empty udma_mask; MWDMA is lowered
 * only when no UDMA mode is allowed. */
static bool pio_fixed_limit(const struct ata_eh_xfer *x, unsigned sel)
{
    return (x->pio_fixed && (sel == ATA_DNXFER_PIO || sel == ATA_DNXFER_FORCE_PIO0)) ||
           (x->udma_fixed && (sel == ATA_DNXFER_DMA || sel == ATA_DNXFER_40C));
}
int ata_eh_down_xfermask_limit(struct ata_eh_xfer *x, unsigned sel)
{
    unsigned pio = x->pio_mask, mwdma = x->mwdma_mask, udma = x->udma_mask;
    unsigned orig = pio | mwdma << 8 | udma << 16;
    if (pio_fixed_limit(x, sel)) return -1;
    switch (sel) {
    case ATA_DNXFER_PIO:
        if (pio) pio &= ~(1u << (fls8(pio) - 1));
        break;
    case ATA_DNXFER_DMA:
        if (udma) {
            udma &= ~(1u << (fls8(udma) - 1));
            if (!udma) return -1;
        } else if (mwdma) {
            mwdma &= ~(1u << (fls8(mwdma) - 1));
            if (!mwdma) return -1;
        }
        break;
    case ATA_DNXFER_40C:
        udma &= ATA_EH_UDMA_MASK_40C;
        break;
    case ATA_DNXFER_FORCE_PIO0:
        pio &= 1;
        /* fallthrough */
    case ATA_DNXFER_FORCE_PIO:
        mwdma = 0;
        udma = 0;
        break;
    default:
        return -1;
    }
    unsigned mask = orig & (pio | mwdma << 8 | udma << 16);
    if (!(mask & 0xff) || mask == orig) return -1;
    x->pio_mask = (uint8_t)mask;
    x->mwdma_mask = (uint8_t)(mask >> 8);
    x->udma_mask = (uint8_t)(mask >> 16);
    return 0;
}

/* libata-eh.c ata_eh_speed_down. No NCQ is ever enabled, so NCQ_OFF has no
 * device to act on (ata_ncq_enabled is false), as in the donor.
 * fx-ataerr round 2, lead decision 1 (Linux exactly): only the AC_ERR
 * classes ata_eh_categorize_error knows (ATA_BUS, TIMEOUT, HSM on I/O, a bare
 * DEV on I/O) are recorded; AC_ERR_HOST_BUS, SYSTEM, MEDIA, INVALID and OTHER
 * never slow a unit, and FALLBACK_TO_PIO comes only from verdict rules 1 and 3. */
uint32_t ata_eh_speed_down(struct ata_eh_device *dev, uint32_t eflags, uint32_t err_mask, uint64_t now_ms,
                           int (*link_down)(void *), void *ctx)
{
    int xfer_ok = 0;
    uint32_t action = 0;
    if (ata_eh_categorize_error(eflags, err_mask, &xfer_ok) == 0) return 0;
    ata_ering_record(&dev->ering, eflags, err_mask, now_ms);
    uint32_t verdict = ata_eh_speed_down_verdict(&dev->ering, now_ms);
    struct ata_eh_xfer *x = &dev->xfer;
    if (verdict & ATA_EH_SPDN_SPEED_DOWN) {
        if (link_down && link_down(ctx) == 0) { action |= ATA_EH_ACT_RESET; goto done; }
        if (x->spdn_cnt < 2) {
            static const unsigned dma_dnxfer_sel[] = { ATA_DNXFER_DMA, ATA_DNXFER_40C };
            static const unsigned pio_dnxfer_sel[] = { ATA_DNXFER_PIO, ATA_DNXFER_FORCE_PIO0 };
            unsigned sel = x->dma ? dma_dnxfer_sel[x->spdn_cnt] : pio_dnxfer_sel[x->spdn_cnt];
            x->spdn_cnt++;
            if (ata_eh_down_xfermask_limit(x, sel) == 0) { action |= ATA_EH_ACT_RESET; goto done; }
        }
    }
    /* "Slowing down to PIO is meaningless for SATA ATA devices." */
    if ((verdict & ATA_EH_SPDN_FALLBACK_TO_PIO) && x->spdn_cnt >= 2 && (!x->sata || x->atapi) && x->dma) {
        if (ata_eh_down_xfermask_limit(x, ATA_DNXFER_FORCE_PIO) == 0) {
            x->spdn_cnt = 0;
            action |= ATA_EH_ACT_RESET;
            goto done;
        }
    }
    return 0;
done:
    if (!(verdict & ATA_EH_SPDN_KEEP_ERRORS)) ata_ering_clear(&dev->ering);
    if (dev->speed_downs != UINT32_MAX) dev->speed_downs++;
    return action;
}

/* libata-eh.c ata_eh_worth_retry: media errors are not retried (the drive
 * already spent its own retries); block-layer I/O retries everything else;
 * other commands retry unless the device itself refused them. */
bool ata_eh_worth_retry(uint32_t err_mask, bool io)
{
    if (err_mask & ATA_AC_MEDIA) return false;
    if (io) return true;
    if (err_mask & ATA_AC_INVALID) return false;
    return err_mask != ATA_AC_DEV;
}

/* libata-eh.c ata_eh_link_autopsy for one failed qc on a one-command port
 * (SFF taskfile or single-slot AHCI; no SError analysis here, a transport
 * folds its own bus errors into qc->err_mask first). */
void ata_eh_autopsy(struct ata_eh_device *dev, const struct ata_eh_qc *qc, uint64_t now_ms,
                    int (*link_down)(void *), void *ctx, struct ata_eh_verdict *out)
{
    uint32_t err_mask = qc->err_mask, action = 0, eflags = 0;
    action |= ata_eh_analyze_tf(qc->status, qc->error, qc->atapi, &err_mask);
    /* "DEV errors are probably spurious in case of ATA_BUS error" */
    if (err_mask & ATA_AC_ATA_BUS) err_mask &= ~(ATA_AC_DEV | ATA_AC_MEDIA | ATA_AC_INVALID);
    /* "any real error trumps unknown error" */
    if (err_mask & ~ATA_AC_OTHER) err_mask &= ~ATA_AC_OTHER;
    out->retry = ata_eh_worth_retry(err_mask, qc->io);
    if (qc->io) eflags |= ATA_EFLAG_IS_IO;
    /* enforce default EH actions */
    if (qc->frozen || (err_mask & (ATA_AC_HSM | ATA_AC_TIMEOUT))) action |= ATA_EH_ACT_RESET;
    else if (((eflags & ATA_EFLAG_IS_IO) && err_mask) || (!(eflags & ATA_EFLAG_IS_IO) && (err_mask & ~ATA_AC_DEV)))
        action |= ATA_EH_ACT_REVALIDATE;
    if (dev->dubious_xfer) eflags |= ATA_EFLAG_DUBIOUS_XFER;
    int xfer_ok = 0;
    out->category = ata_eh_categorize_error(eflags, err_mask, &xfer_ok);
    action |= ata_eh_speed_down(dev, eflags, err_mask, now_ms, link_down, ctx);
    out->err_mask = err_mask;
    out->action = action;
    out->eflags = eflags;
}

/* libata-eh.c ata_eh_handle_dev_fail. */
bool ata_eh_dev_fail(struct ata_eh_device *dev, int kind, int (*link_down)(void *), void *ctx)
{
    if (kind != ATA_EH_DEV_EAGAIN && dev->tries) dev->tries--;
    switch (kind) {
    case ATA_EH_DEV_ENODEV:
    case ATA_EH_DEV_EINVAL:
        if (dev->tries > 1) dev->tries = 1;
        /* fallthrough */
    case ATA_EH_DEV_EIO:
        if (dev->tries == 1) {
            /* "This is the last chance, better to slow down than lose it." */
            if (link_down) (void)link_down(ctx);
            (void)ata_eh_down_xfermask_limit(&dev->xfer, ATA_DNXFER_PIO);
        }
        break;
    default:
        break;
    }
    return !dev->disabled && !dev->tries;
}

/* libata-scsi.c ata_to_sense_error ("Based on the 3ware driver translation
 * table"); ASC/ASCQ as SPC-3. */
void ata_eh_sense(uint8_t status, uint8_t error, uint8_t *sk, uint8_t *asc, uint8_t *ascq)
{
    static const uint8_t sense_table[][4] = {
        { 0xd1, ATA_SK_ABORTED_COMMAND, 0x00, 0x00 },   /* BBD|ECC|ID|MAR */
        { 0xd0, ATA_SK_ABORTED_COMMAND, 0x00, 0x00 },   /* BBD|ECC|ID */
        { 0x61, ATA_SK_HARDWARE_ERROR, 0x00, 0x00 },    /* ECC|MC|MARK */
        { 0x84, ATA_SK_ABORTED_COMMAND, 0x47, 0x00 },   /* ICRC|ABRT */
        { 0x37, ATA_SK_NOT_READY, 0x04, 0x00 },         /* MC|ID|ABRT|TRK0|MARK */
        { 0x09, ATA_SK_NOT_READY, 0x04, 0x00 },         /* MCR|MARK */
        { 0x01, ATA_SK_MEDIUM_ERROR, 0x13, 0x00 },      /* bad address mark */
        { 0x02, ATA_SK_HARDWARE_ERROR, 0x00, 0x00 },    /* TRK0 not found */
        { 0x08, ATA_SK_NOT_READY, 0x04, 0x00 },         /* media change request */
        { 0x10, ATA_SK_ILLEGAL_REQUEST, 0x21, 0x00 },   /* IDNF: LBA out of range */
        { 0x20, ATA_SK_UNIT_ATTENTION, 0x28, 0x00 },    /* MC */
        { 0x40, ATA_SK_MEDIUM_ERROR, 0x11, 0x04 },      /* UNC: unrecovered read error */
        { 0x80, ATA_SK_MEDIUM_ERROR, 0x11, 0x04 },      /* BBD */
    };
    static const uint8_t stat_table[][4] = {
        { 0x80, ATA_SK_ABORTED_COMMAND, 0x47, 0x00 },   /* BUSY: no other bit valid */
        { 0x40, ATA_SK_ILLEGAL_REQUEST, 0x21, 0x04 },   /* DRDY: unaligned write command */
        { 0x20, ATA_SK_HARDWARE_ERROR, 0x44, 0x00 },    /* DF: internal target failure */
        { 0x08, ATA_SK_ABORTED_COMMAND, 0x47, 0x00 },   /* DRQ: timed out in xfer */
        { 0x04, ATA_SK_RECOVERED_ERROR, 0x11, 0x00 },   /* recovered ECC */
    };
    if (status & ATA_EH_ST_BSY) error = 0;
    if (error) {
        for (unsigned i = 0; i < sizeof(sense_table) / sizeof(sense_table[0]); i++)
            if ((sense_table[i][0] & error) == sense_table[i][0]) {
                *sk = sense_table[i][1]; *asc = sense_table[i][2]; *ascq = sense_table[i][3];
                return;
            }
    }
    for (unsigned i = 0; i < sizeof(stat_table) / sizeof(stat_table[0]); i++)
        if (stat_table[i][0] & status) {
            *sk = stat_table[i][1]; *asc = stat_table[i][2]; *ascq = stat_table[i][3];
            return;
        }
    *sk = ATA_SK_ABORTED_COMMAND; *asc = 0; *ascq = 0;
}

/* libata-core.c ata_verify_xfer. */
void ata_eh_verify_xfer(struct ata_eh_device *dev, bool dma_command)
{
    if (!dma_command && (dev->xfer.mwdma_mask || dev->xfer.udma_mask)) return;
    dev->dubious_xfer = false;
}
/* libata-eh.c ata_set_mode, around ap->ops->set_mode. */
void ata_eh_mode_changing(struct ata_eh_device *dev)
{
    if (!dev->dubious_xfer) {
        struct ata_ering_entry *ent = ata_ering_top(&dev->ering);
        if (ent) ent->eflags &= ~ATA_EFLAG_DUBIOUS_XFER;
    }
}
void ata_eh_mode_changed(struct ata_eh_device *dev, bool changed)
{
    if (changed) dev->dubious_xfer = true;
}

const char *ata_eh_class(uint32_t err_mask)
{
    if (err_mask & ATA_AC_TIMEOUT) return "timeout";
    if (err_mask & ATA_AC_HSM) return "hsm";
    if (err_mask & ATA_AC_ATA_BUS) return "ata_bus";
    if (err_mask & ATA_AC_HOST_BUS) return "host_bus";
    if (err_mask & ATA_AC_SYSTEM) return "system";
    if (err_mask & ATA_AC_MEDIA) return "media";
    if (err_mask & ATA_AC_INVALID) return "invalid";
    if (err_mask & ATA_AC_DEV) return "device";
    return err_mask ? "other" : "none";
}

/* drivers/scsi/sd.c sd_completed_bytes (v6.12), reached from sd_done for
 * the MEDIUM ERROR and HARDWARE ERROR sense keys; the information field is
 * ata_gen_ata_sense's ata_tf_read_block of the result taskfile. */
uint32_t ata_eh_good_sectors(const struct ata_eh_device *dev, uint64_t start, uint32_t sectors, uint32_t moved)
{
    if (dev->disabled) return 0;                            /* NOT READY 04/21, no information */
    if (dev->sense_key != ATA_SK_MEDIUM_ERROR && dev->sense_key != ATA_SK_HARDWARE_ERROR) return 0;
    if (sectors <= 1) return 0;                             /* "scsi_bufflen(scmd) <= sdev->sector_size" */
    if (!dev->lba_valid) return 0;                          /* no 'bad_lba' information */
    if (dev->lba < start || dev->lba >= start + sectors) return 0;
    uint64_t good = dev->lba - start;
    return good < moved ? (uint32_t)good : moved;           /* min(good_bytes, transferred) */
}
/* drivers/scsi/sr.c sr_done (v6.12). The donor tests "sense_buffer[0] &
 * 0x90" after requiring a current fixed-format sense (0x70), so the VALID bit
 * is not required; switch (sense_buffer[2]) compares the whole byte. */
uint32_t ata_eh_sr_good_blocks(const uint8_t *sense, unsigned length, uint32_t start, uint32_t blocks,
                               uint64_t capacity, bool *trim, uint32_t *error_block)
{
    *trim = false; *error_block = 0;
    if (!sense || length < 7 || (sense[0] & 0x7f) != 0x70) return 0;
    if (sense[2] != ATA_SK_MEDIUM_ERROR && sense[2] != 0x0d && sense[2] != ATA_SK_ILLEGAL_REQUEST) return 0;
    if (!(sense[0] & 0x90)) return 0;
    uint32_t error = (uint32_t)sense[3] << 24 | (uint32_t)sense[4] << 16 | (uint32_t)sense[5] << 8 | sense[6];
    *error_block = error;
    int64_t good = (int64_t)error - (int64_t)start;        /* good_bytes = (error_sector - pos) << 9 */
    if (good < 0 || good >= (int64_t)blocks) good = 0;
    if (error < capacity && capacity - error < 75) *trim = true;
    return (uint32_t)good;
}
