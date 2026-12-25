/* fx-ataerr: per-request ATA error handling copied from Linux v6.12 libata
 * (https://github.com/torvalds/linux/tree/v6.12/drivers/ata, pinned in
 * third_party/linux-sata/UPSTREAM.json): drivers/ata/libata-eh.c
 * (ata_eh_analyze_tf, ata_eh_categorize_error, ata_eh_speed_down_verdict,
 * ata_eh_speed_down, ata_eh_worth_retry, ata_eh_link_autopsy,
 * ata_eh_handle_dev_fail, the ering), drivers/ata/libata-core.c
 * (ata_down_xfermask_limit, ata_verify_xfer), drivers/ata/libata-scsi.c
 * (ata_to_sense_error, ata_gen_ata_sense) and include/linux/libata.h,
 * drivers/ata/libata.h, drivers/scsi/sd.h for the constants. Pure policy:
 * no port access, no allocation, no locks. The PATA (drivers/ata.c) and
 * native SATA (drivers/sata_native.c) transports own the register work.
 * docs/design/ata-error-handling.md records every adaptation.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ATA_EH_H
#define CIUKI_ATA_EH_H
#include <stdbool.h>
#include <stdint.h>

/* include/linux/libata.h enum ata_completion_errors (AC_ERR_*). */
#define ATA_AC_DEV       (1u << 0)  /* device reported error */
#define ATA_AC_HSM       (1u << 1)  /* host state machine violation */
#define ATA_AC_TIMEOUT   (1u << 2)
#define ATA_AC_MEDIA     (1u << 3)
#define ATA_AC_ATA_BUS   (1u << 4)
#define ATA_AC_HOST_BUS  (1u << 5)
#define ATA_AC_SYSTEM    (1u << 6)
#define ATA_AC_INVALID   (1u << 7)
#define ATA_AC_OTHER     (1u << 8)
/* include/linux/ata.h Status and Error register bits. */
#define ATA_EH_ST_ERR   0x01u
#define ATA_EH_ST_DRQ   0x08u
#define ATA_EH_ST_DF    0x20u
#define ATA_EH_ST_DRDY  0x40u
#define ATA_EH_ST_BSY   0x80u
#define ATA_EH_ER_AMNF  0x01u
#define ATA_EH_ER_ABRT  0x04u
#define ATA_EH_ER_IDNF  0x10u
#define ATA_EH_ER_UNC   0x40u
#define ATA_EH_ER_ICRC  0x80u
/* include/linux/libata.h: recovery actions (ATA_EH_REVALIDATE, ATA_EH_RESET =
 * SOFTRESET|HARDRESET) and how hard a device is recovered. */
#define ATA_EH_ACT_REVALIDATE (1u << 0)
#define ATA_EH_ACT_RESET      (3u << 1)
#define ATA_EH_DEV_TRIES 3u
#define ATA_ERING_SIZE 32u
/* libata-eh.c enum: error flags, categories and speed-down verdicts. */
#define ATA_EFLAG_IS_IO        (1u << 0)
#define ATA_EFLAG_DUBIOUS_XFER (1u << 1)
#define ATA_EFLAG_OLD_ER       (1u << 31)
enum { ATA_ECAT_NONE, ATA_ECAT_ATA_BUS, ATA_ECAT_TOUT_HSM, ATA_ECAT_UNK_DEV, ATA_ECAT_DUBIOUS_NONE,
       ATA_ECAT_DUBIOUS_ATA_BUS, ATA_ECAT_DUBIOUS_TOUT_HSM, ATA_ECAT_DUBIOUS_UNK_DEV, ATA_ECAT_NR };
#define ATA_EH_SPDN_NCQ_OFF         (1u << 0)
#define ATA_EH_SPDN_SPEED_DOWN      (1u << 1)
#define ATA_EH_SPDN_FALLBACK_TO_PIO (1u << 2)
#define ATA_EH_SPDN_KEEP_ERRORS     (1u << 3)
/* libata-eh.c: ATA_EH_RESET_COOL_DOWN, ATA_EH_PRERESET_TIMEOUT,
 * ata_eh_reset_timeouts[] (the UINT_MAX terminator excluded), ATA_EH_UA_TRIES;
 * include/linux/libata.h ATA_WAIT_AFTER_RESET; drivers/scsi/sd.h
 * SD_MAX_RETRIES, the midlayer budget sd gives every READ/WRITE/SYNCHRONIZE
 * CACHE (sd.c: cmd->allowed = sdkp->max_retries). */
#define ATA_EH_RESET_COOL_DOWN_MS 5000u
#define ATA_EH_PRERESET_TIMEOUT_MS 10000u
#define ATA_EH_RESET_TRIES 4u
#define ATA_EH_WAIT_AFTER_RESET_MS 150u
#define ATA_EH_UA_TRIES 5u
#define ATA_EH_SD_MAX_RETRIES 5u
uint32_t ata_eh_reset_timeout(unsigned attempt); /* ata_eh_reset_timeouts[attempt] */
/* drivers/ata/libata.h ATA_DNXFER_* selectors. */
enum { ATA_DNXFER_PIO, ATA_DNXFER_DMA, ATA_DNXFER_40C, ATA_DNXFER_FORCE_PIO, ATA_DNXFER_FORCE_PIO0 };
#define ATA_EH_UDMA_MASK_40C 0x07u /* include/linux/ata.h ATA_UDMA_MASK_40C = udma0-2 */
/* SCSI sense keys (scsi_proto.h) used by ata_to_sense_error. */
enum { ATA_SK_NO_SENSE = 0, ATA_SK_RECOVERED_ERROR = 1, ATA_SK_NOT_READY = 2, ATA_SK_MEDIUM_ERROR = 3,
       ATA_SK_HARDWARE_ERROR = 4, ATA_SK_ILLEGAL_REQUEST = 5, ATA_SK_UNIT_ATTENTION = 6,
       ATA_SK_ABORTED_COMMAND = 0x0b };

struct ata_ering_entry { uint64_t timestamp_ms; uint32_t eflags, err_mask; };
struct ata_ering { unsigned cursor; struct ata_ering_entry ring[ATA_ERING_SIZE]; };
/* The transfer masks libata keeps per device (pio/mwdma/udma) reduced to
 * what the CiukiOS transports negotiate: UDMA modes, multiword DMA modes
 * (PIIX/ICH only, fx-piixmwdma) and PIO. PIO timing stays at its boot
 * setting, so pio_mask only records libata's limit. */
struct ata_eh_xfer {
    uint8_t pio_mask, mwdma_mask, udma_mask; /* modes still allowed (bit n = mode n) */
    bool dma;                      /* current mode is DMA (dev->xfer_shift != ATA_SHIFT_PIO) */
    bool sata;                     /* link->ap->cbl == ATA_CBL_SATA */
    bool atapi;
    bool pio_fixed;                /* the transport cannot program a slower PIO timing */
    bool udma_fixed;               /* nor a slower UDMA timing (firmware-kept mode, add-in) */
    unsigned spdn_cnt;
};
/* Per device EH state, kept for the boot lifetime of the unit. */
struct ata_eh_device {
    struct ata_ering ering;
    struct ata_eh_xfer xfer;
    bool dubious_xfer;             /* ATA_DFLAG_DUBIOUS_XFER */
    bool disabled;                 /* ata_dev_disable: the unit is offline */
    uint8_t tries;                 /* ehc->tries[devno] within one recovery */
    /* The last failed request as the upper layer receives it
     * (ata_gen_ata_sense): sense key/ASC/ASCQ and the failing LBA. */
    uint32_t err_mask;
    uint8_t status, error, sense_key, asc, ascq;
    bool lba_valid;
    uint64_t lba;
    /* libata-eh.c ehc->cmd_timeout_idx: identify, set features, flush. */
    uint8_t timeout_idx[3];
    /* Bounded diagnostics (record_due in the transports). */
    uint32_t failures, media_errors, retries, resets, revalidations, speed_downs, disables;
};
/* The failed command as ata_eh_link_autopsy sees one qc. */
struct ata_eh_qc {
    uint32_t err_mask;             /* driver-detected AC_ERR_* before the taskfile analysis */
    uint8_t status, error;         /* result taskfile */
    bool io;                       /* ATA_QCFLAG_IO: READ/WRITE from the block layer */
    bool flush;                    /* FLUSH CACHE (EXT) */
    bool atapi;
    bool frozen;                   /* ata_port_is_frozen: timeout, HSM, bus error */
    bool lba_valid;                /* ata_tf_read_block of the result taskfile */
    uint64_t lba;
};
struct ata_eh_verdict {
    uint32_t err_mask;             /* after autopsy */
    uint32_t action;               /* ATA_EH_ACT_* */
    bool retry;                    /* ATA_QCFLAG_RETRY */
    uint32_t eflags;
    int category;                  /* ata_eh_categorize_error of this error */
};

uint32_t ata_eh_analyze_tf(uint8_t status, uint8_t error, bool atapi, uint32_t *err_mask);
int ata_eh_categorize_error(uint32_t eflags, uint32_t err_mask, int *xfer_ok);
void ata_ering_record(struct ata_ering *, uint32_t eflags, uint32_t err_mask, uint64_t now_ms);
void ata_ering_clear(struct ata_ering *);
struct ata_ering_entry *ata_ering_top(struct ata_ering *);
uint32_t ata_eh_speed_down_verdict(const struct ata_ering *, uint64_t now_ms);
bool ata_eh_worth_retry(uint32_t err_mask, bool io);
/* ata_down_xfermask_limit: 0 when the masks changed, -1 (-ENOENT) otherwise.
 * ATA_DNXFER_DMA lowers UDMA while any is left, else MWDMA, and never
 * empties either mask; only FORCE_PIO/FORCE_PIO0 clear both. */
int ata_eh_down_xfermask_limit(struct ata_eh_xfer *, unsigned sel);
/* ata_eh_speed_down: records the error and lowers the masks. link_down
 * applies sata_down_spd_limit (0 when the link limit changed); NULL for PATA.
 * Returns ATA_EH_ACT_RESET when a limit changed. */
uint32_t ata_eh_speed_down(struct ata_eh_device *, uint32_t eflags, uint32_t err_mask, uint64_t now_ms,
                           int (*link_down)(void *), void *ctx);
/* ata_eh_link_autopsy for the single command of an SFF/one-slot port. */
void ata_eh_autopsy(struct ata_eh_device *, const struct ata_eh_qc *, uint64_t now_ms,
                    int (*link_down)(void *), void *ctx, struct ata_eh_verdict *);
/* ata_eh_handle_dev_fail for a failed revalidation/mode set: kind is the
 * errno class Linux passes. Consumes one of ATA_EH_DEV_TRIES (not for
 * EAGAIN); on the last chance applies sata_down_spd_limit (link_down) and
 * ATA_DNXFER_PIO. Returns true when the device has used up its chances and
 * must be disabled (ata_dev_disable); false means reset and try again. A
 * changed identity (ENODEV) is not re-probed: CiukiOS has no hot attach. */
enum { ATA_EH_DEV_EIO = 1, ATA_EH_DEV_EINVAL, ATA_EH_DEV_ENODEV, ATA_EH_DEV_EAGAIN }; /* 0 = success */
bool ata_eh_dev_fail(struct ata_eh_device *, int kind, int (*link_down)(void *), void *ctx);
/* libata-scsi.c ata_to_sense_error. */
void ata_eh_sense(uint8_t status, uint8_t error, uint8_t *sense_key, uint8_t *asc, uint8_t *ascq);
/* ata_verify_xfer: a successful data command clears DUBIOUS_XFER, except a
 * PIO command on a DMA-capable device. */
void ata_eh_verify_xfer(struct ata_eh_device *, bool dma_command);
/* ata_set_mode: before a mode change the top ering entry loses DUBIOUS once
 * the transfer was verified; a changed mode makes the device dubious again. */
void ata_eh_mode_changing(struct ata_eh_device *);
void ata_eh_mode_changed(struct ata_eh_device *, bool changed);
/* libata-eh.c ata_eh_cmd_timeout_table/ata_internal_cmd_timeout and
 * ata_internal_cmd_timed_out: an EH command's timeout grows after each
 * timeout of its class (IDENTIFY 5/10/30 s, SET FEATURES 5/10 s, FLUSH
 * 15/15/30 s); any other command gets ATA_TMOUT_INTERNAL_QUICK (5 s). */
uint32_t ata_eh_cmd_timeout(const struct ata_eh_device *, uint8_t command);
void ata_eh_cmd_timed_out(struct ata_eh_device *, uint8_t command);
/* A short cause string for records. */
const char *ata_eh_class(uint32_t err_mask);
/* fx-ataerr round 2: partial completion, what the SCSI upper drivers make
 * of the sense libata generates (Linux v6.12, docs/design/ata-error-handling.md).
 * drivers/scsi/sd.c sd_completed_bytes as sd_done applies it to MEDIUM ERROR
 * and HARDWARE ERROR: the sectors of a failed READ/WRITE before the failing
 * LBA of the sense information field (ata_gen_ata_sense), at most the
 * sectors actually transferred (moved: "transferred = bufflen - resid"), 0
 * for a one-sector command, an LBA outside the command, or a disabled device
 * (NOT READY 04/21 carries no information field). */
uint32_t ata_eh_good_sectors(const struct ata_eh_device *, uint64_t start, uint32_t sectors, uint32_t moved);
/* drivers/scsi/sr.c sr_done for a READ(10) of `blocks` 2048-byte blocks at
 * `start` that ended in CHECK CONDITION with this fixed-format sense: for
 * MEDIUM ERROR, VOLUME OVERFLOW and ILLEGAL REQUEST the blocks before the
 * information field's block (the CiukiOS block cache's 2048-byte slot is
 * sr's minimum bio of four sectors, so no further alignment); *trim is set
 * when that block lies within 75 blocks of the end ("READ CAPACITY ... up
 * to 75 2K sectors past the last readable block"): the capacity becomes
 * *error_block. */
uint32_t ata_eh_sr_good_blocks(const uint8_t *sense, unsigned length, uint32_t start, uint32_t blocks,
                               uint64_t capacity, bool *trim, uint32_t *error_block);
/* drivers/scsi/sr.h MAX_RETRIES: sr's cmd->allowed for a block-layer READ
 * (sr_init_command); passthrough packets get none from the midlayer
 * (scsi_noretry_cmd: blk_rq_is_passthrough). */
#define ATA_EH_SR_MAX_RETRIES 3u
#endif
